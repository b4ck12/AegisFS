# 08 — Developer Setup, Build & 6-Scenario Verification (C11)

This runbook provides exact commands to install C11 dependencies (`gcc`, `libsqlite3`, `OpenSSL`), compile with ASan/UBSan checks, boot the Docker Chaos Lab, deploy to AWS EC2, observe live binary RPC traffic, and run all **6 demo scenarios**.

---

## 1. Prerequisites & Toolchain (Ubuntu / WSL2 / Debian)

```bash
sudo apt update && sudo apt install -y \
    build-essential gcc make gdb valgrind \
    libsqlite3-dev libssl-dev sqlite3 uuid-dev \
    docker.io docker-compose-v2 git
```

Verify toolchain:
```bash
gcc --version
sqlite3 --version
openssl version
docker compose version
```

---

## 2. Standard `Makefile` Targets

| Command | Purpose | Expected Result |
| :--- | :--- | :--- |
| `make check-headers` | Validate standalone C11 compilation of `include/*.h` | 0 warnings / 0 errors |
| `make all` | Compile `libaegis_common.a`, `aegis-coordinator`, `aegis-storage`, `aegis-client` (`-std=c11 -Wall -Wextra -Werror`) | 0 warnings, binaries in `bin/` |
| `make asan` | Build `bin/aegis-*-asan` + `build/test_ui_http` with `-fsanitize=address,undefined -g -O1` | Catches memory leaks, UAF, buffer overflows |
| `make test-unit` | Compile & run all **7** unit test binaries under `tests/unit/` | 100% pass before any PR merge |
| `make docker-up` | Start 1 Coordinator + 3 Storage Nodes + Client A + Client B | All 6 containers healthy |
| `make test-e2e` | Execute `tests/e2e/run_e2e.sh` (Scenarios 1–5, real `300s` offline) | All 5 automated local scenarios pass |
| `make test-e2e-fast` | Fast smoke run of `tests/e2e/run_e2e.sh --fast` (`15s` offline) | All 5 smoke scenarios pass |
| `make clean` | Remove `build/` and `bin/` | Clean repo |

---

## 3. Environment Variables Reference

| Variable | Default | Used By | Description |
| :--- | :--- | :--- | :--- |
| `AEGIS_COORD_HOST` | `127.0.0.1` | Client, Storage | Coordinator hostname/IP (`coordinator` in Docker, domain on AWS) |
| `AEGIS_COORD_PORT` / `AEGIS_PORT` | `9000` | Coord, Client, Storage | Binary TCP RPC port |
| `AEGIS_HTTP_PORT` | `8080` | Coordinator | Coordinator Telemetry HTTP/HTTPS JSON API port |
| `AEGIS_CLIENT_ID` | `client-a` | Client | Unique client name (used in auth & `.conflict-<client>-<ts>` names) |
| `AEGIS_DATA_DIR` | `./data` | Coord, Storage, Client | Data root (`coordinator.db`, `objects/`, `local.db` + `cache/` + `pending/`) |
| `AEGIS_NODE_ID` | `storage-1` | Storage | Unique Storage Node ID |
| `AEGIS_STORAGE_PORT` | `9101` | Storage | Storage Node TCP RPC port (`9101–9103`) |
| `AEGIS_UI_PORT` | `8081` | Client (`ui_http.c`) | Localhost Web Dashboard HTTP port |
| `AEGIS_CLIENT_TOKEN` | *(empty locally)* | Coord, Client, Storage | Bearer token required on `OP_AUTH_HANDSHAKE` and `:8080` (mandatory on AWS) |
| `AEGIS_TLS_ENABLED` / `AEGIS_TLS_ENABLE` | `0` (`1` on AWS) | Coord, Client, Storage | Enable OpenSSL `TLSv1.2+` wrapper over TCP |
| `AEGIS_TLS_CERT` / `KEY` / `CA` | *(paths)* | Coord, Client, Storage | TLS certificate, private key, and Root CA paths |

---

## 4. Local Docker Chaos Lab & Live RPC Observation

```bash
docker compose -f deploy/docker-compose.yml up --build -d
docker compose -f deploy/docker-compose.yml ps
```

Open Web Dashboards:
- **Client A UI:** `http://localhost:8081`
- **Client B UI:** `http://localhost:8082`
- **Coordinator Telemetry API:** `http://localhost:8080/api/status`

