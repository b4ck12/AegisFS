# 02 — System Design & Distributed Systems Pillars

This document specifies how **AegisFS** addresses each of the **7 required Distributed Systems pillars** from `TODO.md`, including design choices, trade-offs, quantitative parameters, and failure modes.

---

## 1. Distributed File System (DFS)

AegisFS separates **control-plane metadata** from **data-plane byte storage**, following the GFS/HDFS architectural paradigm:

- **Namespace & File-to-Chunk Mapping (Master):**
  - Files are logical paths (e.g., `/datasets/logs.txt`) partitioned into fixed-size chunks (`CHUNK_SIZE = 1 MB` default in dev/demo; configurable via `AEGIS_CHUNK_SIZE`).
  - Each chunk has a globally unique `uint64_t chunk_id` and `uint64_t version`.
  - Master stores the directory tree, file sizes, chunk list, and live ChunkServer locations in RAM backed by an append-only **Write-Ahead Log (WAL)** (`master.wal`) + periodic checkpoint (`master.ckpt`).
- **Chunk Storage (ChunkServers):**
  - Each ChunkServer stores raw chunks as local files under `<data_dir>/chunks/<chunk_id>.blk` paired with a metadata sidecar `<chunk_id>.meta` (containing `chunk_id`, `version`, `size`, `crc32`).
- **Direct Data Path:**
  - Clients ask Master *where* chunks live (`OP_GET_FILE_LOCATIONS` / `OP_ALLOC_CHUNK`), then stream chunk payloads directly to/from ChunkServers. The Master is never a data bottleneck.

---

## 2. Scalability

AegisFS achieves both **capacity scalability** and **throughput scalability**:

| Dimension | Mechanism in AegisFS | Quantitative Target |
| :--- | :--- | :--- |
| **Horizontal Storage Scale-Out** | New ChunkServers register dynamically via `OP_REGISTER_NODE` and immediately join the allocation pool without restarting Master or Client. | Seamless scaling from 3 to 16+ nodes in Docker/Cloud |
| **Control-Plane Offload** | Master handles lightweight metadata RPCs (~100 bytes each); bulk MBs flow directly Client <-> ChunkServer. | Master handles >5,000 metadata ops/sec |
| **Chunk Placement & Rebalancing** | Allocator selects target ChunkServers by **lowest disk utilization + distinct host/rack** round-robin, avoiding hotspots. | Utilization skew across nodes <= 15% |
| **Concurrency Scaling** | Every server daemon uses a fixed-size `pthread` worker pool (`threadpool.c`) decoupled from socket accept loops. | Configurable `AEGIS_THREADS` (default 8 per node) |

---

## 3. Consistency

AegisFS enforces **Strong Chunk-Level Write Consistency** and **Stale-Replica Protection**:

- **Replication Factor (`RF`):** Default `RF = 3` (configurable for small clusters; minimum `RF = 1` allowed in degraded mode).
- **Write Quorum (`W`) & Read Guarantee:**
  - Every chunk write targets `N = 3` replicas via parallel fan-out or primary-coordinated pipeline.
  - A write succeeds **only when `W >= 2` (majority quorum)** replicas acknowledge durable fsync + CRC32 verification.
  - If `< W` ACKs arrive within timeout, Master aborts the chunk allocation and Client retries on a fresh set of healthy nodes.
- **Monotonic Chunk Versioning:**
  - Each chunk has a `uint64_t version` incremented by Master on every mutation/overwrite (`OP_ALLOC_CHUNK` / `OP_OPEN_WRITE`).
  - On ChunkServer restart or network partition heal, if a node reports a chunk with `reported_version < master_version`, Master immediately marks that local copy **STALE** and instructs the node to delete it (`OP_DELETE_CHUNK`), then triggers replication from an up-to-date replica.
- **Per-File Write Leases (Mutual Exclusion):**
  - Master maintains a lease table (`file_path -> client_id, expires_at`). Concurrent writers to the same file receive `ERR_FILE_LOCKED` (with backoff retry), preventing interleaved or split-brain writes.
- **Read-Repair on Mismatch:**
  - If a Client reads a chunk whose CRC32 fails or whose version mismatches Master metadata, Client fails over to the next replica in the location list and notifies Master (`OP_REPORT_CORRUPT`) so the bad replica is queued for self-healing.

---

## 4. Fault Tolerance & Self-Healing

AegisFS is built around the assumption that **node crashes, network partitions, and disk corruption are normal events**:

### 4.1 Failure Detection (Heartbeat Protocol)
- Every ChunkServer sends `OP_HEARTBEAT` every **`HEARTBEAT_INTERVAL_SEC = 2s`** containing:
  - `node_id`, `free_bytes`, `used_bytes`, `active_connections`, `cpu_load`, and `chunk_count`.
- Master's `health_monitor` thread scans the node table every `1s`:
  - `> 4s` without heartbeat -> Node marked **`SUSPECT`** (excluded from new write allocations).
  - `> 6s` without heartbeat -> Node marked **`DEAD`**.

