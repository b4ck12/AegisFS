# Role 4: Consistency, Replication & Quorum Lead (14.28%)

**Pillar:** Consistency  
**Branch:** `feat/p4-consistency-quorum`  
**Target:** Enforce strong chunk-level consistency across AegisFS — parallel `RF=3` replication fan-out, write quorum (`W >= 2`), monotonic chunk versioning, write leases, and read-repair.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `src/common/replication.c` | Parallel multi-node `OP_PUT_CHUNK` fan-out (`pthread` per target) + quorum `W >= 2` evaluation & retry/failover read |
| `src/master/lease.c` | Master write-lease table (`file_path -> client_id, expires_at`), conflict rejection (`ERR_FILE_LOCKED`), and monotonic chunk version bumping |
| `src/chunk/replica_sync.c` | Chunk-side version guard (`incoming_version < local_version` -> `ERR_STALE_VERSION`) + stale chunk pruning helper |
| `include/aegis_consistency.h` | Interfaces between Master/Client/ChunkServer for leases, quorum writes, and version checks |
| `tests/unit/test_consistency.c` | Unit tests for lease contention, `W=2/3` quorum pass/fail, and stale replica rejection |

---

## 2. Core APIs You Expose

```c
/* aegis_consistency.h */
int lease_acquire(lease_mgr_t *mgr, const char *path, uint64_t client_id, uint64_t *lease_id_out);
int lease_validate(lease_mgr_t *mgr, const char *path, uint64_t lease_id);
int lease_release(lease_mgr_t *mgr, const char *path, uint64_t lease_id);

/* Parallel fan-out write to N targets, succeeds if >= quorum_w return AEGIS_OK */
int repl_write_quorum(const aegis_node_info_t *targets, uint32_t n_targets, uint32_t quorum_w,
                      uint64_t chunk_id, uint64_t version, const void *buf, uint32_t len,
                      uint32_t crc32, uint32_t *acked_node_ids_out, uint32_t *acked_count_out);

/* Failover read across ordered replica list; calls report_corrupt callback on bad replica */
int repl_read_with_failover(const aegis_node_info_t *replicas, uint32_t n_replicas,
                            uint64_t chunk_id, uint64_t expected_version, uint32_t expected_crc,
                            void **buf_out, uint32_t *len_out, uint32_t *bad_node_id_out);
```

---

## 3. Day-by-Day Execution Checklist

- **Day 1 AM:** Participate in header freeze; align `lease_t` hooks with P2 and `replica_sync` hooks with P3.
- **Day 1 PM:** Implement `lease.c` (with TTL expiration + mutex safety) and `replica_sync.c` version validation.
- **Day 2:** Implement `replication.c` parallel thread fan-out + quorum ACK counting + read-repair failover logic; write `test_consistency.c`.
- **Day 3:** Test quorum edge cases against mock ChunkServers (1 node down -> write still succeeds `2/3`; 2 nodes down -> cleanly returns `ERR_QUORUM_FAILED`).
- **Day 4:** Integrate into live Master, ChunkServer, and Client SDK (`P7`); verify concurrent writers to the same file are serialized via leases and stale rejoined replicas are rejected.
- **Day 5:** Final ASan check + capture quorum/consistency logs; complete **Slides 8–9**; rehearse.

---

## 4. Required Unit Tests (`tests/unit/test_consistency.c`)

1. `test_lease_mutual_exclusion`: Second writer on active path receives `ERR_FILE_LOCKED`; succeeds after release or TTL expiry.
2. `test_write_quorum_partial_failure`: Mock 3 targets where 1 fails/times out -> `repl_write_quorum(..., W=2)` returns `AEGIS_OK` with `acked_count=2`.
3. `test_write_quorum_insufficient`: Mock 3 targets where 2 fail -> returns `ERR_QUORUM_FAILED`.
4. `test_stale_version_rejection`: Attempt read/write with old `version=1` against chunk at `version=2` -> returns `ERR_STALE_VERSION`.

---

## 5. Presentation Slides Owned (Slides 8–9)

- **Slide 8 — Consistency Guarantees:** `RF=3` with Majority Write Quorum (`W=2`), why partial writes never corrupt committed files, and per-file Write Leases.
- **Slide 9 — Versioning & Read-Repair:** Monotonic `chunk_version` protecting against stale rejoined nodes + automatic failover & `OP_REPORT_CORRUPT` read-repair diagram.
