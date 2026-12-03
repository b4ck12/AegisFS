#ifndef AEGIS_PROTO_H
#define AEGIS_PROTO_H

#include <stdint.h>
#include "aegis_types.h"

#define AEGIS_HDR_SIZE      32u
#define AEGIS_FLAG_RESPONSE 0x0001u

typedef enum {
    OP_AUTH_HANDSHAKE  = 0x01,
    OP_PING            = 0x02,
    OP_LIST_FILES      = 0x03,
    OP_GET_VERSION     = 0x04,
    OP_UPLOAD_START    = 0x05,
    OP_DOWNLOAD_FILE   = 0x06,
    OP_DOWNLOAD_META   = 0x07,
    OP_UPLOAD_RESULT   = 0x08,
    OP_WATCH_EVENTS    = 0x09,
    OP_EVENT_PUSH      = 0x0A,
    OP_DATA_CHUNK      = 0x10,
    OP_DATA_END        = 0x11,
    OP_PUT_FILE_START  = 0x20,
    OP_GET_FILE        = 0x21,
    OP_DELETE_FILE     = 0x22,
    OP_STORAGE_HB      = 0x23,
    OP_STORAGE_HB_RESP = 0x24
} aegis_opcode_t;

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

_Static_assert(sizeof(aegis_proto_hdr_t) == AEGIS_HDR_SIZE,
               "aegis_proto_hdr_t must be exactly 32 bytes");

typedef struct {
    char token[AEGIS_TOKEN_MAX_LEN];
    char client_id[AEGIS_MAX_HOST];
} rpc_auth_handshake_t;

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
    char name[AEGIS_MAX_NAME];
} rpc_file_name_req_t;

typedef struct {
    char    sha256[AEGIS_SHA256_HEX];
    int64_t total_size;
} rpc_data_end_t;

typedef struct {
    uint8_t           event_type;         /* aegis_event_type_t */
    aegis_file_meta_t file;
} rpc_event_push_t;

typedef struct {
    char    storage_key[AEGIS_STORAGE_KEY_LEN]; /* Strictly "<file_id>_v<version>" */
    char    expected_sha256[AEGIS_SHA256_HEX];
    int64_t total_size;
} rpc_put_file_start_t;

typedef struct {
    char storage_key[AEGIS_STORAGE_KEY_LEN];
} rpc_storage_key_req_t;

typedef struct {
    char     node_id[32];
    char     address[AEGIS_MAX_HOST];
    uint16_t port;
    uint64_t free_bytes;
    uint32_t key_count; /* >0 on startup/rejoin; followed by key_count * char[64] */
} rpc_storage_hb_t;

typedef struct {
    uint32_t delete_count; /* followed by delete_count * char[64] */
} rpc_storage_hb_resp_t;

#endif /* AEGIS_PROTO_H */
