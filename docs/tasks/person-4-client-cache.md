# Role 4: Venus Client Cache & Online/Offline State Machine Lead (14.28%)

**Module Group:** A — Client (Whole-File Cache & Connectivity)  
**Branch:** `feat/p4-client-cache`  
**Target:** Implement the Venus-style local whole-file cache (`cache/` + `local.db`), real network `Ping` connectivity detection (`ONLINE` / `OFFLINE`), callback/polling cache validation, and offline cached reads.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `client/cache.go` | `local.db` SQLite `cached_files` store, atomic write to `cache/<file_id>`, SHA-256 verification, warm cache vs server download logic |
| `client/state.go` | 3–5s `Ping` probe loop driving real `ONLINE`/`OFFLINE` state, `WatchEvents` stream listener + 5s `GetFileVersion` polling fallback |
| `tests/unit/client_cache_test.go` | Unit tests for cache hit/miss, callback invalidation, `Ping` timeout -> `OFFLINE`, and `STALE_UNVERIFIED` offline reads |

---

## 2. Core Behavioral Rules (`AegisFS-2.docx` + AFS Reference)

1. **Whole-File Caching:** Online downloads save the entire file into `cache/<file_id>` (atomic temp write + SHA-256 check) and record `(file_id, name, version, sha256, cache_state=VALID)` in `local.db`.
2. **Real Network Detection (No Fake Toggles):** `ONLINE` <-> `OFFLINE` transitions ONLY via real `Ping` gRPC timeouts (3–5s interval, 2s deadline).
3. **Cache Consistency:**
   - Listening to `WatchEvents`: receiving `EVENT_FILE_UPDATED` marks local entry `INVALIDATED`.
   - Fallback polling: every 5s (and immediately upon reconnect), call `GetFileVersion` for known files so stale entries are caught even if streaming dropped.
4. **Offline Read Semantics:**
   - While `OFFLINE`, reading a cached file serves `cache/<file_id>` (or latest pending local edit from P5) and marks the response **`STALE_UNVERIFIED ("may be outdated")`** for the CLI/Dashboard.
   - Reading an uncached file while `OFFLINE` cleanly returns `ERR_UNAVAILABLE_OFFLINE`.

---

## 3. Staged Checklist

- **Stage 0:** Align `local.db` schema and shared client interfaces with P5.
- **Stage 1 (Roadmaps 1–2):** Implement `cache.go` and `state.go`; verify `Ping` timeout transitions and offline reading of cached files during 300s disconnect.
- **Stage 2 (Roadmaps 3–4):** Wire `WatchEvents` callback invalidation + 5s `GetFileVersion` reconnect check; verify cold vs warm cache read latency.
- **Stage 3 (Roadmaps 5–6):** Benchmark Scenario 1 (cached vs server read times) & Scenario 2 (300s offline read); build **Slides 8–9**.

---

## 4. Presentation Slides Owned (Slides 8–9)

- **Slide 8 — Venus Whole-File Caching:** Client `cache/` + `local.db` design and measured speedup of warm cache reads vs. Coordinator/Storage downloads.
- **Slide 9 — Real Connectivity State Machine:** `Ping` timeout detection (`ONLINE` / `OFFLINE`), callback invalidation vs. polling fallback, and `STALE_UNVERIFIED` safety labeling.
