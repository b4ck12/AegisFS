# Role 2: Vice Coordinator Core, SQLite Metadata & Conflict Engine Lead (14.28%)

**Module Group:** B — Coordinator (Core Metadata & Conflict Handling)  
**Branch:** `feat/p2-coordinator-core`  
**Target:** Implement the Vice-style Coordinator gRPC server (`ListFiles`, `UploadFile`, `DownloadFile`, `GetFileVersion`, `Ping`), transactional SQLite metadata (`coordinator.db`), `operation_id` idempotency, and optimistic `base_version` conflict preservation.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `coordinator/main.go` | Server startup, SQLite WAL init, gRPC + HTTP server lifecycle & graceful shutdown |
| `coordinator/db.go` | SQLite schema (`files`, `replicas`, `operations`, `storage_nodes`), `BEGIN IMMEDIATE` transactions, `operation_id` dedup |
| `coordinator/service.go` | `Ping`, `ListFiles`, `GetFileVersion`, `UploadFile`, `DownloadFile` + conflict copy naming (`<name>.conflict-<client>-<ts>.<ext>`) |
| `tests/unit/coordinator_db_test.go` | Unit tests for `operation_id` idempotency, `base_version` conflict copy, and Coordinator restart persistence |

---

## 2. Key Invariants & Interfaces

- **Atomic Version & Conflict Check:** Inside a single SQLite `BEGIN IMMEDIATE` transaction:
  1. Check `operations` for `operation_id`. If found, return `OP_STATUS_DEDUP` with recorded metadata.
  2. Read `current_version` of `name` (`0` if new).
  3. If `base_version == current_version`: commit as `new_version = current_version + 1` (`OP_STATUS_COMMITTED`).
  4. If `base_version != current_version`: keep primary `name` untouched and commit the incoming data under `<stem>.conflict-<client_id>-<unix>.<ext>` (`OP_STATUS_CONFLICT`).
- Calls P6's `ReplicaManager` (`WriteFileToReplicas`, `ReadFileWithFailover`) and P3's `CallbackHub.BroadcastUpdate(...)` after commit.

---

## 3. Staged Checklist

- **Stage 0:** Co-design `files`, `replicas`, `operations` tables and `CoordinatorService` RPCs.
- **Stage 1 (Roadmaps 1–2):** Implement `db.go`, `service.go`, and `main.go`; verify `Ping`, `ListFiles`, `UploadFile`, `DownloadFile`, and Coordinator restart metadata survival.
- **Stage 2 (Roadmaps 3–4):** Implement `operation_id` deduplication + `base_version` conflict preservation; trigger P3 callback breaks on commit.
- **Stage 3 (Roadmaps 5–6):** Verify Scenario 1 (two-client sharing), Scenario 3 (conflict preservation), and Scenario 5 (restart/retry safety); build **Slides 4–5**.

---

## 4. Presentation Slides Owned (Slides 4–5)

- **Slide 4 — Vice Coordinator & Transactional SQLite:** Metadata model (`files`, `replicas`, `operations`), `operation_id` idempotent retries, and crash recovery.
- **Slide 5 — AFS Session Semantics & Conflict Preservation:** Optimistic `base_version` check inside SQLite tx + preserving both `v2` and `report.conflict-A.txt`.
