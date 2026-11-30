# AegisFS — Engineering Documentation Hub

**Project:** AegisFS — Self-Healing Distributed Storage System  
**Language & Stack:** C11, POSIX Threads (`pthreads`), TCP Sockets, Docker / Cloud VMs  
**Context:** Distributed Systems Midterm Project (USTH)  
**Team Size & Timeline:** 7 Engineers — 5 Days (Equal 14.28% Parallel Ownership)

---

## Document Directory

| # | Document | Purpose | Audience |
| :--- | :--- | :--- | :--- |
| 01 | [01-overview.md](./01-overview.md) | Project vision, scope, 5-day goals, deliverables, and acceptance criteria | All 7 members & evaluators |
| 02 | [02-system.md](./02-system.md) | System specification covering all 7 Distributed Systems pillars | All 7 members |
| 03 | [03-architecture.md](./03-architecture.md) | C codebase structure, core structs, binary RPC wire protocol, storage & cloud topology | All 7 members |
| 04 | [04-flow.md](./04-flow.md) | End-to-end execution flows & sequence diagrams (Write, Read, Self-Heal, MapReduce, Scale) | All 7 members |
| 05 | [05-rules.md](./05-rules.md) | Git workflow, C11 coding rules, interface freeze, testing & PR gates, slide standards | All 7 members |
| 06 | [06-tasks.md](./06-tasks.md) | Master 7-person parallel work split (14.28% each), 5-day schedule & slide matrix | All 7 members |
| 07 | [07-protocol-and-contracts.md](./07-protocol-and-contracts.md) | Exact field-by-field binary RPC payload structs & header contracts | All 7 members |
| 08 | [08-dev-setup-and-testing.md](./08-dev-setup-and-testing.md) | Environment setup, `Makefile` targets, Docker cluster boot & chaos test commands | All 7 members |
| 09 | [09-presentation-and-demo.md](./09-presentation-and-demo.md) | 16-slide deck blueprint, live demo terminal script & Q&A preparation | All 7 members |

### Individual Role Playbooks (`docs/tasks/`)

Each member has an autonomous execution spec detailing owned files, interfaces, tests, Day 1–5 checklist, and presentation slides:

1. **Person 1:** [Core Protocol, Networking & Communication](./tasks/person-1-communication.md) *(14.28%)*
2. **Person 2:** [Master Metadata & Namespace Scalability](./tasks/person-2-master-metadata.md) *(14.28%)*
3. **Person 3:** [ChunkServer Storage & Integrity Engine](./tasks/person-3-storage-engine.md) *(14.28%)*
4. **Person 4:** [Consistency, Replication & Quorum Manager](./tasks/person-4-consistency.md) *(14.28%)*
5. **Person 5:** [Heartbeat, Failure Detection & Self-Healing](./tasks/person-5-self-healing.md) *(14.28%)*
6. **Person 6:** [Parallel Computing & MapReduce Engine](./tasks/person-6-mapreduce.md) *(14.28%)*
7. **Person 7:** [Client CLI, Cloud Orchestration & QA Lead](./tasks/person-7-cloud-client-qa.md) *(14.28%)*

---

## 5-Day Execution Rhythm at a Glance

```text
Day 1 (AM) : [ALL 7] Freeze shared headers (aegis_types.h, aegis_proto.h) & Makefile
Day 1 (PM) : [PARALLEL] Scaffold modules + standalone unit tests against mocks
Day 2      : [PARALLEL] Core C implementation; P1 delivers libaegis_common by 14:00
Day 3      : [INTEGRATE] Milestone 1 — Master + ChunkServer + CLI put/get/ls in Docker
Day 4      : [INTEGRATE] Milestone 2 — Replication + Self-Healing + MapReduce + Chaos Tests
Day 5      : [FINALIZE] ASan/Valgrind verification, benchmarks, slide assembly & 2 rehearsals
```

---

## Quick Start for Any Team Member

1. Read [01-overview.md](./01-overview.md) and [05-rules.md](./05-rules.md) first (15 minutes).
2. Review [03-architecture.md](./03-architecture.md) to understand the frozen headers and binary RPC contract.
3. Open your dedicated playbook in `docs/tasks/` and create your feature branch (`feat/p<N>-<topic>`).
4. Never break the shared header contract without a team-wide announcement and PR approval.
