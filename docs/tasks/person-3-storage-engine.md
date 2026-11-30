# Role 3: ChunkServer Storage & Integrity Lead (14.28%)

**Pillar:** Distributed File System  
**Branch:** `feat/p3-chunk-storage`  
**Target:** Build `aegis-chunk` storage engine — durable atomic chunk persistence (`.blk` + `.meta`), streaming TCP chunk I/O, and CRC32 data integrity verification.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `src/chunk/chunk_main.c` | Daemon entry, startup registration (`OP_REGISTER_NODE` + `OP_FULL_BLOCK_REPORT`), RPC dispatch loop |
| `src/chunk/storage_engine.c` | Data dir initialization, atomic `tmp -> fsync -> rename` writes, disk free/used stats (`statvfs`) |
| `src/chunk/chunk_io.c` | Handlers for `OP_PUT_CHUNK`, `OP_GET_CHUNK`, `OP_DELETE_CHUNK` + `.meta` binary sidecar I/O |
| `include/aegis_chunk_internal.h` | Internal ChunkServer state shared with P4 (`replica_sync.c`) and P5 (`heartbeat_agent.c`) |
| `tests/unit/test_chunk_storage.c` | Unit tests for atomic writes, CRC mismatch rejection, and block scan recovery |

---

## 2. Core Interfaces Exposed to P4 & P5

```c
/* aegis_chunk_internal.h */
int chunk_store_write_atomic(chunk_ctx_t *ctx, uint64_t chunk_id, uint64_t version, const void *data, uint32_t len, uint32_t expected_crc);
int chunk_store_read_verified(chunk_ctx_t *ctx, uint64_t chunk_id, uint64_t expected_version, void **data_out, uint32_t *len_out, uint32_t *crc_out);
int chunk_store_delete(chunk_ctx_t *ctx, uint64_t chunk_id);
int chunk_store_quarantine(chunk_ctx_t *ctx, uint64_t chunk_id); /* used by P5 scrubber */
int chunk_store_scan_inventory(chunk_ctx_t *ctx, aegis_chunk_meta_t *out, size_t max_items, size_t *count_out);
```

---

## 3. Day-by-Day Execution Checklist

- **Day 1 AM:** Participate in header freeze; define `aegis_chunk_internal.h` with P4 and P5.
- **Day 1 PM:** Implement `storage_engine.c` (`.blk` + `.meta` format, atomic temp-write + `fsync` + `rename`, `statvfs` capacity query) and unit tests.
- **Day 2:** Implement `chunk_io.c` and `chunk_main.c` (`OP_PUT_CHUNK`, `OP_GET_CHUNK`, `OP_DELETE_CHUNK`, startup `OP_FULL_BLOCK_REPORT`).
- **Day 3:** Milestone 1 integration with P2 + P7; verify multi-chunk binary file upload/download across 4 ChunkServer containers.
- **Day 4:** Wire P4 (`replica_sync.c` version checks) and P5 (`heartbeat_agent.c` P2P pull + scrubber quarantine); test disk corruption handling.
- **Day 5:** Benchmark sequential disk read/write throughput & run ASan check; complete **Slides 6–7**; rehearse.

---

## 4. Required Unit Tests (`tests/unit/test_chunk_storage.c`)

1. `test_atomic_put_and_get`: Write 1 MiB chunk, verify `.blk` and `.meta` exist, read back and check byte equality.
2. `test_crc_corruption_detection`: Modify 1 byte inside `<id>.blk` on disk, call `chunk_store_read_verified`, assert `ERR_CRC_MISMATCH`.
3. `test_inventory_scan_on_restart`: Write 20 chunks, re-initialize `chunk_ctx_t`, confirm `chunk_store_scan_inventory` recovers all 20 chunk IDs/versions/CRCs.

---

## 5. Presentation Slides Owned (Slides 6–7)

- **Slide 6 — ChunkServer Storage Architecture:** On-disk layout (`chunks/<id>.blk`, `.meta`, `tmp/`, `quarantine/`); why atomic `write -> fsync -> rename` prevents half-written chunks.
- **Slide 7 — Data Integrity & Streaming Performance:** CRC32 verification on write/read + startup full block report + measured chunk I/O throughput.
