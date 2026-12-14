# 06 — Master 7-Person Parallel Task Matrix (5 Days × 14.28% Each)

This master plan splits **AegisFS 2.0 (in C11)** across **7 engineers equally (`14.28%` each)** over **5 days**. All 7 role identities stay locked as assigned by the team, with crystal-clear **file ownership, C functions/APIs, inter-module handoffs, Day 1–5 schedule, and presentation slides**.

---

## 1. Equal 7-Person File & Responsibility Matrix (100% = 7 × 14.28%)

| Person | Role Title | Exact Files Owned | Core Functions & Duties | Share | Slides |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Person 1** | RPC Protocol, Networking, Security & Common Library Lead | `include/{aegis_types,aegis_proto,aegis_common}.h`, `src/common/{net,codec,crypto_hash,auth_config,log,threadpool}.c`, `tests/unit/test_common.c` | 32B frame codec (`hton`/`ntoh` + CRC32), TCP sockets + timeouts + OpenSSL TLS, `OP_AUTH_HANDSHAKE` token auth, EVP SHA-256 + UUID v4, filename validator, `pthread` pool, `libaegis_common.a` | **14.28%** | **2–3** |
| **Person 2** | Vice Coordinator Core, SQLite Metadata & Conflict Engine Lead | `include/aegis_coord_internal.h` *(shared w/ P3, P6)*, `src/coordinator/{coord_main,coord_db,coord_service}.c`, `tests/unit/test_coord_db.c` | Coordinator TCP accept + RPC router, `coordinator.db` WAL schema + `BEGIN IMMEDIATE` tx, `OP_PING`/`LIST_FILES`/`GET_VERSION`/`UPLOAD`/`DOWNLOAD`, `operation_id` dedup, `base_version` conflict copy (`<stem>.conflict-<client>-<ts>.<ext>`) | **14.28%** | **4–5** |
| **Person 3** | AFS Callback Stream & Coordinator Telemetry API Lead | `src/coordinator/{callbacks,api_status}.c`, `tests/unit/test_callbacks.c` | Subscriber table + persistent `OP_WATCH_EVENTS` push thread, `cb_broadcast_update()` on commit, timestamped event ring buffer, C HTTP/JSON server (`:8080`: `/api/status`, `/api/files`, `/api/nodes`, `/api/events`) | **14.28%** | **6–7** |
| **Person 4** | Venus Client Cache & Online/Offline State Machine Lead | `include/aegis_client_internal.h` *(shared w/ P5, P7)*, `src/client/{cache,state}.c`, `tests/unit/test_cache.c` | `local.db` `cached_files`, `cache/<file_id>` atomic store + SHA-256 verify, warm hit vs RPC download, 3–5s `OP_PING` thread (`ONLINE`/`OFFLINE`), `OP_WATCH_EVENTS` listener + 5s `OP_GET_VERSION` poll fallback, `STALE_UNVERIFIED` offline reads | **14.28%** | **8–9** |
| **Person 5** | Venus Offline Queue, Reconnect Sync & CLI Lead | `src/client/{client_main,offline_queue,syncer}.c`, `tests/unit/test_sync.c` | CLI (`upload`, `download`, `ls`, `status`, `sync`, `daemon`), `pending/<op_id>` atomic staging + SQLite `pending_ops` surviving restarts, FIFO reconnect sync thread, exponential backoff, delete-after-commit, conflict pull | **14.28%** | **10–11** |
| **Person 6** | Storage Nodes, `RF = 2` Replication & Self-Healing Lead | `src/storage/{storage_main,disk}.c`, `src/coordinator/{replication,repair}.c`, `tests/unit/test_storage_repair.c` | Storage daemon (`OP_PUT_FILE`, `OP_GET_FILE`, `OP_DELETE_FILE`), UUID-keyed `objects/<file_id>_v<ver>.dat` atomic write + SHA-256, `RF=2` dual-node commit, download failover, 3s `OP_STORAGE_HB`, `OFFLINE` at 3 misses, background repair worker | **14.28%** | **12–13** |
| **Person 7** | Web Dashboard UI, Docker Chaos Lab, AWS EC2 & QA/Deck Lead | `Makefile`, `src/ui/ui_http.c`, `src/ui/web/*`, `deploy/Dockerfile.*`, `deploy/docker-compose.yml`, `deploy/aws/*`, `tests/e2e/run_e2e.sh` | Client C HTTP server (`:8081`) + HTML/JS Dashboard (`Files`, `Sync Center`, `Replica Map`, `Event Log`), `Makefile`, 6-container Docker Compose (3 storage volumes + 2 clients), AWS EC2 TLS deploy, 6-scenario E2E script & deck assembly | **14.28%** | **1, 14–16** |