### 4.2 Autonomous Self-Healing Loop
1. **Under-Replication Detection:** When a node transitions to `DEAD`, Master scans its chunk index, removes the dead node from replica lists, and enqueues every chunk with `live_replicas < RF` into the **Healing Priority Queue** (prioritizing chunks with fewest remaining replicas—`RF=1` before `RF=2`).
2. **Peer-to-Peer Re-Replication:** Master selects:
   - `source_node` (a live replica with valid latest version), and
   - `target_node` (a live healthy node not currently holding that chunk, with most free space).
   Master sends `OP_REPLICATE_CHUNK(chunk_id, version, source_addr)` to `target_node` (or `OP_PUSH_CHUNK` to `source_node`).
3. **Verification & Commit:** `target_node` pulls the chunk, verifies CRC32, persists atomically, and reports `OP_CHUNK_REPORT` to Master. Master updates metadata to restore `RF = 3`.
4. **Bit-Rot / Silent Corruption Healing:** ChunkServers run a periodic background **Scrubber Thread** (every `30s`) recomputing CRC32 on stored `.blk` files against `.meta`. On mismatch, the ChunkServer quarantines the file and alerts Master (`OP_REPORT_CORRUPT`), triggering immediate re-replication from a healthy replica.
5. **Master Crash Recovery:** Master appends every metadata mutation (`CREATE`, `COMMIT_CHUNK`, `DELETE`, `RENAME`) to `master.wal` with `fsync`. On restart, Master replays `master.ckpt` + `master.wal` and reconciles live chunk locations from incoming ChunkServer startup block reports (`OP_FULL_CHUNK_REPORT`).

---

## 5. Communication

All inter-node communication uses a clean, deterministic **Binary TCP RPC Protocol** (`libaegis_common`):

- **Why Binary TCP over HTTP/JSON in C?**
  - Zero external parser dependencies (`cJSON`/`libcurl` not needed).
  - Fixed 32-byte network-byte-order header enables exact `read_exact()` framing and low-overhead streaming of multi-megabyte chunks.
- **Framing Guarantees:**
  - Every frame starts with magic bytes `0x41454753` (`"AEGS"`), protocol version `1`, `msg_type`, `request_id`, `status_code`, `payload_len`, and `header_crc32` / `payload_crc32`.
- **Reliability & Timeouts:**
  - `SO_RCVTIMEO` and `SO_SNDTIMEO` configured on all sockets (default `5000 ms`) so hung TCP peers never freeze worker threads.
  - Automatic `EINTR` handling and short-read/short-write loop wrappers (`net_send_all`, `net_recv_all`).
- **Concurrency:**
  - Servers run an accept loop handing connected file descriptors to a lock-protected ring-buffer **Thread Pool** (`pthread_mutex_t` + `pthread_cond_t`).

---

## 6. Parallel Computing & MapReduce

AegisFS integrates an **in-cluster MapReduce Framework** designed to compute directly over DFS chunks without copying entire datasets to a single client:

- **Execution Model:**
  - **MapReduce Coordinator (`mr_master`)** queries AegisFS Master for the chunk locations of the input file(s).
  - **Data-Locality Scheduling:** Each `chunk_id` becomes one **Map Task**. Coordinator prefers assigning Map Task `i` to the `mr_worker` co-located on the same host/container as one of `chunk_id`'s healthy replicas (`LOCALITY_EXACT`), falling back to cross-node fetch (`LOCALITY_RACK/ANY`) only if local workers are busy.
  - **Parallel Map Phase:** Workers execute the Map function concurrently (using multi-threaded/multi-worker parallelism), writing intermediate `(key, value)` pairs partitioned into `R` buckets via `hash(key) % R`.
  - **Shuffle & Sort:** Reduce tasks pull partition `r` from all Map workers, sort keys in memory (qsort / merge), and group values by key.
  - **Parallel Reduce Phase & DFS Output:** Reducers aggregate grouped values and write final output `/mr-out/<job_id>/part-0000r` directly back into AegisFS with `RF=3`.
- **Fault Tolerance in MapReduce:**
  - If a Map or Reduce worker misses heartbeats during a job (`> 8s`), Coordinator re-queues its in-flight task to another healthy worker (speculative / retry execution).
- **Built-In Demo Workloads:**
  - `wordcount`: Distributed word frequency count across large text corpora.
  - `logstats`: Distributed HTTP/system log level & status code aggregation.

---

## 7. Cloud Computing

AegisFS is engineered to run identically in **local multi-container clusters** and on **cloud VMs / container platforms**:

- **Container-Native Architecture:**
  - Lightweight Alpine/Debian-slim multi-stage `Dockerfile` producing small static/minimal binaries (`aegis-master`, `aegis-chunk`, `aegis-mr-worker`, `aegis-cli`).
  - Environment-variable configuration (`AEGIS_MASTER_HOST`, `AEGIS_MASTER_PORT`, `AEGIS_DATA_DIR`, `AEGIS_NODE_ID`, `AEGIS_RF`) following 12-Factor App principles.
- **Horizontal Cloud Topology (`docker-compose.yml`):**
  - Default cluster: `1 Master` + `4 ChunkServer+MRWorker nodes` on an isolated overlay/bridge network, with persistent Docker volumes per node.
  - Scale-out command: `docker compose up -d --scale chunk=6` (or launching additional cloud VM instances pointing to `AEGIS_MASTER_HOST`).
- **Cloud Deployment Support:**
  - Includes `deploy/cloud-deploy.sh` (automated build, push/deploy over SSH or Docker Compose across cloud VMs such as AWS EC2 / GCP Compute Engine) and healthcheck probes for container orchestration.
