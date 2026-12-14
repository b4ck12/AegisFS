# AegisFS 2.0 — Complete Guide & Technical Documentation (Beginner to Deep Dive)

> **What is this document?** A complete, step-by-step guide to **AegisFS 2.0** — an AFS-inspired High-Availability Distributed Filesystem with 5-Minute Offline Synchronization written in pure **C11** (**21,504 lines** across `include/`, `src/`, `deploy/`, and `tests/`, including **16,082 lines** of production C/Web source & headers).  
> **Who is it for?** Structured from **zero prior knowledge** up to **deep code-level internals**: anyone can read Part I–II to understand the whole project clearly, while engineers and evaluators can follow Parts III–V down to exact 32-byte wire headers, SQLite transactions, mutex hierarchies, and line-by-line module walkthroughs.  
> **Course:** USTH Distributed Systems (`261ICT3012.L1`) — Midterm Group Project (Topic 6)  
> **Vietnamese Edition:** [DOC_VN.md](./DOC_VN.md)

---

## How to Read This Document

- **New to Distributed Systems or this project?** Read **Part I** (Sections 1–4) and **Part II** (Sections 5–6). You will understand every term, node, flow, and live demo scenario clearly.
- **Want to trace every feature straight to the code files?** Read **Section 5.0–5.6** (flowcharts & sequence diagrams labeled with exact `.c`/`.js` filenames) and **Part III** (Sections 7–8).
- **Want deep internals, SQLite schemas, security, build, deploy & tests?** Read **Part IV** (Sections 9–14) and **Part V** (Sections 15–19).

---

## Table of Contents

