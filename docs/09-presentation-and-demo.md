# 09 — Presentation Blueprint, Demo Script & Q&A Prep

This guide structures the **16-slide midterm presentation** across all **7 equal speakers** (~2 minutes each) plus a live/recorded demo covering all official requirements (`2+ clients`, `upload/download`, `5-min offline & reconnect`, `RPC`, `AFS principles`, `RF=2 self-healing`, `AWS`).

---

## 1. Slide Deck Structure (16 Slides — Equal Share Across 7 Speakers)

| Slide | Speaker | Title | Key Visual / Evidence to Include |
| :--- | :--- | :--- | :--- |
| **1** | **Person 7** | AegisFS 2.0: AFS-Inspired High-Availability DFS | Topic 6 requirements checklist + team roster (7 equal roles) |
| **2** | **Person 1** | RPC-Based Communication & `.proto` Contracts | `CoordinatorService` & `StorageService` gRPC diagram + 64 KiB streaming |
| **3** | **Person 1** | Transport Security, Deadlines & Integrity | TLS + bearer token flow, RPC timeout deadlines, SHA-256 verification |
| **4** | **Person 2** | Vice Coordinator & Transactional Metadata | SQLite schema (`files`, `replicas`, `operations`) + `operation_id` idempotency |
| **5** | **Person 2** | Session Semantics & Version Conflict Engine | `base_version` optimistic check + `v2` vs `report.conflict-A.txt` preservation |
| **6** | **Person 3** | AFS Callback Promises & Cache Invalidation | `WatchEvents` gRPC server-streaming sequence + 5s `GetFileVersion` fallback |
| **7** | **Person 3** | Coordinator Sync API & Live Event Telemetry | Real-time status/event JSON endpoints powering the Web Dashboard |
| **8** | **Person 4** | Venus Client Agent & Whole-File Caching | `cache/` + `local.db` architecture + cold server fetch vs warm cache latency chart |
| **9** | **Person 4** | Real Connectivity Detection (`ONLINE` / `OFFLINE`) | 3–5s `Ping` timeout state machine + `STALE_UNVERIFIED` offline read warning |
| **10** | **Person 5** | Coda-Inspired 300s Offline Queue & Syncer | `pending/` + SQLite queue persistence across app restarts + FIFO replay |
| **11** | **Person 5** | 5-Minute Disconnect & Reconnect Verification | Actual 300s offline log + Client B seeing synced file + conflict copy screenshot |
| **12** | **Person 6** | Storage Nodes & Whole-File `RF = 2` Replication | 3 Storage Nodes layout (`<file_id>_v<ver>.dat`) + dual-node atomic commit |
| **13** | **Person 6** | Heartbeats, Read Failover & Self-Healing | 3s heartbeat -> `OFFLINE` -> repair copy to 3rd node + measured repair time |
| **14** | **Person 7** | Localhost Web Dashboard & Docker Chaos Lab | Screenshots of Files, Sync Center (`PENDING`/`CONFLICT`), and Replica Map |
| **15** | **Person 7** | AWS EC2 Deployment & 6-Scenario Scorecard | Multi-EC2/VPC architecture + real AWS RTT, throughput (`MB/s`), and cost table |
| **16** | **Person 7** | Live Demo Walkthrough, Limitations & Future Work | Live 2-laptop/Docker demo + honest limits (single Coordinator -> future Raft) & Q&A |

---

## 2. Live Demo Checklist (3 Minutes — Prepared + 1080p Backup Video)

1. **Before Stage:**
   - Have AWS EC2 (or Docker Chaos Lab) running with `Client A` (`:8081`), `Client B` (`:8082`), and `Coordinator` (`:8080`) dashboards open side-by-side.
   - Keep a 1080p pre-recorded screencast of the full 300s disconnect + storage kill test ready in case Wi-Fi drops.
2. **Demo Flow on Stage:**
   - **Step 1 (2 Clients Share):** Client A uploads `report.txt` (`v1`) -> Client B UI/CLI downloads & verifies identical SHA-256 (`cache/` warm read vs cold download timing).
   - **Step 2 (Offline 5-Min Flow + Conflict):** Disconnect Client A from network (`docker network disconnect` or laptop Wi-Fi off; show fast-forwarded timer or live 5-min background run started earlier in the talk!). A reads cached `report.txt`, edits/queues `report.txt` + `offline_note.txt` (`PENDING`), while online Client B updates `report.txt` to `v2`. Reconnect A -> `offline_note.txt` appears on B, `report.txt` stays `v2`, and `report.conflict-A-*.txt` is preserved!
   - **Step 3 (Storage Kill & Self-Healing):** Kill `storage-2` -> uncached Client B downloads cleanly via `storage-1` failover -> Replica Map shows `repair worker` copying missing replica onto `storage-3` and restoring `RF = 2`!

---

## 3. Anticipated Instructor Q&A Cheat Sheet

1. **Q: How does AegisFS reflect the Andrew File System (AFS) reference?**
   - *A (P3 / P4):* We follow AFS's **Vice/Venus** split, **whole-file caching** on the client (`cache/`), **session (close-to-open) semantics** on updates, and **server-pushed callback breaks** (`WatchEvents` gRPC stream) to invalidate stale client caches. We also add Coda-inspired disconnected queuing for the 5-minute offline requirement.
2. **Q: Why does a file read work offline for 5 minutes, and what if the file wasn't cached beforehand?**
   - *A (P4 / P5):* AFS whole-file caching stores previously opened/downloaded files in `cache/`. While disconnected, Venus serves cached files (explicitly marked `STALE_UNVERIFIED` because callbacks cannot arrive) and stages new uploads/edits in `pending/` + SQLite. Uncached files honestly report `UNAVAILABLE_OFFLINE`—you cannot invent uncached bytes offline.
3. **Q: How do you prevent data loss when two clients edit the same file while one is offline for 5 minutes?**
   - *A (P2 / P5):* Each edit records `base_version`. On reconnect, Coordinator checks `base_version == current_version` inside an atomic SQLite transaction. If another client committed `v2` first, Coordinator keeps `v2` and saves the reconnecting client's upload as `report.conflict-<client>-<ts>.txt`, preserving both versions.
4. **Q: Why start with whole-file `RF = 2` instead of 4 MiB chunks?**
   - *A (P6):* Whole-file replication across 3 Storage Nodes gives clean `RF=2` availability, SHA-256 verification, failover reads, and autonomous self-healing within our project timeline without complex partial-chunk garbage collection, while keeping demo files <= 50 MiB fast over gRPC streaming.
5. **Q: What happens if a client retries an upload right after a network blip?**
   - *A (P1 / P2):* Every upload carries a client-generated UUID `operation_id` persisted in SQLite on both client and Coordinator. Replaying the same `operation_id` returns `OP_STATUS_DEDUP` with the already-committed metadata instead of creating duplicate versions.
