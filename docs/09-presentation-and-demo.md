# 09 — Presentation Blueprint (10–12 Min Storyline), UI Screen Guide & Visible RPC Proof

This guide prepares the team for a **cohesive 10–12 minute defense** matching all instructor feedback ([`Góp Ý.txt`](../G%C3%B3p%20%C3%9D.txt)): **logical storytelling**, **architecture & connection rationale**, **screen-by-screen UI walkthrough before interacting**, **explicit requirement mapping**, and **visible RPC proof** (with depth over feature bloat).

---

## 1. The 10–12 Minute Story Arc (Never Jump Straight Into Clicking the Demo!)

| Time | Story Chapter | Speaker Focus | Key Message for Evaluators |
| :---: | :--- | :--- | :--- |
| **0:00–1:30** | **1. Problem & Requirements** | Goal of Topic 6 + AFS reference | Why distributed storage needs: (1) 2+ clients sharing, (2) fast local reads (`whole-file caching` + callbacks), (3) real **5-min (300s) offline survival** without silent conflicts, (4) custom **32B Binary TCP RPC**, and (5) **RF=2 high availability**. |
| **1:30–3:30** | **2. Architecture & Why Every Connection Exists** | Vice/Venus + 3 Storage topology | Explain *why* each arrow exists: `:9000` Binary RPC (`64 KiB` streams + `OP_WATCH_EVENTS`), Coordinator ↔ 3 Storage (`RF=2` + `3s` HB), `:8081` localhost HTTP (so UI stays alive offline), and `:8080` read-only JSON telemetry. Also summarize our 4 Sprints (Contracts → Core RPC → Offline/Callbacks/Repair → E2E/Hardening). |
| **3:30–5:30** | **3. Interface & Screen Walkthrough *(BEFORE Demo!)*** | Walk through every block on the Web UI | Explain **what each screen and UI block is**, **what underlying daemon/RPC state feeds it**, and **which Topic 6 / AFS requirement it satisfies** (table in Section 2 below). |
| **5:30–9:30** | **4. Live Demo + Visible RPC Proof** | 3-act live demo + terminal RPC logs | Prove every claim live while showing **real RPC activity** in terminal logs + sparkline + HTTP source headers (Section 3 & 4 below). |
| **9:30–11:30** | **5. Technical Depth, Limitations & Q&A** | Lock hierarchy, atomicity, honest limits | Summarize how invariants prevent data loss (SQLite `BEGIN IMMEDIATE`, `Delete-After-Commit`, `fsync+rename`, honest limits: single Coordinator -> Raft) and answer deep questions cleanly. |

> **Golden Rule from Instructor Feedback:** Do **not** present disconnected lists of extra features. Stick cleanly to how the architecture satisfies **Topic 6 + AFS**, and only highlight mechanisms everyone on the team can explain down to the code level.

---

## 2. Pre-Demo Interface Walkthrough (Explain Every Screen & Block First!)

Before clicking **Upload** or cutting the network, point to each UI region on `http://localhost:8081` (`Client A`) and state **both its function and the requirement it proves**:

