# 08 — Developer Setup, Build & Chaos Testing Runbook

This runbook gives every team member exact commands to set up their local environment, compile with safety checks, run unit tests, boot the multi-node Docker cluster, and execute failover/bit-rot/MapReduce verification.

---

## 1. Prerequisites & Environment Setup

Because AegisFS targets **POSIX/Linux C11 + Sockets + `pthreads`**, Windows users MUST compile and run inside **WSL2 (Ubuntu 22.04/24.04)** or **Docker Desktop**.

### Install Build & Debugging Tools (Ubuntu / WSL2)
```bash
sudo apt update && sudo apt install -y \
    build-essential gcc make gdb valgrind \
    docker.io docker-compose-v2 python3 git
```

### Verify Toolchain
```bash
gcc --version        # >= 11.x recommended
make --version
docker compose version
```

---

## 2. Standard Build & Test Targets (`Makefile` Contract)

| Command | Purpose | Expected Result |
| :--- | :--- | :--- |
| `make all` | Compile all binaries (`aegis-master`, `aegis-chunk`, `aegis-mr-master`, `aegis-mr-worker`, `aegis-cli`) with `-Wall -Wextra -Werror` | 0 warnings, 0 errors |
| `make asan` | Compile with `-fsanitize=address,undefined -g` for memory/UB checks | Catches leaks, UAF, OOB immediately |
| `make test-unit` | Build and execute all 7 module unit test binaries under `tests/unit/` | 100% pass before opening any PR |
| `make test-e2e` | Boot Docker cluster & run `tests/e2e/run_e2e.sh` | Full DFS + Failover + Bit-Rot + MR pass |
| `make clean` | Remove `build/` artifacts and temporary test data | Clean working tree |

---

## 3. Environment Variables Reference (12-Factor Config)

| Variable | Default | Used By | Description |
| :--- | :--- | :--- | :--- |
| `AEGIS_MASTER_HOST` | `127.0.0.1` | Chunk, MR, CLI | Master hostname or container DNS (`master`) |
| `AEGIS_MASTER_PORT` | `9000` | Master, Chunk, CLI | Control-plane TCP port |
| `AEGIS_MR_PORT` | `9010` | MR Master, MR Worker, CLI | MapReduce Coordinator TCP port |
| `AEGIS_DATA_DIR` | `./data` | Master, Chunk | Directory for WAL/ckpt or `.blk`/`.meta` chunks |
| `AEGIS_NODE_ID` | `0` *(auto)* | Chunk, MR Worker | Numeric node ID (`1..N` in Compose) |
| `AEGIS_CHUNK_PORT` | `9100` | Chunk | ChunkServer data TCP port |
| `AEGIS_WORKER_PORT` | `9200` | MR Worker | MapReduce Worker shuffle/task port |
| `AEGIS_CHUNK_SIZE` | `1048576` *(1 MiB)* | Master, CLI | Chunk split size in bytes |
| `AEGIS_RF` | `3` | Master, CLI | Target replication factor |
| `AEGIS_LOG_LEVEL` | `INFO` | All binaries | `DEBUG`, `INFO`, `WARN`, `ERR` |

---

## 4. Multi-Node Cluster Boot (Docker Compose)

### Start Default Cluster (1 Master + 4 Chunk/MR Nodes)
```bash
docker compose up --build -d
docker compose ps
```

### Verify Cluster Health
```bash
docker compose exec cli aegis-cli cluster-status
```
Expected: 4 nodes in `ALIVE` state, `0` dead nodes, `0` pending heal tasks.

### Scale Out Horizontally (Cloud Elasticity Test)
```bash
docker compose up -d --scale chunk=6
docker compose exec cli aegis-cli cluster-status
```
Expected: 6 `ALIVE` nodes visible within 2 seconds without restarting `master`.

---

## 5. Chaos, Failure & Benchmark Verification Procedures

### Test A — Node Crash & Self-Healing (`RF=3` Recovery)
```bash
# 1. Generate 10 MiB test file & upload
dd if=/dev/urandom of=/tmp/test10m.bin bs=1M count=10
docker compose exec cli aegis-cli put /tmp/test10m.bin /datasets/test10m.bin --rf 3

# 2. Verify stat shows 10/10 healthy chunks
docker compose exec cli aegis-cli stat /datasets/test10m.bin

# 3. Kill 1 ChunkServer abruptly
docker compose kill chunk-2

# 4. Watch healing complete within <= 15s
sleep 15
docker compose exec cli aegis-cli cluster-status
docker compose exec cli aegis-cli stat /datasets/test10m.bin

# 5. Download & verify byte-for-byte integrity
docker compose exec cli aegis-cli get /datasets/test10m.bin /tmp/out10m.bin
sha256sum /tmp/test10m.bin /tmp/out10m.bin
```

### Test B — Silent Disk Corruption (Bit-Rot Healing)
```bash
# Corrupt 64 bytes of a stored chunk inside chunk-1 volume
TARGET_BLK=$(docker compose exec chunk-1 sh -c 'ls /var/lib/aegis/chunks/*.blk | head -n 1')
docker compose exec chunk-1 dd if=/dev/zero of="$TARGET_BLK" bs=1 count=64 seek=128 conv=notrunc

# Either wait 30s for background scrubber OR trigger read immediately:
docker compose exec cli aegis-cli get /datasets/test10m.bin /tmp/out_after_rot.bin
sha256sum /tmp/test10m.bin /tmp/out_after_rot.bin

# Check quarantine directory & logs to confirm bit-rot was caught and healed
docker compose exec chunk-1 ls -la /var/lib/aegis/quarantine/
```

### Test C — MapReduce Speedup & Fault Tolerance
```bash
# Upload 50 MB text corpus & run 4-worker MapReduce
docker compose exec cli aegis-cli put /tmp/corpus50m.txt /mr-in/corpus.txt
time docker compose exec cli aegis-cli mr-run wordcount /mr-in/corpus.txt /mr-out/wc1 --reducers 2

# Inspect output written back to AegisFS
docker compose exec cli aegis-cli ls /mr-out/wc1
docker compose exec cli aegis-cli get /mr-out/wc1/part-00000 /tmp/wc_part0.txt
head -n 20 /tmp/wc_part0.txt
```

---

## 6. Common C Networking Pitfalls (Quick Troubleshooting)

- **Server crashes silently when client disconnects mid-stream:** Missing `signal(SIGPIPE, SIG_IGN)` at daemon `main()` startup or `MSG_NOSIGNAL` in `send()`.
- **`Address already in use` on rapid restart:** Ensure `setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, ...)` is called before `bind()`.
- **Random garbage in structs or CRC mismatch across nodes:** Uninitialized padding bytes in structs (`memset(&req, 0, sizeof(req))` before populating fields!).
- **Valgrind complains about reachable threads on exit:** Call `pool_destroy()` and `pthread_join()` on clean `SIGINT`/`SIGTERM` shutdown.
