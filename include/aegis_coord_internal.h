#ifndef AEGIS_COORD_INTERNAL_H
#define AEGIS_COORD_INTERNAL_H

#include <arpa/inet.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "aegis_common.h"
#include "aegis_proto.h"
#include "aegis_types.h"

#define AEGIS_COORD_HTTP_PORT_DEFAULT 8080u
#define AEGIS_COORD_POOL_WORKERS      32u
#define AEGIS_COORD_POOL_QUEUE        256u
#define AEGIS_STORAGE_HB_MISS_LIMIT   3
#define AEGIS_STORAGE_HB_TIMEOUT_MS   10000
#define AEGIS_ERR_CONFLICT_RETRY      (-11)

typedef enum {
    AEGIS_NODE_ONLINE  = 1,
    AEGIS_NODE_OFFLINE = 2
} aegis_node_status_t;

typedef struct cb_hub cb_hub_t;

typedef struct {
    char     node_id[32];
    char     host[AEGIS_MAX_HOST];
    uint16_t port;
    char     address[AEGIS_MAX_HOST + 8]; /* "host:port" */
    uint8_t  status;                      /* aegis_node_status_t */
    uint64_t free_bytes;
    int64_t  last_seen_ms;
} aegis_node_info_t;

typedef struct {
    char     file_id[AEGIS_UUID_STR_LEN];
    int64_t  version;
    char     node_id[32];
    char     host[AEGIS_MAX_HOST];
    uint16_t port;
    uint8_t  node_status;                 /* aegis_node_status_t */
    char     storage_key[AEGIS_STORAGE_KEY_LEN];
    int64_t  verified_at_ms;
} aegis_replica_info_t;

/* Lock acquisition order (MUST obey across all Coordinator modules):
   1. db_mutex -> 2. node_table_mutex -> 3. callback_hub_mutex (inside cb_hub_t).
   Never perform network send/recv or disk fsync while holding any mutex. */
typedef struct coord_ctx {
    aegis_config_t  cfg;
    uint16_t        http_port;
    char            data_dir[256];
    char            tmp_dir[300];
    sqlite3        *db;
    pthread_mutex_t db_mutex;
    pthread_mutex_t node_table_mutex;
    cb_hub_t       *cb_hub;
    void           *repair_mgr;
    SSL_CTX        *tls_ctx;
    aegis_pool_t   *pool;
    int             listen_fd;
    volatile int    running;
} coord_ctx_t;

/* ---- Wire byte-order helpers for multi-byte RPC struct fields ---- */

static inline void coord_meta_to_wire(const aegis_file_meta_t *in, aegis_file_meta_t *out) {
    memset(out, 0, sizeof(*out));
    memcpy(out, in, sizeof(*out));
    out->version         = (int64_t)aegis_htonll((uint64_t)in->version);
    out->size_bytes      = (int64_t)aegis_htonll((uint64_t)in->size_bytes);
    out->updated_unix_ms = (int64_t)aegis_htonll((uint64_t)in->updated_unix_ms);
}

static inline void coord_meta_from_wire(const aegis_file_meta_t *in, aegis_file_meta_t *out) {
    memset(out, 0, sizeof(*out));
    memcpy(out, in, sizeof(*out));
    out->file_id[AEGIS_UUID_STR_LEN - 1] = '\0';
    out->name[AEGIS_MAX_NAME - 1]        = '\0';
    out->sha256[AEGIS_SHA256_HEX - 1]    = '\0';
    out->version         = (int64_t)aegis_ntohll((uint64_t)in->version);
    out->size_bytes      = (int64_t)aegis_ntohll((uint64_t)in->size_bytes);
    out->updated_unix_ms = (int64_t)aegis_ntohll((uint64_t)in->updated_unix_ms);
}

static inline void coord_upload_start_to_wire(const rpc_upload_start_t *in,
                                              rpc_upload_start_t *out) {
    memset(out, 0, sizeof(*out));
    memcpy(out, in, sizeof(*out));
    out->base_version = (int64_t)aegis_htonll((uint64_t)in->base_version);
    out->total_size   = (int64_t)aegis_htonll((uint64_t)in->total_size);
}

static inline void coord_upload_start_from_wire(const rpc_upload_start_t *in,
                                                rpc_upload_start_t *out) {
    memset(out, 0, sizeof(*out));
    memcpy(out, in, sizeof(*out));
    out->operation_id[AEGIS_UUID_STR_LEN - 1]   = '\0';
    out->client_id[sizeof(out->client_id) - 1]  = '\0';
    out->name[AEGIS_MAX_NAME - 1]               = '\0';
    out->expected_sha256[AEGIS_SHA256_HEX - 1]  = '\0';
    out->base_version = (int64_t)aegis_ntohll((uint64_t)in->base_version);
    out->total_size   = (int64_t)aegis_ntohll((uint64_t)in->total_size);
}

