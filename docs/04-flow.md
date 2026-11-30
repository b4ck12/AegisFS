# 04 — End-to-End System Flows

This document defines the runtime interaction sequences across all components so every developer understands how their module integrates with peers.

---

## 1. File Write Flow (Chunking, Versioning & Quorum Replication)

**Goal:** Upload a local file safely with `RF = 3` and write quorum `W >= 2`, ensuring zero partial-chunk corruption.

```mermaid
sequenceDiagram
    autonumber
    participant C as Client CLI/SDK (P7/P4)
    participant M as Master (P2/P4)
    participant CS1 as ChunkServer 1 (P3)
    participant CS2 as ChunkServer 2 (P3)
    participant CS3 as ChunkServer 3 (P3)

    C->>M: OP_CREATE_FILE(path, file_size, RF=3)
    M->>M: Check namespace & acquire write lease (P4)
    M-->>C: OK (lease_id)

    loop For each chunk index (0 .. N-1)
        C->>M: OP_ALLOC_CHUNK(path, chunk_idx)
        M->>M: Select 3 healthy nodes via Allocator (P2), bump version=v1
        M-->>C: chunk_id, version=v1, [CS1, CS2, CS3]

        C->>C: Compute chunk CRC32 (P1)
        par Parallel Fan-Out Write (P4)
            C->>CS1: OP_PUT_CHUNK(chunk_id, v1, crc32, bytes)
            C->>CS2: OP_PUT_CHUNK(chunk_id, v1, crc32, bytes)
            C->>CS3: OP_PUT_CHUNK(chunk_id, v1, crc32, bytes)
        end

        CS1->>CS1: Verify CRC32 -> write tmp -> fsync -> rename (P3)
        CS2->>CS2: Verify CRC32 -> write tmp -> fsync -> rename (P3)
        CS3--xC: (Example: Timeout or failure on 1 node)

        CS1-->>C: ACK (OK)
        CS2-->>C: ACK (OK)

        Note over C: Received 2/3 ACKs >= WRITE_QUORUM (W=2)
        C->>M: OP_COMMIT_CHUNK(chunk_id, v1, size, crc32, [CS1, CS2])
        M->>M: Append to master.wal + fsync (P2)
        Note over M: If CS3 missed write, chunk marked under-replicated (2 < RF=3) for P5 Self-Healer
        M-->>C: OK
    end
```

---

## 2. File Read Flow (Locality, Integrity & Read-Repair Failover)

**Goal:** Read chunks accurately even if a replica is offline or silently corrupted on disk.

```mermaid
sequenceDiagram
    autonumber
    participant C as Client CLI/SDK (P7)
    participant M as Master (P2)
    participant CS1 as ChunkServer 1 (Primary Replica)
    participant CS2 as ChunkServer 2 (Healthy Fallback)

    C->>M: OP_GET_FILE_LOCS(path)
    M-->>C: List of {chunk_id, version, expected_crc, [CS1, CS2, CS3]}

    loop For each chunk
        C->>CS1: OP_GET_CHUNK(chunk_id, expected_version)
        CS1->>CS1: Read .blk & .meta, verify CRC32
        alt CS1 returns valid data & CRC matches
            CS1-->>C: OK + chunk bytes
        else CS1 times out OR CRC mismatch OR stale version
            CS1-->>C: ERR_CRC_MISMATCH (or socket error)
            C->>M: OP_REPORT_CORRUPT(chunk_id, CS1)
            Note over M: Master quarantines CS1 replica & queues P5 Self-Healing
            C->>CS2: OP_GET_CHUNK(chunk_id, expected_version)
            CS2-->>C: OK + verified chunk bytes
        end
    end
```

---

## 3. Fault Tolerance & Autonomous Self-Healing Flow

**Goal:** Automatically detect dead ChunkServers or corrupted blocks and restore `RF = 3` without operator intervention.

