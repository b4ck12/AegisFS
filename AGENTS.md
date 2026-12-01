# AGENTS.md — AegisFS Coding Agent Instructions

## Mandatory Standard

Before implementing, modifying, debugging, refactoring, testing, or reviewing any source code in this repository, you **MUST** read and apply [`.agents/skills/aegisfs-code-standard/SKILL.md`](.agents/skills/aegisfs-code-standard/SKILL.md).

`SKILL.md` is the **single source of truth** for AegisFS engineering standards. Do not duplicate or diverge from it.

## Confirmed Repository Baseline

- **Stack:** Pure **C11** (`-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -pthread -Iinclude`), POSIX Threads (`pthreads`), BSD/POSIX TCP sockets, custom 32-byte big-endian binary RPC, `Makefile`, and Docker / Docker Compose. Zero external C runtime dependencies.
- **Specifications:** Follow [`docs/03-architecture.md`](docs/03-architecture.md), [`docs/05-rules.md`](docs/05-rules.md), [`docs/07-protocol-and-contracts.md`](docs/07-protocol-and-contracts.md), and role ownership in [`docs/06-tasks.md`](docs/06-tasks.md).
- **Current Stage:** Engineering docs and specs are committed; C source modules, `Makefile`, Docker files, and tests are planned across 7 parallel owners. Do not invent unconfirmed stacks or out-of-scope features (Raft multi-master, FUSE, TLS/Kerberos, `.so` plugins, erasure coding).

## Non-Negotiable Rules

1. **Simple, Explicit, Complete, Consistent:** Write the simplest correct, complete, human-readable C11 code. Never ship hardcoded fake data, production mocks, stub handlers, or unresolved `TODO`s for required behavior.
2. **Minimal Files, Abstractions & Dependencies:** Follow the file layout in `docs/03-architecture.md`. Do not add files, wrapper layers, speculative abstractions, or third-party libraries without clear technical necessity.
3. **Respect Frozen Contracts & Ownership:** Never modify shared headers (`include/*.h`), binary wire structs/opcodes, or another engineer's owned files unilaterally. Post-freeze contract edits require team agreement and a `[CONTRACT]` PR.
4. **C11 Safety, Concurrency & Integrity:**
   - Compile with zero warnings under `-Werror` and zero leaks/UB under ASan/UBSan or Valgrind.
   - Release all heap memory, FDs, and locks on every error path (single `cleanup:` goto pattern).
   - Never hold a mutex across network or disk blocking I/O. Follow Master lock order: `namespace_lock` -> `node_table_lock` -> `lease_lock` -> `heal_queue_lock`.
   - Enforce CRC32 checks, monotonic chunk versions, and quorum/atomic persistence (`tmp -> fsync -> rename`) per milestone.
5. **Honest Verification & Git Hygiene:** Never claim a build or test passed without running it. Never push directly to `main`, force push, revert teammates' work, refactor unrelated code, or commit secrets or build artifacts.
