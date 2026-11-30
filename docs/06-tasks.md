# 06 — Master Parallel Task Matrix (7 Members × 14.28% Equal Split)

This plan splits **AegisFS** into **7 strictly balanced, parallelizable workstreams** (`~14.28%` each). Every role owns one core Distributed Systems pillar, an independent set of C source files, unit tests, integration verification, and **2–3 presentation slides**.

---

## 1. Equal Workload Distribution Summary (100% = 7 × 14.28%)

| Person | Role Title | Distributed Systems Pillar | Owned Code Modules | Est. C Code + Tests | Share | Slide Ownership |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Person 1** | Core Protocol, Networking & Concurrency Lead | **Communication** | `include/*`, `src/common/{net,codec,crc32,log,threadpool}.c` | ~650–800 LOC + unit tests + echo harness | **14.28%** | Binary RPC Protocol, ThreadPool & Framing (2–3 slides) |
| **Person 2** | Metadata Master & Namespace Scalability Lead | **DFS & Scalability** | `src/master/{master_main,namespace,metadata_log,allocator}.c` | ~650–800 LOC + WAL/alloc unit tests | **14.28%** | Master/Chunk Architecture, WAL Persistence & Scaling (2–3 slides) |
| **Person 3** | ChunkServer Storage & Integrity Lead | **Distributed File System** | `src/chunk/{chunk_main,storage_engine,chunk_io}.c` | ~650–800 LOC + atomic I/O & CRC tests | **14.28%** | Storage Engine, Atomic Disk Layout & Bit-Rot Guard (2–3 slides) |
| **Person 4** | Consistency, Replication & Quorum Lead | **Consistency** | `src/common/replication.c`, `src/master/lease.c`, `src/chunk/replica_sync.c` | ~650–800 LOC + quorum/version/lease tests | **14.28%** | Write Quorum, Chunk Versioning, Leases & Read-Repair (2–3 slides) |
| **Person 5** | Heartbeat, Failure Detection & Self-Healing Lead | **Fault Tolerance** | `src/master/{health_monitor,self_healer}.c`, `src/chunk/heartbeat_agent.c` | ~650–800 LOC + failover & scrubber tests | **14.28%** | Heartbeats, Dead-Node Detection & Autonomous Self-Healing (2–3 slides) |
| **Person 6** | Parallel Computing & MapReduce Lead | **Parallel Computing / MapReduce** | `src/mr/{mr_master,mr_worker,mr_jobs}.c` | ~650–800 LOC + WordCount/LogStats + speedup bench | **14.28%** | Locality-Aware MapReduce, Shuffle/Reduce & Speedup (2–3 slides) |
| **Person 7** | Client CLI, Cloud Orchestration & QA/Deck Lead | **Cloud Computing + Integration** | `src/client/{client_sdk,aegis_cli}.c`, `Makefile`, `Dockerfile`, `docker-compose.yml`, `deploy/`, `tests/e2e/` | ~650–800 LOC (C SDK/CLI) + Infra/E2E + Deck Merge | **14.28%** | Cloud/Docker Topology, Client CLI & E2E Demo Summary (2–3 slides) |

> **Why this split is genuinely equal:**
> - Nobody acts purely as "documentation/slides only"—every single person writes production C code, unit tests, participates in integration debugging, and presents their own technical slides.
> - Shared headers (`include/*.h`) and `Makefile` are established on Day 1 Morning so all 7 work in parallel with zero serial waiting.

---

## 2. Parallel Execution & Unblocking Dependency Graph

```mermaid
flowchart LR
    D1AM["Day 1 (08:00-10:00): ALL 7 Freeze include/*.h & Makefile"]
    D1AM --> P1["P1: libaegis_common (net, codec, crc32, pool)"]
    D1AM --> P2["P2: Master Namespace, WAL, Allocator"]
    D1AM --> P3["P3: ChunkServer Storage & Streaming"]
    D1AM --> P4["P4: Leases, Quorum Fan-Out, Versioning"]
    D1AM --> P5["P5: Heartbeats, Health Monitor, Self-Healer"]
    D1AM --> P6["P6: MapReduce Master, Worker, Jobs"]
    D1AM --> P7["P7: Client SDK/CLI, Docker, E2E Suite"]

    P1 -->|"Day 2 14:00: libaegis_common.a ready"| M1["Day 3 PM Milestone 1: Basic DFS Put/Get/Ls in Docker"]
    P2 & P3 & P7 --> M1
    M1 --> M2["Day 4 PM Milestone 2: Quorum + Self-Healing + MapReduce + Chaos Tests"]
    P4 & P5 & P6 --> M2
    M2 --> M3["Day 5: ASan/Valgrind + Benchmarks + Slide Assembly + Rehearsal"]
```

