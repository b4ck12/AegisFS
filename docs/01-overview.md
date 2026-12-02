# 01 — Project Overview

## 1. Executive Summary

**AegisFS 2.0** is an **AFS-inspired high-availability distributed file system with offline synchronization**, built in **Go** using **gRPC / Protocol Buffers**, **SQLite**, a **localhost Web Dashboard**, **Docker Compose**, and **AWS EC2**.

Designed for the USTH Distributed Systems midterm project (`261ICT3012.L1`, Topic 6), AegisFS 2.0 lets **two or more independent clients** share files through a central **Vice-style Coordinator** backed by **3 Storage Nodes (`RF = 2` whole-file replication)**. Each client runs a **Venus-style Client Agent** with a local whole-file cache and persistent offline operation queue: when the network connection to the server drops for **5 minutes (300 seconds)**, clients keep reading cached files and queuing local uploads/edits (`PENDING`), then automatically synchronize changes and resolve conflicts safely once reconnected. If one storage node fails, online clients continue downloading seamlessly from healthy replicas while the Coordinator self-heals redundancy back to `RF = 2`.

---

## 2. Official Course Requirements & Design Alignment

| Requirement Source | Requirement | How AegisFS 2.0 Satisfies It | Primary Owner(s) |
| :--- | :--- | :--- | :--- |
| **Course Spec (Topic 6)** | **At least 2 clients sharing files through a node server** | Two independent Venus Client Agents (`Client A`, `Client B`) with separate local `cache/` and `local.db` sharing namespace through the Vice Coordinator + Storage Nodes | P2, P4, P5, P7 |
| **Course Spec (Topic 6)** | **Upload and download files** | Streaming/chunked gRPC `UploadFile` and `DownloadFile` (up to 50 MiB demo limit) verified end-to-end with SHA-256 checksums | P1, P2, P4, P6 |
| **Course Spec (Topic 6)** | **Work while disconnected from server for 5 min (300s), then reconnect** | Real Ping timeout (3–5s) switches client to `OFFLINE`; cached files remain readable, edits/uploads queue persistently in SQLite `pending/`, and ordered sync replays automatically on reconnect | P4, P5 |
| **Course Spec (Topic 6)** | **RPC-based communications** | Strongly typed **gRPC over Protocol Buffers** (`proto/aegisfs.proto`) with deadlines, idempotent `operation_id`, and server-streaming callbacks | P1, P2, P3 |
| **Lecturer Ref (AFS)** | **Vice / Venus, Whole-File Caching, Callbacks & Session Semantics** | Coordinator = Vice; Client Agent = Venus; whole-file cache on open/download; gRPC server-stream callback breaks (with 5s version polling fallback); close-to-open session semantics | P2, P3, P4 |
| **`AegisFS-2.docx`** | **High Availability & Self-Healing (`RF=2` on 3 Storage Nodes)** | Each file version replicated across 2 of 3 independent Storage Nodes; 3s heartbeats, failover download, and background self-healing repair worker | P6 |
| **`AegisFS-2.docx`** | **Web Dashboard, Chaos Lab & AWS EC2 Cloud** | Localhost UI (`Files`, `Sync Center`, `Overview/Replica Map`), Docker Compose local cluster, and AWS EC2 deployment with TLS + token auth | P3, P7 |

---

## 3. Scope Freeze (`AegisFS-2.docx` Section 05)

To guarantee a complete, reliable demo within the project sprint, features are strictly split into **Core (Mandatory)**, **Optional Enhancements**, and **Explicitly Excluded**.

### In-Scope (Must Deliver — Roadmaps 1–6)
1. **RPC Framework & Shared Files:** Go + gRPC + Protobuf services (`ListFiles`, `UploadFile`, `DownloadFile`, `GetFileVersion`, `Ping`, `WatchEvents`; Storage `PutFile`, `GetFile`, `DeleteFile`), SQLite metadata (`file_id`, `name`, `version`, `sha256`, replica locations), and ID-based storage on disk (no raw user path traversal).
2. **Client Cache & 300s Offline Mode:** Per-client `cache/`, `pending/`, and `local.db`; real network Ping detection (`ONLINE` / `OFFLINE`, no fake UI toggle); reading cached files while offline; queuing new uploads/edits locally across restarts.
3. **Reconnect Sync & Conflict Handling:** Ordered queue replay on reconnect with `operation_id` idempotency and `base_version` optimistic check inside SQLite transactions; conflict preservation (`report.conflict-A.txt` alongside `v2`, zero silent overwrite); gRPC callback invalidation stream + 5s polling fallback.
4. **Replication (`RF=2`) & Self-Healing:** 3 Storage Nodes with separate disks; upload commits only when 2 distinct nodes persist and verify SHA-256; 3s heartbeats (`OFFLINE` after 3 misses); read failover on timeout/hash mismatch; background repair worker restoring `RF=2` and marking `DEGRADED` when under-replicated.
5. **Localhost Web Dashboard & Chaos Lab:** UI displaying `ONLINE`, `OFFLINE`, `PENDING`, `SYNCED`, `CONFLICT`, local cache state, replica map, and real repair logs; real Docker container stop/network-disconnect tests.
6. **Cloud Deployment:** Local Docker Compose + AWS EC2 deployment (`1 EC2 Coordinator + 3 EC2 Storage Nodes` or budget single-EC2 containers) with gRPC TLS, client auth token, and Security Groups; 2 real laptops connecting over the Internet.

### Optional Stretch Goals (Only After Core 1–6 Pass)
- 4 MiB chunked file splitting (default baseline uses **whole-file `RF=2`** replication per `AegisFS-2.docx`).
- Advanced dashboard visualizations or Cloudflare Tunnel URL for remote dashboard viewing.

### Explicitly Out-of-Scope
- Raft/Paxos multi-Coordinator consensus (Coordinator is single control-plane node with persistent SQLite; note Raft as Future Work).
- FUSE kernel filesystem mount or OpenAFS kernel module.
- Kubernetes or MapReduce compute framework.

---

## 4. Acceptance Criteria (6 Mandatory Demo Scenarios)

| # | Scenario | Pass Criteria |
| :--- | :--- | :--- |
| **1** | **Two Clients Sharing** | Client A uploads a file (<= 50 MiB); Client B downloads via RPC and matches SHA-256. Measure cached local read latency vs. server download latency. |
| **2** | **300-Second Offline Operation** | Physically sever network between Client A and Coordinator for `>= 300s`. A reads cached files (tagged potentially stale if unverified), saves new upload/edit locally; UI displays `PENDING` even across app restart. |
| **3** | **Reconnect Sync & Conflict** | Reconnect Client A -> queued ops auto-sync; Client B sees new file. Concurrent edit of `v1` by A (offline) and B (online) preserves B's `v2` AND A's `conflict-A` copy. |
| **4** | **Storage Node Failure & Self-Heal** | Kill 1 of 3 Storage Nodes; uncached Client B still downloads with matching SHA-256; measure detection time (`~9s`) and repair time to restore `RF=2` on the 3rd node. |
| **5** | **Retry Idempotency & Restart** | Mid-RPC timeout / Coordinator restart never creates duplicate file versions (`operation_id` deduplication) and never drops SQLite metadata or pending queue items. |
| **6** | **AWS EC2 Cloud Run** | Two physical laptops connect to Coordinator on AWS EC2 over TLS + token; record RTT latency, transfer throughput (`MB/s`), and actual AWS cost. |