---

## 2. Parallel Dependency & Unblocking Graph

```mermaid
flowchart LR
    D1AM["Day 1 (08:00-10:00): ALL 7 Freeze include/*.h + Makefile"]
    D1AM --> P1["P1: libaegis_common.a"]
    D1AM --> P2["P2: Coordinator DB & Core RPCs"]
    D1AM --> P3["P3: Callbacks & HTTP /api/*"]
    D1AM --> P4["P4: Venus Cache & Ping State"]
    D1AM --> P5["P5: Offline Queue, Syncer & CLI"]
    D1AM --> P6["P6: Storage Nodes, RF=2 & Repair"]
    D1AM --> P7["P7: Makefile, Web UI, Docker & AWS"]

    P1 -->|"Day 2 12:00 Merge"| G1["Day 3 PM Gate 1: 2 Clients Upload/Download + 300s Offline Queue"]
    P2 & P4 & P5 & P6 & P7 --> G1
    G1 --> G2["Day 4 PM Gate 2: Conflict Sync + AFS Callbacks + Storage Kill RF=2 Heal + Web UI"]
    P3 & P6 & P7 --> G2
    G2 --> D5["Day 5: AWS EC2 2-Laptop Run + ASan/Valgrind + Slides + 2 Rehearsals"]
```

---

## 3. Detailed 5-Day Parallel Schedule

### Day 1 — Header Freeze, Tooling & Standalone Modules
- **08:00–10:00 (All 7 Together):**
  - Finalize and merge `include/aegis_types.h`, `include/aegis_proto.h`, `include/aegis_common.h`, `include/aegis_coord_internal.h`, `include/aegis_client_internal.h`, plus root `Makefile` (`P7`).
  - Verify everyone compiles cleanly with `gcc -std=c11 -Wall -Wextra -Werror` and has `libsqlite3-dev`, `libssl-dev`, `docker compose` ready.
- **10:00–19:00 (7 Parallel Streams):**
  - **P1:** Implement `codec.c`, `crypto_hash.c` (SHA-256 + CRC32 + UUID), `log.c`, `threadpool.c`, and `auth_config.c`.
  - **P2:** Implement `coord_db.c` (all 4 SQLite WAL tables + prepared statements + `BEGIN IMMEDIATE` helpers) and unit-test DB CRUD + restart reload.
  - **P3:** Implement `callbacks.c` subscriber list + ring-buffer event history + `api_status.c` JSON serializer unit-tested with mock structs.
  - **P4:** Implement `cache.c` (`local.db` `cached_files` + `cache/<file_id>` atomic write/SHA-256 check) tested on temp dirs.
  - **P5:** Implement `offline_queue.c` (`pending/<op_id>` + SQLite `pending_ops` persistence across simulated restart) + `client_main.c` CLI arg parser.
  - **P6:** Implement `storage/disk.c` (UUID key regex/check, `tmp -> fsync -> sha256 -> rename`, `objects/` startup scan) + `test_storage_repair.c` disk tests.
  - **P7:** Finalize `Makefile`, `deploy/Dockerfile.*`, `deploy/docker-compose.yml` (`coordinator`, `storage-1..3`, `client-a`, `client-b`), and `src/ui/web/index.html` static layout.

