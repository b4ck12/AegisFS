# AegisFS 2.0

**AFS-Inspired High-Availability Distributed Filesystem with 5-Minute Offline Synchronization (in C11)**  
*USTH Distributed Systems (`261ICT3012.L1`) — Midterm Group Project (Topic 6)*

AegisFS 2.0 allows two or more independent clients to share files over a **custom binary TCP RPC protocol** through a **Vice-style Coordinator** backed by **3 Storage Nodes (`RF = 2` whole-file replication)**. Each client runs a **Venus-style Client Agent** with a whole-file disk cache and persistent SQLite offline queue: during a real **5-minute (300-second) network disconnect**, clients continue reading cached files (`STALE_UNVERIFIED`) and queuing local uploads/edits (`PENDING`) across restarts, then automatically synchronize and preserve conflicting edits safely upon reconnect.

---

## Architecture Overview

```mermaid
flowchart TB
    CA["Client A (Venus)<br/>aegis-client :8081 UI<br/>cache/ + pending/ + local.db"]
    CB["Client B (Venus)<br/>aegis-client :8082 UI<br/>cache/ + pending/ + local.db"]
    CO["Coordinator (Vice)<br/>aegis-coordinator<br/>:9000 Binary RPC &middot; :8080 HTTP API<br/>coordinator.db (SQLite WAL)"]
    S1["Storage 1 (:9101)<br/>Isolated Disk Volume"]
    S2["Storage 2 (:9102)<br/>Isolated Disk Volume"]
    S3["Storage 3 (:9103)<br/>Isolated Disk Volume"]

    CA <-->|"TCP Binary RPC (TLS + Token)"| CO
    CB <-->|"TCP Binary RPC (TLS + Token)"| CO
    CO <-->|"RF=2 Put/Get + 3s Heartbeat"| S1
    CO <-->|"RF=2 Put/Get + 3s Heartbeat"| S2
    CO <-->|"RF=2 Put/Get + 3s Heartbeat"| S3
```

### Core Capabilities
- **C11 Binary TCP RPC:** Fixed 32-byte big-endian frame header (`AEGIS_MAGIC = 0x41454753`), CRC32 header/payload checks, 64 KiB `OP_DATA_CHUNK` streaming (up to 50 MiB demo files), OpenSSL EVP SHA-256 verification, and optional OpenSSL TLS + Bearer Token (`OP_AUTH_HANDSHAKE`).
- **AFS Whole-File Caching & Callbacks:** Clients cache whole files in `cache/<file_id>` + `local.db`; server commits push invalidation via `OP_WATCH_EVENTS` (`OP_EVENT_PUSH`) with 5-second `OP_GET_VERSION` polling fallback.
- **Real 300-Second Offline Operation (Coda-Inspired):** Real `OP_PING` timeouts (no fake UI toggle) switch `ONLINE` ↔ `OFFLINE`; cached files stay readable (`STALE_UNVERIFIED`); offline uploads/edits persist in `pending/` + SQLite `pending_ops` across restarts.
- **Transactional Conflict Preservation:** Coordinator verifies `operation_id` idempotency and optimistic `base_version` inside SQLite `BEGIN IMMEDIATE` transactions; concurrent edits keep `v2` and save the offline copy as `<stem>.conflict-<client_id>-<ts>.<ext>`.
- **Whole-File `RF = 2` Replication & Self-Healing:** Every file version commits only after 2 distinct Storage Nodes persist `tmp -> fsync -> SHA-256 -> rename` under UUID-keyed paths (`<file_id>_v<version>.dat`). Missed heartbeats (~9–10s) mark nodes `OFFLINE`, reads fail over automatically, and a background repair thread restores `RF = 2` onto the 3rd healthy node.
- **Localhost Web Dashboard & Chaos Lab:** Zero-CDN HTML/JS Dashboard (`Files`, `Sync Center`, `Overview & Replica Map`) served directly from C (`:8081` / `:8082`) plus a 6-container Docker Compose Chaos Lab.

---

## Tech Stack

- **Language & Concurrency:** C (C11, `-Wall -Wextra -Werror -pedantic`), POSIX Threads (`pthreads`)
- **Storage & Metadata:** SQLite3 (`libsqlite3`) in WAL mode (`coordinator.db`, `local.db`)
- **Security & Integrity:** OpenSSL (`libssl`, `libcrypto`) for EVP SHA-256 & TLSv1.2+
- **UI & Deployment:** Native HTML/CSS/JS served by C HTTP (`src/ui/`), `Makefile`, Docker Compose, AWS EC2 (`deploy/aws/`)

---

## Quickstart

### 1. Prerequisites (Ubuntu / WSL2 / Debian)
```bash
sudo apt update && sudo apt install -y \
    build-essential gcc make valgrind \
    libsqlite3-dev libssl-dev sqlite3 \
    docker.io docker-compose-v2 git
```

### 2. Build & Run Unit Tests (with ASan/UBSan)
```bash
make check-headers
make all
make test-common   # Person 1: codec, SHA-256, auth, threadpool, TCP streaming
make test-coord    # Person 2: SQLite WAL, dedup, conflict engine, loopback RPC
make test-ui       # Person 7: local UI HTTP/JSON server, path-traversal guard
make test-unit     # Run all available module unit tests
```

