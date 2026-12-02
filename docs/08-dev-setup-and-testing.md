# 08 — Developer Setup, Build & 6-Scenario Verification (C11)

This runbook provides exact commands to install C11 dependencies (`gcc`, `libsqlite3`, `OpenSSL`), compile with ASan/Valgrind checks, boot the Docker Chaos Lab, deploy to AWS EC2, and run all **6 mandatory demo scenarios**.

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
| `make all` | Compile `aegis-coordinator`, `aegis-storage`, `aegis-client` with `-std=c11 -Wall -Wextra -Werror` | 0 warnings, binaries in `bin/` |
| `make asan` | Build with `-fsanitize=address,undefined -g -O1` | Catches memory leaks, UAF, buffer overflows |
| `make test-unit` | Compile & run all 6 unit test binaries under `tests/unit/` | 100% pass before any PR merge |
| `make docker-up` | Start 1 Coordinator + 3 Storage Nodes + Client A + Client B | All 6 containers healthy |
| `make test-e2e` | Execute `tests/e2e/run_e2e.sh` (Scenarios 1–5) | All 5 automated local scenarios pass |
| `make clean` | Remove `build/`, `bin/`, and temp artifacts | Clean repo |

---

## 3. Environment Variables Reference

| Variable | Default | Used By | Description |
| :--- | :--- | :--- | :--- |
| `AEGIS_COORD_HOST` | `127.0.0.1` | Client, Storage | Coordinator hostname/IP |
| `AEGIS_COORD_PORT` | `9000` | Coord, Client, Storage | Binary TCP RPC port |
| `AEGIS_CLIENT_ID` | `client-a` | Client | Unique client name (used in conflict filenames) |
| `AEGIS_DATA_DIR` | `./data` | Coord, Storage, Client | Data root (`coordinator.db`, `objects/`, `cache/` + `pending/`) |
| `AEGIS_NODE_ID` | `storage-1` | Storage | Unique Storage Node ID |
| `AEGIS_STORAGE_PORT` | `9101` | Storage | Storage Node TCP RPC port |
| `AEGIS_UI_PORT` | `8081` | Client / Coord | Localhost Web Dashboard HTTP port |
| `AEGIS_CLIENT_TOKEN` | *(empty locally)* | Coord, Client, Storage | Bearer token required on `OP_AUTH_HANDSHAKE` (mandatory on AWS) |
| `AEGIS_TLS_ENABLE` | `0` (`1` on AWS) | Coord, Client | Enable OpenSSL TLS wrapper over TCP |
| `AEGIS_TLS_CERT` / `KEY` / `CA` | *(paths)* | Coord, Client | TLS cert, key, and CA paths |

---

## 4. Local Docker Chaos Lab

```bash
docker compose -f deploy/docker-compose.yml up --build -d
docker compose -f deploy/docker-compose.yml ps
```

Open Web Dashboards:
- **Client A UI:** `http://localhost:8081`
- **Client B UI:** `http://localhost:8082`
- **Coordinator Replica & Repair Map:** `http://localhost:8080`

---

## 5. Verification Procedures (6 Mandatory Demo Scenarios)

### Scenario 1 — Two Clients Sharing + Cache vs. Server Benchmark
```bash
dd if=/dev/urandom of=/tmp/demo20m.bin bs=1M count=20
docker compose exec client-a aegis-client upload /tmp/demo20m.bin shared/demo20m.bin

# Cold download (fetches via Coordinator/Storage) vs Warm download (local cache/)
time docker compose exec client-b aegis-client download shared/demo20m.bin /tmp/b_cold.bin
time docker compose exec client-b aegis-client download shared/demo20m.bin /tmp/b_warm.bin
sha256sum /tmp/demo20m.bin /tmp/b_cold.bin /tmp/b_warm.bin
```

### Scenario 2 — Real 300-Second (5-Minute) Disconnection
```bash
docker compose exec client-a aegis-client upload /tmp/report_v1.txt report.txt
docker compose exec client-b aegis-client download report.txt /tmp/b_v1.txt

# Real network cut for 300 seconds
docker network disconnect aegisfs_net client-a
sleep 6   # OP_PING times out -> Client A transitions to OFFLINE

# Cached read (STALE_UNVERIFIED) + local queued uploads
docker compose exec client-a aegis-client download report.txt /tmp/a_cached.txt
docker compose exec client-a aegis-client upload /tmp/report_a_edit.txt report.txt
docker compose exec client-a aegis-client upload /tmp/offline_new.txt offline_notes.txt

# Restart Client A while offline -> verify PENDING queue survives in local.db
docker compose restart client-a
docker compose exec client-a aegis-client status
```

### Scenario 3 — Concurrent Edit Conflict + Reconnect Sync (at t >= 300s)
```bash
# Online Client B commits v2 while Client A is disconnected
docker compose exec client-b aegis-client upload /tmp/report_b_v2.txt report.txt

sleep 290
docker network connect aegisfs_net client-a
sleep 6
docker compose exec client-a aegis-client ls
docker compose exec client-b aegis-client ls
# Expected: offline_notes.txt synced, report.txt == v2, report.conflict-client-a-*.txt created!
```

### Scenario 4 — Storage Node Crash & `RF = 2` Self-Healing
```bash
docker compose kill storage-2
docker compose exec client-b aegis-client download --no-cache shared/demo20m.bin /tmp/b_failover.bin
sha256sum /tmp/demo20m.bin /tmp/b_failover.bin
sleep 15   # 3 missed heartbeats (~9-10s) + repair copy onto storage-3
# Check Coordinator /api/status or UI Replica Map -> RF=2 restored on storage-1 & storage-3
```

### Scenario 5 — Idempotent Retries & Coordinator Restart
```bash
docker compose restart coordinator
docker compose exec client-b aegis-client ls
```

### Scenario 6 — AWS EC2 Live Internet Run
```bash
export AEGIS_COORD_HOST="ec2-xx-xx-xx-xx.ap-southeast-1.compute.amazonaws.com"
export AEGIS_TLS_ENABLE=1
export AEGIS_TLS_CA="./deploy/aws/ca.crt"
export AEGIS_CLIENT_TOKEN="<team-token>"
./bin/aegis-client daemon --ui-port 8081
```
Record measured RTT (`ms`), throughput (`MB/s`), and actual AWS EC2/EBS cost for Day 5 slides.
