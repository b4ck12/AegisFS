# 01 — Project Overview

## 1. Executive Summary

**AegisFS 2.0** is an **AFS-inspired high-availability distributed file system with offline synchronization**, written in **C (C11)** using **TCP Binary RPC**, **POSIX Threads (`pthreads`)**, **SQLite3 (`libsqlite3`)**, **OpenSSL SHA-256/TLS**, a **localhost Web Dashboard**, **Docker Compose**, and **AWS EC2**.

Built for the USTH Distributed Systems midterm project (`261ICT3012.L1`, Topic 6) in **5 days** by **7 engineers working in parallel**, AegisFS 2.0 enables **two or more independent clients** to share files through a **Vice-style Coordinator** backed by **3 Storage Nodes (`RF = 2` whole-file replication)**. Each client runs a **Venus-style Client Agent** with a whole-file cache and persistent SQLite offline queue: when the network connection to the server drops for **5 minutes (300 seconds)**, clients continue reading cached files and queuing local uploads/edits (`PENDING`), then automatically synchronize and preserve conflicts safely upon reconnect. If a Storage Node crashes, online clients download transparently from healthy replicas while the Coordinator self-heals redundancy back to `RF = 2`.

---

## 2. Official Course Requirements & Design Alignment

| Requirement Source | Requirement | How AegisFS 2.0 Satisfies It (in C11) | Primary Owner(s) |
| :--- | :--- | :--- | :--- |
| **Course Spec (Topic 6)** | **At least 2 clients sharing files through a node server** | Two independent C Client Agents (`client-a`, `client-b`) with separate `cache/`, `pending/`, and `local.db` sharing files through Coordinator + 3 Storage Nodes | P2, P4, P5, P7 |
| **Course Spec (Topic 6)** | **Upload and download files** | Streaming 64 KiB slice TCP RPC `OP_UPLOAD_FILE` and `OP_DOWNLOAD_FILE` (<= 50 MiB demo limit) verified end-to-end with SHA-256 | P1, P2, P4, P6 |
| **Course Spec (Topic 6)** | **Still work during 5-min (300s) server disconnect, then reconnect** | Real `OP_PING` timeout (3–5s) switches client to `OFFLINE`; cached files stay readable, edits/uploads stage in `pending/` + `local.db`, FIFO sync replays on reconnect | P4, P5 |
| **Course Spec (Topic 6)** | **RPC-based communications** | Custom length-prefixed 32-byte binary TCP RPC protocol (`include/aegis_proto.h`) with request IDs, deadlines, `operation_id` dedup & push callback stream | P1, P2, P3 |
| **Lecturer Ref (AFS)** | **Vice / Venus, Whole-File Caching, Callbacks & Session Semantics** | Coordinator = Vice; Client Agent = Venus; whole-file cache on download; persistent push TCP callback stream (`OP_WATCH_EVENTS`) + 5s polling fallback; close-to-open session semantics | P2, P3, P4 |
| **`AegisFS-2.docx`** | **High Availability & Self-Healing (`RF=2` on 3 Storage Nodes)** | Each file version replicated across 2 of 3 independent C Storage Nodes; 3s heartbeats, failover download, and background self-healing repair worker | P6 |
| **`AegisFS-2.docx` & `TODO.md`** | **Web Dashboard, AWS Cloud, C Language, 7 Roles + Slides, 5 Days** | Localhost HTML/JS Dashboard served via C HTTP/JSON API, Docker Compose Chaos Lab, AWS EC2 (TLS + token), strict 7 × 14.28% C modules & 16 slides in 5 days | P3, P7, All 7 |

---

## 3. Scope Freeze (5-Day C11 Delivery)