| Screen / UI Block | Exact Purpose & What Data Drives It | Requirement It Satisfies |
| :--- | :--- | :--- |
| **Left Sidebar: `VENUS AGENT` Telemetry Card** | Shows `client_id`, `coordinator:9000`, `ONLINE` / `OFFLINE` badge, and live 24-bar **`OP_PING HEARTBEAT`** strip (`GET /local/status` backed by `state.c` 3s RPC probe). | Proves **real RPC connectivity detection** (`ONLINE` ↔ `OFFLINE`, zero fake UI switch). |
| **Left Sidebar: Tab Rail + `Coordinator API` Popover** | Switches between the **3 Screens** (`Files & Cache`, `Sync Center`, `Cluster & Replicas`) and configures optional Coordinator `:8080` HTTPS URL + Bearer Token. | Separates user file actions (`:8081`) from cluster monitoring (`:8080`). |
| **Top Action Bar** | Global search (`/`), `Live 2s` poller toggle, manual `Refresh` (`R`), `Light`/`Dark` theme, and primary **`Upload File`** modal button (`U`) supporting disk files (`<= 50 MiB`) or quick UTF-8 text create/edit. | Entry point for **upload/edit** RPC workflow & **close-to-open** session semantics. |
| **Screen 1 (`Files & Cache`): Top KPI Ribbon (4 cards)** | Summarizes `LOCAL VENUS CACHE` count/bytes, `VALID CACHE` (`0-RPC` local reads), `STALE / INVALIDATED` count, and `SHARED NAMESPACE` count. | Quantifies **AFS Whole-File Caching** speedup & staleness visibility. |
| **Screen 1: `Local Venus Cache` Table** | Lists files stored locally in `local.db` + `cache/` (`Cache State`: `VALID`, `STALE_UNVERIFIED`, `INVALIDATED`; `SHA-256`; actions `Open`, `Download`, `Edit`, `Origin`). Reads & edits queued files even while offline. | Proves **AFS Whole-File Caching** + **offline readability (`STALE_UNVERIFIED`)**. |
| **Screen 1: `Shared Cluster Namespace` Table** | Queries Coordinator `/api/files` for authoritative cluster files, version, `HEALTHY`/`DEGRADED` status, and `RF=2` replica placement compared with local sync state. | Proves **`>= 2` clients sharing** one consistent namespace via the server. |
| **Screen 2 (`Sync Center`): KPI Ribbon & `Conflict Preservation Inspector`** | Shows `CONNECTION STATE`, `PENDING / IN-FLIGHT` count (survives restarts), `COMMITTED (SYNCED)`, and `CONFLICTS PRESERVED`. When conflicts occur, surfaces a prominent card + **Resolve Conflict** side-by-side comparison modal (`Keep Server`, `Keep Mine`, `Save Merged`). | Proves **zero-data-loss concurrent edits** after 5-min offline work. |
| **Screen 2: `Offline Operation Queue (pending_ops)` Table** | Live FIFO view of `/local/queue` (`Op ID` UUID, `UPLOAD`/`UPDATE`, `Base` version, `Sync State`, conflict note). Payloads in `pending/` are only removed after Coordinator confirms `COMMITTED`, `DEDUP`, or `CONFLICT`. | Proves **5-minute offline queue persistence**, **`operation_id` idempotency**, and **Delete-After-Commit**. |
| **Screen 3 (`Cluster & Replicas`): KPIs + `Live Cluster Topology` SVG** | Displays `COORDINATOR (VICE)`, `STORAGE TIER` (`3/3`), `REPLICATED FILES`, `DEGRADED FILES`, and interactive SVG links between Venus clients → Vice Coordinator → 3 Storage Nodes. | Visualizes **architecture & why every node/link exists**. |
| **Screen 3: `RF=2 Replica Placement Matrix` + `Storage Nodes Grid`** | Exact matrix showing which 2 of 3 Storage Nodes (`s1`, `s2`, `s3`) hold each file version + live free disk bytes & 3s heartbeat age per node. | Proves **High Availability (`RF=2`)**, node crash detection, and **self-healing**. |
| **Screen 3: `Audit & Self-Healing Event Stream`** | Real-time Coordinator `/api/events` log (200-entry ring buffer in `callbacks.c`) showing commits, callback breaks, conflicts, node offline events, and `RF=2` repairs. | Proves **server-side RPC & callback events live on screen**. |

---

## 3. Making RPC Clearly Visible During the Demo

Instructors specifically asked to **see RPC-based communication in action** rather than treating the app as a black-box web tool:

1. **Before Starting Actions — Open a Split Terminal Next to the Browser:**
   ```bash
   docker compose -f deploy/docker-compose.yml logs -f coordinator storage-1 client-a
   ```
   Show evaluators real log lines whenever actions happen:
   - `OP_PING` timeouts switching `ONLINE` -> `OFFLINE` in `state.c`
   - `OP_UPLOAD_START` -> `OP_PUT_FILE_START` (`RF=2` to `storage-1` & `storage-2`) -> `OP_EVENT_PUSH` callback to Client B
   - `OP_STORAGE_HB` 3s heartbeats & repair transfers
2. **In the Browser UI:**
   - Point to the live **`OP_PING HEARTBEAT`** sparkline in the sidebar ticking every 3 seconds.
   - Show the **Browser Network Tab** (`F12` -> Network) or download headers: warm cache read returns `X-Aegis-Source: CACHE_HIT` (`0 RPC` to Coordinator!), while cold / `--no-cache` (`Origin`) returns `X-Aegis-Source: DOWNLOADED` (triggers `OP_DOWNLOAD_FILE` RPC to Coordinator + `OP_GET_FILE` RPC to Storage).
3. **In Code (`include/aegis_proto.h` + `src/common/codec.c`):**
   - Keep a slide or editor tab showing the **32-byte Big-Endian `aegis_proto_hdr_t`** (`magic = "AEGS"`, `msg_type` 17 opcodes, `request_id`, CRC32) and run `make test-common` if asked to verify binary RPC framing & single-bit CRC32 error rejection.

---

## 4. 3-Minute Live Demo Script (Plus 1080p Backup Video)