### How to Visually Prove Real Binary RPC During Evaluation
Evaluators should see actual RPC execution rather than only clicking UI buttons:
```bash
# Terminal 1: Stream live Coordinator + Storage RPC logs during the demo
docker compose -f deploy/docker-compose.yml logs -f coordinator storage-1

# Terminal 2: Stream Client A Ping/Watch/Sync logs
docker compose -f deploy/docker-compose.yml logs -f client-a

# Terminal 3 (Optional packet proof on Linux/Docker): Show raw :9000 binary frames ("AEGS" magic 0x41454753)
docker compose -f deploy/docker-compose.yml exec coordinator sh -c "ss -tnp | grep :9000 || netstat -tn | grep 9000"
```
- **In Web UI:** Point out the sidebar **`OP_PING HEARTBEAT`** sparkline (real 3s RPC probe), **`Cluster & Replicas -> Audit & Self-Healing Event Stream`** (real RPC events from `callbacks.c`), and browser DevTools Network header **`X-Aegis-Source: CACHE_HIT` (`0 RPC`)** vs **`DOWNLOADED` (`OP_DOWNLOAD_FILE` RPC)**.
- **In Unit Tests:** `make test-common` proves 32-byte header packing, CRC32 single-bit corruption rejection, and 200 KiB RPC frame streaming directly in C.

---

## 5. Verification Procedures (6 Demo Scenarios — Flat Logical Filenames Only)

> **Note:** Logical filenames MUST be flat (no `/` or `..`; e.g., `demo20m.bin`, `report.txt`). `aegis_validate_logical_name()` rejects paths containing slashes.

### Scenario 1 — Two Clients Sharing + Cache vs. Server Benchmark
```bash
docker compose -f deploy/docker-compose.yml exec client-a sh -c "dd if=/dev/urandom of=/tmp/demo20m.bin bs=1M count=20"
docker compose -f deploy/docker-compose.yml exec client-a aegis-client upload /tmp/demo20m.bin demo20m.bin

# Cold download (fetches via Coordinator/Storage RPC) vs Warm download (local cache/, 0 RPC)
time docker compose -f deploy/docker-compose.yml exec client-b aegis-client download demo20m.bin /tmp/b_cold.bin
time docker compose -f deploy/docker-compose.yml exec client-b aegis-client download demo20m.bin /tmp/b_warm.bin
sha256sum /tmp/demo20m.bin /tmp/b_cold.bin /tmp/b_warm.bin
```

### Scenario 2 — Real 300-Second (5-Minute) Disconnection
```bash
docker compose -f deploy/docker-compose.yml exec client-a aegis-client upload /tmp/report_v1.txt report.txt
docker compose -f deploy/docker-compose.yml exec client-b aegis-client download report.txt /tmp/b_v1.txt

# Real network cut for 300 seconds
docker network disconnect aegisfs_net client-a
sleep 6   # Real OP_PING times out -> Client A transitions to OFFLINE

# Cached read (STALE_UNVERIFIED) + local queued uploads
docker compose -f deploy/docker-compose.yml exec client-a aegis-client download report.txt /tmp/a_cached.txt
docker compose -f deploy/docker-compose.yml exec client-a aegis-client upload /tmp/report_a_edit.txt report.txt
docker compose -f deploy/docker-compose.yml exec client-a aegis-client upload /tmp/offline_new.txt offline_notes.txt

# Restart Client A while offline -> verify PENDING queue survives in local.db
docker compose -f deploy/docker-compose.yml restart client-a
docker compose -f deploy/docker-compose.yml exec client-a aegis-client status
```

### Scenario 3 — Concurrent Edit Conflict + Reconnect Sync (at `t >= 300s`)
```bash
# Online Client B commits v2 while Client A is disconnected
docker compose -f deploy/docker-compose.yml exec client-b aegis-client upload /tmp/report_b_v2.txt report.txt

sleep 290
docker network connect aegisfs_net client-a
sleep 6
docker compose -f deploy/docker-compose.yml exec client-a aegis-client ls
docker compose -f deploy/docker-compose.yml exec client-b aegis-client ls
# Expected: offline_notes.txt synced, report.txt == v2, report.conflict-client-a-*.txt created!
```

### Scenario 4 — Storage Node Crash & `RF = 2` Self-Healing
```bash
docker compose -f deploy/docker-compose.yml kill storage-2
docker compose -f deploy/docker-compose.yml exec client-b aegis-client download --no-cache demo20m.bin /tmp/b_failover.bin
sleep 15   # 3 missed heartbeats (~10s) + repair copy onto storage-3
# Check Coordinator /api/status or UI Replica Map -> RF=2 restored on storage-1 & storage-3
```

### Scenario 5 — Idempotent Retries & Coordinator Restart
```bash
docker compose -f deploy/docker-compose.yml restart coordinator
docker compose -f deploy/docker-compose.yml exec client-b aegis-client ls
```

### Scenario 6 — AWS EC2 Live Internet Run
```bash
export AEGIS_COORD_HOST="ec2-xx-xx-xx-xx.ap-southeast-1.compute.amazonaws.com"
export AEGIS_TLS_ENABLED=1
export AEGIS_TLS_CA="./deploy/aws/ca.crt"
export AEGIS_CLIENT_TOKEN="<team-token>"
./bin/aegis-client daemon --ui-port 8081
```
Record measured RTT (`ms`), throughput (`MB/s`), and actual AWS EC2/EBS cost (terminate all EC2 instances immediately after demo).
