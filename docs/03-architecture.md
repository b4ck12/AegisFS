# 03 — Technical Architecture

## 1. High-Level System Topology

```mermaid
flowchart TB
    CLI["Client CLI / SDK (P7)"]
    MASTER["Master Server (P2 + P4 + P5)"]
    MR_COORD["MapReduce Coordinator (P6)"]

    subgraph CloudCluster["Docker / Cloud Node Network"]
        direction LR
        subgraph N1["Node 1"]
            CS1["ChunkServer 1 (P3)"]
            MW1["MR Worker 1 (P6)"]
        end
        subgraph N2["Node 2"]
            CS2["ChunkServer 2 (P3)"]
            MW2["MR Worker 2 (P6)"]
        end
        subgraph N3["Node 3"]
            CS3["ChunkServer 3 (P3)"]
            MW3["MR Worker 3 (P6)"]
        end
        subgraph N4["Node 4"]
            CS4["ChunkServer 4 (P3)"]
            MW4["MR Worker 4 (P6)"]
        end
    end

    CLI <-->|"Control RPCs (Metadata, Leases)"| MASTER
    CLI <-->|"Data Stream (Put/Get Chunks, RF=3)"| CS1
    CLI <-->|"Data Stream"| CS2
    CLI <-->|"Data Stream"| CS3
    CLI <-->|"Submit MR Job"| MR_COORD

    MASTER <-->|"Heartbeats, Healing Orders, Block Reports"| CS1
    MASTER <-->|"Heartbeats, Healing Orders, Block Reports"| CS2
    MASTER <-->|"Heartbeats, Healing Orders, Block Reports"| CS3
    MASTER <-->|"Heartbeats, Healing Orders, Block Reports"| CS4

    CS1 <-->|"P2P Re-replication"| CS4
    MR_COORD <-->|"Query Chunk Locations"| MASTER
    MR_COORD <-->|"Assign Local Map/Reduce Tasks"| MW1
    MR_COORD <-->|"Assign Local Map/Reduce Tasks"| MW2
    MR_COORD <-->|"Assign Local Map/Reduce Tasks"| MW3
    MR_COORD <-->|"Assign Local Map/Reduce Tasks"| MW4

    MW1 <-->|"Local Chunk Read / DFS Output"| CS1
    MW2 <-->|"Local Chunk Read / DFS Output"| CS2
    MW3 <-->|"Local Chunk Read / DFS Output"| CS3
    MW4 <-->|"Local Chunk Read / DFS Output"| CS4
```

---

## 2. C Repository Directory & Module Ownership

Every file in the repository has **one primary owner** to eliminate merge conflicts during parallel work:

```text
AegisFS/
├── Makefile                        # [P7] Top-level build, unit tests, e2e targets
├── Dockerfile                      # [P7] Multi-stage Alpine/Debian C11 image
├── docker-compose.yml              # [P7] 1 Master + 4 Chunk/MR Nodes + CLI runner
├── deploy/
│   └── cloud-deploy.sh             # [P7] Multi-VM / cloud startup & scale script
├── include/                        # [FROZEN DAY 1 AM — P1 stewards PRs]
│   ├── aegis_types.h               # Shared constants, error codes, core structs
│   ├── aegis_proto.h               # Binary RPC header, opcodes, payload structs
│   ├── aegis_net.h                 # TCP socket & streaming helper signatures
│   ├── aegis_crc32.h               # CRC32 checksum API
│   ├── aegis_log.h                 # Thread-safe structured logger
│   ├── aegis_threadpool.h          # Generic pthread task queue API
│   └── aegis_client.h              # Public C SDK API used by CLI & MapReduce
├── src/
│   ├── common/                     # [P1] Shared library (libaegis_common.a) + [P4] replication helper
│   │   ├── net.c                   # [P1] TCP listen/connect, read_exact, write_all, timeouts
│   │   ├── codec.c                 # [P1] Header pack/unpack (hton/ntoh) & frame validation
│   │   ├── crc32.c                 # [P1] Table-driven IEEE 802.3 CRC32
│   │   ├── log.c                   # [P1] Timestamped mutex-guarded logging
│   │   ├── threadpool.c            # [P1] Bounded ring-buffer pthread worker pool
│   │   └── replication.c           # [P4] Client/Master parallel fan-out & quorum ACK logic
│   ├── master/                     # Master Daemon (aegis-master)
│   │   ├── master_main.c           # [P2] Daemon entry, config, signal handling, RPC router
│   │   ├── namespace.c             # [P2] File/dir hash/tree index + chunk mapping
│   │   ├── metadata_log.c          # [P2] Append-only WAL + snapshot checkpoint recovery
│   │   ├── allocator.c             # [P2] Utilization & diversity-aware chunk placement
│   │   ├── lease.c                 # [P4] Write leases, chunk version bumps, conflict checks
│   │   ├── health_monitor.c        # [P5] Heartbeat table, SUSPECT/DEAD state machine
│   │   └── self_healer.c           # [P5] Under-replication scanner, healing queue & dispatch
│   ├── chunk/                      # ChunkServer Daemon (aegis-chunk)
│   │   ├── chunk_main.c            # [P3] Daemon entry, RPC dispatch, startup registration
│   │   ├── storage_engine.c        # [P3] Chunk directory management, atomic write + rename
│   │   ├── chunk_io.c              # [P3] Streaming GET/PUT/DELETE + .meta CRC32 sidecar
│   │   ├── replica_sync.c          # [P4] Version validation, quorum ACK, read-repair support
│   │   └── heartbeat_agent.c       # [P5] 2s heartbeat thread, P2P pull-replicate, bit-rot scrub
│   ├── mr/                         # MapReduce Subsystem (aegis-mr-master, aegis-mr-worker)
│   │   ├── mr_master.c             # [P6] Job manager, locality scheduler, retry on timeout
│   │   ├── mr_worker.c             # [P6] Task runner, shuffle/sort HTTP/TCP exchange
│   │   └── mr_jobs.c               # [P6] Built-in workloads (wordcount, logstats)
│   └── client/                     # Client SDK & CLI (aegis-cli)
│       ├── client_sdk.c            # [P7] High-level open/put/get/ls/rm/stat over RPC
│       └── aegis_cli.c             # [P7] CLI entry point & cluster-status dashboard
└── tests/
    ├── unit/                       # [P1..P7] One test binary per module
    └── e2e/                        # [P7] Chaos, failover, corruption & MR benchmark scripts
```

