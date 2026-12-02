# 08 — Developer Setup, Build & 6-Scenario Chaos Verification

This runbook gives every team member exact commands to set up Go, Protocol Buffers, SQLite, Docker Compose, and AWS EC2, and to run the **6 mandatory verification scenarios** from `AegisFS-2.docx`.

---

## 1. Prerequisites & Local Toolchain

### Install Tools (Ubuntu / WSL2 / macOS)
- **Go `>= 1.22`**
- **Protocol Buffers compiler (`protoc`)** + Go gRPC plugins:
  ```bash
  go install google.golang.org/protobuf/cmd/protoc-gen-go@latest
  go install google.golang.org/grpc/cmd/protoc-gen-go-grpc@latest
  ```
- **Docker & Docker Compose v2**
- **SQLite CLI (`sqlite3`)** for inspecting `coordinator.db` and `local.db` during debugging.

> **SQLite Driver Note:** Prefer `modernc.org/sqlite` (pure Go, zero CGO headaches across Linux/Windows/Docker Alpine) or `github.com/mattn/go-sqlite3` (CGO enabled). Decide once in `go.mod` on Day 1.

---

## 2. Standard `Makefile` Targets

| Command | Purpose | Expected Result |
| :--- | :--- | :--- |
| `make proto` | Compile `proto/aegisfs.proto` -> `gen/aegisfspb/` | Clean regeneration with zero diff unless contract updated |
| `make build` | Compile `aegis-coordinator`, `aegis-storage`, `aegis-client` | Binaries in `bin/` |
| `make test` | Run `gofmt`, `go vet ./...`, and `go test -race ./...` | 100% pass, zero race warnings |
| `make docker-up` | Build & start 1 Coordinator + 3 Storage Nodes + Client A + Client B | All 6 containers healthy |
| `make test-e2e` | Run automated 6-scenario verification (`tests/e2e/run_e2e.sh`) | All 6 scenarios verified |

---

## 3. Environment Variables Reference

| Variable | Default | Used By | Description |
| :--- | :--- | :--- | :--- |
| `AEGIS_COORD_ADDR` | `localhost:50051` | Client | Coordinator gRPC address |
| `AEGIS_CLIENT_ID` | `client-a` | Client | Unique client ID (used in conflict filenames) |
| `AEGIS_DATA_DIR` | `./data` | Coord, Storage, Client | Directory for SQLite DBs / `objects/` / `cache/` + `pending/` |
| `AEGIS_NODE_ID` | `storage-1` | Storage | Unique Storage Node ID |
| `AEGIS_STORAGE_ADDR` | `storage-1:50061` | Storage | Advertised gRPC address for Coordinator |
| `AEGIS_UI_PORT` | `8081` | Client / Coord | Localhost Web Dashboard HTTP port |
| `AEGIS_CLIENT_TOKEN` | *(dev-only)* | Coord, Client | Bearer token required on gRPC calls (mandatory on AWS) |
| `AEGIS_TLS_CERT` / `KEY` / `CA` | *(optional locally)* | Coord, Client | TLS certificate paths (mandatory on AWS EC2) |

---

## 4. Running the Local Docker Cluster & Chaos Lab

### Boot Cluster (1 Coordinator + 3 Storage Nodes + 2 Clients)
```bash
docker compose -f deploy/docker-compose.yml up --build -d
docker compose -f deploy/docker-compose.yml ps
```

Open Web Dashboards:
- **Client A UI:** `http://localhost:8081` (Files, Sync Center, local cache/queue)
- **Client B UI:** `http://localhost:8082`
- **Coordinator Replica & Repair Map:** `http://localhost:8080`

---

## 5. Verification Procedures (6 Mandatory Demo Scenarios)

