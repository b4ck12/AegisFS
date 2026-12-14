# 01 — Project Overview

## 1. Executive Summary

**AegisFS 2.0** is an **AFS-inspired high-availability distributed file system with 5-minute offline synchronization**, written in **C (C11)** using **32-byte Binary TCP RPC**, **POSIX Threads (`pthreads`)**, **SQLite3 (`libsqlite3`)**, **OpenSSL SHA-256/TLS**, a **localhost Web Dashboard**, **Docker Compose**, and **AWS EC2**.

Built for the USTH Distributed Systems midterm project (`261ICT3012.L1`, Topic 6) in **5 days** by **7 engineers working in parallel**, AegisFS 2.0 enables **two or more independent clients** to share files through a **Vice-style Coordinator** backed by **3 Storage Nodes (`RF = 2` whole-file replication)**. Each client runs a **Venus-style Client Agent** (`aegis-client`) with a whole-file cache and persistent SQLite offline queue: when the network connection to the server drops for **5 minutes (300 seconds)**, clients keep reading cached files (`STALE_UNVERIFIED`) and queuing local uploads/edits (`PENDING`) across restarts, then automatically synchronize and preserve conflicts cleanly upon reconnect. If a Storage Node crashes or suffers disk corruption (*bit-rot*), online clients fail over seamlessly while the Coordinator repairs redundancy back to `RF = 2`.

---

## 2. Official Course Requirements & Design Alignment

| Requirement Source | Requirement | How AegisFS 2.0 Satisfies It (in C11) | Why It Truly Satisfies the Requirement | Primary Owner(s) |
| :--- | :--- | :--- | :--- | :--- |
| **Course Spec (Topic 6)** | **At least 2 clients sharing files through a node server** | Multiple identical `aegis-client` instances (`client-a`, `client-b`, expandable to `client-c...`) sharing files via Coordinator + 3 Storage Nodes | Single authoritative SQLite WAL catalog (`coordinator.db`) guarantees a unified namespace while every client keeps isolated local state (`local.db`, `cache/`, `pending/`). | P2, P4, P5, P7 |
| **Course Spec (Topic 6)** | **Upload and download files** | Streaming 64 KiB slice TCP RPC `OP_UPLOAD_START` and `OP_DOWNLOAD_FILE` (`<= 50 MiB` bound) via CLI & Web UI | Keeps memory flat (`~64 KiB`/stream), protects headers/payloads with CRC32, and verifies end-to-end SHA-256 before caching or committing. | P1, P2, P4, P6 |
| **Course Spec (Topic 6)** | **Still work during 5-min (300s) server disconnect, then reconnect** | Real `OP_PING` timeout (`2000 ms`, every 3s) flips `OFFLINE`; cached & pending files stay readable (`STALE_UNVERIFIED`), edits persist in `pending/` + `local.db`, FIFO sync + follow-up rebase run on reconnect | Uses real TCP socket failure rather than fake UI toggles; survives container/process restarts; prevents silent overwrites via `operation_id` dedup + `.conflict-<client>-<ts>.<ext>` copies. | P4, P5 |
| **Course Spec (Topic 6)** | **RPC-based communications** | Custom 32-byte big-endian binary TCP RPC (`include/aegis_proto.h`, 17 opcodes) with `request_id`, CRC32, and streaming chunks | Separates RPC control/data plane cleanly from the localhost HTTP UI; guarantees strict binary framing and fast transfers in pure C11. | P1, P2, P3 |
| **Lecturer Ref (AFS)** | **Vice / Venus, Whole-File Caching, Callbacks & Session Semantics** | Coordinator (+ 3 Storage) = Vice; `aegis-client` = Venus; `cache/<file_id>`; `OP_WATCH_EVENTS` push callback break + 5s `OP_GET_VERSION` poll fallback; close-to-open upload commits | Eliminates repeat network reads on warm `VALID` hits (`0 RPC`) while invalidating stale online caches promptly when another client commits a new version. | P2, P3, P4 |
| **`AegisFS-2.docx`** | **High Availability & Self-Healing (`RF=2` on 3 Storage Nodes)** | Dual-node replication, read failover, bit-rot eviction, 3s heartbeats, wiped-disk rejoin reconciliation, background repair worker | Surviving replica serves downloads immediately with 0 errors and Coordinator automatically heals `RF=2` onto the 3rd standby node after 3 missed beats (~10s). | P6 |
| **`AegisFS-2.docx` & `TODO.md`** | **Web Dashboard, AWS Cloud, C Language, 7 Roles + Slides, 5 Days** | Localhost HTML/JS Dashboard (`:8081/:8082`) + Coordinator API (`:8080`), 6-container Docker Chaos Lab, AWS EC2 (TLS + token), 7 × 14.28% modules | Every architectural layer is inspectable via live telemetry (`OP_PING`, `pending_ops`, `RF=2` matrix, audit stream) without violating offline operation. | P3, P7, All 7 |

