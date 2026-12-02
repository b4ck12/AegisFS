# AegisFS 2.0 — Engineering Documentation Hub

**Project:** AegisFS 2.0 — AFS-Inspired High-Availability Distributed Filesystem with Offline Synchronization  
**Course:** `261ICT3012.L1` Midterm Group Project — Topic 6: *High-Availability Distributed Filesystem (AFS)* (USTH)  
**Language & Stack:** **C (C11)**, POSIX Threads (`pthreads`), TCP Binary RPC Sockets, SQLite3 (`libsqlite3`), OpenSSL (`libcrypto`/`libssl` for SHA-256 & TLS), HTML/JS Web Dashboard, Docker Compose, AWS EC2  
**Team & Timeline:** **7 Engineers** — Equal **14.28%** Parallel Ownership — **5 Days**

---

## Document Directory

| # | Document | Purpose | Audience |
| :--- | :--- | :--- | :--- |
| 01 | [01-overview.md](./01-overview.md) | Vision, official course requirements, `AegisFS-2.docx` scope, 5-day goals & 6 demo scenarios | All 7 members & evaluators |
| 02 | [02-system.md](./02-system.md) | AFS architecture (Vice/Venus, whole-file caching, callbacks, session semantics), 300s offline sync, `RF=2` self-healing & AWS cloud | All 7 members |
| 03 | [03-architecture.md](./03-architecture.md) | C11 repository layout, exact file ownership, SQLite schemas, storage disk layout, Web UI, Docker & AWS topology | All 7 members |
| 04 | [04-flow.md](./04-flow.md) | End-to-end runtime flows & Mermaid diagrams (Upload `RF=2`, Cache/Failover Download, Callback Break, 300s Offline/Conflict, Self-Heal) | All 7 members |
| 05 | [05-rules.md](./05-rules.md) | Day-1 header freeze, C11 compiler/memory/lock rules, SQLite transaction safety, Git/PR gates & slide rules | All 7 members |
| 06 | [06-tasks.md](./06-tasks.md) | **Master 7-Person Parallel Plan (14.28% each)**: exact files, functions, **Day 1–5 schedule**, integration gates & 16-slide split | All 7 members |
| 07 | [07-protocol-and-contracts.md](./07-protocol-and-contracts.md) | Exact C11 binary RPC 32-byte frame header, opcodes, packed structs & streaming rules (`include/aegis_proto.h`) | All 7 members |
| 08 | [08-dev-setup-and-testing.md](./08-dev-setup-and-testing.md) | C11/WSL2/Docker/AWS setup, `Makefile` targets, ASan/Valgrind checks, 300s real disconnect & 6-scenario test commands | All 7 members |
| 09 | [09-presentation-and-demo.md](./09-presentation-and-demo.md) | 16-slide blueprint for all 7 speakers, live demo script & instructor Q&A prep | All 7 members |

### Individual Role Playbooks (`docs/tasks/`) — 7 Equal Parallel Roles (14.28% Each)

1. **Person 1:** [RPC Protocol, Networking, Security & Common Library](./tasks/person-1-rpc-contracts.md) *(14.28%)*
2. **Person 2:** [Vice Coordinator Core, SQLite Metadata & Conflict Engine](./tasks/person-2-coordinator-metadata.md) *(14.28%)*
3. **Person 3:** [AFS Callback Stream & Coordinator Telemetry API](./tasks/person-3-afs-callbacks.md) *(14.28%)*
4. **Person 4:** [Venus Client Cache & Online/Offline State Machine](./tasks/person-4-client-cache.md) *(14.28%)*
5. **Person 5:** [Venus Offline Queue, Reconnect Sync & CLI](./tasks/person-5-offline-sync.md) *(14.28%)*
6. **Person 6:** [Storage Nodes, RF=2 Replication & Self-Healing](./tasks/person-6-storage-healing.md) *(14.28%)*
7. **Person 7:** [Web Dashboard, Docker Chaos Lab, AWS & QA Lead](./tasks/person-7-ui-cloud-qa.md) *(14.28%)*

---

## Core References

- **Official Topic 6 Spec:** At least 2 clients sharing files through a node server, upload/download, continues working when losing connection to server for 5 minutes (300s) then reconnecting, RPC-based communications.
- **Lecturer Reference (AFS):** GeeksforGeeks — *Andrew File System (AFS)* (`https://www.geeksforgeeks.org/operating-systems/andrew-file-system/`).
- **Offline Sync Reference:** Kistler & Satyanarayanan, *Disconnected Operation in the Coda File System* (`https://doi.org/10.1145/121132.121166`).
- **Team Design Baseline:** `AegisFS-2.docx` + `TODO.md` (`Using C language`, `7 roles include slide for presentation`, `finish in 5 days`).
