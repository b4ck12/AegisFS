# 02 — System Design: AFS Foundations, Offline Sync & High Availability

This document explains how **AegisFS 2.0** combines the **Andrew File System (AFS)** design (from the course reference), **Coda-inspired disconnected operation**, and **cloud-ready storage replication**.

---

## 1. Applying AFS Principles (Lecturer Reference Alignment)

Traditional AFS scales by moving caching and file operations onto clients while keeping the server authoritative on metadata and invalidations. AegisFS 2.0 implements these four AFS concepts at the application layer (no kernel module or OpenAFS installation required):

| AFS Concept | Classic AFS Definition | AegisFS 2.0 Implementation |
| :--- | :--- | :--- |
| **Vice (Server Tier)** | Dedicated file servers holding authoritative files, metadata, and namespace | **Coordinator** (metadata, versions, callback registry, repair orchestration) + **3 Storage Nodes** (persistent file data) |
| **Venus (Client Tier)** | User-space agent on each workstation managing local disk cache & RPCs | **Client Agent** (`cache/`, `pending/`, `local.db`, CLI + localhost Dashboard API) |
| **Whole-File Caching** | Fetch the *entire file* on open/download rather than individual blocks; serve reads/writes locally | Client downloads full file (<= 50 MiB demo limit), verifies SHA-256, stores in `cache/<file_id>`, and serves subsequent reads locally without network round-trips |
| **Callback Promises & Breaks** | Server promises to notify clients if a cached file changes; on mutation, server breaks callbacks to invalidate stale caches | `WatchEvents` **gRPC server streaming**: when a client commits a new version, Coordinator pushes `FILE_UPDATED` invalidation to other connected clients. If stream drops, clients fall back to `GetFileVersion` polling every **5s** and upon reconnect |
| **Session (Close-to-Open) Semantics** | Local edits are private until closed/flushed; other clients see updates only after commit completes | Users edit files locally in external editors and commit/upload via Client Agent. Changes become visible globally only after atomic Coordinator commit (`version` increment) |

---

## 2. Offline Operation & Synchronization (Coda-Inspired 5-Minute Survival)

To satisfy the requirement *"still work under condition of losing connection to server in 5 min then being reconnected after that"*:

### 2.1 Real Connectivity State Machine (No Fake Toggles)
- Client Agent sends `Ping` RPC to Coordinator every **3–5 seconds** with a short RPC deadline (e.g., `2s`).
- Consecutive RPC timeout/transport failure transitions Client state from **`ONLINE`** -> **`OFFLINE`**.
- Successful `Ping` transitions **`OFFLINE`** -> **`ONLINE`** and immediately triggers the **Reconnect Sync Loop**.

### 2.2 Behavior While `ONLINE` vs. `OFFLINE`

| Action | When `ONLINE` | When `OFFLINE` (up to & beyond 300s) |
| :--- | :--- | :--- |
| **Read / Download** | Serve from `cache/` if callback valid & version matches; otherwise stream from Storage via Coordinator, verify SHA-256, update `cache/` | Serve directly from `cache/` (or latest local `pending/` copy). UI tags cached files as **`STALE_UNVERIFIED` ("may be outdated")** since server callbacks cannot arrive. Uncached files cleanly report **`UNAVAILABLE_OFFLINE`** |
| **Create / Upload / Edit** | Stream directly to Coordinator -> 2 Storage Nodes -> update `cache/` with `SYNCED` status | Write new/edited bytes into `pending/<op_id>`, record operation (`file_id`, `base_version`, `operation_id`, `sha256`) in SQLite `local.db`, mark status **`PENDING`** |
| **App Restart While Offline** | Resumes normal cache | Both `pending/` files and SQLite queue survive restarts untouched |

