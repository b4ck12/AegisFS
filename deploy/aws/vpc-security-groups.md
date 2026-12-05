# AWS EC2 Deployment & VPC Security Groups Guide (Scenario 6)

> **Recommended Region:** **Singapore (`ap-southeast-1`)** — ~35–50 ms RTT from Vietnam/USTH (vs. ~220 ms to `us-east-1`).

---

## 1. Deployment Topologies (Choose Based on Budget)

| Option | EC2 Instances | Fault Tolerance Proved | Approx. Cost (2–3 hrs demo) |
| :--- | :--- | :--- | :--- |
| **Option A — Multi-EC2 (Optimal)** | `1x t3.micro` (Free Tier) or `t4g.nano` (ARM64, ~\$0.0053/hr) Coordinator + `3x` Storage Nodes, **all in the same AZ** (e.g. `ap-southeast-1a`) with `8 GiB gp3` EBS (`Delete on termination`) | True **machine-level** fault tolerance (stopping `storage-2` EC2 triggers `RF=2` self-healing onto `storage-3` EC2) + **\$0 intra-AZ replication traffic** | ~\$0.00–\$0.20 total for 3–4 hrs test/demo |
| **Option B — Single-EC2 (Budget)** | `1x t3.micro` running Coordinator + 3 Storage containers via Docker Compose | **Process/container** fault tolerance over real Internet TLS *(be honest in Slide 16: single VM does not prove machine-level HA)* | ~\$0.00–\$0.05 total |

> **Cost-Optimization Rules (FinOps):**
> - **NO NAT Gateway** (saves ~\$43/mo): place all 4 EC2s in Default Public Subnet and isolate Storage Nodes strictly via `aegisfs-storage-sg`.
> - **Same AZ (`ap-southeast-1a`):** zero cross-AZ data transfer fees between Coordinator and Storage Nodes.
> - **Zero Route 53 cost:** point your registered domain (e.g. `aegisfs.systems`) via free registrar DNS (`A` record -> Coordinator Public IP, no HTTP proxy on `:9000`) and issue a free **Let's Encrypt** TLS cert (`--letsencrypt`).
> - **Set an AWS Budget Alert at \$1.00/mo** and **Terminate** (not just Stop) instances immediately after testing.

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

1. **Launch 4 EC2 instances in the SAME AZ** (`ap-southeast-1a`, Ubuntu Server 24.04 LTS, `t3.micro` or `t4g.nano`, 8 GiB `gp3` EBS with `Delete on termination = true`).
2. **Point DNS `A` record** for `aegisfs.systems` -> Coordinator Public IPv4 (free registrar DNS or Cloudflare DNS-Only grey cloud; never proxy `:9000`).
3. **SSH into Coordinator EC2**, clone repo, and run (open TCP `80` temporarily during `certbot`, then close `80`):
   ```bash
   sudo ./deploy/aws/ec2-setup.sh --mode coordinator \
       --host aegisfs.systems --ip <coord-public-ip> --letsencrypt
   ```
   *(Or omit `--letsencrypt` to use `deploy/aws/gen-tls.sh` private CA and copy only `/etc/aegisfs/certs/ca.crt` to clients/storage.)*
4. **SSH into each of the 3 Storage EC2s** (`storage-1`, `storage-2`, `storage-3`) and run:
   ```bash
   sudo ./deploy/aws/ec2-setup.sh --mode storage \
       --node-id storage-1 --storage-ip <this-private-ip> \
       --coord-ip <coord-private-ip> --port 9101
   ```
   Copy `AEGIS_CLIENT_TOKEN` from Coordinator `/etc/aegisfs/coord.env` into `/etc/aegisfs/storage.env`, then start `./bin/aegis-storage`.
5. **Record Real Numbers for Slide 15** (never fabricate metrics!):
   - **RTT Latency (`ms`):** `ping -c 10 aegisfs.systems` (record avg/p95 ms).
   - **Upload / Cold Download / Warm Cache Throughput (`MB/s`):**
     ```bash
     dd if=/dev/urandom of=/tmp/aws10m.bin bs=1M count=10
     time ./bin/aegis-client upload /tmp/aws10m.bin aws10m.bin
     time ./bin/aegis-client download aws10m.bin /tmp/b_cold.bin
     time ./bin/aegis-client download aws10m.bin /tmp/b_warm.bin
     sha256sum /tmp/aws10m.bin /tmp/b_cold.bin /tmp/b_warm.bin
     ```
   - **Actual Cost:** Screenshot AWS **Billing & Cost Management** after running the demo.
6. **Teardown Immediately After Testing:** **Terminate** (not just Stop) all 4 EC2 instances and verify 0 remaining EBS volumes/Elastic IPs so charges stay near \$0.
