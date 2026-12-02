# 06 — Master 7-Person Parallel Task Matrix (14.28% Equal Split)

Following `AegisFS-2.docx` (*"Chia công việc theo module; thống nhất `.proto` trước và cùng test tích hợp sau mỗi giai đoạn"*), this plan divides **AegisFS 2.0** across **7 engineers equally (`14.28%` each)**. Every person owns production Go/Web code, unit tests, integration testing, and **2–3 presentation slides**.

---

## 1. Equal Workload Distribution (100% = 7 × 14.28%)

| Person | Role Title | Module Group (`AegisFS-2.docx`) | Owned Code & Deliverables | Share | Slide Ownership |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Person 1** | gRPC / Protobuf Contracts, Transport & Security Lead | **Proto & Transport** | `go.mod`, `proto/aegisfs.proto`, `gen/aegisfspb/`, `pkg/common/` (TLS, bearer token interceptor, SHA-256, config, logging) + RPC contract tests | **14.28%** | Slides 2–3 (gRPC `.proto`, 64 KiB streaming, TLS + token, SHA-256) |
| **Person 2** | Vice Coordinator Core, SQLite Metadata & Conflict Engine Lead | **B — Coordinator (Core)** | `coordinator/main.go`, `coordinator/db.go`, `coordinator/service.go` (`UploadFile`, `DownloadFile`, `ListFiles`, `GetFileVersion`, `Ping`, `operation_id` dedup, `base_version` conflict preservation) | **14.28%** | Slides 4–5 (Vice metadata SQLite tx, session semantics, conflict copy preservation) |
| **Person 3** | AFS Callback Stream & Coordinator Telemetry API Lead | **B — Coordinator (AFS Callbacks & API)** | `coordinator/callbacks.go` (`WatchEvents` gRPC stream, callback break fan-out), `coordinator/api_status.go` (JSON status/replica/repair events API for Dashboard) | **14.28%** | Slides 6–7 (AFS callback promises/breaks, 5s polling fallback, live telemetry API) |
| **Person 4** | Venus Client Cache & Online/Offline State Lead | **A — Client (Cache & State)** | `client/cache.go` (`cache/` whole-file store, SHA-256 verification, `local.db` cache table), `client/state.go` (3–5s `Ping` probe -> `ONLINE`/`OFFLINE`, invalidation listener, stale-read tagging) | **14.28%** | Slides 8–9 (Venus whole-file cache, warm vs cold read speed, Ping state machine) |
| **Person 5** | Venus Offline Queue, Reconnect Sync & CLI Lead | **A — Client (Offline Queue & Sync)** | `client/main.go`, `client/offline_queue.go` (`pending/`, SQLite persistent queue across restarts), `client/syncer.go` (FIFO reconnect replay, retry backoff, conflict handling) | **14.28%** | Slides 10–11 (Coda-style offline queue, 300s disconnect & reconnect sync results) |
| **Person 6** | Storage Nodes, `RF = 2` Replication & Self-Healing Lead | **C — Storage & Repair** | `storage/main.go`, `storage/disk.go` (UUID-keyed disk store, atomic temp+rename), `coordinator/replication.go` (`RF=2` commit, failover download), `coordinator/repair.go` (3s heartbeat, `OFFLINE`, repair worker) | **14.28%** | Slides 12–13 (Storage layout, `RF=2` replication, 3s heartbeats & autonomous self-healing) |
| **Person 7** | Web Dashboard UI, Docker Chaos Lab, AWS EC2 & QA Lead | **D — UI / DevOps / QA** | `ui/server.go`, `ui/web/` (Files, Sync Center, Replica Map, Logs), `Makefile`, `deploy/` (Dockerfiles, Compose, AWS EC2 + TLS scripts), `tests/e2e/` (6-scenario verification) & deck assembly | **14.28%** | Slides 1 & 14–16 (Intro, Web UI, Docker Chaos Lab, AWS EC2 benchmarks, Live Demo) |

---

## 2. Parallel Execution & Roadmap Synchronization

```mermaid
flowchart LR
    P0["Stage 0 (All 7): Freeze proto/aegisfs.proto + go.mod + Makefile"]
    P0 --> R1["Roadmaps 1-2: Core RPC + Storage + Venus Cache/Ping + Pending Queue + Compose"]
    R1 --> G1["Integration Gate 1: Two Clients Upload/Download + 300s Offline Queue Survives Restart"]
    G1 --> R2["Roadmaps 3-4: Conflict Sync + AFS Callbacks + 3 Storage Nodes (RF=2) + Self-Healing"]
    R2 --> G2["Integration Gate 2: Conflict Copy Preserved + Storage Kill Heals RF=2 Automatically"]
    G2 --> R3["Roadmaps 5-6: Web Dashboard + Chaos Lab + AWS EC2 (2 Real Laptops) + 6-Scenario Benchmarks"]
    R3 --> G3["Final Gate: Slides + Backup Recording + Rehearsal"]
```