---

## 3. Core C Data Structures (`include/aegis_types.h`)

```c
#define AEGIS_MAGIC          0x41454753u  /* "AEGS" */
#define AEGIS_PROTO_VERSION  1
#define AEGIS_MAX_PATH       256
#define AEGIS_MAX_HOST       64
#define AEGIS_DEFAULT_CHUNK  (1024 * 1024) /* 1 MiB default (env-configurable) */
#define AEGIS_DEFAULT_RF     3
#define AEGIS_WRITE_QUORUM   2             /* Majority ACK for RF=3 */
#define AEGIS_HB_INTERVAL_S  2
#define AEGIS_NODE_SUSPECT_S 4
#define AEGIS_NODE_DEAD_S    6

typedef enum {
    NODE_ALIVE   = 0,
    NODE_SUSPECT = 1,
    NODE_DEAD    = 2
} aegis_node_state_t;

typedef enum {
    AEGIS_OK                = 0,
    ERR_INVALID_ARG         = -1,
    ERR_NOT_FOUND           = -2,
    ERR_ALREADY_EXISTS      = -3,
    ERR_FILE_LOCKED         = -4,  /* Write lease conflict */
    ERR_NO_HEALTHY_NODES    = -5,
    ERR_QUORUM_FAILED       = -6,
    ERR_CRC_MISMATCH        = -7,  /* Bit-rot / corruption detected */
    ERR_STALE_VERSION       = -8,  /* Chunk version behind Master */
    ERR_NET_IO              = -9,
    ERR_DISK_IO             = -10
} aegis_err_t;

typedef struct {
    uint32_t           node_id;
    char               host[AEGIS_MAX_HOST];
    uint16_t           data_port;      /* ChunkServer data/control port */
    uint16_t           mr_port;        /* Co-located MR worker port (0 if none) */
    aegis_node_state_t state;
    uint64_t           free_bytes;
    uint64_t           used_bytes;
    uint64_t           last_heartbeat_ms;
    uint32_t           chunk_count;
} aegis_node_info_t;

typedef struct {
    uint64_t chunk_id;
    uint64_t version;
    uint32_t size_bytes;
    uint32_t crc32;
    uint32_t replica_count;
    uint32_t replica_node_ids[8];      /* Up to 8 replicas supported */
} aegis_chunk_meta_t;
```

---

## 4. Binary Wire Protocol (`include/aegis_proto.h`)