### Day 2 — Networking Link-Up & Full Daemon Implementation
- **By 12:00 (Critical Unblock):** **P1 merges `libaegis_common.a`** (`net.c` + TLS + timeouts + `test_common` passing under ASan). Everyone pulls `main` and links real TCP sockets!
- **12:00–20:00 (7 Parallel Streams):**
  - **P1:** Build stress/timeout test for 64 KiB `OP_DATA_CHUNK` streaming (`50 MiB` file) and TLS/token handshake validation; unblock P2/P4/P6 socket issues.
  - **P2:** Implement `coord_service.c` (`OP_PING`, `OP_LIST_FILES`, `OP_GET_VERSION`, `OP_UPLOAD_START` + stream, `OP_DOWNLOAD_FILE`) and `coord_main.c`.
  - **P3:** Implement `OP_WATCH_EVENTS` persistent push thread in `callbacks.c` + C HTTP socket listener (`:8080`) in `api_status.c`.
  - **P4:** Implement `state.c` (`OP_PING` every 3–5s with 2s timeout -> `ONLINE`/`OFFLINE`, `WatchEvents` client socket + 5s `OP_GET_VERSION` polling fallback).
  - **P5:** Implement `syncer.c` (FIFO queue replay thread woken on `ONLINE`, `operation_id` retry, delete-after-commit, conflict download trigger).
  - **P6:** Implement `storage_main.c` (`OP_PUT_FILE_START`, `OP_GET_FILE`, `OP_DELETE_FILE`, 3s `OP_STORAGE_HB`) + `coordinator/replication.c` (`RF=2` placement + dual commit).
  - **P7:** Implement `src/ui/ui_http.c` (`:8081` serving Web UI + `/local/*` JSON from `local.db`/state) and wire frontend JS to Coordinator `:8080` & Client `:8081`.

### Day 3 — Integration Gate 1 (2 Clients Share + 300s Offline Queue)
- **Morning (09:00–13:00):**
  - **P2 + P6** connect `aegis-coordinator` to `aegis-storage` (`RF=2` across 3 containers).
  - **P4 + P5** connect `aegis-client` to `aegis-coordinator` (`upload`, `download`, `ls`, `status`, real `Ping` offline detection).
  - **P3 + P7** connect Web UI `:8081/:8082` and `:8080` to live C daemons.
- **Afternoon (13:00–18:00 — Gate 1 Test):**
  - Verify **Scenario 1** (Client A uploads <= 50 MiB -> Client B downloads matching SHA-256; warm cache faster than cold server fetch).
  - Verify **Scenario 2** (`docker network disconnect aegisfs_net client-a` for 300s -> Client A reads cached file with `STALE_UNVERIFIED`, queues new edits in `pending/` + `local.db`, survives `docker compose restart client-a`).
- **Evening:** Tag `v0.5-core-offline`.

### Day 4 — Integration Gate 2 (Conflicts, Callbacks, Self-Healing & AWS EC2)
- **Morning (09:00–13:00):**
  - **P2 + P5** verify **Scenario 3** (concurrent offline edit of `v1` on A + online `v2` on B -> reconnect keeps `v2` and saves `report.conflict-client-a-<ts>.txt`).
  - **P3 + P4** verify **AFS Callback Break** (`Client A` uploads -> `Client B` cache transitions to `INVALIDATED` immediately via `OP_WATCH_EVENTS`).
  - **P6** completes `coordinator/repair.c` (`3` missed heartbeats -> `OFFLINE`, background repair thread restoring `RF=2`, `DEGRADED` status, rejoin stale-key cleanup) and verifies **Scenario 4** (`docker kill storage-2` + uncached failover download + self-healing onto `storage-3`).
- **Afternoon (13:00–19:00 — Chaos & AWS Sprint):**
  - **P7** runs full `tests/e2e/run_e2e.sh` (Scenarios 1–5 including Coordinator restart **Scenario 5**).
  - **P7 + P1 + All** deploy to **AWS EC2** (`deploy/aws/`), test **Scenario 6** with **2 physical laptops** connecting over OpenSSL TLS + bearer token, and record exact RTT (`ms`), `MB/s`, and AWS cost.
