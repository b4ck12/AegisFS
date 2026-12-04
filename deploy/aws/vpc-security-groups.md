# AWS EC2 Deployment & VPC Security Groups Guide (Scenario 6)

> **Recommended Region:** **Singapore (`ap-southeast-1`)** — ~35–50 ms RTT from Vietnam/USTH (vs. ~220 ms to `us-east-1`).

---

## 1. Deployment Topologies (Choose Based on Budget)

| Option | EC2 Instances | Fault Tolerance Proved | Approx. Cost (2–3 hrs demo) |
| :--- | :--- | :--- | :--- |
| **Option A — Multi-EC2 (Optimal)** | `1x t3.micro` Coordinator + `3x t3.micro` Storage Nodes (each with its own EBS volume) | True **machine-level** fault tolerance (stopping `storage-2` EC2 triggers `RF=2` self-healing onto `storage-3` EC2) | ~\$0.05–\$0.15 total (Free Tier eligible if under 750h/mo) |
| **Option B — Single-EC2 (Budget)** | `1x t3.small` or `t3.micro` running Coordinator + 3 Storage containers via Docker Compose | **Process/container** fault tolerance over real Internet TLS *(be honest in Slide 16: single VM does not prove machine-level HA)* | ~\$0.02–\$0.05 total |

---

## 2. Mandatory VPC Security Group Rules

### Security Group 1: `aegisfs-coord-sg` (Attached to Coordinator EC2)

| Direction | Port / Protocol | Source | Purpose |
| :--- | :--- | :--- | :--- |
| **Inbound** | `22 / TCP` (SSH) | **My IP only** (`<your-ip>/32`) | Admin SSH access |
| **Inbound** | `9000 / TCP` (Custom TCP) | **Team Laptop IPs** (or `0.0.0.0/0` **ONLY** when `AEGIS_TLS_ENABLE=1` + `AEGIS_CLIENT_TOKEN` are enabled) | Encrypted Binary RPC from Client A & Client B laptops |
| **Inbound** | `8080 / TCP` (Custom TCP) | **Team Laptop IPs** (with TLS + Bearer Token) | Coordinator Telemetry HTTP/JSON API for Web Dashboard |
| **Outbound** | All traffic | `0.0.0.0/0` (or `aegisfs-storage-sg` on `9101–9103`) | Replication RPCs to Storage Nodes & `apt` updates |

### Security Group 2: `aegisfs-storage-sg` (Attached to Storage Node EC2s)

| Direction | Port / Protocol | Source | Purpose |
| :--- | :--- | :--- | :--- |
| **Inbound** | `22 / TCP` (SSH) | **My IP only** (`<your-ip>/32`) | Admin SSH access |
| **Inbound** | `9101–9103 / TCP` | **`aegisfs-coord-sg` ONLY** (never `0.0.0.0/0`!) | Internal `OP_PUT_FILE` / `OP_GET_FILE` / `OP_DELETE_FILE` from Coordinator |
| **Outbound** | `9000 / TCP` | **`aegisfs-coord-sg`** (plus `443` for `apt` during setup) | 3-second `OP_STORAGE_HB` heartbeats to Coordinator |

> **Security Invariant:** Storage Node ports (`9101–9103`) MUST NEVER be exposed publicly to the Internet. All external traffic enters strictly through Coordinator port `9000` with OpenSSL TLS (`TLSv1.2+`) and `OP_AUTH_HANDSHAKE` bearer token verification.

---

## 3. Step-by-Step Launch & Measurement Checklist (For Slide 15)

1. **Launch EC2** in `ap-southeast-1` (Ubuntu Server 24.04 LTS, `t3.micro`, 8 GiB gp3 EBS).
2. **SSH into Coordinator EC2**, clone repo, and run:
   ```bash
   sudo ./deploy/aws/ec2-setup.sh --mode coordinator \
       --host <ec2-public-dns> --ip <ec2-public-ip>
   ```
3. **Copy `ca.crt` ONLY** (never `server.key` or `ca.key`!) to Laptop A and Laptop B:
   ```bash
   scp -i mykey.pem ubuntu@<ec2-public-dns>:/etc/aegisfs/certs/ca.crt ./ca.crt
   ```
4. **Record Real Numbers for Slide 15** (never fabricate metrics!):
   - **RTT Latency (`ms`):** `ping -c 10 <ec2-public-dns>` (record avg/p95 ms).
   - **Upload / Cold Download / Warm Cache Throughput (`MB/s`):**
     ```bash
     dd if=/dev/urandom of=/tmp/aws10m.bin bs=1M count=10
     time ./bin/aegis-client upload /tmp/aws10m.bin aws10m.bin
     time ./bin/aegis-client download aws10m.bin /tmp/b_cold.bin
     time ./bin/aegis-client download aws10m.bin /tmp/b_warm.bin
     sha256sum /tmp/aws10m.bin /tmp/b_cold.bin /tmp/b_warm.bin
     ```
   - **Actual Cost:** Screenshot AWS **Billing & Cost Management** after running the demo.
5. **Teardown Immediately After Testing:** Stop or Terminate all EC2 instances (and delete unattached EBS volumes) so charges stay near \$0.
