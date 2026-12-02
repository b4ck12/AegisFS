# Role 6: Storage Nodes, RF=2 Replication & Self-Healing Lead (14.28%)

**Module Group:** C — Storage Tier, Replication & Autonomous Repair  
**Branch:** `feat/p6-storage-healing`  
**Goal:** Build `aegis-storage` daemon (UUID-keyed atomic disk store, 3s heartbeats) and Coordinator's `RF = 2` replication, failover reads, node `OFFLINE` detection, and autonomous self-healing repair thread.

---

## 1. Exact Files Owned

| File | Exact Responsibilities |
| :--- | :--- |
| `src/storage/storage_main.c` | Storage daemon entry, TCP accept -> threadpool (`OP_PUT_FILE_START`, `OP_GET_FILE`, `OP_DELETE_FILE`), startup scan + 3s `OP_STORAGE_HB` thread, prune `delete_keys` on rejoin |
| `src/storage/disk.c` | Strict `storage_key` validation (`[a-f0-9-]+_v[0-9]+`), `tmp -> fsync -> sha256 -> rename` to `objects/<storage_key>.dat`, verified read stream, `statvfs` free space |
| `src/coordinator/replication.c` | `repl_write_rf2`: select 2 distinct `ONLINE` Storage Nodes, stream `OP_PUT_FILE_START`, require both ACKs + SHA-256 match; `repl_read_failover`: read primary, fail over to 2nd replica on timeout/SHA-256 mismatch |
| `src/coordinator/repair.c` | `OP_STORAGE_HB` handler updating `storage_nodes`, 3s monitor marking node `OFFLINE` after 3 misses (~9–10s), background repair thread copying 1-replica files to 3rd `ONLINE` node & marking `DEGRADED` if `< 2` nodes exist |
| `tests/unit/test_storage_repair.c` | Unit tests for path-traversal rejection, atomic write + SHA-256 check, failover read, 3-miss `OFFLINE`, and repair selection |

---

## 2. Exact C APIs Exposed to P2 & P3

```c
/* replication.c -> called by P2 coord_service.c */
int repl_write_rf2(coord_ctx_t *ctx, const char *storage_key, const char *staged_tmp_path,
                   const char *expected_sha256, char out_node_ids[2][32]);
int repl_read_failover(coord_ctx_t *ctx, const char *file_id, int64_t version,
                       const char *expected_sha256, aegis_conn_t *client_conn);

/* repair.c -> started by P2 coord_main.c; notifies P3 callbacks.c */
int   repair_handle_heartbeat(coord_ctx_t *ctx, const rpc_storage_hb_t *hb, const char *keys, aegis_conn_t *conn);
void *coord_repair_thread(void *coord_ctx);
```

---

## 3. Handoffs with Teammates

- **Called by P2:** `coord_service.c` delegates all storage writes (`RF=2`) and failover reads to `replication.c`, and dispatches `OP_STORAGE_HB` to `repair.c`.
- **Calls P3 (`callbacks.c`):** Fires `cb_broadcast_event(EVENT_NODE_STATUS / EVENT_REPAIR_DONE)` when a Storage Node drops `OFFLINE` or when `RF=2` is healed onto the 3rd node.
- **Configured by P7 (`docker-compose.yml`, AWS):** Runs as 3 independent Storage containers/EC2 instances (`storage-1`, `storage-2`, `storage-3`) with isolated disks.

---

## 4. Day 1–5 Checklist

- **Day 1 AM:** Co-design `OP_PUT_FILE_START`, `OP_GET_FILE`, `OP_DELETE_FILE`, `OP_STORAGE_HB` (`include/aegis_proto.h`) and hooks in `aegis_coord_internal.h`.
- **Day 1 PM:** Implement `storage/disk.c` (UUID-key validation, atomic `tmp -> fsync -> sha256 -> rename`, `statvfs`) + disk unit tests (`test_storage_repair.c`).
- **Day 2:** Link `libaegis_common.a`; implement `storage_main.c` + `coordinator/replication.c` (`RF=2` dual-node commit + failover read).
- **Day 3 (Gate 1):** Connect 3 Storage containers to Coordinator; verify uploads write to 2 distinct nodes and downloads verify SHA-256.
- **Day 4 (Gate 2):** Implement & test `coordinator/repair.c`: run **Scenario 4** (`docker kill storage-2` -> uncached download succeeds -> repair worker restores `RF=2` onto `storage-3` within ~12–15s -> restart `storage-2` and verify stale-key reconciliation).
- **Day 5:** ASan/Valgrind leak check on `aegis-storage` + `repair.c`; complete **Slides 12–13**; rehearse.

---

## 5. Presentation Slides Owned (Slides 12–13)

- **Slide 12 — Storage Engine & `RF = 2` Replication:** UUID-keyed disk layout (anti-traversal), atomic `tmp->fsync->sha256->rename`, dual-node commit across 3 Storage Nodes.
- **Slide 13 — Heartbeats, Failover & Self-Healing:** 3s heartbeat -> `OFFLINE` at 3 misses, download failover sequence, repair thread restoring `RF=2` + measured recovery times.
