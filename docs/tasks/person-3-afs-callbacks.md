# Role 3: AFS Callback Stream & Coordinator Telemetry API Lead (14.28%)

**Module Group:** B — Coordinator (AFS Callback Invalidation & Dashboard API)  
**Branch:** `feat/p3-afs-callbacks`  
**Goal:** Implement AFS-style server callback invalidation (`OP_WATCH_EVENTS` -> `OP_EVENT_PUSH` over persistent TCP) and Coordinator's C HTTP/JSON telemetry API (`:8080`) powering the Web Dashboard.

---

## 1. Exact Files Owned

| File | Exact Responsibilities |
| :--- | :--- |
| `src/coordinator/callbacks.c` | Thread-safe subscriber registry (`client_id -> conn_fd`), `cb_handle_watch(ctx, conn, req)` registration, `cb_broadcast_file_event(...)` pushing `OP_EVENT_PUSH` frames safely outside mutexes, 200-entry circular event audit log |
| `src/coordinator/api_status.c` | Lightweight C HTTP/1.1 JSON server thread on `:8080` serving `GET /api/status`, `GET /api/files`, `GET /api/nodes`, `GET /api/events` (with CORS headers for P7's Dashboard) |
| `tests/unit/test_callbacks.c` | Unit tests for subscriber add/remove, multi-client event broadcast, disconnected-subscriber cleanup, and HTTP JSON endpoint formatting |

---

## 2. Exact C APIs You Expose to P2, P6 & P7

```c
/* callbacks.c -> called by P2 on commit/conflict & P6 on node offline/repair */
cb_hub_t *cb_hub_create(void);
void      cb_hub_destroy(cb_hub_t *hub);
void      cb_register_subscriber(cb_hub_t *hub, const char *client_id, aegis_conn_t *conn);
void      cb_unregister_subscriber(cb_hub_t *hub, const char *client_id);
void      cb_broadcast_event(cb_hub_t *hub, uint8_t ev_type, const aegis_file_meta_t *meta,
                             const char *origin_client_id, const char *detail);

/* api_status.c -> started by P2 coord_main.c; polled by P7 Web Dashboard */
void *coord_http_api_thread(void *coord_ctx);
```

### HTTP/JSON Endpoints (`:8080`) Agreed with P7
- `GET /api/status` -> `{ "coordinator": "OK", "alive_nodes": 3, "offline_nodes": 0, "total_files": N, "degraded_files": 0 }`
- `GET /api/files` -> array of `{ file_id, name, version, sha256, size_bytes, health, replicas: [...] }`
- `GET /api/nodes` -> array of `{ node_id, address, status, free_bytes, last_seen_ms }`
- `GET /api/events` -> recent timestamped `FILE_UPDATED`, `FILE_CONFLICT`, `NODE_OFFLINE`, `REPAIR_DONE` events

---

## 3. Handoffs with Teammates

- **Called by P2:** After `coord_db_commit_upload` commits, P2 calls `cb_broadcast_event(EVENT_FILE_UPDATED / EVENT_FILE_CONFLICT)` so other clients invalidate stale cache entries.
- **Called by P6:** When `repair.c` marks a Storage Node `OFFLINE` or completes an `RF=2` repair copy, P6 calls `cb_broadcast_event(EVENT_NODE_STATUS / EVENT_REPAIR_DONE)`.
- **Consumed by P4:** `state.c` opens a persistent `OP_WATCH_EVENTS` TCP socket and reacts immediately to `OP_EVENT_PUSH` frames.
- **Consumed by P7:** `ui/web/app.js` fetches `/api/status`, `/api/files`, `/api/nodes`, `/api/events`.

---

## 4. Day 1–5 Checklist

- **Day 1 AM:** Lock `OP_WATCH_EVENTS` / `OP_EVENT_PUSH` structs (`include/aegis_proto.h`) and JSON schema with P7.
- **Day 1 PM:** Implement `cb_hub` subscriber table + event ring buffer + JSON serializer unit tests (`test_callbacks.c`).
- **Day 2:** Link `libaegis_common.a`; implement `OP_WATCH_EVENTS` socket registration + `cb_broadcast_event` (copy FDs under mutex, unlock, then send!) + HTTP `:8080` thread in `api_status.c`.
- **Day 3:** Test HTTP endpoints with `curl` against live `coordinator.db`; assist Gate 1.
- **Day 4 (Gate 2):** Verify live AFS Callback Break (`Client A` uploads -> `Client B` receives `OP_EVENT_PUSH` within milliseconds) and verify Replica Map JSON updates during `docker kill storage-2`.
- **Day 5:** ASan/Valgrind check on `callbacks.c` & `api_status.c`; complete **Slides 6–7**; rehearse.

---

## 5. Presentation Slides Owned (Slides 6–7)

- **Slide 6 — AFS Callback Promises & Push Invalidation:** Persistent `OP_WATCH_EVENTS` TCP push sequence breaking stale caches on Client B + 5s `OP_GET_VERSION` fallback.
- **Slide 7 — Coordinator Telemetry API & Event Audit:** Lightweight C HTTP/JSON server (`:8080`) exposing real-time replica counts and timestamped repair/conflict logs.
