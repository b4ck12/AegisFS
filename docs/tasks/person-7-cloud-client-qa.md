# Role 7: Client CLI/SDK, Cloud Orchestration & QA/Deck Lead (14.28%)

**Pillar:** Cloud Computing + Integration & Presentation Lead  
**Branch:** `feat/p7-cloud-client-qa`  
**Target:** Build `client_sdk` + `aegis-cli`, manage `Makefile` + Docker/Cloud multi-node deployment, own the automated E2E chaos test suite, and assemble the final presentation deck.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `include/aegis_client.h` & `src/client/client_sdk.c` | High-level C SDK (`aegis_put`, `aegis_get`, `aegis_ls`, `aegis_rm`, `aegis_stat`, `aegis_cluster_status`, `aegis_mr_run`) |
| `src/client/aegis_cli.c` | Clean user-facing CLI tool with formatted tables (`cluster-status`, `stat`, `ls`, progress/timing output) |
| `Makefile` | Root build system (`all`, `asan`, `test-unit`, `test-e2e`, `clean`) |
| `Dockerfile` | Multi-stage lightweight C11 build producing `aegis-master`, `aegis-chunk`, `aegis-mr-master`, `aegis-mr-worker`, `aegis-cli` |
| `docker-compose.yml` | 1 Master/MR-Master + 4 Chunk/MR-Worker nodes + CLI runner + persistent volumes |
| `deploy/cloud-deploy.sh` | Cloud VM / Swarm deployment & horizontal scale-out script (`--nodes N`) |
| `tests/e2e/run_e2e.sh` | Automated E2E verification: put/get, kill node self-heal, bit-rot corruption repair, MapReduce benchmark |
| `docs/slides-outline.md` | Master slide assembly & presenter script notes |

---

## 2. Client CLI Commands Required

```bash
aegis-cli put <local_file> <dfs_path> [--rf 3]
aegis-cli get <dfs_path> <local_file>
aegis-cli ls <dfs_dir>
aegis-cli stat <dfs_path>
aegis-cli rm <dfs_path>
aegis-cli cluster-status        # Prints node table (ALIVE/SUSPECT/DEAD), capacity, healing queue
aegis-cli mr-run <wordcount|logstats> <input_dfs_path> <output_dfs_path> [--reducers 2]
```

---

## 3. Day-by-Day Execution Checklist

- **Day 1 AM:** Participate in header freeze; merge root `Makefile` + `Dockerfile` skeleton so everyone can compile cleanly on Linux/Docker from Day 1.
- **Day 1 PM:** Implement `aegis_cli.c` command parser and `docker-compose.yml` (1 Master + 4 Chunk nodes with healthchecks).
- **Day 2:** Implement `client_sdk.c` calling P1 (`net`), P4 (`repl_write_quorum` / `repl_read_with_failover`), and P6 (`OP_MR_SUBMIT_JOB`); test container networking.
- **Day 3:** Lead **Milestone 1 Integration** in Docker (`put`/`get`/`ls`/`stat`/`rm` across 4 containers); create `deploy/cloud-deploy.sh` for cloud VM deployment.
- **Day 4:** Lead **Milestone 2 Chaos & E2E Sprint** (`tests/e2e/run_e2e.sh`):
  - Automated `docker kill chunk-2` -> poll `cluster-status` until `RF=3` healed -> `sha256sum` check on `get`.
  - Automated bit-rot test -> corrupt `.blk` bytes -> verify read/scrubber heals replica.
  - Automated `mr-run wordcount` 1-worker vs 4-worker benchmark.
- **Day 5:** Merge all teammates' slides into the unified presentation deck, record 1080p backup demo video, write **Slides 1 & 14–16**, and run 2 team rehearsals.

---

## 4. Required Tests (`tests/e2e/run_e2e.sh` + `tests/unit/test_client_cli.c`)

1. `test_cli_arg_parsing`: Validate flag parsing, usage help, and non-zero exit codes on invalid args.
2. `e2e_put_get_integrity`: Upload 10 MiB random binary file, download, assert `sha256sum` identical.
3. `e2e_node_failover_self_heal`: Kill 1 ChunkServer container, assert healing restores `RF=3` within `15s` and `get` succeeds.
4. `e2e_bitrot_repair`: Corrupt 64 bytes of a replica on disk, trigger read/scrub, assert file remains readable and replica heals.
5. `e2e_mapreduce_e2e`: Upload 50 MiB text dataset, run `mr-run wordcount`, verify output files created in AegisFS with `RF=3`.

---

## 5. Presentation Slides Owned (Slides 1 & 14–16)

- **Slide 1 — Introduction & System Goals:** Project motivation, 7 Distributed Systems requirements, and high-level AegisFS architecture map.
- **Slide 14 — Cloud Computing & Container Orchestration:** Multi-container Docker Compose topology, 12-factor env config, and horizontal cloud scale-out (`--scale chunk=N`).
- **Slide 15 — Client CLI & End-to-End Chaos Verification:** CLI workflow + summary scorecard of all automated E2E tests (throughput, recovery SLA, zero data loss).
- **Slide 16 — Live Demo / Conclusion & Q&A:** Live terminal demo (or backup recording) showing upload -> node kill -> self-healing -> MapReduce + Future Work (Raft Multi-Master, Erasure Coding).