---

## 3. Scope Freeze & Presentation Focus

### Core Deliverables (Focus of 10–12 Minute Evaluation)
1. **RPC Core & Shared Files:** Binary TCP RPCs (`OP_AUTH_HANDSHAKE`, `OP_PING`, `OP_LIST_FILES`, `OP_GET_VERSION`, `OP_UPLOAD_START`, `OP_DOWNLOAD_FILE`, `OP_WATCH_EVENTS`; Storage `OP_PUT_FILE_START`, `OP_GET_FILE`, `OP_DELETE_FILE`, `OP_STORAGE_HB`), `coordinator.db` SQLite metadata, and flat logical names (`/` and `..` rejected) backed by UUID-keyed disk storage.
2. **Client Cache & 300s Offline Mode:** Per-client `cache/`, `pending/`, and `local.db`; real `OP_PING` network detection (`ONLINE` / `OFFLINE`); reading cached & pending files offline (`STALE_UNVERIFIED`); durable FIFO queue surviving restarts.
3. **Reconnect Sync & Conflict Handling:** FIFO queue replay on reconnect with `operation_id` dedup, follow-up rebase, and `base_version` check inside SQLite `BEGIN IMMEDIATE` transactions; non-destructive conflict preservation (`<stem>.conflict-<client>-<ts>.<ext>` alongside `v2`).
4. **Replication (`RF=2`) & Self-Healing:** 3 C Storage Nodes with separate disks; `tmp -> fsync -> SHA-256 -> rename`; 3s heartbeats (`OFFLINE` after `10,000 ms`); read failover + bit-rot eviction; background repair thread restoring `RF=2`.
5. **Localhost Web Dashboard & Chaos Lab:** Zero-CDN 3-screen UI (`Files & Cache`, `Sync Center`, `Cluster & Replicas`) + `make test-e2e` Docker Chaos Lab + optional AWS EC2 multi-VM deployment.

> **Defense Tip (Instructor Feedback):** During the 10–12 minute talk, prioritize **architecture, connection rationale, UI screen walkthrough, and Topic 6/AFS guarantees** rather than listing extra edge-case bells and whistles unless asked. Only cite behavior your speaker can explain end-to-end.

### Explicitly Out-of-Scope
- Multi-Coordinator Raft/Paxos consensus (Coordinator is a single SQLite-backed control-plane node; Raft is Future Work).
- FUSE kernel mount or OpenAFS kernel module.
- Kubernetes, MapReduce compute framework, or 4 MiB sub-file chunking.

---

## 4. Acceptance Criteria (6 Mandatory Demo Scenarios)

| # | Scenario | Pass Criteria |
| :--- | :--- | :--- |
| **1** | **Two Clients Sharing** | Client A uploads a file (`<= 50 MiB`); Client B downloads via RPC and matches SHA-256. Measure cold RPC latency vs. warm `cache/` hit (`0 RPC`). |
| **2** | **300-Second Offline Operation** | Physically disconnect Client A from Coordinator for `>= 300s`. A reads cached files (`STALE_UNVERIFIED`), queues upload/edit locally; `PENDING` survives container/process restart. |
| **3** | **Reconnect Sync & Conflict** | Reconnect Client A -> queued ops auto-sync FIFO; Client B sees new file. Concurrent edit of `v1` by A (offline) and B (online) preserves B's `v2` AND A's `<stem>.conflict-client-a-<ts>.<ext>`. |
| **4** | **Storage Node Failure & Self-Heal** | Kill 1 of 3 Storage Nodes; uncached Client B still downloads with matching SHA-256 via failover; detection (`~10s`) and background repair restore `RF=2` onto standby node 3. |
| **5** | **Retry Idempotency & Restart** | Mid-RPC timeout / Coordinator restart never creates duplicate file versions (`operation_id` dedup -> `OP_STATUS_DEDUP`) and preserves SQLite metadata & replica pointers. |
| **6** | **AWS EC2 Cloud Run** | Separate physical laptops connect to Coordinator on AWS EC2 over OpenSSL `TLSv1.2+` + bearer token; record real RTT (`ms`), throughput (`MB/s`), and AWS cost. |
