---
name: aegisfs-code-standard
description: Apply the shared AegisFS 2.0 engineering standards when implementing, modifying, debugging, refactoring, testing, or reviewing code. Enforce readable, explicit, concise, complete, and consistent Go/gRPC/SQLite/Web implementations with minimal necessary files, abstractions, and dependencies.
---

# AegisFS 2.0 Shared Engineering Standards

> **Rule Key:** **MUST / MUST NOT** denote mandatory rules. **Prefer / Should** denote strong recommendations.

## 1. Repository Context & Scope

- **Confirmed Stack:** **Go (`>= 1.22`)**, **gRPC + Protocol Buffers** (`proto/aegisfs.proto` -> `gen/aegisfspb/`), **SQLite** (WAL mode, `modernc.org/sqlite` or agreed driver), **SHA-256** streaming digests, **HTML/JS (or built React)** localhost Web Dashboard (`ui/`), `Makefile`, **Docker / Docker Compose**, and **AWS EC2** deployment scripts.
- **Authoritative Specs:** `docs/03-architecture.md` (topology, file ownership, SQLite schemas, disk layout), `docs/05-rules.md` (team rules, Go/SQLite standards), `docs/07-protocol-and-contracts.md` (`aegisfs.proto` services & messages), `docs/08-dev-setup-and-testing.md` (build, env vars, 6 verification scenarios).
- **Project State:**
  - *Implemented:* Engineering & project planning docs (`README.md`, `TODO.md`, `AegisFS-2.docx`, `docs/01`–`09`, `docs/tasks/person-1..7`).
  - *In-Scope Milestones:* `proto/aegisfs.proto` + `gen/aegisfspb/`, `pkg/common/`, `coordinator/` (Vice metadata, conflict engine, AFS `WatchEvents` callbacks, `/api/*` telemetry, `RF=2` replication & repair), `storage/` (3 nodes, UUID-keyed disk store, 3s heartbeats), `client/` (Venus `cache/`, `pending/`, `local.db`, real `Ping` state, FIFO syncer, CLI), `ui/` (localhost Web Dashboard), `deploy/` (Docker Compose + AWS EC2 TLS/Security Groups), unit & 6-scenario E2E tests. *(4 MiB chunking is an optional stretch goal only after whole-file `RF=2` core passes.)*
  - *Out-of-Scope (MUST NOT implement unless explicitly requested):* Multi-Coordinator Raft/Paxos HA, FUSE/OpenAFS kernel mounts, Kubernetes, MapReduce compute framework, or automated text diff/merge on conflicts.
- You **MUST NOT** assume planned code already exists, switch languages/stacks, or build out-of-scope components.

## 2. Core Philosophy & Decision Priority

**Simple. Explicit. Complete. Consistent.**

Resolve trade-offs in this strict order:
1. Correctness, crash/offline safety, and data integrity.
2. Functional completeness within requested scope (Roadmaps 1–6).
3. Readability and explicitness.
4. Consistency with existing AegisFS 2.0 code and `.proto`/SQLite contracts.
5. Maintainability and testability.
6. Minimal necessary complexity.
7. Performance where measured and justified.

Prefer the simplest **correct and complete** implementation over clever shortcuts. Apply KISS, YAGNI, and practical DRY pragmatically—never skip error checks, transaction boundaries, SHA-256 verification, or race safety to save lines.

## 3. Readability, Naming & Comments

Every package and function MUST be readable, modifiable, and explainable by any teammate without asking the author.

- **Go Conventions (`gofmt` mandatory):**
  - Exported symbols: `PascalCase` (`UploadFile`, `CallbackHub`, `ReplicaManager`).
  - Unexported symbols: `camelCase` (`baseVersion`, `pendingPath`, `verifyChecksum`).
  - Descriptive names reflecting domain intent (`operationID`, `storageKey`, `conflictName`, `isOnline`, `hasValidCallback`).
- **MUST NOT** use vague identifiers (`data1`, `temp2`, `obj`, `process()`, `doWork()`), swallow errors with `_` on I/O/DB/RPC calls, use magic strings/numbers for protocol statuses or timeouts, or leave unresolved `TODO`/`FIXME` markers for required features.
- **Control Flow:** Prefer linear flow with guard clauses and early returns (`if err != nil { return ... }`).
- **Language & Comments:** Write all identifiers, comments, technical docs, and commit messages in clear English. Comments MUST explain **WHY** (transaction invariants, AFS callback fallback reasoning, retry safety), never narrate **WHAT**.

```go
/* Avoid */
// Check base version
if baseVer != curVer { return conflict }

/* Prefer */
/* Optimistic base_version mismatch preserves the newer committed version and isolates
   the offline edit as a conflict copy so neither client loses work silently. */
if meta.BaseVersion != currentVersion {
    return s.saveConflictCopy(ctx, tx, meta, tmpPath, actualSHA)
}
```

## 4. Minimal Files, Abstractions & Dependencies

**Minimize files without destroying subsystem boundaries.**

