# 03 — Technical Architecture (C11)

## 1. High-Level System Architecture

```mermaid
flowchart TB
    subgraph ClientA["Client A Workstation / Container (Venus Agent in C)"]
        UI_A["Local Web Dashboard (HTML/JS on :8081)"]
        VENUS_A["aegis-client A (CLI + Ping + Watch + Sync threads)"]
        CACHE_A["cache/ + pending/ + local.db (SQLite3)"]
        UI_A <-->|"HTTP/JSON"| VENUS_A <--> CACHE_A
    end

    subgraph ClientB["Client B Workstation / Container (Venus Agent in C)"]
        UI_B["Local Web Dashboard (HTML/JS on :8082)"]
        VENUS_B["aegis-client B (CLI + Ping + Watch + Sync threads)"]
        CACHE_B["cache/ + pending/ + local.db (SQLite3)"]
        UI_B <-->|"HTTP/JSON"| VENUS_B <--> CACHE_B
    end

    subgraph ViceCluster["Server / Cloud Cluster (Vice + Storage Tier in C)"]
        COORD["aegis-coordinator (:9000 TCP RPC, :8080 HTTP/JSON UI API)"]
        SQLITE[("coordinator.db (SQLite3 WAL)")]
        REPAIR["Background Repair & Heartbeat Monitor Threads"]
        COORD <--> SQLITE
        REPAIR <--> COORD

        subgraph StorageTier["3 Independent Storage Nodes (RF = 2)"]
            S1["aegis-storage 1 (:9101) + Disk 1"]
            S2["aegis-storage 2 (:9102) + Disk 2"]
            S3["aegis-storage 3 (:9103) + Disk 3"]
        end

        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_STORAGE_HB"| S1
        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_STORAGE_HB"| S2
        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_STORAGE_HB"| S3
    end

    VENUS_A <-->|"TCP Binary RPC (TLS + Token): Upload, Download, Ping, WatchEvents"| COORD
    VENUS_B <-->|"TCP Binary RPC (TLS + Token): Upload, Download, Ping, WatchEvents"| COORD
```

---

## 2. C11 Repository Layout & Strict File Ownership (7 Engineers)

Every file has **one primary owner** so all 7 members code in parallel with zero merge conflicts:

```text
AegisFS/
├── Makefile                            # [P7] Build binaries, unit tests, ASan, Docker, E2E
├── include/                            # [FROZEN DAY 1 AM — P1 stewards PRs]
│   ├── aegis_types.h                   # [P1] Error codes, enums, constants, shared structs
│   ├── aegis_proto.h                   # [P1] 32B binary RPC header, opcodes, packed payload structs
│   ├── aegis_common.h                  # [P1] Socket, codec, TLS/auth, SHA-256, logger, threadpool APIs
│   ├── aegis_coord_internal.h          # [P2/P3/P6] Coordinator DB, CallbackHub, Replica/Repair hooks
│   └── aegis_client_internal.h         # [P4/P5/P7] Client Cache, State, Queue, Syncer & HTTP UI hooks
├── src/
│   ├── common/                         # [P1] Shared static library (libaegis_common.a)
│   │   ├── net.c                       # [P1] TCP listen/connect, read_exact, write_all, timeouts, OpenSSL TLS
│   │   ├── codec.c                     # [P1] 32B header pack/unpack (hton/ntoh) & CRC32 header check
│   │   ├── crypto_hash.c               # [P1] OpenSSL EVP SHA-256 streaming & IEEE CRC32 + UUID v4 helper
│   │   ├── auth_config.c               # [P1] Env config loader, bearer token check, safe filename validator
│   │   ├── log.c                       # [P1] Thread-safe mutex-locked logger
│   │   └── threadpool.c                # [P1] Bounded ring-buffer pthread worker pool
│   ├── coordinator/                    # Vice Coordinator Daemon (aegis-coordinator)
│   │   ├── coord_main.c                # [P2] Daemon bootstrap, SQLite WAL open, RPC accept + threadpool router
│   │   ├── coord_db.c                  # [P2] SQLite schema, BEGIN IMMEDIATE tx, operation_id dedup
│   │   ├── coord_service.c             # [P2] OP_PING, OP_LIST_FILES, OP_GET_VERSION, OP_UPLOAD, OP_DOWNLOAD, conflict copy
│   │   ├── callbacks.c                 # [P3] Subscriber list, OP_WATCH_EVENTS push thread, invalidation fan-out
│   │   ├── api_status.c                # [P3] Lightweight C HTTP/JSON server (:8080) -> /api/status, /api/files, /api/nodes, /api/events
│   │   ├── replication.c               # [P6] RF=2 node picker, dual OP_PUT_FILE, failover OP_GET_FILE
│   │   └── repair.c                    # [P6] 3s heartbeat tracker, OFFLINE detector, background self-healing thread
│   ├── storage/                        # Storage Node Daemon (aegis-storage)
│   │   ├── storage_main.c              # [P6] Storage RPC server, startup object scan, 3s heartbeat thread
│   │   └── disk.c                      # [P6] UUID-keyed objects/<file_id>_v<ver>.dat, atomic tmp->fsync->sha256->rename
│   ├── client/                         # Venus Client Agent (aegis-client)
│   │   ├── client_main.c               # [P5] CLI parser (upload, download, ls, status, sync, daemon) & threads init
│   │   ├── cache.c                     # [P4] local.db cached_files, cache/<file_id> atomic store, SHA-256 verify
│   │   ├── state.c                     # [P4] 3-5s Ping thread (ONLINE/OFFLINE), WatchEvents listener + 5s poll fallback
│   │   ├── offline_queue.c             # [P5] pending/<op_id> staging, SQLite pending_ops persistence across restarts
│   │   └── syncer.c                    # [P5] FIFO reconnect sync thread, exponential backoff, conflict handling
│   └── ui/                             # [P7] Client Localhost Web UI Server + Frontend Assets
│       ├── ui_http.c                   # [P7] Lightweight C HTTP server (:8081) serving static HTML/JS + /local/* JSON
│       └── web/                        # [P7] index.html, app.js, styles.css (Files, Sync Center, Replica Map, Logs)
├── deploy/                             # [P7] Container & Cloud Deployment
│   ├── Dockerfile.coord                # [P7] Debian-slim/Alpine C build -> aegis-coordinator
│   ├── Dockerfile.storage              # [P7] -> aegis-storage
│   ├── Dockerfile.client               # [P7] -> aegis-client + ui/web assets
│   ├── docker-compose.yml              # [P7] 1 Coordinator + 3 Storage Nodes (3 volumes) + Client A + Client B
│   └── aws/                            # [P7] ec2-setup.sh, gen-tls.sh, vpc-security-groups.md
└── tests/
    ├── unit/                           # [P1..P7] 7 C unit test binaries (test_common, test_coord_db, test_callbacks, test_cache, test_sync, test_storage_repair, test_ui_http)
    └── e2e/                            # [P7] run_e2e.sh automating Scenarios 1-5 in Docker
```

