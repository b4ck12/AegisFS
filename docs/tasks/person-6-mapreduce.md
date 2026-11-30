# Role 6: Parallel Computing & MapReduce Lead (14.28%)

**Pillar:** Parallel Computing & MapReduce  
**Branch:** `feat/p6-mapreduce`  
**Target:** Build `aegis-mr-master` and `aegis-mr-worker` — a data-locality-aware parallel MapReduce engine running directly over AegisFS chunks.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `src/mr/mr_master.c` | Job coordinator: queries AegisFS Master (`OP_GET_FILE_LOCS`), assigns Map tasks with data locality, handles worker timeouts/retries, coordinates Reduce phase |
| `src/mr/mr_worker.c` | Co-located worker daemon: executes Map tasks (reads local chunk via `OP_GET_CHUNK`), hashes keys into `R` partitions, serves `OP_MR_FETCH_SHUFFLE`, runs Reduce, writes output to AegisFS |
| `src/mr/mr_jobs.c` | Built-in job kernels (`wordcount`, `logstats`), fast in-memory hash/sort/group-by aggregator |
| `include/aegis_mr.h` | MapReduce job specs, task status structs, and shuffle protocol definitions |
| `tests/unit/test_mapreduce.c` | Unit tests for partitioner determinism, `wordcount` & `logstats` correctness, and worker retry |

---

## 2. Architecture & Locality Rule

1. **Map Task Creation:** Input DFS file with `M` chunks produces `M` Map tasks (`task_id = 0..M-1`), each carrying `{chunk_id, version, replica_hosts[]}`.
2. **Data-Locality Scheduling:** When a worker on `host_X` requests work (or is assigned work), `mr_master` checks if any `PENDING` Map task has a replica on `host_X`.
   - Hit -> Assign immediately (`local_hits++` metric for slides!).
   - Miss (all local tasks done) -> Assign remote Map task (`remote_fetches++`).
3. **Fault Tolerance:** If an assigned worker misses heartbeat/timeout (`> 8s`), `mr_master` resets task state to `PENDING` and assigns it to another healthy worker.
4. **Output:** Reducers write `<output_dfs_path>/part-00000` .. `part-0000(R-1)` into AegisFS via `client_sdk` (`RF=3`).

---

## 3. Day-by-Day Execution Checklist

- **Day 1 AM:** Participate in header freeze; lock `OP_MR_*` RPC payloads and `client_sdk` read/write calls with P7.
- **Day 1 PM:** Implement `mr_jobs.c` (`wordcount` tokenizer + `logstats` parser + `qsort` key-value grouper) and unit-test locally on sample text.
- **Day 2:** Implement `mr_master.c` (job state machine, locality scheduler, worker registry) and `mr_worker.c` (Map runner + partition buffer + `OP_MR_FETCH_SHUFFLE` server + Reducer).
- **Day 3:** Test full Map -> Shuffle -> Reduce pipeline locally using 4 worker processes against mock/local chunks.
- **Day 4:** Integrate into Docker Compose (`4 co-located MR workers`), run `wordcount` on a `50 MB` generated dataset in AegisFS:
  - Test worker crash recovery mid-job (kill `chunk-2` during Map -> job still finishes accurately!).
  - Benchmark `1 worker` vs `2 workers` vs `4 workers` runtime & data-locality hit rate (`%`).
- **Day 5:** Final ASan/Valgrind pass on `mr_master` & `mr_worker`; complete **Slides 12–13**; rehearse.

---

## 4. Required Unit Tests (`tests/unit/test_mapreduce.c`)

1. `test_wordcount_accuracy`: Feed multi-chunk input with repeated words, verify exact sum matches single-process baseline.
2. `test_locality_scheduler`: Given 4 chunks across 4 nodes, verify scheduler achieves `100%` data locality when all 4 workers are idle.
3. `test_worker_timeout_reassign`: Simulate hung worker on Task 1 -> verify `mr_master` reassigns Task 1 to Worker 2 after timeout.

---

## 5. Presentation Slides Owned (Slides 12–13)

- **Slide 12 — Parallel Computing & MapReduce on AegisFS:** End-to-end Map -> Hash-Partition Shuffle -> Sort/Reduce architecture + Data-Locality scheduling algorithm.
- **Slide 13 — Speedup & Fault-Tolerant Execution Benchmarks:** Real chart of `1-worker` vs `4-worker` runtime on `50 MB` dataset, locality hit %, and mid-job worker crash recovery log.