- Follow the canonical file map in `docs/03-architecture.md`. **MUST NOT** create new files when logic fits cleanly inside an existing owned file.
- **MUST NOT** introduce empty directories, pass-through wrapper layers, speculative interfaces with one implementation unless needed for unit test mocking, generic `utils/` dumping grounds, unrequested frameworks (Clean Architecture, DDD, microservices), or build/data artifacts (`bin/`, `*.db`, `cache/`, `pending/`) in Git.
- Keep real daemon boundaries intact (`coordinator`, `storage`, `client`, `ui`, `pkg/common`).
- **Dependencies:** Keep external Go dependencies minimal (`google.golang.org/grpc`, `google.golang.org/protobuf`, agreed SQLite driver, `google/uuid`). **MUST NOT** pull in bloated ORMs, message brokers, or distributed consensus libraries.

## 5. Functional Completeness, Error Handling & Transactions

Every implementation MUST be real, complete, and executable within scope.

- **MUST NOT:** return hardcoded fake data, fake offline status toggles in the UI instead of real `Ping` timeouts, leave empty/stub RPC handlers, ignore errors, or disable tests/`-race` checks. (Mocks belong strictly in `*_test.go`.)
- **Error Handling & Resource Cleanup:**
  - Always check every `error` return explicitly. Use `defer` cleanly for closing files, SQLite rows/transactions (`defer tx.Rollback()` before `tx.Commit()`), and gRPC streams.
  - Validate inputs at RPC, CLI, HTTP, and filesystem boundaries.
  - Map errors cleanly to gRPC `codes.*` (`InvalidArgument`, `NotFound`, `DeadlineExceeded`, `Unavailable`, `FailedPrecondition`, `Internal`) and `OpResultStatus` enums.
  - Apply `context.WithTimeout` deadlines to all RPCs except long-lived `WatchEvents` streams, and ensure background goroutines exit cleanly on `ctx.Done()`.
- **Atomic SQLite & Disk Writes:**
  - Open SQLite with `PRAGMA journal_mode=WAL;` and `PRAGMA busy_timeout=5000;`.
  - Perform `operation_id` deduplication, `base_version` check, `files` update, `replicas` insert, and `operations` insert inside a single `BEGIN IMMEDIATE` transaction.
  - Write binary payloads to `tmp/<uuid>.tmp` -> `Sync()` -> verify **SHA-256** -> `os.Rename()` to `objects/<file_id>_v<version>.dat` (or client `cache/<file_id>` / `pending/<op_id>`). Remove temp files on failure.

## 6. Go Concurrency, gRPC, SQLite & Docker/AWS Conventions

- **Concurrency & Race Safety:**
  - Protect shared in-memory maps (`CallbackHub` subscribers, storage node status caches) with `sync.RWMutex`; never perform blocking gRPC calls or disk `Sync()` while holding an in-memory mutex (copy subscriber channels, unlock, then send non-blocking).
  - Run `go test -race ./...` to verify zero data races across concurrent uploads, callbacks, heartbeats, and sync loops.
- **gRPC Streaming & Transport:**
  - Stream files in **64 KiB** chunks (`oneof payload { meta, chunk }`) with `total_size <= 50 MiB` validation for demo bounds.
  - Propagate `authorization: Bearer <token>` and TLS credentials cleanly via `pkg/common/auth.go` when enabled (mandatory for AWS EC2).
- **Docker & AWS Deployment:**
  - Keep `deploy/Dockerfile.*` and `deploy/docker-compose.yml` concise and driven by env vars (`AEGIS_COORD_ADDR`, `AEGIS_CLIENT_ID`, `AEGIS_DATA_DIR`, `AEGIS_NODE_ID`, `AEGIS_CLIENT_TOKEN`, `AEGIS_TLS_*`).
  - Give each of the 3 Storage Nodes and 2 Clients isolated persistent volumes; never share a storage volume across multiple storage containers.

## 7. AegisFS 2.0 Domain Invariants

Apply each invariant according to the active roadmap (`docs/06-tasks.md`); never assume unimplemented roadmaps exist.

- **Domain Vocabulary (use consistently):** `Coordinator (Vice)`, `Client Agent (Venus)`, `Storage Node`, `Whole-File Cache`, `Callback Promise`, `Callback Break (WatchEvents)`, `Session Semantics`, `ONLINE / OFFLINE`, `PENDING / SYNCED / CONFLICT`, `operation_id`, `base_version`, `RF=2`, `DEGRADED`, `Repair Worker`.
- **AFS & Offline Consistency:**
  - `ONLINE` <-> `OFFLINE` transitions ONLY via real `Ping` RPC probes (`3–5s` interval + bounded timeout).
  - Online reads check `cache/` (`VALID` + SHA-256 match); on `EVENT_FILE_UPDATED` callback break or 5s `GetFileVersion` mismatch, mark cache `INVALIDATED` and re-fetch via RPC.
  - Offline reads serve `cache/` (or latest `pending/` copy) explicitly tagged **`STALE_UNVERIFIED`**; uncached files offline MUST fail cleanly with an unavailable-offline error.
  - Offline uploads/edits write to `pending/` + SQLite `pending_ops` (`PENDING`) surviving client restarts. Never delete `pending/` data until Coordinator returns `OP_STATUS_COMMITTED`, `OP_STATUS_DEDUP`, or `OP_STATUS_CONFLICT`.
  - Keep at most one active in-flight op per file during reconnect FIFO replay; never mutate an `IN_FLIGHT` operation.