### Scenario 1 — Two Clients Sharing + Cache vs. Server Benchmark
```bash
# Client A uploads 20 MiB test file
dd if=/dev/urandom of=/tmp/demo20m.bin bs=1M count=20
docker compose exec client-a aegis-client upload /tmp/demo20m.bin shared/demo20m.bin

# Client B downloads (cold -> fetches via Coordinator/Storage)
time docker compose exec client-b aegis-client download shared/demo20m.bin /tmp/b_cold.bin

# Client B downloads again (warm -> served from local Venus cache)
time docker compose exec client-b aegis-client download shared/demo20m.bin /tmp/b_warm.bin

sha256sum /tmp/demo20m.bin /tmp/b_cold.bin /tmp/b_warm.bin
```

### Scenario 2 — Real 300-Second (5-Minute) Disconnection
```bash
# 1. Pre-cache report.txt v1 on both Client A and Client B
docker compose exec client-a aegis-client upload /tmp/report_v1.txt report.txt
docker compose exec client-b aegis-client download report.txt /tmp/b_v1.txt

# 2. Sever Client A's Docker network for 300 seconds (real network disconnect!)
docker network disconnect aegisfs_net client-a
sleep 6   # Ping times out -> Client A transitions to OFFLINE

# 3. Verify Client A still reads cached report.txt AND queues offline changes
docker compose exec client-a aegis-client download report.txt /tmp/a_cached.txt
docker compose exec client-a aegis-client upload /tmp/report_a_edit.txt report.txt
docker compose exec client-a aegis-client upload /tmp/offline_new.txt offline_notes.txt
docker compose exec client-a aegis-client status   # Shows OFFLINE + 2 PENDING ops

# 4. Restart Client A container while still offline -> verify PENDING queue survives!
docker compose restart client-a
docker compose exec client-a aegis-client status   # Still shows 2 PENDING ops
```

### Scenario 3 — Concurrent Edit Conflict + Reconnect Sync (at t >= 300s)
```bash
# While Client A is offline, online Client B updates report.txt -> commits v2
docker compose exec client-b aegis-client upload /tmp/report_b_v2.txt report.txt

# Wait until 300 seconds have elapsed, then reconnect Client A
sleep 290
docker network connect aegisfs_net client-a

# Wait a few seconds for Ping -> ONLINE -> FIFO Sync
sleep 6
docker compose exec client-a aegis-client ls
docker compose exec client-b aegis-client ls
# Expected:
#   - offline_notes.txt synced & visible on Client B!
#   - report.txt remains v2 (Client B's version)
#   - report.conflict-client-a-*.txt created & visible on both A and B!
```

### Scenario 4 — Storage Node Failure & `RF = 2` Self-Healing
```bash
# Kill storage-2 abruptly
docker compose kill storage-2

# Uncached client downloads file -> fails over cleanly to remaining replica
docker compose exec client-b aegis-client download --no-cache shared/demo20m.bin /tmp/b_failover.bin
sha256sum /tmp/demo20m.bin /tmp/b_failover.bin

# Wait ~12s for 3 missed heartbeats (OFFLINE) + Repair Worker copying to storage-3
sleep 15
# Check Coordinator /api/status or UI Replica Map -> RF=2 restored on storage-1 & storage-3!
```

### Scenario 5 — Idempotent Retries & Coordinator Restart Persistence
```bash
docker compose restart coordinator
docker compose exec client-b aegis-client ls   # All committed files & versions intact
```

### Scenario 6 — AWS EC2 Live Internet Run
```bash
# Run on Laptop A and Laptop B pointing to AWS EC2 Coordinator TLS endpoint:
export AEGIS_COORD_ADDR="ec2-xx-xx-xx-xx.ap-southeast-1.compute.amazonaws.com:50051"
export AEGIS_CLIENT_TOKEN="<team-token>"
export AEGIS_TLS_CA="./deploy/aws/ca.crt"
./bin/aegis-client daemon --ui-port 8081
```
Record measured RTT (`ms`), upload/download speed (`MB/s`), and EC2/EBS cost in `docs/09-presentation-and-demo.md`.