1. **Pre-Stage:** `Client A` (`:8081`), `Client B` (`:8082`), `Cluster & Replicas` tab, and split terminal (`docker compose -f deploy/docker-compose.yml logs -f coordinator client-a`) arranged side by side.
2. **Act 1 — 2-Client Upload, Binary RPC & Whole-File Cache (`0:00–0:50`):**
   - Upload `report.txt` (`v1`) on **Client A**. Point to Coordinator RPC logs (`OP_UPLOAD_START` -> `RF=2` Storage `OP_PUT_FILE_START` -> `OP_EVENT_PUSH`) and Matrix `2/2` on Screen 3.
   - Download on **Client B** once (cold via RPC: `DOWNLOADED`), then click `Download` a second time (warm cache hit: `CACHE_HIT`, `0 RPC`), comparing measured latency.
3. **Act 2 — Real 5-Min Disconnect (`OFFLINE`), Restart & Conflict (`0:50–2:10`):**
   - Run real disconnect (`docker network disconnect aegisfs_net client-a` or Wi-Fi OFF on laptop). Watch `OP_PING` fail within 3–5s (`OFFLINE` banner + `STALE_UNVERIFIED` tags). *(For timed 300s proof, either hold 300s in E2E run or keep pre-recorded timestamped 300s clip ready while running live reconnect in demo).*
   - On disconnected **Client A**: read `report.txt`, edit it (`base_version=1`), and create `offline_note.txt`; restart `client-a` container to prove `PENDING` survives in `pending/` + `local.db`.
   - Meanwhile on online **Client B**: update `report.txt` to `v2`.
   - Reconnect **Client A**: `OP_PING` restores `ONLINE` -> FIFO syncer pushes `offline_note.txt` (`SYNCED` on B) and preserves **both** B's `v2` AND A's `report.conflict-client-a-<ts>.txt` (`CONFLICT`), visible in Screen 2 + `#resolve-modal`.
4. **Act 3 — Storage Node Kill (`RF = 2` Failover & Self-Healing) (`2:10–3:00`):**
   - Kill one Storage Node holding a replica (`docker compose -f deploy/docker-compose.yml kill storage-2` or Stop EC2 instance).
   - **Client B** clicks `Origin` (`--no-cache`): download succeeds immediately via failover to surviving replica.
   - Watch **Cluster & Replicas**: at ~10s `storage-2` turns `OFFLINE`, `repair_thread` copies surviving replica onto standby `storage-3`, and Matrix returns green `2/2 HEALTHY` (`EVENT_REPAIR_DONE` in Event Stream).

---

## 5. Deep-Dive Q&A Defense Cheat Sheet

1. **Q: Why build custom 32-byte Binary TCP RPC in C instead of HTTP/JSON everywhere or gRPC?**
   - *A:* Binary TCP RPC in C11 avoids heavy C++ gRPC/Protobuf toolchains, guarantees deterministic 32-byte big-endian framing (`aegis_proto_hdr_t` + CRC32), correlates calls via `request_id`, and streams 64 KiB `OP_DATA_CHUNK`s with flat ~64 KiB RAM per connection, while HTTP/JSON is used strictly for the human-facing Web Dashboard (`ui_http.c` & `api_status.c`).
2. **Q: Why does the browser connect to BOTH `:8081` (`aegis-client`) and `:8080` (`aegis-coordinator`)?**
   - *A:* Because `:8081` runs inside `aegis-client` on the user's machine with zero external CDNs, so the user can still inspect cached files and queue offline edits when Coordinator `:8080` is completely unreachable during the 5-minute disconnect.
3. **Q: How does AegisFS align with the GeeksforGeeks AFS reference?**
   - *A:* We implement **Vice** (`aegis-coordinator` + 3 Storage Nodes), **Venus** (`aegis-client`), **whole-file caching** (`cache/<file_id>`), **close-to-open** session commits, and **callback promises/breaks** (`OP_WATCH_EVENTS` -> `OP_EVENT_PUSH`), and extend classic AFS with Coda-style 300s offline queuing + `RF=2` Storage self-healing.
4. **Q: How do you guarantee zero data loss if Client A edits offline for 5 minutes while Client B edits online?**
   - *A:* Every edit carries `base_version`. Coordinator checks `base_version == current_version` atomically inside SQLite `BEGIN IMMEDIATE`. On mismatch, Coordinator keeps B's `v2`, stores A's offline edit as `<stem>.conflict-<client>-<ts>.<ext>`, returns `OP_STATUS_CONFLICT`, and Client A only unlinks `pending/<op_id>` *after* storing the response (`Delete-After-Commit`).
5. **Q: How are race conditions and deadlocks prevented in multi-threaded C?**
   - *A:* Bounded worker pools (`32` Coordinator, `8` Storage), strict global lock ordering (`db_mutex -> node_table_mutex -> hub->mutex -> queue_mutex` on Coordinator; `state_mutex -> db_mutex` + cross-process `flock(sync.lock)` on Client), zero blocking network/disk `fsync()` while holding mutexes, and single-exit `cleanup:` resource freeing verified under ASan/UBSan.
