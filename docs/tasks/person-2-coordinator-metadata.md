# Role 2: Vice Coordinator Core, SQLite Metadata & Conflict Engine Lead (14.28%)

**Module Group:** B — Coordinator (Core Metadata, Transactions & Conflicts)  
**Branch:** `feat/p2-coord-core`  
**Goal:** Build `aegis-coordinator` core: TCP RPC router, WAL-backed `coordinator.db` (`libsqlite3`), file/version metadata, `operation_id` idempotency, and optimistic `base_version` conflict preservation.

---

## 1. Exact Files Owned

| File | Exact Responsibilities |
| :--- | :--- |
| `include/aegis_coord_internal.h` | Shared Coordinator state (`coord_ctx_t` holding `sqlite3 *db`, `db_mutex`, `CallbackHub`, `RepairMgr`) agreed with P3 & P6 |
| `src/coordinator/coord_main.c` | Entrypoint, config load, `coord_db_open`, launch P3 HTTP/Callback & P6 Repair threads, TCP accept -> `threadpool` dispatch, clean `SIGINT` shutdown |
| `src/coordinator/coord_db.c` | Create `files`/`replicas`/`operations`/`storage_nodes` tables, prepared statements, `coord_db_commit_upload` (`BEGIN IMMEDIATE`), `coord_db_list_files`, `coord_db_get_file` |
| `src/coordinator/coord_service.c` | RPC handlers: `OP_PING`, `OP_LIST_FILES`, `OP_GET_VERSION`, `OP_UPLOAD_START` (stream to staging -> call P6 `repl_write_rf2` -> commit/conflict -> notify P3), `OP_DOWNLOAD_FILE` (call P6 `repl_read_failover` -> stream to client) |
| `tests/unit/test_coord_db.c` | Unit tests for SQLite `BEGIN IMMEDIATE` tx, `operation_id` dedup, `base_version` conflict copy naming, and DB restart reload |

---

## 2. Core Logic & Conflict Rule You Implement

Inside `coord_db_commit_upload()` (`BEGIN IMMEDIATE` SQLite transaction):
1. Query `operations` by `operation_id`:
   - If found -> return `OP_STATUS_DEDUP` with saved `result_version` & `result_name` immediately (idempotent retry!).
2. Query `files` by `name` to read `current_version` (`0` if new file).
3. If `base_version == current_version`:
   - Generate/keep `file_id`, set `new_version = current_version + 1`, upsert `files`, insert 2 rows into `replicas`, insert `operations(COMMITTED)` -> commit!
4. If `base_version != current_version` (**Conflict!**):
   - Keep existing `files[name]` untouched at `current_version` (`v2`).
   - Build unique conflict name `<stem>.conflict-<client_id>-<unix_ts>.<ext>` (new `file_id`, `version = 1`), insert into `files` + `replicas` + `operations(CONFLICT)` -> commit!

---

## 3. Handoffs with Teammates

- **Calls P6 (`replication.c`):** `repl_write_rf2(ctx, storage_key, staged_tmp_path, sha256, out_nodes)` and `repl_read_failover(ctx, file_id, version, client_conn)`.
- **Calls P3 (`callbacks.c`):** `cb_broadcast_file_event(ctx->cb_hub, EVENT_FILE_UPDATED, &meta, client_id)` after commit (and `EVENT_FILE_CONFLICT` on conflict).
- **Used by P4 & P5:** Responds to `OP_PING`, `OP_LIST_FILES`, `OP_GET_VERSION`, `OP_UPLOAD_START`, `OP_DOWNLOAD_FILE`.

---

## 4. Day 1–5 Checklist

- **Day 1 AM:** Co-design `aegis_coord_internal.h` with P3 & P6 during header freeze.
- **Day 1 PM:** Implement `coord_db.c` (all SQLite3 schemas + prepared statements + `BEGIN IMMEDIATE` commit/conflict) and pass `test_coord_db.c`.
- **Day 2:** Link `libaegis_common.a`; implement `coord_service.c` (`OP_PING`, `OP_LIST_FILES`, `OP_GET_VERSION`, `OP_UPLOAD_START`, `OP_DOWNLOAD_FILE`) and `coord_main.c`.
- **Day 3 (Gate 1):** Integrate with P6 Storage & P4/P5 Clients in Docker; verify 2-client upload/download and Coordinator restart persistence (`Scenario 5`).
- **Day 4 (Gate 2):** Verify `base_version` conflict copy creation (`Scenario 3`) + P3 callback triggers + AWS EC2 run (`Scenario 6`).
- **Day 5:** ASan/Valgrind leak check on `aegis-coordinator`; complete **Slides 4–5**; rehearse.

---

## 5. Presentation Slides Owned (Slides 4–5)

- **Slide 4 — Vice Coordinator & Transactional SQLite:** Schema (`files`, `replicas`, `operations`), `BEGIN IMMEDIATE` atomicity, `operation_id` deduplication.
- **Slide 5 — AFS Session Semantics & Conflict Engine:** Optimistic `base_version` check keeping `v2` + `<stem>.conflict-<client>-<ts>.<ext>`.
