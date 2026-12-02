---
name: aegisfs-code-standard
description: Apply the shared AegisFS 2.0 engineering standards when implementing, modifying, debugging, refactoring, testing, or reviewing C11 code. Enforce readable, explicit, concise, complete, and consistent C11/TCP-RPC/SQLite3/Web implementations with minimal necessary files, abstractions, and dependencies.
---

# AegisFS 2.0 Shared Engineering Standards (C11)

> **Rule Key:** **MUST / MUST NOT** denote mandatory rules. **Prefer / Should** denote strong recommendations.

## 1. Repository Context & Scope

- **Confirmed Stack:** **C (C11)**, **POSIX Threads (`pthreads`)**, **BSD/POSIX TCP Binary RPC** (`include/aegis_proto.h`, 32-byte big-endian header `AEGIS_MAGIC = 0x41454753`), **SQLite3 (`libsqlite3`)** in WAL mode, **OpenSSL (`libssl`, `libcrypto`)** for EVP SHA-256 & optional TLS, **HTML/JS** localhost Web Dashboard served by C HTTP (`src/ui/ui_http.c`, `src/coordinator/api_status.c`), `Makefile`, **Docker Compose**, and **AWS EC2**.
- **Authoritative Specs:** `docs/03-architecture.md` (topology, file ownership, SQLite schemas, disk layout), `docs/05-rules.md` (team rules, C11/SQLite/lock standards), `docs/07-protocol-and-contracts.md` (binary RPC opcodes & structs), `docs/08-dev-setup-and-testing.md` (build, env vars, 6 verification scenarios).
- **Project State:**
  - *Implemented:* Engineering & project planning docs (`README.md`, `TODO.md`, `AegisFS-2.docx`, `docs/01`–`09`, `docs/tasks/person-1..7`).
  - *In-Scope Milestones:* `include/*.h`, `libaegis_common.a`, `aegis-coordinator` (Vice metadata, conflict engine, AFS `OP_WATCH_EVENTS` callback stream, `/api/*` HTTP/JSON, `RF=2` replication & repair), `aegis-storage` (3 nodes, UUID-keyed disk store, 3s heartbeats), `aegis-client` (Venus `cache/`, `pending/`, `local.db`, real `OP_PING` state, FIFO syncer, CLI + local Web UI), `deploy/` (Docker Compose + AWS EC2 TLS/Security Groups), unit & 6-scenario E2E tests.
  - *Out-of-Scope (MUST NOT implement unless explicitly requested):* Multi-Coordinator Raft/Paxos HA, FUSE/OpenAFS kernel mounts, Kubernetes, MapReduce compute framework, or automatic text diff/merge on conflicts.
- You **MUST NOT** assume planned code already exists, switch languages/stacks, or build out-of-scope components.

## 2. Core Philosophy & Decision Priority

**Simple. Explicit. Complete. Consistent.**

Resolve trade-offs in this strict order:
1. Correctness, crash/offline safety, and data integrity.
2. Functional completeness within the 5-day scope.
3. Readability and explicitness.
4. Consistency with existing AegisFS 2.0 C11 code and header/SQLite contracts.
5. Maintainability and testability.
6. Minimal necessary complexity.
7. Performance where measured and justified.

Prefer the simplest **correct and complete** implementation over clever shortcuts. Never drop error checking, `cleanup:` resource freeing, SQLite transaction boundaries, or SHA-256 verification to save lines.

## 3. Readability, Naming & Comments

Every module and function MUST be readable, modifiable, and explainable by any teammate without asking the author.

- **Naming Conventions (C11, aligned with `docs/05-rules.md`):**
  - Types: `snake_case_t` (`aegis_file_meta_t`, `aegis_op_status_t`).
  - Functions: `<module>_<verb>_<noun>` (`coord_db_commit_upload`, `cache_read_file`, `queue_enqueue_upload`, `repl_write_rf2`, `cb_broadcast_event`).
  - Variables & booleans: descriptive nouns and condition predicates (`base_version`, `operation_id`, `storage_key`, `is_online`, `is_stale`).
  - Constants/macros/enums: `UPPER_SNAKE_CASE` prefixed with `AEGIS_`, `OP_`, `ERR_`, `EVENT_`, or `FILE_`.
