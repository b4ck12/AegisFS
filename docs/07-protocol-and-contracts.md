# 07 — C11 Binary RPC Protocol & Contracts (`include/aegis_proto.h`)

All network RPCs between **Client (`aegis-client`)**, **Coordinator (`aegis-coordinator`)**, and **Storage Nodes (`aegis-storage`)** share a single fixed **32-byte Big-Endian Frame Header** over TCP (with optional OpenSSL TLS wrapper for AWS EC2).

---

## 1. Frame Format & Streaming Rules

1. **Wire Format:** `[32-byte aegis_proto_hdr_t] + [payload_len bytes]`
2. **Byte Order:** Multi-byte integers inside `aegis_proto_hdr_t` and fixed RPC structs MUST be encoded/decoded via `htonl`/`ntohl` and `aegis_htonll`/`aegis_ntohll` in `src/common/codec.c`.
3. **Auth Handshake / Token:** Every control RPC connection sends `OP_AUTH_HANDSHAKE` (containing `AEGIS_CLIENT_TOKEN` + `client_id`) as its first frame when `AEGIS_CLIENT_TOKEN` is configured; unauthenticated sockets are closed immediately.
4. **Large File Streaming (up to 50 MiB):**
   - Uploads/Downloads send a metadata start frame (`OP_UPLOAD_START` / `OP_PUT_FILE_START` / `OP_DOWNLOAD_META`), followed by `N` frames of `OP_DATA_CHUNK` (`<= 65536` bytes each), terminated by `OP_DATA_END` (or `OP_UPLOAD_RESULT` response). This keeps RAM flat (~64 KiB buffer per connection).

---

## 2. Common Frame Header (`aegis_proto_hdr_t`, 32 Bytes)

```c
#define AEGIS_MAGIC         0x41454753u  /* "AEGS" */
#define AEGIS_PROTO_VER     2
#define AEGIS_CHUNK_SLICE   65536u       /* 64 KiB stream slice */
#define AEGIS_MAX_FILE_SIZE (50u * 1024u * 1024u) /* 50 MiB demo bound */
#define AEGIS_MAX_NAME      256
#define AEGIS_MAX_HOST      64
#define AEGIS_UUID_STR_LEN  37           /* 36 chars + NUL */
#define AEGIS_SHA256_HEX    65           /* 64 hex + NUL */

typedef struct {
    uint32_t magic;         /* 0..3:   AEGIS_MAGIC */
    uint8_t  version;       /* 4:      AEGIS_PROTO_VER */
    uint8_t  msg_type;      /* 5:      aegis_opcode_t */
    uint16_t flags;         /* 6..7:   bit 0 = IS_RESPONSE */
    uint64_t request_id;    /* 8..15:  correlation ID */
    int32_t  status_code;   /* 16..19: aegis_err_t (0 on success) */
    uint32_t payload_len;   /* 20..23: payload bytes following header */
    uint32_t payload_crc32; /* 24..27: CRC32 of payload (0 if empty) */
    uint32_t header_crc32;  /* 28..31: CRC32 of bytes [0..27] */
} aegis_proto_hdr_t;
```

---

## 3. RPC Opcode Table

