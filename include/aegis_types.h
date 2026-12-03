#ifndef AEGIS_TYPES_H
#define AEGIS_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AEGIS_MAGIC          0x41454753u           /* "AEGS" */
#define AEGIS_PROTO_VER      2u
#define AEGIS_CHUNK_SLICE    65536u                /* 64 KiB stream slice */
#define AEGIS_MAX_FILE_SIZE  (50u * 1024u * 1024u) /* 50 MiB demo bound */
#define AEGIS_MAX_NAME       256
#define AEGIS_MAX_HOST       64
#define AEGIS_UUID_STR_LEN   37                    /* 36 chars + NUL */
#define AEGIS_SHA256_HEX     65                    /* 64 hex + NUL */
#define AEGIS_STORAGE_KEY_LEN 64
#define AEGIS_TOKEN_MAX_LEN  128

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

typedef enum {
    EVENT_FILE_UPDATED  = 1,
    EVENT_FILE_CONFLICT = 2,
    EVENT_REPAIR_DONE   = 3
} aegis_event_type_t;

typedef struct {
    char    file_id[AEGIS_UUID_STR_LEN];
    char    name[AEGIS_MAX_NAME];
    int64_t version;
    char    sha256[AEGIS_SHA256_HEX];
    int64_t size_bytes;
    uint8_t health;
    uint8_t replica_count;
    char    replica_nodes[4][32];
    int64_t updated_unix_ms;
} aegis_file_meta_t;

#endif /* AEGIS_TYPES_H */
