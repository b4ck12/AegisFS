# 07 — Binary RPC Protocol & Header Contracts

This document defines the exact **wire-level C payload structs** for every opcode in AegisFS. All 7 team members use this specification as the single source of truth for `include/aegis_proto.h` during the Day-1 Morning Contract Freeze.

---

## 1. Wire Encoding Rules

1. **Frame Envelope:** Every RPC message is `[32-byte aegis_proto_hdr_t] + [payload_len bytes]`.
2. **Endianness:** Multi-byte integers in `aegis_proto_hdr_t` and fixed metadata structs MUST be converted with `htonl`/`ntohl` (32-bit) and `aegis_htonll`/`aegis_ntohll` (64-bit) inside `src/common/codec.c`.
3. **Strings:** Fixed char arrays (`char path[AEGIS_MAX_PATH]`) MUST always be zero-padded (`memset(..., 0, ...)`) and NUL-terminated.
4. **Streaming Raw Data (`OP_PUT_CHUNK`, `OP_GET_CHUNK`, `OP_MR_FETCH_SHUFFLE`):**
   - Instead of copying megabytes into a giant packed struct, send a small fixed metadata struct followed immediately by raw data bytes inside the same payload (`payload_len = sizeof(hdr_struct) + data_len`), OR send metadata frame followed by raw data frame.
   - **Standardized Choice for AegisFS:** Single frame where `payload = [fixed_meta_struct][raw_data_bytes]` so `payload_crc32` covers both metadata and bytes in one pass!

---

## 2. Common Frame Header (`aegis_proto_hdr_t`, 32 Bytes)

```c
#pragma pack(push, 1)
typedef struct {
    uint32_t magic;          /* 0x41454753 ("AEGS") */
    uint8_t  version;        /* AEGIS_PROTO_VERSION = 1 */
    uint8_t  msg_type;       /* aegis_opcode_t */
    uint16_t flags;          /* bit 0: IS_RESPONSE (0=req, 1=resp) */
    uint64_t request_id;     /* monotonic correlation ID */
    int32_t  status_code;    /* aegis_err_t (0 on request, err code on response) */
    uint32_t payload_len;    /* bytes following this 32B header */
    uint32_t payload_crc32;  /* CRC32 of payload (0 if payload_len == 0) */
    uint32_t header_crc32;   /* CRC32 of bytes [0..27] of this header */
} aegis_proto_hdr_t;
#pragma pack(pop)
```

---

## 3. Master <-> Client Control RPC Payloads

### 3.1 `OP_CREATE_FILE` (`0x01`)
```c
typedef struct {
    char     path[AEGIS_MAX_PATH];
    uint64_t file_size;
    uint32_t replication_factor; /* 0 -> use server default (3) */
    uint64_t client_id;
} rpc_create_file_req_t;

typedef struct {
    uint64_t lease_id;           /* Write lease token (P4) */
    uint64_t lease_expires_ms;
    uint32_t chunk_size;         /* Negotiated chunk size */
} rpc_create_file_resp_t;
```

### 3.2 `OP_ALLOC_CHUNK` (`0x02`)
```c
typedef struct {
    char     path[AEGIS_MAX_PATH];
    uint64_t lease_id;
    uint32_t chunk_index;        /* 0, 1, 2, ... */
} rpc_alloc_chunk_req_t;

typedef struct {
    uint64_t          chunk_id;
    uint64_t          version;
    uint32_t          target_count;
    aegis_node_info_t targets[8]; /* Up to RF targets selected by P2 Allocator */
} rpc_alloc_chunk_resp_t;
```

### 3.3 `OP_COMMIT_CHUNK` (`0x03`)
```c
typedef struct {
    char     path[AEGIS_MAX_PATH];
    uint64_t lease_id;
    uint64_t chunk_id;
    uint64_t version;
    uint32_t size_bytes;
    uint32_t crc32;
    uint32_t acked_count;
    uint32_t acked_node_ids[8];  /* Nodes that passed quorum write */
    uint8_t  is_final_chunk;     /* 1 -> releases write lease on commit */
} rpc_commit_chunk_req_t;
/* Response: header only (status_code = AEGIS_OK or ERR_*) */
```

