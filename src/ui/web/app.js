(function () {
  "use strict";

  const POLL_INTERVAL_MS = 2000;
  const FETCH_TIMEOUT_MS = 2500;

  let autoRefresh = true;
  let timerId = null;
  let coordApiUrl = sessionStorage.getItem("aegis_coord_url") || "";
  let bearerToken = sessionStorage.getItem("aegis_token") || "";

  let lastLocalStatus = null;
  let lastLocalFiles = [];
  let lastLocalQueue = [];
  let lastClusterFiles = [];
  let lastClusterNodes = [];

  const $ = (id) => document.getElementById(id);

  function escapeHtml(str) {
    return String(str == null ? "" : str)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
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
    const n = Number(ms);
    if (!Number.isFinite(n) || n <= 0) return "—";
    return new Date(n).toLocaleTimeString([], {
      hour: "2-digit",
      minute: "2-digit",
      second: "2-digit",
      hour12: false
    });
  }

  function formatAge(ms) {
    const n = Number(ms);
    if (!Number.isFinite(n) || n <= 0) return "never";
    const diffSec = Math.max(0, Math.round((Date.now() - n) / 1000));
    if (diffSec < 60) return diffSec + "s ago";
    const mins = Math.floor(diffSec / 60);
    const secs = diffSec % 60;
    return mins + "m " + secs + "s ago";
  }

  function shortHash(sha) {
    if (!sha) return "—";
    const clean = String(sha);
    const preview = clean.length > 14 ? clean.slice(0, 12) + "…" : clean;
    return (
      '<button type="button" class="hash-chip" title="Click to copy full SHA-256: ' +
      escapeHtml(clean) +
      '" data-copy="' +
      escapeHtml(clean) +
      '">' +
      escapeHtml(preview) +
      "</button>"
    );
  }

  function badgeHtml(value) {
    const v = String(value || "UNKNOWN").toUpperCase();
    let cls = "badge-neutral";
    if (v === "ONLINE" || v === "OK" || v === "VALID" || v === "HEALTHY" || v === "SYNCED" || v === "REPAIR_DONE") {
      cls = "badge-ok";
    } else if (v === "PENDING" || v === "STALE_UNVERIFIED" || v === "DEGRADED") {
      cls = "badge-warn";
    } else if (v === "OFFLINE" || v === "CONFLICT" || v === "FILE_CONFLICT" || v === "UNAVAILABLE" || v === "FAILED" || v === "NODE_OFFLINE") {
      cls = "badge-err";
    } else if (v === "IN_FLIGHT" || v === "FILE_UPDATED" || v === "INVALIDATED") {
      cls = "badge-info";
    }
    const label = v === "STALE_UNVERIFIED" ? "STALE_UNVERIFIED (may be outdated)" : v;
    return '<span class="badge ' + cls + '">' + escapeHtml(label) + "</span>";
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

  function renderLocalStatus(status) {
    lastLocalStatus = status;
    const isOnline = status.state === "ONLINE";

    $("hdr-client-id").textContent = status.client_id || "unknown";
    $("hdr-state-badge").className = "badge " + (isOnline ? "badge-ok" : "badge-err");
    $("hdr-state-badge").textContent = status.state || "OFFLINE";
    $("hdr-last-ping").textContent =
      status.last_ping_ms > 0 ? formatTime(status.last_ping_ms) + " (" + formatAge(status.last_ping_ms) + ")" : "—";

    $("offline-banner").classList.toggle("hidden", isOnline);

    $("kpi-sync-state").textContent = status.state || "OFFLINE";
    $("kpi-sync-state").className = "kpi-value " + (isOnline ? "text-ok" : "text-err");
    $("kpi-sync-endpoint").textContent =
      (status.coord_host || "coordinator") + ":" + (status.coord_port || 9000);

    if (!coordApiUrl && status.coord_api_url) {
      coordApiUrl = status.coord_api_url;
      $("cfg-coord-url").value = coordApiUrl;
    }
  }

  function renderLocalFiles(files) {
    lastLocalFiles = Array.isArray(files) ? files : [];
    const tbody = $("tbody-local-files");

    let validCount = 0;
    let staleCount = 0;
    for (const f of lastLocalFiles) {
      if (f.cache_state === "VALID") validCount++;
      else staleCount++;
    }

    $("kpi-cache-total").textContent = String(lastLocalFiles.length);
    $("kpi-cache-valid").textContent = String(validCount);
    $("kpi-cache-stale").textContent = String(staleCount);
    $("tab-files-count").textContent = String(lastLocalFiles.length);
    $("local-files-updated").textContent = "Updated " + formatTime(Date.now());

    if (lastLocalFiles.length === 0) {
      tbody.innerHTML = '<tr><td colspan="6" class="empty-cell">No files cached locally yet.</td></tr>';
      return;
    }

    tbody.innerHTML = lastLocalFiles
      .map((f) => {
        return (
          "<tr>" +
          '<td class="mono"><strong>' + escapeHtml(f.name) + "</strong></td>" +
          '<td class="mono">v' + escapeHtml(f.version) + "</td>" +
          "<td>" + escapeHtml(formatBytes(f.size_bytes)) + "</td>" +
          "<td>" + badgeHtml(f.cache_state) + "</td>" +
          "<td>" + shortHash(f.sha256) + "</td>" +
          '<td class="muted">' + escapeHtml(formatTime(f.updated_at_ms)) + "</td>" +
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
    for (const op of lastLocalQueue) {
      if (op.sync_state === "PENDING" || op.sync_state === "IN_FLIGHT") pendingCnt++;
      else if (op.sync_state === "SYNCED") syncedCnt++;
      else if (op.sync_state === "CONFLICT") conflictCnt++;
    }

    $("kpi-sync-pending").textContent = String(pendingCnt);
    $("kpi-sync-synced").textContent = String(syncedCnt);
    $("kpi-sync-conflict").textContent = String(conflictCnt);
    $("tab-sync-count").textContent = String(pendingCnt);
    $("local-queue-updated").textContent = "Updated " + formatTime(Date.now());

    if (lastLocalQueue.length === 0) {
      tbody.innerHTML =
        '<tr><td colspan="8" class="empty-cell">Offline queue is empty (no pending or historical operations).</td></tr>';
      return;
    }

    tbody.innerHTML = lastLocalQueue
      .map((op) => {
        const shortOp = op.operation_id ? String(op.operation_id).slice(0, 8) + "…" : "—";
        const note = op.conflict_note ? '<span class="mono">' + escapeHtml(op.conflict_note) + "</span>" : '<span class="muted">—</span>';
        return (
          "<tr>" +
          '<td class="mono" title="' + escapeHtml(op.operation_id) + '">' + escapeHtml(shortOp) + "</td>" +
          '<td class="mono">' + escapeHtml(op.op_type) + "</td>" +
          '<td class="mono"><strong>' + escapeHtml(op.file_name) + "</strong></td>" +
          '<td class="mono">v' + escapeHtml(op.base_version) + "</td>" +
          "<td>" + escapeHtml(formatBytes(op.size_bytes)) + "</td>" +
          "<td>" + badgeHtml(op.sync_state) + "</td>" +
          "<td>" + note + "</td>" +
          '<td class="muted">' + escapeHtml(formatTime(op.created_at_ms)) + "</td>" +
          "</tr>"
        );
      })
      .join("");
  }

  function renderClusterFiles(files) {
    lastClusterFiles = Array.isArray(files) ? files : [];
    const tbody = $("tbody-cluster-files");
    const cacheByName = new Map(lastLocalFiles.map((f) => [f.name, f]));

    $("kpi-cluster-files").textContent = String(lastClusterFiles.length);
    $("cluster-files-status").className = "badge badge-ok";
    $("cluster-files-status").textContent = "LIVE";

    if (lastClusterFiles.length === 0) {
      tbody.innerHTML = '<tr><td colspan="7" class="empty-cell">No shared files committed on Coordinator yet.</td></tr>';
      return;
    }

    tbody.innerHTML = lastClusterFiles
      .map((f) => {
        const reps = Array.isArray(f.replicas) ? f.replicas : [];
        const repBadges =
          reps.length > 0
            ? '<div class="replica-list">' +
              reps.map((r) => '<span class="badge badge-info">' + escapeHtml(r) + "</span>").join("") +
              "</div>"
            : '<span class="muted">none</span>';

        const cached = cacheByName.get(f.name);
        const localStatus = cached
          ? badgeHtml(cached.cache_state) + ' <span class="muted mono">v' + escapeHtml(cached.version) + "</span>"
          : '<span class="muted">Not cached</span>';

        return (
          "<tr>" +
          '<td class="mono"><strong>' + escapeHtml(f.name) + "</strong></td>" +
          '<td class="mono">v' + escapeHtml(f.version) + "</td>" +
          "<td>" + escapeHtml(formatBytes(f.size_bytes)) + "</td>" +
          "<td>" + badgeHtml(f.health) + "</td>" +
          "<td>" + repBadges + "</td>" +
          "<td>" + localStatus + "</td>" +
          "<td>" + shortHash(f.sha256) + "</td>" +
          "</tr>"
        );
      })
      .join("");
  }

  function renderClusterOverview(status, nodes, events) {
    lastClusterNodes = Array.isArray(nodes) ? nodes : [];
    const evList = Array.isArray(events) ? events : [];

    const alive = Number(status.alive_nodes || 0);
    const offline = Number(status.offline_nodes || 0);
    const totalNodes = alive + offline;

    $("kpi-coord-health").textContent = status.coordinator || "OK";
    $("kpi-coord-health").className = "kpi-value text-ok";
    $("kpi-coord-url-sub").textContent = coordApiUrl;
    $("kpi-nodes-alive").textContent = alive + " / " + totalNodes;
    $("kpi-nodes-offline").textContent = offline > 0 ? offline + " node(s) OFFLINE" : "All storage nodes healthy";
    $("kpi-coord-files").textContent = String(status.total_files || 0);
    $("kpi-coord-degraded").textContent = String(status.degraded_files || 0);
    $("kpi-coord-degraded").className =
      "kpi-value " + (Number(status.degraded_files || 0) > 0 ? "text-warn" : "text-ok");
    $("tab-nodes-count").textContent = alive + "/" + totalNodes;
    $("cluster-nodes-updated").textContent = "Updated " + formatTime(Date.now());

    const filesByNode = new Map();
    for (const f of lastClusterFiles) {
      const reps = Array.isArray(f.replicas) ? f.replicas : [];
      for (const nodeId of reps) {
        if (!filesByNode.has(nodeId)) filesByNode.set(nodeId, []);
        filesByNode.get(nodeId).push(f.name + " (v" + f.version + ")");
      }
    }

    const grid = $("nodes-grid");
    if (lastClusterNodes.length === 0) {
      grid.innerHTML = '<div class="empty-cell">No Storage Nodes registered with Coordinator yet.</div>';
    } else {
      grid.innerHTML = lastClusterNodes
        .map((n) => {
          const online = n.status === "ONLINE";
          const hosted = filesByNode.get(n.node_id) || [];
          const hostedHtml =
            hosted.length > 0
              ? hosted.map((name) => '<span class="pill mono">' + escapeHtml(name) + "</span>").join("")
              : '<span class="muted">No replicas assigned</span>';
          return (
            '<article class="node-card ' + (online ? "node-online" : "node-offline") + '">' +
            '<div class="node-head">' +
            '<span class="node-title mono">' + escapeHtml(n.node_id) + "</span>" +
            badgeHtml(n.status) +
            "</div>" +
            '<div class="node-meta">' +
            '<div>Address<strong class="mono">' + escapeHtml(n.address) + "</strong></div>" +
            "<div>Free Disk<strong>" + escapeHtml(formatBytes(n.free_bytes)) + "</strong></div>" +
            "<div>Last Heartbeat<strong>" + escapeHtml(formatTime(n.last_seen_ms)) + "</strong></div>" +
            "<div>Heartbeat Age<strong>" + escapeHtml(formatAge(n.last_seen_ms)) + "</strong></div>" +
            "</div>" +
            '<div class="node-files">' +
            '<span class="muted">Hosted Replicas (' + hosted.length + "):</span>" +
            '<div class="node-files-list">' + hostedHtml + "</div>" +
            "</div>" +
            "</article>"
          );
        })
        .join("");
    }

    const evTbody = $("tbody-events");
    $("events-count-label").textContent = evList.length + " recent event(s)";
    if (evList.length === 0) {
      evTbody.innerHTML = '<tr><td colspan="5" class="empty-cell">No cluster events recorded yet.</td></tr>';
      return;
    }

    const newestFirst = evList.slice().reverse();
    evTbody.innerHTML = newestFirst
      .map((ev) => {
        const fileCol =
          ev.file && ev.file.name
            ? '<span class="mono">' + escapeHtml(ev.file.name) + " v" + escapeHtml(ev.file.version) + "</span>"
            : '<span class="muted">—</span>';
        return (
          "<tr>" +
          '<td class="muted mono">' + escapeHtml(formatTime(ev.timestamp_ms)) + "</td>" +
          "<td>" + badgeHtml(ev.event_type) + "</td>" +
          '<td class="mono">' + escapeHtml(ev.origin_client_id || "coordinator") + "</td>" +
          "<td>" + fileCol + "</td>" +
          "<td>" + escapeHtml(ev.detail || "—") + "</td>" +
          "</tr>"
        );
      })
      .join("");
  }

  function renderClusterUnavailable(reason) {
    const isClientOffline = lastLocalStatus && lastLocalStatus.state === "OFFLINE";
    $("coord-err-banner").classList.toggle("hidden", isClientOffline);
    $("coord-err-msg").textContent =
      "Cannot reach " + (coordApiUrl || "Coordinator :8080") + " (" + reason + "). Local Files & Sync Center continue working offline.";

    $("cluster-files-status").className = "badge badge-err";
    $("cluster-files-status").textContent = "UNREACHABLE";
    $("kpi-cluster-files").textContent = "—";
    $("tbody-cluster-files").innerHTML =
      '<tr><td colspan="7" class="empty-cell">Coordinator unavailable (' +
      escapeHtml(reason) +
      "). Use Local Venus Cache above while offline.</td></tr>";

    $("kpi-coord-health").textContent = "UNREACHABLE";
    $("kpi-coord-health").className = "kpi-value text-err";
    $("kpi-nodes-alive").textContent = "—";
    $("kpi-coord-files").textContent = "—";
    $("kpi-coord-degraded").textContent = "—";
    $("nodes-grid").innerHTML =
      '<div class="empty-cell">Coordinator telemetry is unreachable while offline.</div>';
    $("tbody-events").innerHTML =
      '<tr><td colspan="5" class="empty-cell">Coordinator event stream unavailable while offline.</td></tr>';
  }

  async function refreshAll() {
    try {
      const [status, files, queue] = await Promise.all([
        fetchJson("/local/status", false),
        fetchJson("/local/files", false),
        fetchJson("/local/queue", false)
      ]);
      renderLocalStatus(status);
      renderLocalFiles(files);
      renderLocalQueue(queue);
    } catch (err) {
      $("hdr-state-badge").className = "badge badge-err";
      $("hdr-state-badge").textContent = "UI ERROR";
    }

    const base = (coordApiUrl || "").replace(/\/+$/, "");
    if (!base || (lastLocalStatus && lastLocalStatus.state === "OFFLINE")) {
      renderClusterUnavailable(lastLocalStatus && lastLocalStatus.state === "OFFLINE" ? "client OFFLINE" : "no URL");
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

    $("footer-tick").textContent = "Last refresh: " + formatTime(Date.now());
  }

  function setupTabs() {
    const buttons = document.querySelectorAll(".tab-btn");
    buttons.forEach((btn) => {
      btn.addEventListener("click", () => {
        const target = btn.getAttribute("data-tab");
        buttons.forEach((b) => {
          const active = b === btn;
          b.classList.toggle("active", active);
          b.setAttribute("aria-selected", active ? "true" : "false");
        });
        document.querySelectorAll(".tab-panel").forEach((panel) => {
          panel.classList.toggle("active", panel.id === "panel-" + target);
        });
      });
    });
  }

  function setupControls() {
    $("cfg-coord-url").value = coordApiUrl;
    $("cfg-token").value = bearerToken;

    $("btn-refresh").addEventListener("click", () => {
      refreshAll();
    });

    $("btn-auto").addEventListener("click", () => {
      autoRefresh = !autoRefresh;
      $("btn-auto").textContent = autoRefresh ? "Auto: 2s" : "Auto: Paused";
      $("btn-auto").setAttribute("aria-pressed", autoRefresh ? "true" : "false");
      if (autoRefresh) {
        startTimer();
      } else if (timerId) {
        clearInterval(timerId);
        timerId = null;
      }
    });

    $("btn-save-cfg").addEventListener("click", () => {
      coordApiUrl = $("cfg-coord-url").value.trim();
      bearerToken = $("cfg-token").value.trim();
      sessionStorage.setItem("aegis_coord_url", coordApiUrl);
      sessionStorage.setItem("aegis_token", bearerToken);
      refreshAll();
    });

    document.addEventListener("click", (ev) => {
      const btn = ev.target.closest("[data-copy]");
      if (!btn || !navigator.clipboard) return;
      const value = btn.getAttribute("data-copy");
      navigator.clipboard.writeText(value).then(() => {
        const prev = btn.textContent;
        btn.textContent = "Copied!";
        setTimeout(() => {
          btn.textContent = prev;
        }, 900);
      }).catch(() => {});
    });
  }

  function startTimer() {
    if (timerId) clearInterval(timerId);
    timerId = setInterval(() => {
      if (autoRefresh) refreshAll();
    }, POLL_INTERVAL_MS);
  }

  setupTabs();
  setupControls();
  refreshAll();
  startTimer();
})();
