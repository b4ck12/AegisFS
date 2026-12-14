(function () {
  "use strict";

  const POLL_INTERVAL_MS = 2000;
  const FETCH_TIMEOUT_MS = 2500;
  const SPARK_MAX = 24;
  const RESOLVED_KEY = "aegis_resolved_conflicts";

  const TAB_TITLES = {
    files: "Files & Cache",
    sync: "Sync Center",
    cluster: "Cluster & Replicas"
  };

  let autoRefresh = true;
  let timerId = null;
  let activeTab = "files";
  let coordApiUrl = sessionStorage.getItem("aegis_coord_url") || "";
  let bearerToken = sessionStorage.getItem("aegis_token") || "";

  let lastLocalStatus = null;
  let lastRawLocalFiles = [];
  let lastLocalFiles = [];
  let lastLocalQueue = [];
  let lastClusterStatus = null;
  let lastClusterFiles = [];
  let lastClusterNodes = [];
  let lastClusterEvents = [];
  let clusterReachable = false;

  let pingHistory = [];
  let searchQuery = "";
  let cacheFilter = "ALL";
  let clusterFileFilter = "ALL";
  let queueFilter = "ALL";
  let eventFilter = "ALL";
  let focusedNodeId = "";
  let toastTimer = null;
  let resolveState = null;

  const $ = (id) => document.getElementById(id);

  function loadResolvedConflicts() {
    try {
      const raw = localStorage.getItem(RESOLVED_KEY);
      const arr = raw ? JSON.parse(raw) : [];
      return new Set(Array.isArray(arr) ? arr : []);
    } catch (_) {
      return new Set();
    }
  }

  function markConflictResolved(opId) {
    if (!opId) return;
    const set = loadResolvedConflicts();
    set.add(opId);
    try {
      localStorage.setItem(RESOLVED_KEY, JSON.stringify(Array.from(set).slice(-200)));
    } catch (_) {}
  }

  function escapeHtml(str) {
    return String(str == null ? "" : str)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }

  function normalizeEpochMs(ts) {
    const n = Number(ts);
    if (!Number.isFinite(n) || n <= 0) return 0;
    return n < 1e11 ? n * 1000 : n;
  }

  function sortNewestFirst(list) {
    return (Array.isArray(list) ? list : []).slice().sort((a, b) => {
      const tb = normalizeEpochMs(b && (b.updated_at_ms || b.updated_at || b.created_at_ms));
      const ta = normalizeEpochMs(a && (a.updated_at_ms || a.updated_at || a.created_at_ms));
      if (tb !== ta) return tb - ta;
      return String((a && a.name) || "").localeCompare(String((b && b.name) || ""));
    });
  }

  function formatBytes(bytes) {
    const n = Number(bytes);
    if (!Number.isFinite(n) || n < 0) return "—";
    if (n === 0) return "0 B";
    const units = ["B", "KiB", "MiB", "GiB", "TiB"];
    const idx = Math.min(Math.floor(Math.log(n) / Math.log(1024)), units.length - 1);
    const val = n / Math.pow(1024, idx);
    return (idx === 0 ? val.toFixed(0) : val.toFixed(val >= 100 ? 0 : 1)) + " " + units[idx];
  }

  function formatTime(ms) {
    const n = normalizeEpochMs(ms);
    if (n <= 0) return "—";
    return new Date(n).toLocaleTimeString([], {
      hour: "2-digit",
      minute: "2-digit",
      second: "2-digit",
      hour12: false
    });
  }

  function formatAge(ms) {
    const n = normalizeEpochMs(ms);
    if (n <= 0) return "never";
    const diffSec = Math.max(0, Math.round((Date.now() - n) / 1000));
    if (diffSec < 60) return diffSec + "s ago";
    const mins = Math.floor(diffSec / 60);
    const secs = diffSec % 60;
    return mins + "m " + secs + "s ago";
  }

  function showToast(msg) {
    const el = $("toast");
    if (!el) return;
    el.textContent = msg;
    el.classList.remove("hidden");
    if (toastTimer) clearTimeout(toastTimer);
    toastTimer = setTimeout(() => {
      el.classList.add("hidden");
    }, 1800);
  }

  function matchesSearch(parts) {
    if (!searchQuery) return true;
    const hay = parts.join(" ").toLowerCase();
    return hay.indexOf(searchQuery) !== -1;
  }

  function shortHash(sha) {
    if (!sha) return '<span class="muted-xs">—</span>';
    const clean = String(sha);
    const preview = clean.length > 14 ? clean.slice(0, 12) + "…" : clean;
    return (
      '<button type="button" class="hash-chip" title="Copy full SHA-256: ' +
      escapeHtml(clean) +
      '" data-copy="' +
      escapeHtml(clean) +
      '" data-copy-label="SHA-256">' +
      escapeHtml(preview) +
      "</button>"
    );
  }

  function statusTagHtml(value, customLabel) {
    const v = String(value || "UNKNOWN").toUpperCase();
    let cls = "status-neutral";
    if (
      v === "ONLINE" || v === "OK" || v === "VALID" || v === "HEALTHY" ||
      v === "SYNCED" || v === "REPAIR_DONE" || v === "IN SYNC" || v === "LIVE"
    ) {
      cls = "status-ok";
    } else if (
      v === "PENDING" || v === "PENDING_LOCAL" || v === "PENDING_SYNC" ||
      v === "STALE_UNVERIFIED" || v === "DEGRADED" || v === "OUTDATED"
    ) {
      cls = "status-warn";
    } else if (
      v === "OFFLINE" || v === "CONFLICT" || v === "FILE_CONFLICT" ||
      v === "UNAVAILABLE" || v === "FAILED" || v === "NODE_OFFLINE" || v === "UNREACHABLE"
    ) {
      cls = "status-err";
    } else if (
      v === "IN_FLIGHT" || v === "SYNCING" || v === "FILE_UPDATED" || v === "INVALIDATED" ||
      v === "FILE_COMMIT" || v === "CALLBACK_BREAK"
    ) {
      cls = "status-info";
    }
    const label = customLabel || (v === "STALE_UNVERIFIED" ? "STALE_UNVERIFIED" : v);
    let titleAttr = "";
    if (v === "STALE_UNVERIFIED") {
      titleAttr = ' title="Cached locally while offline — may be outdated relative to server"';
    } else if (v === "PENDING_LOCAL" || v === "PENDING_SYNC") {
      titleAttr = ' title="Saved locally in pending/ — auto-syncs to Coordinator on reconnect"';
    }
    return (
      '<span class="status-tag ' + cls + '"' + titleAttr + ">" +
      '<span class="status-dot"></span>' +
      escapeHtml(label) +
      "</span>"
    );
  }

  function fileCellHtml(name) {
    const isConflict = String(name || "").indexOf(".conflict-") !== -1;
    const tag = isConflict
      ? '<span class="status-tag status-err" style="padding:1px 5px;font-size:9.5px">CONFLICT COPY</span>'
      : "";
    return (
      '<span class="file-cell">' +
      '<span class="file-name-main">' + escapeHtml(name) + "</span>" +
      tag +
      "</span>"
    );
  }

  async function fetchJson(url, withAuth) {
    const controller = new AbortController();
    const tid = setTimeout(() => controller.abort(), FETCH_TIMEOUT_MS);
    const headers = {};
    if (withAuth && bearerToken) {
      headers["Authorization"] = "Bearer " + bearerToken;
    }
    try {
      const res = await fetch(url, {
        method: "GET",
        headers,
        cache: "no-store",
        signal: controller.signal
      });
      if (!res.ok) {
        throw new Error("HTTP " + res.status);
      }
      return await res.json();
    } finally {
      clearTimeout(tid);
    }
  }

  function renderPingSpark() {
    const wrap = $("ping-spark");
    if (!wrap) return;
    const bars = [];
    const pad = Math.max(0, SPARK_MAX - pingHistory.length);
    for (let i = 0; i < pad; i++) {
      bars.push('<span class="ping-bar"></span>');
    }
    for (let i = 0; i < pingHistory.length; i++) {
      const ok = pingHistory[i];
      bars.push('<span class="ping-bar ' + (ok ? "bar-ok" : "bar-err") + '"></span>');
    }
    wrap.innerHTML = bars.join("");
  }

  function renderLocalStatus(status) {
    lastLocalStatus = status;
    const isOnline = status.state === "ONLINE";

    pingHistory.push(isOnline);
    if (pingHistory.length > SPARK_MAX) {
      pingHistory.shift();
    }
    renderPingSpark();

    $("hdr-client-id").textContent = status.client_id || "unknown";
    const endpoint = (status.coord_host || "coordinator") + ":" + (status.coord_port || 9000);
    $("hdr-endpoint").textContent = endpoint;

    const badge = $("hdr-state-badge");
    badge.className = "status-tag " + (isOnline ? "status-ok" : "status-err");
    badge.innerHTML =
      '<span class="status-dot' + (isOnline ? " pulse" : "") + '"></span>' +
      escapeHtml(status.state || "OFFLINE");

    $("hdr-last-ping").textContent =
      status.last_ping_ms > 0 ? formatAge(status.last_ping_ms) : "—";

    $("offline-banner").classList.toggle("hidden", isOnline);

    $("kpi-sync-state").textContent = status.state || "OFFLINE";
    $("kpi-sync-state").className = "metric-num " + (isOnline ? "ink-ok" : "ink-err");
    $("kpi-sync-endpoint").textContent = endpoint;

    if (!coordApiUrl && status.coord_api_url) {
      coordApiUrl = status.coord_api_url;
      $("cfg-coord-url").value = coordApiUrl;
    }
  }

  function isTextEditable(name, sizeBytes) {
    if (Number(sizeBytes || 0) > 262144) return false;
    return /\.(txt|md|json|csv|log|yml|yaml|conf|cfg|sh|c|h|py|js|css|html)$/i.test(String(name || ""));
  }

  function latestPendingByName() {
    const map = new Map();
    for (const op of lastLocalQueue) {
      if (!op || (op.sync_state !== "PENDING" && op.sync_state !== "IN_FLIGHT")) continue;
      if (!map.has(op.file_name)) {
        map.set(op.file_name, op);
      }
    }
    return map;
  }

  function buildLocalRows(files) {
    const cachedList = Array.isArray(files) ? files : [];
    const pendingMap = latestPendingByName();
    const seen = new Set();
    const merged = [];

    for (const f of cachedList) {
      if (!f || !f.name) continue;
      seen.add(f.name);
      const pend = pendingMap.get(f.name);
      if (pend) {
        merged.push({
          name: f.name,
          version: f.version,
          size_bytes: pend.size_bytes,
          cache_state: pend.sync_state === "IN_FLIGHT" ? "SYNCING" : "PENDING_SYNC",
          raw_cache_state: f.cache_state,
          sha256: pend.sha256,
          updated_at_ms: Math.max(normalizeEpochMs(f.updated_at_ms), normalizeEpochMs(pend.created_at_ms)),
          is_pending_only: false,
          has_pending: true,
          pending_op: pend
        });
      } else {
        merged.push({
          ...f,
          raw_cache_state: f.cache_state,
          is_pending_only: false,
          has_pending: false,
          pending_op: null
        });
      }
    }

    for (const [name, pend] of pendingMap.entries()) {
      if (seen.has(name)) continue;
      merged.push({
        name,
        version: Math.max(0, Number(pend.base_version || 0)),
        size_bytes: pend.size_bytes,
        cache_state: pend.sync_state === "IN_FLIGHT" ? "SYNCING" : "PENDING_LOCAL",
        raw_cache_state: pend.sync_state,
        sha256: pend.sha256,
        updated_at_ms: normalizeEpochMs(pend.created_at_ms),
        is_pending_only: true,
        has_pending: true,
        pending_op: pend
      });
    }

    return sortNewestFirst(merged);
  }

  function renderLocalFiles(files) {
    const rawFiles = Array.isArray(files) ? files : [];
    lastRawLocalFiles = rawFiles;
    lastLocalFiles = buildLocalRows(rawFiles);
    const tbody = $("tbody-local-files");

    let validCount = 0;
    let staleCount = 0;
    let totalBytes = 0;
    for (const f of lastLocalFiles) {
      totalBytes += Number(f.size_bytes || 0);
      if (f.cache_state === "VALID") validCount++;
      else staleCount++;
    }

    $("kpi-cache-total").textContent = String(lastLocalFiles.length);
    $("kpi-cache-bytes").textContent = formatBytes(totalBytes);
    $("kpi-cache-valid").textContent = String(validCount);
    $("kpi-cache-stale").textContent = String(staleCount);
    $("tab-files-count").textContent = String(lastLocalFiles.length);
    $("local-files-updated").textContent = formatTime(Date.now());

    const filtered = lastLocalFiles.filter((f) => {
      if (cacheFilter === "VALID" && f.cache_state !== "VALID") return false;
      if (cacheFilter === "STALE" && f.cache_state === "VALID") return false;
      return matchesSearch([f.name, f.cache_state, f.sha256, "v" + f.version]);
    });

    if (filtered.length === 0) {
      tbody.innerHTML =
        '<tr><td colspan="7" class="empty-cell">' +
        (lastLocalFiles.length === 0
          ? "No files cached locally yet. Click Upload File to add your first file."
          : "No cached files match the current filter.") +
        "</td></tr>";
      return;
    }

    tbody.innerHTML = filtered
      .map((f) => {
        const verLabel = f.is_pending_only && Number(f.version) === 0
          ? "pending"
          : (f.has_pending ? "v" + f.version + " + edit" : "v" + f.version);
        const editBtn = isTextEditable(f.name, f.size_bytes)
          ? '<button type="button" class="btn-tbl" data-edit="' + escapeHtml(f.name) + '" title="Edit &amp; re-upload (works offline too)">Edit</button>'
          : "";
        return (
          "<tr>" +
          "<td>" + fileCellHtml(f.name) + "</td>" +
          '<td><span class="ver-tag">' + escapeHtml(verLabel) + "</span></td>" +
          '<td class="num-col mono">' + escapeHtml(formatBytes(f.size_bytes)) + "</td>" +
          "<td>" + statusTagHtml(f.cache_state) + "</td>" +
          "<td>" + shortHash(f.sha256) + "</td>" +
          '<td class="num-col mono muted-xs">' + escapeHtml(formatTime(f.updated_at_ms)) + "</td>" +
          '<td class="num-col"><div class="row-actions">' +
          '<button type="button" class="btn-tbl" data-open="' + escapeHtml(f.name) + '" title="Preview / Open in browser (works offline)">Open</button>' +
          '<button type="button" class="btn-tbl" data-download="' + escapeHtml(f.name) + '" data-nocache="0" title="Download (reads pending edit or Venus cache)">Download</button>' +
          editBtn +
          "</div></td>" +
          "</tr>"
        );
      })
      .join("");
  }

  function renderLocalQueue(queue) {
    lastLocalQueue = Array.isArray(queue) ? queue : [];
    const tbody = $("tbody-queue");

    let pendingCnt = 0;
    let syncedCnt = 0;
    let conflictCnt = 0;
    const conflicts = [];
    const resolvedSet = loadResolvedConflicts();

    for (const op of lastLocalQueue) {
      if (op.sync_state === "PENDING" || op.sync_state === "IN_FLIGHT") pendingCnt++;
      else if (op.sync_state === "SYNCED") syncedCnt++;
      else if (op.sync_state === "CONFLICT" && !resolvedSet.has(op.operation_id)) {
        conflictCnt++;
        conflicts.push(op);
      }
    }

    $("kpi-sync-pending").textContent = String(pendingCnt);
    $("kpi-sync-synced").textContent = String(syncedCnt);
    $("kpi-sync-conflict").textContent = String(conflictCnt);

    const syncCountEl = $("tab-sync-count");
    if (pendingCnt > 0) {
      syncCountEl.textContent = String(pendingCnt);
      syncCountEl.className = "nav-count mono count-warn";
    } else if (conflictCnt > 0) {
      syncCountEl.textContent = conflictCnt + "!";
      syncCountEl.className = "nav-count mono count-err";
    } else {
      syncCountEl.textContent = "0";
      syncCountEl.className = "nav-count mono";
    }

    $("local-queue-updated").textContent = formatTime(Date.now());

    /* Render Conflict Preservation Callout */
    const callout = $("conflict-callout");
    if (conflicts.length > 0) {
      callout.classList.remove("hidden");
      $("conflict-callout-count").textContent =
        conflicts.length + (conflicts.length === 1 ? " CONFLICT" : " CONFLICTS");
      $("conflict-list").innerHTML = conflicts
        .map((c) => {
          const note = c.conflict_note || "conflict copy saved";
          const resolveBtn = c.conflict_note
            ? '<button type="button" class="btn btn-xs" data-resolve="' + escapeHtml(c.operation_id) + '">Resolve\u2026</button>'
            : "";
          return (
            '<div class="conflict-item">' +
            '<div class="conflict-item-main">' +
            '<span class="mono"><strong>' + escapeHtml(c.file_name) + "</strong></span>" +
            '<span class="ver-tag">base v' + escapeHtml(c.base_version) + "</span>" +
            '<span class="muted-xs">&rarr; preserved as</span>' +
            '<code>' + escapeHtml(note) + "</code>" +
            "</div>" +
            '<div class="row-actions">' +
            resolveBtn +
            '<button type="button" class="btn btn-xs" data-open="' + escapeHtml(note) + '">Open</button>' +
            '<button type="button" class="btn btn-xs" data-download="' +
            escapeHtml(note) +
            '" data-nocache="0">Download copy</button>' +
            '<button type="button" class="btn btn-xs" data-copy="' +
            escapeHtml(note) +
            '" data-copy-label="Conflict filename">Copy name</button>' +
            "</div>" +
            "</div>"
          );
        })
        .join("");
    } else {
      callout.classList.add("hidden");
    }

    const filtered = lastLocalQueue.filter((op) => {
      if (queueFilter === "PENDING" && op.sync_state !== "PENDING" && op.sync_state !== "IN_FLIGHT") return false;
      if (queueFilter === "SYNCED" && op.sync_state !== "SYNCED") return false;
      if (queueFilter === "CONFLICT" && op.sync_state !== "CONFLICT") return false;
      return matchesSearch([
        op.operation_id, op.op_type, op.file_name, op.sync_state, op.conflict_note
      ]);
    });

    if (filtered.length === 0) {
      tbody.innerHTML =
        '<tr><td colspan="8" class="empty-cell">' +
        (lastLocalQueue.length === 0
          ? "Offline queue is empty (no pending or historical operations)."
          : "No queue entries match the current filter.") +
        "</td></tr>";
      return;
    }

    tbody.innerHTML = filtered
      .map((op) => {
        const shortOp = op.operation_id ? String(op.operation_id).slice(0, 8) + "…" : "—";
        const isResolved = op.sync_state === "CONFLICT" && resolvedSet.has(op.operation_id);
        const note = op.conflict_note
          ? '<div class="row-actions"><span class="mono" style="font-size:12px">' + escapeHtml(op.conflict_note) + "</span>" +
            (op.sync_state === "CONFLICT"
              ? '<button type="button" class="btn-tbl" data-resolve="' + escapeHtml(op.operation_id) + '">' +
                (isResolved ? "View / Resolve" : "Resolve\u2026") + "</button>"
              : "") +
            "</div>"
          : '<span class="muted-xs">—</span>';
        return (
          "<tr>" +
          '<td class="mono muted-xs" title="' + escapeHtml(op.operation_id) + '">' + escapeHtml(shortOp) + "</td>" +
          '<td><span class="ver-tag">' + escapeHtml(op.op_type) + "</span></td>" +
          "<td>" + fileCellHtml(op.file_name) + "</td>" +
          '<td><span class="ver-tag">v' + escapeHtml(op.base_version) + "</span></td>" +
          '<td class="num-col mono">' + escapeHtml(formatBytes(op.size_bytes)) + "</td>" +
          "<td>" + statusTagHtml(op.sync_state) + "</td>" +
          "<td>" + note + "</td>" +
          '<td class="num-col mono muted-xs">' + escapeHtml(formatTime(op.created_at_ms)) + "</td>" +
          "</tr>"
        );
      })
      .join("");
  }

  function renderClusterFiles(files) {
    lastClusterFiles = sortNewestFirst(files);
    const tbody = $("tbody-cluster-files");
    const cacheByName = new Map(lastLocalFiles.map((f) => [f.name, f]));

    $("kpi-cluster-files").textContent = String(lastClusterFiles.length);
    $("cluster-files-status").className = "status-tag status-ok";
    $("cluster-files-status").innerHTML = '<span class="status-dot"></span>LIVE';

    const filtered = lastClusterFiles.filter((f) => {
      if (clusterFileFilter === "HEALTHY" && String(f.health).toUpperCase() !== "HEALTHY") return false;
      if (clusterFileFilter === "DEGRADED" && String(f.health).toUpperCase() === "HEALTHY") return false;
      if (clusterFileFilter === "CONFLICT" && String(f.name).indexOf(".conflict-") === -1) return false;
      const reps = Array.isArray(f.replicas) ? f.replicas.join(" ") : "";
      return matchesSearch([f.name, f.health, reps, f.sha256, "v" + f.version]);
    });

    if (filtered.length === 0) {
      tbody.innerHTML =
        '<tr><td colspan="8" class="empty-cell">' +
        (lastClusterFiles.length === 0
          ? "No shared files committed on Coordinator yet."
          : "No cluster files match the current filter.") +
        "</td></tr>";
      return;
    }

    const isOnline = !!(lastLocalStatus && lastLocalStatus.state === "ONLINE");

    tbody.innerHTML = filtered
      .map((f) => {
        const reps = Array.isArray(f.replicas) ? f.replicas : [];
        const repChips =
          reps.length > 0
            ? '<div class="replica-chips">' +
              reps.map((r) => '<span class="node-chip">' + escapeHtml(r) + "</span>").join("") +
              "</div>"
            : '<span class="muted-xs">none</span>';

        const cached = cacheByName.get(f.name);
        let localStatus = '<span class="muted-xs">Not cached</span>';
        if (cached) {
          if (cached.cache_state === "VALID" && Number(cached.version) === Number(f.version)) {
            localStatus = statusTagHtml("IN SYNC", "IN SYNC v" + cached.version);
          } else if (Number(cached.version) !== Number(f.version)) {
            localStatus = statusTagHtml("OUTDATED", "v" + cached.version + " \u2192 v" + f.version);
          } else {
            localStatus = statusTagHtml(cached.cache_state);
          }
        }

        const editBtn = isTextEditable(f.name, f.size_bytes)
          ? '<button type="button" class="btn-tbl" data-edit="' + escapeHtml(f.name) + '" title="Edit &amp; upload new version">Edit</button>'
          : "";

        return (
          "<tr>" +
          "<td>" + fileCellHtml(f.name) + "</td>" +
          '<td><span class="ver-tag">v' + escapeHtml(f.version) + "</span></td>" +
          '<td class="num-col mono">' + escapeHtml(formatBytes(f.size_bytes)) + "</td>" +
          "<td>" + statusTagHtml(f.health) + "</td>" +
          "<td>" + repChips + "</td>" +
          "<td>" + localStatus + "</td>" +
          "<td>" + shortHash(f.sha256) + "</td>" +
          '<td class="num-col"><div class="row-actions">' +
          '<button type="button" class="btn-tbl" data-open="' + escapeHtml(f.name) + '" title="Open / Preview in browser (PDF, TXT, images)">Open</button>' +
          '<button type="button" class="btn-tbl" data-download="' + escapeHtml(f.name) + '" data-nocache="0" title="Smart download (Venus cache or Storage)">Download</button>' +
          '<button type="button" class="btn-tbl" data-download="' + escapeHtml(f.name) + '" data-nocache="1"' +
          (isOnline ? "" : " disabled") +
          ' title="Force uncached download via Coordinator &amp; Storage (--no-cache)">Origin</button>' +
          editBtn +
          "</div></td>" +
          "</tr>"
        );
      })
      .join("");
  }

  function renderTopologySvg() {
    const svg = $("topology-svg");
    if (!svg) return;

    const clientId = (lastLocalStatus && lastLocalStatus.client_id) || "venus-client";
    const clientOnline = !!(lastLocalStatus && lastLocalStatus.state === "ONLINE");
    const coordOk = clusterReachable && lastClusterStatus && lastClusterStatus.coordinator === "OK";
    const totalFiles = lastClusterStatus ? Number(lastClusterStatus.total_files || 0) : lastClusterFiles.length;
    const degraded = lastClusterStatus ? Number(lastClusterStatus.degraded_files || 0) : 0;

    const nodes =
      lastClusterNodes.length > 0
        ? lastClusterNodes
        : [
            { node_id: "storage-1", address: ":9101", status: "UNKNOWN", free_bytes: 0 },
            { node_id: "storage-2", address: ":9102", status: "UNKNOWN", free_bytes: 0 },
            { node_id: "storage-3", address: ":9103", status: "UNKNOWN", free_bytes: 0 }
          ];

    const filesCountByNode = new Map();
    for (const f of lastClusterFiles) {
      const reps = Array.isArray(f.replicas) ? f.replicas : [];
      for (const id of reps) {
        filesCountByNode.set(id, (filesCountByNode.get(id) || 0) + 1);
      }
    }

    const parts = [];

    /* Wire: Client -> Coordinator */
    const linkColor = clientOnline ? "var(--ok-dot)" : "var(--err-dot)";
    const linkClass = clientOnline ? "topo-wire-live" : "";
    const linkDash = clientOnline ? "" : ' stroke-dasharray="4 4"';
    parts.push(
      '<line x1="168" y1="135" x2="232" y2="135" stroke="' + linkColor + '" stroke-width="2" class="' +
      linkClass + '"' + linkDash + "/>"
    );
    parts.push(
      '<text x="200" y="124" text-anchor="middle" fill="' + linkColor +
      '" font-family="var(--mono)" font-size="9.5" font-weight="600">' +
      (clientOnline ? "OP_PING" : "PARTITION") + "</text>"
    );
    if (!clientOnline) {
      parts.push(
        '<circle cx="200" cy="135" r="8" fill="var(--err-bg)" stroke="var(--err-dot)" stroke-width="1.5"/>' +
        '<path d="M197 132L203 138M203 132L197 138" stroke="var(--err-dot)" stroke-width="1.6" stroke-linecap="round"/>'
      );
    }

    /* Wires + Storage Nodes */
    const ySlots = nodes.length === 1 ? [135] : nodes.length === 2 ? [80, 190] : [48, 135, 222];
    nodes.slice(0, 4).forEach((n, idx) => {
      const cy = ySlots[idx] != null ? ySlots[idx] : 48 + idx * 72;
      const isOnline = n.status === "ONLINE";
      const isOffline = n.status === "OFFLINE";
      const isFocused = focusedNodeId === n.node_id;
      const wColor = !coordOk ? "var(--topo-wire)" : isOnline ? "var(--ok-dot)" : isOffline ? "var(--err-dot)" : "var(--topo-wire)";
      const wClass = coordOk && isOnline ? "topo-wire-live" : "";
      const wDash = isOffline ? ' stroke-dasharray="3 4"' : "";

      parts.push(
        '<path d="M 382 135 C 420 135, 422 ' + cy + ", 456 " + cy + '" fill="none" stroke="' +
        wColor + '" stroke-width="' + (isFocused ? "2.4" : "1.75") + '" class="' + wClass + '"' + wDash + "/>"
      );

      const repCnt = filesCountByNode.get(n.node_id) || 0;
      const boxStroke = isFocused
        ? "var(--accent)"
        : isOffline
        ? "var(--err-dot)"
        : isOnline
        ? "var(--border-strong)"
        : "var(--border)";
      const dotColor = isOnline ? "var(--ok-dot)" : isOffline ? "var(--err-dot)" : "var(--ink-3)";
      const subText = isOffline
        ? "OFFLINE (3 misses)"
        : isOnline
        ? repCnt + " replica(s) \u00b7 " + formatBytes(n.free_bytes)
        : "Telemetry paused";

      parts.push(
        '<g class="topo-node topo-node-clickable" data-focus-node="' + escapeHtml(n.node_id) + '">' +
        '<rect class="topo-rect" x="456" y="' + (cy - 30) + '" width="166" height="60" rx="6" fill="var(--topo-node-bg)" stroke="' +
        boxStroke + '" stroke-width="' + (isFocused ? "2" : "1.25") + '"/>' +
        '<circle cx="472" cy="' + (cy - 10) + '" r="4" fill="' + dotColor + '"/>' +
        '<text x="483" y="' + (cy - 6) + '" fill="var(--ink)" font-family="var(--mono)" font-size="12" font-weight="700">' +
        escapeHtml(n.node_id) + "</text>" +
        '<text x="470" y="' + (cy + 14) + '" fill="' + (isOffline ? "var(--err)" : "var(--ink-3)") +
        '" font-family="var(--mono)" font-size="10">' + escapeHtml(subText) + "</text>" +
        "</g>"
      );
    });

    /* Client Node (Left) */
    const cStroke = clientOnline ? "var(--border-strong)" : "var(--err-dot)";
    const cDot = clientOnline ? "var(--ok-dot)" : "var(--err-dot)";
    parts.push(
      '<g class="topo-node">' +
      '<rect x="18" y="92" width="150" height="86" rx="6" fill="var(--topo-node-bg)" stroke="' + cStroke + '" stroke-width="1.4"/>' +
      '<text x="32" y="112" fill="var(--ink-3)" font-family="var(--mono)" font-size="9.5" font-weight="600">VENUS CLIENT</text>' +
      '<circle cx="152" cy="108" r="4" fill="' + cDot + '"/>' +
      '<text x="32" y="135" fill="var(--ink)" font-family="var(--mono)" font-size="13" font-weight="700">' +
      escapeHtml(clientId) + "</text>" +
      '<text x="32" y="155" fill="var(--ink-3)" font-family="var(--mono)" font-size="10">Cache: ' +
      escapeHtml(String(lastLocalFiles.length)) + " \u00b7 Queue: " +
      escapeHtml(String(lastLocalQueue.filter((q) => q.sync_state === "PENDING" || q.sync_state === "IN_FLIGHT").length)) +
      "</text>" +
      '<text x="32" y="169" fill="' + (clientOnline ? "var(--ok)" : "var(--err)") +
      '" font-family="var(--mono)" font-size="9.5" font-weight="600">' +
      (clientOnline ? "ONLINE" : "OFFLINE (LOCAL ONLY)") + "</text>" +
      "</g>"
    );

    /* Coordinator Node (Center) */
    const vStroke = coordOk ? (degraded > 0 ? "var(--warn-dot)" : "var(--accent)") : "var(--err-dot)";
    const vDot = coordOk ? (degraded > 0 ? "var(--warn-dot)" : "var(--ok-dot)") : "var(--err-dot)";
    parts.push(
      '<g class="topo-node">' +
      '<rect x="232" y="84" width="150" height="102" rx="6" fill="var(--topo-node-bg)" stroke="' + vStroke + '" stroke-width="1.6"/>' +
      '<text x="246" y="105" fill="var(--ink-3)" font-family="var(--mono)" font-size="9.5" font-weight="600">VICE COORDINATOR</text>' +
      '<circle cx="366" cy="101" r="4" fill="' + vDot + '"/>' +
      '<text x="246" y="128" fill="var(--ink)" font-family="var(--mono)" font-size="13" font-weight="700">coordinator</text>' +
      '<text x="246" y="147" fill="var(--ink-3)" font-family="var(--mono)" font-size="10">RPC :9000 \u00b7 API :8080</text>' +
      '<text x="246" y="164" fill="var(--ink-2)" font-family="var(--mono)" font-size="10">' +
      (coordOk ? escapeHtml(totalFiles + " files \u00b7 " + degraded + " degraded") : "Unreachable") +
      "</text>" +
      '<text x="246" y="178" fill="' + (coordOk ? "var(--ok)" : "var(--err)") +
      '" font-family="var(--mono)" font-size="9.5" font-weight="600">' +
      (coordOk ? (degraded > 0 ? "SELF-HEALING" : "HEALTHY \u00b7 WAL") : "DISCONNECTED") + "</text>" +
      "</g>"
    );

    svg.innerHTML = parts.join("");
  }

  function renderReplicaMatrix() {
    const thead = $("replica-matrix-head");
    const tbody = $("replica-matrix-body");
    const clearBtn = $("btn-clear-node-focus");
    if (!thead || !tbody) return;

    clearBtn.classList.toggle("hidden", !focusedNodeId);

    const nodes =
      lastClusterNodes.length > 0
        ? lastClusterNodes
        : [
            { node_id: "storage-1", status: "UNKNOWN" },
            { node_id: "storage-2", status: "UNKNOWN" },
            { node_id: "storage-3", status: "UNKNOWN" }
          ];

    thead.innerHTML =
      "<tr><th>File</th>" +
      nodes
        .map((n) => {
          const shortId = String(n.node_id).replace(/^storage-/, "s");
          const dot = n.status === "ONLINE" ? "dot-ok" : n.status === "OFFLINE" ? "dot-err" : "dot-neutral";
          return (
            '<th class="center-col" title="' + escapeHtml(n.node_id + " (" + n.status + ")") + '">' +
            '<span class="mini-dot ' + dot + '" style="margin-right:4px"></span>' +
            escapeHtml(shortId) +
            "</th>"
          );
        })
        .join("") +
      '<th class="num-col">RF</th></tr>';

    if (!clusterReachable) {
      tbody.innerHTML =
        '<tr><td colspan="' + (nodes.length + 2) + '" class="empty-cell">Coordinator telemetry offline.</td></tr>';
      return;
    }

    const filtered = lastClusterFiles.filter((f) =>
      matchesSearch([f.name, (f.replicas || []).join(" "), f.health])
    );

    if (filtered.length === 0) {
      tbody.innerHTML =
        '<tr><td colspan="' + (nodes.length + 2) + '" class="empty-cell">No replicated files yet.</td></tr>';
      return;
    }

    tbody.innerHTML = filtered
      .map((f) => {
        const repSet = new Set(Array.isArray(f.replicas) ? f.replicas : []);
        const dim = focusedNodeId && !repSet.has(focusedNodeId);
        let onlineReps = 0;

        const cells = nodes
          .map((n) => {
            const has = repSet.has(n.node_id);
            if (!has) {
              return '<td class="slot-cell"><span class="rep-slot rep-slot-empty">&mdash;</span></td>';
            }
            const online = n.status === "ONLINE";
            if (online) onlineReps++;
            return (
              '<td class="slot-cell"><span class="rep-slot ' +
              (online ? "rep-slot-ok" : "rep-slot-err") +
              '" title="' + escapeHtml(n.node_id + (online ? ": ONLINE replica" : ": OFFLINE node")) + '">' +
              (online ? "R" : "!") +
              "</span></td>"
            );
          })
          .join("");

        const rfCls = onlineReps >= 2 ? "ink-ok" : onlineReps === 1 ? "ink-warn" : "ink-err";
        return (
          '<tr class="' + (dim ? "matrix-row-dim" : "") + '">' +
          '<td class="mono" style="font-size:12px"><strong>' + escapeHtml(f.name) +
          '</strong> <span class="muted-xs">v' + escapeHtml(f.version) + "</span></td>" +
          cells +
          '<td class="num-col mono ' + rfCls + '"><strong>' + onlineReps + "/2</strong></td>" +
          "</tr>"
        );
      })
      .join("");
  }

  function renderClusterNodes() {
    const grid = $("nodes-grid");
    const filesByNode = new Map();
    for (const f of lastClusterFiles) {
      const reps = Array.isArray(f.replicas) ? f.replicas : [];
      for (const nodeId of reps) {
        if (!filesByNode.has(nodeId)) filesByNode.set(nodeId, []);
        filesByNode.get(nodeId).push(f.name + " v" + f.version);
      }
    }

    if (lastClusterNodes.length === 0) {
      grid.innerHTML = '<div class="empty-cell">No Storage Nodes registered with Coordinator yet.</div>';
      return;
    }

    grid.innerHTML = lastClusterNodes
      .map((n) => {
        const online = n.status === "ONLINE";
        const hosted = filesByNode.get(n.node_id) || [];
        const focused = focusedNodeId === n.node_id;
        const hostedHtml =
          hosted.length > 0
            ? hosted.map((name) => '<span class="node-chip">' + escapeHtml(name) + "</span>").join("")
            : '<span class="muted-xs">No replicas assigned</span>';
        return (
          '<article class="node-card ' +
          (online ? "node-online" : "node-offline") +
          (focused ? " node-focused" : "") +
          '" data-focus-node="' + escapeHtml(n.node_id) + '">' +
          '<div class="node-head">' +
          '<span class="node-title mono">' + escapeHtml(n.node_id) + "</span>" +
          statusTagHtml(n.status) +
          "</div>" +
          '<div class="node-meta">' +
          '<div>Endpoint<strong class="mono">' + escapeHtml(n.address) + "</strong></div>" +
          '<div>Free Capacity<strong class="mono">' + escapeHtml(formatBytes(n.free_bytes)) + "</strong></div>" +
          '<div>Last Heartbeat<strong class="mono">' + escapeHtml(formatTime(n.last_seen_ms)) + "</strong></div>" +
          '<div>Heartbeat Age<strong class="mono">' + escapeHtml(formatAge(n.last_seen_ms)) + "</strong></div>" +
          "</div>" +
          '<div class="node-files">' +
          '<span class="micro-label">HOSTED REPLICAS (' + hosted.length + ")</span>" +
          '<div class="node-files-list">' + hostedHtml + "</div>" +
          "</div>" +
          "</article>"
        );
      })
      .join("");
  }

  function renderClusterEvents() {
    const evTbody = $("tbody-events");
    const newestFirst = lastClusterEvents.slice().reverse();

    const filtered = newestFirst.filter((ev) => {
      const t = String(ev.event_type || "").toUpperCase();
      if (eventFilter === "REPAIR" && t.indexOf("NODE") === -1 && t.indexOf("REPAIR") === -1) return false;
      if (eventFilter === "CONFLICT" && t.indexOf("CONFLICT") === -1) return false;
      if (eventFilter === "FILE" && t.indexOf("FILE") === -1 && t.indexOf("CALLBACK") === -1) return false;
      const fname = ev.file && ev.file.name ? ev.file.name : "";
      return matchesSearch([ev.event_type, ev.origin_client_id, fname, ev.detail]);
    });

    $("events-count-label").textContent = filtered.length + " / " + lastClusterEvents.length + " event(s)";

    if (filtered.length === 0) {
      evTbody.innerHTML =
        '<tr><td colspan="5" class="empty-cell">' +
        (lastClusterEvents.length === 0
          ? "No cluster events in Coordinator ring buffer yet (buffer resets cleanly on Coordinator restart)."
          : "No events match the current filter.") +
        "</td></tr>";
      return;
    }

    evTbody.innerHTML = filtered
      .map((ev) => {
        const fileCol =
          ev.file && ev.file.name
            ? '<span class="mono"><strong>' + escapeHtml(ev.file.name) +
              '</strong> <span class="ver-tag">v' + escapeHtml(ev.file.version) + "</span></span>"
            : '<span class="muted-xs">—</span>';
        return (
          "<tr>" +
          '<td class="mono muted-xs">' + escapeHtml(formatTime(ev.timestamp_ms)) + "</td>" +
          "<td>" + statusTagHtml(ev.event_type) + "</td>" +
          '<td class="mono">' + escapeHtml(ev.origin_client_id || "coordinator") + "</td>" +
          "<td>" + fileCol + "</td>" +
          "<td>" + escapeHtml(ev.detail || "—") + "</td>" +
          "</tr>"
        );
      })
      .join("");
  }

  function renderClusterOverview(status, nodes, events) {
    clusterReachable = true;
    lastClusterStatus = status;
    lastClusterNodes = Array.isArray(nodes) ? nodes : [];
    lastClusterEvents = Array.isArray(events) ? events : [];

    const alive = Number(status.alive_nodes || 0);
    const offline = Number(status.offline_nodes || 0);
    const totalNodes = alive + offline;
    const degraded = Number(status.degraded_files || 0);

    $("cfg-link-dot").className = "mini-dot dot-ok";
    $("kpi-coord-health").textContent = status.coordinator || "OK";
    $("kpi-coord-health").className = "metric-num ink-ok";
    $("kpi-coord-url-sub").textContent = coordApiUrl;
    $("kpi-nodes-alive").textContent = alive + " / " + totalNodes;
    $("kpi-nodes-alive").className = "metric-num " + (offline > 0 ? "ink-warn" : "ink-ok");
    $("kpi-nodes-offline").textContent =
      offline > 0 ? offline + " node(s) OFFLINE" : "All storage nodes healthy";
    $("kpi-coord-files").textContent = String(status.total_files || 0);
    $("kpi-coord-degraded").textContent = String(degraded);
    $("kpi-coord-degraded").className = "metric-num " + (degraded > 0 ? "ink-warn" : "ink-ok");

    const nodesCountEl = $("tab-nodes-count");
    nodesCountEl.textContent = alive + "/" + totalNodes;
    nodesCountEl.className = "nav-count mono" + (offline > 0 ? " count-warn" : "");

    $("cluster-nodes-updated").textContent = formatTime(Date.now());

    renderTopologySvg();
    renderReplicaMatrix();
    renderClusterNodes();
    renderClusterEvents();
  }

  function renderClusterUnavailable(reason) {
    clusterReachable = false;
    lastClusterStatus = null;
    const isClientOffline = lastLocalStatus && lastLocalStatus.state === "OFFLINE";

    $("cfg-link-dot").className = "mini-dot dot-err";
    $("coord-err-banner").classList.toggle("hidden", isClientOffline);
    $("coord-err-msg").textContent =
      "Cannot reach " + (coordApiUrl || "Coordinator :8080") + " (" + reason + "). Local Files & Sync Center continue operating offline.";

    $("cluster-files-status").className = "status-tag status-err";
    $("cluster-files-status").innerHTML = '<span class="status-dot"></span>OFFLINE';
    $("kpi-cluster-files").textContent = "—";
    $("tbody-cluster-files").innerHTML =
      '<tr><td colspan="8" class="empty-cell">Coordinator unavailable (' +
      escapeHtml(reason) +
      "). Use Local Venus Cache above while offline.</td></tr>";

    $("kpi-coord-health").textContent = "UNREACHABLE";
    $("kpi-coord-health").className = "metric-num ink-err";
    $("kpi-nodes-alive").textContent = "—";
    $("kpi-coord-files").textContent = "—";
    $("kpi-coord-degraded").textContent = "—";
    $("nodes-grid").innerHTML =
      '<div class="empty-cell">Coordinator telemetry is unreachable while offline.</div>';
    $("tbody-events").innerHTML =
      '<tr><td colspan="5" class="empty-cell">Coordinator event stream unavailable while offline.</td></tr>';

    renderTopologySvg();
    renderReplicaMatrix();
  }

  function rerenderFilteredViews() {
    renderLocalQueue(lastLocalQueue);
    renderLocalFiles(lastRawLocalFiles);
    if (clusterReachable) {
      renderClusterFiles(lastClusterFiles);
      renderTopologySvg();
      renderReplicaMatrix();
      renderClusterNodes();
      renderClusterEvents();
    }
  }

  async function refreshAll() {
    try {
      const [status, files, queue] = await Promise.all([
        fetchJson("/local/status", false),
        fetchJson("/local/files", false),
        fetchJson("/local/queue", false)
      ]);
      renderLocalStatus(status);
      renderLocalQueue(queue);
      renderLocalFiles(files);
    } catch (err) {
      const badge = $("hdr-state-badge");
      badge.className = "status-tag status-err";
      badge.innerHTML = '<span class="status-dot"></span>UI ERROR';
    }

    const base = (coordApiUrl || "").replace(/\/+$/, "");
    if (!base || (lastLocalStatus && lastLocalStatus.state === "OFFLINE")) {
      renderClusterUnavailable(
        lastLocalStatus && lastLocalStatus.state === "OFFLINE" ? "client OFFLINE" : "no URL"
      );
    } else {
      try {
        const [cStatus, cFiles, cNodes, cEvents] = await Promise.all([
          fetchJson(base + "/api/status", true),
          fetchJson(base + "/api/files", true),
          fetchJson(base + "/api/nodes", true),
          fetchJson(base + "/api/events", true)
        ]);
        $("coord-err-banner").classList.add("hidden");
        renderClusterFiles(cFiles);
        renderClusterOverview(cStatus, cNodes, cEvents);
      } catch (err) {
        renderClusterUnavailable(err && err.message ? err.message : "network error");
      }
    }

    $("footer-tick").textContent = "Sync: " + formatTime(Date.now());
  }

  function switchTab(target) {
    if (!TAB_TITLES[target]) return;
    activeTab = target;
    $("stage-title").textContent = TAB_TITLES[target];

    document.querySelectorAll(".nav-item").forEach((b) => {
      const active = b.getAttribute("data-tab") === target;
      b.classList.toggle("active", active);
      b.setAttribute("aria-selected", active ? "true" : "false");
    });
    document.querySelectorAll(".tab-panel").forEach((panel) => {
      panel.classList.toggle("active", panel.id === "panel-" + target);
    });
  }

  function applyTheme(theme) {
    const t = theme === "dark" ? "dark" : "light";
    document.documentElement.setAttribute("data-theme", t);
    try {
      localStorage.setItem("aegis_theme", t);
    } catch (_) {}
    $("btn-theme-light").classList.toggle("active", t === "light");
    $("btn-theme-dark").classList.toggle("active", t === "dark");
  }

  function wireSegmentedFilter(containerId, onSelect) {
    const el = $(containerId);
    if (!el) return;
    el.addEventListener("click", (ev) => {
      const btn = ev.target.closest("[data-filter]");
      if (!btn) return;
      el.querySelectorAll(".seg-btn").forEach((b) => b.classList.toggle("active", b === btn));
      onSelect(btn.getAttribute("data-filter"));
      rerenderFilteredViews();
    });
  }

  /* ================= INTERACTIVE UPLOAD, DOWNLOAD & QUICK EDIT ================= */

  let uploadMode = "disk";
  let selectedDiskFile = null;
  let uploadBusy = false;

  function sanitizeFlatName(raw) {
    return String(raw || "")
      .replace(/^.*[\\/]/, "")
      .replace(/["\\;\r\n]/g, "")
      .trim();
  }

  function validateFlatName(name) {
    if (!name) return "Enter a logical filename.";
    if (name.length > 255) return "Filename exceeds 255 characters.";
    if (name === "." || name === ".." || name.indexOf("..") !== -1) {
      return "Filename must not contain '..'.";
    }
    if (/[\\/;"\x00-\x1f\x7f]/.test(name)) {
      return "Flat filename only (cannot contain '/', '\\\\', ';', or quotes).";
    }
    return "";
  }

  function updateUploadContext() {
    const isOnline = !!(lastLocalStatus && lastLocalStatus.state === "ONLINE");
    const ctxBar = $("up-context-bar");
    const ctxText = $("up-context-text");
    const submitBtn = $("btn-submit-upload");
    if (isOnline) {
      ctxBar.className = "up-context up-context-ok";
      ctxBar.querySelector(".status-dot").className = "status-dot dot-ok";
      ctxText.textContent = "ONLINE \u2014 queues to WAL and syncs immediately to RF=2 Storage.";
      if (!uploadBusy) submitBtn.textContent = "Upload & Sync";
    } else {
      ctxBar.className = "up-context up-context-warn";
      ctxBar.querySelector(".status-dot").className = "status-dot dot-warn";
      ctxText.textContent = "OFFLINE \u2014 persists in pending/ + local.db (PENDING) and auto-syncs on reconnect.";
      if (!uploadBusy) submitBtn.textContent = "Queue Offline";
    }

    const name = $("up-name-input").value.trim();
    const hint = $("up-ver-hint");
    if (!name) {
      hint.textContent = "NEW FILE";
      return;
    }
    const pend = latestPendingByName().get(name);
    const cached = lastLocalFiles.find((f) => f.name === name);
    const remote = lastClusterFiles.find((f) => f.name === name);
    if (pend) {
      if (cached && !cached.is_pending_only) {
        hint.textContent = "PENDING EDIT \u00b7 base v" + cached.version + " (queues follow-up)";
      } else {
        hint.textContent = "PENDING NEW FILE (queues follow-up edit)";
      }
    } else if (cached) {
      hint.textContent = "UPDATE \u00b7 base v" + cached.version;
    } else if (remote) {
      hint.textContent = "EXISTS ON SERVER v" + remote.version + " (not cached)";
    } else {
      hint.textContent = "NEW FILE (v1)";
    }
  }

  function setUploadMode(mode) {
    uploadMode = mode === "text" ? "text" : "disk";
    $("up-pane-disk").classList.toggle("hidden", uploadMode !== "disk");
    $("up-pane-text").classList.toggle("hidden", uploadMode !== "text");
    $("upload-mode-switch").querySelectorAll(".seg-btn").forEach((b) => {
      const on = b.getAttribute("data-upmode") === uploadMode;
      b.classList.toggle("active", on);
      b.setAttribute("aria-selected", on ? "true" : "false");
    });
    $("up-error").classList.add("hidden");
  }

  function showUploadError(msg) {
    const el = $("up-error");
    if (!msg) {
      el.classList.add("hidden");
      el.textContent = "";
    } else {
      el.textContent = msg;
      el.classList.remove("hidden");
    }
  }

  function openUploadModal(presetMode, presetName, presetText) {
    uploadBusy = false;
    selectedDiskFile = null;
    $("up-file-input").value = "";
    $("up-drop-title").textContent = "Drop any file here, or click to browse";
    $("up-drop-sub").textContent = "PDF, images, archives, binaries \u2014 up to 50 MiB";
    $("up-name-input").value = presetName || "";
    $("up-text-area").value = presetText || "";
    $("up-text-size").textContent = formatBytes(new Blob([presetText || ""]).size);
    $("up-progress-wrap").classList.add("hidden");
    $("up-progress-fill").style.width = "0%";
    $("btn-submit-upload").disabled = false;
    showUploadError("");
    setUploadMode(presetMode || "disk");
    updateUploadContext();
    $("upload-modal").classList.remove("hidden");
    if (presetMode === "text" && presetName) {
      $("up-text-area").focus();
    } else {
      $("up-name-input").focus();
    }
  }

  function closeUploadModal() {
    if (uploadBusy) return;
    $("upload-modal").classList.add("hidden");
  }

  function handlePickedFile(file) {
    if (!file) return;
    if (file.size > 50 * 1024 * 1024) {
      showUploadError("File exceeds AegisFS 50 MiB limit (" + formatBytes(file.size) + ").");
      return;
    }
    selectedDiskFile = file;
    showUploadError("");
    $("up-drop-title").textContent = file.name;
    $("up-drop-sub").textContent = formatBytes(file.size) + " \u00b7 ready to upload";
    if (!$("up-name-input").value.trim()) {
      $("up-name-input").value = sanitizeFlatName(file.name);
    }
    updateUploadContext();
  }

  function submitUpload() {
    if (uploadBusy) return;
    const dfsName = $("up-name-input").value.trim();
    const err = validateFlatName(dfsName);
    if (err) {
      showUploadError(err);
      return;
    }

    let payload = null;
    if (uploadMode === "disk") {
      if (!selectedDiskFile) {
        showUploadError("Choose or drop a file from disk first.");
        return;
      }
      payload = selectedDiskFile;
    } else {
      payload = new Blob([$("up-text-area").value], { type: "text/plain;charset=utf-8" });
    }

    if (payload.size > 50 * 1024 * 1024) {
      showUploadError("Payload exceeds 50 MiB limit.");
      return;
    }

    uploadBusy = true;
    showUploadError("");
    $("btn-submit-upload").disabled = true;
    $("btn-submit-upload").textContent = "Uploading\u2026";
    $("up-progress-wrap").classList.remove("hidden");
    $("up-progress-fill").style.width = "10%";
    $("up-progress-label").textContent = "Streaming " + formatBytes(payload.size) + "\u2026";

    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/local/upload?name=" + encodeURIComponent(dfsName), true);
    xhr.setRequestHeader("X-Aegis-UI", "1");
    xhr.setRequestHeader("Content-Type", "application/octet-stream");

    xhr.upload.onprogress = (ev) => {
      if (ev.lengthComputable && ev.total > 0) {
        const pct = Math.min(100, Math.round((ev.loaded / ev.total) * 100));
        $("up-progress-fill").style.width = pct + "%";
        $("up-progress-label").textContent =
          pct + "% (" + formatBytes(ev.loaded) + " / " + formatBytes(ev.total) + ")";
      }
    };

    xhr.onload = () => {
      uploadBusy = false;
      $("btn-submit-upload").disabled = false;
      let data = {};
      try {
        data = JSON.parse(xhr.responseText || "{}");
      } catch (_) {}

      if (xhr.status >= 200 && xhr.status < 300) {
        $("up-progress-fill").style.width = "100%";
        $("upload-modal").classList.add("hidden");
        const queuedOffline = data.state === "OFFLINE";
        showToast(
          queuedOffline
            ? "Queued offline (PENDING): " + dfsName
            : "Uploaded " + dfsName + " \u2014 syncing to RF=2 Storage"
        );
        refreshAll();
        setTimeout(refreshAll, 700);
        setTimeout(refreshAll, 1800);
      } else {
        updateUploadContext();
        showUploadError(data.error || "Upload failed (HTTP " + xhr.status + ").");
      }
    };

    xhr.onerror = () => {
      uploadBusy = false;
      $("btn-submit-upload").disabled = false;
      updateUploadContext();
      showUploadError("Local Venus agent connection failed.");
    };

    xhr.send(payload);
  }

  async function downloadFile(name, noCache) {
    const t0 = performance.now();
    showToast((noCache ? "Fetching from Storage: " : "Downloading: ") + name + "\u2026");
    try {
      const url = "/local/download?name=" + encodeURIComponent(name) + (noCache ? "&nocache=1" : "");
      const res = await fetch(url, { method: "GET", cache: "no-store" });
      if (!res.ok) {
        let msg = "HTTP " + res.status;
        try {
          const j = await res.json();
          if (j && j.error) msg = j.error;
        } catch (_) {}
        showToast("Download failed (" + name + "): " + msg);
        return;
      }

      const source = res.headers.get("X-Aegis-Source") || "DOWNLOADED";
      const blob = await res.blob();
      const elapsedMs = Math.max(1, Math.round(performance.now() - t0));

      const objUrl = URL.createObjectURL(blob);
      const a = document.createElement("a");
      a.href = objUrl;
      a.download = name;
      document.body.appendChild(a);
      a.click();
      a.remove();
      setTimeout(() => URL.revokeObjectURL(objUrl), 2500);

      const clusterMeta = lastClusterFiles.find((f) => f.name === name);
      const reps = clusterMeta && Array.isArray(clusterMeta.replicas) && clusterMeta.replicas.length > 0
        ? " [" + clusterMeta.replicas.join(", ") + "]"
        : "";
      let detail = "";
      if (source === "CACHE_HIT") {
        detail = "CACHE_HIT (Local Venus Cache \u00b7 0-RPC)";
      } else if (source === "STALE_UNVERIFIED") {
        detail = "STALE_UNVERIFIED (Offline Local Cache)";
      } else {
        detail = "DOWNLOADED via Coordinator" + reps;
      }
      showToast(name + " \u00b7 " + detail + " \u00b7 " + elapsedMs + " ms");
      refreshAll();
    } catch (err) {
      showToast("Download error: " + (err && err.message ? err.message : "network error"));
    }
  }

  function guessMime(name) {
    const lower = String(name || "").toLowerCase();
    if (/\.(txt|md|log|csv|conf|cfg|sh|c|h|py|js|css|yml|yaml|html)$/.test(lower)) return "text/plain;charset=utf-8";
    if (/\.json$/.test(lower)) return "application/json;charset=utf-8";
    if (/\.pdf$/.test(lower)) return "application/pdf";
    if (/\.png$/.test(lower)) return "image/png";
    if (/\.(jpg|jpeg)$/.test(lower)) return "image/jpeg";
    if (/\.gif$/.test(lower)) return "image/gif";
    if (/\.webp$/.test(lower)) return "image/webp";
    if (/\.svg$/.test(lower)) return "image/svg+xml";
    return "application/octet-stream";
  }

  async function openFile(name) {
    showToast("Opening " + name + "\u2026");
    try {
      const res = await fetch("/local/download?name=" + encodeURIComponent(name), {
        method: "GET",
        cache: "no-store"
      });
      if (!res.ok) {
        let msg = "HTTP " + res.status;
        try {
          const j = await res.json();
          if (j && j.error) msg = j.error;
        } catch (_) {}
        showToast("Cannot open " + name + ": " + msg);
        return;
      }
      const raw = await res.blob();
      const typed = new Blob([raw], { type: guessMime(name) });
      const objUrl = URL.createObjectURL(typed);
      const win = window.open(objUrl, "_blank");
      if (win) {
        try { win.opener = null; } catch (_) {}
        showToast("Opened " + name + " (" + formatBytes(raw.size) + ")");
      } else {
        const a = document.createElement("a");
        a.href = objUrl;
        a.download = name;
        document.body.appendChild(a);
        a.click();
        a.remove();
        showToast("Popup blocked — downloaded " + name + " instead");
      }
      refreshAll();
      setTimeout(() => URL.revokeObjectURL(objUrl), 120000);
    } catch (err) {
      showToast("Open error: " + (err && err.message ? err.message : "network error"));
    }
  }

  async function postUpload(name, blob) {
    const res = await fetch("/local/upload?name=" + encodeURIComponent(name), {
      method: "POST",
      headers: {
        "X-Aegis-UI": "1",
        "Content-Type": "application/octet-stream"
      },
      body: blob
    });
    let body = null;
    try {
      body = await res.json();
    } catch (_) {}
    if (!res.ok || (body && body.ok === false)) {
      throw new Error((body && body.error) || ("HTTP " + res.status));
    }
    return body || { ok: true };
  }

  function showResolveError(msg) {
    const el = $("resolve-error");
    if (!msg) {
      el.textContent = "";
      el.classList.add("hidden");
    } else {
      el.textContent = msg;
      el.classList.remove("hidden");
    }
  }

  function setResolveButtonsDisabled(disabled) {
    $("btn-resolve-keep-server").disabled = disabled;
    $("btn-resolve-keep-mine").disabled = disabled;
    $("btn-resolve-save-merged").disabled = disabled;
  }

  function closeResolveModal() {
    $("resolve-modal").classList.add("hidden");
    showResolveError("");
    resolveState = null;
  }

  async function openResolveModal(opId) {
    const op = lastLocalQueue.find((q) => q.operation_id === opId);
    if (!op || !op.file_name || !op.conflict_note) {
      showToast("Conflict details not found");
      return;
    }

    const targetName = op.file_name;
    const copyName = op.conflict_note;
    resolveState = {
      opId,
      targetName,
      copyName,
      mineBlob: null,
      mineText: "",
      serverBlob: null,
      serverText: "",
      busy: false
    };

    $("resolve-subtitle").textContent = targetName + " vs " + copyName;
    $("resolve-server-label").textContent = "Server: " + targetName;
    $("resolve-mine-label").textContent = "My copy: " + copyName;
    $("resolve-server-meta").textContent = "loading…";
    $("resolve-mine-meta").textContent = "loading…";
    $("resolve-server-pre").textContent = "Loading server version…";
    $("resolve-mine-pre").textContent = "Loading conflict copy…";
    $("resolve-merged-text").value = "";
    $("resolve-merged-size").textContent = "0 B";
    showResolveError("");
    setResolveButtonsDisabled(true);
    $("resolve-modal").classList.remove("hidden");

    const fetchCopy = async (fname, noCache) => {
      const url = "/local/download?name=" + encodeURIComponent(fname) + (noCache ? "&nocache=1" : "");
      const r = await fetch(url, { method: "GET", cache: "no-store" });
      if (!r.ok) {
        let msg = "HTTP " + r.status;
        try {
          const j = await r.json();
          if (j && j.error) msg = j.error;
        } catch (_) {}
        throw new Error(msg);
      }
      return await r.blob();
    };

    const [srvRes, mineRes] = await Promise.allSettled([
      fetchCopy(targetName, true).catch(() => fetchCopy(targetName, false)),
      fetchCopy(copyName, false)
    ]);

    if (!resolveState || resolveState.opId !== opId) return;

    if (srvRes.status === "fulfilled") {
      const b = srvRes.value;
      resolveState.serverBlob = b;
      $("resolve-server-meta").textContent = formatBytes(b.size);
      if (isTextEditable(targetName, b.size)) {
        const txt = await b.text();
        resolveState.serverText = txt;
        $("resolve-server-pre").textContent = txt;
      } else {
        $("resolve-server-pre").textContent =
          "[Binary or >256 KiB file (" + formatBytes(b.size) + ") — preview unavailable; you can still Keep Server Version]";
      }
    } else {
      $("resolve-server-meta").textContent = "unavailable";
      $("resolve-server-pre").textContent = "Could not load server copy (" + (srvRes.reason && srvRes.reason.message ? srvRes.reason.message : "error") + ")";
    }

    if (mineRes.status === "fulfilled") {
      const b = mineRes.value;
      resolveState.mineBlob = b;
      $("resolve-mine-meta").textContent = formatBytes(b.size);
      if (isTextEditable(copyName, b.size)) {
        const txt = await b.text();
        resolveState.mineText = txt;
        $("resolve-mine-pre").textContent = txt;
      } else {
        $("resolve-mine-pre").textContent =
          "[Binary or >256 KiB file (" + formatBytes(b.size) + ") — preview unavailable; you can still Keep My Version]";
      }
    } else {
      $("resolve-mine-meta").textContent = "unavailable";
      $("resolve-mine-pre").textContent = "Could not load conflict copy (" + (mineRes.reason && mineRes.reason.message ? mineRes.reason.message : "error") + ")";
    }

    const initialMerge = resolveState.mineText || resolveState.serverText || "";
    $("resolve-merged-text").value = initialMerge;
    $("resolve-merged-size").textContent = formatBytes(new Blob([initialMerge]).size);
    setResolveButtonsDisabled(false);
    $("btn-resolve-keep-mine").disabled = !resolveState.mineBlob;
  }

  async function openEditTextFile(name) {
    showToast("Opening " + name + "\u2026");
    try {
      const res = await fetch("/local/download?name=" + encodeURIComponent(name), {
        method: "GET",
        cache: "no-store"
      });
      if (!res.ok) {
        showToast("Cannot load " + name + " (HTTP " + res.status + ")");
        return;
      }
      const text = await res.text();
      openUploadModal("text", name, text);
    } catch (err) {
      showToast("Failed to load " + name + " for editing");
    }
  }

  function setupControls() {
    /* Restore saved theme (default: light architectural theme) */
    let savedTheme = "light";
    try {
      savedTheme = localStorage.getItem("aegis_theme") || "light";
    } catch (_) {}
    applyTheme(savedTheme);

    $("btn-theme-light").addEventListener("click", () => applyTheme("light"));
    $("btn-theme-dark").addEventListener("click", () => applyTheme("dark"));

    /* Upload modal wiring */
    $("btn-open-upload").addEventListener("click", () => openUploadModal("disk", "", ""));
    $("btn-close-upload").addEventListener("click", closeUploadModal);
    $("btn-cancel-upload").addEventListener("click", closeUploadModal);
    $("btn-submit-upload").addEventListener("click", submitUpload);

    $("upload-modal").addEventListener("click", (ev) => {
      if (ev.target === $("upload-modal")) closeUploadModal();
    });

    /* Conflict resolve modal wiring */
    $("btn-close-resolve").addEventListener("click", closeResolveModal);
    $("btn-cancel-resolve").addEventListener("click", closeResolveModal);
    $("resolve-modal").addEventListener("click", (ev) => {
      if (ev.target === $("resolve-modal")) closeResolveModal();
    });
    $("resolve-merged-text").addEventListener("input", () => {
      $("resolve-merged-size").textContent = formatBytes(new Blob([$("resolve-merged-text").value]).size);
      showResolveError("");
    });
    $("btn-resolve-keep-server").addEventListener("click", () => {
      if (!resolveState || resolveState.busy) return;
      const target = resolveState.targetName;
      markConflictResolved(resolveState.opId);
      closeResolveModal();
      showToast("Kept authoritative server version of " + target);
      renderLocalQueue(lastLocalQueue);
    });
    $("btn-resolve-keep-mine").addEventListener("click", async () => {
      if (!resolveState || resolveState.busy || !resolveState.mineBlob) return;
      resolveState.busy = true;
      setResolveButtonsDisabled(true);
      showResolveError("");
      try {
        await postUpload(resolveState.targetName, resolveState.mineBlob);
        const target = resolveState.targetName;
        markConflictResolved(resolveState.opId);
        closeResolveModal();
        showToast("Promoted your conflict copy to " + target);
        refreshAll();
      } catch (err) {
        if (resolveState) resolveState.busy = false;
        setResolveButtonsDisabled(false);
        showResolveError(err && err.message ? err.message : "Failed to upload conflict copy");
      }
    });
    $("btn-resolve-save-merged").addEventListener("click", async () => {
      if (!resolveState || resolveState.busy) return;
      resolveState.busy = true;
      setResolveButtonsDisabled(true);
      showResolveError("");
      try {
        const blob = new Blob([$("resolve-merged-text").value], { type: "text/plain;charset=utf-8" });
        await postUpload(resolveState.targetName, blob);
        const target = resolveState.targetName;
        markConflictResolved(resolveState.opId);
        closeResolveModal();
        showToast("Saved merged version of " + target);
        refreshAll();
      } catch (err) {
        if (resolveState) resolveState.busy = false;
        setResolveButtonsDisabled(false);
        showResolveError(err && err.message ? err.message : "Failed to save merged content");
      }
    });

    $("upload-mode-switch").addEventListener("click", (ev) => {
      const btn = ev.target.closest("[data-upmode]");
      if (btn) setUploadMode(btn.getAttribute("data-upmode"));
    });

    $("up-name-input").addEventListener("input", () => {
      showUploadError("");
      updateUploadContext();
    });

    $("up-text-area").addEventListener("input", () => {
      $("up-text-size").textContent = formatBytes(new Blob([$("up-text-area").value]).size);
    });

    const dz = $("up-dropzone");
    const fileInput = $("up-file-input");
    dz.addEventListener("click", () => fileInput.click());
    dz.addEventListener("keydown", (ev) => {
      if (ev.key === "Enter" || ev.key === " ") {
        ev.preventDefault();
        fileInput.click();
      }
    });
    fileInput.addEventListener("change", () => {
      if (fileInput.files && fileInput.files[0]) {
        handlePickedFile(fileInput.files[0]);
      }
    });
    dz.addEventListener("dragover", (ev) => {
      ev.preventDefault();
      dz.classList.add("drop-over");
    });
    dz.addEventListener("dragleave", () => dz.classList.remove("drop-over"));
    dz.addEventListener("drop", (ev) => {
      ev.preventDefault();
      dz.classList.remove("drop-over");
      if (ev.dataTransfer && ev.dataTransfer.files && ev.dataTransfer.files[0]) {
        handlePickedFile(ev.dataTransfer.files[0]);
      }
    });

    /* Tab navigation */
    document.querySelectorAll(".nav-item").forEach((btn) => {
      btn.addEventListener("click", () => switchTab(btn.getAttribute("data-tab")));
    });

    /* Search filter */
    const searchInput = $("global-filter");
    searchInput.addEventListener("input", () => {
      searchQuery = searchInput.value.trim().toLowerCase();
      rerenderFilteredViews();
    });

    /* Segmented filters */
    wireSegmentedFilter("cache-filter", (v) => { cacheFilter = v; });
    wireSegmentedFilter("cluster-file-filter", (v) => { clusterFileFilter = v; });
    wireSegmentedFilter("queue-filter", (v) => { queueFilter = v; });
    wireSegmentedFilter("events-filter", (v) => { eventFilter = v; });

    /* Clear focused storage node filter */
    $("btn-clear-node-focus").addEventListener("click", () => {
      focusedNodeId = "";
      rerenderFilteredViews();
    });

    /* Coordinator API Popover */
    $("cfg-coord-url").value = coordApiUrl;
    $("cfg-token").value = bearerToken;

    const popover = $("cfg-popover");
    const openBtn = $("btn-open-cfg");
    const closePopover = () => {
      popover.classList.add("hidden");
      openBtn.setAttribute("aria-expanded", "false");
    };

    openBtn.addEventListener("click", (ev) => {
      ev.stopPropagation();
      const willOpen = popover.classList.contains("hidden");
      popover.classList.toggle("hidden", !willOpen);
      openBtn.setAttribute("aria-expanded", willOpen ? "true" : "false");
    });

    $("btn-close-cfg").addEventListener("click", closePopover);

    $("btn-save-cfg").addEventListener("click", () => {
      coordApiUrl = $("cfg-coord-url").value.trim();
      bearerToken = $("cfg-token").value.trim();
      sessionStorage.setItem("aegis_coord_url", coordApiUrl);
      sessionStorage.setItem("aegis_token", bearerToken);
      closePopover();
      showToast("Coordinator endpoint applied");
      refreshAll();
    });

    document.addEventListener("click", (ev) => {
      if (!popover.classList.contains("hidden") && !popover.contains(ev.target) && ev.target !== openBtn) {
        closePopover();
      }
    });

    /* Refresh & Auto-poll */
    $("btn-refresh").addEventListener("click", () => {
      refreshAll();
      showToast("Telemetry refreshed");
    });

    $("btn-auto").addEventListener("click", () => {
      autoRefresh = !autoRefresh;
      $("auto-label").textContent = autoRefresh ? "Live 2s" : "Paused";
      $("auto-dot").className = "mini-dot " + (autoRefresh ? "dot-ok pulse" : "dot-neutral");
      $("btn-auto").setAttribute("aria-pressed", autoRefresh ? "true" : "false");
      if (autoRefresh) {
        startTimer();
      } else if (timerId) {
        clearInterval(timerId);
        timerId = null;
      }
    });

    /* Delegated click handlers: open, resolve, download, edit, copy & storage node focus */
    document.addEventListener("click", (ev) => {
      const openFileBtn = ev.target.closest("[data-open]");
      if (openFileBtn) {
        const fname = openFileBtn.getAttribute("data-open");
        if (fname) openFile(fname);
        return;
      }

      const resolveBtn = ev.target.closest("[data-resolve]");
      if (resolveBtn) {
        const opId = resolveBtn.getAttribute("data-resolve");
        if (opId) openResolveModal(opId);
        return;
      }

      const dlBtn = ev.target.closest("[data-download]");
      if (dlBtn) {
        const fname = dlBtn.getAttribute("data-download");
        const noCache = dlBtn.getAttribute("data-nocache") === "1";
        if (fname) downloadFile(fname, noCache);
        return;
      }

      const editBtn = ev.target.closest("[data-edit]");
      if (editBtn) {
        const fname = editBtn.getAttribute("data-edit");
        if (fname) openEditTextFile(fname);
        return;
      }

      const copyBtn = ev.target.closest("[data-copy]");
      if (copyBtn) {
        const value = copyBtn.getAttribute("data-copy");
        const label = copyBtn.getAttribute("data-copy-label") || "Value";
        if (navigator.clipboard && value) {
          navigator.clipboard.writeText(value).then(() => {
            showToast(label + " copied");
          }).catch(() => {});
        }
        return;
      }

      const nodeEl = ev.target.closest("[data-focus-node]");
      if (nodeEl) {
        const nid = nodeEl.getAttribute("data-focus-node");
        focusedNodeId = focusedNodeId === nid ? "" : nid;
        rerenderFilteredViews();
      }
    });

    /* Keyboard shortcuts */
    document.addEventListener("keydown", (ev) => {
      const tag = ev.target && ev.target.tagName ? ev.target.tagName.toLowerCase() : "";
      const typing = tag === "input" || tag === "textarea";

      if (ev.key === "Escape") {
        closePopover();
        closeUploadModal();
        closeResolveModal();
        if (typing && ev.target === searchInput) {
          searchInput.value = "";
          searchQuery = "";
          searchInput.blur();
          rerenderFilteredViews();
        }
        return;
      }
      const modalOpen = !$("upload-modal").classList.contains("hidden") || !$("resolve-modal").classList.contains("hidden");
      if (typing || modalOpen || ev.metaKey || ev.ctrlKey || ev.altKey) return;

      if (ev.key === "1") switchTab("files");
      else if (ev.key === "2") switchTab("sync");
      else if (ev.key === "3") switchTab("cluster");
      else if (ev.key === "u" || ev.key === "U") {
        ev.preventDefault();
        openUploadModal("disk", "", "");
      } else if (ev.key === "/") {
        ev.preventDefault();
        searchInput.focus();
      } else if (ev.key === "r" || ev.key === "R") {
        refreshAll();
        showToast("Telemetry refreshed");
      } else if (ev.key === "t" || ev.key === "T") {
        const cur = document.documentElement.getAttribute("data-theme");
        applyTheme(cur === "dark" ? "light" : "dark");
      }
    });
  }

  function startTimer() {
    if (timerId) clearInterval(timerId);
    timerId = setInterval(() => {
      if (autoRefresh) refreshAll();
    }, POLL_INTERVAL_MS);
  }

  renderPingSpark();
  setupControls();
  const initHash = String(window.location.hash || "").replace(/^#/, "");
  if (TAB_TITLES[initHash]) {
    switchTab(initHash);
  }
  refreshAll();
  startTimer();
})();
