# 02 — System Design: AFS Foundations, Offline Sync & High Availability (C11)

This document details how **AegisFS 2.0** implements **Andrew File System (AFS)** semantics, **Coda-style 5-minute offline synchronization**, and **`RF=2` self-healing storage** in pure **C11**.

---

## 1. Applying AFS Principles (Lecturer Reference Alignment)

| AFS Concept | Classic AFS Definition | AegisFS 2.0 Implementation (C11) |
| :--- | :--- | :--- |
| **Vice (Server Tier)** | Dedicated file servers holding authoritative files, metadata, and namespace | **C Coordinator Daemon** (`aegis-coordinator`: metadata, versions, callback registry, repair orchestration) + **3 C Storage Daemons** (`aegis-storage`) |
| **Venus (Client Tier)** | User-space agent managing local disk cache & RPCs | **C Client Agent** (`aegis-client`: `cache/`, `pending/`, `local.db`, CLI + localhost Web UI bridge) |
| **Whole-File Caching** | Fetch the *entire file* on open/download; serve subsequent reads locally | Client downloads full file (<= 50 MiB), verifies SHA-256, stores atomically in `cache/<file_id>`, and serves subsequent reads locally with zero network round-trips |
| **Callback Promises & Breaks** | Server pledges to notify clients on file change; on write commit, server breaks callbacks to invalidate stale caches | Persistent TCP push connection (`OP_WATCH_EVENTS`): when a client commits a new version, Coordinator pushes `EVENT_FILE_UPDATED` to other connected clients. If push socket drops, clients fall back to `OP_GET_VERSION` polling every **5s** and on reconnect |
| **Session (Close-to-Open) Semantics** | Local edits remain private until closed/flushed; other clients see updates only after commit | Users edit files locally and upload/save via Client Agent; updates become visible globally only after atomic Coordinator SQLite commit + `RF=2` storage confirmation |

---

## 2. Offline Operation & Synchronization (5-Minute Survival)

### 2.1 Real Connectivity State Machine (No Fake Toggles)
- Client Agent's `state_thread` sends `OP_PING` RPC every **3–5 seconds** with a **2000 ms** socket timeout (`SO_RCVTIMEO`/`SO_SNDTIMEO`).
- Socket connect/timeout failure transitions Client state from **`ONLINE`** -> **`OFFLINE`**.
- Successful `OP_PING` transitions **`OFFLINE`** -> **`ONLINE`** and signals the `sync_thread` (`pthread_cond_signal`) to replay `pending_ops`.

### 2.2 Behavior While `ONLINE` vs. `OFFLINE`

| Action | When `ONLINE` | When `OFFLINE` (up to & beyond 300s) |
| :--- | :--- | :--- |
| **Read / Download** | Serve from `cache/` if `cache_state == VALID` & SHA-256 matches; otherwise fetch via `OP_DOWNLOAD_FILE`, verify SHA-256, update `cache/` | Serve from `cache/` (or latest local `pending/` copy). UI & CLI tag response **`STALE_UNVERIFIED` ("may be outdated")**. Uncached files return **`ERR_UNAVAILABLE_OFFLINE`** |
| **Upload / Edit** | Stream via `OP_UPLOAD_FILE` -> Coordinator -> 2 Storage Nodes -> update `cache/` as `SYNCED` | Copy bytes atomically to `pending/<op_id>`, insert `(operation_id, file_name, base_version, sha256, sync_state='PENDING')` into `local.db` |
| **Process Restart** | Reloads valid `cache/` | Both `pending/` files and SQLite `pending_ops` survive restarts intact |

### 2.3 Reconnect Synchronization & Safety Invariants
1. **FIFO Ordering & Single In-Flight Guard:** Queued operations replay strictly in `created_at` order. An operation marked `IN_FLIGHT` is never modified concurrently; at most one pending op per file is active.
2. **Delete-After-Commit Rule:** Client **MUST NOT** delete `pending/<op_id>` until Coordinator returns `OP_STATUS_COMMITTED`, `OP_STATUS_DEDUP`, or `OP_STATUS_CONFLICT`.
3. **Idempotency (`operation_id`):** Every mutation carries a 36-char UUID string `operation_id`. Replaying the same `operation_id` after a timeout returns `OP_STATUS_DEDUP` with the already-committed metadata—never creating duplicate versions.

### 2.4 Version-Based Conflict Resolution
- Inside a single **SQLite `BEGIN IMMEDIATE` transaction**, Coordinator checks `base_version == current_version`:
  - **Match:** Commits `new_version = current_version + 1` (`OP_STATUS_COMMITTED`).
  - **Mismatch (e.g., Client A edited `v1` offline while Client B committed `v2`):** Coordinator keeps `v2` as primary `report.txt`, stores A's bytes under `<stem>.conflict-<client_id>-<unix_ts>.<ext>`, inserts an event, and returns `OP_STATUS_CONFLICT` so **zero edits are lost**.

