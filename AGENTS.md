# AGENTS.md — AegisFS 2.0 Coding Agent Instructions

## Mandatory Standard

Before implementing, modifying, debugging, refactoring, testing, or reviewing any source code in this repository, you **MUST** read and apply [`.agents/skills/aegisfs-code-standard/SKILL.md`](.agents/skills/aegisfs-code-standard/SKILL.md).

`SKILL.md` is the **single source of truth** for AegisFS 2.0 engineering standards. Do not duplicate or diverge from it.

## Confirmed Repository Baseline (AegisFS 2.0 — C11)

- **Stack:** **C (C11)**, **POSIX Threads (`pthreads`)**, **TCP Binary RPC** (`include/aegis_proto.h`), **SQLite3 (`libsqlite3`)** in WAL mode (`coordinator.db` & `local.db`), **OpenSSL (`libssl`, `libcrypto`)** for SHA-256 & TLS, **HTML/JS** localhost Web Dashboard (`src/ui/`), **Makefile**, **Docker Compose**, and **AWS EC2**.
- **Specifications:** Follow [`docs/03-architecture.md`](docs/03-architecture.md), [`docs/05-rules.md`](docs/05-rules.md), [`docs/07-protocol-and-contracts.md`](docs/07-protocol-and-contracts.md), [`docs/08-dev-setup-and-testing.md`](docs/08-dev-setup-and-testing.md), and 7-person parallel ownership in [`docs/06-tasks.md`](docs/06-tasks.md).
- **Domain Model:** AFS-inspired distributed filesystem (Venus Client Agent + Vice Coordinator + 3 Storage Nodes with whole-file `RF=2` replication) plus Coda-style 300-second offline operation and reconnect synchronization.
- **Out-of-Scope (Do NOT Implement):** Multi-Coordinator Raft/Paxos consensus, FUSE/OpenAFS kernel mount, Kubernetes, MapReduce compute framework, or automatic text diff/merge on conflicts.
- **Implemented Modules:**
  - Person 1 (`libaegis_common.a`): `include/aegis_{types,proto,common}.h`, `src/common/*.c`, `tests/unit/test_common.c`.
  - Person 2 (Coordinator Core, Day 1-2): `include/aegis_coord_internal.h` (shared P2/P3/P6 contract and wire byte-order helpers), `src/coordinator/{coord_db,coord_service,coord_main}.c`, `tests/unit/test_coord_db.c`.

## Non-Negotiable Rules

1. **Simple, Explicit, Complete, Consistent:** Write clear, idiomatic, complete C11 code. Never ship hardcoded fake data, fake UI "toggle offline" buttons, stub RPC handlers, or unresolved `TODO`s for required behavior.
2. **Minimal Files, Abstractions & Dependencies:** Follow the repository layout in `docs/03-architecture.md`. Do not add speculative abstractions, extra daemons, or unapproved third-party libraries.
3. **Respect Frozen Contracts & Ownership:** Never modify `include/aegis_*.h` or another engineer's owned files unilaterally. Post-freeze header edits require team approval and a `[CONTRACT]` PR.
4. **C11 Safety, Concurrency & Data Integrity:**
   - Compile cleanly with `-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic` and verify zero leaks/races under ASan/Valgrind.
   - Check every return value explicitly, release memory/FDs/`sqlite3_stmt` via `cleanup:` goto paths, set bounded socket timeouts (`SO_RCVTIMEO`/`SO_SNDTIMEO`), ignore `SIGPIPE`, and zero-initialize structs (`memset`).
   - Run metadata version checks, `operation_id` deduplication, and replica commits inside atomic SQLite `BEGIN IMMEDIATE` transactions; store Storage objects strictly as `<file_id>_v<version>.dat` via `tmp -> fsync -> SHA-256 verify -> rename`.
   - Never delete `pending/` queue items before Coordinator confirms commit/conflict, and preserve conflicting edits as `<stem>.conflict-<client>-<ts>.<ext>`.
5. **Honest Verification & Git Hygiene:** Never claim tests or chaos scenarios passed without running them. Never push directly to `main`, force push, revert teammates' work, refactor unrelated code, or commit secrets/TLS private keys/build artifacts.