### In-Scope (Must Deliver in 5 Days)
1. **RPC Core & Shared Files:** Binary TCP RPCs (`OP_PING`, `OP_LIST_FILES`, `OP_GET_VERSION`, `OP_UPLOAD_FILE`, `OP_DOWNLOAD_FILE`, `OP_WATCH_EVENTS`; Storage `OP_PUT_FILE`, `OP_GET_FILE`, `OP_DELETE_FILE`, `OP_STORAGE_HB`), `coordinator.db` SQLite metadata (`file_id`, `name`, `version`, `sha256`, replica locations), and UUID-keyed disk storage (no raw filename path traversal).
2. **Client Cache & 300s Offline Mode:** Per-client `cache/`, `pending/`, and `local.db`; real network `OP_PING` detection (`ONLINE` / `OFFLINE`, no fake UI toggle); reading cached files while offline (`STALE_UNVERIFIED`); queuing uploads/edits across process restarts.
3. **Reconnect Sync & Conflict Handling:** FIFO queue replay on reconnect with `operation_id` idempotency and `base_version` check inside SQLite `BEGIN IMMEDIATE` transaction; conflict preservation (`<stem>.conflict-<client>-<ts>.<ext>` alongside `v2`, zero silent overwrite); push callback invalidation + 5s polling fallback.
4. **Replication (`RF=2`) & Self-Healing:** 3 C Storage Nodes with separate disks; upload commits only when 2 distinct nodes persist and verify SHA-256; 3s heartbeats (`OFFLINE` after 3 misses); read failover on timeout/hash mismatch; background repair thread restoring `RF=2` and flagging `DEGRADED`.
5. **Localhost Web Dashboard & Chaos Lab:** HTML/JS UI (`Files`, `Sync Center`, `Replica Map`, `Event Log`) consuming real C HTTP/JSON APIs (`ONLINE`, `OFFLINE`, `PENDING`, `SYNCED`, `CONFLICT`), plus Docker Compose network disconnect & container kill testing.
6. **AWS EC2 Cloud Deployment:** Local Docker Compose + AWS EC2 deployment (`1 EC2 Coordinator + 3 EC2 Storage Nodes` or budget single-EC2 containers) using OpenSSL TLS + bearer token + Security Groups for 2 physical laptops.

### Explicitly Out-of-Scope
- Multi-Coordinator Raft/Paxos consensus (Coordinator is a single SQLite-backed control-plane node; Raft is Future Work).
- FUSE kernel mount or OpenAFS kernel module.
- Kubernetes, MapReduce compute framework, or 4 MiB sub-file chunking (whole-file `RF=2` is the core baseline per `AegisFS-2.docx`).

---

## 4. Acceptance Criteria (6 Mandatory Demo Scenarios)

| # | Scenario | Pass Criteria |
| :--- | :--- | :--- |
| **1** | **Two Clients Sharing** | Client A uploads a file (<= 50 MiB); Client B downloads via RPC and matches SHA-256. Measure cached local read latency vs. server download latency. |
| **2** | **300-Second Offline Operation** | Physically disconnect Client A from Coordinator for `>= 300s`. A reads cached files (tagged `STALE_UNVERIFIED`), saves new upload/edit locally; UI shows `PENDING` across process restart. |
| **3** | **Reconnect Sync & Conflict** | Reconnect Client A -> queued ops auto-sync; Client B sees new file. Concurrent edit of `v1` by A (offline) and B (online) preserves B's `v2` AND A's `conflict-A` copy. |
| **4** | **Storage Node Failure & Self-Heal** | Kill 1 of 3 Storage Nodes; uncached Client B still downloads with matching SHA-256; measure detection time (`~9–10s`) and repair time to restore `RF=2` on the 3rd node. |
| **5** | **Retry Idempotency & Restart** | Mid-RPC timeout / Coordinator restart never creates duplicate file versions (`operation_id` deduplication) and never drops SQLite metadata or pending queue items. |
| **6** | **AWS EC2 Cloud Run** | Two physical laptops connect to Coordinator on AWS EC2 over TLS + token; record RTT latency, transfer throughput (`MB/s`), and actual AWS cost. |