### 3.4 `OP_GET_FILE_LOCS` (`0x04`)
```c
typedef struct {
    char path[AEGIS_MAX_PATH];
} rpc_get_locs_req_t;

typedef struct {
    uint64_t file_size;
    uint32_t chunk_count;
    /* Followed immediately by chunk_count * aegis_chunk_loc_entry_t */
} rpc_get_locs_resp_hdr_t;

typedef struct {
    uint64_t          chunk_id;
    uint64_t          version;
    uint32_t          size_bytes;
    uint32_t          crc32;
    uint32_t          replica_count;
    aegis_node_info_t replicas[8];
} aegis_chunk_loc_entry_t;
```

### 3.5 `OP_LIST_DIR` (`0x05`), `OP_DELETE_FILE` (`0x06`), `OP_STAT_FILE` (`0x07`)
```c
typedef struct {
    char path[AEGIS_MAX_PATH];   /* Directory prefix or file path */
} rpc_path_req_t;

typedef struct {
    char     path[AEGIS_MAX_PATH];
    uint64_t file_size;
    uint32_t chunk_count;
    uint32_t replication_factor;
    uint32_t healthy_chunks;     /* Chunks with live_replicas >= RF */
    uint64_t updated_at_ms;
} rpc_file_stat_t;

/* OP_LIST_DIR response: uint32_t count + count * rpc_file_stat_t */
/* OP_STAT_FILE response: rpc_file_stat_t */
/* OP_DELETE_FILE response: header only */
```

### 3.6 `OP_CLUSTER_STATUS` (`0x08`)
```c
/* Request: header only */
typedef struct {
    uint32_t total_nodes;
    uint32_t alive_nodes;
    uint32_t suspect_nodes;
    uint32_t dead_nodes;
    uint32_t total_chunks;
    uint32_t under_replicated_chunks;
    uint32_t pending_heal_tasks;
    uint64_t total_capacity_bytes;
    uint64_t used_capacity_bytes;
    /* Followed immediately by total_nodes * aegis_node_info_t */
} rpc_cluster_status_resp_t;
```

---

## 4. Master <-> ChunkServer Control & Healing Payloads

### 4.1 `OP_REGISTER_NODE` (`0x10`)
```c
typedef struct {
    uint32_t requested_node_id;  /* 0 = auto-assign, >0 = fixed node ID */
    char     host[AEGIS_MAX_HOST];
    uint16_t data_port;
    uint16_t mr_port;
    uint64_t free_bytes;
    uint64_t used_bytes;
} rpc_register_node_req_t;

typedef struct {
    uint32_t assigned_node_id;
    uint32_t hb_interval_sec;
} rpc_register_node_resp_t;
```

### 4.2 `OP_HEARTBEAT` (`0x11`)
```c
typedef struct {
    uint32_t node_id;
    uint64_t free_bytes;
    uint64_t used_bytes;
    uint32_t chunk_count;
    uint32_t active_conns;
} rpc_heartbeat_req_t;

typedef struct {
    uint64_t chunk_id;
    uint64_t version;
    char     src_host[AEGIS_MAX_HOST];
    uint16_t src_port;
} aegis_heal_order_t;

typedef struct {
    uint32_t heal_order_count;   /* Followed by heal_order_count * aegis_heal_order_t */
    uint32_t delete_chunk_count; /* Followed by delete_chunk_count * uint64_t chunk_id */
} rpc_heartbeat_resp_hdr_t;
```

### 4.3 `OP_FULL_BLOCK_REPORT` (`0x12`) & `OP_REPORT_CORRUPT` (`0x13`)
```c
typedef struct {
    uint64_t chunk_id;
    uint64_t version;
    uint32_t size_bytes;
    uint32_t crc32;
} aegis_block_entry_t;

typedef struct {
    uint32_t node_id;
    uint32_t block_count;        /* Followed by block_count * aegis_block_entry_t */
} rpc_block_report_req_hdr_t;

typedef struct {
    uint64_t chunk_id;
    uint32_t bad_node_id;
    uint32_t reporter_id;
    int32_t  reason_code;        /* ERR_CRC_MISMATCH or ERR_STALE_VERSION */
} rpc_report_corrupt_req_t;
```

