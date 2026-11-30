# 01 — Project Overview

## 1. Executive Summary

**AegisFS** is a **Self-Healing Distributed File System** written in **C (C11)** with integrated **Parallel MapReduce** computation and **Cloud-Ready Container Deployment**. Designed for the USTH Distributed Systems midterm project, AegisFS demonstrates how production-grade distributed storage primitives—inspired by GFS and HDFS—can be engineered cleanly from scratch in 5 days by a 7-person parallel engineering team.

AegisFS splits files into fixed-size chunks, replicates them across independent storage nodes (`ChunkServers`) coordinated by a central `Master` node, continuously monitors node and data health via heartbeats and CRC32 checksums, automatically heals lost or corrupted replicas without manual intervention, and executes data-local parallel MapReduce jobs directly on stored chunks.

---

## 2. Project Objectives & Requirements Mapping

Every requirement defined in `TODO.md` maps directly to a concrete deliverable in AegisFS:

| Requirement (`TODO.md`) | How AegisFS Satisfies It | Primary Owner(s) |
| :--- | :--- | :--- |
| **Distributed File System** | Hierarchical namespace on Master + chunked binary storage on ChunkServers + CLI (`put`, `get`, `ls`, `rm`, `stat`) | Person 2, Person 3, Person 7 |
| **Scalability** | Horizontal scale-out by adding ChunkServers dynamically; Master manages metadata only while data streams directly between Client and ChunkServers | Person 2, Person 7 |
| **Consistency** | Replication Factor `RF=3`, monotonic chunk versioning, Master lease/write locks, and Quorum Write ACK (`W=2` of `3`) + read-repair | Person 4 |
| **Fault Tolerance** | 2s heartbeats, 6s dead-node detection, automatic background re-replication (`RF` restoration), and CRC32 bit-rot self-healing | Person 5, Person 3 |
| **Communication** | Custom length-prefixed binary TCP RPC protocol, thread-pooled non-blocking I/O, zero-copy-friendly chunk streaming | Person 1 |
| **Parallel Computing / MapReduce** | Locality-aware MapReduce Coordinator & Workers processing AegisFS chunks in parallel (Map -> Hash Partition Shuffle -> Reduce) | Person 6 |
| **Cloud Computing** | Multi-container Docker Compose cluster (`1 Master + 4 Chunk/Worker Nodes`) deployable on local or cloud Linux VMs with dynamic node join | Person 7 |
| **C Language** | Pure C11 + POSIX `pthreads` + BSD/POSIX TCP sockets; zero bloated runtime dependencies | All 7 |
| **7 Roles + Presentation + 5 Days** | Strictly decoupled parallel modules with equal 14.28% workload, Day-1 interface freeze, and per-role slide ownership | All 7 |

---

## 3. Project Scope (5-Day Bounded Engineering)

To guarantee a rock-solid live demo within 5 days, scope is strictly separated into **Must-Have (Core Midterm)** and **Out-of-Scope (Avoid Scope Creep)**.

### In-Scope (Must Deliver)
- **Single-Master + Multi-ChunkServer architecture** with Master Write-Ahead Log (WAL) persistence so Master survives restarts.
- **Configurable Chunk Size** (default `1 MB` for fast testing/demo, configurable up to `64 MB`) and **Replication Factor** (`RF = 3`).
- **TCP Binary RPC Protocol** with magic header, protocol version, message type, payload length, CRC32 checksum, and request ID.
- **Write Quorum & Versioning** (`W >= 2` ACKs for RF=3, monotonic chunk version to reject stale replicas).
- **Autonomous Self-Healing Loop**:
  - Kill a ChunkServer -> Master detects timeout within `6s` -> Master schedules `REPLICATE_CHUNK` from healthy replica to another live ChunkServer -> `RF=3` restored automatically.
  - Corrupt a chunk file on disk -> Client/Scanner detects CRC32 mismatch -> triggers self-healing replacement from a healthy replica.
- **Parallel MapReduce Engine**:
  - Runs directly against files stored in AegisFS, scheduling Map tasks where chunks reside (data locality).
  - Ships with built-in workloads: `wordcount` and `freq_analytics` (log/text analysis), plus timing comparison vs. single-threaded execution.
- **Client CLI & Cluster Dashboard Command**:
  - `aegis put <local> <dfs_path>`, `get`, `ls`, `rm`, `stat`, `cluster-status`, `mr-run`.
- **Cloud Containerized Setup**:
  - `Dockerfile` + `docker-compose.yml` running 1 Master + 4 Chunk/Worker nodes + cloud VM deployment script (`deploy/cloud-up.sh`).
- **15–20 Minute Presentation Slide Deck** with live/recorded failover and MapReduce demo.

### Out-of-Scope (Explicitly Excluded to Protect Timeline)
- Multi-Master Raft/Paxos consensus (Master uses WAL + checkpointing; mention Raft as Future Work in slides).
- FUSE kernel filesystem mount (CLI + C Client SDK is faster, cleaner, and cross-container portable).
- TLS/mTLS encryption or Kerberos auth (keep wire protocol fast and inspectable for demo/debugging).
- Arbitrary user-uploaded `.so` dynamic plugins for MapReduce (compile built-in jobs cleanly into `mr_worker` via function registry).

---

## 4. Definition of Done (Acceptance Criteria)

The project is considered complete on Day 5 only when all 6 verification gates pass:

1. **Clean Build:** `make clean && make all` compiles with `gcc -std=c11 -Wall -Wextra -Werror` with zero warnings across all modules.
2. **Unit & Integration Tests:** All 7 module unit test suites pass, plus `make test-e2e` passes end-to-end in Docker.
3. **Self-Healing Demo:** Uploading a `10 MB` file (`RF=3`), killing 1 ChunkServer container (`docker kill chunk2`), waiting `<= 15s`, verifying `cluster-status` shows `RF=3` restored on remaining nodes, and reading the file back matches the original SHA-256/CRC32 byte-for-byte.
4. **Bit-Rot Demo:** Corrupting bytes inside a stored chunk on disk triggers CRC32 detection on read/audit and repairs the corrupted replica from a healthy peer.
5. **MapReduce Benchmark:** Running `mr-run wordcount` on a `50 MB` dataset across 4 parallel workers demonstrates measurable speedup (`>= 2.5x`) over 1-worker execution and writes accurate output back to AegisFS.
6. **Presentation Readiness:** Complete slide deck (16–20 slides, ~2–3 per person) rehearsed twice with recorded backup video.
