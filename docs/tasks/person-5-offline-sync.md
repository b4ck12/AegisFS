# Role 5: Venus Offline Queue, Reconnect Sync & CLI Lead (14.28%)

**Module Group:** A — Client (Offline Staging, Persistent Queue, Syncer & CLI)  
**Branch:** `feat/p5-offline-sync`  
**Goal:** Build `aegis-client` CLI/daemon entrypoint, persistent `pending/` + SQLite `pending_ops` offline queue surviving crashes/restarts across 300s disconnects, and the FIFO reconnect sync worker.

---

## 1. Exact Files Owned

| File | Exact Responsibilities |
| :--- | :--- |
| `src/client/client_main.c` | CLI & daemon entrypoint (`upload`, `download`, `ls`, `status`, `sync`, `daemon`), init `local.db`, spawn `state_ping_thread` (P4), `state_watch_thread` (P4), `syncer_thread` (P5), `ui_http_thread` (P7) |
| `src/client/offline_queue.c` | Stage offline uploads/edits atomically into `pending/<op_id>`, persist `pending_ops` in `local.db` (`PENDING`), keep 1 active edit safely per file without mutating `IN_FLIGHT` ops |
| `src/client/syncer.c` | Background FIFO sync worker woken on `ONLINE`, stream queued files via `OP_UPLOAD_START` + `OP_DATA_CHUNK`, exponential backoff retry, delete `pending/` ONLY after `COMMITTED`/`DEDUP`/`CONFLICT`, pull `v2` + conflict copy on conflict |
| `tests/unit/test_sync.c` | Unit tests for `PENDING` queue survival across DB reopen, FIFO ordering, `IN_FLIGHT` protection, and `CONFLICT` state transition |

---

## 2. Exact C APIs & Safety Invariants

```c
int queue_enqueue_upload(client_ctx_t *ctx, const char *local_src, const char *dfs_name,
                         int64_t base_version, char op_id_out[37]);
int queue_latest_pending_path(client_ctx_t *ctx, const char *dfs_name, char path_out[512]);
int syncer_run_once(client_ctx_t *ctx); /* Called by syncer_thread on ONLINE or CLI `sync` */
```

### Mandatory Safety Rules (`AegisFS-2.docx`)
1. **Persist Before Acking User:** Write `pending/<op_id>` -> `fsync()` -> compute SHA-256 -> `INSERT INTO pending_ops ... sync_state='PENDING'`. Restarting `aegis-client` while offline reloads all `PENDING` rows intact.
2. **Never Delete Before Commit:** Delete `pending/<op_id>` ONLY after Coordinator returns `OP_STATUS_COMMITTED`, `OP_STATUS_DEDUP`, or `OP_STATUS_CONFLICT`.
3. **Never Mutate `IN_FLIGHT`:** If a user edits the same file while its previous op is `IN_FLIGHT`, queue/update a separate `PENDING` operation safely.
4. **Conflict Handling:** When Coordinator returns `OP_STATUS_CONFLICT`, mark `pending_ops.sync_state = 'CONFLICT'`, save `conflict_note`, and trigger P4 `cache_read_file` to pull latest `v2` + `<stem>.conflict-<client>-<ts>.<ext>`.

---

## 3. Handoffs with Teammates

- **Calls P4 (`cache.c`, `state.c`):** Checks `state_is_online(ctx)` on `upload`; calls `cache_get_base_version` when queuing offline; updates cache via `cache_put_local` after sync succeeds.
- **Calls P2 (`coord_service.c`):** Streams `OP_UPLOAD_START` + `OP_DATA_CHUNK` + `OP_DATA_END` and processes `OP_UPLOAD_RESULT`.
- **Exposed to P7 (`ui_http.c`):** `pending_ops` table powers the Dashboard **Sync Center** (`PENDING`, `IN_FLIGHT`, `SYNCED`, `CONFLICT`).

---

## 4. Day 1–5 Checklist

- **Day 1 AM:** Co-design `aegis_client_internal.h` and CLI flags (`upload`, `download`, `ls`, `status`, `sync`, `daemon`) with P4 & P7.
- **Day 1 PM:** Implement `offline_queue.c` (`pending/` + `local.db` `pending_ops` persistence across DB close/reopen) + `client_main.c` CLI parser.
- **Day 2:** Link `libaegis_common.a`; implement `syncer.c` (FIFO replay thread + `OP_UPLOAD_START` stream + backoff retry + conflict handling).
- **Day 3 (Gate 1):** Verify Scenario 2 (300s real disconnect: offline upload queues `PENDING`, survives `docker compose restart client-a`).
- **Day 4 (Gate 2):** Verify Scenario 3 (reconnect auto-sync + concurrent edit conflict creating `report.conflict-client-a-*.txt`) & Scenario 5 (`operation_id` retry dedup).
- **Day 5:** ASan/Valgrind leak check on `offline_queue.c` & `syncer.c`; complete **Slides 10–11**; rehearse.

---

## 5. Presentation Slides Owned (Slides 10–11)

- **Slide 10 — Coda-Inspired Offline Queue & FIFO Syncer:** `pending/` + SQLite persistence, delete-after-commit invariant, `operation_id` retry safety.
- **Slide 11 — 300-Second Disconnect & Conflict Sync Evidence:** Real terminal/SQLite logs showing 5-min disconnect, container restart survival, reconnect sync & conflict preservation.
