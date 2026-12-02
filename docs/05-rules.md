# 05 — Team Rules & C11 Engineering Standards

To ship **AegisFS 2.0** across **7 parallel engineers in 5 days** using **C11, POSIX Threads, Binary TCP Sockets, SQLite3, and OpenSSL**, every member MUST obey these rules.

---

## 1. Day-1 Header Freeze & Parallelism Rule

1. **Day 1 Morning Header Freeze (08:00–10:00):**
   - All 7 members review and merge `include/aegis_types.h`, `include/aegis_proto.h`, `include/aegis_common.h`, `include/aegis_coord_internal.h`, and `include/aegis_client_internal.h`.
   - Once frozen, **nobody modifies RPC opcodes, struct fields, or function signatures unilaterally**.
2. **Contract Change Protocol:**
   - Any post-freeze header change requires team notice, approval from affected owners, and a dedicated `[CONTRACT]` PR updating all callers.
3. **Mock-First Unblocking:**
   - Never wait idle for another person's daemon. Write unit tests against the frozen C headers, temporary SQLite files, and loopback sockets until integration milestones.

---

## 2. Git & Branching Workflow

1. **`main` is Protected:** Direct pushes to `main` are forbidden. Every change merges via Pull Request (PR).
2. **Branch Naming:**
   - `feat/p<1-7>-<short-topic>` (e.g., `feat/p4-client-cache`, `feat/p6-repair-worker`)
   - `fix/p<1-7>-<issue>` / `docs/<topic>`
3. **Commit Message Convention (Conventional Commits):**
   - `feat(client): persist offline pending_ops in sqlite3 across restarts`
   - `fix(coord): enforce base_version check inside BEGIN IMMEDIATE tx`
   - `test(e2e): verify 300s docker network disconnect and conflict sync`
4. **PR Gate (Fast 5-Day SLA):**
   - Requires **1 peer approval** + clean **`make all && make test-unit`** (review within 2 hours so teammates aren't blocked).
5. **Strict File Ownership:**
   - Edit only files assigned to your role ([03-architecture.md](./03-architecture.md) & [06-tasks.md](./06-tasks.md)).

---

## 3. C11 Coding, Memory, SQLite & Concurrency Standards

### 3.1 Mandatory Compiler & Sanitizer Flags
```makefile
CFLAGS  = -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -pthread -Iinclude
LDFLAGS = -lsqlite3 -lssl -lcrypto -lpthread
ASAN    = -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
```

### 3.2 Memory, Resource & String Safety
- **Zero Leaks / Zero UB:** Every `malloc`/`calloc`, `FILE *`, socket FD, and `sqlite3_stmt *` MUST be released on all exit paths using a single `cleanup:` goto pattern.
- **Safe Strings:** Ban `strcpy`, `strcat`, `sprintf`, `gets`. Always use `snprintf` and bounds-checked copies with explicit NUL termination (`AEGIS_MAX_PATH`, `AEGIS_MAX_NAME`).
- **Zero Padding Garbage:** Call `memset(&hdr, 0, sizeof(hdr))` and `memset(&req, 0, sizeof(req))` before populating structs so uninitialized stack padding never breaks CRC32 or SHA-256.

### 3.3 SQLite3 C API (`libsqlite3`) Safety
- Open every DB with `sqlite3_open_v2(...)` + `PRAGMA journal_mode=WAL; PRAGMA busy_timeout=5000;`.
- Always use parameterized prepared statements (`sqlite3_prepare_v2` + `sqlite3_bind_*` + `sqlite3_finalize`)—never format user strings into SQL!
- Wrap metadata version checks, `operation_id` deduplication, and replica commits inside `BEGIN IMMEDIATE` ... `COMMIT` (rolling back explicitly on any error).

### 3.4 Concurrency & Network Safety
- **Lock Order (Coordinator):** If acquiring multiple mutexes, ALWAYS lock in order:
  1. `db_mutex` (or SQLite `BEGIN IMMEDIATE`)
  2. `node_table_mutex`
  3. `callback_hub_mutex`
- **No Blocking I/O Under Mutexes:** Copy node addresses or subscriber FDs to a stack array, unlock mutex, then perform TCP `send`/`recv` or `fsync()`.
- **Socket Timeouts & `SIGPIPE`:** Call `signal(SIGPIPE, SIG_IGN)` at startup; set `SO_RCVTIMEO` and `SO_SNDTIMEO` (`2000–5000 ms`) on RPC sockets; loop on `EINTR` / short reads/writes.
- **Path Traversal Guard:** Storage Nodes MUST store objects strictly as `objects/<file_id>_v<version>.dat` validated by UUID/digit checks—never concatenate user-supplied filenames into OS paths.

### 3.5 Offline & Honesty Rules
- **No Fake Offline Button:** `ONLINE`/`OFFLINE` MUST come strictly from real `OP_PING` network timeouts.
- **Delete-After-Commit:** Never remove `pending/<op_id>` until Coordinator returns `OP_STATUS_COMMITTED`, `OP_STATUS_DEDUP`, or `OP_STATUS_CONFLICT`.

---

## 4. Testing & Presentation Gates

- **Unit + ASan Gate:** Every role owns a C unit test binary under `tests/unit/` passing cleanly under `make asan && make test-unit`.
- **Docker 6-Scenario Gate:** `make test-e2e` verifies 2-client sharing, real 300s `docker network disconnect`, concurrent conflict copy, `docker kill storage-2` self-healing, and Coordinator restart persistence.
- **Presentation Gate:** 16 slides total (~2 min per person across all 7 roles), real terminal logs/screenshots + 1080p backup demo video.
