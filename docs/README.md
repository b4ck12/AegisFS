# AegisFS 2.0 — Engineering Documentation Hub

**Project:** AegisFS 2.0 — AFS-Inspired High-Availability Distributed Filesystem with Offline Synchronization  
**Course:** `261ICT3012.L1` Midterm Group Project — Topic 6: *High-Availability Distributed Filesystem (AFS)* (USTH)  
**Language & Stack:** Go, gRPC + Protocol Buffers, SQLite, HTML/JS (or React) Web Dashboard, Docker Compose, AWS EC2  
**Team Size & Model:** 7 Engineers — Equal 14.28% Parallel Ownership (with Presentation Slides)

---

## Document Directory

| # | Document | Purpose | Audience |
| :--- | :--- | :--- | :--- |
| 01 | [01-overview.md](./01-overview.md) | Vision, official course requirements, `AegisFS-2.docx` scope, and 6 verification scenarios | All 7 members & evaluators |
| 02 | [02-system.md](./02-system.md) | AFS architecture (Vice/Venus, whole-file caching, callbacks, session semantics), Coda-style 5-min offline sync, `RF=2` self-healing & cloud design | All 7 members |
| 03 | [03-architecture.md](./03-architecture.md) | Go repository layout, module ownership, SQLite schemas, storage disk layout, Web UI, Docker & AWS EC2 topology | All 7 members |
| 04 | [04-flow.md](./04-flow.md) | End-to-end flows & Mermaid diagrams (Upload/Download, Callback Break, 300s Offline/Reconnect Sync, Conflict Handling, `RF=2` Self-Healing) | All 7 members |
| 05 | [05-rules.md](./05-rules.md) | `.proto` contract freeze, Go coding standards, Git workflow, SQLite transaction safety, testing gates & slide rules | All 7 members |
| 06 | [06-tasks.md](./06-tasks.md) | Master 7-person parallel work split (14.28% each), 6-milestone integration schedule & 16-slide allocation | All 7 members |
| 07 | [07-protocol-and-contracts.md](./07-protocol-and-contracts.md) | Full `aegisfs.proto` service & message contracts (Coordinator, Storage, Callback streaming, Heartbeats) | All 7 members |
| 08 | [08-dev-setup-and-testing.md](./08-dev-setup-and-testing.md) | Go/Protoc/Docker/AWS setup, build targets, 300s disconnect test, chaos kill & 6-scenario verification runbook | All 7 members |
| 09 | [09-presentation-and-demo.md](./09-presentation-and-demo.md) | 16-slide blueprint for all 7 speakers, live demo script (including 5-min offline & self-heal) & instructor Q&A prep | All 7 members |

### Individual Role Playbooks (`docs/tasks/`)

Each member owns an equal **14.28%** slice covering implementation, unit/integration tests, and presentation slides:

1. **Person 1:** [gRPC / Protobuf Contracts, Transport & Auth](./tasks/person-1-grpc-contracts.md) *(14.28%)*
2. **Person 2:** [Vice Coordinator, SQLite Metadata & Conflict Engine](./tasks/person-2-coordinator-metadata.md) *(14.28%)*
3. **Person 3:** [AFS Callback Streaming & Coordinator Sync API](./tasks/person-3-afs-callbacks.md) *(14.28%)*
4. **Person 4:** [Venus Client Cache & Online/Offline State Machine](./tasks/person-4-client-cache.md) *(14.28%)*
5. **Person 5:** [Venus Offline Queue, Reconnect Sync & CLI](./tasks/person-5-offline-sync.md) *(14.28%)*
6. **Person 6:** [Storage Nodes, RF=2 Replication & Self-Healing](./tasks/person-6-storage-healing.md) *(14.28%)*
7. **Person 7:** [Web Dashboard, Docker Chaos Lab, AWS & QA Lead](./tasks/person-7-ui-cloud-qa.md) *(14.28%)*

---

## Core References

- **Official Topic 6 Spec:** At least 2 clients sharing files through a node server, upload/download, continues operating during a 5-minute (300s) server disconnection and syncs upon reconnect, RPC-based communication.
- **Lecturer Reference (AFS):** GeeksforGeeks — *Andrew File System (AFS)* (`https://www.geeksforgeeks.org/operating-systems/andrew-file-system/`): Vice/Venus split, whole-file caching, callback promises & callback breaks, session (close-to-open) semantics.
- **Offline Sync Reference:** Kistler & Satyanarayanan, *Disconnected Operation in the Coda File System* (`https://doi.org/10.1145/121132.121166`).
- **Project Design Baseline:** `AegisFS-2.docx` (Roadmaps 1–6, Scope Freeze & 6 Demo Scenarios).
