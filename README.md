# AegisFS 2.0

**AFS-Inspired High-Availability Distributed Filesystem with 5-Minute Offline Synchronization (in C11)**  
*USTH Distributed Systems (`261ICT3012.L1`) — Midterm Group Project (Topic 6)*  
*Full Guides:* [DOC.md (English)](./DOC.md) · [DOC_VN.md (Tiếng Việt)](./DOC_VN.md) · [Engineering Docs (`docs/`)](./docs/README.md)

AegisFS 2.0 enables **two or more independent clients** to share files through a **Vice-style Coordinator** backed by **3 Storage Nodes (`RF = 2` whole-file replication)** over a **custom 32-byte Binary TCP RPC protocol**. Each client runs a **Venus-style Client Agent** (`aegis-client`) with a whole-file disk cache and persistent SQLite offline queue: during a real **5-minute (300-second) server disconnection**, clients keep reading cached files (`STALE_UNVERIFIED`) and queuing uploads/edits (`PENDING`) across restarts, then automatically synchronize and preserve conflicting edits cleanly upon reconnect.

---

## Architecture & Why Every Connection Exists

```mermaid
flowchart TB
    BR["Browser Dashboard<br/>index.html + app.js (:8081)"]
    CA["Client A (Venus)<br/>aegis-client :8081 UI<br/>cache/ + pending/ + local.db"]
    CB["Client B, C... (Venus)<br/>aegis-client :8082+ UI<br/>cache/ + pending/ + local.db"]
    CO["Coordinator (Vice)<br/>aegis-coordinator<br/>:9000 Binary RPC · :8080 HTTP API<br/>coordinator.db (SQLite WAL)"]
    S1["Storage 1 (:9101)<br/>Isolated Disk Volume"]
    S2["Storage 2 (:9102)<br/>Isolated Disk Volume"]
    S3["Storage 3 (:9103)<br/>Isolated Disk Volume"]

    BR <-->|"HTTP /local/* (Always alive OFFLINE)"| CA
    BR -.->|"HTTP /api/* (Cluster telemetry)"| CO
    CA <-->|"TCP Binary RPC :9000 (TLS + Token)"| CO
    CB <-->|"TCP Binary RPC :9000 (TLS + Token)"| CO
    CO <-->|"TCP Binary RPC :9101-9103 (RF=2 Put/Get/Del)"| S1
    CO <-->|"TCP Binary RPC :9101-9103 (RF=2 Put/Get/Del)"| S2
    CO <-->|"TCP Binary RPC :9101-9103 (RF=2 Put/Get/Del)"| S3
```

| Connection | Protocol & Port | Why This Connection Exists |
| :--- | :--- | :--- |
| **Client Agent ↔ Coordinator** | Custom **32B Binary TCP RPC** (`:9000`, TLSv1.2+ & Token) | Carries all file RPCs (`OP_PING`, `OP_UPLOAD_START`, `OP_DOWNLOAD_FILE`, `OP_LIST_FILES`, `OP_GET_VERSION`, `OP_WATCH_EVENTS`) with 64 KiB streaming (`~64 KiB` RAM per transfer), CRC32 integrity, and push callback invalidation. |
| **Coordinator ↔ 3 Storage Nodes** | **32B Binary TCP RPC** (`:9101–9103`) & 3s `OP_STORAGE_HB` (`:9000`) | Separates metadata (`Vice`) from raw bytes (`RF=2`). Clients never talk directly to Storage so Coordinator stays the single arbiter for version conflicts, SHA-256 verification, read failover, and self-healing. |
| **Browser ↔ Client `ui_http.c`** | Localhost **HTTP/JSON** (`127.0.0.1:8081/8082`, `/local/*`) | Runs on the user's machine with zero external CDNs so the UI keeps working 100% when Wi-Fi/Internet is cut (`OFFLINE`). |
| **Browser → Coordinator `api_status.c`** | **Read-only HTTP/HTTPS JSON** (`:8080`, `/api/*`) | Feeds cluster topology, 3-node `RF=2` matrix, and audit log directly from read-only SQLite JSON1 without blocking RPC write transactions. |