### 4.1 Fixed 32-Byte Frame Header (Big-Endian / Network Byte Order)

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                     magic (0x41454753)                        |  0..3
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|   version     |   msg_type    |          flags/reserved       |  4..7
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                       request_id (uint64)                     |  8..15
|                                                               |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                       status_code (int32)                     | 16..19
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                       payload_len (uint32)                    | 20..23
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                      payload_crc32 (uint32)                   | 24..27
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                       header_crc32 (uint32)                   | 28..31
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                  payload bytes (0 .. payload_len)             |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
```

### 4.2 RPC Opcode Table

| Opcode | Value | Direction | Owner | Description |
| :--- | :--- | :--- | :--- | :--- |
| `OP_CREATE_FILE` | `0x01` | Client -> Master | P2 / P4 | Create path & acquire initial write lease |
| `OP_ALLOC_CHUNK` | `0x02` | Client -> Master | P2 / P4 | Allocate `chunk_id`, bump `version`, pick `RF` target nodes |
| `OP_COMMIT_CHUNK` | `0x03` | Client -> Master | P2 / P4 | Confirm quorum write (`W >= 2`), commit `size` + `crc32` |
| `OP_GET_FILE_LOCS` | `0x04` | Client -> Master | P2 | Fetch ordered chunk list + healthy replica addresses |
| `OP_LIST_DIR` | `0x05` | Client -> Master | P2 | List files & metadata under prefix |
| `OP_DELETE_FILE` | `0x06` | Client -> Master | P2 | Remove file from namespace & schedule chunk GC |
| `OP_STAT_FILE` | `0x07` | Client -> Master | P2 | Return file size, RF, chunk count, health status |
| `OP_CLUSTER_STATUS` | `0x08` | Client -> Master | P5 / P7 | Return live/suspect/dead nodes & healing queue stats |
| `OP_REGISTER_NODE` | `0x10` | Chunk -> Master | P2 / P5 | Dynamic scale-out node registration + ports |
| `OP_HEARTBEAT` | `0x11` | Chunk -> Master | P5 | 2s liveness ping + capacity; response carries pending orders |
| `OP_FULL_BLOCK_REPORT` | `0x12` | Chunk -> Master | P3 / P5 | Startup/periodic list of `(chunk_id, version, crc32)` |
| `OP_REPORT_CORRUPT` | `0x13` | Client/Chunk -> Master | P4 / P5 | Report CRC/version mismatch to trigger self-healing |
| `OP_PUT_CHUNK` | `0x20` | Client -> Chunk | P3 / P4 | Stream raw chunk bytes + `(chunk_id, version, crc32)` |
| `OP_GET_CHUNK` | `0x21` | Client/Peer -> Chunk | P3 | Stream raw chunk bytes + verified `.meta` header |
| `OP_DELETE_CHUNK` | `0x22` | Master -> Chunk | P3 / P5 | Delete stale or garbage-collected chunk |
| `OP_REPLICATE_CHUNK` | `0x23` | Master -> Chunk | P5 | Order `target_node` to pull chunk from `source_node` |
| `OP_MR_SUBMIT_JOB` | `0x30` | Client -> MR Master | P6 | Submit job (`job_type`, `input_dfs_path`, `output_dfs_path`, `num_reduce`) |
| `OP_MR_JOB_STATUS` | `0x31` | Client -> MR Master | P6 | Poll progress (`map %`, `reduce %`, `elapsed_ms`, `state`) |
| `OP_MR_REGISTER_WORKER` | `0x32` | MR Worker -> MR Master | P6 | Register co-located worker (`host`, `port`, `node_id`) |
| `OP_MR_ASSIGN_TASK` | `0x33` | MR Master <-> MR Worker | P6 | Assign Map or Reduce task & report completion |
| `OP_MR_FETCH_SHUFFLE` | `0x34` | Reducer -> Mapper | P6 | Pull partition `r` intermediate `(key, value)` stream |

---

## 5. On-Disk Storage Layout

### 5.1 Master Persistent State (`/var/lib/aegis/master/`)
- `master.ckpt`: Binary snapshot of namespace & latest committed chunks (written atomically via `master.ckpt.tmp` + `rename()`).
- `master.wal`: Append-only journal of `[op_type | timestamp | payload | crc32]` flushed with `fsync()` before ACK to Client.

### 5.2 ChunkServer Persistent State (`/var/lib/aegis/chunk-<id>/`)
- `chunks/<chunk_id>.blk`: Raw binary chunk bytes (up to `CHUNK_SIZE`).
- `chunks/<chunk_id>.meta`: Fixed 32-byte binary metadata struct `{chunk_id, version, size_bytes, crc32, updated_at}`.
- `tmp/`: Staging directory for atomic writes (`write -> fsync -> rename()`).
- `quarantine/`: Corrupted chunks moved out of active service when bit-rot is detected (preserved for forensic inspection).

---

## 6. Cloud & Container Deployment Architecture

```yaml
# Conceptual docker-compose topology (owned by Person 7)
services:
  master:      # ports: 9000 (control), 9010 (mr-master)
  chunk-1:     # AEGIS_NODE_ID=1, runs aegis-chunk + aegis-mr-worker
  chunk-2:     # AEGIS_NODE_ID=2, runs aegis-chunk + aegis-mr-worker
  chunk-3:     # AEGIS_NODE_ID=3, runs aegis-chunk + aegis-mr-worker
  chunk-4:     # AEGIS_NODE_ID=4, runs aegis-chunk + aegis-mr-worker
  cli:         # Interactive client container for demo & automated e2e chaos tests
```

- **Co-location Benefit:** Each `chunk-N` container runs both `aegis-chunk` and `aegis-mr-worker` sharing the same hostname/IP, enabling true **Data-Local MapReduce Scheduling**!
- **Cloud Elasticity:** Adding `chunk-5`, `chunk-6` on separate cloud VMs requires only setting `AEGIS_MASTER_HOST=<master-ip>` and starting the container—no Master restart or static config edits.
