#ifndef AEGIS_CLIENT_INTERNAL_H
#define AEGIS_CLIENT_INTERNAL_H

#include <pthread.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "aegis_common.h"
#include "aegis_proto.h"
#include "aegis_types.h"

#define AEGIS_CLIENT_PING_INTERVAL_S  3
#define AEGIS_CLIENT_PING_TIMEOUT_MS  2000
#define AEGIS_CLIENT_POLL_INTERVAL_S  5
#define AEGIS_CLIENT_UI_PORT_DEFAULT  8081u
#define AEGIS_CLIENT_MAX_PATH_BUF     512

typedef enum {
    CACHE_STATE_VALID            = 1,
    CACHE_STATE_STALE_UNVERIFIED = 2,
    CACHE_STATE_INVALIDATED      = 3
} aegis_cache_state_t;

typedef enum {
    SYNC_STATE_PENDING   = 1,
    SYNC_STATE_IN_FLIGHT = 2,
    SYNC_STATE_SYNCED    = 3,
    SYNC_STATE_CONFLICT  = 4,
    SYNC_STATE_FAILED    = 5
} aegis_sync_state_t;

typedef struct {
    char                file_id[AEGIS_UUID_STR_LEN];
    char                name[AEGIS_MAX_NAME];
    int64_t             version;
    char                sha256[AEGIS_SHA256_HEX];
    int64_t             size_bytes;
    aegis_cache_state_t cache_state;
    char                local_path[AEGIS_CLIENT_MAX_PATH_BUF];
    int64_t             updated_at_ms;
} aegis_cached_file_t;

typedef struct {
    char               operation_id[AEGIS_UUID_STR_LEN];
    char               op_type[16]; /* "UPLOAD" | "UPDATE" */
    char               file_name[AEGIS_MAX_NAME];
    int64_t            base_version;
    char               pending_path[AEGIS_CLIENT_MAX_PATH_BUF];
    char               sha256[AEGIS_SHA256_HEX];
    int64_t            size_bytes;
    aegis_sync_state_t sync_state;
    char               conflict_note[256];
    int64_t            created_at_ms;
} aegis_pending_op_t;

/* Lock acquisition order (MUST obey across all Client modules):
   1. state_mutex -> 2. db_mutex.
   Never perform network send/recv or slow disk fsync while holding any mutex. */
typedef struct client_ctx {
    aegis_config_t  cfg;
    char            coord_host[AEGIS_MAX_HOST];
    uint16_t        coord_port;
    uint16_t        ui_port;
    char            client_id[AEGIS_MAX_HOST];
    char            data_dir[256];
    char            cache_dir[300];
    char            pending_dir[300];
    char            tmp_dir[300];
    sqlite3        *db;
    pthread_mutex_t db_mutex;
    bool            is_online;
    int64_t         last_ping_ms;
    pthread_mutex_t state_mutex;
    pthread_cond_t  sync_cond;
    SSL_CTX        *tls_ctx;
    uint64_t        next_req_id;
    volatile int    running;
} client_ctx_t;

/* ---- Wire byte-order helpers matching Coordinator conventions ---- */

static inline void client_meta_to_wire(const aegis_file_meta_t *in, aegis_file_meta_t *out) {
    memset(out, 0, sizeof(*out));
    memcpy(out, in, sizeof(*out));
    out->version         = (int64_t)aegis_htonll((uint64_t)in->version);
    out->size_bytes      = (int64_t)aegis_htonll((uint64_t)in->size_bytes);
    out->updated_unix_ms = (int64_t)aegis_htonll((uint64_t)in->updated_unix_ms);
}

static inline void client_meta_from_wire(const aegis_file_meta_t *in, aegis_file_meta_t *out) {
    memset(out, 0, sizeof(*out));
    memcpy(out, in, sizeof(*out));
    out->file_id[AEGIS_UUID_STR_LEN - 1] = '\0';
    out->name[AEGIS_MAX_NAME - 1]        = '\0';
    out->sha256[AEGIS_SHA256_HEX - 1]    = '\0';
    out->version         = (int64_t)aegis_ntohll((uint64_t)in->version);
    out->size_bytes      = (int64_t)aegis_ntohll((uint64_t)in->size_bytes);
    out->updated_unix_ms = (int64_t)aegis_ntohll((uint64_t)in->updated_unix_ms);
}

static inline void client_event_from_wire(const rpc_event_push_t *in, rpc_event_push_t *out) {
    memset(out, 0, sizeof(*out));
    out->event_type = in->event_type;
    client_meta_from_wire(&in->file, &out->file);
}

/* ---- Person 4: cache.c ---- */
int64_t client_now_ms(void);
int     cache_init_db(sqlite3 *db, const char *data_dir);
int     cache_open_ctx(client_ctx_t *ctx, const char *data_dir,
                       const char *coord_host, uint16_t coord_port,
                       const char *client_id);
void    cache_close_ctx(client_ctx_t *ctx);

int cache_read_file(client_ctx_t *ctx, const char *name, const char *dest_path,
                    bool no_cache, bool *used_cache_out, bool *is_stale_out);
int cache_put_local(client_ctx_t *ctx, const aegis_file_meta_t *meta, const char *src_path);
int cache_invalidate_by_id(client_ctx_t *ctx, const char *file_id, int64_t new_version);
int cache_invalidate_by_name(client_ctx_t *ctx, const char *name, int64_t new_version);
int cache_mark_all_stale_unverified(client_ctx_t *ctx);
int cache_get_base_version(client_ctx_t *ctx, const char *name, int64_t *ver_out);
int cache_get_entry(client_ctx_t *ctx, const char *name, aegis_cached_file_t *out_entry);
int cache_list_entries(client_ctx_t *ctx, aegis_cached_file_t **out_entries, size_t *out_count);

/* ---- Person 4: state.c ---- */
uint64_t state_next_req_id(client_ctx_t *ctx);
int      state_connect_and_auth(client_ctx_t *ctx, int timeout_ms, aegis_conn_t *conn_out);
bool     state_is_online(client_ctx_t *ctx);
int64_t  state_last_ping_ms(client_ctx_t *ctx);
void     state_set_online(client_ctx_t *ctx, bool online, int64_t now_ms);
int      state_ping_once(client_ctx_t *ctx);
int      state_poll_versions_once(client_ctx_t *ctx);
int      state_handle_event_push(client_ctx_t *ctx, const rpc_event_push_t *wire_ev);
void    *state_ping_thread(void *client_ctx);
void    *state_watch_thread(void *client_ctx);

/* ---- Person 5: offline_queue.c & syncer.c ---- */
int   queue_enqueue_upload(client_ctx_t *ctx, const char *local_src, const char *dfs_name,
                           int64_t base_version, char op_id_out[AEGIS_UUID_STR_LEN]);
int   queue_latest_pending_path(client_ctx_t *ctx, const char *dfs_name,
                                char path_out[AEGIS_CLIENT_MAX_PATH_BUF]);
int   syncer_run_once(client_ctx_t *ctx);
void *syncer_thread(void *client_ctx);

/* ---- Person 7: ui_http.c ---- */
void *ui_http_thread(void *client_ctx);

#endif /* AEGIS_CLIENT_INTERNAL_H */
