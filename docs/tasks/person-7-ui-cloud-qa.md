# Role 7: Web Dashboard UI, Docker Chaos Lab, AWS EC2 & QA/Deck Lead (14.28%)

**Module Group:** D — Web UI, Build System, Docker Chaos Lab, AWS Cloud & E2E/Deck Lead  
**Branch:** `feat/p7-ui-cloud-aws`  
**Goal:** Build the C-served localhost Web Dashboard, maintain `Makefile` + Docker Compose (Chaos Lab), deploy to AWS EC2 (TLS + 2 laptops), automate the 6-scenario E2E verification, and assemble the 16-slide deck.

---

## 1. Exact Files Owned

| File | Exact Responsibilities |
| :--- | :--- |
| `Makefile` | Root C11 build (`all`, `asan`, `test-unit`, `docker-up`, `test-e2e`, `clean`) |
| `src/ui/ui_http.c` | Lightweight C HTTP/1.1 server thread (`:8081` on client-a, `:8082` on client-b) serving `src/ui/web/` static files + `/local/status`, `/local/files`, `/local/queue` JSON from P4/P5 `local.db` |
| `src/ui/web/index.html`, `app.js`, `styles.css` | Single-page Web Dashboard with 3 tabs: **Files** (shared + cached + `STALE_UNVERIFIED` badge), **Sync Center** (`ONLINE`/`OFFLINE` real Ping badge, `PENDING`/`SYNCED`/`CONFLICT` queue), **Overview / Replica Map** (3 Storage Nodes + `HEALTHY`/`DEGRADED` + timestamped repair log from P3 `:8080`) |
| `deploy/Dockerfile.coord`, `Dockerfile.storage`, `Dockerfile.client` | Minimal Debian/Alpine C11 multi-stage images |
| `deploy/docker-compose.yml` | 1 Coordinator (`:9000`, `:8080`) + 3 Storage Nodes (isolated volumes) + `client-a` (`:8081`) + `client-b` (`:8082`) on bridge network `aegisfs_net` |
| `deploy/aws/ec2-setup.sh`, `gen-tls.sh`, `vpc-security-groups.md` | Self-signed/CA OpenSSL cert generator, AWS EC2 setup (1 Coordinator + 3 Storage or budget single-EC2), Security Group rules |
| `tests/e2e/run_e2e.sh` | Automated script verifying Scenarios 1–5 (including real 300s `docker network disconnect` and `docker kill storage-2`) |

---

## 2. Dashboard Data Sources (Zero Fake Data!)

- **Local Client Endpoints (`ui_http.c` -> `local.db` + `state.c`):**
  - `GET /local/status` -> `{ client_id, state: "ONLINE"|"OFFLINE", pending_count, last_ping_ms }`
  - `GET /local/files` -> cached entries (`VALID` / `STALE_UNVERIFIED` / `INVALIDATED`)
  - `GET /local/queue` -> `pending_ops` (`PENDING`, `IN_FLIGHT`, `SYNCED`, `CONFLICT`, `conflict_note`)
- **Coordinator Endpoints (P3 `api_status.c` on `:8080`):**
  - Fetches `/api/status`, `/api/files`, `/api/nodes`, `/api/events` when online; if client is `OFFLINE`, Dashboard disables Coordinator panel cleanly while **local Files & Sync Center continue working offline**!

---

## 3. Day 1–5 Checklist

- **Day 1 AM:** Merge `Makefile` + directory structure during header freeze so all 7 compile immediately.
- **Day 1 PM:** Build `deploy/Dockerfile.*`, `deploy/docker-compose.yml` skeleton, and `src/ui/web/` layout (`Files`, `Sync Center`, `Replica Map`).
- **Day 2:** Implement `src/ui/ui_http.c` (`:8081` HTTP/JSON bridge reading `local.db` & `state_is_online`) and wire `app.js` to both `:8081/local/*` and P3's `:8080/api/*`.
- **Day 3 (Gate 1):** Boot full 6-container Compose cluster; run Scenario 1 (2 clients share) & Scenario 2 (real `docker network disconnect aegisfs_net client-a` for 300s) watching UI `OFFLINE` + `PENDING` states live.
- **Day 4 (Gate 2 + AWS):** Run full `tests/e2e/run_e2e.sh` (Scenarios 1–5); run `deploy/aws/gen-tls.sh` & deploy to AWS EC2 (`Scenario 6`) with 2 physical laptops over Internet, recording RTT, `MB/s`, and AWS cost.
- **Day 5:** Merge all 7 teammates' slides into the 16-slide deck, record 1080p backup demo video, write **Slides 1 & 14–16**, and lead 2 full rehearsals.

---

## 4. Presentation Slides Owned (Slides 1 & 14–16)

- **Slide 1 — Overview & Requirements:** Topic 6 goals, AFS+Coda architecture summary, 7-person equal split.
- **Slide 14 — Web Dashboard & Docker Chaos Lab:** Screenshots of `Files`, `Sync Center` (`OFFLINE`/`PENDING`/`CONFLICT`), and `Replica Map` during chaos runs.
- **Slide 15 — AWS EC2 Deployment & 6-Scenario Scorecard:** EC2/VPC/TLS diagram + measured RTT, throughput (`MB/s`), AWS cost & pass/fail matrix.
- **Slide 16 — Live Demo, Limitations & Future Work:** Live 2-client / 5-min offline / self-healing demo + honest limitations & Future Work.
