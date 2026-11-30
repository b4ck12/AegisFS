# 09 — Presentation Blueprint, Live Demo Script & Q&A Prep

This guide ensures all **7 team members** deliver a cohesive, equal-share **15–17 minute midterm presentation** backed by verified metrics and a bulletproof demo.

---

## 1. Slide Deck Structure (16 Slides — ~2 Min per Speaker)

| Slide | Speaker | Title | Key Visual / Evidence to Include |
| :--- | :--- | :--- | :--- |
| **1** | **Person 7** | AegisFS: Self-Healing Distributed Storage | Team roster + 7 Distributed Systems requirements checklist |
| **2** | **Person 1** | Communication: Binary TCP Wire Protocol | 32-byte `aegis_proto_hdr_t` diagram + framing/CRC design |
| **3** | **Person 1** | Concurrency & Integrity Kernel | Ring-buffer `pthread` pool diagram + CRC32 throughput (`MB/s`) |
| **4** | **Person 2** | DFS Control Plane & WAL Persistence | Master/Chunk separation + `master.wal`/`master.ckpt` recovery flow |
| **5** | **Person 2** | Scalability & Balanced Placement | Dynamic node scale-out (`4 -> 6` nodes) + chunk skew % chart |
| **6** | **Person 3** | ChunkServer Storage Engine | `.blk` + `.meta` layout + atomic `tmp -> fsync -> rename` flow |
| **7** | **Person 3** | Streaming I/O & Corruption Guard | Local read/write benchmark + bit-rot detection trace |
| **8** | **Person 4** | Consistency: Quorum Writes & Leases | `RF=3`, `W=2` parallel fan-out diagram + lease conflict handling |
| **9** | **Person 4** | Monotonic Versioning & Read-Repair | Stale rejoined node rejection + read failover sequence |
| **10** | **Person 5** | Fault Tolerance: Heartbeat State Machine | `2s` heartbeat, `4s SUSPECT`, `6s DEAD` timeline diagram |
| **11** | **Person 5** | Autonomous Self-Healing & Scrubber | P2P `OP_REPLICATE_CHUNK` flow + real `< 15s` recovery log |
| **12** | **Person 6** | Parallel Computing: MapReduce on AegisFS | Data-local Map -> Shuffle/Sort -> Reduce architecture diagram |
| **13** | **Person 6** | MapReduce Speedup & Task Recovery | `1-worker` vs `4-worker` speedup bar chart + locality hit % |
| **14** | **Person 7** | Cloud Deployment & Container Topology | Docker Compose multi-node diagram + cloud scale-out script |
| **15** | **Person 7** | End-to-End Verification Scorecard | Pass/Fail matrix (E2E Integrity, Kill Node, Bit-Rot, MR Chaos) |
| **16** | **Person 7** | Live Demo & Future Work | Live terminal walkthrough + Future Work (Raft Multi-Master, Erasure Coding) |

---

## 2. Live Demo Script (2.5 Minutes — Terminal Split-Screen)

Prepare **3 terminal panes** before going on stage (plus a recorded 1080p backup video ready in case of projector failure):
- **Pane 1:** `docker compose logs -f master` (shows heartbeats, `DEAD` detection, healing queue, and WAL commits live)
- **Pane 2:** Interactive CLI (`watch -n 1 docker compose exec cli aegis-cli cluster-status`)
- **Pane 3:** Demo execution commands run by Person 7:

```bash
# Step 1 (15s): Upload 10 MB file with RF=3 & verify healthy status
aegis-cli put /data/demo10m.bin /demo/file.bin --rf 3
aegis-cli stat /demo/file.bin

# Step 2 (30s): Kill chunk-2 live -> watch Pane 1 detect DEAD at 6s and heal RF=3!
docker compose kill chunk-2
sleep 12
aegis-cli stat /demo/file.bin        # Shows RF=3 restored across remaining nodes
aegis-cli get /demo/file.bin /tmp/recovered.bin
sha256sum /data/demo10m.bin /tmp/recovered.bin

# Step 3 (45s): Run Data-Local MapReduce WordCount on 50 MB text in AegisFS
aegis-cli mr-run wordcount /data/corpus50m.txt /mr-out/demo --reducers 2
aegis-cli ls /mr-out/demo
```

---

## 3. Anticipated Instructor Q&A Cheat Sheet

Keep answers concise (20–30 seconds) and grounded in what AegisFS actually implements:

1. **Q: Isn't a single Master a Single Point of Failure (SPOF)?**
   - *A (Person 2):* Yes, for a 5-day scope we chose a single Master for simple strong metadata consistency, paired with an `fsync`-backed WAL (`master.wal`) + checkpoints so Master recovers state cleanly on restart. Full HA active-passive failover via **Raft consensus** is our top Future Work item.
2. **Q: Where does AegisFS sit on the CAP Theorem?**
   - *A (Person 4):* For file writes, AegisFS favors **CP (Consistency + Partition Tolerance)** on chunk commits via majority write quorum (`W=2` of `3`) and monotonic versioning—if `< 2` replicas ACK, the write fails rather than leaving split-brain data. Reads remain **available** as long as at least 1 healthy uncorrupted replica is reachable.
3. **Q: Why use a custom Binary TCP protocol instead of HTTP/REST or gRPC?**
   - *A (Person 1):* In pure C11 without external dependencies, a fixed 32-byte network-order frame header gives exact framing (`read_exact`), zero JSON parsing overhead, and direct streaming of 1–64 MiB binary chunks with end-to-end CRC32 checks.
4. **Q: How do you prevent a crashed node with outdated data from serving stale reads when it comes back?**
   - *A (Person 4 / Person 5):* Every chunk carries a monotonic `version`. On rejoin, the ChunkServer sends `OP_FULL_BLOCK_REPORT`; Master compares reported versions against committed metadata and issues `OP_DELETE_CHUNK` for any stale or deleted chunk IDs.
5. **Q: How does MapReduce take advantage of AegisFS rather than just reading over the network?**
   - *A (Person 6):* Each container co-locates `aegis-chunk` and `aegis-mr-worker`. The MapReduce Coordinator queries `OP_GET_FILE_LOCS` and schedules Map tasks onto workers sharing the host of a valid chunk replica first, avoiding cross-node data copies during the Map phase.