### 3. Boot the 6-Container Docker Chaos Lab
```bash
make docker-up
# Open local Web Dashboards:
#   Client A Dashboard: http://localhost:8081
#   Client B Dashboard: http://localhost:8082
#   Coordinator API:    http://localhost:8080/api/status
```

### 4. Run Automated E2E Verification (Scenarios 1–5)
```bash
make test-e2e        # Official run (300-second real docker network disconnect)
make test-e2e-fast   # Quick smoke run (15-second real disconnect)
make docker-down     # Stop containers and clean volumes
```

### 5. LAN & AWS EC2 Deployment (Scenario 6)
- **LAN (2 laptops):** Set `AEGIS_RPC_BIND=0.0.0.0` before `make docker-up` and point the second laptop's `AEGIS_COORD_HOST` to the host LAN IP.
- **AWS EC2 (TLS + Token + VPC Security Groups):** Follow [`deploy/aws/vpc-security-groups.md`](deploy/aws/vpc-security-groups.md), generate certs with [`deploy/aws/gen-tls.sh`](deploy/aws/gen-tls.sh), and provision instances with [`deploy/aws/ec2-setup.sh`](deploy/aws/ec2-setup.sh).

---

## Mandatory Verification Scenarios

| # | Scenario | Verification Goal |
| :---: | :--- | :--- |
| **1** | **Two Clients Sharing** | Client A uploads (`<= 50 MiB`), Client B downloads with matching SHA-256; compare cold RPC vs. warm cache latency. |
| **2** | **300s Offline Mode** | Real `docker network disconnect aegisfs_net client-a` for 300s; A reads cached files (`STALE_UNVERIFIED`) and queues `PENDING` uploads surviving container restart. |
| **3** | **Reconnect & Conflict** | Reconnect auto-syncs queued files to B; concurrent edit of `v1` preserves B's `v2` AND A's `<stem>.conflict-client-a-<ts>.<ext>`. |
| **4** | **Storage Failure & Repair** | `docker compose kill storage-2`; uncached download succeeds via failover and background repair restores `RF = 2` onto `storage-3`. |
| **5** | **Restart & Idempotency** | Coordinator restart preserves SQLite metadata; duplicate `operation_id` retries return `OP_STATUS_DEDUP` without bumping versions. |
| **6** | **AWS EC2 / LAN Run** | Two physical laptops connect over OpenSSL TLS + bearer token; record real RTT (`ms`), throughput (`MB/s`), and cost. |

---

## 7-Person Team Ownership & Documentation

See the full engineering documentation hub in [`docs/README.md`](docs/README.md) and [`AGENTS.md`](AGENTS.md).

| Role | Responsibility | Key Files | Playbook |
| :--- | :--- | :--- | :--- |
| **Person 1** | RPC Protocol, Net/TLS, Hash, Auth & Common Lib | `include/aegis_{types,proto,common}.h`, `src/common/*` | [`person-1-rpc-contracts.md`](docs/tasks/person-1-rpc-contracts.md) |
| **Person 2** | Vice Coordinator Core, SQLite WAL & Conflict Engine | `include/aegis_coord_internal.h`, `src/coordinator/{coord_main,coord_db,coord_service}.c` | [`person-2-coordinator-metadata.md`](docs/tasks/person-2-coordinator-metadata.md) |
| **Person 3** | AFS Callback Stream & Coordinator HTTP API (`:8080`) | `src/coordinator/{callbacks,api_status}.c` | [`person-3-afs-callbacks.md`](docs/tasks/person-3-afs-callbacks.md) |
| **Person 4** | Venus Client Cache & Real Ping/Watch State Machine | `include/aegis_client_internal.h`, `src/client/{cache,state}.c` | [`person-4-client-cache.md`](docs/tasks/person-4-client-cache.md) |
| **Person 5** | Venus Offline Queue, FIFO Reconnect Syncer & CLI | `src/client/{client_main,offline_queue,syncer}.c` | [`person-5-offline-sync.md`](docs/tasks/person-5-offline-sync.md) |
| **Person 6** | Storage Nodes, `RF = 2` Replication & Self-Healing | `src/storage/*`, `src/coordinator/{replication,repair}.c` | [`person-6-storage-healing.md`](docs/tasks/person-6-storage-healing.md) |
| **Person 7** | Web Dashboard UI, Docker Chaos Lab, AWS/TLS, E2E & Makefile | `Makefile`, `src/ui/*`, `deploy/*`, `tests/e2e/run_e2e.sh` | [`person-7-ui-cloud-qa.md`](docs/tasks/person-7-ui-cloud-qa.md) |

---

## Known Limitations & Out-of-Scope

- Uncached files cannot be downloaded while a client is `OFFLINE`.
- Coordinator is a single SQLite-backed control-plane node (multi-Coordinator Raft/Paxos HA is Future Work).
- Simultaneous loss of both replicas for an `RF = 2` file prevents recovery.
- Running 6 containers on a single machine proves process/container fault tolerance, not physical machine fault tolerance (multi-EC2 proves machine-level HA).
- **Explicitly Out-of-Scope:** Raft/Paxos, FUSE/OpenAFS kernel mounts, Kubernetes, MapReduce, and automatic text diff/merge on conflicts.
