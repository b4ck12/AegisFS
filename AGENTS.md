# AGENTS.md — AegisFS 2.0 Coding Agent Instructions

## Mandatory Standard

Before implementing, modifying, debugging, refactoring, testing, or reviewing any source code in this repository, you **MUST** read and apply [`.agents/skills/aegisfs-code-standard/SKILL.md`](.agents/skills/aegisfs-code-standard/SKILL.md).

`SKILL.md` is the **single source of truth** for AegisFS 2.0 engineering standards. Do not duplicate or diverge from it.

## Confirmed Repository Baseline (AegisFS 2.0)

- **Stack:** **Go (`>= 1.22`)**, **gRPC + Protocol Buffers** (`proto/aegisfs.proto`, `gen/aegisfspb/`), **SQLite** (WAL mode for `coordinator.db` and client `local.db`), **SHA-256** checksums, **HTML/JS (or React)** localhost Web Dashboard, **Makefile**, **Docker Compose**, and **AWS EC2**.
- **Specifications:** Follow [`docs/03-architecture.md`](docs/03-architecture.md), [`docs/05-rules.md`](docs/05-rules.md), [`docs/07-protocol-and-contracts.md`](docs/07-protocol-and-contracts.md), [`docs/08-dev-setup-and-testing.md`](docs/08-dev-setup-and-testing.md), and 7-person parallel ownership in [`docs/06-tasks.md`](docs/06-tasks.md).
- **Domain Model:** AFS-inspired distributed filesystem (Venus Client Agent + Vice Coordinator + 3 Storage Nodes with whole-file `RF=2` replication) plus Coda-style 300-second offline operation and reconnect synchronization.
- **Out-of-Scope (Do NOT Implement):** Multi-Coordinator Raft/Paxos consensus, FUSE kernel mount, Kubernetes, MapReduce compute framework, or automatic text diff/merge on conflicts.

## Non-Negotiable Rules

1. **Simple, Explicit, Complete, Consistent:** Write clear, idiomatic, complete Go code. Never ship hardcoded fake data, fake UI "toggle offline" buttons, stub RPC handlers, or unresolved `TODO`s for required behavior.
2. **Minimal Files, Abstractions & Dependencies:** Follow the repository layout in `docs/03-architecture.md`. Do not add speculative abstractions, extra microservices, or unapproved third-party dependencies.
3. **Respect Frozen Contracts & Ownership:** Never modify `proto/aegisfs.proto`, `gen/aegisfspb/*`, or another engineer's owned files unilaterally. Post-freeze `.proto` edits require team approval and a `[CONTRACT]` PR.
4. **Go Safety, Concurrency & Data Integrity:**
   - Pass `gofmt -l .`, `go vet ./...`, and `go test -race ./...` with zero warnings or data races.
   - Check every `error` explicitly, apply bounded RPC `context.WithTimeout` deadlines, and cancel/wait cleanly on background goroutines via `ctx.Done()`.
   - Run metadata version checks, `operation_id` deduplication, and replica commits inside atomic SQLite `BEGIN IMMEDIATE` transactions; store files on Storage Nodes strictly by `<file_id>_v<version>.dat` using `tmp -> fsync -> SHA-256 verify -> rename`.
   - Never delete `pending/` queue items before Coordinator confirms commit/conflict, and preserve conflicting edits as `<name>.conflict-<client>-<ts>.<ext>`.
5. **Honest Verification & Git Hygiene:** Never claim tests or chaos scenarios passed without running them. Never push directly to `main`, force push, revert teammates' work, refactor unrelated code, or commit secrets/TLS private keys/build artifacts.