---

## 3. 5-Day Master Schedule

### Day 1 — Contract Freeze & Parallel Scaffolding
- **08:00–10:00 (All 7):** Align on `03-architecture.md`, finalize and merge `include/*.h` + initial `Makefile` + `Dockerfile` skeleton.
- **10:00–18:00 (Parallel):**
  - **P1:** Implement `crc32.c`, `log.c`, `codec.c`, and start `net.c` + `threadpool.c`.
  - **P2:** Implement in-memory `namespace.c` (file/chunk structs, mutexes) + `allocator.c` (unit-tested with fake node table).
  - **P3:** Implement `storage_engine.c` (`chunks/<id>.blk` + `.meta` atomic temp-write/rename) + disk unit tests.
  - **P4:** Implement `lease.c` (in-memory lease table + version bump rules) + `replication.c` thread-fan-out structure.
  - **P5:** Implement `health_monitor.c` (`SUSPECT`/`DEAD` state transitions + healing priority queue) with simulated ticks.
  - **P6:** Implement `mr_jobs.c` (`wordcount` & `logstats` map/reduce kernels) + intermediate hash partitioner/sorter.
  - **P7:** Build `Makefile`, `Dockerfile`, `docker-compose.yml` (1 master + 4 nodes) and `aegis_cli.c` argument parser + `client_sdk.c` skeleton.

### Day 2 — Core Engine Implementation
- **By 14:00:** **P1 merges `libaegis_common.a`** (`net.c`, `codec.c`, `crc32.c`, `log.c`, `threadpool.c`) with unit tests passing. Everyone pulls `main` and links against real networking!
- **14:00–20:00 (Parallel):**
  - **P1:** Build RPC mock server/client stress test & connection timeout tests; assist P2/P3 socket wiring.
  - **P2:** Implement `metadata_log.c` (WAL append + recovery) and `master_main.c` RPC router (`CREATE`, `ALLOC`, `COMMIT`, `GET_LOCS`, `LS`, `RM`, `STAT`, `REGISTER_NODE`).
  - **P3:** Implement `chunk_io.c` & `chunk_main.c` (`OP_PUT_CHUNK`, `OP_GET_CHUNK`, `OP_DELETE_CHUNK`, `OP_FULL_BLOCK_REPORT` startup scan).
  - **P4:** Wire `replication.c` parallel `OP_PUT_CHUNK` fan-out + quorum `W >= 2` logic and `replica_sync.c` version validation.
  - **P5:** Implement `heartbeat_agent.c` (2s ping thread + P2P `OP_REPLICATE_CHUNK` pull + 30s bit-rot scrubber) and `self_healer.c` Master dispatcher.
  - **P6:** Implement `mr_master.c` (chunk locality lookup + task queue) and `mr_worker.c` (RPC loop + shuffle server).
  - **P7:** Complete `client_sdk.c` (`put`, `get`, `ls`, `rm`, `stat`, `cluster-status`, `mr-run`) and verify 5-container compose boot.

### Day 3 — Milestone 1 Integration (Working Distributed File System)
- **Morning:** Finish any remaining Day-2 RPC handlers and merge individual module PRs into `main`.
- **Afternoon (Integration Sprint 1):**
  - **P1 + P2 + P3 + P7** connect Master + 4 ChunkServers + Client CLI inside Docker.
  - Verify `put`, `get`, `ls`, `stat`, `rm` on multi-chunk files (`5 MB`, `10 MB`) with byte-for-byte SHA-256 verification.
- **Evening (Gate 1):** Tag `v0.5-dfs-core` when basic multi-node DFS works end-to-end. Meanwhile P4, P5, P6 finalize their hooks against live Master/ChunkServer.

