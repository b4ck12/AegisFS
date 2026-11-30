# Role 2: Metadata Master & Namespace Scalability Lead (14.28%)

**Pillar:** Distributed File System & Scalability  
**Branch:** `feat/p2-master-metadata`  
**Target:** Build `aegis-master` core — hierarchical file namespace, persistent Write-Ahead Log (WAL) crash recovery, scalable ChunkServer registry, and placement allocator.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `src/master/master_main.c` | Daemon entry, CLI/env config, thread-pool accept loop, RPC opcode router |
| `src/master/namespace.c` | Thread-safe file/chunk metadata table (`create`, `lookup`, `list`, `delete`, `stat`) |
| `src/master/metadata_log.c` | Append-only WAL (`master.wal` + `fsync`) and binary snapshot (`master.ckpt`) replay |
| `src/master/allocator.c` | Balanced ChunkServer selection (lowest disk usage + distinct node diversity) |
| `include/aegis_master_internal.h` | Internal Master state structs shared cleanly with P4 (`lease.c`) and P5 (`health_monitor.c`, `self_healer.c`) |
| `tests/unit/test_master_meta.c` | Unit tests for namespace ops, WAL crash/reload recovery, and allocator spread |

---

## 2. Core Interfaces Exposed to P4 & P5

Expose clean internal C functions (mutex-safe) so P4 & P5 work in parallel without editing `namespace.c`:

```c
/* aegis_master_internal.h */
int  ns_get_chunk_meta(master_ctx_t *ctx, uint64_t chunk_id, aegis_chunk_meta_t *out);
int  ns_add_chunk_replica(master_ctx_t *ctx, uint64_t chunk_id, uint32_t node_id);
int  ns_remove_chunk_replica(master_ctx_t *ctx, uint64_t chunk_id, uint32_t node_id);
int  ns_list_under_replicated(master_ctx_t *ctx, uint32_t target_rf, uint64_t *chunk_ids_out, size_t max_out);
int  alloc_pick_nodes(master_ctx_t *ctx, uint32_t count, const uint32_t *exclude_ids, size_t num_exclude, aegis_node_info_t *out);
```

---

## 3. Day-by-Day Execution Checklist

- **Day 1 AM:** Participate in header freeze; define `aegis_master_internal.h` with P4 and P5.
- **Day 1 PM:** Implement `namespace.c` (hash table / dynamic array of files -> ordered `chunk_id`s) + `allocator.c`.
- **Day 2:** Implement `metadata_log.c` (WAL record append + replay on boot) and `master_main.c` RPC router (`OP_CREATE_FILE`, `OP_ALLOC_CHUNK`, `OP_COMMIT_CHUNK`, `OP_GET_FILE_LOCS`, `OP_LIST_DIR`, `OP_DELETE_FILE`, `OP_STAT_FILE`, `OP_REGISTER_NODE`).
- **Day 3:** Milestone 1 integration with P1, P3, P7 inside Docker; verify Master restart restores all uploaded filenames and chunk mappings from `master.wal`.
- **Day 4:** Support P4 (`lease.c`) and P5 (`health_monitor.c`, `self_healer.c`) integration + scale-out test (add 5th/6th node live without restart).
- **Day 5:** ASan/Valgrind leak check on Master shutdown; complete **Slides 4–5**; rehearse.

---

## 4. Required Unit Tests (`tests/unit/test_master_meta.c`)

1. `test_namespace_crud`: Create, duplicate-reject, list prefix, stat, and delete files.
2. `test_wal_recovery`: Create 50 files & commit 200 chunks, destroy in-memory state, reload from `master.wal`, assert 100% metadata equality.
3. `test_allocator_balance`: Simulate 6 nodes with varying free space; verify allocator selects distinct live nodes and keeps chunk count skew `<= 15%`.

---

## 5. Presentation Slides Owned (Slides 4–5)

- **Slide 4 — DFS Control Plane & WAL Persistence:** Separation of metadata from data path; Master in-memory structures + `master.wal` / `master.ckpt` recovery flow.
- **Slide 5 — Scalability & Balanced Placement:** Dynamic `OP_REGISTER_NODE` horizontal scale-out + utilization-aware allocator distribution results.