- **MUST NOT** use vague identifiers (`data1`, `temp2`, `obj`, `process()`, `handle_stuff()`), raw unchecked `strcpy`/`strcat`/`sprintf`/`gets`, magic numbers for protocol offsets/timeouts, or unresolved `TODO`/`FIXME` markers for required features.
- **Control Flow & Comments:** Prefer linear flow with guard clauses/early returns. Comments MUST explain **WHY** (lock order, SQLite transaction invariants, AFS callback fallback reasoning), never narrate **WHAT**.

```c
/* Avoid */
// Check base version
if (base_ver != cur_ver) return conflict;

/* Prefer */
/* Optimistic base_version mismatch preserves the newer committed version and isolates
   the offline edit as a conflict copy so neither client loses work silently. */
if (req->base_version != current_version) {
    return coord_db_insert_conflict(db, req, sha256, out_res);
}
```

## 4. Minimal Files, Abstractions & Dependencies

**Minimize files without destroying subsystem boundaries.**

- Follow the canonical file map in `docs/03-architecture.md`. **MUST NOT** create new files when logic fits cleanly inside an existing owned file.
- **MUST NOT** introduce empty directories, pass-through wrappers, speculative abstractions, generic `utils/` dumping grounds, unrequested frameworks, or build/data artifacts (`bin/`, `build/`, `*.db`, `cache/`, `pending/`) in Git.
- Keep real daemon boundaries intact (`common`, `coordinator`, `storage`, `client`, `ui`).
- **Dependencies:** Use only standard C11/POSIX, `libsqlite3`, `libssl`/`libcrypto`, and `libuuid` (or `/dev/urandom` UUID v4). **MUST NOT** add external C libraries (e.g., `cJSON`, `libcurl`, `libmicrohttpd`, `protobuf-c`) unless explicitly approved by the team.

## 5. Functional Completeness, Error Handling & Transactions

Every implementation MUST be real, complete, and executable within scope.

- **MUST NOT:** return hardcoded fake data, fake offline toggles in the UI instead of real `OP_PING` timeouts, leave empty/stub RPC handlers, ignore return codes, or disable `-Werror`/ASan/tests. (Mocks belong strictly in `tests/`.)
- **Error Handling & `cleanup:` Pattern:**
  - Check every return value explicitly (`malloc`, `open`, `read`, `write`, `fsync`, `sqlite3_*`, `pthread_*`, `SSL_*`).
  - Always use `snprintf` and explicit NUL termination (`AEGIS_MAX_NAME`, `AEGIS_MAX_HOST`).
  - Zero-initialize structs with `memset(&s, 0, sizeof(s))` before populating fields so padding bytes never corrupt CRC32/SHA-256.
  - Release every heap pointer, FD, `sqlite3_stmt *`, and lock on all exit paths using a single `cleanup:` goto pattern.
- **Atomic SQLite3 & Disk Writes:**
  - Open DBs with `PRAGMA journal_mode=WAL; PRAGMA busy_timeout=5000;` and use parameterized `sqlite3_prepare_v2` + `sqlite3_bind_*` queries only.
  - Perform `operation_id` deduplication, `base_version` check, `files` update, `replicas` insert, and `operations` insert inside a single `BEGIN IMMEDIATE` SQLite transaction (rollback on any failure).
  - Write binary payloads to `tmp/<uuid>.tmp` -> `fsync()` -> verify **SHA-256** -> `rename()` to `objects/<file_id>_v<version>.dat` (or client `cache/<file_id>` / `pending/<op_id>`). Remove temp files on failure.

## 6. C11 Concurrency, TCP Binary RPC & Docker/AWS Conventions