---

## Tech Stack & Core Capabilities

- **Language & Concurrency:** **C11** (`-Wall -Wextra -Werror -pedantic`), POSIX Threads (`pthreads`), `poll()`, `flock(sync.lock)`
- **Custom Binary TCP RPC (`include/aegis_proto.h`):** 32-byte big-endian frame header (`AEGIS_MAGIC = 0x41454753`), 17 opcodes, IEEE CRC32 header/payload checks, 64 KiB `OP_DATA_CHUNK` streaming (up to 50 MiB), OpenSSL EVP SHA-256 verification, and `TLSv1.2+` + Bearer Token (`OP_AUTH_HANDSHAKE`).
- **AFS Whole-File Caching & Callbacks:** Clients cache verified files in `cache/<file_id>` + `local.db` (`0 RPC` reads while `VALID`); commits trigger server-pushed `OP_EVENT_PUSH` invalidations via `OP_WATCH_EVENTS` with 5s `OP_GET_VERSION` polling fallback and reconnect cache revalidation.
- **Real 300-Second Offline Operation:** Real `OP_PING` timeouts (`2000 ms`) drive `ONLINE` ↔ `OFFLINE`; cached and queued files remain readable (`STALE_UNVERIFIED`); offline uploads/chained edits persist in `pending/` + SQLite `pending_ops` across restarts and rebase automatically upon reconnect.
- **Transactional Conflict Preservation & `RF = 2` Self-Healing:** Coordinator enforces `operation_id` dedup and optimistic `base_version` inside SQLite `BEGIN IMMEDIATE` transactions (preserving both `v2` and `<stem>.conflict-<client>-<ts>.<ext>`), commits only after 2 Storage Nodes verify `tmp -> fsync -> SHA-256 -> rename`, detects failed nodes at `10,000 ms`, fails over reads transparently, and heals `RF = 2` onto the 3rd standby node.

---

## Interface & Screen Guide (Walk Through Before Demo)

When opening the Web Dashboard (`http://localhost:8081` for Client A, `:8082` for Client B), walk evaluators through **5 fixed shell blocks + 3 screens** before clicking anything:

| UI Area / Screen | Visible Blocks | Underlying Data & RPC/Daemon Source | Topic 6 / AFS Requirement Proven |
| :--- | :--- | :--- | :--- |
| **Left Sidebar & Top Bar** | `VENUS AGENT` badge (`ONLINE`/`OFFLINE`), `OP_PING` 24-bar sparkline, Tab Nav (`1/2/3`), `Coordinator API` popover, Global Filter, `Live 2s`, `Upload File` | `/local/status` (`state.c` 3s `OP_PING` probe) | Real connectivity detection over RPC (no fake offline toggle). |
| **Screen 1: `Files & Cache`** (`#files`) | **4 KPI cards** (`LOCAL VENUS CACHE`, `VALID CACHE`, `STALE/INVALIDATED`, `SHARED NAMESPACE`) + **Local Venus Cache** table + **Shared Cluster Namespace** table | `/local/files` (`local.db`) + `/api/files` (`coordinator.db`) | Multi-client sharing, upload/download, AFS whole-file caching (`0 RPC` hits), and `STALE_UNVERIFIED` offline reads. |
| **Screen 2: `Sync Center`** (`#sync`) | **4 KPI cards** + **Conflict Preservation Inspector** + **Offline Operation Queue (`pending_ops`)** + **Side-by-Side Conflict Resolve Modal** | `/local/queue` (`offline_queue.c` + `syncer.c`) | 300s offline durability across restarts, FIFO sync, idempotency, and zero-data-loss conflict preservation. |
| **Screen 3: `Cluster & Replicas`** (`#cluster`) | **4 Health KPIs** + **Live SVG Topology** + **3-Node `RF=2` Replica Matrix** + **Storage Node Cards** + **200-Event Audit Stream** | `/api/status`, `/api/nodes`, `/api/events` (`api_status.c` + `callbacks.c`) | Vice/Venus + 3 Storage architecture, `RF=2` replication, node failure failover, and autonomous repair. |