---

## 5. Data-Plane ChunkServer Payloads

### 5.1 `OP_PUT_CHUNK` (`0x20`)
```c
typedef struct {
    uint64_t chunk_id;
    uint64_t version;
    uint32_t data_len;
    uint32_t expected_crc32;
} rpc_put_chunk_hdr_t;
/* Request payload: [rpc_put_chunk_hdr_t][data_len raw bytes] */
/* Response: header only (AEGIS_OK, ERR_CRC_MISMATCH, ERR_STALE_VERSION, ERR_DISK_IO) */
```

### 5.2 `OP_GET_CHUNK` (`0x21`)
```c
typedef struct {
    uint64_t chunk_id;
    uint64_t expected_version;   /* 0 = accept latest local version */
} rpc_get_chunk_req_t;

typedef struct {
    uint64_t chunk_id;
    uint64_t version;
    uint32_t data_len;
    uint32_t crc32;
} rpc_get_chunk_resp_hdr_t;
/* Response payload: [rpc_get_chunk_resp_hdr_t][data_len raw bytes] */
```

### 5.3 `OP_DELETE_CHUNK` (`0x22`) & `OP_REPLICATE_CHUNK` (`0x23`)
```c
typedef struct {
    uint64_t chunk_id;
} rpc_delete_chunk_req_t;

typedef struct {
    uint64_t chunk_id;
    uint64_t version;
    char     src_host[AEGIS_MAX_HOST];
    uint16_t src_port;
} rpc_replicate_chunk_req_t;
```

---

## 6. MapReduce RPC Payloads

### 6.1 `OP_MR_SUBMIT_JOB` (`0x30`) & `OP_MR_JOB_STATUS` (`0x31`)
```c
typedef enum {
    MR_JOB_WORDCOUNT = 1,
    MR_JOB_LOGSTATS  = 2
} mr_job_type_t;

typedef struct {
    uint32_t job_type;
    uint32_t num_reducers;
    char     input_dfs_path[AEGIS_MAX_PATH];
    char     output_dfs_path[AEGIS_MAX_PATH];
} rpc_mr_submit_req_t;

typedef struct {
    uint64_t job_id;
} rpc_mr_submit_resp_t;

typedef struct {
    uint64_t job_id;
} rpc_mr_status_req_t;

typedef struct {
    uint64_t job_id;
    uint8_t  state;              /* 0=PENDING, 1=MAP, 2=REDUCE, 3=DONE, 4=FAILED */
    uint32_t map_total;
    uint32_t map_done;
    uint32_t reduce_total;
    uint32_t reduce_done;
    uint32_t local_map_hits;
    uint32_t remote_map_fetches;
    uint64_t elapsed_ms;
} rpc_mr_status_resp_t;
```

### 6.2 `OP_MR_REGISTER_WORKER` (`0x32`), `OP_MR_ASSIGN_TASK` (`0x33`), `OP_MR_FETCH_SHUFFLE` (`0x34`)
```c
typedef struct {
    uint32_t dfs_node_id;        /* Matches co-located ChunkServer node_id */
    char     host[AEGIS_MAX_HOST];
    uint16_t mr_port;
} rpc_mr_register_req_t;

typedef struct {
    uint64_t job_id;
    uint32_t task_id;
    uint8_t  task_phase;         /* 1=MAP, 2=REDUCE */
    uint32_t job_type;
    uint32_t num_reducers;
    uint64_t chunk_id;           /* MAP: chunk to read */
    uint64_t chunk_version;
    aegis_node_info_t chunk_loc; /* Preferred local ChunkServer */
    char     output_dfs_path[AEGIS_MAX_PATH]; /* REDUCE output prefix */
} rpc_mr_assign_task_t;

typedef struct {
    uint64_t job_id;
    uint32_t map_task_id;
    uint32_t partition_id;       /* 0 .. num_reducers - 1 */
} rpc_mr_fetch_shuffle_req_t;
/* Shuffle response payload: [uint32_t byte_len] + serialized "key\tvalue\n" stream */
```