---

## 3. SQLite3 Schemas (`coordinator.db` & `local.db`)

Both databases MUST open with:
`PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA busy_timeout=5000;`

### 3.1 Coordinator Metadata (`coordinator.db`)

```sql
CREATE TABLE IF NOT EXISTS files (
    file_id         TEXT PRIMARY KEY,          -- UUID v4 (never raw user path on disk)
    name            TEXT UNIQUE NOT NULL,      -- Logical shared path e.g. "report.txt"
    current_version INTEGER NOT NULL,          -- Monotonic: 1, 2, 3...
    sha256          TEXT NOT NULL,             -- 64-char hex digest
    size_bytes      INTEGER NOT NULL,
    status          TEXT NOT NULL,             -- HEALTHY | DEGRADED | UNAVAILABLE
    updated_at      INTEGER NOT NULL           -- Unix epoch ms
);

CREATE TABLE IF NOT EXISTS replicas (
    file_id         TEXT NOT NULL,
    version         INTEGER NOT NULL,
    node_id         TEXT NOT NULL,             -- e.g. "storage-1"
    storage_key     TEXT NOT NULL,             -- "<file_id>_v<version>"
    verified_at     INTEGER NOT NULL,
    PRIMARY KEY (file_id, version, node_id)
);

CREATE TABLE IF NOT EXISTS operations (
    operation_id    TEXT PRIMARY KEY,          -- Client UUID v4 for idempotent retries
    file_id         TEXT NOT NULL,
    result_version  INTEGER NOT NULL,
    status          TEXT NOT NULL,             -- COMMITTED | CONFLICT
    result_name     TEXT NOT NULL,             -- Primary name or "<stem>.conflict-<client>-<ts>.<ext>"
    created_at      INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS storage_nodes (
    node_id         TEXT PRIMARY KEY,
    address         TEXT NOT NULL,             -- "host:port"
    status          TEXT NOT NULL,             -- ONLINE | OFFLINE
    free_bytes      INTEGER NOT NULL,
    last_seen       INTEGER NOT NULL
);
```

### 3.2 Client Local Metadata (`local.db`)

