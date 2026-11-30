# 05 — Team Rules & Professional Engineering Standards

To ship a bug-free, multi-node C distributed system with 7 engineers in **5 days**, every member MUST follow these rules without exception.

---

## 1. Contract Freeze & Parallelism Rule

1. **Day 1 Morning Header Freeze (08:00–10:00):**
   - All 7 members review and lock `include/aegis_types.h`, `include/aegis_proto.h`, `include/aegis_net.h`, `include/aegis_log.h`, `include/aegis_threadpool.h`, and `include/aegis_client.h`.
   - Once frozen, **nobody changes a struct field, opcode value, or function signature unilaterally**.
2. **Header Change Protocol:**
   - Any post-freeze change requires posting in the team channel, getting explicit ACK from affected owners, and merging a dedicated PR tagged `[CONTRACT]`.
3. **Mock-First Unblocking:**
   - Never wait idle for another person's daemon. Write unit tests against the frozen header API or a lightweight localhost mock socket until Milestone 1 integration.

---

## 2. Git & Branching Workflow

1. **`main` is Protected:** Direct pushes to `main` are forbidden. Every change enters via Pull Request (PR).
2. **Branch Naming:**
   - `feat/p<1-7>-<short-topic>` (e.g., `feat/p3-chunk-storage`, `feat/p5-self-healer`)
   - `fix/p<1-7>-<issue>`
   - `docs/<topic>`
3. **Commit Message Convention (Conventional Commits):**
   - `feat(chunk): implement atomic temp-write and crc32 sidecar`
   - `fix(master): prevent double-free on lease expiration`
   - `test(mr): add wordcount 4-worker speedup benchmark`
4. **PR Review Rule (Fast 5-Day SLA):**
   - Every PR requires **1 peer approval** + **clean `make all && make test-unit`**.
   - Reviewers must review PRs within **2 hours** so no teammate is blocked.
5. **Strict File Ownership:**
   - Only edit files you own (see [03-architecture.md](./03-architecture.md) and [06-tasks.md](./06-tasks.md)). If you need a helper in another module, ask its owner or open a clean issue/PR tagged to them.

---

## 3. C11 Coding & Safety Standards

### 3.1 Compiler Flags (Mandatory)
All targets in `Makefile` MUST compile cleanly with:
```makefile
CFLAGS = -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -pthread -Iinclude
```
Debug / CI builds add:
```makefile
ASAN_FLAGS = -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
```

### 3.2 Memory & Resource Ownership
- **Zero Leaks & Zero UB:** Every `malloc`/`calloc` must have a clearly documented owner responsible for `free`. Run `valgrind --leak-check=full` or `-fsanitize=address` before marking any task done.
- **File Descriptors & Locks:** Always close sockets/files on *all* error paths (use a single `cleanup:` goto pattern in C functions holding multiple resources).
- **Safe Strings & Buffers:** Ban `strcpy`, `strcat`, `sprintf`, `gets`. Always use `snprintf`, `strncpy` (with explicit null-termination), and bounds-checked lengths (`AEGIS_MAX_PATH`).

### 3.3 Concurrency & Deadlock Prevention
- **Lock Ordering Hierarchy (Master):** If acquiring multiple mutexes, ALWAYS lock in strict order:
  1. `namespace_lock`
  2. `node_table_lock`
  3. `lease_lock`
  4. `heal_queue_lock`
  *(Never acquire an earlier lock while holding a later one.)*
- **No Blocking I/O Under Locks:** Copy metadata needed into a local stack struct, release the mutex, and *then* perform network `send`/`recv` or disk `fsync`.
- **Thread-Safe Logging:** Always use `AEGIS_LOG_INFO(...)` / `AEGIS_LOG_ERR(...)` from `aegis_log.h`; never call raw `printf` from worker threads during daemon runs.

### 3.4 Network & Endianness
- All multi-byte integers in `aegis_proto_hdr_t` and fixed binary RPC payloads MUST be serialized in **network byte order** (`htonl`/`ntohl`, or explicit `uint64` big-endian helpers in `codec.c`).
- Every socket MUST apply `SO_RCVTIMEO` and `SO_SNDTIMEO` (`5000 ms` default). Never perform raw `recv()` without checking `0` (EOF) and `EAGAIN`/`EINTR`.

### 3.5 Naming Conventions
- Types: `snake_case_t` (e.g., `aegis_chunk_meta_t`)
- Functions: `<module>_<verb>_<noun>` (e.g., `ns_create_file`, `chunk_write_block`, `heal_enqueue_chunk`)
- Macros / Constants / Enums: `UPPER_SNAKE_CASE` prefixed with `AEGIS_` or `OP_` or `ERR_`

---

## 4. Testing & Quality Gates

| Gate | Requirement | When Run |
| :--- | :--- | :--- |
| **L1 — Unit Test** | Each member maintains `tests/unit/test_<module>.c` covering happy path + error paths (timeout, corrupt CRC, lock conflict). | Before every PR |
| **L2 — Memory Check** | Unit tests pass under `-fsanitize=address,undefined` with zero leaks/warnings. | Before Milestone merges |
| **L3 — Docker E2E** | `make test-e2e` spins up 1 Master + 4 Chunk/MR nodes, executes `put`/`get`, kills a node, verifies `RF=3` recovery, corrupts a block, verifies bit-rot healing, and runs MapReduce `wordcount`. | Day 3 PM, Day 4 PM, Day 5 AM |

---

## 5. Communication & Sync Cadence (5-Day Sprint)

- **Daily Standup (15 mins at 09:00):** Each person answers: *(1) Merged yesterday, (2) Doing today, (3) Any blocker/interface mismatch.*
- **Daily Integration Check (15 mins at 20:00):** Pull latest `main`, run full build + Docker smoke test together.
- **No Silent Blockers:** If stuck for > 45 minutes on a cross-module bug, pair-debug immediately with the adjacent module owner.

---

## 6. Presentation & Slide Rules (7 Equal Speakers)

- **Target Duration:** 15–17 minutes total (~2 minutes per speaker + 2 minutes live/recorded demo).
- **Equal Slide Allocation:** Each member owns **2–3 slides** covering *their* implemented subsystem + **1 concrete code/architecture diagram + 1 real test/benchmark result** from their module.
- **Visual Standard:** Use consistent dark/clean technical theme, large readable fonts (>= 18pt), sequence/architecture diagrams instead of walls of text, and **real terminal screenshots / metrics** (no fake numbers).
- **Backup Video Rule:** By Day 5 16:00, Person 7 records a clean 1080p screencast of the full failover + MapReduce demo as a fallback in case projector Wi-Fi/Docker hiccups during grading.
