# 04 — End-to-End System Flows

This document defines the exact runtime flows across **Venus Client Agents**, the **Vice Coordinator**, and **3 Storage Nodes**, aligning directly with AFS semantics, 5-minute offline resilience, and `RF=2` self-healing.

---

## 1. Online Upload & Whole-File Replication (`RF = 2`)

**Goal:** Client A uploads/updates a file (`<= 50 MiB`); Coordinator writes atomically to 2 of 3 Storage Nodes, commits metadata in SQLite, and breaks callbacks on Client B.

```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A (Venus)
    participant CO as Coordinator (Vice)
    participant S1 as Storage 1
    participant S2 as Storage 2
    participant CB as Client B (Venus)

    CA->>CO: gRPC UploadFile(name, base_version, op_id, sha256, bytes)
    CO->>CO: Check op_id dedup & base_version in SQLite tx
    CO->>CO: Pick 2 ONLINE Storage Nodes (S1, S2)
    par Replicate Whole File (RF=2)
        CO->>S1: PutFile(file_id_vN, sha256, bytes)
        CO->>S2: PutFile(file_id_vN, sha256, bytes)
    end
    S1->>S1: Write tmp -> fsync -> verify SHA-256 -> rename
    S2->>S2: Write tmp -> fsync -> verify SHA-256 -> rename
    S1-->>CO: ACK (OK)
    S2-->>CO: ACK (OK)

    CO->>CO: SQLite Tx Commit (files + replicas + operations)
    CO-->>CA: COMMITTED (file_id, new_version, sha256)
    CA->>CA: Save file to cache/ & update local.db (VALID)

    Note over CO,CB: AFS Callback Break
    CO-->>CB: WatchEvents Stream -> FILE_UPDATED(file_id, new_version)
    CB->>CB: Mark cached_files[file_id] = INVALIDATED
```

---

## 2. Whole-File Caching, Callback Validation & Failover Download

**Goal:** Client B serves valid cached files instantaneously; when cache is missing or invalidated, it downloads via RPC with automatic replica failover.

```mermaid
sequenceDiagram
    autonumber
    participant CB as Client B (Venus)
    participant CO as Coordinator (Vice)
    participant S1 as Storage 1 (Primary)
    participant S2 as Storage 2 (Replica 2)

    CB->>CB: Check local.db cache_state for report.txt
    alt Cache state == VALID & SHA-256 matches
        CB-->>CB: Serve directly from cache/<file_id> (0 network calls!)
    else Cache missing OR INVALIDATED
        CB->>CO: gRPC DownloadFile(name)
        CO->>S1: GetFile(file_id_vN)
        alt S1 returns valid bytes matching SHA-256
            S1-->>CO: Stream bytes
            CO-->>CB: Stream bytes + version + sha256
        else S1 timeout or SHA-256 mismatch
            CO->>S2: Failover GetFile(file_id_vN)
            S2-->>CO: Verified bytes
            CO-->>CB: Stream bytes + version + sha256
            Note over CO: Queue repair check for corrupted/missing S1 replica
        end
        CB->>CB: Verify SHA-256 -> write cache/ -> state = VALID
    end
```

---

## 3. 5-Minute (300s) Disconnection & Reconnect Conflict Sync

**Goal:** Client A loses connection to Coordinator for 300 seconds, keeps working offline, and safely resolves conflicts upon reconnect.

```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A (Venus)
    participant CO as Coordinator (Vice)
    participant CB as Client B (Venus)

    Note over CA,CO: Both A and B cached report.txt at v1
    Note over CA,CO: Network severed at t=0s (for 300s!)

    loop Ping every 3-5s
        CA->>CO: gRPC Ping (timeout 2s)
        CO--xCA: DeadlineExceeded / Unavailable
        CA->>CA: State = OFFLINE; cached files tagged STALE_UNVERIFIED
    end

    Note over CA: User on A reads cached report.txt (v1) & uploads edited report.txt (base_version=1)
    CA->>CA: Write pending/<op_id> + SQLite pending_ops (status=PENDING)

    Note over CB,CO: Meanwhile at t=120s, online Client B edits report.txt -> commits v2!
    CB->>CO: UploadFile(report.txt, base_version=1, op_id_B)
    CO-->>CB: COMMITTED (version=2)

    Note over CA,CO: Network restored at t=300s!
    CA->>CO: gRPC Ping -> OK! State = ONLINE
    CA->>CA: Sync Loop reads pending_ops in FIFO order
    CA->>CO: UploadFile(report.txt, base_version=1, op_id_A, bytes_A)

    CO->>CO: SQLite Tx: base_version (1) != current_version (2) -> CONFLICT!
    CO->>CO: Keep report.txt at v2; store A's copy as report.conflict-A-<ts>.txt (v1)
    CO-->>CA: CONFLICT (kept v2, saved report.conflict-A-<ts>.txt)
    CA->>CA: Mark op CONFLICT, fetch latest report.txt v2 + conflict copy
```

---

## 4. Storage Node Failure & Autonomous `RF = 2` Self-Healing

**Goal:** One of 3 Storage Nodes crashes; online clients continue downloading cleanly while Coordinator restores `RF = 2` automatically.

```mermaid
sequenceDiagram
    autonumber
    participant S1 as Storage 1 (Healthy)
    participant S2 as Storage 2 (Crashes!)
    participant S3 as Storage 3 (Healthy, Empty)
    participant CO as Coordinator Repair Worker (P6)

    loop Every 3 seconds
        S1->>CO: StorageHeartbeat(node=S1, free_bytes)
        S3->>CO: StorageHeartbeat(node=S3, free_bytes)
    end

    Note over S2: S2 killed at t=0s; misses 3 heartbeats (~9-10s)
    CO->>CO: Mark S2 = OFFLINE in storage_nodes table
    CO->>CO: Repair Scan finds files with only 1 ONLINE replica (on S1)

    CO->>S1: GetFile(file_id_vN)
    S1-->>CO: File stream
    CO->>CO: Verify SHA-256
    CO->>S3: PutFile(file_id_vN, sha256, bytes)
    S3-->>CO: ACK (fsync + SHA-256 verified)
    CO->>CO: SQLite Tx: Insert (file_id, vN, S3) into replicas -> RF=2 Restored!
```

> If `S2` later restarts and rejoins, it reports stored `<file_id>_v<version>` keys; Coordinator checks `coordinator.db` and instructs `S2` to delete obsolete/garbage-collected files, or marks files `DEGRADED` if fewer than 2 healthy nodes exist in the cluster.
