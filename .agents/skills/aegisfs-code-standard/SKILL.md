---
name: aegisfs-code-standard
description: Apply the shared AegisFS engineering standards when implementing, modifying, debugging, refactoring, testing, or reviewing code. Enforce readable, explicit, concise, complete, and consistent implementations with minimal necessary files, abstractions, and dependencies.
---

# AegisFS Shared Engineering Standards

> **Rule Key:** **MUST / MUST NOT** denote mandatory rules. **Prefer / Should** denote strong recommendations.

## 1. Repository Context & Scope

- **Confirmed Stack:** Pure **C11**, POSIX Threads (`pthreads`), BSD/POSIX TCP sockets, custom 32-byte big-endian binary RPC (`AEGIS_MAGIC = 0x41454753`), `Makefile`, Docker / Docker Compose, and POSIX shell scripts. Zero external C runtime dependencies.
- **Authoritative Specs:** `docs/03-architecture.md` (topology, file ownership, core structs), `docs/05-rules.md` (team rules, compiler flags, lock hierarchy), `docs/07-protocol-and-contracts.md` (wire payloads), `docs/08-dev-setup-and-testing.md` (build, env vars, chaos tests).
- **Project State:**
  - *Implemented:* Engineering documentation (`README.md`, `TODO.md`, `docs/01`–`09`, `docs/tasks/person-1..7`).
  - *In-Scope Milestones:* `include/*.h`, `libaegis_common.a`, `aegis-master`, `aegis-chunk`, `aegis-mr-master`, `aegis-mr-worker`, `aegis-cli`/`client_sdk.c`, `Makefile`, Docker/cloud scripts, unit and E2E tests.
  - *Out-of-Scope Roadmap (MUST NOT implement unless explicitly requested):* Multi-Master Raft/Paxos HA, FUSE mount, TLS/Kerberos, dynamic `.so` MapReduce plugins, erasure coding.
- You **MUST NOT** assume planned code already exists, switch technology stacks, or introduce unconfirmed frameworks/languages.

## 2. Core Philosophy & Decision Priority

**Simple. Explicit. Complete. Consistent.**

Resolve trade-offs in this strict order:
1. Correctness and data integrity.
2. Functional completeness within requested scope.
3. Readability and explicitness.
4. Consistency with existing AegisFS code and specs.
5. Maintainability and testability.
6. Minimal necessary complexity.
7. Performance where measured and justified.

Prefer the simplest **correct and complete** implementation over the shortest. Apply KISS, YAGNI, and practical DRY pragmatically—never drop error handling, validation, concurrency safety, or edge cases to save lines, and never build unrequested features.

## 3. Readability, Naming & Comments

Every function MUST be readable, modifiable, and explainable by any teammate without asking the author.

- **Naming Conventions (C11, aligned with `docs/05-rules.md`):**
  - Types: `snake_case_t` (`aegis_chunk_meta_t`, `aegis_node_state_t`).
  - Functions: `<module>_<verb>_<noun>` (`ns_create_file`, `chunk_verify_crc32`, `alloc_pick_nodes`, `health_mark_node_dead`, `heal_enqueue_chunk`).
  - Variables & booleans: descriptive nouns and condition predicates (`replica_count`, `last_heartbeat_ms`, `is_healthy`, `has_quorum`, `can_repair`).
  - Constants/macros/enums: `UPPER_SNAKE_CASE` prefixed with `AEGIS_`, `OP_`, `ERR_`, `NODE_`, or `MR_`.
- **MUST NOT** use vague identifiers (`data1`, `temp2`, `obj`, `process()`, `check()`, `handle_stuff()`), cryptic abbreviations, magic numbers/strings for business rules, clever one-liners, nested ternaries, unnecessary macros, or hidden side effects.
- **Control Flow:** Prefer linear flow with guard clauses/early returns and explicit loops. Keep each function cohesive; do not split functions mechanically to chase arbitrary line limits.
- **Language & Comments:** Write all identifiers, comments, technical docs, and commit messages in clear English. Comments MUST explain **WHY** (invariants, lock order, recovery assumptions, protocol trade-offs), never narrate **WHAT**. Do not add decorative banners, line-by-line narration, or unresolved `TODO`/`FIXME` markers for required behavior.

```c
/* Avoid */
// Check if node is alive.
if (n->st == 0) return 1;

/* Prefer */
/* SUSPECT nodes stay readable for existing chunks but are excluded from new allocations. */
if (node->state == NODE_ALIVE) {
    return true;
}
```