---

## Quickstart & How to See Real RPC Traffic

### 1. Prerequisites (Ubuntu / WSL2 / Debian)
```bash
sudo apt update && sudo apt install -y \
    build-essential gcc make valgrind \
    libsqlite3-dev libssl-dev sqlite3 \
    docker.io docker-compose-v2 git
```

### 2. Build & Run All 7 ASan/UBSan Unit Tests
```bash
make check-headers
make all
make test-unit     # Runs all 7 C11 unit test suites with ASan + UBSan
```

### 3. Boot the 6-Container Docker Chaos Lab & Watch Live RPC Logs
```bash
make docker-up
# Open local Web Dashboards:
#   Client A Dashboard: http://localhost:8081
#   Client B Dashboard: http://localhost:8082
#   Coordinator API:    http://localhost:8080/api/status

# Stream live C11 daemon RPC/state logs during demo:
docker compose -f deploy/docker-compose.yml logs -f coordinator client-a storage-1
```

### 4. CLI Usage & Automated E2E Verification (Scenarios 1–5)
```bash
# Direct CLI usage inside containers (or with ./bin/aegis-client locally):
docker compose -f deploy/docker-compose.yml exec client-a aegis-client status
docker compose -f deploy/docker-compose.yml exec client-a aegis-client upload /tmp/test.txt report.txt
docker compose -f deploy/docker-compose.yml exec client-b aegis-client download report.txt /tmp/out.txt
docker compose -f deploy/docker-compose.yml exec client-b aegis-client ls

# Automated Chaos Suite:
make test-e2e        # Official run (300-second real docker network disconnect)
make test-e2e-fast   # Quick smoke run (15-second real disconnect)
make docker-down     # Stop containers and clean volumes
```

### 5. Observing Binary RPC Proof Live
- **Web UI Proof:** Sidebar `OP_PING HEARTBEAT` sparkline ticks live every 3s; `Cluster & Replicas` → **Audit & Self-Healing Event Stream** displays real Coordinator RPC commits (`EVENT_FILE_UPDATED`, `EVENT_FILE_CONFLICT`, `EVENT_REPAIR_DONE`); `download` HTTP responses carry `X-Aegis-Source: CACHE_HIT` (`0 RPC`) vs `DOWNLOADED` (`OP_DOWNLOAD_FILE` RPC) vs `STALE_UNVERIFIED`.
- **CLI / Terminal Proof:** `aegis-client status` prints real RPC ping status; `docker compose -f deploy/docker-compose.yml logs -f coordinator` prints authenticated `OP_UPLOAD_START`, `OP_PUT_FILE_START`, `OP_WATCH_EVENTS`, and `OP_STORAGE_HB` activity; `make test-common` verifies the 32-byte header, CRC32 bit-flip detection, and 200 KiB RPC stream directly.

---

## Requirements Traceability (Topic 6 + AFS Reference)

| Requirement | Satisfied By | Why This Design Satisfies It |
| :--- | :--- | :--- |
| **`>= 2` clients sharing via node server** | `aegis-client` (`client-a`, `client-b`, expandable to `C, D...`) ↔ `aegis-coordinator` + 3 Storage Nodes | Single authoritative SQLite WAL catalog (`coordinator.db`) + isolated per-client `local.db` & `cache/`. |
| **Upload & download files** | `OP_UPLOAD_START`/`OP_DOWNLOAD_FILE` over 64 KiB streaming TCP RPC (CLI + Web UI) | Bounded RAM, CRC32 frame checks, and end-to-end SHA-256 verification before caching or committing. |
| **Work during 5-min (300s) disconnect & reconnect** | `state.c` (real 3s `OP_PING`), `cache.c` (`STALE_UNVERIFIED`), `offline_queue.c` (`pending/` + `local.db`), `syncer.c` (FIFO + `.conflict-*`) | Real TCP timeout flips state; local cache + disk queue survive process restarts; `operation_id` dedup + `base_version` conflict preservation ensure 0 data loss. |
| **RPC-based communications** | Custom 32-byte big-endian Binary TCP RPC (`include/aegis_proto.h`, `codec.c`, `net.c`) | Explicit message framing, correlation `request_id`s, binary headers, and streaming chunks rather than ad-hoc strings. |
| **AFS Reference Principles** | Vice (`coordinator` + `storage`) / Venus (`aegis-client`), whole-file cache, `OP_WATCH_EVENTS` callbacks, close-to-open session semantics | Cached reads need 0 RPCs while `CALLBACK` invalidations keep online clients consistent; commits apply atomically on close/upload. |

