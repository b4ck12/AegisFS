# 07 — gRPC & Protocol Buffers Contract (`proto/aegisfs.proto`)

This document specifies the **exact gRPC services and Protobuf messages** shared across the Coordinator, Storage Nodes, and Venus Client Agents.

---

## 1. Service & Streaming Design Rules

1. **Streaming Large Files (up to 50 MiB demo limit):**
   - `UploadFile`, `DownloadFile`, `PutFile`, and `GetFile` use gRPC streaming with **64 KiB** chunks (`bytes data = ...`) so memory usage stays flat and deadlines apply cleanly.
   - The first message in an upload stream carries metadata (`UploadMeta`); subsequent messages carry raw `bytes chunk`.
2. **Idempotency & Conflict Safety:**
   - Every mutation carries `operation_id` (UUID v4) and `base_version`.
   - Coordinator enforces `operation_id` deduplication and `base_version == current_version` atomically inside SQLite.
3. **Authentication & Transport:**
   - Client <-> Coordinator gRPC supports TLS + metadata header `authorization: Bearer <AEGIS_CLIENT_TOKEN>` (configurable via env for local Docker vs. AWS EC2).

---

## 2. Canonical `proto/aegisfs.proto` Specification

```protobuf
syntax = "proto3";

package aegisfs.v1;
option go_package = "github.com/aegisfs/aegisfs/gen/aegisfspb;aegisfspb";

// ============================================================================
// 1. Vice Coordinator Service (Client <-> Coordinator)
// ============================================================================
service CoordinatorService {
  rpc Ping(PingRequest) returns (PingResponse);
  rpc ListFiles(ListFilesRequest) returns (ListFilesResponse);
  rpc GetFileVersion(GetFileVersionRequest) returns (GetFileVersionResponse);
  rpc UploadFile(stream UploadFileRequest) returns (UploadFileResponse);
  rpc DownloadFile(DownloadFileRequest) returns (stream DownloadFileResponse);

  // AFS Callback Promise / Invalidation Stream
  rpc WatchEvents(WatchEventsRequest) returns (stream FileEvent);
}

enum OpResultStatus {
  OP_STATUS_UNSPECIFIED = 0;
  OP_STATUS_COMMITTED   = 1;
  OP_STATUS_CONFLICT    = 2; // base_version mismatch; conflict copy saved
  OP_STATUS_DEDUP       = 3; // operation_id already committed earlier
  OP_STATUS_ERROR       = 4;
}

enum FileHealthStatus {
  FILE_HEALTH_UNSPECIFIED = 0;
  FILE_HEALTHY            = 1; // >= RF (2) online replicas
  FILE_DEGRADED           = 2; // 1 online replica (repair pending/possible)
  FILE_UNAVAILABLE        = 3; // 0 online replicas
}

message PingRequest {
  string client_id = 1;
  int64  sent_unix_ms = 2;
}

message PingResponse {
  string server_id = 1;
  int64  server_unix_ms = 2;
}

message FileMetadata {
  string           file_id = 1;
  string           name = 2;
  int64            version = 3;
  string           sha256 = 4;
  int64            size_bytes = 5;
  FileHealthStatus health = 6;
  repeated string  replica_nodes = 7;
  int64            updated_unix_ms = 8;
}

message ListFilesRequest {
  string prefix = 1;
}

message ListFilesResponse {
  repeated FileMetadata files = 1;
}

message GetFileVersionRequest {
  string name = 1;
}

message GetFileVersionResponse {
  bool         exists = 1;
  FileMetadata metadata = 2;
}

message UploadMetadata {
  string operation_id = 1; // Client UUID for idempotent retries
  string client_id = 2;
  string name = 3;
  int64  base_version = 4; // 0 for new file, else cached base version
  string expected_sha256 = 5;
  int64  total_size = 6;
}

message UploadFileRequest {
  oneof payload {
    UploadMetadata meta = 1; // Sent first
    bytes          chunk = 2; // 64 KiB data slices
  }
}

message UploadFileResponse {
  OpResultStatus status = 1;
  FileMetadata   committed_file = 2;  // Current primary version (e.g. v2 on conflict)
  FileMetadata   conflict_file = 3;   // Populated only if status == OP_STATUS_CONFLICT
  string         message = 4;
}

message DownloadFileRequest {
  string name = 1;
}

message DownloadFileResponse {
  oneof payload {
    FileMetadata meta = 1;  // Sent first
    bytes        chunk = 2; // 64 KiB data slices
  }
}

message WatchEventsRequest {
  string client_id = 1;
}

enum EventType {
  EVENT_UNSPECIFIED   = 0;
  EVENT_FILE_UPDATED  = 1; // AFS Callback Break: invalidate client cache
  EVENT_FILE_CONFLICT = 2;
  EVENT_NODE_STATUS   = 3;
  EVENT_REPAIR_DONE   = 4;
}

message FileEvent {
  EventType    type = 1;
  FileMetadata file = 2;
  string       detail = 3;
  int64        timestamp_unix_ms = 4;
}

// ============================================================================
// 2. Storage Node Service (Coordinator <-> Storage Nodes)
// ============================================================================
service StorageService {
  rpc PutFile(stream PutFileRequest) returns (PutFileResponse);
  rpc GetFile(GetFileRequest) returns (stream GetFileResponse);
  rpc DeleteFile(DeleteFileRequest) returns (DeleteFileResponse);
  rpc Heartbeat(StorageHeartbeatRequest) returns (StorageHeartbeatResponse);
}

message PutFileMetadata {
  string storage_key = 1;     // Strictly "<file_id>_v<version>"
  string expected_sha256 = 2;
  int64  total_size = 3;
}

message PutFileRequest {
  oneof payload {
    PutFileMetadata meta = 1;
    bytes           chunk = 2;
  }
}

message PutFileResponse {
  bool   ok = 1;
  string actual_sha256 = 2;
  int64  stored_bytes = 3;
  string error_msg = 4;
}

message GetFileRequest {
  string storage_key = 1;
}

message GetFileResponse {
  oneof payload {
    PutFileMetadata meta = 1;
    bytes           chunk = 2;
  }
}

message DeleteFileRequest {
  string storage_key = 1;
}

message DeleteFileResponse {
  bool ok = 1;
}

message StorageHeartbeatRequest {
  string          node_id = 1;
  string          address = 2;
  int64           free_bytes = 3;
  repeated string stored_keys = 4; // Sent on startup/rejoin for stale-object pruning
}

message StorageHeartbeatResponse {
  bool            ok = 1;
  repeated string delete_keys = 2; // Obsolete keys Coordinator instructs node to prune
}
```