## 4. Minimal Files, Abstractions & Dependencies

**Minimize files without destroying cohesion or component boundaries.**

- Follow the canonical file map in `docs/03-architecture.md`. **MUST NOT** create a new file when logic fits coherently in an existing owned file.
- Create a new file only for a clear technical reason: independent responsibility, component boundary, real reuse, test isolation, or build requirement.
- **MUST NOT** introduce: empty folders, placeholder files, pass-through wrappers, speculative abstractions, duplicate structs without distinct purpose, generic `utils/`/`helpers/` dumping grounds, unrequested architectural patterns (Clean Architecture, DDD, CQRS, microservices), redundant README clones, or temporary/build artifacts in Git.
- Keep real subsystem boundaries intact (`common`, `master`, `chunk`, `mr`, `client`); never merge independent daemons to shrink file count.
- **Abstractions & Dependencies:** Prefer concrete C implementations until abstraction brings measurable value. Extract shared logic only for shared domain responsibility. **MUST NOT** add external C libraries (e.g., `cJSON`, `libcurl`) or upgrade dependencies outside scope; if a dependency is ever genuinely required, justify its benefit and maintenance cost first and never replace core AegisFS distributed storage logic with a library.

## 5. Functional Completeness & Error Handling

Every implementation MUST be real, complete, and executable within scope.

- **MUST NOT:** return hardcoded fake data, use mocks in production paths, report success after an operation fails, leave empty/stub RPC handlers or CLI commands, disable `-Werror`/assertions/tests to hide failures, or implement unrelated changes. (Mocks and fixtures belong strictly in `tests/`.) If a requirement cannot be completed, report exact missing pieces and root cause.
- **Error Handling & Reliability:**
  - Validate all inputs at RPC, CLI, filesystem, and buffer boundaries.
  - Check every return value explicitly; **MUST NOT** silently ignore errors or log-and-continue as if succeeded.
  - Use consistent `aegis_err_t` codes (`ERR_INVALID_ARG`, `ERR_NOT_FOUND`, `ERR_ALREADY_EXISTS`, `ERR_FILE_LOCKED`, `ERR_NO_HEALTHY_NODES`, `ERR_QUORUM_FAILED`, `ERR_CRC_MISMATCH`, `ERR_STALE_VERSION`, `ERR_NET_IO`, `ERR_DISK_IO`) and log context via `AEGIS_LOG_*`.
  - Apply timeouts to all network calls. Retry only bounded, safe/idempotent operations—never infinite retries.
  - Handle partial failures safely; never crash a daemon on a single bad request or use `abort()`/`assert()` as runtime control flow.
  - Release every allocation, FD, and lock on all exit paths using a single `cleanup:` goto pattern:

```c
int chunk_write_file(const char *tmp_path, const void *buf, size_t len) {
    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return ERR_DISK_IO;

    int rc = AEGIS_OK;
    if (write_all(fd, buf, len) != AEGIS_OK || fsync(fd) != 0) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }
cleanup:
    if (close(fd) != 0 && rc == AEGIS_OK) rc = ERR_DISK_IO;
    if (rc != AEGIS_OK) unlink(tmp_path);
    return rc;
}
```

## 6. C11, Concurrency, Networking & Docker Conventions

- **Compiler & Memory Safety:**
  - MUST compile cleanly with: `gcc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -pthread -Iinclude`.
  - Verify zero leaks/UB with `-fsanitize=address,undefined -g -O1 -fno-omit-frame-pointer` (`make asan`) or `valgrind --leak-check=full`.
  - Document ownership for every `malloc`/`calloc`. **MUST NOT** use `strcpy`, `strcat`, `sprintf`, or `gets`; use `snprintf` and bounds-checked copies with explicit NUL termination (`AEGIS_MAX_PATH`, `AEGIS_MAX_HOST`).
  - Zero-initialize wire/on-disk structs with `memset(&s, 0, sizeof(s))` before populating fields so padding bytes never corrupt CRC32 values.
- **Concurrency (`pthreads`):**
  - **Master Lock Order (MUST obey):** `1. namespace_lock` -> `2. node_table_lock` -> `3. lease_lock` -> `4. heal_queue_lock`. Never acquire an earlier lock while holding a later one.
  - **MUST NOT** hold mutexes or WAL locks across network I/O or slow disk `fsync`—copy metadata to local stack variables, unlock, then perform I/O.
  - Use `AEGIS_LOG_INFO`/`WARN`/`ERR` from `aegis_log.h`; never call raw `printf` from daemon worker threads. Drain thread pools and `pthread_join()` cleanly on `SIGINT`/`SIGTERM`.
