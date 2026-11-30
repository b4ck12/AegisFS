# Role 5: Heartbeat, Failure Detection & Self-Healing Lead (14.28%)

**Pillar:** Fault Tolerance  
**Branch:** `feat/p5-self-healing`  
**Target:** Build the autonomous health monitoring and self-healing subsystem so AegisFS detects dead nodes within `6s`, detects disk bit-rot within `30s`, and restores `RF = 3` automatically.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `src/master/health_monitor.c` | Background scanner thread: heartbeat tracking (`ALIVE -> SUSPECT (4s) -> DEAD (6s)`), stale block report reconciliation |
| `src/master/self_healer.c` | Priority healing queue (lowest live RF first), source/target pair selection, dispatch `OP_REPLICATE_CHUNK` via heartbeat/RPC |
| `src/chunk/heartbeat_agent.c` | 3 ChunkServer background agents: (1) 2s `OP_HEARTBEAT` sender, (2) `OP_REPLICATE_CHUNK` P2P pull handler, (3) 30s bit-rot CRC32 scrubber |
| `include/aegis_health.h` | Health & healing interfaces shared cleanly with Master (`P2`) and ChunkServer (`P3`) |
| `tests/unit/test_self_healing.c` | Unit tests for state machine transitions, priority healing order, and bit-rot quarantine |

---

## 2. Core Flows & APIs You Own

```c
/* aegis_health.h */
void health_record_heartbeat(master_ctx_t *ctx, const aegis_hb_req_t *hb, aegis_hb_resp_t *resp_out);
void *health_monitor_thread(void *master_ctx); /* runs every 1s */
void *self_healer_thread(void *master_ctx);    /* drains healing queue & dispatches replication */
int   heal_enqueue_chunk(master_ctx_t *ctx, uint64_t chunk_id, uint8_t priority);
int   chunk_execute_p2p_replicate(chunk_ctx_t *ctx, uint64_t chunk_id, uint64_t version, const char *src_host, uint16_t src_port);
```

---

## 3. Day-by-Day Execution Checklist

- **Day 1 AM:** Participate in header freeze; confirm `OP_HEARTBEAT`, `OP_REPLICATE_CHUNK`, `OP_REPORT_CORRUPT` payload layouts.
- **Day 1 PM:** Implement `health_monitor.c` state machine (`ALIVE -> SUSPECT -> DEAD`) and priority healing queue with simulated timestamps.
- **Day 2:** Implement `self_healer.c` (pick healthy `source_node` + highest-free-space `target_node` lacking the chunk) and `heartbeat_agent.c` (2s ping + P2P pull + 30s scrubber).
- **Day 3:** Unit-test state transitions, duplicate-heal deduplication (don't replicate the same chunk twice simultaneously), and scrubber quarantine.
- **Day 4:** Live Docker failover integration with P2, P3, P7:
  - Kill `chunk-2`, time exact detection (`~6s`) and full `RF=3` restoration (`<= 15s`).
  - Flip bytes in a `.blk` file, verify scrubber detects CRC mismatch and heals it automatically.
- **Day 5:** Record exact recovery latency metrics (`t_detect`, `t_heal`); complete **Slides 10–11**; rehearse.

---

## 4. Required Unit Tests (`tests/unit/test_self_healing.c`)

1. `test_node_lifecycle_transitions`: Advance clock by `3s` (still `ALIVE`), `5s` (`SUSPECT`), `7s` (`DEAD`); verify recovery back to `ALIVE` on fresh heartbeat.
2. `test_healing_priority_order`: Enqueue chunks with `live_rf=1` and `live_rf=2`; verify `live_rf=1` is healed first.
3. `test_scrubber_quarantines_corrupt_chunk`: Corrupt a `.blk` file on disk, run one scrubber pass, assert file moved to `quarantine/` and removed from active inventory.

---

## 5. Presentation Slides Owned (Slides 10–11)

- **Slide 10 — Failure Detection & Node Lifecycle:** Heartbeat cadence (`2s`), `SUSPECT (4s)` vs `DEAD (6s)` thresholds, and stale-replica cleanup when a crashed node rejoins.
- **Slide 11 — Autonomous Self-Healing & Bit-Rot Defense:** Priority re-replication loop (`P2P pull`), background CRC32 scrubber flow, and measured recovery times (`< 15s`).