```mermaid
sequenceDiagram
    autonumber
    participant CS1 as ChunkServer 1 (Healthy Source)
    participant CS2 as ChunkServer 2 (Crashes!)
    participant CS4 as ChunkServer 4 (Healthy Target)
    participant M as Master Health & Healer (P5)

    loop Every 2 seconds
        CS1->>M: OP_HEARTBEAT(free_bytes, load, chunk_count)
        M-->>CS1: OK (no pending orders)
        CS4->>M: OP_HEARTBEAT(free_bytes, load, chunk_count)
        M-->>CS4: OK
    end

    Note over CS2: CS2 container killed / network severed at t=0s
    Note over M: t=4s: CS2 marked SUSPECT (excluded from new writes)
    Note over M: t=6s: CS2 marked DEAD!

    M->>M: Scan index -> find chunks hosted on CS2
    M->>M: Enqueue under-replicated chunks (live_replicas=2 < RF=3)
    M->>M: Pick source=CS1, target=CS4 (most free space, lacks chunk)

    CS4->>M: OP_HEARTBEAT(...)
    M-->>CS4: Pending Order -> OP_REPLICATE_CHUNK(chunk_id, version, src=CS1)

    CS4->>CS1: OP_GET_CHUNK(chunk_id, version)
    CS1-->>CS4: Chunk bytes + CRC32
    CS4->>CS4: Verify CRC32 -> atomic write -> fsync
    CS4->>M: OP_FULL_BLOCK_REPORT / Chunk Added Ack(chunk_id, version)
    M->>M: Add CS4 to chunk replica set -> RF=3 Restored!
```

### 3.1 Bit-Rot Scrubber Healing (Silent Disk Corruption)
1. Background scrubber thread in `ChunkServer` wakes every `30s`, computes CRC32 on local `.blk` files.
2. If `computed_crc != meta.crc32`, ChunkServer moves `<chunk_id>.blk` to `quarantine/`, removes it from active index, and sends `OP_REPORT_CORRUPT(chunk_id, self_node_id)` to Master.
3. Master removes that node from the chunk's replica list and immediately triggers the Self-Healing loop above to copy a clean replica to a healthy node.

---

## 4. Parallel MapReduce Execution Flow over AegisFS

**Goal:** Execute parallel analytics (`wordcount`, `logstats`) directly where data resides, minimizing network transfer.

```mermaid
flowchart LR
    Sub["1. Client: mr-run wordcount /in.txt /out"] --> Coord["2. MR Master queries AegisFS Master for chunk locations"]
    Coord --> Sched["3. Locality Scheduler assigns Chunk K -> Co-located MR Worker"]

    subgraph ParallelMap["4. Parallel Map Phase"]
        direction TB
        M1["MR Worker 1 reads local Chunk 1 -> Hash Partition (0..R-1)"]
        M2["MR Worker 2 reads local Chunk 2 -> Hash Partition (0..R-1)"]
        M3["MR Worker 3 reads local Chunk 3 -> Hash Partition (0..R-1)"]
    end

    Sched --> M1
    Sched --> M2
    Sched --> M3

    subgraph ShuffleReduce["5. Shuffle, Sort & Reduce Phase"]
        direction TB
        R0["Reducer 0 pulls Partition 0 from all Mappers -> Sort -> Reduce"]
        R1["Reducer 1 pulls Partition 1 from all Mappers -> Sort -> Reduce"]
    end

    M1 & M2 & M3 -->|"OP_MR_FETCH_SHUFFLE"| R0
    M1 & M2 & M3 -->|"OP_MR_FETCH_SHUFFLE"| R1

    R0 & R1 -->|"6. Write final parts via Client SDK (RF=3)"| OutDFS["AegisFS: /out/part-00000, part-00001"]
```

### MapReduce Worker Failure Recovery
- If `MR Worker 2` crashes mid-Map, `MR Master` detects heartbeat timeout (`> 8s`), marks `Map Task 2` as `PENDING`, and immediately re-dispatches `Chunk 2` to `MR Worker 4` (which either holds a replica of `Chunk 2` or pulls it from `CS3`).

---

## 5. Dynamic Horizontal Scale-Out & Stale Node Rejoin Flow

1. **New Node Scale-Out:**
   - Operator runs `docker compose up -d --scale chunk=6` (or boots a cloud VM).
   - New `aegis-chunk` sends `OP_REGISTER_NODE(host, data_port, free_bytes)` + `OP_FULL_BLOCK_REPORT(empty)`.
   - Master assigns `node_id`, marks it `NODE_ALIVE`, and immediately routes new allocations and healing copies to it.
2. **Dead Node Rejoin (Split-Brain / Stale Chunk Prevention):**
   - Suppose `CS2` comes back online after missing overwrites/deletes while partitioned.
   - `CS2` sends `OP_REGISTER_NODE` + `OP_FULL_BLOCK_REPORT` listing its old chunks `(chunk_id, version_old)`.
   - Master compares `version_old` vs `master_version` (or sees `chunk_id` was deleted):
     - Master responds with `OP_DELETE_CHUNK` for all stale/deleted IDs.
     - Valid unchanged chunks are accepted into the replica set (and Master can trigger excess-replica trim if `live_replicas > RF`).