- **Replication (`RF = 2`) & Self-Healing:**
  - Storage Nodes key disk objects strictly by `<file_id>_v<version>.dat`—never join raw user filenames into OS paths.
  - Uploads commit ONLY after **2 distinct Storage Nodes** persist and confirm matching **SHA-256**.
  - Downloads fail over automatically to the 2nd healthy replica on timeout or SHA-256 mismatch.
  - Storage Nodes heartbeat every `3s`; 3 missed heartbeats (~9–10s) mark node `OFFLINE`. Background repair copies under-replicated (`1 < RF=2`) objects to a healthy 3rd node, verifies SHA-256, and updates `replicas` (or marks `FILE_DEGRADED` if `< 2` online nodes exist).
- **System Limitations (Honesty Rules):** Never claim Coordinator HA/Raft, claim uncached files are readable offline, fake `300s` offline runs with UI toggles, equate single-EC2 multi-container runs with multi-machine fault tolerance, or fabricate latency/throughput/AWS cost numbers.

## 8. Security & Configuration

- **MUST NOT** hardcode tokens, AWS keys, or TLS private keys in source files or commit `.pem`/`.key`/`.env` secrets to Git.
- Reject path traversal (`..`, NUL bytes, control characters) on every logical filename and storage key.
- Centralize env-var parsing and defaults in `pkg/common/config.go` with explicit units (`_ms`, `_s`, `_bytes`).
- Restrict AWS EC2 Storage Node ports to Coordinator inside private VPC Security Groups; require TLS + client bearer token on public Coordinator gRPC endpoints.

## 9. Testing & Verification

- Write deterministic unit tests in `*_test.go` (using `t.TempDir()`, local gRPC `bufconn` or loopback ports, and controlled clocks/contexts rather than brittle long sleeps) covering happy paths, error paths, and edge cases.
- Mandatory verification scenarios (`docs/08-dev-setup-and-testing.md`):
  1. Two clients sharing + SHA-256 integrity + cold server vs warm cache timing.
  2. Real `300s` network disconnect (`docker network disconnect`): offline cached read, persistent `PENDING` queue across restart.
  3. Reconnect FIFO sync + concurrent edit conflict (`v2` kept + `<name>.conflict-<client>-<ts>.<ext>` created).
  4. Storage node kill (`docker kill`), failover download from uncached client, and autonomous `RF=2` repair onto 3rd node.
  5. Duplicate `operation_id` retry idempotency + Coordinator restart durability.
  6. AWS EC2 2-laptop TLS run with recorded RTT, `MB/s`, and cost.
- Run actual repo checks (`gofmt -l .`, `go vet ./...`, `go test -race ./...`, Docker E2E) and report exact observed results—never claim a check passed without running it.

## 10. Standard Agent Workflow, Team Git Rules & Definition of Done

### Workflow
- **Before Coding:** (1) Read `AGENTS.md` and this skill. (2) Confirm requirements and acceptance criteria. (3) Read relevant specs/code and verify owned files (`docs/06-tasks.md`). (4) Reuse `gen/aegisfspb/` and `pkg/common/`. (5) Choose the simplest complete Go design.
- **While Coding:** Edit only task-scoped owned files; preserve frozen `.proto` contracts and SQLite schemas; handle every error and context cancellation; do not refactor unrelated code.
- **After Coding:** Review `git diff`; run `gofmt`, `go vet`, and `go test -race ./...`; report exact changes, verification results, and remaining gaps.

### Team Git Rules (7 Parallel Engineers)
- Check `git status` and current branch before editing. Keep commits focused on one goal.
- **MUST NOT** push directly to `main`, force push, rewrite shared branch history, or revert teammates' changes.
- Respect module ownership (`docs/06-tasks.md`). Changes to `proto/aegisfs.proto` require team consensus and a `[CONTRACT]` PR.
- Branch naming: `feat/p<1-7>-<short-topic>`, `fix/p<1-7>-<issue>`, `docs/<topic>`, `chore/<topic>`.
- Commit messages (Conventional Commits): `feat(client): persist pending ops in sqlite across restarts`, `fix(coordinator): enforce base_version inside single tx`, `test(e2e): automate 300s disconnect and conflict sync`.

### Definition of Done
A task is done only when: requested behavior is completely implemented with no fake/stub logic; Go code passes `gofmt`, `go vet`, and `go test -race ./...`; ownership, `.proto`, SQLite transaction, and disk-safety invariants hold; applicable tests were actually run; and existing behavior remains unbroken.

**Final Litmus Test:** *Can another teammate read, run, debug, and present this module without asking the original author?* If not, simplify and clarify it before finishing.
