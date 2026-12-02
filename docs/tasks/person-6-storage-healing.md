# Role 6: Storage Nodes, RF=2 Replication & Self-Healing Lead (14.28%)

**Module Group:** C — Storage Tier, Replication & Autonomous Repair  
**Branch:** `feat/p6-storage-healing`  
**Target:** Build `aegis-storage` (`PutFile`, `GetFile`, `DeleteFile`, 3s `Heartbeat`) and Coordinator's `RF = 2` replication, failover reads, node failure detection, and autonomous self-healing repair worker.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `storage/main.go` | Storage Node gRPC daemon, startup disk key scan, 3s `StorageHeartbeat` sender, obsolete key pruning |
| `storage/disk.go` | UUID-keyed storage (`objects/<file_id>_v<ver>.dat`), atomic `tmp -> fsync -> rename`, SHA-256 verify on write/read |
| `coordinator/replication.go` | Select 2 distinct `ONLINE` Storage Nodes, parallel/dual `PutFile` (`RF=2` required for commit), failover `GetFile` on timeout or hash mismatch |
| `coordinator/repair.go` | Track storage heartbeats (`OFFLINE` after 3 misses ~9–10s), background repair worker restoring `RF=2` onto 3rd node, `DEGRADED` status handling |
| `tests/unit/storage_repair_test.go` | Unit tests for atomic disk write, SHA-256 mismatch failover, `OFFLINE` detection, and repair worker |

---

## 2. Core Invariants (`AegisFS-2.docx` Roadmap 04)

1. **Path Traversal Prevention:** Storage Nodes accept only `storage_key = "<file_id>_v<version>"` (strictly validated alphanumeric/UUID/`_` format); user filenames never touch disk paths.
2. **Strict `RF = 2` Commit:** Coordinator commits an upload only after **2 distinct Storage Nodes** persist the file and confirm matching **SHA-256**.
3. **Failover & Self-Healing:**
   - Heartbeat every `3s`; `3` consecutive misses (~9–10s) -> `storage_nodes.status = OFFLINE`.
   - Download failing over on timeout or SHA-256 mismatch transparently reads the 2nd healthy replica.
   - Repair Worker scans for files with `< 2` `ONLINE` replicas, copies from healthy replica to a healthy 3rd node lacking that version, verifies SHA-256, and updates `replicas` in SQLite (or marks `FILE_DEGRADED` if cluster has `< 2` online nodes).
   - Rejoining nodes send `stored_keys` in heartbeat; Coordinator returns `delete_keys` for obsolete/garbage-collected versions.

---

## 3. Staged Checklist

- **Stage 0:** Lock `StorageService` RPCs (`PutFile`, `GetFile`, `DeleteFile`, `Heartbeat`) in `proto/aegisfs.proto`.
- **Stage 1 (Roadmaps 1–2):** Build `storage/disk.go` & `storage/main.go` + basic single-node upload/download integration with P2.
- **Stage 2 (Roadmaps 3–4):** Expand to 3 Storage Nodes, implement `coordinator/replication.go` (`RF=2` + failover) and `coordinator/repair.go` (heartbeats + repair worker).
- **Stage 3 (Roadmaps 5–6):** Benchmark Scenario 4 (kill `storage-2`, measure detection & `RF=2` repair latency); build **Slides 12–13**.

---

## 4. Presentation Slides Owned (Slides 12–13)

- **Slide 12 — Storage Architecture & `RF = 2` Replication:** UUID-keyed disk layout, atomic `tmp -> fsync -> rename`, dual-node SHA-256 commit across 3 Storage Nodes.
- **Slide 13 — Failure Detection & Autonomous Self-Healing:** 3s heartbeat -> `OFFLINE` transition, read failover sequence, repair worker copying to 3rd node + measured recovery time.