| Opcode | Value | Direction | Owner | Description |
| :--- | :--- | :--- | :--- | :--- |
| `OP_AUTH_HANDSHAKE` | `0x01` | Client/Storage -> Coord | P1 | Bearer token + client/node identity check |
| `OP_PING` | `0x02` | Client -> Coord | P2 / P4 | 3–5s real liveness check (`ONLINE`/`OFFLINE`) |
| `OP_LIST_FILES` | `0x03` | Client -> Coord | P2 | List shared files (`file_id`, `name`, `version`, `sha256`, `health`) |
| `OP_GET_VERSION` | `0x04` | Client -> Coord | P2 / P4 | Check latest `version` + `sha256` (5s polling fallback) |
| `OP_UPLOAD_START` | `0x05` | Client -> Coord | P2 / P5 | Begin upload (`operation_id`, `name`, `base_version`, `expected_sha256`, `size`) |
| `OP_DOWNLOAD_FILE` | `0x06` | Client -> Coord | P2 / P4 | Request file download; Coord replies `OP_DOWNLOAD_META` + chunks |
| `OP_DOWNLOAD_META` | `0x07` | Coord -> Client | P2 | File metadata before streaming `OP_DATA_CHUNK`s |
| `OP_UPLOAD_RESULT` | `0x08` | Coord -> Client | P2 / P5 | Result (`COMMITTED`, `CONFLICT`, `DEDUP`) + primary & conflict metadata |
| `OP_WATCH_EVENTS` | `0x09` | Client -> Coord | P3 / P4 | Subscribe persistent push stream for AFS callback breaks |
| `OP_EVENT_PUSH` | `0x0A` | Coord -> Client | P3 / P4 | Server push (`EVENT_FILE_UPDATED`, `EVENT_FILE_CONFLICT`, `EVENT_REPAIR_DONE`) |
| `OP_DATA_CHUNK` | `0x10` | Bidirectional | P1 / P2 / P6 | Raw `<= 64 KiB` byte slice inside upload/download/put/get stream |
| `OP_DATA_END` | `0x11` | Bidirectional | P1 / P2 / P6 | End-of-stream marker carrying final verified SHA-256 |
| `OP_PUT_FILE_START` | `0x20` | Coord -> Storage | P6 | Begin storing `<file_id>_v<version>` (`expected_sha256`, `total_size`) |
| `OP_GET_FILE` | `0x21` | Coord -> Storage | P6 | Fetch `<file_id>_v<version>` stream |
| `OP_DELETE_FILE` | `0x22` | Coord -> Storage | P6 | Delete obsolete `<file_id>_v<version>.dat` |
| `OP_STORAGE_HB` | `0x23` | Storage -> Coord | P6 | 3s heartbeat + `free_bytes` + optional startup `stored_keys` list |
| `OP_STORAGE_HB_RESP` | `0x24` | Coord -> Storage | P6 | Heartbeat ACK + obsolete `delete_keys` to prune on rejoin |

---

## 4. Key Payload Structs & Enums

```c
typedef enum {
    AEGIS_OK                = 0,
    ERR_INVALID_ARG         = -1,
    ERR_UNAUTHORIZED        = -2,
    ERR_NOT_FOUND           = -3,
    ERR_UNAVAILABLE_OFFLINE = -4,
    ERR_NO_HEALTHY_STORAGE  = -5,
    ERR_REPLICA_FAILED      = -6,  /* Could not achieve RF=2 write */
    ERR_SHA256_MISMATCH     = -7,
    ERR_NET_TIMEOUT         = -8,
    ERR_DB_IO               = -9,
    ERR_DISK_IO             = -10
} aegis_err_t;

typedef enum {
    OP_STATUS_COMMITTED = 1,
    OP_STATUS_CONFLICT  = 2,
    OP_STATUS_DEDUP     = 3,
    OP_STATUS_ERROR     = 4
} aegis_op_status_t;

typedef enum {
    FILE_HEALTHY     = 1, /* >= 2 ONLINE replicas */
    FILE_DEGRADED    = 2, /* 1 ONLINE replica */
    FILE_UNAVAILABLE = 3  /* 0 ONLINE replicas */
} aegis_file_health_t;

typedef struct {
    char     file_id[AEGIS_UUID_STR_LEN];
    char     name[AEGIS_MAX_NAME];
    int64_t  version;
    char     sha256[AEGIS_SHA256_HEX];
    int64_t  size_bytes;
    uint8_t  health;
    uint8_t  replica_count;
    char     replica_nodes[4][32];
    int64_t  updated_unix_ms;
} aegis_file_meta_t;

typedef struct {
    char    operation_id[AEGIS_UUID_STR_LEN];
    char    client_id[64];
    char    name[AEGIS_MAX_NAME];
    int64_t base_version;                 /* 0 for new file */
    char    expected_sha256[AEGIS_SHA256_HEX];
    int64_t total_size;
} rpc_upload_start_t;

typedef struct {
    uint8_t           status;             /* aegis_op_status_t */
    aegis_file_meta_t committed_file;
    aegis_file_meta_t conflict_file;      /* valid if status == OP_STATUS_CONFLICT */
    char              message[128];
} rpc_upload_result_t;

typedef struct {
    char    storage_key[64];              /* Strictly "<file_id>_v<version>" */
    char    expected_sha256[AEGIS_SHA256_HEX];
    int64_t total_size;
} rpc_put_file_start_t;

typedef struct {
    char     node_id[32];
    char     address[AEGIS_MAX_HOST];
    uint16_t port;
    uint64_t free_bytes;
    uint32_t key_count;                   /* >0 on startup/rejoin; followed by key_count * char[64] */
} rpc_storage_hb_t;
```
