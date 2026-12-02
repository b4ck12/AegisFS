# 03 — Technical Architecture

## 1. High-Level System Architecture

```mermaid
flowchart TB
    subgraph ClientA["Client A Workstation / Laptop (Venus Agent)"]
        UI_A["Local Web Dashboard (:8081)"]
        VENUS_A["Client Agent A (CLI + Sync Loop + Ping)"]
        CACHE_A["cache/ + pending/ + local.db (SQLite)"]
        UI_A <--> VENUS_A <--> CACHE_A
    end

    subgraph ClientB["Client B Workstation / Laptop (Venus Agent)"]
        UI_B["Local Web Dashboard (:8082)"]
        VENUS_B["Client Agent B (CLI + Sync Loop + Ping)"]
        CACHE_B["cache/ + pending/ + local.db (SQLite)"]
        UI_B <--> VENUS_B <--> CACHE_B
    end

    subgraph ViceCluster["Server / Cloud Cluster (Vice + Storage Tier)"]
        COORD["Coordinator (:50051 gRPC, :8080 Admin/UI API)"]
        SQLITE[("coordinator.db (SQLite WAL)")]
        REPAIR["Background Repair & Heartbeat Monitor"]
        COORD <--> SQLITE
        REPAIR <--> COORD

        subgraph StorageTier["3 Independent Storage Nodes (RF = 2)"]
            S1["Storage Node 1 (:50061) + Disk 1"]
            S2["Storage Node 2 (:50062) + Disk 2"]
            S3["Storage Node 3 (:50063) + Disk 3"]
        end

        COORD <-->|"PutFile / GetFile / Heartbeat"| S1
        COORD <-->|"PutFile / GetFile / Heartbeat"| S2
        COORD <-->|"PutFile / GetFile / Heartbeat"| S3
    end

    VENUS_A <-->|"gRPC (TLS + Token): Upload, Download, Ping, WatchEvents"| COORD
    VENUS_B <-->|"gRPC (TLS + Token): Upload, Download, Ping, WatchEvents"| COORD
```

---

## 2. Go Repository Layout & 7-Person File Ownership

Every directory and file has **one primary owner** to maximize parallel velocity across the 7-person team:

```text
AegisFS/
├── go.mod / go.sum                     # [P1] Go module & gRPC/SQLite dependencies
├── Makefile                            # [P7] proto-gen, build, test, docker-up, chaos scripts
├── proto/
│   └── aegisfs.proto                   # [P1] FROZEN Day 1: Coordinator, Storage & Callback gRPC contracts
├── gen/aegisfspb/                      # [P1] Generated protobuf + gRPC Go bindings
├── pkg/common/                         # [P1] Shared helpers (config, TLS/token auth, SHA-256, logger)
├── coordinator/                        # Vice Server Daemon (aegis-coordinator)
│   ├── main.go                         # [P2] Server bootstrap, SQLite init, gRPC + Admin HTTP wiring
│   ├── db.go                           # [P2] SQLite schema, transactional commit, operation_id dedup
│   ├── service.go                      # [P2] ListFiles, UploadFile, DownloadFile, GetFileVersion, Ping, Conflict handler
│   ├── callbacks.go                    # [P3] AFS callback registry, WatchEvents gRPC stream, invalidation fan-out
│   ├── api_status.go                   # [P3] HTTP/JSON status & sync-event endpoints for Web Dashboard
│   ├── replication.go                  # [P6] RF=2 dual-node placement, read failover, SHA-256 verification
│   └── repair.go                       # [P6] 3s heartbeat tracker, OFFLINE detection, background self-healing worker
├── storage/                            # Storage Node Daemon (aegis-storage)
│   ├── main.go                         # [P6] Storage gRPC server + 3s heartbeat sender + startup reconciliation
│   └── disk.go                         # [P6] ID-based disk layout (<data>/<file_id>_v<ver>.dat), atomic temp+fsync+rename
├── client/                             # Venus Client Agent (aegis-client)
│   ├── main.go                         # [P5] CLI + background daemon entrypoint + local UI server binding
│   ├── cache.go                        # [P4] cache/ whole-file store, SHA-256 check, local.db cache index
│   ├── state.go                        # [P4] Ping loop (3-5s), ONLINE/OFFLINE transition, callback/polling listener
│   ├── offline_queue.go                # [P5] pending/ disk staging, SQLite queue persistence across restarts
│   └── syncer.go                       # [P5] Ordered reconnect replay, operation_id retry, conflict handling
├── ui/                                 # Localhost Web Dashboard
│   ├── server.go                       # [P7] Embedded/static HTTP server + client/coordinator REST bridge
│   └── web/                            # [P7] HTML/JS (or React build): Files, Sync Center, Replica Map, Logs
├── deploy/                             # Cloud & Container Orchestration
│   ├── Dockerfile.coordinator          # [P7] Coordinator container image
│   ├── Dockerfile.storage              # [P7] Storage Node container image
│   ├── Dockerfile.client               # [P7] Client Agent container image
│   ├── docker-compose.yml              # [P7] 1 Coordinator + 3 Storage Nodes + Client A + Client B
│   └── aws/                            # [P7] EC2 setup scripts, TLS cert gen, Security Group/VPC notes
└── tests/
    ├── unit/                           # [P1..P6] Per-package Go unit tests (`go test ./...`)
    └── e2e/                            # [P7] Automated 6-scenario E2E & 300s offline chaos harness
```