- **Binary TCP Networking:**
  - Convert all multi-byte header/struct fields to big-endian network byte order in `codec.c` (`htonl`/`ntohl`, `aegis_htonll`/`aegis_ntohll`). Validate `AEGIS_MAGIC`, `version`, `header_crc32`, `payload_len <= max_payload`, and `payload_crc32`.
  - Set `SO_RCVTIMEO` and `SO_SNDTIMEO` (`5000 ms` default), `SO_REUSEADDR` before `bind()`, and ignore `SIGPIPE` (`signal(SIGPIPE, SIG_IGN)` or `MSG_NOSIGNAL`).
  - Loop over short reads/writes and `EINTR` via `net_send_all`/`net_recv_all`; explicitly handle `0` (EOF) and `EAGAIN`/`ETIMEDOUT`.
- **Docker & Deployment:**
  - Keep `Dockerfile` (multi-stage minimal Linux) and `docker-compose.yml` concise and driven by 12-factor env vars (`AEGIS_MASTER_HOST`, `AEGIS_MASTER_PORT`, `AEGIS_DATA_DIR`, `AEGIS_CHUNK_SIZE`, `AEGIS_RF`, etc.).
  - Give every ChunkServer its own isolated persistent volume, meaningful health checks, and zero hardcoded credentials.

## 7. AegisFS Domain Invariants

Apply each invariant according to the active milestone; do not assume unimplemented milestones exist.

- **Domain Vocabulary (use consistently):** `Master`, `ChunkServer`, `File`, `Chunk`, `Replica`, `Metadata`, `WAL`, `Checkpoint`, `Lease`, `Quorum`, `Heartbeat`, `CRC32`, `Replication Factor (RF)`, `Allocator`, `Self-Healing`, `Scrubber`, `Quarantine`, `MapReduce`.
- **Component Boundaries:**
  - `Master`: namespace, metadata, WAL/checkpoint persistence, placement allocator, leases, node health, healing orders (never proxies bulk chunk bytes).
  - `ChunkServer`: atomic `.blk` + `.meta` persistence, chunk streaming, version guards, heartbeat/P2P replication/scrubber agents.
  - `MapReduce`: locality-aware scheduling (`mr_master`), co-located Map/Shuffle/Reduce (`mr_worker`), built-in jobs (`mr_jobs`).
  - `Client CLI / SDK`: user interface and C SDK calling real RPCs.
  - `Docker/Deploy`: container orchestration only, never replacing storage logic.
- **Upload, Download & Consistency:**
  - Single source of truth for defaults in `include/aegis_types.h` (`AEGIS_DEFAULT_CHUNK = 1048576` / 1 MiB via `AEGIS_CHUNK_SIZE`; `AEGIS_DEFAULT_RF = 3` via `AEGIS_RF`; `AEGIS_WRITE_QUORUM = 2`).
  - Preserve chunk ordering, enforce per-file write leases (`ERR_FILE_LOCKED`), bump monotonic chunk `version` on mutations, and place replicas on distinct ChunkServers.
  - Commit a chunk to Master (`OP_COMMIT_CHUNK` + WAL `fsync`) only after quorum `W >= 2` replicas confirm atomic `tmp -> fsync -> rename` write + CRC32 verification.
  - Reads assemble chunks in order, verify version and CRC32, fail over to healthy replicas and notify Master (`OP_REPORT_CORRUPT`) on mismatch, and **MUST NOT** return corrupted or incomplete data as success.
- **Integrity, Heartbeats & Self-Healing:**
  - Use IEEE 802.3 CRC32 (`aegis_crc32.h`) for frames, `.meta` sidecars, WAL records, and scrubbing, and `sha256sum` for E2E whole-file checks. Never roll custom cryptographic primitives or treat checksums as authentication/encryption.
  - Heartbeat cadence `2s`, `SUSPECT` at `4s`, `DEAD` at `6s`. Distinguish node `ALIVE` from replica integrity (`30s` scrubber moves corrupt `.blk` files to `quarantine/` and reports corruption).
  - Rejoining ChunkServers send `OP_FULL_BLOCK_REPORT`; Master sends `OP_DELETE_CHUNK` for stale or deleted chunks.
  - Self-healer prioritizes fewest live replicas (`RF=1` before `RF=2`), deduplicates concurrent repairs for the same chunk, pulls from a verified source to a distinct healthy target, verifies CRC32 before updating metadata, and reports degraded/unavailable state honestly when nodes or valid replicas are missing.
