# Role 5: Venus Offline Queue, Reconnect Sync & CLI Lead (14.28%)

**Module Group:** A — Client (Offline Writes, Sync & CLI)  
**Branch:** `feat/p5-offline-sync`  
**Target:** Implement persistent offline upload/edit staging (`pending/` + `local.db` `pending_ops`), the ordered reconnect sync engine with `operation_id` retries, and the Client Agent CLI + local daemon.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `client/main.go` | Client CLI & daemon entrypoint (`upload`, `download`, `edit`, `ls`, `status`, `sync`, `daemon`) + local UI bridge |
| `client/offline_queue.go` | Stage offline writes into `pending/<op_id>`, persist `pending_ops` in `local.db` across app restarts, keep 1 pending op per file safely |
| `client/syncer.go` | Reconnect sync worker: FIFO queue replay, exponential retry backoff, lock in-flight op, delete `pending/` only after Coordinator ACK, handle `CONFLICT` responses |
| `tests/unit/offline_sync_test.go` | Unit tests for restart survival of `PENDING` ops, FIFO replay, and `CONFLICT` state handling |

---

## 2. Safety Invariants (`AegisFS-2.docx` Section 02 & 03)

1. **Zero Data Loss on Crash/Restart:** Every offline upload/update first writes bytes atomically to `pending/<op_id>`, then inserts `(operation_id, file_name, base_version, sha256, sync_state='PENDING')` into SQLite `local.db`. Restarting the client process reloads all `PENDING` operations intact.
2. **Never Delete Before Commit:** `pending/<op_id>` MUST NOT be deleted until Coordinator returns `OP_STATUS_COMMITTED`, `OP_STATUS_DEDUP`, or `OP_STATUS_CONFLICT`.
3. **One Pending Edit Guard:** Do not mutate an operation currently in `IN_FLIGHT` state; coalesce or serialize subsequent offline edits cleanly.
4. **Conflict Handling:** On `OP_STATUS_CONFLICT`, mark op `CONFLICT`, store `conflict_note` (pointing to `<name>.conflict-<client>.<ext>`), and pull the latest primary version into P4's cache.

---

## 3. Staged Checklist

- **Stage 0:** Align CLI commands, `local.db` schema, and Dashboard local API hooks with P4 & P7.
- **Stage 1 (Roadmaps 1–2):** Implement `main.go` CLI and `offline_queue.go`; verify `PENDING` uploads persist across client restart during a 300s disconnect.
- **Stage 2 (Roadmaps 3–4):** Implement `syncer.go` FIFO replay + `operation_id` retry + conflict fetch/notification; test Scenario 3 end-to-end.
- **Stage 3 (Roadmaps 5–6):** Run automated 300s disconnect + concurrent edit conflict test; capture logs & build **Slides 10–11**.

---

## 4. Presentation Slides Owned (Slides 10–11)

- **Slide 10 — Coda-Inspired Offline Queue & Sync Engine:** `pending/` + SQLite persistence, FIFO ordered replay, `operation_id` idempotency, and safe delete-after-commit invariant.
- **Slide 11 — 300-Second Offline & Conflict Demo Evidence:** Real terminal/SQLite trace of 5-minute disconnect, app restart survival, reconnect auto-sync, and `conflict-A` preservation.