- **Compiler & Sanitizer Gates:**
  - MUST compile cleanly with: `gcc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -pthread -Iinclude`.
  - Verify zero leaks/UB with `make asan` (`-fsanitize=address,undefined -g -O1`) or `valgrind --leak-check=full`.
- **Concurrency (`pthreads`):**
  - **Coordinator Lock Order (MUST obey):** `1. db_mutex` -> `2. node_table_mutex` -> `3. callback_hub_mutex`. Never acquire an earlier lock while holding a later one.
  - **MUST NOT** hold mutexes across TCP `send`/`recv` or slow `fsync()`—copy metadata/FDs to local stack buffers, unlock, then perform I/O.
  - Drain thread pools (`pool_destroy`) and `pthread_join()` cleanly on `SIGINT`/`SIGTERM`.
- **Binary TCP Networking & OpenSSL:**
  - Convert multi-byte header/struct fields to network byte order in `codec.c`. Validate `AEGIS_MAGIC`, `version`, `header_crc32`, `payload_len <= max_len`, and `payload_crc32`.
  - Ignore `SIGPIPE` (`signal(SIGPIPE, SIG_IGN)`), set `SO_REUSEADDR` before `bind()`, set `SO_RCVTIMEO`/`SO_SNDTIMEO` (`2000–5000 ms`), and loop on `EINTR` / short reads/writes.
  - Stream files up to `50 MiB` in `64 KiB` `OP_DATA_CHUNK` slices without buffering the whole file in heap RAM.
- **Docker & AWS Deployment:**
  - Keep `deploy/Dockerfile.*` and `deploy/docker-compose.yml` concise and driven by env vars (`AEGIS_COORD_HOST`, `AEGIS_CLIENT_ID`, `AEGIS_DATA_DIR`, `AEGIS_NODE_ID`, `AEGIS_CLIENT_TOKEN`, `AEGIS_TLS_*`).
  - Give each of the 3 Storage Nodes and 2 Clients isolated persistent volumes.

## 7. AegisFS 2.0 Domain Invariants

- **Domain Vocabulary (use consistently):** `Coordinator (Vice)`, `Client Agent (Venus)`, `Storage Node`, `Whole-File Cache`, `Callback Promise`, `Callback Break (OP_WATCH_EVENTS)`, `Session Semantics`, `ONLINE / OFFLINE`, `PENDING / SYNCED / CONFLICT`, `operation_id`, `base_version`, `RF=2`, `DEGRADED`, `Repair Worker`.
- **AFS & Offline Consistency:**
  - `ONLINE` <-> `OFFLINE` transitions ONLY via real `OP_PING` RPC timeouts (`3–5s` interval, `2000 ms` timeout).
  - Online reads check `cache/` (`VALID` + SHA-256 match); on `EVENT_FILE_UPDATED` push or 5s `OP_GET_VERSION` mismatch, mark cache `INVALIDATED` and re-fetch via RPC.
  - Offline reads serve `cache/` (or latest `pending/` copy) explicitly tagged **`STALE_UNVERIFIED`**; uncached files offline MUST return `ERR_UNAVAILABLE_OFFLINE`.
  - Offline uploads/edits write to `pending/` + SQLite `pending_ops` (`PENDING`) surviving client restarts. Never delete `pending/` data until Coordinator returns `OP_STATUS_COMMITTED`, `OP_STATUS_DEDUP`, or `OP_STATUS_CONFLICT`.
  - Never mutate an `IN_FLIGHT` operation during FIFO reconnect sync.
- **Replication (`RF = 2`) & Self-Healing:**
  - Storage Nodes key disk objects strictly by `<file_id>_v<version>.dat`—never join raw user filenames into OS paths.
  - Uploads commit ONLY after **2 distinct Storage Nodes** persist and confirm matching **SHA-256**.
  - Downloads fail over automatically to the 2nd healthy replica on timeout or SHA-256 mismatch.
  - Storage Nodes heartbeat every `3s`; 3 missed heartbeats (~9–10s) mark node `OFFLINE`. Background repair copies under-replicated (`1 < RF=2`) objects to a healthy 3rd node, verifies SHA-256, and updates `replicas` (or marks `FILE_DEGRADED` if `< 2` online nodes exist).