---

## 3. SQLite Data Models

### 3.1 Coordinator Metadata (`coordinator.db`, WAL Mode Enabled)

```sql
CREATE TABLE files (
    file_id         TEXT PRIMARY KEY,          -- UUID (never raw user path on disk)
    name            TEXT UNIQUE NOT NULL,      -- Logical shared path e.g. "report.txt"
    current_version INTEGER NOT NULL,          -- Monotonic: 1, 2, 3...
    sha256          TEXT NOT NULL,             -- Hex digest of current version
    size_bytes      INTEGER NOT NULL,
    status          TEXT NOT NULL,             -- HEALTHY | DEGRADED
    updated_at      DATETIME NOT NULL
);

CREATE TABLE replicas (
    file_id         TEXT NOT NULL,
    version         INTEGER NOT NULL,
    node_id         TEXT NOT NULL,             -- e.g. "storage-1"
    storage_key     TEXT NOT NULL,             -- "<file_id>_v<version>"
    verified_at     DATETIME NOT NULL,
    PRIMARY KEY (file_id, version, node_id)
);

CREATE TABLE operations (
    operation_id    TEXT PRIMARY KEY,          -- Client UUID for idempotent retries
    file_id         TEXT NOT NULL,
    result_version  INTEGER NOT NULL,
    status          TEXT NOT NULL,             -- COMMITTED | CONFLICT
    result_name     TEXT NOT NULL,             -- Normal name or "<name>.conflict-<client>.<ext>"
    created_at      DATETIME NOT NULL
);

CREATE TABLE storage_nodes (
    node_id         TEXT PRIMARY KEY,
    address         TEXT NOT NULL,
    status          TEXT NOT NULL,             -- ONLINE | OFFLINE
    free_bytes      INTEGER NOT NULL,
    last_seen       DATETIME NOT NULL
);
```

### 3.2 Client Local Metadata (`local.db`)

```sql
CREATE TABLE cached_files (
    file_id         TEXT PRIMARY KEY,
    name            TEXT UNIQUE NOT NULL,
    version         INTEGER NOT NULL,
    sha256          TEXT NOT NULL,
    size_bytes      INTEGER NOT NULL,
    cache_state     TEXT NOT NULL,             -- VALID | STALE_UNVERIFIED | INVALIDATED
    local_path      TEXT NOT NULL,             -- cache/<file_id>
    updated_at      DATETIME NOT NULL
);

CREATE TABLE pending_ops (
    operation_id    TEXT PRIMARY KEY,
    op_type         TEXT NOT NULL,             -- UPLOAD | UPDATE
    file_name       TEXT NOT NULL,
    base_version    INTEGER NOT NULL,          -- 0 for new file, else cached version edited
    pending_path    TEXT NOT NULL,             -- pending/<operation_id>
    sha256          TEXT NOT NULL,
    size_bytes      INTEGER NOT NULL,
    sync_state      TEXT NOT NULL,             -- PENDING | IN_FLIGHT | SYNCED | CONFLICT | FAILED
    conflict_note   TEXT,
    created_at      DATETIME NOT NULL
);
```

---

## 4. Disk Storage Layout & Path Safety

- **Storage Node Disk (`<storage_data_dir>/`):**
  - `objects/<file_id>_v<version>.dat` — immutable raw file payload (keyed strictly by UUID + version; user-supplied filenames are **never** joined into OS paths to prevent `../` path traversal).
  - `tmp/<uuid>.tmp` — staging file written + `fsync()` + SHA-256 verified before `os.Rename()` to `objects/`.
- **Client Workstation (`<client_data_dir>/`):**
  - `cache/<file_id>` — whole-file local cache copy.
  - `pending/<operation_id>` — durable staged upload/edit created while offline.
  - `local.db` — SQLite cache index and persistent operation queue.

---

## 5. Cloud & Local Deployment Topologies

| Environment | Topology | Purpose |
| :--- | :--- | :--- |
| **Local Dev & Chaos Lab** | Docker Compose: `coordinator` + `storage-1`, `storage-2`, `storage-3` (3 separate named volumes) + `client-a` + `client-b` | Fast iteration, automated 300s network disconnect (`docker network disconnect`), and storage kill tests; primary **demo backup** |
| **AWS EC2 Optimal** | 1 EC2 (`coordinator`, public gRPC TLS port + Security Group) + 3 EC2 (`storage-1..3` in private VPC subnet, separate EBS volumes) + 2 physical laptops (`Client A`, `Client B`) | Proves real machine fault tolerance & Internet multi-client operation |
| **AWS EC2 Budget** | 1 EC2 running Coordinator + 3 Storage containers (separate Docker volumes) + 2 physical laptops connecting over gRPC TLS + bearer token | Low-cost cloud demo proving 2 real laptops over the Internet |