---

## 3. Staged Parallel Execution Plan (Aligned to `AegisFS-2.docx` Roadmaps 1–6)

### Stage 0 — Contract Freeze (Day 1 Morning — All 7)
- Finalize `proto/aegisfs.proto`, regenerate `gen/aegisfspb/`, initialize `go.mod` and `Makefile`, and agree on SQLite table schemas (`03-architecture.md`).

### Stage 1 — Roadmaps 01 & 02 in Parallel (RPC Core + Venus Cache & 300s Offline Mode)
- **P1:** Generate `aegisfspb`, build `pkg/common/` (SHA-256 streaming helper, config, TLS/token interceptors, logger), and write RPC round-trip unit tests.
- **P2:** Build `coordinator/db.go` + `service.go` (`UploadFile`, `DownloadFile`, `ListFiles`, `GetFileVersion`, `Ping`, `operation_id` dedup).
- **P3:** Build `coordinator/callbacks.go` subscription registry & `WatchEvents` skeleton + `api_status.go` JSON handler skeleton.
- **P4:** Build `client/cache.go` (`cache/`, `local.db`, SHA-256 verification) + `client/state.go` (3–5s `Ping` timeout -> `ONLINE`/`OFFLINE`).
- **P5:** Build `client/offline_queue.go` (`pending/` + SQLite queue persistence across restarts) + `client/main.go` CLI commands.
- **P6:** Build `storage/disk.go` + `storage/main.go` (`PutFile`, `GetFile`, `DeleteFile` with UUID keys and atomic `tmp -> fsync -> rename`).
- **P7:** Build `Makefile`, Dockerfiles, `docker-compose.yml` (`coordinator`, `storage-1`, `client-a`, `client-b`), and `ui/` skeleton.
- **Gate 1 Check:** Client A uploads -> Client B downloads matching SHA-256; disconnect Client A for 300s -> cached reads & local pending uploads work and survive container restart.

### Stage 2 — Roadmaps 03 & 04 in Parallel (Conflict Sync, AFS Callbacks, `RF = 2` & Self-Healing)
- **P1:** Verify deadline & TLS/token enforcement across all client/coordinator/storage RPCs.
- **P2:** Add `base_version` conflict detection inside atomic SQLite transactions creating `<name>.conflict-<client>-<ts>.<ext>`.
- **P3:** Wire `WatchEvents` callback break broadcast on every commit + client invalidation integration + full Coordinator `/api/status` & `/api/events`.
- **P4:** Wire `WatchEvents` invalidation + 5s `GetFileVersion` fallback polling + `STALE_UNVERIFIED` offline cache tagging.
- **P5:** Complete `client/syncer.go` FIFO reconnect sync, exponential backoff retry, and conflict notification surface.
- **P6:** Expand to 3 Storage Nodes, implement `coordinator/replication.go` (`RF=2` commit + read failover) and `coordinator/repair.go` (3s heartbeat, `OFFLINE`, background repair worker, `DEGRADED` status).
- **P7:** Build full `ui/web/` (`Files`, `Sync Center`, `Replica Map`, `Event Log`) and expand `docker-compose.yml` to 3 Storage Nodes with separate volumes.
- **Gate 2 Check:** Concurrent offline/online edit preserves `v2` + conflict copy; killing `storage-2` still serves downloads and auto-heals `RF=2` onto `storage-3`.

### Stage 3 — Roadmaps 05 & 06 (Chaos Lab, AWS EC2, 6 Scenarios & Presentation)
- **All 7:** Run the 6 mandatory test scenarios (`tests/e2e/run_e2e.sh`) locally in Docker, then deploy to **AWS EC2** (P7 leads infra; all test with 2 physical laptops over TLS + token).
- **All 7:** Record actual metrics (cache vs server latency, 300s offline sync trace, detection/repair times, AWS RTT/MB/s/cost), build assigned slides, record 1080p backup video, and complete 2 full rehearsals.

---

## 4. Role Playbooks (`docs/tasks/`)

1. [Person 1 — gRPC / Protobuf Contracts, Transport & Security](./tasks/person-1-grpc-contracts.md)
2. [Person 2 — Vice Coordinator Core, SQLite Metadata & Conflict Engine](./tasks/person-2-coordinator-metadata.md)
3. [Person 3 — AFS Callback Stream & Coordinator Telemetry API](./tasks/person-3-afs-callbacks.md)
4. [Person 4 — Venus Client Cache & Online/Offline State Machine](./tasks/person-4-client-cache.md)
5. [Person 5 — Venus Offline Queue, Reconnect Sync & CLI](./tasks/person-5-offline-sync.md)
6. [Person 6 — Storage Nodes, RF=2 Replication & Self-Healing](./tasks/person-6-storage-healing.md)
7. [Person 7 — Web Dashboard UI, Docker Chaos Lab, AWS EC2 & QA Lead](./tasks/person-7-ui-cloud-qa.md)