- **System Limitations (Honesty Rules):** Never claim Coordinator HA/Raft, claim uncached files are readable offline, fake `300s` offline runs with UI toggles, equate single-EC2 multi-container runs with multi-machine fault tolerance, or fabricate latency/throughput/AWS cost numbers.

## 8. Security & Configuration

- **MUST NOT** hardcode tokens, AWS keys, or TLS private keys in source files or commit `.pem`/`.key`/`.env` secrets to Git.
- Reject path traversal (`..`, NUL bytes, control characters) on every logical filename and storage key.
- Centralize env-var parsing and defaults in `src/common/auth_config.c`.
- Restrict AWS EC2 Storage Node ports to Coordinator inside private VPC Security Groups; require OpenSSL TLS + `OP_AUTH_HANDSHAKE` bearer token on public Coordinator endpoints.

## 9. Testing & Verification

- Write deterministic unit tests in `tests/unit/test_*.c` covering happy paths, error paths, and edge cases (`make test-unit` + `make asan`).
- Mandatory verification scenarios (`docs/08-dev-setup-and-testing.md`):
  1. Two clients sharing + SHA-256 integrity + cold server vs warm cache timing.
  2. Real `300s` network disconnect (`docker network disconnect`): offline cached read, persistent `PENDING` queue across restart.
  3. Reconnect FIFO sync + concurrent edit conflict (`v2` kept + `<stem>.conflict-<client>-<ts>.<ext>` created).
  4. Storage node kill (`docker kill storage-2`), failover download from uncached client, and autonomous `RF=2` repair onto `storage-3`.
  5. Duplicate `operation_id` retry idempotency + Coordinator restart durability.
  6. AWS EC2 2-laptop TLS run with recorded RTT, `MB/s`, and cost.
- Report exact observed build/test outputs—never claim a check passed without running it.

## 10. Standard Agent Workflow, Team Git Rules & Definition of Done

### Workflow
- **Before Coding:** (1) Read `AGENTS.md` and this skill. (2) Confirm requirements and acceptance criteria. (3) Read relevant specs/code and verify owned files (`docs/06-tasks.md`). (4) Reuse `libaegis_common.a` and frozen headers. (5) Choose the simplest complete C11 design.
- **While Coding:** Edit only task-scoped owned files; preserve frozen headers and SQLite schemas; handle every error, FD, and memory allocation; do not refactor unrelated code.
- **After Coding:** Review `git diff`; run `make all`, `make asan`, and `make test-unit`; report exact changes, verification results, and remaining gaps.

### Team Git Rules (7 Parallel Engineers)
- Check `git status` and current branch before editing. Keep commits focused on one goal.
- **MUST NOT** push directly to `main`, force push, rewrite shared branch history, or revert teammates' changes.
- Respect module ownership (`docs/06-tasks.md`). Changes to `include/aegis_*.h` require team consensus and a `[CONTRACT]` PR.
- Branch naming: `feat/p<1-7>-<short-topic>`, `fix/p<1-7>-<issue>`, `docs/<topic>`, `chore/<topic>`.
- Commit messages (Conventional Commits): `feat(client): persist pending ops in sqlite3 across restarts`, `fix(coord): enforce base_version inside BEGIN IMMEDIATE tx`, `test(e2e): automate 300s disconnect and conflict sync`.

### Definition of Done
A task is done only when: requested behavior is completely implemented with no fake/stub logic; C11 code compiles cleanly with `-Wall -Wextra -Werror` and passes ASan/unit tests; ownership, header, SQLite transaction, and disk-safety invariants hold; applicable tests were actually run; and existing behavior remains unbroken.

**Final Litmus Test:** *Can another teammate read, compile, debug, and present this C module without asking the original author?* If not, simplify and clarify it before finishing.