### 2.3 Reconnect Synchronization & Safety Invariants
1. **Strict Ordering & Single In-Flight per File:** Queued operations replay sequentially in creation order; only one pending edit per file is kept/coalesced or queued cleanly without mutating an actively transmitting operation.
2. **Safety-First Queue Deletion:** Client **MUST NOT** delete `pending/<op_id>` or mark `SYNCED` until Coordinator confirms durable commit.
3. **Idempotency (`operation_id`):** Every upload/update generates a unique UUID `operation_id`. If a network blip causes a client retry after Coordinator already committed, Coordinator detects `operation_id` in its `operations` table and returns the prior committed result without creating duplicate versions.

### 2.4 Version-Based Conflict Resolution (Zero Silent Overwrite)
- Every file carries a monotonic integer `version` (`v1, v2, ...`).
- When Client A edits `report.txt` offline, it records `base_version = 1`.
- Meanwhile, online Client B commits an update, advancing `report.txt` on Coordinator to `version = 2`.
- When Client A reconnects and submits `(file=report.txt, base_version=1)`:
  - Inside a single **SQLite transaction**, Coordinator compares `base_version == current_version` (`1 != 2`).
  - **Conflict Detected:** Coordinator **keeps `v2`** as the primary `report.txt` AND saves Client A's upload as a separate conflict file (`report.conflict-A-<ts>.txt`, status **`CONFLICT`**), recording an event so both versions are preserved and visible in the Dashboard. No complex auto-merge is attempted.

---

## 3. High Availability, Replication (`RF = 2`) & Self-Healing

AegisFS 2.0 protects against storage node crashes and silent disk corruption:

- **Whole-File Replication (`RF = 2`) across 3 Storage Nodes:**
  - Every committed version of a file (`<file_id>_v<version>`) is persisted on **2 distinct Storage Nodes** before Coordinator commits metadata and returns success to the uploading client.
  - Both Storage Nodes verify the incoming stream's **SHA-256** digest and persist atomically (`write temp -> fsync -> rename`) before acknowledging.
- **Heartbeat & Failure Detection:**
  - Each Storage Node sends `StorageHeartbeat` every **3 seconds** to Coordinator (`node_id`, `free_bytes`, `disk_status`).
  - After **3 missed heartbeats (~9–10 seconds)**, Coordinator marks the node **`OFFLINE`**.
- **Read Failover:**
  - On `DownloadFile`, if the primary Storage Node times out or returns bytes failing **SHA-256** verification, Coordinator/Client transparently fails over to the **2nd healthy replica**.
- **Autonomous Self-Healing Worker:**
  - A background worker on Coordinator scans periodically for committed files whose `healthy_replica_count < RF (2)`.
  - If 1 healthy replica remains and a 3rd healthy Storage Node does not yet hold that file version, Coordinator copies the file from the healthy replica to the 3rd node, verifies **SHA-256**, and atomically updates the `replicas` table in SQLite.
  - If `< 2` healthy Storage Nodes exist in the entire cluster, the file is marked **`DEGRADED`** in metadata and surfaced on the Dashboard until a node joins/recovers.
  - When an offline Storage Node rejoins, it reconciles its stored file IDs against Coordinator metadata, pruning obsolete/deleted files.

---

## 4. Security, Cloud Topology & Known Trade-Offs

- **Cloud Transport Security:** On AWS EC2, gRPC traffic between Clients and Coordinator uses **TLS** plus a **shared client bearer token** in gRPC metadata; Storage Nodes sit inside a private VPC subnet reachable only by Coordinator via AWS Security Groups.
- **Documented System Limitations (Honesty in Design):**
  - Uncached files cannot be downloaded while `OFFLINE`.
  - Coordinator is a single control-plane instance backed by SQLite (high availability applies to Storage Nodes and offline Client availability; multi-Coordinator Raft is Future Work).
  - Losing both replicas of an `RF = 2` file simultaneously makes recovery impossible.
  - Running multiple Docker containers on a single EC2 VM proves *process* fault tolerance, whereas multi-EC2 deployment proves *machine* fault tolerance.
