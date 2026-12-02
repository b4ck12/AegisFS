# Role 1: gRPC / Protobuf Contracts, Transport & Security Lead (14.28%)

**Module Group:** Proto, Shared Transport & Security  
**Branch:** `feat/p1-grpc-contracts`  
**Target:** Own `proto/aegisfs.proto`, generated Go stubs (`gen/aegisfspb/`), shared streaming/SHA-256/config/TLS/token utilities (`pkg/common/`), and RPC contract tests.

---

## 1. Owned Files

| File | Responsibility |
| :--- | :--- |
| `go.mod` / `go.sum` | Go module setup (`google.golang.org/grpc`, `protobuf`, SQLite driver, UUID) |
| `proto/aegisfs.proto` | Authoritative `.proto` contract for `CoordinatorService` & `StorageService` |
| `gen/aegisfspb/*` | Generated Go Protobuf + gRPC client/server interfaces |
| `pkg/common/config.go` | Environment-variable loader with validation & defaults |
| `pkg/common/auth.go` | TLS credentials loader + gRPC bearer-token unary/stream interceptors |
| `pkg/common/hash.go` | Streaming SHA-256 helper + 64 KiB chunk copy utilities + safe filename validation |
| `pkg/common/logger.go` | Structured timestamped logger |
| `tests/unit/common_test.go` | Unit tests for token auth, TLS config, filename traversal guard, SHA-256 |

---

## 2. Core Contracts Exposed to Team

- Generated gRPC clients/servers in `gen/aegisfspb` (`CoordinatorServiceClient`, `StorageServiceClient`).
- `common.LoadTLSServerCreds(...)` / `common.LoadTLSClientCreds(...)`
- `common.BearerAuthUnaryInterceptor(token)` & `common.BearerAuthStreamInterceptor(token)`
- `common.ValidateLogicalFilename(name string) error` (rejects `..`, NUL, control chars)
- `common.ComputeFileSHA256(path string) (string, int64, error)`

---

## 3. Staged Checklist

- **Stage 0 (Freeze):** Lead `.proto` review with all 7 members; generate `gen/aegisfspb/` and commit baseline `go.mod`.
- **Stage 1 (Roadmaps 1–2):** Implement `pkg/common/` (`config`, `hash`, `logger`, `auth` interceptors) and `common_test.go` passing `go test -race`.
- **Stage 2 (Roadmaps 3–4):** Enforce bounded RPC deadlines & TLS/token metadata cleanly across Coordinator and Client streaming calls.
- **Stage 3 (Roadmaps 5–6):** Support AWS EC2 TLS certificate verification for 2 laptops; capture RPC throughput & streaming latency metrics; build **Slides 2–3**.

---

## 4. Presentation Slides Owned (Slides 2–3)

- **Slide 2 — RPC Communication & `.proto` Design:** Why gRPC + Protocol Buffers; `CoordinatorService` / `StorageService` methods; 64 KiB streaming for 50 MiB files.
- **Slide 3 — Security, Deadlines & Integrity:** Bearer token + TLS transport for AWS, bounded RPC deadlines, and SHA-256 verification.