---

## 3. High Availability, Replication (`RF = 2`) & Self-Healing

- **Whole-File Replication (`RF = 2`) across 3 Storage Nodes:**
  - Coordinator selects 2 distinct `ONLINE` Storage Nodes and streams `OP_PUT_FILE(<file_id>_v<version>, sha256, bytes)`.
  - Both Storage Nodes write `tmp/<uuid>.tmp -> fsync() -> SHA-256 verify -> rename()` to `objects/<file_id>_v<version>.dat` before Coordinator commits SQLite metadata.
- **Heartbeat & Failure Detection:**
  - Storage Nodes send `OP_STORAGE_HB` every **3 seconds** (`node_id`, `listen_addr`, `free_bytes`, `stored_keys` on startup/rejoin).
  - After **3 missed heartbeats (~9–10 seconds)**, Coordinator's `repair_thread` marks the node **`OFFLINE`**.
- **Read Failover:**
  - During `OP_DOWNLOAD_FILE`, if the primary Storage Node times out or returns bytes failing **SHA-256**, Coordinator transparently fails over to the **2nd healthy replica**.
- **Autonomous Self-Healing Worker:**
  - Background `repair_thread` scans `coordinator.db` every **3 seconds** for committed files with `< 2` `ONLINE` replicas.
  - Copies `<file_id>_v<version>.dat` from the healthy replica (`OP_GET_FILE`) to a 3rd `ONLINE` node lacking it (`OP_PUT_FILE`), verifies SHA-256, and updates `replicas` atomically.
  - If `< 2` `ONLINE` Storage Nodes exist in the cluster, marks the file **`DEGRADED`** on the Dashboard until a node recovers.

---

## 4. Security, Cloud Topology & Known Trade-Offs

- **Transport Security (AWS EC2):** OpenSSL TLS (`SSL_CTX` + server cert/CA verification) + shared bearer token in RPC header/handshake between Clients and Coordinator; Storage Nodes sit inside a private AWS VPC subnet restricted by Security Groups.
- **Honest System Limitations:**
  - Uncached files cannot be downloaded while `OFFLINE`.
  - Coordinator is a single control-plane node backed by SQLite WAL (Raft multi-Coordinator HA is Future Work).
  - Losing both replicas of an `RF = 2` file simultaneously prevents recovery.
  - Multi-container testing on 1 EC2 VM proves *process* fault tolerance; multi-EC2 proves *machine* fault tolerance.

---

## 5. Why Every Network Connection in the Architecture Exists

| Connection Link | Port & Protocol | Why It Exists (Design Rationale) | What Happens If You Remove It? |
| :--- | :--- | :--- | :--- |
| **`aegis-client` ↔ `aegis-coordinator`** | `:9000` Custom **32B Binary TCP RPC** (`TLSv1.2+` + Token) | Handles file uploads/downloads (64 KiB streaming), metadata checks, 3s `OP_PING` liveness probes, and `OP_WATCH_EVENTS` callback pushes with exact framing and CRC32 checks. | Clients could not discover file updates, upload/download files, or detect Coordinator reachability. |
| **`aegis-coordinator` ↔ `aegis-storage` (×3)** | `:9101–9103` **Binary TCP RPC** (`PUT`/`GET`/`DELETE`) | Isolates raw file bytes onto 3 independent disks so Coordinator only manages small SQLite metadata while enforcing `RF = 2`, SHA-256 verification, and failover behind the scenes. | Coordinator disk would become a single bottleneck and lose all data if that single disk failed. |
| **`aegis-storage` → `aegis-coordinator`** | `:9000` `OP_STORAGE_HB` every **3 seconds** | Lets Coordinator detect node crashes (`10,000 ms` timeout), check free space, reconcile wiped disks on rejoin, and safely prune obsolete replicas. | Coordinator would not know which Storage Nodes are alive and could never self-heal `RF = 2`. |
| **`ui_http.c` (`:8081`) ↔ Browser** | Localhost **HTTP/1.1 + JSON** (`/local/*` + static HTML/JS/CSS) | Lives inside `aegis-client` on the user's own laptop (no external CDNs) so users can still read cached files and queue edits offline when Wi-Fi/Coordinator is unreachable. | Cutting the network to Coordinator would also kill the user's UI, making 5-minute offline operation impossible in the browser. |
| **Browser → `api_status.c` (`:8080`)** | Read-only **HTTP/HTTPS JSON** (`/api/status`, `/api/files`, `/api/nodes`, `/api/events`) | Opens `coordinator.db` with `SQLITE_OPEN_READONLY` + reads `callbacks.c` ring buffer so the Web UI displays live cluster topology and `RF = 2` placement without locking RPC writers. | Cluster monitoring would require polling over binary RPC or risk stalling live Coordinator transactions. |