```sql
CREATE TABLE IF NOT EXISTS cached_files (
    file_id         TEXT PRIMARY KEY,
    name            TEXT UNIQUE NOT NULL,
    version         INTEGER NOT NULL,
    sha256          TEXT NOT NULL,
    size_bytes      INTEGER NOT NULL,
    cache_state     TEXT NOT NULL,             -- VALID | STALE_UNVERIFIED | INVALIDATED
    local_path      TEXT NOT NULL,             -- cache/<file_id>
    updated_at      INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS pending_ops (
    operation_id    TEXT PRIMARY KEY,
    op_type         TEXT NOT NULL,             -- UPLOAD | UPDATE
    file_name       TEXT NOT NULL,
    base_version    INTEGER NOT NULL,          -- 0 for new file, else cached base_version
    pending_path    TEXT NOT NULL,             -- pending/<operation_id>
    sha256          TEXT NOT NULL,
    size_bytes      INTEGER NOT NULL,
    sync_state      TEXT NOT NULL,             -- PENDING | IN_FLIGHT | SYNCED | CONFLICT | FAILED
    conflict_note   TEXT NOT NULL DEFAULT '',
    created_at      INTEGER NOT NULL
);
```

---

## 4. On-Disk Storage Layout & Path Safety

- **Storage Node Disk (`<AEGIS_DATA_DIR>/`):**
  - `objects/<file_id>_v<version>.dat` — immutable raw file payload (validated strictly as `[a-f0-9-]+_v[0-9]+`; user filenames never touch disk paths).
  - `tmp/<uuid>.tmp` — staging path (`write -> fsync -> SHA-256 verify -> rename`).
- **Client Disk (`<AEGIS_DATA_DIR>/`):**
  - `cache/<file_id>` — whole-file local cache copy.
  - `local.db` — SQLite3 cache index and persistent operation queue.

---

## 5. Web Dashboard Screens & Component Blocks (`src/ui/web/`)

The zero-CDN localhost UI (`http://localhost:8081`) is organized into a persistent control shell + **3 functional screens** (plus two action modals):

1. **Left Rail (Sidebar) & Top Bar:**
   - **Venus Agent Telemetry Card:** `client_id`, `coordinator:9000` target, real `ONLINE` / `OFFLINE` / `CHECKING` badge, and a live 24-bar `OP_PING HEARTBEAT` history strip (driven by `/local/status`).
   - **Tab Switcher (`1/2/3` / URL hash `#files`, `#sync`, `#cluster`):** Switches between the 3 core screens.
   - **Coordinator API Popover (`Coordinator Telemetry`):** Sets HTTP/HTTPS telemetry URL and Bearer Token (`sessionStorage`).
   - **Top Bar Controls:** Global filter (`/`), `Live 2s` / `Paused` auto-poller toggle, manual `Refresh` (`R`), `Light`/`Dark` theme toggle, and `Upload File` (`U`).
2. **Screen 1 — `Files & Cache` (`#panel-files`):**
   - **KPI Ribbon (4 cards):** Total cached files/bytes, `VALID CACHE` (0-RPC local reads), `STALE / INVALIDATED`, and `SHARED NAMESPACE` file count.
   - **Local Venus Cache Table:** Files cached/pending locally on disk (`File Name`, `Ver`, `Size`, `Cache State`, `SHA-256`, `Updated`, `Open` / `Download` / `Edit` / `Origin` actions). Works 100% offline.
   - **Shared Cluster Namespace Table:** Authoritative cluster files from `/api/files` (`Health`, `Replicas RF=2`, `Local Sync` comparison, `Get` / `Origin` / `Edit`).
3. **Screen 2 — `Sync Center` (`#panel-sync`):**
   - **KPI Ribbon (4 cards):** `CONNECTION STATE`, `PENDING / IN-FLIGHT` count (survives restarts), `COMMITTED (SYNCED)` count, and `CONFLICTS PRESERVED` count.
   - **Conflict Preservation Inspector (`#conflict-callout`):** Surfaces optimistic conflicts (`.conflict-<client>-<ts>`) with side-by-side `Resolve Conflict` modal (`Keep Server Version`, `Keep My Version`, `Save Merged`).
   - **Offline Operation Queue (`pending_ops`) Table:** FIFO log of `UPLOAD`/`UPDATE` operations, `Base` version, `Sync State`, and conflict/resolution notes; allows opening and editing queued pending files even while offline.
4. **Screen 3 — `Cluster & Replicas` (`#panel-cluster`):**
   - **KPI Ribbon (4 cards):** `COORDINATOR (VICE)`, `STORAGE TIER` (`alive / total`), `REPLICATED FILES`, and `DEGRADED FILES`.
   - **Live Cluster Topology (`#topology-svg`):** Interactive SVG graph connecting Venus clients → Vice Coordinator → 3 Storage Nodes (clickable to filter replicas).
   - **RF=2 Replica Placement Matrix:** Shows per-file `R` / `-` assignment across `s1`, `s2`, `s3` and `RF` count.
   - **Storage Nodes Grid & 200-Event Audit Stream:** Live 3s node heartbeat stats (`ONLINE`/`OFFLINE`, free space, `last_seen`) + Coordinator `/api/events` stream of commits, callbacks, conflicts, and `RF=2` repairs.
