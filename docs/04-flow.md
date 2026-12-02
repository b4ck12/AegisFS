# 04 — End-to-End System Flows (C11 Binary RPC)

This document defines the runtime interactions across **Venus Client Agents**, the **Vice Coordinator**, and **3 Storage Nodes**, aligning with AFS semantics, 5-minute offline resilience, and `RF=2` self-healing.

---

## 1. Online Upload & Whole-File Replication (`RF = 2`)

```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A (aegis-client)
    participant CO as Coordinator (aegis-coordinator)
    participant S1 as Storage 1 (aegis-storage)
    participant S2 as Storage 2 (aegis-storage)
    participant CB as Client B (aegis-client)

    CA->>CO: OP_UPLOAD_START(op_id, name, base_ver, sha256, size) + 64 KiB OP_UPLOAD_CHUNK frames
    CO->>CO: Check op_id dedup & base_version in SQLite BEGIN IMMEDIATE tx
    CO->>CO: Pick 2 ONLINE Storage Nodes (S1, S2)
    CO->>S1: OP_PUT_FILE(storage_key, sha256, size + stream chunks)
    CO->>S2: OP_PUT_FILE(storage_key, sha256, size + stream chunks)
    S1->>S1: tmp -> fsync -> SHA-256 verify -> rename
    S2->>S2: tmp -> fsync -> SHA-256 verify -> rename
    S1-->>CO: OK
    S2-->>CO: OK

    CO->>CO: SQLite Tx Commit (files + replicas + operations)
    CO-->>CA: OP_UPLOAD_RESULT(COMMITTED, file_id, new_version, sha256)
    CA->>CA: Save cache/<file_id> & update local.db (VALID)

    Note over CO,CB: AFS Callback Break (Persistent Push Socket)
    CO-->>CB: OP_EVENT_PUSH -> EVENT_FILE_UPDATED(file_id, new_version)
    CB->>CB: Mark cached_files[file_id] = INVALIDATED
```

---

## 2. Whole-File Caching, Callback Validation & Failover Download

```mermaid
sequenceDiagram
    autonumber
    participant CB as Client B (aegis-client)
    participant CO as Coordinator (aegis-coordinator)
    participant S1 as Storage 1 (Primary)
    participant S2 as Storage 2 (Replica 2)

    CB->>CB: Check local.db cache_state for report.txt
    alt cache_state == VALID & local SHA-256 matches
        CB-->>CB: Serve directly from cache/<file_id> (0 RPC calls!)
    else Cache missing OR INVALIDATED
        CB->>CO: OP_DOWNLOAD_FILE(name)
        CO->>S1: OP_GET_FILE(storage_key)
        alt S1 returns valid stream matching SHA-256
            S1-->>CO: Stream bytes
            CO-->>CB: OP_DOWNLOAD_META + 64 KiB chunks
        else S1 socket timeout or SHA-256 mismatch
            CO->>S2: Failover OP_GET_FILE(storage_key)
            S2-->>CO: Verified bytes
            CO-->>CB: OP_DOWNLOAD_META + 64 KiB chunks
        end
        CB->>CB: Verify SHA-256 -> atomic write cache/ -> state = VALID
    end
```

---

## 3. 5-Minute (300s) Disconnection & Reconnect Conflict Sync

```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A (aegis-client)
    participant CO as Coordinator (aegis-coordinator)
    participant CB as Client B (aegis-client)

    Note over CA,CO: Both A and B cached report.txt at v1
    Note over CA,CO: Network disconnected for 300s!

    loop state_thread every 3-5s
        CA->>CO: OP_PING (2000 ms timeout)
        CO--xCA: ETIMEDOUT / ECONNREFUSED
        CA->>CA: State = OFFLINE; cached files marked STALE_UNVERIFIED
    end

    Note over CA: User on A reads cached report.txt (v1) & uploads edited report.txt (base_ver=1)
    CA->>CA: Write pending/<op_id> + SQLite pending_ops (PENDING)

    Note over CB,CO: Meanwhile at t=120s, online Client B updates report.txt -> commits v2!
    CB->>CO: OP_UPLOAD_START(report.txt, base_ver=1, op_id_B)
    CO-->>CB: OP_STATUS_COMMITTED (version=2)

    Note over CA,CO: Network reconnected at t=300s!
    CA->>CO: OP_PING -> OK! State = ONLINE -> signal sync_thread
    CA->>CO: OP_UPLOAD_START(report.txt, base_ver=1, op_id_A, bytes_A)

    CO->>CO: SQLite Tx: base_ver (1) != current_ver (2) -> CONFLICT!
    CO->>CO: Keep report.txt v2; save A's file as report.conflict-A-<ts>.txt
    CO-->>CA: OP_STATUS_CONFLICT (primary v2 + conflict copy metadata)
    CA->>CA: Mark op CONFLICT, pull latest report.txt v2 + conflict copy
```

---

## 4. Storage Node Failure & Autonomous `RF = 2` Self-Healing

```mermaid
sequenceDiagram
    autonumber
    participant S1 as Storage 1 (Healthy)
    participant S2 as Storage 2 (Crashes!)
    participant S3 as Storage 3 (Healthy, Empty)
    participant CO as Coordinator Repair Thread (P6)

    loop Every 3 seconds
        S1->>CO: OP_STORAGE_HB(node=storage-1, free_bytes)
        S3->>CO: OP_STORAGE_HB(node=storage-3, free_bytes)
    end

    Note over S2: storage-2 killed at t=0s; misses 3 heartbeats (~9-10s)
    CO->>CO: Mark storage-2 = OFFLINE in coordinator.db
    CO->>CO: Repair scan finds files with only 1 ONLINE replica (on S1)

    CO->>S1: OP_GET_FILE(file_id_vN)
    S1-->>CO: File stream
    CO->>CO: Verify SHA-256
    CO->>S3: OP_PUT_FILE(file_id_vN, sha256, bytes)
    S3-->>CO: ACK (fsync + SHA-256 verified)
    CO->>CO: SQLite Tx: Insert (file_id, vN, storage-3) -> RF=2 Restored!
```