---

## 7-Person Team Ownership & Documentation

See [`docs/README.md`](docs/README.md), [`docs/09-presentation-and-demo.md`](docs/09-presentation-and-demo.md) (10–12 min cohesive presentation guide), and [`AGENTS.md`](AGENTS.md).

| Role | Responsibility | Key Files | Playbook |
| :--- | :--- | :--- | :--- |
| **Person 1** | RPC Protocol, Net/TLS, Hash, Auth & Common Lib | `include/aegis_{types,proto,common}.h`, `src/common/*`, `tests/unit/test_common.c` | [`person-1-rpc-contracts.md`](docs/tasks/person-1-rpc-contracts.md) |
| **Person 2** | Vice Coordinator Core, SQLite WAL & Conflict Engine | `include/aegis_coord_internal.h`, `src/coordinator/{coord_main,coord_db,coord_service}.c`, `tests/unit/test_coord_db.c` | [`person-2-coordinator-metadata.md`](docs/tasks/person-2-coordinator-metadata.md) |
| **Person 3** | AFS Callback Stream & Coordinator HTTP API (`:8080`) | `src/coordinator/{callbacks,api_status}.c`, `tests/unit/test_callbacks.c` | [`person-3-afs-callbacks.md`](docs/tasks/person-3-afs-callbacks.md) |
| **Person 4** | Venus Client Cache & Real Ping/Watch State Machine | `include/aegis_client_internal.h`, `src/client/{cache,state}.c`, `tests/unit/test_cache.c` | [`person-4-client-cache.md`](docs/tasks/person-4-client-cache.md) |
| **Person 5** | Venus Offline Queue, FIFO Reconnect Syncer & CLI | `src/client/{client_main,offline_queue,syncer}.c`, `tests/unit/test_sync.c` | [`person-5-offline-sync.md`](docs/tasks/person-5-offline-sync.md) |
| **Person 6** | Storage Nodes, `RF = 2` Replication & Self-Healing | `src/storage/*`, `src/coordinator/{replication,repair}.c`, `tests/unit/test_storage_repair.c` | [`person-6-storage-healing.md`](docs/tasks/person-6-storage-healing.md) |
| **Person 7** | Web Dashboard UI, Docker Chaos Lab, AWS/TLS, E2E & Makefile | `Makefile`, `src/ui/*`, `deploy/*`, `tests/e2e/run_e2e.sh`, `tests/unit/test_ui_http.c` | [`person-7-ui-cloud-qa.md`](docs/tasks/person-7-ui-cloud-qa.md) |

---

## Known Limitations & Out-of-Scope

- Uncached files cannot be downloaded while a client is `OFFLINE`.
- Coordinator is a single SQLite-backed control-plane node (multi-Coordinator Raft/Paxos HA is Future Work), and each `OP_WATCH_EVENTS` connection holds 1 thread in the 32-worker pool.
- Simultaneous loss of both replicas for an `RF = 2` file marks it `FILE_UNAVAILABLE`.
- Logical filenames are flat (no `/` or `..` subdirectories).
- **Explicitly Out-of-Scope:** Raft/Paxos, FUSE/OpenAFS kernel mounts, Kubernetes, MapReduce compute jobs, and automatic headless merge without user confirmation.