- **Evening:** Tag `v0.9-feature-complete`.

### Day 5 — Sanitizer Hardening, Slides & Rehearsals
- **08:00–12:00:** Fix any edge-case bugs from AWS/Chaos runs; run `make asan` & `valgrind` leak checks on unit tests and daemon shutdowns; tag `v1.0-midterm`.
- **12:00–15:30:** Each member finishes their **assigned 2–3 slides** with real logs, SHA-256 outputs, UI screenshots, and AWS metrics; **P7** merges the 16-slide deck and records a 1080p backup demo video.
- **15:30–18:00:** Full team runs **2 timed 16-minute rehearsals** (2 min/speaker + 3 min live/video demo + Q&A drill).

---

## 4. Role Playbooks (`docs/tasks/`)

1. [Person 1 — RPC Protocol, Networking, Security & Common Library](./tasks/person-1-rpc-contracts.md)
2. [Person 2 — Vice Coordinator Core, SQLite Metadata & Conflict Engine](./tasks/person-2-coordinator-metadata.md)
3. [Person 3 — AFS Callback Stream & Coordinator Telemetry API](./tasks/person-3-afs-callbacks.md)
4. [Person 4 — Venus Client Cache & Online/Offline State Machine](./tasks/person-4-client-cache.md)
5. [Person 5 — Venus Offline Queue, Reconnect Sync & CLI](./tasks/person-5-offline-sync.md)
6. [Person 6 — Storage Nodes, RF=2 Replication & Self-Healing](./tasks/person-6-storage-healing.md)
7. [Person 7 — Web Dashboard, Docker Chaos Lab, AWS & QA Lead](./tasks/person-7-ui-cloud-qa.md)

---

## 5. Development Sprints Summary (How the Project Evolved Over 4 Sprints / 5 Days)

| Sprint | Timeline | Focus & Scope | Key Requirements Unlocked |
| :--- | :--- | :--- | :--- |
| **Sprint 1 — Contracts & Core Libraries** | Day 1 | Freeze `include/aegis_*.h` & `Makefile`; build `libaegis_common.a` (32B RPC codec, SHA-256/CRC32, TCP/TLS timeouts, threadpool), SQLite WAL schemas (`coord_db.c`, `cache.c`, `offline_queue.c`), atomic Storage `disk.c`, static Web UI skeleton. | RPC protocol foundation, data integrity, crash-safe persistence. |
| **Sprint 2 — Vice/Venus RPC & 2-Client Sharing** | Day 2 – Day 3 AM | Wire `coord_service.c`, `storage_main.c`, `replication.c` (`RF=2`), `client_main.c`, `ui_http.c`, `api_status.c`. End-to-end upload, download, whole-file caching, and live Web UI polling. | Topic 6 reqs #1 & #2 (2+ clients upload/download over RPC) + AFS Vice/Venus & whole-file cache. |
| **Sprint 3 — Offline 300s, Callbacks & Conflict Safety** | Day 3 PM – Day 4 AM | Real 3s `OP_PING` detection (`state.c`), FIFO replay (`syncer.c`) + follow-up rebase, transactional `base_version` conflict copies (`coord_db.c`), AFS `OP_WATCH_EVENTS` callbacks (`callbacks.c`), and `RF=2` self-healing (`repair.c`). | Topic 6 req #3 (5-min offline & reconnect), AFS callback breaks, and High-Availability failover/repair. |
| **Sprint 4 — Chaos E2E, AWS EC2, ASan & Hardening** | Day 4 PM – Day 5 | Automated 5-scenario Docker Chaos script (`run_e2e.sh`), AWS EC2 TLS deployment (`deploy/aws/`), offline pending preview/edit + Conflict Resolve UI + TLS blocking timeout/keepalive fixes, ASan/UBSan verification across all 7 unit suites. | Full integration proof, zero memory leaks, and live defense readiness. |
