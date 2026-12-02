# Role 4: Venus Client Cache & Online/Offline State Machine Lead (14.28%)

**Module Group:** A — Client (Whole-File Cache & Connectivity State)  
**Branch:** `feat/p4-client-cache`  
**Goal:** Build the Venus Client Agent's whole-file cache (`cache/` + `local.db`), real network `OP_PING` connectivity state machine (`ONLINE` / `OFFLINE`), callback/polling validation, and `STALE_UNVERIFIED` offline reads.

---

## 1. Exact Files Owned

| File | Exact Responsibilities |
| :--- | :--- |
| `include/aegis_client_internal.h` | Shared Client context (`client_ctx_t`: `local.db`, `is_online` mutex/cond, cache & queue APIs) agreed with P5 & P7 |
| `src/client/cache.c` | `local.db` `cached_files` SQLite CRUD, `cache_download_or_get(ctx, name, force_net, out_path, &is_stale)`, atomic `tmp -> fsync -> sha256 -> rename` into `cache/<file_id>`, `cache_mark_invalidated`, `cache_store_after_upload` |
| `src/client/state.c` | `state_ping_thread` (3–5s `OP_PING` with 2000 ms timeout -> real `ONLINE`/`OFFLINE`), `state_watch_thread` (`OP_WATCH_EVENTS` listener + 5s `OP_GET_VERSION` fallback polling when stream is down) |
| `tests/unit/test_cache.c` | Unit tests for warm cache hit vs miss, SHA-256 tamper detection, `INVALIDATED` transition, `OFFLINE` stale read, and `ERR_UNAVAILABLE_OFFLINE` |

---

## 2. Exact C APIs & Behavior You Expose to P5 & P7

```c
int  cache_init_db(sqlite3 *db, const char *data_dir);
int  cache_read_file(client_ctx_t *ctx, const char *name, const char *dest_path,
                     bool no_cache, bool *used_cache_out, bool *is_stale_out);
int  cache_put_local(client_ctx_t *ctx, const aegis_file_meta_t *meta, const char *src_path);
int  cache_invalidate_by_id(client_ctx_t *ctx, const char *file_id, int64_t new_version);
int  cache_get_base_version(client_ctx_t *ctx, const char *name, int64_t *ver_out);
bool state_is_online(client_ctx_t *ctx);
```

### Mandatory Offline & AFS Rules
- **No Fake Offline Toggle:** `is_online` changes ONLY via real `OP_PING` TCP timeout/connect result in `state_ping_thread`.
- **Online Read:** If `cached_files[name].cache_state == VALID` and local `cache/<file_id>` SHA-256 matches, copy directly to `dest_path` (`used_cache = true`, 0 network calls!). Otherwise stream via `OP_DOWNLOAD_FILE`, verify SHA-256, save atomically to `cache/<file_id>`, mark `VALID`.
- **Offline Read:** If cached (or pending in P5's queue), serve local file with `is_stale_out = true` (`STALE_UNVERIFIED — "may be outdated"`). If uncached, return `ERR_UNAVAILABLE_OFFLINE`.

---

## 3. Handoffs with Teammates

- **Used by P5 (`client_main.c`, `syncer.c`):** CLI `download` calls `cache_read_file`; `offline_queue.c` calls `cache_get_base_version` before staging edits; `syncer.c` calls `cache_put_local` after upload/conflict sync.
- **Signals P5:** When `state_ping_thread` transitions `OFFLINE -> ONLINE`, signal `ctx->sync_cond` so `syncer.c` wakes up immediately.
- **Talks to P2 & P3:** Sends `OP_PING`, `OP_GET_VERSION`, `OP_DOWNLOAD_FILE` (P2), and maintains `OP_WATCH_EVENTS` socket (P3).
- **Read by P7 (`ui_http.c`):** Exposes `is_online` and `cached_files` table to Dashboard `/local/status` & `/local/files`.

---

## 4. Day 1–5 Checklist

- **Day 1 AM:** Co-design `aegis_client_internal.h` with P5 & P7 during header freeze.
- **Day 1 PM:** Implement `cache.c` (`local.db` `cached_files` + `cache/<file_id>` atomic store + SHA-256 verify) + `test_cache.c`.
- **Day 2:** Link `libaegis_common.a`; implement `state.c` (`OP_PING` 3–5s probe + `OP_WATCH_EVENTS` listener + 5s `OP_GET_VERSION` poll fallback).
- **Day 3 (Gate 1):** Verify Scenario 1 (warm cache vs cold server download timing) & Scenario 2 (300s real disconnect -> `OFFLINE` -> cached file still readable with `STALE_UNVERIFIED`).
- **Day 4 (Gate 2):** Verify live `OP_EVENT_PUSH` invalidation when Client A uploads & Client B re-downloads updated `v2`.
- **Day 5:** ASan/Valgrind leak check on `cache.c` & `state.c`; complete **Slides 8–9**; rehearse.

---

## 5. Presentation Slides Owned (Slides 8–9)

- **Slide 8 — Venus Whole-File Caching:** `cache/` + `local.db` architecture and real cold server download vs. warm local cache benchmark.
- **Slide 9 — Real Connectivity State Machine:** `OP_PING` timeout (`ONLINE`/`OFFLINE`), `OP_WATCH_EVENTS` invalidation vs. 5s polling fallback, and `STALE_UNVERIFIED` labeling.