### Part I — Big Picture for Beginners
1. [What Is AegisFS 2.0? (Simple Explanation & Real-Life Analogy)](#1-what-is-aegisfs-20-simple-explanation--real-life-analogy)
2. [Beginner Glossary of Key Terms](#2-beginner-glossary-of-key-terms)
3. [System Architecture & Every Node Explained](#3-system-architecture--every-node-explained)
4. [Technology Stack & Academic/Practical Significance](#4-technology-stack--academicpractical-significance)

### Part II — How the System Works in Action (Flows & Demo)
5. [End-to-End Runtime Flows & Code-File Diagrams (Every Flow Mapped to Every File)](#5-end-to-end-runtime-flows--code-file-diagrams-every-flow-mapped-to-every-file)
   - [5.0 Master Code-to-Flow Map (All Project Source Files Connected)](#50-master-code-to-flow-map-all-project-source-files-connected)
   - [5.1 Cluster Bootstrap & Connection Authentication Flow](#51-cluster-bootstrap--connection-authentication-flow)
   - [5.2 File Upload, RF=2 Replication & AFS Callback Invalidation Flow](#52-file-upload-rf2-replication--afs-callback-invalidation-flow)
   - [5.3 File Download Flow (Local Cache vs. Failover & Bit-Rot Eviction)](#53-file-download-flow-local-cache-vs-failover--bit-rot-eviction)
   - [5.4 5-Minute (300s) Offline Operation, Restart, Rebase & Conflict Resolution UI Flow](#54-5-minute-300s-offline-operation-restart-rebase--conflict-resolution-ui-flow)
   - [5.5 Storage Heartbeats, Node Crash, Wiped-Disk Rejoin & RF=2 Self-Healing Flow](#55-storage-heartbeats-node-crash-wiped-disk-rejoin--rf2-self-healing-flow)
   - [5.6 Live Web Dashboard & Dual-Channel Telemetry Polling Flow](#56-live-web-dashboard--dual-channel-telemetry-polling-flow)
6. [How the Demo Works, UI Screen Guide & Visible RPC Proof](#6-how-the-demo-works-ui-screen-guide--visible-rpc-proof)
   - [6.0 Pre-Demo Interface Walkthrough & Making RPC Visible *(Do This Before Clicking Anything!)*](#60-pre-demo-interface-walkthrough--making-rpc-visible-do-this-before-clicking-anything)
   - [6.1 Mode A — Local 6-Container Docker Chaos Lab (Scenarios 1–5)](#61-mode-a--local-6-container-docker-chaos-lab-scenarios-15)
   - [6.2 Mode B — Multi-Laptop Cloud Demo on AWS EC2 (Scenario 6)](#62-mode-b--multi-laptop-cloud-demo-on-aws-ec2-scenario-6)
   - [6.3 Why This Demo Matters](#63-why-this-demo-matters)

### Part III — Project Map & How Files Connect
7. [Complete Project & Repository Directory Structure](#7-complete-project--repository-directory-structure)
8. [How Every File Connects & Works Together](#8-how-every-file-connects--works-together)
   - [8.1 Compile-Time Linking Graph](#81-compile-time-linking-graph)
   - [8.2 Runtime Inter-Module Handoff Matrix](#82-runtime-inter-module-handoff-matrix)
   - [8.3 Direct File-to-File Call Trees Inside Each Daemon](#83-direct-file-to-file-call-trees-inside-each-daemon)
   - [8.4 Cross-Process File Chains in 4 Real-World Scenarios](#84-cross-process-file-chains-in-4-real-world-scenarios)

### Part IV — Deep Technical Internals & Line-by-Line Code Walkthrough
9. [Data Storage: SQLite3 WAL Databases & On-Disk Layout](#9-data-storage-sqlite3-wal-databases--on-disk-layout)
10. [Binary TCP RPC Wire Protocol & Error Codes](#10-binary-tcp-rpc-wire-protocol--error-codes)
11. [Module-by-Module & Line-by-Line Code Walkthrough](#11-module-by-module--line-by-line-code-walkthrough)
    - [11.1 Shared Contract Headers (`include/`)](#111-shared-contract-headers-include)
    - [11.2 Common Static Library (`src/common/` → `libaegis_common.a`)](#112-common-static-library-srccommon--libaegis_commona)
    - [11.3 Vice Coordinator (`src/coordinator/` → `bin/aegis-coordinator`)](#113-vice-coordinator-srccoordinator--binaegis-coordinator)
    - [11.4 Storage Node (`src/storage/` → `bin/aegis-storage`)](#114-storage-node-srcstorage--binaegis-storage)
    - [11.5 Venus Client Agent (`src/client/` → `bin/aegis-client`)](#115-venus-client-agent-srcclient--binaegis-client)
    - [11.6 Localhost Web Dashboard & HTTP Bridge (`src/ui/`)](#116-localhost-web-dashboard--http-bridge-srcui)
12. [Concurrency Model, Lock Ordering & Crash/Memory Safety](#12-concurrency-model-lock-ordering--crashmemory-safety)
13. [Security Architecture & Threat Mitigations](#13-security-architecture--threat-mitigations)
14. [Edge Cases & Subtle Engineering Safeguards](#14-edge-cases--subtle-engineering-safeguards)

### Part V — Building, Deploying, Testing & Governance
15. [Build System (`Makefile`) & Environment Variables Reference](#15-build-system-makefile--environment-variables-reference)
16. [Deployment: Docker Chaos Lab & AWS EC2 Cloud (FinOps)](#16-deployment-docker-chaos-lab--aws-ec2-cloud-finops)
17. [Testing & Quality Assurance (Unit Tests + E2E Chaos Suite)](#17-testing--quality-assurance-unit-tests--e2e-chaos-suite)
18. [Observability, Logging & Live Telemetry Dashboard](#18-observability-logging--live-telemetry-dashboard)
19. [Known Limitations, Future Roadmap & 7-Person Team Governance](#19-known-limitations-future-roadmap--7-person-team-governance)

---

# Part I — Big Picture for Beginners

## 1. What Is AegisFS 2.0? (Simple Explanation & Real-Life Analogy)

Imagine you and a teammate collaborate on shared documents across separate laptops — like **Google Drive** or **Dropbox** — except the entire system is built from scratch in **C11** so it can survive both **5-minute Internet outages** and **storage server crashes or disk corruption** without losing a single byte.

### Think of AegisFS Like a Smart Library Network
- **Coordinator (The Head Librarian — "Vice"):** Maintains the master catalog (`coordinator.db`) recording every file's name, current version number, `SHA-256` fingerprint, and which warehouses currently hold copies. It does **not** hold the file bytes itself.
- **3 Storage Nodes (3 Independent Warehouses):** Each warehouse (`aegis-storage`) owns an isolated disk volume. Every file version is always written to **2 different warehouses** (`RF = 2`), leaving the 3rd warehouse ready as a standby spare.
- **Client Agents on Laptop A, B, C... (Personal Assistants — "Venus"):** Every laptop runs the exact same assistant binary (`aegis-client`) with its own local shelf (`cache/`), persistent outbox (`pending/`), and local browser dashboard (`http://localhost:8081`).
  - Once you download a file, your assistant keeps a verified copy on your local shelf (`cache/`). Next time you open it, you get it **instantly with zero network calls (`0 RPC`)**.
  - If Wi-Fi drops for **5 minutes (300 seconds)**, your assistant detects real `OP_PING` timeouts within 3–5 seconds, keeps all cached files readable (tagged `STALE_UNVERIFIED`), lets you **view, open, and edit even queued pending files offline**, and persists every upload/edit in your **outbox (`pending/` + `local.db`)** — even if you restart your machine!
  - When Wi-Fi returns, your assistant automatically sends your outbox in strict FIFO order (rebasing chained offline edits cleanly so they don't collide with themselves!). If another teammate updated the same file while you were disconnected, Coordinator **preserves your teammate's newer `v2` AND saves your offline edit as a separate conflict copy** (`report.conflict-client-a-<ts>.txt`) — then lets you resolve it side-by-side (`Keep Server Version`, `Keep My Version`, or `Save Merged`) right inside the Web UI.
  - If Warehouse #2 crashes or suffers disk corruption (*bit-rot*), downloads automatically fail over to Warehouse #1, and within ~10 seconds Coordinator automatically copies surviving files onto spare Warehouse #3 to restore `RF = 2`.

### The 5 Concrete Problems AegisFS 2.0 Solves
1. **Shared File Access Across Independent Clients (`2+`):** Upload, download, inspect, and edit files across independent laptops over LAN or encrypted TLS Internet links.
2. **Instant Local Reads + Automatic Callback Invalidation (AFS):** Serve verified cached files locally (`0 RPC`) while the Coordinator pushes real-time invalidations (`OP_EVENT_PUSH`) on remote commits and revalidates unchanged files on reconnect.
3. **Real 5-Minute (300-Second) Offline Survival:** Continue reading cached/pending files and queuing uploads/chained edits across real network partitions and process restarts.
4. **Zero-Data-Loss Concurrent Conflict Preservation + UI Resolution:** Never silently overwrite concurrent edits; keep both versions and offer a side-by-side visual merge/promote workflow.
5. **Storage Failure Tolerance & Self-Healing (`RF = 2`):** Survive node crashes and disk bit-rot with automatic failover, corrupt-replica eviction, wiped-disk reconciliation, and background `RF = 2` repair.

---

## 2. Beginner Glossary of Key Terms

| Term | Plain-English Meaning in AegisFS 2.0 |
| :--- | :--- |
| **DFS (Distributed Filesystem)** | A storage system spread across multiple networked machines that presents one shared file namespace to clients. |
| **AFS (Andrew File System)** | Classic distributed filesystem architecture introducing **Vice** (server), **Venus** (client agent), **whole-file caching**, and **callbacks**. |
| **Coda** | Successor to AFS adding **disconnected (offline) operation** and automatic reintegration upon reconnect. |
| **Coordinator (`Vice`)** | Central control-plane daemon (`aegis-coordinator`). Manages file metadata, version numbers, node health, conflicts, callbacks, and repair. |
| **Client Agent (`Venus`)** | Per-machine daemon/CLI (`aegis-client`) managing local whole-file cache, connectivity state, crash-safe outbox, FIFO syncer, and localhost Web UI (`:8081`). |
| **Storage Node** | One of 3 independent data servers (`aegis-storage`) holding immutable versioned file objects on isolated disks. |
| **RPC (Remote Procedure Call)** | Invoking operations over a network connection. AegisFS implements a custom **32-Byte Binary TCP RPC** protocol. |
| **Whole-File Cache (`cache/`)** | Storing entire downloaded files locally (`cache/<file_id>`) so repeat reads take `0` network RPCs. |
| **Callback Break (`OP_EVENT_PUSH`)** | Coordinator's server-pushed notification telling watching clients that another client updated a file, marking their local copy `INVALIDATED`. |
| **`STALE_UNVERIFIED`** | Warning state attached when reading cached or queued files while `OFFLINE` (readable locally, but freshness cannot be confirmed with Coordinator). Automatically revalidated back to `VALID` on reconnect if server SHA-256 is unchanged. |
| **Offline Queue (`pending/`)** | Crash-safe outbox (`pending/<op_id>` + SQLite `pending_ops`) holding `PENDING` uploads/updates across disconnects and restarts until acknowledged. |
| **`operation_id` & Idempotency** | Random `UUID v4` per upload. Retries carrying an already-committed `operation_id` return `OP_STATUS_DEDUP` without double-committing or bumping versions. |
| **`base_version` & Conflict Copy** | Optimistic version a client edited against (`0` for new files). If server moved ahead, server keeps its authoritative version and saves the stale edit as `<stem>.conflict-<client>-<ts>.<ext>`. |
| **Follow-up Rebase** | Automatic update of chained `PENDING` edits (`syncer_rebase_followups`) after an earlier queued edit commits or becomes a conflict copy, preventing spurious self-conflicts. |
| **`RF = 2` & Self-Healing** | Storing every version on **2 distinct Storage Nodes**. **Failover** switches reads to replica #2 immediately; **Self-Healing** repairs lost replicas onto standby node #3 after missed heartbeats (~10s). |
| **Bit-Rot Eviction** | Detecting silent disk corruption via SHA-256 mismatch on read, failing over cleanly to replica #2, and deleting the bad replica on both DB and Storage disk so repair heals it cleanly. |
| **Heartbeat (`OP_STORAGE_HB`)** | Periodic 3-second liveness pulse (plus startup/rejoin disk inventory) sent from each Storage Node to Coordinator. |
| **SQLite WAL Mode** | Embedded ACID database (`coordinator.db` / `local.db`) using Write-Ahead Logging for crash durability and non-blocking read telemetry. |
| **TLS (`TLSv1.2+`) & Bearer Token** | **TLS** encrypts TCP/HTTP traffic; **Bearer Token** authenticates RPC clients (`OP_AUTH_HANDSHAKE`) and HTTP telemetry (`Authorization: Bearer ...`) in constant time. |

---

## 3. System Architecture & Every Node Explained

```mermaid
flowchart TB
    subgraph ClientA["Client A (Venus Agent — aegis-client)"]
        UI_A["Local Web Dashboard (:8081)<br/>ui_http.c + index.html/app.js/styles.css"]
        THREADS_A["4 Daemon Threads:<br/>state_ping · state_watch · syncer · ui_http"]
        CLI_A["CLI Commands:<br/>upload · download · ls · status · sync"]
        STORE_A[("local.db (SQLite WAL)<br/>cache/ · pending/ · tmp/ · sync.lock")]
        UI_A <-->|"HTTP/JSON (/local/*)"| THREADS_A
        THREADS_A <--> STORE_A
        CLI_A <-->|"flock(sync.lock) + WAL"| STORE_A
    end

    subgraph ClientB["Client B, C... (Identical Architecture to Client A — Compact View)"]
        UI_B["Local Web Dashboard (:8082 / :8083...)"]
        THREADS_B["aegis-client B, C... (Venus)"]
        STORE_B[("Isolated local.db + cache/ + pending/")]
        UI_B <--> THREADS_B <--> STORE_B
    end

    subgraph ViceCluster["Vice Control Plane + Storage Tier"]
        COORD["aegis-coordinator<br/>:9000 Binary TCP RPC (32-worker pool)<br/>:8080 HTTP/JSON API (api_status.c)<br/>CallbackHub (per-subscriber writer threads)<br/>Repair Worker (3s scan loop)"]
        CDB[("coordinator.db (SQLite WAL)<br/>files · replicas · operations · storage_nodes")]
        COORD <--> CDB

        subgraph StorageTier["3 Independent Storage Nodes (Whole-File RF=2)"]
            S1["aegis-storage 1 (:9101)<br/>8-worker pool + 3s HB thread<br/>objects/{uuid}_v{ver}.dat"]
            S2["aegis-storage 2 (:9102)<br/>Isolated Disk Volume"]
            S3["aegis-storage 3 (:9103)<br/>Isolated Disk Volume"]
        end

        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_DELETE_FILE / OP_STORAGE_HB"| S1
        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_DELETE_FILE / OP_STORAGE_HB"| S2
        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_DELETE_FILE / OP_STORAGE_HB"| S3
    end

    THREADS_A <-->|"TCP Binary RPC (TLSv1.2+ & Token)<br/>OP_PING · UPLOAD · DOWNLOAD · WATCH_EVENTS"| COORD
    THREADS_B <-->|"TCP Binary RPC (TLSv1.2+ & Token)"| COORD
    UI_A -.->|"Browser Telemetry Poll (/api/*)"| COORD
    UI_B -.->|"Browser Telemetry Poll (/api/*)"| COORD
```

### Why Every Network Connection in This Architecture Exists

| Connection Link | Protocol & Port | Why It Exists (Design Rationale) |
| :--- | :--- | :--- |
| **`aegis-client` ↔ `aegis-coordinator`** | Custom **32B Binary TCP RPC** (`:9000`, TLSv1.2+ & Token) | Executes all file/metadata RPCs (`OP_PING`, `UPLOAD`, `DOWNLOAD`, `LIST`, `GET_VERSION`, `WATCH_EVENTS`) with strict framing, CRC32 validation, and flat 64 KiB streaming RAM. |
| **`aegis-coordinator` ↔ 3 Storage Nodes** | **32B Binary TCP RPC** (`:9101–9103` + `:9000` 3s HB) | Separates SQLite metadata (`Vice`) from raw bytes (`RF=2` across 3 disks) so Coordinator remains the single version/conflict judge and handles failover + repair transparently. |
| **Browser ↔ Client `ui_http.c`** | Localhost **HTTP/1.1 + JSON** (`127.0.0.1:8081`, `/local/*`) | Lives inside `aegis-client` with zero external CDNs so users can inspect `cache/`, edit queued files, and enqueue offline work 100% while `OFFLINE`. |
| **Browser → Coordinator `api_status.c`** | Read-only **HTTP/HTTPS JSON** (`:8080`, `/api/*`) | Queries `coordinator.db` in read-only mode + `callbacks.c` ring buffer so dashboards render live topology and `RF=2` placement without locking Coordinator RPC writes. |

### Node-by-Node Breakdown

> **Why can you add Client C, D...? ** All clients run the exact same `aegis-client` binary and differ only by `AEGIS_CLIENT_ID`, data volume (`AEGIS_DATA_DIR`), and localhost UI port (`AEGIS_UI_PORT`, only needed when multiple clients share one host). Coordinator's `CallbackHub` manages watchers in a dynamic linked list. Because each long-lived `OP_WATCH_EVENTS` stream currently holds 1 worker in Coordinator's 32-thread pool, up to ~15–20 concurrent daemon clients run comfortably without exhaustion.

| Node / Daemon | Plain Role | Internal C Modules | Ports (In / Out) | Threads & Storage | Behavior on Failure |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Coordinator (`aegis-coordinator`)** | **Head Librarian (Vice):** Metadata catalog, conflict arbiter, callback broadcaster, `RF=2` coordinator & repair driver. | `coord_main.c`, `coord_db.c`, `coord_service.c`, `callbacks.c`, `api_status.c`, `replication.c`, `repair.c` + `libaegis_common.a` | **In:** `:9000` Binary RPC (optional TLS), `:8080` HTTP/HTTPS JSON<br>**Out:** `:9101–9103` to Storage | Main `poll()` accept loop + `32`-worker pool (`256` queue) + HTTP API thread + Repair thread + 1 writer thread per watching client.<br>**Disk:** `coordinator.db` (WAL) + `tmp/`. | Clients detect `OP_PING` failure in `<= 5s`, flip `OFFLINE`, keep reading cached/pending files (`STALE_UNVERIFIED`), and queue new edits. On restart, SQLite WAL preserves all metadata & clients sync safely via `operation_id` dedup. |
| **Storage 1, 2, 3 (`aegis-storage`)** | **3 Independent Warehouses:** Immutable UUID-keyed whole-file object stores (`RF = 2`). | `storage_main.c`, `disk.c` + `libaegis_common.a` | **In:** `:9101`/`:9102`/`:9103` from Coordinator ONLY (blocked from Internet in AWS VPC)<br>**Out:** `:9000` 3s HB to Coordinator | Main `poll()` accept loop + `8`-worker pool (`64` queue) + `send_heartbeats` thread.<br>**Disk:** isolated volume `objects/<file_id>_v<ver>.dat` + `tmp/`. | **1 node dies:** Reads fail over transparently to survivor (0 errors). After ~10s (`10,000 ms`), Coordinator marks it `OFFLINE` and heals `RF=2` onto standby node #3.<br>**Wiped-disk rejoin:** Startup inventory removes phantom DB pointers *before* marking `ONLINE`. |
| **Client A, B, C... (`aegis-client`)** | **Personal Assistant (Venus):** Local whole-file cache, real connectivity probe, durable outbox, FIFO syncer, CLI + Browser UI. | `client_main.c`, `cache.c`, `state.c`, `offline_queue.c`, `syncer.c`, `ui_http.c` + `src/ui/web/*` + `libaegis_common.a` | **In:** `127.0.0.1:8081` (`:8082`) local Web UI & `/local/*`<br>**Out:** `:9000` Binary RPC (TLS+Token); browser polls `:8080` `/api/*` | 4 daemon threads: `state_ping_thread`, `state_watch_thread`, `syncer_thread`, `ui_http_thread`. CLI shares `local.db` via `flock(sync.lock)`.<br>**Disk:** `local.db` + `cache/` + `pending/` + `tmp/`. | **300s network cut:** Reads cache & pending edits (`STALE_UNVERIFIED`); queues edits (`PENDING`).<br>**Process crash/restart:** `local.db` + `pending/` survive; `syncer_recover_inflight()` resets interrupted `IN_FLIGHT` ops back to `PENDING`. |

---

## 4. Technology Stack & Academic/Practical Significance

| Layer | Technology | Exact Role | Why Chosen |
| :--- | :--- | :--- | :--- |
| **Core Language** | **C11** (`-Wall -Wextra -Werror -pedantic`) | All 3 daemons + `libaegis_common.a` | Mandatory course constraint (`TODO.md`); direct memory, socket, and `fsync()` control with zero GC pause or runtime bloat. |
| **Concurrency** | **POSIX Threads (`pthreads`)** + `poll()` + `flock()` | Bounded pools (`32`/`8`), background ping/watch/sync/repair/HTTP threads, CLI lock | Portable across Linux, WSL2, Docker, and ARM64 EC2 with clean shutdown via `pthread_join()`. |
| **Network Protocol** | **Custom 32-Byte Binary TCP RPC** + C HTTP/1.1 | Client↔Coordinator & Coordinator↔Storage RPCs + 64 KiB streaming + `:8080`/`:8081` JSON APIs | Avoids heavy C++ gRPC/Protobuf dependencies; enforces CRC32 frame checks and flat ~64 KiB RAM per stream up to 50 MiB. |
| **Metadata DB** | **SQLite3 (`libsqlite3`) WAL + JSON1** | `coordinator.db` & `local.db` | Embedded `BEGIN IMMEDIATE` transactions, crash recovery via WAL, and zero-lock read-only JSON telemetry. |
| **Crypto & Security** | **OpenSSL (`libssl`, `libcrypto`)** + CRC32 | `TLSv1.2+`, streaming EVP SHA-256, `RAND_bytes()` UUID v4, constant-time `CRYPTO_memcmp()` | Industry-standard cryptography available cleanly on Linux with zero unapproved third-party libraries. |
| **Web Dashboard** | **Zero-CDN Vanilla HTML5 / CSS3 / JS** + SVG | `src/ui/web/{index.html,app.js,styles.css}` | **Zero external CDNs** ensures 100% Web UI availability when physical Wi-Fi is switched off; zero npm build step. |
| **Build, QA & Cloud** | **GNU Make**, **ASan + UBSan**, **Docker Compose**, **AWS EC2** | Strict builds, 7 unit suites, 6-container Chaos Lab, Singapore EC2 cloud | Memory/UB verification + container and cloud VM fault-tolerance proof. |

### Academic Significance
AegisFS 2.0 unifies three foundational distributed systems architectures in one readable C11 implementation:
1. **AFS:** Vice/Venus split, whole-file caching, close-to-open session semantics, and callback breaks (`OP_WATCH_EVENTS`) with 5s polling fallback.
2. **Coda Disconnected Operation:** Real `OP_PING` connectivity transitions, `STALE_UNVERIFIED` offline reads, crash-durable outbox, chained-edit rebasing, and non-destructive conflict copies.
3. **GFS / HDFS Replication & Self-Healing:** Metadata/data plane separation, immutable UUID-keyed objects across 3 Storage Nodes (`RF = 2`), 3s heartbeats, read failover, bit-rot eviction, and autonomous repair.

---

# Part II — How the System Works in Action (Flows & Demo)

## 5. End-to-End Runtime Flows & Code-File Diagrams (Every Flow Mapped to Every File)

Every workflow below connects **what happens conceptually** to **the exact `.c`, `.js`, `.html`, and `.h` files** executing each step.

### 5.0 Master Code-to-Flow Map (All Project Source Files Connected)

```mermaid
flowchart TB
    subgraph WebUI["Web Browser (src/ui/web/)"]
        WEB["index.html + styles.css + app.js<br/>3-tab UI · Live SVG · RF=2 Matrix · Resolve Modal · 2s Poller"]
    end

    subgraph ClientProc["Client Daemon — bin/aegis-client (src/client/ + src/ui/)"]
        C_MAIN["client_main.c<br/>CLI upload/download/ls/sync + Boots 4 daemon threads"]
        C_UI["ui_http.c (:8081)<br/>Serves Web UI + /local/* JSON + Streaming up/down"]
        C_STATE["state.c<br/>3s OP_PING + OP_WATCH_EVENTS + 5s poll & STALE revalidate"]
        C_CACHE["cache.c<br/>local.db (cached_files) + cache/ + pending read-your-writes"]
        C_QUEUE["offline_queue.c<br/>Crash-safe pending/ staging + pending_ops table"]
        C_SYNC["syncer.c<br/>flock(sync.lock) + FIFO + rebase followups + Delete-After-Commit"]
    end

    subgraph CommonLib["Shared Static Library — build/libaegis_common.a (src/common/ + include/)"]
        COM["net.c (TCP/TLS + 64KiB Stream) · codec.c (32B Frame)<br/>crypto_hash.c (SHA-256/CRC32/UUID) · auth_config.c (Token/Env)<br/>threadpool.c (Worker Pools) · log.c (stderr Logger)"]
    end

    subgraph CoordProc["Coordinator Daemon — bin/aegis-coordinator (src/coordinator/)"]
        CO_MAIN["coord_main.c (:9000)<br/>SQLite WAL + 32-worker pool + poll() accept loop"]
        CO_SVC["coord_service.c<br/>17-opcode RPC router + TCP keepalive + Upload race retry"]
        CO_DB["coord_db.c<br/>SQLite WAL (coordinator.db) · Dedup · Conflict naming"]
        CO_CB["callbacks.c<br/>CallbackHub · Per-client OP_EVENT_PUSH · 200-event ring"]
        CO_API["api_status.c (:8080)<br/>Read-only SQLite JSON1 HTTP/HTTPS (/api/status, files, nodes, events)"]
        CO_REPL["replication.c<br/>RF=2 dual write · Failover read · Bit-rot eviction"]
        CO_REP["repair.c<br/>Heartbeats · Reverse reconcile · 3s RF=2 self-healing"]
    end

    subgraph StorageProc["3 Storage Daemons — bin/aegis-storage (src/storage/)"]
        ST_MAIN["storage_main.c (:9101..9103)<br/>8-worker PUT/GET/DELETE + 3s HB + Startup inventory"]
        ST_DISK["disk.c<br/>UUID_vN key guard · Atomic rename · Epoch-safe prune"]
    end

    WEB <-->|"HTTP /local/*"| C_UI
    WEB -.->|"HTTP /api/*"| CO_API
    C_MAIN --> C_UI
    C_MAIN --> C_STATE
    C_MAIN --> C_CACHE
    C_MAIN --> C_QUEUE
    C_MAIN --> C_SYNC
    C_UI --> C_STATE
    C_UI --> C_CACHE
    C_UI --> C_QUEUE
    C_STATE -->|"Invalidate / Revalidate / STALE"| C_CACHE
    C_STATE -->|"Wake sync_cond"| C_SYNC
    C_SYNC --> C_QUEUE
    C_SYNC --> C_CACHE

    C_STATE <-->|"TCP/TLS RPC"| COM
    C_CACHE <-->|"TCP/TLS RPC"| COM
    C_SYNC <-->|"TCP/TLS RPC"| COM
    COM <-->|"TCP/TLS :9000"| CO_MAIN

    CO_MAIN --> CO_SVC
    CO_MAIN --> CO_DB
    CO_MAIN --> CO_CB
    CO_MAIN --> CO_API
    CO_MAIN --> CO_REP
    CO_SVC --> CO_DB
    CO_SVC --> CO_REPL
    CO_SVC --> CO_CB
    CO_SVC --> CO_REP
    CO_API -->|"Read-only DB + Event Ring"| CO_DB
    CO_API --> CO_CB
    CO_REP --> CO_DB
    CO_REP --> CO_REPL
    CO_REP --> CO_CB

    CO_REPL <-->|"TCP RPC PUT/GET/DELETE"| ST_MAIN
    ST_MAIN -->|"3s OP_STORAGE_HB"| CO_SVC
    ST_MAIN --> ST_DISK
```

---

### 5.1 Cluster Bootstrap & Connection Authentication Flow

**In plain words:** At startup, Coordinator opens its SQLite WAL database and binds `:9000` (RPC) and `:8080` (HTTP telemetry). Each of the 3 Storage Nodes scans its disk and transmits its inventory to Coordinator *before* accepting writes. Finally, each Client opens `local.db`, starts its 4 daemon threads, and authenticates every connection via `OP_AUTH_HANDSHAKE`.

```mermaid
flowchart LR
    subgraph BootCoord["1. Coordinator Startup"]
        BC1["coord_main.c<br/>Loads env via auth_config.c<br/>Ignores SIGPIPE via net.c"] --> BC2["coord_db.c<br/>Opens coordinator.db (WAL)<br/>Creates 4 tables"]
        BC2 --> BC3["callbacks.c + api_status.c + repair.c<br/>Init CallbackHub · Start HTTP :8080<br/>Start 3s repair worker"]
        BC3 --> BC4["threadpool.c + net.c<br/>32-worker pool · Listen TCP/TLS :9000"]
    end

    subgraph BootStorage["2. 3 Storage Nodes Startup"]
        BS1["storage_main.c<br/>Loads env + Init disk.c"] --> BS2["disk.c + storage_main.c<br/>Scans objects/ dir<br/>Sends startup OP_STORAGE_HB first"]
        BS2 --> BS3["threadpool.c + storage_main.c<br/>8-worker pool :9101..9103<br/>Start 3s heartbeat thread"]
    end

    subgraph BootClient["3. Client Agent Startup"]
        BL1["client_main.c<br/>Loads env via auth_config.c"] --> BL2["cache.c + offline_queue.c<br/>Opens local.db (WAL)<br/>Creates cache/ pending/ tmp/"]
        BL2 --> BL3["client_main.c<br/>Launches 4 daemon threads:<br/>state_ping · state_watch<br/>syncer · ui_http (:8081)"]
    end

    subgraph AuthStep["4. Per-Connection Auth Handshake"]
        AU1["net.c (Client / Storage)<br/>Non-blocking net_connect() + TLSv1.2+<br/>Sends OP_AUTH_HANDSHAKE(token, id)"] --> AU2["coord_service.c + auth_config.c<br/>Constant-time CRYPTO_memcmp()<br/>Returns AEGIS_OK or ERR_UNAUTHORIZED"]
    end

    BS2 -->|"Auth + Inventory"| AU1
    BL3 -->|"OP_PING / OP_WATCH"| AU1
    AU2 -->|"Authorized RPC"| BC4
```

---

### 5.2 File Upload, RF=2 Replication & AFS Callback Invalidation Flow

**In plain words:** When Client A uploads a file, A stages it safely in `pending/` + `local.db`, then streams 64 KiB slices to Coordinator. Coordinator verifies SHA-256, persists the file onto **2 different Storage Nodes**, commits metadata atomically inside `BEGIN IMMEDIATE`, replies `COMMITTED` to A (which caches it, rebases any queued follow-ups, and unlinks `pending/<op_id>`), and pushes an AFS Callback invalidation to Client B.

#### Code-File Flow Diagram (Upload)
```mermaid
flowchart LR
    U1["app.js or client_main.c<br/>User initiates upload"] --> U2["ui_http.c (if Web UI)<br/>Enforces CSRF X-Aegis-UI: 1<br/>Streams body up to 50 MiB"]
    U2 --> U3["offline_queue.c<br/>Stages pending/{op_id}<br/>Inserts PENDING in local.db"]
    U3 -->|"Wakes sync_cond"| U4["syncer.c<br/>Acquires flock(sync.lock)<br/>Claims 1 FIFO op (IN_FLIGHT)"]
    U4 -->|"net.c + codec.c + crypto_hash.c<br/>OP_UPLOAD_START + 64 KiB stream"| U5["coord_service.c<br/>Drains stream to tmp/<br/>Verifies SHA-256"]
    U5 --> U6["coord_db.c<br/>prepare_upload()<br/>Checks op_id dedup & base_ver"]
    U6 --> U7["replication.c<br/>repl_write_rf2()<br/>Picks 2 distinct ONLINE nodes"]
    U7 -->|"OP_PUT_FILE_START x 2"| U8["storage_main.c + disk.c (S1 & S2)<br/>tmp -> fsync -> SHA-256 -> rename<br/>objects/{file_id}_v{ver}.dat"]
    U8 -->|"2 ACKs"| U9["coord_db.c<br/>commit_upload() (BEGIN IMMEDIATE)<br/>Upserts files + replicas + operations"]
    U9 -->|"OP_UPLOAD_RESULT COMMITTED"| U10["syncer.c + cache.c (Client A)<br/>Caches VALID · Rebases followups<br/>Marks SYNCED · Unlinks pending/{op_id}"]
    U9 -->|"cb_broadcast_event()"| U11["callbacks.c<br/>Pushes OP_EVENT_PUSH via writer thread<br/>Filters Client A · Logs 200-event ring"]
    U11 -->|"TCP Push"| U12["state.c + cache.c (Client B)<br/>Receives EVENT_FILE_UPDATED<br/>Marks cached copy INVALIDATED"]
```

#### Detailed Sequence Diagram (With Source Files)
```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A<br/>(offline_queue.c · syncer.c · cache.c)
    participant CO as Coordinator<br/>(coord_service.c · coord_db.c · replication.c · callbacks.c)
    participant S1 as Storage 1<br/>(storage_main.c · disk.c)
    participant S2 as Storage 2<br/>(storage_main.c · disk.c)
    participant CB as Client B<br/>(state.c · cache.c)

    CA->>CA: [offline_queue.c] Stage to pending/{op_id} + insert pending_ops(PENDING) in local.db
    CA->>CO: [syncer.c -> net.c] TCP/TLS + OP_AUTH_HANDSHAKE(token, "client-a")
    CO-->>CA: [coord_service.c + auth_config.c] OP_AUTH_HANDSHAKE(AEGIS_OK)
    CA->>CO: [syncer.c -> net.c] OP_UPLOAD_START + N x OP_DATA_CHUNK (64 KiB) + OP_DATA_END
    CO->>CO: [coord_service.c] Drain stream into tmp/upload_{uuid}.tmp & verify SHA-256
    CO->>CO: [coord_db.c] coord_db_prepare_upload() check operation_id dedup & base_version
    CO->>S1: [replication.c] OP_PUT_FILE_START({file_id}_v{ver}) + stream
    CO->>S2: [replication.c] OP_PUT_FILE_START({file_id}_v{ver}) + stream
    S1->>S1: [disk.c] tmp/put-XXXXXX -> fsync -> SHA-256 -> rename(objects/{key}.dat) -> dir fsync
    S2->>S2: [disk.c] tmp/put-XXXXXX -> fsync -> SHA-256 -> rename(objects/{key}.dat) -> dir fsync
    S1-->>CO: [storage_main.c] ACK (verified 65B SHA-256)
    S2-->>CO: [storage_main.c] ACK (verified 65B SHA-256)
    CO->>CO: [coord_db.c] coord_db_commit_upload() inside BEGIN IMMEDIATE tx<br/>(re-check dedup + base_version -> upsert files + replicas + operations -> COMMIT)
    CO-->>CA: [coord_service.c] OP_UPLOAD_RESULT(OP_STATUS_COMMITTED, committed_file)
    CA->>CA: [syncer.c + cache.c] cache_put_local(VALID) -> rebase followups -> SYNCED -> unlink(pending/{op_id})
    CO-->>CB: [callbacks.c] OP_EVENT_PUSH(EVENT_FILE_UPDATED) via CB writer thread
    CB->>CB: [state.c -> cache.c] cache_invalidate_by_id(file_id, new_ver) -> INVALIDATED
```

> **Concurrent Race Safeguard:** If two online clients upload the same file simultaneously, the runner-up hits `AEGIS_ERR_CONFLICT_RETRY` inside `coord_db_commit_upload()` ([coord_db.c](file:///D:/LT/AegisFS/src/coordinator/coord_db.c#L701-L967)) and [coord_service.c](file:///D:/LT/AegisFS/src/coordinator/coord_service.c#L200-L240) automatically re-replicates under a fresh conflict UUID so neither write is lost.

---

### 5.3 File Download Flow (Local Cache vs. Failover & Bit-Rot Eviction)

**In plain words:** When Client B reads a file while online, [cache.c](file:///D:/LT/AegisFS/src/client/cache.c#L795-L824) first checks whether a newer local queued edit exists in `pending_ops` (when `!no_cache` — read-your-own-writes), then checks `cache/` for a `VALID` SHA-256-verified copy (`0 RPC` hit). Otherwise, B requests the file from Coordinator, where [replication.c](file:///D:/LT/AegisFS/src/coordinator/replication.c#L691-L777) fetches from Storage 1 into a temp file first, automatically fails over to Storage 2 on timeout or SHA-256 mismatch (*bit-rot*), and runs `evict_corrupt_replica()` so Storage 1's bad copy is wiped and healed later.

#### Code-File Flow Diagram (Download)
```mermaid
flowchart LR
    D1["app.js or client_main.c<br/>Requests download (optional --no-cache)"] --> D2["ui_http.c (if Web UI)<br/>GET /local/download"]
    D2 --> D3["cache.c<br/>cache_read_file()<br/>Checks pending_ops, local.db & SHA-256"]
    D3 -->|"ONLINE + !no_cache + (pending or VALID cache)<br/>(0 network RPCs)"| D4["cache.c -> ui_http.c / CLI<br/>Copies locally -> CACHE_HIT"]
    D3 -->|"Miss / INVALIDATED / --no-cache"| D5["cache.c -> net.c<br/>Sends OP_DOWNLOAD_FILE"]
    D5 --> D6["coord_service.c + coord_db.c<br/>Fetches expected_sha256 + replica list<br/>Replies OP_DOWNLOAD_META"]
    D6 --> D7["replication.c<br/>repl_read_failover() -> repl_fetch_verified()<br/>Stages into tmp/read-XXXXXX first"]
    D7 -->|"Try S1 (OP_GET_FILE)"| D8["storage_main.c (Storage 1)<br/>Streams objects/{key}.dat"]
    D8 -->|"Timeout OR SHA-256 mismatch (Bit-Rot)"| D9["replication.c<br/>evict_corrupt_replica() deletes DB row + OP_DELETE_FILE S1<br/>Fails over to Storage 2"]
    D9 --> D10["storage_main.c (Storage 2)<br/>Streams verified replica"]
    D8 -->|"SHA-256 match"| D11["replication.c -> net.c<br/>Streams clean bytes to Client B"]
    D10 --> D11
    D11 --> D12["cache.c -> ui_http.c / CLI<br/>Verifies SHA-256 -> Stores VALID cache<br/>Returns DOWNLOADED"]
```

#### Detailed Sequence Diagram (With Source Files)
```mermaid
sequenceDiagram
    autonumber
    participant CB as Client B<br/>(ui_http.c · cache.c)
    participant CO as Coordinator<br/>(coord_service.c · coord_db.c · replication.c)
    participant S1 as Storage 1 (Primary)<br/>(storage_main.c · disk.c)
    participant S2 as Storage 2 (Replica 2)<br/>(storage_main.c · disk.c)

    CB->>CB: [cache.c] cache_read_file(name, no_cache)
    alt ONLINE & !no_cache & (pending_op or VALID cache matches SHA-256)
        CB->>CB: [cache.c] copy_file_atomic(local -> dest) [0 RPCs, CACHE_HIT]
    else Cache miss, INVALIDATED, or --no-cache
        CB->>CO: [cache.c -> net.c] OP_DOWNLOAD_FILE(name)
        CO->>CO: [coord_service.c + coord_db.c] coord_db_get_file() -> verify health != UNAVAILABLE
        CO-->>CB: [coord_service.c] OP_DOWNLOAD_META(aegis_file_meta_t)
        CO->>S1: [replication.c] OP_GET_FILE({file_id}_v{ver})
        alt S1 succeeds & SHA-256 matches expected
            S1-->>CO: [storage_main.c] Stream -> tmp/read-XXXXXX
        else S1 times out OR SHA-256 mismatch (bit-rot!)
            Note over CO,S1: [replication.c] On hash mismatch evict_corrupt_replica() deletes DB row + OP_DELETE_FILE on S1
            CO->>S2: [replication.c] Failover OP_GET_FILE({file_id}_v{ver})
            S2-->>CO: [storage_main.c] Verified stream -> tmp/read-XXXXXX
        end
        CO-->>CB: [replication.c -> net.c] Stream OP_DATA_CHUNK + OP_DATA_END
        CB->>CB: [cache.c] Verify SHA-256 -> cache_put_local(VALID) -> copy to dest [DOWNLOADED]
    end
```

---

### 5.4 5-Minute (300s) Offline Operation, Restart, Rebase & Conflict Resolution UI Flow

**In plain words:** Both A and B cache `report.txt v1`. Client A's network is cut for 300s. Within 3–5s, [state.c](file:///D:/LT/AegisFS/src/client/state.c#L142-L173) flips A to `OFFLINE` and [cache.c](file:///D:/LT/AegisFS/src/client/cache.c#L620-L633) marks entries `STALE_UNVERIFIED`. Even while offline, users can view, open, and edit queued pending files in the Web UI ([app.js](file:///D:/LT/AegisFS/src/ui/web/app.js#L279-L360)), and [offline_queue.c](file:///D:/LT/AegisFS/src/client/offline_queue.c) persists edits safely across restarts. While A is down, Client B uploads `report.txt v2`. When A reconnects at 300s:
1. [state.c](file:///D:/LT/AegisFS/src/client/state.c#L195-L272) runs `state_poll_versions_once()`, automatically revalidating unchanged `STALE_UNVERIFIED` files back to `VALID` and invalidating files whose server SHA-256 changed!
2. [syncer.c](file:///D:/LT/AegisFS/src/client/syncer.c#L830-L953) acquires `flock(sync.lock)` and replays ops FIFO: `report.txt` hits a conflict (`base_ver 1 != cur_ver 2`), so Coordinator preserves `v2` and creates `report.conflict-client-a-{ts}.txt`. `syncer_rebase_followups()` ([syncer.c](file:///D:/LT/AegisFS/src/client/syncer.c#L781-L828)) automatically rebases any follow-up queued offline edits so chained edits sync cleanly without bogus self-conflicts.
3. In the Web UI, the **Conflict Resolution Modal** ([app.js](file:///D:/LT/AegisFS/src/ui/web/app.js#L1435-L1623)) displays Server vs. Conflict Copy side-by-side (`Keep Server Version`, `Keep My Version`, or `Save Merged`).

#### Code-File Flow Diagram (Offline, Rebase & Conflict)
```mermaid
flowchart LR
    O1["state.c (3s OP_PING)<br/>net_connect() 2000 ms timeout<br/>state_set_online(false)"] --> O2["cache.c<br/>Marks all cached entries:<br/>STALE_UNVERIFIED"]
    O2 --> O3["ui_http.c + app.js / client_main.c<br/>Reads cached & pending files offline<br/>Edits report.txt + chained edits"]
    O3 --> O4["offline_queue.c<br/>Persists pending/{op_id}<br/>+ pending_ops(PENDING) in local.db<br/>Survives client restarts"]
    O4 -->|"Reconnect at t >= 300s<br/>state.c broadcasts sync_cond"| O5["syncer.c<br/>flock(sync.lock) -> recover_inflight()<br/>+ state.c revalidates unchanged cache"]
    O5 -->|"Uploads op1 report.txt (base_ver=1)"| O6["coord_service.c + coord_db.c<br/>Detects cur_ver=2 != base_ver=1<br/>Formats report.conflict-client-a-{ts}.txt"]
    O6 --> O7["replication.c + storage_main.c + disk.c<br/>Replicates conflict file to 2 Storage Nodes<br/>Commits OP_STATUS_CONFLICT in SQLite"]
    O7 -->|"OP_UPLOAD_RESULT CONFLICT"| O8["syncer.c + cache.c<br/>Caches conflict copy + Pulls latest v2<br/>Rebases followups · Unlinks pending/{op_id}"]
    O8 --> O9["ui_http.c -> app.js<br/>Side-by-side Resolve Conflict Modal<br/>Keep Server / Keep Mine / Save Merged"]
```

#### Detailed Sequence Diagram (With Source Files)
```mermaid
sequenceDiagram
    autonumber
    participant CA as Client A (Disconnected 300s)<br/>(state.c · cache.c · offline_queue.c · syncer.c)
    participant CO as Coordinator<br/>(coord_service.c · coord_db.c · replication.c)
    participant CB as Client B (Online)<br/>(syncer.c · cache.c)

    Note over CA,CB: Both cached report.txt v1
    Note over CA: Real network cut (docker network disconnect / Wi-Fi OFF)
    loop [state.c] state_ping_thread every 3s
        CA->>CO: [state.c -> net.c] OP_PING (2000 ms timeout)
        CO--xCA: Connect/timeout error
        CA->>CA: [state.c -> cache.c] state_set_online(false) -> cache_mark_all_stale_unverified()
    end
    Note over CA: [cache.c + app.js] Open/edit cached & pending files offline (STALE_UNVERIFIED)<br/>Uncached files return ERR_UNAVAILABLE_OFFLINE
    Note over CA: [offline_queue.c] Edit report.txt (base_ver=1) + Create offline_notes.txt (base_ver=0)<br/>Both staged in pending/{op_id} + local.db (PENDING)
    Note over CA: [client_main.c] Client A restarts -> pending/ + local.db survive intact!
    CB->>CO: [syncer.c -> coord_db.c] Upload report.txt (base_ver=1) -> COMMITTED as v2!
    Note over CA: t >= 300s -> Network reconnected!
    CA->>CO: [state.c] OP_PING -> AEGIS_OK! state_set_online(true) -> broadcast sync_cond
    par Reconcile, Revalidate & Watch Re-Subscribe
        CA->>CO: [state.c] state_poll_versions_once() (VALID if unchanged else INVALIDATED) + OP_WATCH_EVENTS
    and FIFO Queue Replay & Follow-Up Rebase
        CA->>CO: [syncer.c] Locks sync.lock -> recover_inflight() -> claims FIFO op1 (report.txt, base_ver=1)
        CO->>CO: [coord_db.c] BEGIN IMMEDIATE base_ver(1) != cur_ver(2) -> OP_STATUS_CONFLICT!<br/>Keep report.txt v2 and save A's bytes as report.conflict-client-a-{ts}.txt
        CO-->>CA: [coord_service.c] OP_UPLOAD_RESULT(CONFLICT, committed=v2, conflict_copy)
        CA->>CA: [syncer.c + cache.c] Cache conflict + Pull report.txt v2 + Rebase followups<br/>Mark CONFLICT + conflict_note -> unlink(pending/{op_id_1})
        CA->>CO: [syncer.c] Claims FIFO op2 (offline_notes.txt, base_ver=0)
        CO-->>CA: [coord_service.c] OP_UPLOAD_RESULT(COMMITTED, offline_notes.txt v1)
        CA->>CA: [syncer.c + cache.c] cache_put_local(v1) -> mark SYNCED -> unlink(pending/{op_id_2})
    end
```

---

### 5.5 Storage Heartbeats, Node Crash, Wiped-Disk Rejoin & RF=2 Self-Healing Flow

**In plain words:** Every 3 seconds, all 3 Storage Nodes run `send_heartbeats()` in [storage_main.c](file:///D:/LT/AegisFS/src/storage/storage_main.c#L428-L447) to send `OP_STORAGE_HB` to the Coordinator. On startup or rejoin, each node sends its disk inventory first so [repair.c](file:///D:/LT/AegisFS/src/coordinator/repair.c#L50-L349) can delete phantom DB entries (wiped disk) or instruct [disk.c](file:///D:/LT/AegisFS/src/storage/disk.c#L318-L321) to prune obsolete extra copies safely via `publish_epoch`. If a node is silent past `10,000 ms`, `coord_repair_thread` marks it `OFFLINE`, marks affected files `DEGRADED`, calls [replication.c](file:///D:/LT/AegisFS/src/coordinator/replication.c) to copy each degraded file onto standby node #3, commits `HEALTHY` inside `publish_repair()`, and records `EVENT_REPAIR_DONE`.

```mermaid
flowchart LR
    subgraph NormalHB["Path 1: Routine Heartbeats & Wiped-Disk Rejoin"]
        R1["storage_main.c + disk.c<br/>Startup disk scan (32,759 keys/batch)<br/>+ 3s OP_STORAGE_HB loop"] --> R2["coord_service.c -> repair.c<br/>repair_handle_heartbeat()<br/>Reverse-reconciles phantom DB rows"]
        R2 --> R3["replication.c<br/>repl_snapshot_active_keys()<br/>Protects active in-flight writes"]
        R3 --> R4["coord_db.c -> repair.c<br/>Marks node ONLINE · Lists safe prunes<br/>Replies OP_STORAGE_HB_RESP"]
        R4 --> R5["storage_main.c -> disk.c<br/>disk_prune_object()<br/>Epoch-safe obsolete copy pruning"]
    end

    subgraph CrashHeal["Path 2: Storage Node Crash (3 Missed Beats) & RF=2 Self-Healing"]
        H1["repair.c (coord_repair_thread)<br/>3s scan: storage-2 silent > 10,000 ms"] --> H2["coord_db.c + callbacks.c<br/>Marks storage-2 OFFLINE<br/>Files -> DEGRADED · Logs NODE_OFFLINE"]
        H2 --> H3["repair.c -> replication.c<br/>repl_fetch_verified() reads storage-1<br/>Verifies SHA-256 into tmp/"]
        H3 --> H4["replication.c -> storage_main.c + disk.c<br/>repl_put_node() writes standby storage-3<br/>tmp -> fsync -> SHA-256 -> rename"]
        H4 --> H5["repair.c -> coord_db.c<br/>publish_repair() (BEGIN IMMEDIATE)<br/>Inserts storage-3 replica · Restores HEALTHY"]
        H5 --> H6["callbacks.c -> api_status.c -> app.js<br/>Records EVENT_REPAIR_DONE<br/>RF=2 Matrix returns green 2/2"]
    end
```

---

### 5.6 Live Web Dashboard & Dual-Channel Telemetry Polling Flow

**In plain words:** The zero-CDN frontend ([app.js](file:///D:/LT/AegisFS/src/ui/web/app.js)) supports deep-linked tabs (`#files`, `#sync`, `#cluster`), newest-first sorting, offline file preview/edit, and interactive conflict resolution. Every 2 seconds it polls **two channels in parallel**: localhost [ui_http.c](file:///D:/LT/AegisFS/src/ui/ui_http.c) on `:8081` (100% available offline) and Coordinator [api_status.c](file:///D:/LT/AegisFS/src/coordinator/api_status.c) on `:8080` (read-only SQLite JSON1 + 200-event ring buffer).

```mermaid
flowchart LR
    W1["index.html + styles.css + app.js<br/>2s Dual Poller · Tabs: files / sync / cluster<br/>(Zero external CDN -> 100% offline-capable)"] -->|"Channel A: Always alive OFFLINE<br/>GET /local/status · files · queue"| W2["ui_http.c (:8081)<br/>Same-Origin Policy<br/>Returns local client JSON"]
    W2 --> W3["state.c + cache.c + offline_queue.c<br/>Reads ONLINE/OFFLINE + OP_PING sparkline<br/>Queries local.db (cached_files, pending_ops)"]
    W1 -.->|"Channel B: When online + Bearer Token<br/>GET /api/status · files · nodes · events"| W4["api_status.c (:8080)<br/>Constant-time Bearer Token check<br/>Read-only SQLite JSON1 queries"]
    W4 --> W5["coordinator.db (read-only) + callbacks.c<br/>Reads 4 tables without blocking writes<br/>Fetches 200 events via cb_events_json_snapshot()"]
    W3 --> W6["app.js updates Local Panel:<br/>Newest-first files · Offline pending edit<br/>Side-by-Side Conflict Resolve Modal"]
    W5 --> W7["app.js updates Cluster Panel:<br/>Live SVG Topology · 3-Node RF=2 Matrix<br/>Real-Time Event Audit Log"]
```

---

## 6. How the Demo Works, UI Screen Guide & Visible RPC Proof

AegisFS 2.0 supports **two complete verification/demo environments**: a **6-Container Local Docker Chaos Lab** and a **Multi-Laptop AWS EC2 TLS Cloud Demo**.

### 6.0 Pre-Demo Interface Walkthrough & Making RPC Visible *(Do This Before Clicking Anything!)*

Following the presentation standard ([`docs/09-presentation-and-demo.md`](file:///D:/LT/AegisFS/docs/09-presentation-and-demo.md)), introduce every screen and UI block first so evaluators know what each widget proves before watching the demo:

| Screen / UI Block | What It Displays & Which File Drives It | Topic 6 / AFS Requirement Proven |
| :--- | :--- | :--- |
| **Left Sidebar (`VENUS AGENT` + Nav + `Coordinator API`)** | Shows `client_id`, `ONLINE`/`OFFLINE` badge, live **24-bar `OP_PING HEARTBEAT` strip** (`/local/status` ← `state.c`), 3-screen tabs (`#files`, `#sync`, `#cluster`), and `:8080` telemetry settings. | Real RPC connectivity monitoring (no fake UI toggle) + separation of local vs. cluster views. |
| **Top Action Bar** | Global filter (`/`), `Live 2s` auto-poll switch, manual `Refresh` (`R`), `Light`/`Dark` theme, and `Upload File` (`U`) modal (disk upload `<= 50 MiB` or UTF-8 text edit). | Close-to-open upload entry point + live observability. |
| **Screen 1 — `Files & Cache`** (`#panel-files`) | **4 KPIs** (`LOCAL VENUS CACHE`, `VALID CACHE`, `STALE/INVALIDATED`, `SHARED NAMESPACE`) + **Local Venus Cache** table (`local.db`/`cache/`, `Open`/`Download`/`Edit`/`Origin`) + **Shared Cluster Namespace** table (`/api/files`). | Multi-client sharing (`2+`), AFS whole-file caching (`0 RPC` hits), and `STALE_UNVERIFIED` offline reads. |
| **Screen 2 — `Sync Center`** (`#panel-sync`) | **4 KPIs** (`CONNECTION STATE`, `PENDING`, `COMMITTED`, `CONFLICTS PRESERVED`) + **Conflict Preservation Inspector** + **Side-by-Side Conflict Resolve Modal (`#resolve-modal`)** + **Offline Operation Queue (`pending_ops`)** table. | Real 5-minute (300s) offline survival across restarts, FIFO sync, `operation_id` idempotency, and zero-data-loss conflict preservation. |
| **Screen 3 — `Cluster & Replicas`** (`#panel-cluster`) | **4 Cluster KPIs** + **Live Cluster Topology SVG** + **3-Node `RF=2` Replica Placement Matrix** (`s1`/`s2`/`s3`) + **Storage Nodes Grid** (3s heartbeats) + **200-Event Audit Stream** (`/api/events`). | Vice/Venus + 3 Storage architecture, `RF=2` durability, crash detection, and self-healing. |

#### How to Make Binary TCP RPC Clearly Visible During the Demo
1. **Live C Daemon Terminal Logs:** Run `docker compose -f deploy/docker-compose.yml logs -f coordinator storage-1 client-a` beside the browser so evaluators see real `OP_PING` timeouts, `OP_UPLOAD_START`, `OP_PUT_FILE_START` (`RF=2`), `OP_EVENT_PUSH` callbacks, and `OP_STORAGE_HB` repair messages.
2. **Browser Indicators:** Point to the sidebar `OP_PING HEARTBEAT` sparkline ticking every 3s, the `Audit & Self-Healing Event Stream` on Screen 3, and Browser Network response header `X-Aegis-Source: CACHE_HIT` (`0 RPC`) vs. `DOWNLOADED` (Coordinator + Storage RPC).
3. **CLI + Frame Tests:** Show `aegis-client status` / `upload` / `download` alongside `make test-common` verifying the 32-byte `aegis_proto_hdr_t` (`AEGS`) and CRC32 bit-flip rejection.

### 6.1 Mode A — Local 6-Container Docker Chaos Lab (Scenarios 1–5)
Run `make docker-up` (Client A `:8081`, Client B `:8082`, Coordinator API `:8080/api/status`), or run the automated chaos suite `make test-e2e` (real `300s` disconnect) / `make test-e2e-fast` (`15s` smoke run):
- **Scenario 1 (2 Clients Share + Cache Benchmark):** Client A uploads a 20 MiB random binary (`demo20m.bin`) → Client B downloads it cold via Coordinator/Storage, then warm from `cache/` (`0 RPC`) → identical SHA-256 and measured `Cold ms` vs. `WarmCache ms`.
- **Scenario 2 (Real 300s Offline Mode & Restart Durability):** `docker network disconnect aegisfs_net client-a`. Within 3–5s, `OP_PING` fails and Client A turns `OFFLINE` (UI `:8081` remains reachable on `aegisfs_host_ui`). A reads cached `report.txt` (`STALE_UNVERIFIED`), queues an edit + `offline_notes.txt`, and survives `docker compose -f deploy/docker-compose.yml restart client-a` with `PENDING` intact.
- **Scenario 3 (Reconnect Sync & Non-Destructive Conflict):** Online Client B commits `report.txt v2`. At `t >= 300s`, `docker network connect aegisfs_net client-a`. A returns `ONLINE`, syncs `offline_notes.txt` to B, keeps B's `v2`, and preserves A's edit as `report.conflict-client-a-<ts>.txt`.
- **Scenario 4 (Storage Node Kill & `RF = 2` Self-Healing):** `docker compose -f deploy/docker-compose.yml kill storage-2`. Client B runs `download --no-cache` and succeeds immediately via failover. ~10s later `storage-2` turns `OFFLINE`, and `coord_repair_thread` copies surviving replicas onto `storage-3` (`degraded_files: 0`).
- **Scenario 5 (Coordinator Restart & Idempotency):** `docker compose -f deploy/docker-compose.yml restart coordinator` — SQLite WAL preserves all metadata & replica pointers; retries with duplicate `operation_id` return `OP_STATUS_DEDUP`.

### 6.2 Mode B — Multi-Laptop Cloud Demo on AWS EC2 (Scenario 6)
Using [`deploy/aws/ec2-setup.sh`](file:///D:/LT/AegisFS/deploy/aws/ec2-setup.sh), [`deploy/aws/gen-tls.sh`](file:///D:/LT/AegisFS/deploy/aws/gen-tls.sh), and [`deploy/aws/vpc-security-groups.md`](file:///D:/LT/AegisFS/deploy/aws/vpc-security-groups.md):
- **Recommended Topology (Option A — Multi-EC2 in `ap-southeast-1a`, Singapore):** `1x t3.micro`/`t4g.nano` Coordinator (`aegisfs-coord-sg`, public `:9000` TLS RPC + `:8080` HTTPS API) + `3x` Storage Node EC2s (`aegisfs-storage-sg`, `:9101–9103` restricted strictly to `aegisfs-coord-sg`), costing `~$0.00–$0.20` per 3–4 hr session (`$0` intra-AZ replication traffic, no NAT Gateway). Option B runs Coordinator + 3 Storage containers on 1 EC2 for budget demos.
- **3-Minute Live Defense Walk-Through ([`docs/09-presentation-and-demo.md`](file:///D:/LT/AegisFS/docs/09-presentation-and-demo.md)):**
  1. **2-Client TLS Share & Cache Speedup:** Laptop A (`http://localhost:8081`) uploads over TLS (`TLSv1.2+` + Bearer Token) → Laptop B downloads cold vs. warm from `cache/` (`0 RPC`).
  2. **Physical Wi-Fi Disconnect + Conflict + UI Resolve:** Laptop A switches physical Wi-Fi OFF (`<= 5s` real `OP_PING` timeout → `OFFLINE`, Web UI stays alive offline), views/edits cached & queued files (`PENDING`), while Laptop B updates `v2`; Laptop A reconnects → FIFO syncer preserves both `v2` and `.conflict-*`, and the user resolves it cleanly in `#resolve-modal`.
  3. **Real AWS Storage EC2 Stop & Self-Healing:** Stop one Storage EC2 in AWS Console → Laptop B downloads `--no-cache` via immediate failover → after ~10–14s the stopped node turns `OFFLINE` and Coordinator heals `RF = 2` onto the 3rd standby EC2. **Teardown:** Terminate (not just Stop) all 4 EC2s after the demo.

### 6.3 Why This Demo Matters
1. **100% Real Failures, Zero UI Fakes:** `ONLINE`/`OFFLINE` comes strictly from real `OP_PING` socket probes; disconnects and node stops are genuine network/container/VM failures.
2. **Visualizes Distributed Algorithms Live:** Evaluators see `OP_PING` sparklines, `STALE_UNVERIFIED` tags, FIFO sync queues, conflict preservation, and `RF = 2` replica matrices update in real time.
3. **Proves Machine-Level Cloud Fault Tolerance:** Stopping a real EC2 Storage VM in Singapore over encrypted WAN TLS goes far beyond single-host container simulations.

---

# Part III — Project Map & How Files Connect

## 7. Complete Project & Repository Directory Structure

```text
AegisFS/                                     # Root repository (21,504 lines in include + src + deploy + tests)
├── AGENTS.md                                # Mandatory coding agent rules & repository baseline
├── Makefile                                 # [P7] C11 build (-Werror), ASan/UBSan, 7 unit tests, Docker, E2E (187 lines)
├── README.md                                # Project quickstart, architecture overview & 6-scenario summary (124 lines)
├── TODO.md                                  # Original USTH Distributed Systems course requirements brief (13 lines)
├── DOC.md / DOC_VN.md                       # Complete English & Vietnamese beginner-to-deep technical documentation
├── AegisFS-2.docx                           # Original team design specification document
├── .agents/skills/aegisfs-code-standard/
│   └── SKILL.md                             # Single source of truth for C11, SQLite, lock order & safety standards
├── include/                                 # [FROZEN DAY 1] Shared C11 contract headers (606 lines total)
│   ├── aegis_types.h                        # [P1] Constants, aegis_err_t, enums, aegis_file_meta_t (64 lines)
│   ├── aegis_proto.h                        # [P1] 32-byte header (_Static_assert), 17 opcodes, RPC structs (102 lines)
│   ├── aegis_common.h                       # [P1] aegis_conn_t, aegis_config_t, common lib APIs (95 lines)
│   ├── aegis_coord_internal.h               # [P2/P3/P6] coord_ctx_t, lock order, wire helpers, Coord hooks (195 lines)
│   └── aegis_client_internal.h              # [P4/P5/P7] client_ctx_t, lock order, wire helpers, Client hooks (150 lines)
├── src/
│   ├── common/                              # [P1] Static library -> build/libaegis_common.a (1,188 lines)
│   │   ├── log.c                            # Thread-safe millisecond stderr logger (66 lines)
│   │   ├── crypto_hash.c                    # IEEE CRC32, OpenSSL EVP SHA-256, RFC 4122 UUID v4 (156 lines)
│   │   ├── codec.c                          # 64-bit endianness + 32B header pack/unpack & CRC32 check (89 lines)
│   │   ├── auth_config.c                    # Env config loader, CRYPTO_memcmp token auth, filename guard (104 lines)
│   │   ├── threadpool.c                     # Bounded ring-buffer pthread worker pool (173 lines)
│   │   └── net.c                            # Non-blocking connect, TLSv1.2+ (no EINTR loop), frame I/O, 64 KiB stream (600 lines)
│   ├── coordinator/                         # Vice Coordinator daemon -> bin/aegis-coordinator (4,603 lines)
│   │   ├── coord_main.c                     # [P2] Bootstrap, signals, 32-worker accept loop, clean shutdown (330 lines)
│   │   ├── coord_db.c                       # [P2] SQLite WAL schema, BEGIN IMMEDIATE tx, dedup, conflict copy (1,408 lines)
│   │   ├── coord_service.c                  # [P2] RPC dispatcher, upload race retry, watch TCP keepalive, HB route (485 lines)
│   │   ├── callbacks.c                      # [P3] CallbackHub, per-client writer threads, 200-event ring buffer (671 lines)
│   │   ├── api_status.c                     # [P3] Read-only SQLite JSON1 HTTP/HTTPS Telemetry API (:8080) (372 lines)
│   │   ├── replication.c                    # [P6] RF=2 dual-node write, failover read, bit-rot eviction (777 lines)
│   │   └── repair.c                         # [P6] Heartbeat reconciliation/pruning, 10s OFFLINE, RF=2 repair (560 lines)
│   ├── storage/                             # Storage Node daemon -> bin/aegis-storage (870 lines)
│   │   ├── disk.c                           # [P6] UUID_vN validator, atomic rename, publish/durable epoch ring (321 lines)
│   │   └── storage_main.c                   # [P6] 8-worker RPC server, startup scan, paginated 3s heartbeats (549 lines)
│   ├── client/                              # Venus Client Agent -> bin/aegis-client (3,472 lines)
│   │   ├── cache.c                          # [P4] local.db cached_files, pending read-your-writes, SHA-256 verify (862 lines)
│   │   ├── state.c                          # [P4] 3s OP_PING state machine, OP_WATCH_EVENTS, 5s poll & STALE revalidate (367 lines)
│   │   ├── offline_queue.c                  # [P5] Crash-safe pending/<op_id> staging + SQLite pending_ops (785 lines)
│   │   ├── syncer.c                         # [P5] flock(), FIFO claim, rebase followups, Delete-After-Commit (1,013 lines)
│   │   └── client_main.c                    # [P5] CLI (upload/download/ls/status/sync/daemon) & 4-thread init (445 lines)
│   └── ui/                                  # [P7] Localhost Web Dashboard & HTTP bridge (5,343 lines)
│       ├── ui_http.c                        # C HTTP/1.1 server (:8081), /local/* JSON, streaming up/down (1,195 lines)
│       └── web/                             # Zero-CDN offline-capable frontend assets
│           ├── index.html                   # 3 tabs + Upload/Edit + Conflict Resolve Modal + sparkline (642 lines)
│           ├── app.js                       # 2s poller, hash tabs, live SVG, RF=2 matrix, conflict resolve (1,850 lines)
│           └── styles.css                   # Dual theme: Swiss Technical Light & Oxide Obsidian Dark (1,656 lines)
├── deploy/                                  # [P7] Container Chaos Lab & AWS EC2 Cloud Provisioning (613 lines)
│   ├── Dockerfile.coord                     # Multi-stage Debian-slim build -> aegis-coordinator (43 lines)
│   ├── Dockerfile.storage                   # Multi-stage Debian-slim build -> aegis-storage (42 lines)
│   ├── Dockerfile.client                    # Multi-stage Debian-slim build -> aegis-client + /app/web (48 lines)
│   ├── docker-compose.yml                   # 6 containers, 6 volumes, 2 bridge nets (aegisfs_host_ui + aegisfs_net) (185 lines)
│   └── aws/
│       ├── ec2-setup.sh                     # Automated AWS EC2 setup (--mode single|coordinator|storage, Let's Encrypt) (154 lines)
│       ├── gen-tls.sh                       # 2048-bit private Root CA + SAN server TLS cert generator (68 lines)
│       └── vpc-security-groups.md           # VPC SG rules (aegisfs-coord-sg / aegisfs-storage-sg) & FinOps guide (73 lines)
├── tests/                                   # Automated Unit (ASan/UBSan) & E2E Chaos Verification (4,809 lines)
│   ├── unit/
│   │   ├── test_common.c                    # [P1] Codec, CRC32, SHA-256, UUID, auth, threadpool, TCP stream (233 lines)
│   │   ├── test_coord_db.c                  # [P2] WAL, dedup, conflict engine, restart, loopback RPC (732 lines)
│   │   ├── test_callbacks.c                 # [P3] Push stream, origin filtering, ring buffer, HTTP :8080 (312 lines)
│   │   ├── test_cache.c                     # [P4] Warm/cold cache, tamper check, offline stale, mock RPCs (414 lines)
│   │   ├── test_sync.c                      # [P5] Queue durability, FIFO, backoff, RPC, CLI parser (1,831 lines)
│   │   ├── test_storage_repair.c            # [P6] Disk epoch pruning, RF=2 rollback, bit-rot eviction, repair (752 lines)
│   │   └── test_ui_http.c                   # [P7] Local JSON, static allowlist, CSRF 403, offline download (273 lines)
│   └── e2e/
│       └── run_e2e.sh                       # [P7] Automated Docker Chaos suite for Scenarios 1–5 (262 lines)
└── docs/                                    # Engineering Specifications & 7-Role Playbooks
    ├── README.md                            # Documentation hub & references (41 lines)
    ├── 01-overview.md .. 09-presentation-and-demo.md
    └── tasks/person-1-rpc-contracts.md .. person-7-ui-cloud-qa.md
```

---

## 8. How Every File Connects & Works Together

### 8.1 Compile-Time Linking Graph

```mermaid
flowchart LR
    H1["include/aegis_{types,proto,common}.h"] --> LIB["build/libaegis_common.a<br/>(log, crypto_hash, codec, auth_config, threadpool, net)"]
    H2["include/aegis_coord_internal.h"] --> COORD["bin/aegis-coordinator<br/>(coord_main + coord_db + coord_service +<br/>callbacks + api_status + replication + repair)"]
    H3["include/aegis_client_internal.h"] --> CLIENT["bin/aegis-client<br/>(client_main + cache + state +<br/>offline_queue + syncer + ui_http)"]
    LIB --> COORD
    LIB --> STORAGE["bin/aegis-storage<br/>(storage_main + disk)"]
    LIB --> CLIENT
    H1 --> STORAGE
```

### 8.2 Runtime Inter-Module Handoff Matrix

| Caller Module | Calls Into | Mechanism | Purpose |
| :--- | :--- | :--- | :--- |
| `coord_main.c` | `coord_db.c`, `callbacks.c`, `api_status.c`, `repair.c`, `coord_service.c` | Direct C calls + `pthread_create` + `pool_submit` | Boots DB, HTTP thread, Repair thread, CallbackHub, and dispatches accepted sockets to 32 worker threads. |
| `coord_service.c` | `coord_db.c`, `replication.c`, `callbacks.c`, `repair.c` | Direct C calls via `coord_ctx_t` | Routes RPCs: prepares/commits uploads, calls `repl_write_rf2`/`repl_read_failover`, pushes `cb_broadcast_event`, forwards `OP_STORAGE_HB`, holds `OP_WATCH_EVENTS` with TCP keepalives. |
| `replication.c` | `coord_db.c`, `storage_main.c` (over TCP) | Direct DB calls + TCP Binary RPC (`OP_PUT_FILE_START`, `OP_GET_FILE`, `OP_DELETE_FILE`) | Dual-node write, failover read, bit-rot eviction, and active-key snapshot for `repair.c`. |
| `repair.c` | `coord_db.c`, `replication.c`, `callbacks.c` | Direct C calls + TCP Binary RPC (via `repl_*`) | Reconciles wiped-disk rejoins, prunes obsolete extra copies safely, marks nodes `OFFLINE` at 10s, heals `FILE_DEGRADED` to `RF=2`, broadcasts events. |
| `api_status.c` | `coordinator.db` (read-only), `callbacks.c` | SQLite JSON1 queries + `cb_events_json_snapshot()` | Serves `/api/status`, `/api/files`, `/api/nodes`, `/api/events` to Web Dashboards without blocking Coordinator write transactions. |
| `storage_main.c` | `disk.c`, `coord_service.c` (over TCP) | Direct C calls + TCP Binary RPC (`OP_STORAGE_HB`) | Serves `PUT`/`GET`/`DELETE` via 8-worker pool and pushes 3s heartbeats + startup inventory scans. |
| `client_main.c` | `cache.c`, `state.c`, `offline_queue.c`, `syncer.c`, `ui_http.c` | Direct C calls + 4 daemon threads + `flock(sync.lock)` | Runs one-shot CLI commands or long-lived Venus daemon coordinating all 4 client subsystems. |
| `state.c` | `cache.c`, `syncer.c` (via `sync_cond`), `coord_service.c` (over TCP) | `OP_PING`, `OP_WATCH_EVENTS`, `OP_GET_VERSION` + `pthread_cond_broadcast` | Detects real `ONLINE`/`OFFLINE`, tags cache `STALE_UNVERIFIED` on disconnect, wakes `syncer_thread`, revalidates unchanged `STALE_UNVERIFIED` entries back to `VALID`, invalidates changed entries. |
| `syncer.c` | `offline_queue.c`, `cache.c`, `state.c`, `coord_service.c` (over TCP) | `flock(sync.lock)` + SQLite + TCP RPC | Recovers `IN_FLIGHT`, claims FIFO ops, uploads, pulls authoritative `v2` on conflict, rebases chained follow-up ops (`syncer_rebase_followups`), unlinks `pending/` only after commit. |
| `ui_http.c` | `state.c`, `cache.c`, `offline_queue.c`, `syncer.c` (via `sync_cond`) | Direct C calls + `local.db` + HTTP/1.1 | Bridges localhost browser UI (`index.html`/`app.js`) to cache, offline queue (including opening/editing pending files), and upload/download streams. |

### 8.3 Direct File-to-File Call Trees Inside Each Daemon

- **Common Library (`src/common/`):** `codec.c` calls `crypto_hash.c`; `net.c` calls `codec.c` + `crypto_hash.c` and powers all TCP/TLS/frame/stream I/O; `auth_config.c` handles env config/token verification/path guards; `threadpool.c` powers `coord_main.c` (32 workers) and `storage_main.c` (8 workers); `log.c` logs everywhere.

```text
[Vice Coordinator: aegis-coordinator]
coord_main.c (:9000 listener, 32-worker pool)
  ├── coord_db.c       -> opens coordinator.db (SQLite WAL)
  ├── api_status.c     -> :8080 HTTP/JSON (read-only coordinator.db + callbacks.c ring buffer)
  ├── repair.c         -> 3s loop (coord_db.c -> replication.c -> callbacks.c)
  └── coord_service.c  -> per-connection RPC router:
        ├── OP_PING / LIST / GET_VERSION -> coord_db.c
        ├── OP_UPLOAD_START              -> coord_db.c -> replication.c (RF=2) -> coord_db.c -> callbacks.c
        ├── OP_DOWNLOAD_FILE             -> coord_db.c -> replication.c (failover read)
        ├── OP_WATCH_EVENTS              -> callbacks.c (register/unregister) + TCP keepalive
        └── OP_STORAGE_HB                -> repair.c (repair_handle_heartbeat)

[Storage Node: aegis-storage]
storage_main.c (:9101..9103, 8-worker pool + 3s heartbeat thread)
  ├── Inbound RPCs (from replication.c):
  │     ├── OP_PUT_FILE_START -> disk.c (tmp -> fsync -> SHA-256 -> rename -> dir fsync)
  │     ├── OP_GET_FILE       -> net.c (stream objects/<key>.dat)
  │     └── OP_DELETE_FILE    -> disk.c (unlink + dir fsync)
  └── Outbound Heartbeats (to coord_service.c -> repair.c):
        └── startup scan + 3s OP_STORAGE_HB -> OP_STORAGE_HB_RESP -> disk.c (epoch-safe prune)

[Venus Client Agent: aegis-client]
client_main.c (CLI + 4-thread daemon)
  ├── opens local.db via cache.c
  ├── CLI commands -> call state.c, cache.c, offline_queue.c, syncer.c
  └── Daemon threads:
        ├── Thread 1: state.c (3s OP_PING)               -> cache.c (STALE_UNVERIFIED) / wakes syncer.c
        ├── Thread 2: state.c (WATCH + 5s POLL/REVAL)   -> cache.c (INVALIDATED / revalidated VALID)
        ├── Thread 3: syncer.c (FIFO syncer)            -> flock(sync.lock) -> Coordinator RPC -> rebase -> unlink pending/
        └── Thread 4: ui_http.c (:8081 HTTP)            -> serves index.html/app.js/styles.css + /local/* -> state/cache/queue
```
On the browser side, `app.js` polls **both** `ui_http.c` (`:8081` `/local/*`, always alive offline) **and** `api_status.c` (`:8080` `/api/*`, cluster telemetry) every 2 seconds.

### 8.4 Cross-Process File Chains in 4 Real-World Scenarios

1. **Web UI Upload on Client A (`RF = 2` + Callback Break on Client B):**  
   `app.js` (`POST /local/upload`) → `ui_http.c` → `offline_queue.c` (`pending/` + `local.db`) → wakes `syncer.c` → *(TCP/TLS `OP_UPLOAD_START`)* → `coord_service.c` → `coord_db.c` (`prepare`) → `replication.c` → *(TCP `OP_PUT_FILE_START` × 2)* → `storage_main.c` → `disk.c` (`objects/`) → `coord_db.c` (`BEGIN IMMEDIATE COMMIT`) → `callbacks.c` → *(TCP `OP_EVENT_PUSH`)* → `state.c` (**Client B**) → `cache.c` (**Client B** marks `INVALIDATED`).
2. **Download on Client B (Warm Cache/Pending vs. Cold Failover):**  
   `app.js` (`GET /local/download`) → `ui_http.c` → `cache.c` → if `!no_cache` and either `pending_ops` or `VALID` cache matches SHA-256, serves locally (**0 RPCs**); otherwise *(TCP `OP_DOWNLOAD_FILE`)* → `coord_service.c` → `coord_db.c` → `replication.c` → *(TCP `OP_GET_FILE`)* → `storage_main.c` (Storage 1; auto-failover to Storage 2 + evicts corrupt replica on bit-rot) → `cache.c` (`VALID`) → `ui_http.c` → browser.
3. **Client A Disconnects 300s, Edits Offline & Reconnects With Conflict + UI Resolve:**  
   `state.c` (`OP_PING` timeout) → `cache.c` (`STALE_UNVERIFIED`) → A views/edits pending files offline via `app.js` + `offline_queue.c` (`PENDING`). Client B commits `v2` in `coord_db.c`. On reconnect → `state.c` revalidates unchanged files and wakes `syncer.c` → `coord_service.c` → `coord_db.c` detects `base_version (1) != cur_ver (2)` → keeps `v2` & creates `*.conflict-client-a-*.txt` → `syncer.c` pulls `v2`, runs `syncer_rebase_followups()`, saves `conflict_note` → `ui_http.c` → `app.js` opens `#resolve-modal` (`Keep Server` / `Keep Mine` / `Save Merged`).
4. **Storage 2 Crashes & Cluster Self-Heals `RF = 2`:**  
   `storage_main.c` (Storage 2) stops heartbeating → after 10s, `repair.c` calls `coord_db.c` (`storage-2 = OFFLINE`, files `DEGRADED`) & `callbacks.c` (`NODE_OFFLINE`) → `repair.c` calls `replication.c` to read from `storage-1` (`storage_main.c`) and write to `storage-3` (`storage_main.c` → `disk.c`) → `repair.c` commits `HEALTHY` in `coord_db.c` → `callbacks.c` records `EVENT_REPAIR_DONE` → `api_status.c` → `app.js` updates Replica Matrix back to green `2/2`.

---

# Part IV — Deep Technical Internals & Line-by-Line Code Walkthrough

## 9. Data Storage: SQLite3 WAL Databases & On-Disk Layout

Both databases open with `SQLITE_OPEN_FULLMUTEX` and:
```sql
PRAGMA journal_mode=WAL;
PRAGMA synchronous=NORMAL;
PRAGMA busy_timeout=5000;
```

### 9.1 Coordinator Database (`coordinator.db` — `src/coordinator/coord_db.c:9-46`)

| Table | Columns & Keys | Purpose |
| :--- | :--- | :--- |
| **`files`** | `file_id TEXT PRIMARY KEY`, `name TEXT UNIQUE NOT NULL`, `current_version INTEGER NOT NULL`, `sha256 TEXT NOT NULL`, `size_bytes INTEGER NOT NULL`, `status TEXT NOT NULL`, `updated_at INTEGER NOT NULL` | Authoritative catalog. `file_id` is UUID v4 (user names never touch Storage disk paths). `status` ∈ `{HEALTHY, DEGRADED, UNAVAILABLE}`. |
| **`replicas`** | `file_id`, `version`, `node_id`, `storage_key`, `verified_at`, `PRIMARY KEY (file_id, version, node_id)` | Tracks which Storage Nodes hold `<file_id>_v<version>.dat`. Indexed by `idx_replicas_file_ver(file_id, version)`. |
| **`operations`** | `operation_id TEXT PRIMARY KEY`, `file_id`, `result_version`, `status`, `result_name`, `created_at` | Idempotency ledger (`COMMITTED` or `CONFLICT`). Duplicate `operation_id` retries return `OP_STATUS_DEDUP`. Indexed by `idx_operations_file(file_id)`. |
| **`storage_nodes`** | `node_id TEXT PRIMARY KEY`, `address`, `status`, `free_bytes`, `last_seen` | Membership & liveness registry (`ONLINE` / `OFFLINE`, `"host:port"`, free disk bytes, epoch ms of last heartbeat). |

### 9.2 Client Local Database (`local.db` — `src/client/cache.c:219-256`, `src/client/offline_queue.c:15-45`)

| Table | Columns & Keys | Purpose |
| :--- | :--- | :--- |
| **`cached_files`** | `file_id TEXT PRIMARY KEY`, `name UNIQUE`, `version`, `sha256`, `size_bytes`, `cache_state`, `local_path`, `updated_at` | Whole-file Venus cache index (`VALID`, `STALE_UNVERIFIED`, `INVALIDATED`). |
| **`pending_ops`** | `operation_id TEXT PRIMARY KEY`, `op_type`, `file_name`, `base_version`, `pending_path`, `sha256`, `size_bytes`, `sync_state`, `conflict_note`, `created_at` | Crash-durable FIFO offline queue (`UPLOAD`/`UPDATE`; `PENDING`, `IN_FLIGHT`, `SYNCED`, `CONFLICT`, `FAILED`). |

### 9.3 On-Disk Runtime Directory Layout

```text
<Coordinator AEGIS_DATA_DIR>/
├── coordinator.db (+ -wal, -shm)
└── tmp/   (upload_<uuid>.tmp, read-XXXXXX, repair-XXXXXX — always unlinked on cleanup)

<Storage Node AEGIS_DATA_DIR>/
├── objects/<file_id>_v<version>.dat   (strict UUID_vN key; immutable on disk)
└── tmp/put-XXXXXX                     (atomic receive -> fsync -> SHA-256 -> rename)

<Client AEGIS_DATA_DIR>/
├── local.db (+ -wal, -shm)
├── sync.lock                          (cross-process flock() between daemon & CLI)
├── cache/<file_id>                    (verified whole-file local cache copy)
├── pending/<operation_id>             (durable offline edit: link + unlink + dir fsync)
└── tmp/                               (atomic copy, download, UI upload/download temp files)
```

---

## 10. Binary TCP RPC Wire Protocol & Error Codes

Every RPC frame on the wire is `[32-byte Big-Endian Header] + [payload_len bytes]`.

### 10.1 32-Byte Header Layout (`include/aegis_proto.h:30-43`, `src/common/codec.c:19-89`)

Enforced at compile time by `_Static_assert(sizeof(aegis_proto_hdr_t) == 32u)`:

| Offset | Size | Field | Encoding | Validation |
| :---: | :---: | :--- | :--- | :--- |
| `0..3` | 4 B | `magic` | `htonl` (`0x41454753`, `"AEGS"`) | Rejects non-Aegis traffic (`ERR_INVALID_ARG`). |
| `4` | 1 B | `version` | `uint8_t` (`2`) | Protocol version `AEGIS_PROTO_VER = 2`. |
| `5` | 1 B | `msg_type` | `uint8_t` (`aegis_opcode_t`) | Dispatches handler (`0x01`–`0x24`). |
| `6..7` | 2 B | `flags` | `htons` | Bit 0 (`0x0001`) = `AEGIS_FLAG_RESPONSE`. |
| `8..15` | 8 B | `request_id` | `aegis_htonll` | Request/response correlation ID. |
| `16..19` | 4 B | `status_code` | `htonl((uint32_t)int32)` | `aegis_err_t` (`0` = OK, negative = error). |
| `20..23` | 4 B | `payload_len` | `htonl` | Payload byte length (`<= max_len`). |
| `24..27` | 4 B | `payload_crc32` | `htonl` | IEEE 802.3 CRC32 of payload (`0` if empty). |
| `28..31` | 4 B | `header_crc32` | `htonl` | IEEE 802.3 CRC32 of bytes `[0..27]` (detects 1-bit flip → `ERR_SHA256_MISMATCH`). |

### 10.2 All 17 RPC Opcodes (`include/aegis_proto.h:10-28`)

| Opcode | Hex | Direction | Payload & Behavior |
| :--- | :---: | :--- | :--- |
| `OP_AUTH_HANDSHAKE` | `0x01` | Client/Storage → Server | `rpc_auth_handshake_t` (`token[128]`, `client_id[64]`). Mandatory first frame when token configured. |
| `OP_PING` | `0x02` | Client → Coord | 3s real liveness check (`2000 ms` timeout) driving `ONLINE`/`OFFLINE`. |
| `OP_LIST_FILES` | `0x03` | Client → Coord | Replies `N * aegis_file_meta_t` (BE) sorted alphabetically. |
| `OP_GET_VERSION` | `0x04` | Client → Coord | Req: `rpc_file_name_req_t` → Resp: `aegis_file_meta_t` (5s fallback poll + reconnect revalidation). |
| `OP_UPLOAD_START` | `0x05` | Client → Coord | `rpc_upload_start_t` + `OP_DATA_CHUNK`s + `OP_DATA_END`. |
| `OP_DOWNLOAD_FILE` | `0x06` | Client → Coord | `rpc_file_name_req_t` → Coord replies `OP_DOWNLOAD_META` + data stream. |
| `OP_DOWNLOAD_META` | `0x07` | Coord → Client | Authoritative `aegis_file_meta_t` preceding download chunks. |
| `OP_UPLOAD_RESULT` | `0x08` | Coord → Client | `rpc_upload_result_t` (`COMMITTED`/`CONFLICT`/`DEDUP`/`ERROR` + primary & conflict metadata). |
| `OP_WATCH_EVENTS` | `0x09` | Client → Coord | Subscribes persistent AFS callback push socket (with TCP keepalives `15s/5s/3`). |
| `OP_EVENT_PUSH` | `0x0A` | Coord → Client | `rpc_event_push_t` (`EVENT_FILE_UPDATED`, `EVENT_FILE_CONFLICT`, `EVENT_REPAIR_DONE`). |
| `OP_DATA_CHUNK` | `0x10` | Bidirectional | Raw `<= 64 KiB` streaming slice (up to `50 MiB` total). |
| `OP_DATA_END` | `0x11` | Bidirectional | `rpc_data_end_t` (`sha256[65]`, `total_size` BE); triggers receiver SHA-256 verify + `fsync()`. |
| `OP_PUT_FILE_START` | `0x20` | Coord → Storage | `rpc_put_file_start_t` + stream; Storage replies verified 65B SHA-256. |
| `OP_GET_FILE` | `0x21` | Coord → Storage | `rpc_storage_key_req_t` → Storage streams `objects/<key>.dat`. |
| `OP_DELETE_FILE` | `0x22` | Coord → Storage | Deletes unrecorded/corrupt/rolled-back object + `fsync(objects/)`. |
| `OP_STORAGE_HB` | `0x23` | Storage → Coord | `rpc_storage_hb_t` + `key_count * 64B` (3s heartbeat + startup/rejoin inventory). |
| `OP_STORAGE_HB_RESP` | `0x24` | Coord → Storage | `rpc_storage_hb_resp_t` + `delete_count * 64B` obsolete keys safe to prune. |

### 10.3 Complete Error Code Catalog (`include/aegis_types.h:19-31`, `aegis_coord_internal.h:20`)

`AEGIS_OK (0)`, `ERR_INVALID_ARG (-1)`, `ERR_UNAUTHORIZED (-2)`, `ERR_NOT_FOUND (-3)`, `ERR_UNAVAILABLE_OFFLINE (-4)`, `ERR_NO_HEALTHY_STORAGE (-5)`, `ERR_REPLICA_FAILED (-6)`, `ERR_SHA256_MISMATCH (-7)`, `ERR_NET_TIMEOUT (-8)`, `ERR_DB_IO (-9)`, `ERR_DISK_IO (-10)`, and Coordinator-internal `AEGIS_ERR_CONFLICT_RETRY (-11)`.

---

## 11. Module-by-Module & Line-by-Line Code Walkthrough

### 11.1 Shared Contract Headers (`include/`)
- **`include/aegis_types.h` (64 lines):** Protocol constants (`AEGIS_MAGIC=0x41454753u`, `AEGIS_CHUNK_SLICE=65536u`, `AEGIS_MAX_FILE_SIZE=50 MiB`), error/status/health/event enums (L19–50), and `aegis_file_meta_t` (L52–62).
- **`include/aegis_proto.h` (102 lines):** 17 opcodes (L10–28), 32-byte `aegis_proto_hdr_t` with `_Static_assert` (L30–43), and all 10 wire payload structs (L45–100).
- **`include/aegis_common.h` (95 lines):** `aegis_conn_t`, `aegis_config_t`, log macros, and APIs for `src/common/*.c`.
- **`include/aegis_coord_internal.h` (195 lines):** `coord_ctx_t`, Coordinator lock order (`db_mutex -> node_table_mutex -> callback_hub_mutex`), inline big-endian wire helpers (L71–128), and P2/P3/P6 cross-module hooks.
- **`include/aegis_client_internal.h` (150 lines):** `client_ctx_t`, Client lock order (`state_mutex -> db_mutex`), `aegis_cached_file_t`, `aegis_pending_op_t`, wire helpers (L84–107), and P4/P5/P7 cross-module hooks.

### 11.2 Common Static Library (`src/common/` → `libaegis_common.a` — Person 1)
- **`log.c` (66 lines):** Mutex-locked `aegis_log_msg()` (L27–66) formatting `[YYYY-MM-DD HH:MM:SS.mmm] [LEVEL] file:line: msg` via `clock_gettime()` + `localtime_r()` and flushing `stderr`.
- **`crypto_hash.c` (156 lines):** Branchless IEEE CRC32 (L8–23), OpenSSL EVP streaming SHA-256 `sha256_ctx_init/update/final` (L25–78), 16 KiB streaming `sha256_file()` (L80–128), and `RAND_bytes()` RFC 4122 UUID v4 generator `aegis_gen_uuid()` (L130–156).
- **`codec.c` (89 lines):** Endian-portable `aegis_htonll`/`aegis_ntohll` (L6–17); `codec_pack_hdr()` (L19–48) & `codec_unpack_hdr()` (L50–89) validating magic, protocol version, and 28-byte header CRC32.
- **`auth_config.c` (104 lines):** `aegis_load_config()` env parser (L15–58), constant-time `CRYPTO_memcmp()` token check `auth_verify_handshake()` (L60–80), and flat path-traversal validator `aegis_validate_logical_name()` (L82–104).
- **`threadpool.c` (173 lines):** Bounded ring-buffer pthread pool (`worker_main` L26–51, `pool_create` L53–126 with full partial-failure rollback, `pool_submit` L128–150 with backpressure, `pool_destroy` L152–173 draining queued work cleanly).
- **`net.c` (600 lines):** `net_ignore_sigpipe()` (L19–25), `SO_RCVTIMEO`/`SO_SNDTIMEO` (L27–47), OpenSSL `TLSv1.2+` server/client contexts (L49–86), `net_conn_init/close` (L88–138), `net_listen()` (L140–177), **non-blocking `poll()` bounded-timeout `net_connect()`** (L179–250 — ensures `OP_PING` fails in `2000 ms`), `net_send_all`/`net_recv_all` for TCP & TLS where blocking SSL timeouts break immediately on `WANT_READ`/`WANT_WRITE` instead of spinning (L252–341), `net_send_frame`/`net_recv_frame` with CRC32 checks (L343–422), and 64 KiB `net_send_file_stream`/`net_recv_file_stream` with incremental SHA-256 & `fsync()` (L424–600).

### 11.3 Vice Coordinator (`src/coordinator/` → `bin/aegis-coordinator`)
- **`coord_main.c` (330 lines — P2):** Signal handling (`SIGINT`/`SIGTERM`), CLI/env config parsing (L77–144), `conn_worker_task()` (L146–164), and `main()` (L166–330) booting SQLite WAL, TLS, CallbackHub, 32-worker pool, HTTP & Repair threads, `poll(250 ms)` accept loop, and orderly shutdown.
- **`coord_db.c` (1,408 lines — P2):** WAL schema DDL (L9–46), `sync_file_health_unlocked()` (L117–170), `populate_replicas_and_health_unlocked()` ordering `ONLINE` nodes first (L172–230), `check_op_dedup_unlocked()` (L277–337), `coord_db_format_conflict_name()` sanitizing `client_id` & truncating long stems (L441–518), `coord_db_prepare_upload()` choosing next version or fresh conflict UUID (L542–618), atomic `BEGIN IMMEDIATE` `coord_db_commit_upload()` enforcing dedup + optimistic `base_version` + `AEGIS_ERR_CONFLICT_RETRY` race guard (L701–967), and thread-safe CRUD accessors (L969–1408).
- **`coord_service.c` (485 lines — P2):** `handle_auth_handshake` (L22–54), `handle_list_files`/`handle_get_version` (L56–117), `handle_upload_start` (L119–253 — drains TCP stream before early rejection, loops up to 2 attempts on `AEGIS_ERR_CONFLICT_RETRY`, broadcasts events), `handle_download_file` (L255–291), `handle_watch_events` holding push socket with `SO_KEEPALIVE` (`TCP_KEEPIDLE=15`, `TCP_KEEPINTVL=5`, `TCP_KEEPCNT=3`), `poll(200 ms)`, and TLS unexpected-input eviction (L293–380), `handle_storage_hb` (L382–415), and main per-connection loop `coord_service_handle_conn` (L461–485).
- **`callbacks.c` (671 lines — P3):** Dedicated per-subscriber writer thread `cb_writer_main()` (L165–212) unlocking before network I/O so slow clients never stall Coordinator, bounded 64-frame subscriber queue (L215–255), origin-filtered `cb_broadcast_event()` (L495–520), and 200-entry audit ring buffer serialized to JSON by `cb_events_json_snapshot()` (L611–671).
- **`api_status.c` (372 lines — P3):** Read-only SQLite JSON1 queries for `/api/status`, `/api/files`, `/api/nodes` (L28–48), `/api/events` snapshot, CORS + Bearer auth verification (L143–263), and non-loopback TLS+Token security guard (L308–319).
- **`replication.c` (777 lines — P6):** Non-nesting `repl_state_mutex` tracking `inflight_keys[64]` & `staged_keys[256]` with 3-phase `compact_staged_keys()` (L12–361), `repl_put_node`/`repl_delete_node` (L405–495), `repl_write_rf2()` writing 2 distinct `ONLINE` nodes with orphan cleanup & safe partial rollback (L497–604), `evict_corrupt_replica()` for bit-rot recovery (L608–689), and `repl_fetch_verified()`/`repl_read_failover()` (L691–777).
- **`repair.c` (560 lines — P6):** Reverse reconciliation removing phantom replicas on wiped-disk rejoin (L50–134), atomic `repair_handle_heartbeat()` upserting `ONLINE` and pruning obsolete extra copies only when 2 other online replicas exist (L136–349), conditional `publish_repair()` transaction (L353–397), `repair_file()` (L432–516), and 3s `coord_repair_thread()` marking nodes `OFFLINE` at `10,000 ms` (L518–560).

### 11.4 Storage Node (`src/storage/` → `bin/aegis-storage` — Person 6)
- **`disk.c` (321 lines):** 256-slot `publish_ring` tracking `publish_epoch` & `durable_epoch` (L14–74), strict `<uuid>_v<ver>` validator `disk_validate_key()` (L76–102), concurrency-safe idempotent `disk_receive_object()` never holding `publish_mutex` across 50 MiB SHA-256 or `fsync(directory_fd)` (L113–261), and epoch-safe `disk_delete_object()`/`disk_prune_object()` (L263–321).
- **`storage_main.c` (549 lines):** 8-worker RPC server `serve()` handling `OP_AUTH_HANDSHAKE`, `OP_PUT_FILE_START`, `OP_GET_FILE`, `OP_DELETE_FILE` (L104–188), paginated `32,759`-key inventory heartbeat & pruning `send_hb_batch()`/`heartbeat()`/`send_heartbeats()` (L190–447), and `main()` sending startup inventory **before** accepting writes (L449–549).

### 11.5 Venus Client Agent (`src/client/` → `bin/aegis-client`)
- **`cache.c` (862 lines — P4):** Atomic 64 KiB `copy_file_atomic()` (L90–199), `local.db` WAL bootstrap `cache_init_db()`/`cache_open_ctx()` (L219–344), `cache_put_local()` hashing outside `db_mutex` (L346–428), invalidation & `STALE_UNVERIFIED` helpers (L430–652), `find_latest_pending_local()` ordered by `created_at DESC, rowid DESC` (L654–685), `download_via_rpc()` (L687–769), and core `cache_read_file()` serving pending edits & `VALID` cache (`0 RPC`) online, pending edits (`read-your-own-writes`) or cached files (`STALE_UNVERIFIED`) offline, or `ERR_UNAVAILABLE_OFFLINE` (L771–862).
- **`state.c` (367 lines — P4):** `state_connect_and_auth()` with `goto cleanup` leak fix (L36–87), connectivity state machine `state_set_online()` waking `sync_cond` on reconnect and tagging `STALE_UNVERIFIED` on disconnect outside `state_mutex` (L111–140), `state_ping_once()` (L142–173), `state_handle_event_push()` (L175–193), `state_poll_versions_once()` invalidating changed entries and revalidating unchanged `STALE_UNVERIFIED` entries back to `VALID` (L195–272), and background `state_ping_thread` (3s) + `state_watch_thread` (persistent push + 5s poll fallback) (L274–367).
- **`offline_queue.c` (785 lines — P5):** Exclusive `O_CREAT|O_EXCL` `queue_copy_file()` (L79–214), crash-safe `link()`+`unlink()`+`fsync(dir_fd)` `queue_stage_file()` (L216–383), and `BEGIN IMMEDIATE` `queue_enqueue_upload()`/`queue_latest_pending_path()` (L385–785).
- **`syncer.c` (1,013 lines — P5):** Atomic FIFO `UPDATE ... RETURNING` `syncer_claim_next()` enforcing single `IN_FLIGHT` (L41–206), crash recovery `syncer_recover_inflight()` (L208–236), `syncer_finish_operation()` (L238–323), exponential backoff `1..30s` (L325–335), `syncer_send_upload()`/`syncer_recv_upload_result()` (L450–712), `syncer_rebase_followups()` rebasing queued follow-up edits cleanly after commits/conflicts (L781–828), `flock(sync.lock)`-serialized `syncer_run_once()` with post-conflict `v2` cache pull & Delete-After-Commit `unlink()` (L830–953), and `syncer_thread()` (L955–1013).
- **`client_main.c` (445 lines — P5):** Strict CLI parser `cli_parse_args()` (`upload`, `download [--no-cache]`, `ls`, `status`, `sync`, `daemon [--ui-port]`, L78–199), `cli_list_files()`/`cli_upload()` (L207–315), `sigwait()`-driven 4-thread `cli_daemon()` (L317–367), and `main()` (L369–445).

### 11.6 Localhost Web Dashboard & HTTP Bridge (`src/ui/` — Person 7)
- **`ui_http.c` (1,195 lines):** Growable RFC 8259 JSON builder `json_buf_t` (L27–142), HTTP/query parsers (L212–399), `GET /local/status`, `/local/files`, `/local/queue` ordered by `created_at DESC, rowid DESC` (L438–627), 4-file allowlisted static server blocking `/../../etc/passwd` (L629–688), CSRF-guarded (`X-Aegis-UI: 1`) streaming `POST /local/upload` up to 50 MiB waking `sync_cond` (L730–914), streaming `GET /local/download` with `X-Aegis-Source` header (L916–1033), and Same-Origin HTTP loop `ui_http_thread()` (L1116–1195).
- **Zero-CDN Frontend (`src/ui/web/`):** `index.html` (642 lines — 3 tabs + Upload/Edit + Conflict Resolve Modal `#resolve-modal` + `OP_PING` sparkline), `app.js` (1,850 lines — 2s dual poller, newest-first sorting `sortNewestFirst` L77–84, URL hash deep-linking `#files/#sync/#cluster` L1844–1847, offline viewing/editing of pending files L279–360, live SVG topology L607–740, clickable `RF=2` Replica Matrix L742–826, side-by-side Conflict Resolution Modal L1435–1623, XHR progress bar, keyboard shortcuts), and `styles.css` (1,656 lines — Swiss Technical Light & Oxide Obsidian Dark themes).

---

## 12. Concurrency Model, Lock Ordering & Crash/Memory Safety

### 12.1 Strict Lock Hierarchies (Deadlock Prevention)
1. **Coordinator Lock Order (`include/aegis_coord_internal.h:50-52`):**
   `1. ctx->db_mutex` → `2. ctx->node_table_mutex` → `3. hub->mutex` → `4. subscriber->queue_mutex`.
   - Never acquire an earlier lock while holding a later one; never hold any mutex across TCP `send`/`recv` or `fsync()`.
   - `repl_state_mutex` (`replication.c:29-30`) never nests with `ctx->db_mutex` (uses 3-phase snapshot compaction).
2. **Client Lock Order (`include/aegis_client_internal.h:58-60`):**
   `1. ctx->state_mutex` → `2. ctx->db_mutex`.
   - Cross-process safety: `syncer_run_once()` holds OS-level `flock(LOCK_EX)` on `<data_dir>/sync.lock` so CLI commands and the background daemon never race on `local.db` or `pending/`.
3. **Storage Disk Ring (`disk.c:21-51`):** `publish_mutex` only guards instant `stat`/`rename`/`unlink` and ring updates — never slow SHA-256 or `fsync(directory_fd)`.

### 12.2 Crash Durability & Memory Safety Invariants
- **Atomic File Writes Everywhere:** `tmp -> fsync -> SHA-256 verify -> rename()` (or `link()`+`unlink()`), plus `fsync()` on parent directories (`objects/`, `pending/`).
- **Delete-After-Commit:** Client never unlinks `pending/<op_id>` before Coordinator returns `COMMITTED`, `DEDUP`, or `CONFLICT` and `local.db` records it (and follow-ups are rebased).
- **Single-Exit `cleanup:` Goto Pattern:** Every heap buffer, FD, `sqlite3_stmt *`, and `EVP_MD_CTX *` is freed unconditionally on all error and success paths.
- **Zero Struct Padding Leaks & `SIGPIPE` Immunity:** `memset(&s, 0, sizeof(s))` before hashing/sending; `net_ignore_sigpipe()` at startup in every daemon.

---

## 13. Security Architecture & Threat Mitigations

| Threat | Mitigation Implemented | Code Location |
| :--- | :--- | :--- |
| **Network Eavesdropping / MITM** | OpenSSL `TLSv1.2+` (`TLS1_2_VERSION`) with `SSL_VERIFY_PEER` against Let's Encrypt or private Root CA (`gen-tls.sh`). | `src/common/net.c:49-86`, `deploy/aws/gen-tls.sh` |
| **Unauthorized RPC / API Access** | Mandatory `OP_AUTH_HANDSHAKE` and HTTP `Authorization: Bearer <token>` verified via constant-time `CRYPTO_memcmp()`. | `auth_config.c:60-80`, `coord_service.c`, `api_status.c:173-207` |
| **Accidental Public Unencrypted HTTP** | `api_status.c` refuses non-loopback bind without both TLS and token unless `AEGIS_HTTP_ALLOW_INSECURE_BIND=1` is set explicitly for local Docker. | `src/coordinator/api_status.c:308-319` |
| **Path Traversal (`../etc/passwd`)** | 3-layer guard: `aegis_validate_logical_name()` rejects `/`, `\`, `..`; Storage keys strictly match `<uuid>_v<ver>.dat`; `ui_http.c` serves only 4 allowlisted paths. | `auth_config.c:82-104`, `disk.c:76-102`, `ui_http.c:1095-1113` |
| **CSRF / Cross-Site Local Cache Theft** | `ui_http.c` omits wildcard `CORS *` (Same-Origin Policy), binds host port to `127.0.0.1`, and requires `X-Aegis-UI: 1` on `POST /local/upload` (`403` otherwise). | `src/ui/ui_http.c:183-210, 757-762`, `docker-compose.yml:131` |
| **SQL Injection** | 100% parameterized `sqlite3_prepare_v2()` + `sqlite3_bind_*()` across all DB modules. | `coord_db.c`, `cache.c`, `offline_queue.c`, `syncer.c`, `repair.c`, `replication.c` |
| **Cloud Storage Node Exposure** | AWS VPC Security Group `aegisfs-storage-sg` restricts `:9101–9103` strictly to `aegisfs-coord-sg`. | `deploy/aws/vpc-security-groups.md:33-41` |
| **Bit-Rot / Memory Exhaustion DoS** | Header & payload CRC32, end-to-end SHA-256, 50 MiB file bound, 64 KiB stream slices, 2 MiB control limit, bounded worker pools & 64-item callback queues. | `codec.c`, `net.c`, `replication.c`, `callbacks.c` |

---

## 14. Edge Cases & Subtle Engineering Safeguards

1. **Stream Draining Before Early Rejection (`coord_service.c:168-175`):** Coordinator drains `OP_DATA_CHUNK` + `OP_DATA_END` even for `OP_STATUS_DEDUP` retries so TCP framing never desynchronizes.
2. **Concurrent Online Upload Race (`AEGIS_ERR_CONFLICT_RETRY` — `coord_service.c:200-240`):** If two online clients upload the same file simultaneously, the runner-up automatically re-stages under a fresh conflict UUID and commits cleanly as `OP_STATUS_CONFLICT`.
3. **Bit-Rot Detection & Autonomous Eviction (`replication.c:608-743`):** A read SHA-256 mismatch fails over seamlessly to replica #2, deletes the corrupt replica row + disk file on replica #1, and lets `coord_repair_thread` heal onto node #3.
4. **Wiped-Disk Storage Rejoin (`storage_main.c:482-488`, `repair.c:50-134`):** Startup `COMPLETE` inventory runs *before* accepting writes; Coordinator removes phantom DB rows *before* marking the node `ONLINE` while protecting in-flight writes via `repl_snapshot_active_keys()`.
5. **Safe 1-of-2 Partial Rollback (`replication.c:576-590`):** Orphan copy on Node 1 is deleted only after confirming the key is neither staged nor committed in DB.
6. **Concurrent `PUT` Durability Ordering (`disk.c:159-251`):** Retried `PUT` matching an existing file still checks `durable_epoch < seen_epoch` and runs `fsync(directory_fd)` before ACKing.
7. **32,759-Key Heartbeat Pagination (`storage_main.c:360-409`):** Automatically paginates large inventories with `__AEGIS_INVENTORY_PARTIAL__` across fresh connections to stay under the 2 MiB frame bound.
8. **Chained Offline Edits, Rebase & Read-Your-Own-Writes (`cache.c:795-829`, `syncer.c:781-828`):** Reads prefer the latest `pending_ops` entry (even while online waiting to drain, and offline tagged `STALE_UNVERIFIED`), and `syncer_rebase_followups()` updates queued follow-up `base_version`s automatically after commits/conflicts.
9. **TLS Blocking Timeout Loop Fix & Stale Revalidation (`net.c:264-322`, `coord_service.c:329-376`, `state.c:244-262`):** Blocking TLS sockets break cleanly on `WANT_READ`/`WANT_WRITE` timeout (`ERR_NET_TIMEOUT`), watchers enable TCP keepalives, and reconnect polling promotes unchanged `STALE_UNVERIFIED` files straight back to `VALID`.
10. **Dual-Bridge Docker Offline Trick (`docker-compose.yml:168-177`):** `aegisfs_host_ui` sorts before `aegisfs_net`, pinning host port `127.0.0.1:8081` there so Chrome UI stays live even after `docker network disconnect aegisfs_net client-a`.

---

# Part V — Building, Deploying, Testing & Governance

## 15. Build System (`Makefile`) & Environment Variables Reference

### 15.1 Key `Makefile` Targets (187 lines)
Flags: `-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -O2 -Iinclude -pthread` (`-fsanitize=address,undefined` for ASan/tests).

| Command | Purpose |
| :--- | :--- |
| `make check-headers` | Standalone syntax check on all 3 primary headers (`-fsyntax-only`). |
| `make all` | Builds `build/libaegis_common.a`, `build/ui_http.o`, `bin/aegis-coordinator`, `bin/aegis-storage`, `bin/aegis-client`. |
| `make asan` | Compiles all 3 daemons (`bin/aegis-*-asan`) + `test_ui_http` with ASan + UBSan. |
| `make test-unit` | Runs all 7 ASan/UBSan C unit tests (`test-common`, `test-coord`, `test-callbacks`, `test-cache`, `test-sync`, `test-storage`, `test-ui`). Note: `test-sync` compiles `client_main.c` with `-Dmain=aegis_client_cli_main` to unit-test CLI parsing directly. |
| `make docker-up` / `docker-down` | Boots / tears down the 6-container Docker Chaos Lab. |
| `make test-e2e` / `test-e2e-fast` | Runs automated E2E Scenarios 1–5 (`300s` official disconnect vs. `15s` fast smoke). |
| `make clean` | Removes `build/` and `bin/`. |

### 15.2 Complete Environment Variables Reference

| Variable | Default | Used By | Purpose |
| :--- | :--- | :--- | :--- |
| `AEGIS_BIND_IP` | `0.0.0.0` | Coord, Storage | Listen IP for Binary RPC & Coord HTTP `:8080`. |
| `AEGIS_PORT` / `AEGIS_COORD_PORT` | `9000` | Coord, Storage, Client | Coordinator Binary RPC TCP port (`--port` overrides). |
| `AEGIS_COORD_HOST` | `127.0.0.1` | Storage, Client | Coordinator hostname/IP (`coordinator` in Docker, domain on AWS). |
| `AEGIS_HTTP_PORT` | `8080` | Coordinator | Coordinator Telemetry HTTP/HTTPS API port (`--http-port` overrides). |
| `AEGIS_HTTP_ALLOW_INSECURE_BIND` | `0` (`1` in Docker) | Coordinator | Opt-in for unauthenticated HTTP on non-loopback inside local Docker only. |
| `AEGIS_NODE_ID` / `AEGIS_STORAGE_HOST` / `AEGIS_STORAGE_PORT` | `storage-1` / `$NODE_ID` / `9101` | Storage | Storage node ID, advertised host/IP in heartbeat, and RPC port (`9101–9103`). |
| `AEGIS_CLIENT_ID` | `client-a` | Client | Unique client ID used in auth handshake and `.conflict-<client>-<ts>` names. |
| `AEGIS_DATA_DIR` | `./data` | All 3 daemons | Persistent data root (`coordinator.db`, `objects/`, `local.db` + `cache/` + `pending/`). |
| `AEGIS_UI_BIND_IP` / `AEGIS_UI_PORT` / `AEGIS_UI_WEB_DIR` | `0.0.0.0` / `8081` / `src/ui/web` | Client (`ui_http.c`) | Localhost Web Dashboard bind IP, port, and static asset directory. |
| `AEGIS_COORD_HTTP_URL` | `http://<coord>:8080` | Client (`ui_http.c`) | Coordinator telemetry URL advertised to browser via `/local/status`. |
| `AEGIS_CLIENT_TOKEN` | *(empty)* | All 3 daemons | Shared bearer token for `OP_AUTH_HANDSHAKE` and `:8080` (mandatory on AWS). |
| `AEGIS_TLS_ENABLED` / `AEGIS_TLS_ENABLE` | `0` | All 3 daemons | Enables OpenSSL `TLSv1.2+` encryption (`1` or `true`). |
| `AEGIS_TLS_CERT` / `KEY` / `CA` | *(empty)* | All 3 daemons | PEM paths for server certificate, private key, and Root CA. |
| `AEGIS_IO_TIMEOUT_MS` | `10000` | Common | Default socket timeout (`100..600000 ms`). |

---

## 16. Deployment: Docker Chaos Lab & AWS EC2 Cloud (FinOps)

- **Multi-Stage Dockerfiles (`deploy/Dockerfile.{coord,storage,client}`):** Build stage compiles C11 binaries on `debian:bookworm-slim`; runtime stage ships only `libsqlite3-0`, `libssl3`, `ca-certificates`, compiled binary, and persistent `/data` volume.
- **6-Container Chaos Lab (`deploy/docker-compose.yml`):** `coordinator`, `storage-1..3`, `client-a`, `client-b` with 6 isolated named volumes and 2 bridge networks (`aegisfs_host_ui` + `aegisfs_net`).
- **AWS EC2 Cloud (`deploy/aws/`):**
  - **Region:** Singapore `ap-southeast-1` (same AZ `ap-southeast-1a`, ~35–50 ms RTT from Vietnam, `$0` intra-AZ replication traffic).
  - **Multi-EC2 (Optimal):** `1x t3.micro`/`t4g.nano` Coordinator + `3x` Storage EC2s (`8 GiB gp3`, no NAT Gateway — saves ~$43/mo, total ~$0.00–$0.20 per demo session). Isolated via `aegisfs-coord-sg` and `aegisfs-storage-sg`.
  - **Scripts:** `gen-tls.sh` (2048-bit private Root CA + SAN Server cert) and `ec2-setup.sh` (`--mode single|coordinator|storage`, `--letsencrypt`, generates 192-bit token into `chmod 600` `/etc/aegisfs/coord.env`).

---

## 17. Testing & Quality Assurance (Unit Tests + E2E Chaos Suite)

### 17.1 All 7 C11 Unit Test Suites (ASan + UBSan)

| Binary | File (Lines) | Coverage Highlights |
| :--- | :--- | :--- |
| `test_common` | `tests/unit/test_common.c` (233) | Endianness, 32B frame + 1-bit CRC32 flip, IEEE CRC32, SHA-256(`"abc"`), UUID v4, path guard, token auth, 64-task pool, 200 KiB TCP stream. |
| `test_coord_db` | `tests/unit/test_coord_db.c` (732) | WAL mode, conflict naming/truncation, `v1`→dedup→`v2`→offline conflict + `AEGIS_ERR_CONFLICT_RETRY`, `DEGRADED`→`HEALTHY`, DB restart, loopback RPC. |
| `test_callbacks` | `tests/unit/test_callbacks.c` (312) | `socketpair()` push stream, origin filtering, 200-event ring wraparound (`205` pushes), JSON escaping, live HTTP `:8080` endpoints. |
| `test_cache` | `tests/unit/test_cache.c` (414) | Warm hit (`0 RPC`), SHA-256 disk tamper rejection, invalidation, offline `STALE_UNVERIFIED` + `ERR_UNAVAILABLE_OFFLINE`, mock server RPCs. |
| `test_sync` | `tests/unit/test_sync.c` (1,831) | Queue DB reopen, exclusive copy & >50 MiB guard, atomic staging, `IN_FLIGHT` protection, strict FIFO, crash recovery, conflict finish, backoff `1..30s`, upload RPC, CLI parser. |
| `test_storage_repair` | `tests/unit/test_storage_repair.c` (752) | Key validation & epoch pruning, `RF=2` partial rollback & concurrency, failover + bit-rot eviction, multi-candidate repair, heartbeat reverse-reconcile race protection. |
| `test_ui_http` | `tests/unit/test_ui_http.c` (273) | `/local/status|files|queue`, static allowlist blocking `/../../etc/passwd`, Same-Origin (no `CORS *`), `POST /local/upload` CSRF `403` & real `201` enqueue, offline download `X-Aegis-Source: STALE_UNVERIFIED`, clean thread shutdown. |

### 17.2 Automated E2E Chaos Suite (`tests/e2e/run_e2e.sh` — 262 lines)
Runs Scenarios 1–5 automatically against the 6-container Docker Chaos Lab with `trap cleanup_safety EXIT` safety recovery, verifying bit-for-bit SHA-256 across uploads, cold/warm downloads, 300s real disconnect + restart durability + conflict copy, `storage-2` kill + failover + timed `RF=2` healing, and Coordinator restart.

---

## 18. Observability, Logging & Live Telemetry Dashboard

- **Structured Thread-Safe Logs (`log.c`):** Millisecond `stderr` logs with severity and `file:line`.
- **Coordinator HTTP/JSON API (`:8080`, `api_status.c`):** `/api/status`, `/api/files`, `/api/nodes`, `/api/events` (last 200 events from `callbacks.c`).
- **Client Local API (`:8081/:8082`, `ui_http.c`):** `/local/status`, `/local/files`, `/local/queue`, `/local/upload`, `/local/download` — works 100% offline.
- **Visual Control Plane (`src/ui/web/`):** 24-bar `OP_PING` heartbeat sparkline, deep-linked tabs (`#files`, `#sync`, `#cluster`), newest-first sorting, offline viewing/editing of queued pending files, live interactive SVG Topology, clickable 3-node `RF=2` Replica Placement Matrix, interactive side-by-side Conflict Resolution Modal, and Light/Dark themes.

---

## 19. Known Limitations, Future Roadmap & 7-Person Team Governance

### 19.1 Honest Limitations & Future Work

| Limitation | Reason (5-Day Scope) | Future Work |
| :--- | :--- | :--- |
| **Single Coordinator (Control-Plane SPOF)** | Single SQLite WAL node (metadata survives restart & clients survive offline, but live commits pause while down). | 3-node Coordinator HA using **Raft** consensus. |
| **Whole-File `RF = 2` (50 MiB limit)** | Avoids sub-file chunk GC and distributed chunk locking in 5 days. | 4 MiB content-addressed chunks (GFS/HDFS style) for multi-GB files. |
| **Simultaneous Loss of Both Replicas** | Losing 1 of 3 nodes heals automatically; losing both nodes holding a file makes it `FILE_UNAVAILABLE`. | Configurable `RF = 3` or Reed-Solomon erasure coding. |
| **Concurrent Watch Limit & No FUSE Mount** | Each `OP_WATCH_EVENTS` connection holds 1 thread in Coordinator's 32-worker pool; clients use CLI & Web UI instead of kernel FUSE. | Single shared `epoll`/`poll` event broadcaster for 100s+ clients + `libfuse3` POSIX mount + TTL version GC. |

### 19.2 4-Sprint Roadmap, 10–12 Min Storyline & 7-Person Team Ownership

- **4 Sprints across 5 Days:** **Sprint 1 (Day 1):** Frozen Day-1 headers + `libaegis_common.a` RPC/TLS/SHA-256 + SQLite WAL schemas + static UI; **Sprint 2 (Day 2–3 AM):** End-to-end 2-client sharing + `RF=2` replication + whole-file cache + localhost UI; **Sprint 3 (Day 3 PM–4 AM):** Real 300s `OP_PING` offline queue + follow-up rebase + `base_version` conflict copies + AFS callbacks + `RF=2` repair; **Sprint 4 (Day 4 PM–5):** 5-scenario Chaos E2E + AWS EC2 + Resolve UI + ASan/UBSan hardening.
- **10–12 Minute Cohesive Storyline ([`docs/09-presentation-and-demo.md`](file:///D:/LT/AegisFS/docs/09-presentation-and-demo.md)):** Tell one continuous engineering story — *(1) Topic 6 & AFS Problem → (2) Architecture & Why Every Connection Exists + 4 Sprints → (3) Pre-Demo Walkthrough of Every UI Screen & Block → (4) Live Demo with Visible Binary RPC Logs → (5) Architectural Invariants, Honest Limits & Q&A* — prioritizing depth over extra feature count.
- **Engineering Governance:** Frozen Day-1 headers (`include/aegis_*.h`, post-freeze edits require `[CONTRACT]` PR), protected `main` branch, Conventional Commits, peer review + clean `make all && make test-unit` under `-Werror` and ASan/UBSan:

| Role | Focus Area | Owned Files | Slides |
| :--- | :--- | :--- | :---: |
| **Person 1** | RPC Protocol, Net/TLS, Crypto, Auth & Common Lib | `include/aegis_{types,proto,common}.h`, `src/common/*.c`, `tests/unit/test_common.c` | 2–3 |
| **Person 2** | Vice Coordinator Core, SQLite WAL & Conflict Engine | `include/aegis_coord_internal.h`, `src/coordinator/{coord_main,coord_db,coord_service}.c`, `tests/unit/test_coord_db.c` | 4–5 |
| **Person 3** | AFS Callback Stream & Coordinator Telemetry API (`:8080`) | `src/coordinator/{callbacks,api_status}.c`, `tests/unit/test_callbacks.c` | 6–7 |
| **Person 4** | Venus Client Cache & Real Ping/Watch State Machine | `include/aegis_client_internal.h`, `src/client/{cache,state}.c`, `tests/unit/test_cache.c` | 8–9 |
| **Person 5** | Venus Offline Queue, FIFO Reconnect Syncer & CLI | `src/client/{client_main,offline_queue,syncer}.c`, `tests/unit/test_sync.c` | 10–11 |
| **Person 6** | Storage Nodes, `RF = 2` Replication & Self-Healing | `src/storage/{storage_main,disk}.c`, `src/coordinator/{replication,repair}.c`, `tests/unit/test_storage_repair.c` | 12–13 |
| **Person 7** | Web Dashboard UI, Docker Chaos Lab, AWS EC2, E2E & Makefile | `Makefile`, `src/ui/*`, `deploy/*`, `tests/e2e/run_e2e.sh`, `tests/unit/test_ui_http.c` | 1, 14–16 |
