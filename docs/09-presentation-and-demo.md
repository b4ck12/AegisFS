# 09 — Presentation Blueprint, Demo Script & Q&A Prep

This guide structures the **16-slide midterm presentation** across all **7 equal speakers** (~2 minutes each) plus a live/recorded demo covering all official requirements (`2+ clients`, `upload/download`, `5-min offline & reconnect`, `C11 binary RPC`, `AFS principles`, `RF=2 self-healing`, `AWS EC2`).

---

## 1. Slide Deck Structure (16 Slides — Equal Share Across 7 Speakers)

| Slide | Speaker | Title | Key Visual / Evidence to Include |
| :--- | :--- | :--- | :--- |
| **1** | **Person 7** | AegisFS 2.0: AFS-Inspired High-Availability DFS (in C) | Topic 6 requirements checklist + team roster (7 equal roles) |
| **2** | **Person 1** | C11 Binary TCP RPC & Streaming Framing | 32-byte `aegis_proto_hdr_t` diagram + 64 KiB slice streaming + `threadpool.c` |
| **3** | **Person 1** | Transport Security, Timeouts & SHA-256 Integrity | OpenSSL TLS + bearer token handshake, `SO_RCVTIMEO`, EVP SHA-256 |
| **4** | **Person 2** | Vice Coordinator & Transactional SQLite (`libsqlite3`) | `coordinator.db` schema + `BEGIN IMMEDIATE` tx + `operation_id` dedup |
| **5** | **Person 2** | AFS Session Semantics & Conflict Preservation | Optimistic `base_version` check + preserving `v2` and `report.conflict-A.txt` |
| **6** | **Person 3** | AFS Callback Promises & Push Invalidation | `OP_WATCH_EVENTS` persistent TCP push sequence + 5s `OP_GET_VERSION` fallback |
| **7** | **Person 3** | C HTTP/JSON Telemetry API & Audit Trail | `/api/status`, `/api/files`, `/api/nodes`, `/api/events` feeding the Dashboard |
| **8** | **Person 4** | Venus Client Agent & Whole-File Caching | `cache/` + `local.db` architecture + cold server fetch vs warm cache latency chart |
| **9** | **Person 4** | Real Connectivity State Machine (`ONLINE` / `OFFLINE`) | 3–5s `OP_PING` timeout state machine + `STALE_UNVERIFIED` offline read warning |
| **10** | **Person 5** | Coda-Inspired 300s Offline Queue & FIFO Syncer | `pending/` + SQLite persistence across restarts + safe delete-after-commit |
| **11** | **Person 5** | 5-Minute Disconnect & Reconnect Conflict Evidence | Real 300s `docker network disconnect` log + `conflict-A` output screenshot |
| **12** | **Person 6** | C Storage Nodes & Whole-File `RF = 2` Replication | UUID-keyed `<file_id>_v<ver>.dat`, atomic `tmp->fsync->rename` across 3 nodes |
| **13** | **Person 6** | Heartbeats, Read Failover & Self-Healing Repair | 3s heartbeat -> `OFFLINE` at ~9–10s -> repair copy to 3rd node + measured repair time |
| **14** | **Person 7** | Localhost Web Dashboard & Docker Chaos Lab | Screenshots of Files, Sync Center (`PENDING`/`CONFLICT`), and Replica Map |
| **15** | **Person 7** | AWS EC2 Cloud Deployment & 6-Scenario Scorecard | Multi-EC2/VPC TLS architecture + real AWS RTT, MB/s, cost & pass/fail matrix |
| **16** | **Person 7** | Live Demo Walkthrough, Limitations & Future Work | Live 2-client / 5-min offline / self-heal demo + honest limits (single Coord -> Raft) |

---

## 2. Live Demo Checklist (3 Minutes — Prepared + 1080p Backup Video)

1. **Pre-Stage Setup:** Open `Client A` (`:8081`), `Client B` (`:8082`), and `Coordinator` (`:8080`) dashboards side-by-side + keep a 1080p pre-recorded screencast of the full 300s offline + storage kill test ready.
2. **Stage Flow:**
   - **Step 1 (2 Clients Share):** Client A uploads `report.txt` (`v1`) -> Client B downloads & verifies SHA-256 (show warm cache vs cold download time).
   - **Step 2 (Offline 300s + Conflict):** Sever Client A's network (`docker network disconnect` / laptop Wi-Fi off); A reads cached `report.txt` (`STALE_UNVERIFIED`) and queues edit + `offline_note.txt` (`PENDING`) across restart; online Client B updates `report.txt` -> `v2`. Reconnect A -> `offline_note.txt` syncs to B, `report.txt` remains `v2`, and `report.conflict-A-*.txt` is preserved!
   - **Step 3 (Storage Kill & Self-Heal):** Kill `storage-2` -> uncached Client B downloads cleanly via `storage-1` failover -> Replica Map shows `repair_thread` copying onto `storage-3` and restoring `RF = 2`.

---

## 3. Anticipated Instructor Q&A Cheat Sheet

1. **Q: How does AegisFS reflect the Andrew File System (AFS) reference?**
   - *A (P3 / P4):* We implement AFS's **Vice/Venus** split, **whole-file caching** (`cache/`), **session (close-to-open) semantics**, and **server-pushed callback breaks** (`OP_WATCH_EVENTS`) with 5s polling fallback, plus Coda-style offline queuing for the 300s disconnect requirement.
2. **Q: Why write custom binary TCP RPC in C instead of HTTP/JSON or gRPC?**
   - *A (P1):* In pure C11, a fixed 32-byte network-order frame header + `OP_DATA_CHUNK` 64 KiB streaming avoids heavy C++ gRPC/Protobuf toolchains, guarantees exact framing (`read_exact`), and supports OpenSSL TLS + SHA-256 directly.
3. **Q: How do you prevent data loss when two clients edit the same file while one is offline for 5 minutes?**
   - *A (P2 / P5):* Each edit stores `base_version`. On reconnect, Coordinator checks `base_version == current_version` inside an atomic SQLite `BEGIN IMMEDIATE` transaction. If another client committed `v2`, Coordinator keeps `v2` and saves the reconnecting edit as `<stem>.conflict-<client>-<ts>.<ext>`.
4. **Q: Why whole-file `RF = 2` instead of 4 MiB chunks?**
   - *A (P6):* Per `AegisFS-2.docx`, whole-file `RF=2` across 3 Storage Nodes delivers true replication, SHA-256 integrity, failover reads, and autonomous self-healing within our 5-day timeline without sub-file chunk GC complexity.
