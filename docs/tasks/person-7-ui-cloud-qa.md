# Role 7: Web Dashboard UI, Docker Chaos Lab, AWS EC2 & QA Lead (14.28%)

**Module Group:** D — UI, DevOps, Cloud Deployment & E2E QA  
**Branch:** `feat/p7-ui-cloud-aws`  
**Target:** Build the localhost Web Dashboard, manage `Makefile` + Docker Compose (Chaos Lab), deploy to AWS EC2 (TLS + 2 laptops), automate the 6-scenario E2E suite, and assemble the final presentation deck.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `ui/server.go` & `ui/web/*` | Localhost Web Dashboard (HTML/JS or React build): **Files**, **Sync Center** (`ONLINE`/`OFFLINE`/`PENDING`/`SYNCED`/`CONFLICT`), **Overview/Replica Map**, real repair/sync event log |
| `Makefile` | Root build, `proto`, `test`, `docker-up`, `test-e2e` targets |
| `deploy/Dockerfile.*` & `deploy/docker-compose.yml` | Container images + local 6-container cluster (`coordinator`, `storage-1..3` with separate volumes, `client-a`, `client-b`) |
| `deploy/aws/*` | EC2 setup script, TLS cert generator, VPC/Security Group guide (1 Coordinator EC2 + 3 Storage EC2 or budget single-EC2) |
| `tests/e2e/run_e2e.sh` | Automated verification for Scenarios 1–5 (2-client share, real 300s `docker network disconnect`, conflict, `docker kill storage-2`, restart persistence) |

---

## 2. Dashboard Views Required (`AegisFS-2.docx` Roadmap 05)

1. **Files & Cache View:** Shared server files + local `cache/` entries (clearly labeling `VALID`, `INVALIDATED`, or `STALE_UNVERIFIED` when offline).
2. **Sync Center:** Connection badge (`ONLINE` / `OFFLINE` driven strictly by real Ping state), persistent `PENDING` queue, `SYNCED` history, and `CONFLICT` alerts with both file links.
3. **Overview / Replica Map & Logs:** Live Storage Node health (`ONLINE` / `OFFLINE`), per-file replica placement across `storage-1..3`, `HEALTHY` / `DEGRADED` status, and timestamped repair/sync event feed from P3's API.

---

## 3. Staged Checklist

- **Stage 0:** Merge `Makefile` + initial `docker-compose.yml` skeleton after `.proto` freeze.
- **Stage 1 (Roadmaps 1–2):** Spin up Docker Compose (`coordinator`, `storage-1`, `client-a`, `client-b`) and build `ui/` skeleton reading local client SQLite/HTTP state.
- **Stage 2 (Roadmaps 3–4):** Expand Compose to 3 Storage Nodes, complete full Web Dashboard (`Files`, `Sync Center`, `Replica Map`, `Logs`), and write `tests/e2e/run_e2e.sh`.
- **Stage 3 (Roadmaps 5–6):** Deploy to AWS EC2 (TLS + token + Security Groups), test 2 physical laptops over Internet, record RTT/MB/s/cost, merge all 7 members' slides, record 1080p backup video, and run 2 rehearsals.

---

## 4. Presentation Slides Owned (Slides 1 & 14–16)

- **Slide 1 — Problem, Official Requirements & Team Ownership:** Topic 6 goals, AFS+Coda design summary, 7-person equal split.
- **Slide 14 — Web Dashboard & Docker Chaos Lab:** UI screenshots showing `OFFLINE` / `PENDING` / `CONFLICT` / `Replica Map` during chaos tests.
- **Slide 15 — AWS EC2 Cloud Deployment & 6-Scenario Scorecard:** AWS VPC/TLS architecture + actual latency, throughput (`MB/s`), AWS cost, and pass/fail scorecard.
- **Slide 16 — Live Demo, System Limitations & Q&A:** Live 2-client / 5-min offline / self-healing walkthrough + honest limits & Future Work.