### Day 4 — Milestone 2 Integration (Consistency, Self-Healing, MapReduce & Chaos)
- **Morning:**
  - Plug **P4** (Write Quorum `W=2`, leases, stale version rejection, read-repair) into Master/Chunk/Client.
  - Plug **P5** (Heartbeat monitor, `OP_REPLICATE_CHUNK`, bit-rot scrubber) into Master/Chunk.
  - Plug **P6** (MapReduce Master + 4 co-located MR Workers) into Docker Compose.
- **Afternoon (Chaos & Benchmark Sprint — P7 coordinates all 7):**
  - Run Chaos Test 1: `docker kill chunk-2` -> verify `RF=3` self-heals within `<= 15s` -> read file intact.
  - Run Chaos Test 2: Corrupt bytes in `chunk-1` `.blk` file -> verify CRC32 detection + quarantine + repair.
  - Run Chaos Test 3: Kill `chunk-2` mid-MapReduce -> verify task re-queued to healthy worker -> job succeeds.
  - Run Benchmark: Measure `1-worker` vs `4-worker` MapReduce runtime on `50 MB` text dataset + throughput (`MB/s`).
- **Evening (Gate 2):** Tag `v0.9-feature-complete`.

### Day 5 — Hardening, Verification, Slides & Rehearsal
- **08:00–12:00:** Fix any edge-case bugs from chaos tests, run ASan/Valgrind checks, capture clean terminal logs/screenshots, tag `v1.0-midterm`.
- **12:00–16:00:** Each person finalizes their **2–3 slides** in the shared deck using real architecture diagrams and Day-4/5 metrics; **P7** assembles Master Deck + records backup demo video.
- **16:00–18:00:** Full team conducts **2 timed rehearsals** (target: 15–16 minutes total, crisp handoffs between speakers 1 -> 7).

---

## 4. Presentation Slide Allocation (16 Slides Total — Equal Speaking Time)

| Slide(s) | Speaker | Topic & Required Content |
| :--- | :--- | :--- |
| **1** | **Person 7** *(Intro)* | Title, Problem Statement, AegisFS Overview & 7-Pillar Checklist |
| **2–3** | **Person 1** | **Communication:** Binary TCP Wire Protocol (32B header), ThreadPool concurrency, CRC32 integrity |
| **4–5** | **Person 2** | **DFS & Scalability:** Master/Chunk separation, Namespace & WAL crash recovery, Dynamic node scaling |
| **6–7** | **Person 3** | **Storage Engine:** Chunk layout (`.blk` + `.meta`), atomic temp+fsync+rename, streaming I/O metrics |
| **8–9** | **Person 4** | **Consistency:** `RF=3` & Write Quorum `W=2`, monotonic chunk versioning, write leases, read-repair |
| **10–11** | **Person 5** | **Fault Tolerance:** Heartbeat state machine (`2s/4s/6s`), autonomous self-healing flow, bit-rot scrubber recovery |
| **12–13** | **Person 6** | **Parallel Computing:** Data-local MapReduce over DFS chunks, Shuffle/Reduce flow, `1x` vs `4x` speedup chart |
| **14–16** | **Person 7** | **Cloud & Live Demo:** Docker multi-node cluster, cloud scale-out, live/recorded failover + MR demo & Q&A |

---

## 5. Individual Task Specifications

Open your role specification for detailed APIs, exact file checklists, unit test cases, and Day 1–5 actions:
- [Person 1 — Communication & Core Protocol](./tasks/person-1-communication.md)
- [Person 2 — Master Metadata & Scalability](./tasks/person-2-master-metadata.md)
- [Person 3 — ChunkServer Storage Engine](./tasks/person-3-storage-engine.md)
- [Person 4 — Consistency & Replication](./tasks/person-4-consistency.md)
- [Person 5 — Fault Tolerance & Self-Healing](./tasks/person-5-self-healing.md)
- [Person 6 — Parallel Computing & MapReduce](./tasks/person-6-mapreduce.md)
- [Person 7 — Cloud, Client CLI, QA & Deck Lead](./tasks/person-7-cloud-client-qa.md)
