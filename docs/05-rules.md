# 05 — Team Rules & Professional Engineering Standards

To deliver **AegisFS 2.0** reliably across **7 parallel engineers** using **Go, gRPC, SQLite, Docker, and AWS**, every team member MUST follow these rules.

---

## 1. `.proto` Contract Freeze & Parallelism Rule

1. **Contract Freeze First (Phase 0):**
   - All 7 members review and freeze `proto/aegisfs.proto` + `gen/aegisfspb/` before writing service/client logic.
   - Once frozen, **nobody modifies RPC names, message fields, or status enums unilaterally**.
2. **Contract Change Protocol:**
   - Any required `.proto` change must be proposed in the team chat, approved by affected module owners, and merged in a dedicated `[CONTRACT]` PR with regenerated `gen/aegisfspb/`.
3. **Mock-First Unblocking:**
   - Never wait idle for another person's daemon. Implement against the generated Go gRPC interfaces (`aegisfspb.*Client` / `Unimplemented*Server`) and in-memory or temporary-directory SQLite tests until integration checkpoints.

---

## 2. Git & Branching Workflow

1. **`main` is Protected:** Direct pushes to `main` are forbidden. Every change merges via Pull Request (PR).
2. **Branch Naming:**
   - `feat/p<1-7>-<short-topic>` (e.g., `feat/p4-client-cache`, `feat/p6-repair-worker`)
   - `fix/p<1-7>-<issue>`
   - `docs/<topic>`
3. **Commit Message Convention (Conventional Commits):**
   - `feat(client): persist offline queue in sqlite across restarts`
   - `fix(coordinator): enforce base_version check inside single sqlite tx`
   - `test(e2e): verify 300s disconnect and conflict copy creation`
4. **PR Review Gate:**
   - Every PR requires **1 peer approval** + clean **`go vet ./...` + `go test -race ./...`**.
5. **Strict File Ownership:**
   - Only modify files assigned to your role (see [03-architecture.md](./03-architecture.md) and [06-tasks.md](./06-tasks.md)).

---

## 3. Go, gRPC & SQLite Engineering Standards

### 3.1 Build & Static Checks (Mandatory)
```bash
gofmt -l .                 # Must output zero unformatted files
go vet ./...               # Zero warnings
go test -race ./...        # Zero test failures or data races
```

### 3.2 Correctness, Concurrency & Error Handling
- **No Ignored Errors:** Check every `error` return explicitly (`if err != nil { return ... }`). Never discard errors with `_` on I/O, SQLite, or gRPC calls.
- **Bounded RPC Deadlines:** Every gRPC call (`Ping`, `UploadFile`, `DownloadFile`, `PutFile`, `GetFile`) MUST use `context.WithTimeout` (except long-lived `WatchEvents` streams, which must respect cancellation & clean reconnect).
- **Goroutine Lifecycle:** Every background loop (Ping probe, Callback watcher, Reconnect syncer, Storage heartbeat, Repair worker) MUST accept `ctx context.Context` and exit cleanly on `ctx.Done()`.
- **SQLite Safety:**
  - Enable `PRAGMA journal_mode=WAL;` and `PRAGMA busy_timeout=5000;` on both `coordinator.db` and `local.db`.
  - Metadata mutations (`version` check + `files` update + `replicas` + `operations` insert) MUST happen inside a single atomic `BEGIN IMMEDIATE` SQLite transaction.
- **Path Traversal & Disk Safety:**
  - Storage Nodes MUST store objects strictly by `<file_id>_v<version>.dat`, never by user-supplied filename.
  - Validate client filenames (reject `..`, NUL bytes, leading/trailing control chars).
  - Always write files to `tmp/` -> `Sync()` -> verify **SHA-256** -> `os.Rename()` into `objects/` or `cache/`.

### 3.3 Offline & Integrity Honesty Rules
- **Real Network Disconnection Only:** Client `ONLINE`/`OFFLINE` state MUST be driven by real `Ping` RPC timeouts against Coordinator—**never** add a fake UI "toggle offline" button that bypasses real networking.
- **Safe Pending Queue:** Never delete a `pending/` file or mark `PENDING` -> `SYNCED` until the Coordinator commits and returns `COMMITTED` or `CONFLICT`.
- **No Silent Data Loss:** Conflicts MUST keep the newer server version AND preserve the conflicting client upload under a distinct filename (`<name>.conflict-<client>-<ts>.<ext>`).

---

## 4. Testing & Quality Gates

| Gate | Requirement | When Run |
| :--- | :--- | :--- |
| **L1 — Unit & Race Tests** | `go test -race ./...` covering happy paths, SHA-256 corruption, `base_version` conflict, `operation_id` dedup, and SQLite reload | Before every PR |
| **L2 — Docker 6-Scenario Suite** | Automated verification in Docker Compose: 2-client share, 300s real `docker network disconnect`, conflict creation, `docker kill` storage self-heal, Coordinator restart recovery | At Milestone Integration & Before Demo |
| **L3 — AWS EC2 Live Check** | 2 physical laptops connecting over TLS + token to AWS EC2 Coordinator, recording RTT, MB/s, and AWS billing check | Before Presentation |

---

## 5. Presentation & Demo Rules (7 Equal Speakers)

- **Equal Speaking Split:** 16 slides total (~2 minutes per speaker across all 7 members + live demo).
- **Real Evidence Only:** Every chart, timestamp, SHA-256 output, and recovery latency shown in slides MUST come from actual runs (`Docker` or `AWS EC2`).
- **Backup Recording Rule:** Record a clean 1080p screencast of the 300s offline + self-healing + Dashboard demo on Docker as backup in case conference room Wi-Fi drops during AWS live demo.
