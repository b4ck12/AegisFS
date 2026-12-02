# Role 3: AFS Callback Stream & Coordinator Telemetry API Lead (14.28%)

**Module Group:** B — Coordinator (AFS Callbacks & Dashboard API)  
**Branch:** `feat/p3-afs-callbacks`  
**Target:** Implement AFS-style server callback invalidation (`WatchEvents` gRPC server streaming) and Coordinator's HTTP/JSON telemetry endpoints consumed by the Web Dashboard.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `coordinator/callbacks.go` | Thread-safe subscriber map (`client_id -> event chan`), `WatchEvents` stream handler, `BroadcastEvent(...)` non-blocking fan-out, event history ring buffer |
| `coordinator/api_status.go` | HTTP/JSON API (`/api/status`, `/api/files`, `/api/nodes`, `/api/events`) serving real file versions, replica counts, node health, and repair/conflict logs |
| `tests/unit/callbacks_test.go` | Unit tests for multi-client callback fan-out, slow-client channel drop safety, and JSON status payloads |

---

## 2. Core APIs Exposed to P2, P6 & P7

```go
/* callbacks.go */
func (h *CallbackHub) BroadcastFileUpdated(meta *aegisfspb.FileMetadata, originClientID string)
func (h *CallbackHub) BroadcastSystemEvent(evType aegisfspb.EventType, meta *aegisfspb.FileMetadata, detail string)
func (h *CallbackHub) RecentEvents(limit int) []*aegisfspb.FileEvent
```

- When Client A commits `report.txt`, `CallbackHub` breaks callbacks on Client B via `WatchEvents(EVENT_FILE_UPDATED)` so Client B invalidates its local cache immediately instead of polling blindly.
- When P6's repair worker restores a replica or marks a node `OFFLINE`, `CallbackHub` records a timestamped event exposed on `/api/events` for the Dashboard.

---

## 3. Staged Checklist

- **Stage 0:** Lock `WatchEvents` stream message (`FileEvent`) in `proto/aegisfs.proto` and JSON schema for `/api/status` with P7.
- **Stage 1 (Roadmaps 1–2):** Implement `CallbackHub` subscriber registry, `WatchEvents` stream handler, and `/api/status` skeleton.
- **Stage 2 (Roadmaps 3–4):** Wire P2 commit invalidations and P6 node/repair events into `CallbackHub`; test 2-client cache invalidation end-to-end.
- **Stage 3 (Roadmaps 5–6):** Polish live event logs with timestamps for Chaos Lab Dashboard; build **Slides 6–7**.

---

## 4. Presentation Slides Owned (Slides 6–7)

- **Slide 6 — AFS Callback Promises & Cache Invalidation:** How `WatchEvents` gRPC server-streaming breaks stale callbacks across clients + 5s `GetFileVersion` fallback when disconnected.
- **Slide 7 — Real-Time Telemetry & Audit Trail:** Coordinator `/api/status` & `/api/events` architecture capturing real timestamps for syncs, conflicts, node drops, and repairs.