static inline void coord_upload_result_to_wire(const rpc_upload_result_t *in,
                                               rpc_upload_result_t *out) {
    memset(out, 0, sizeof(*out));
    out->status = in->status;
    coord_meta_to_wire(&in->committed_file, &out->committed_file);
    coord_meta_to_wire(&in->conflict_file, &out->conflict_file);
    memcpy(out->message, in->message, sizeof(out->message));
    out->message[sizeof(out->message) - 1] = '\0';
}

static inline void coord_upload_result_from_wire(const rpc_upload_result_t *in,
                                                 rpc_upload_result_t *out) {
    memset(out, 0, sizeof(*out));
    out->status = in->status;
    coord_meta_from_wire(&in->committed_file, &out->committed_file);
    coord_meta_from_wire(&in->conflict_file, &out->conflict_file);
    memcpy(out->message, in->message, sizeof(out->message));
    out->message[sizeof(out->message) - 1] = '\0';
}

/* ---- Person 2: coord_db.c ---- */
int64_t coord_now_ms(void);

int  coord_db_open(coord_ctx_t *ctx, const char *db_path);
void coord_db_close(coord_ctx_t *ctx);

int  coord_db_format_conflict_name(const char *orig_name, const char *client_id,
                                   int64_t unix_sec, int attempt,
                                   char out_name[AEGIS_MAX_NAME]);

int  coord_db_prepare_upload(coord_ctx_t *ctx, const rpc_upload_start_t *req,
                             bool *is_dedup_out, rpc_upload_result_t *dedup_res_out,
                             char target_file_id_out[AEGIS_UUID_STR_LEN],
                             int64_t *target_version_out,
                             bool *expect_conflict_out);

int  coord_db_commit_upload(coord_ctx_t *ctx, const rpc_upload_start_t *req,
                            const char *staged_file_id, int64_t staged_version,
                            bool staged_for_conflict,
                            const char replica_nodes[][32], size_t replica_count,
                            rpc_upload_result_t *out_res);

int  coord_db_get_file(coord_ctx_t *ctx, const char *name, aegis_file_meta_t *out_meta);
int  coord_db_list_files(coord_ctx_t *ctx, aegis_file_meta_t **out_files, size_t *out_count);

int  coord_db_get_replicas(coord_ctx_t *ctx, const char *file_id, int64_t version,
                           aegis_replica_info_t *out_replicas, size_t max_replicas,
                           size_t *out_count);
int  coord_db_add_replica(coord_ctx_t *ctx, const char *file_id, int64_t version,
                          const char *node_id, const char *storage_key);
int  coord_db_upsert_node(coord_ctx_t *ctx, const char *node_id, const char *host,
                          uint16_t port, uint64_t free_bytes, int64_t seen_unix_ms);
int  coord_db_mark_stale_nodes_offline(coord_ctx_t *ctx, int64_t cutoff_unix_ms,
                                       size_t *marked_count_out);
int  coord_db_list_nodes(coord_ctx_t *ctx, aegis_node_info_t **out_nodes, size_t *out_count);

/* ---- Person 2: coord_service.c ----
   Wire conventions:
   - OP_LIST_FILES reply payload: N * aegis_file_meta_t (wire byte order), 0 bytes if empty.
   - OP_GET_VERSION reply payload: 1 * aegis_file_meta_t (wire byte order).
   - OP_DOWNLOAD_FILE: sends OP_DOWNLOAD_META (aegis_file_meta_t), then delegates chunk +
     OP_DATA_END streaming to repl_read_failover(). */
void coord_service_handle_conn(coord_ctx_t *ctx, aegis_conn_t *conn);
int  coord_service_dispatch_frame(coord_ctx_t *ctx, aegis_conn_t *conn,
                                  const aegis_proto_hdr_t *hdr, const void *payload,
                                  bool *authed_io);

/* ---- Person 3: callbacks.c & api_status.c ---- */
cb_hub_t *cb_hub_create(void);
void      cb_hub_destroy(cb_hub_t *hub);
void      cb_register_subscriber(cb_hub_t *hub, const char *client_id, aegis_conn_t *conn);
void      cb_unregister_subscriber(cb_hub_t *hub, const char *client_id);
void      cb_broadcast_event(cb_hub_t *hub, uint8_t ev_type, const aegis_file_meta_t *meta,
                             const char *origin_client_id, const char *detail);
void     *coord_http_api_thread(void *coord_ctx);

/* ---- Person 6: replication.c & repair.c ---- */
int   repl_write_rf2(coord_ctx_t *ctx, const char *storage_key, const char *staged_tmp_path,
                     const char *expected_sha256, char out_node_ids[2][32]);
int   repl_read_failover(coord_ctx_t *ctx, const char *file_id, int64_t version,
                         const char *expected_sha256, aegis_conn_t *client_conn);
int   repair_handle_heartbeat(coord_ctx_t *ctx, const rpc_storage_hb_t *hb,
                              const char *keys, aegis_conn_t *conn);
void *coord_repair_thread(void *coord_ctx);

#endif /* AEGIS_COORD_INTERNAL_H */