- **System Limitations (Honesty Rules):** Never claim Master high availability, equate Docker containers with separate physical hosts, equate replication with backups, fabricate throughput/recovery numbers, or fake `cluster-status` output.

## 8. Security & Configuration

- **MUST NOT** hardcode secrets, tokens, or passwords, commit sensitive `.env` files, or log credentials or raw user file contents.
- Validate all paths, filenames, chunk IDs, sizes, and frame lengths (`max_payload`). Reject path traversal (`..`, NUL/invalid separators) in namespace and disk path builders.
- Centralize configuration defaults with explicit units (`_ms`, `_s`, `_bytes`) in `include/aegis_types.h` and env-var parsing; never scatter duplicate constants.
- Do not expose unguarded chaos/admin controls; remember plain binary TCP is local/demo-scoped and requires network isolation or transport encryption on public networks.

## 9. Testing & Verification

- Test observable behavior (happy path, failure paths, edge cases, and regression tests for bug fixes) with descriptive test names (`test_write_quorum_partial_failure`).
- Prefer deterministic tests (simulated clocks/barriers) over arbitrary `sleep` calls in unit tests; avoid redundant test boilerplate.
- Milestone-relevant distributed test scenarios:
  - Put/get byte-for-byte integrity (`sha256sum`), multi-chunk files, exact and non-multiple chunk boundary sizes.
  - Storage node crash/offline (`ALIVE -> SUSPECT -> DEAD`), corrupted `.blk` / CRC32 mismatch, stale version rejection, write lease conflict.
  - Quorum `W=2/3` partial failure pass vs `1/3` `ERR_QUORUM_FAILED`, insufficient healthy nodes, zero valid replicas.
  - Self-healing priority, deduplication, success and failure handling; concurrent operations under race/sanitizer checks; MapReduce locality and mid-job worker crash recovery.
- Run actual repo gates as they become available: `make all`, `make asan`, `make test-unit`, `make test-e2e` (and Valgrind). **MUST NOT** claim tests passed without running them or weaken assertions to pass.

## 10. Standard Agent Workflow, Team Git Rules & Definition of Done

### Workflow
- **Before Coding:** (1) Read `AGENTS.md` and this skill. (2) Clarify requirements and acceptance criteria. (3) Read relevant specs/code and confirm owned files. (4) Reuse existing helpers (`libaegis_common`). (5) Identify affected contracts/boundaries. (6) Choose the simplest complete design.
- **While Coding:** Edit only task-scoped owned files; preserve conventions, frozen headers, and API compatibility; write real logic with full error handling; do not refactor or reformat unrelated code.
- **After Coding:** Review full `git diff`; remove dead code/unused includes you introduced; verify every new file or abstraction is justified; run build/sanitizer/tests; report exact changes, verification results, and any remaining limits.

### Team Git Rules (7 Parallel Engineers)
- Check `git status` and current branch before editing. Keep each commit and PR focused on one goal—never mix features, unrelated refactors, and repo-wide formatting.
- **MUST NOT** push directly to `main`, force push, rewrite shared branch history, or overwrite/revert teammates' changes.
- Respect file ownership (`docs/06-tasks.md`). Shared header/protocol changes require team notice, affected-owner approval, and a `[CONTRACT]` PR updating all consumers.
- Branch naming: `feat/p<1-7>-<short-topic>`, `fix/p<1-7>-<issue>`, `docs/<topic>`, `chore/<topic>`.
- Commit messages (Conventional Commits): `feat(chunk): implement atomic write and crc32 sidecar`, `fix(master): release lease on commit failure`, `test(mr): add wordcount locality test`, `chore: add shared AegisFS engineering standards`.

### Definition of Done
A task is done only when: requested behavior is completely implemented with no fake/stub code; code is readable, explicit, and follows C11/domain conventions; boundaries, ownership, and minimal-file/dependency rules are respected; error paths, memory/FD safety, concurrency, security, and integrity are handled; applicable builds/checks were actually run; and existing behavior is unbroken.

**Final Litmus Test:** *Can another teammate understand, explain, modify, and debug this code without asking the original author?* If not, simplify and clarify it before finishing.
