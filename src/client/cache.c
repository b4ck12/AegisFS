#include "aegis_client_internal.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int ensure_dir_exists(const char *path) {
    struct stat st;
    if (path == NULL || path[0] == '\0') {
        return ERR_INVALID_ARG;
    }
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? AEGIS_OK : ERR_DISK_IO;
    }
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return ERR_DISK_IO;
    }
    return AEGIS_OK;
}

static int ensure_client_dirs(const char *data_dir) {
    char sub[320];
    int rc = ensure_dir_exists(data_dir);
    if (rc != AEGIS_OK) {
        return rc;
    }
    snprintf(sub, sizeof(sub), "%s/cache", data_dir);
    rc = ensure_dir_exists(sub);
    if (rc != AEGIS_OK) {
        return rc;
    }
    snprintf(sub, sizeof(sub), "%s/pending", data_dir);
    rc = ensure_dir_exists(sub);
    if (rc != AEGIS_OK) {
        return rc;
    }
    snprintf(sub, sizeof(sub), "%s/tmp", data_dir);
    return ensure_dir_exists(sub);
}

static void lowercase_hex64(const char *in, char out[AEGIS_SHA256_HEX]) {
    size_t i = 0;
    memset(out, 0, AEGIS_SHA256_HEX);
    if (in == NULL) {
        return;
    }
    for (i = 0; i < 64u && in[i] != '\0'; ++i) {
        out[i] = (char)tolower((unsigned char)in[i]);
    }
    out[i] = '\0';
}

static bool is_safe_file_id(const char *file_id) {
    size_t len = 0;
    if (file_id == NULL || file_id[0] == '\0') {
        return false;
    }
    len = strlen(file_id);
    if (len >= AEGIS_UUID_STR_LEN) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)file_id[i];
        if (!isalnum(c) && c != '-' && c != '_') {
            return false;
        }
    }
    return true;
}

static aegis_cache_state_t cache_state_from_str(const char *s) {
    if (s == NULL) {
        return CACHE_STATE_INVALIDATED;
    }
    if (strcmp(s, "VALID") == 0) {
        return CACHE_STATE_VALID;
    }
    if (strcmp(s, "STALE_UNVERIFIED") == 0) {
        return CACHE_STATE_STALE_UNVERIFIED;
    }
    return CACHE_STATE_INVALIDATED;
}

static int copy_file_atomic(const char *src_path, const char *tmp_dir, const char *dest_path,
                            int64_t *size_out, char sha_out[AEGIS_SHA256_HEX]) {
    char tmp_uuid[AEGIS_UUID_STR_LEN];
    char tmp_path[AEGIS_CLIENT_MAX_PATH_BUF];
    uint8_t buf[AEGIS_CHUNK_SLICE];
    int src_fd = -1;
    int tmp_fd = -1;
    EVP_MD_CTX *md = NULL;
    int64_t total = 0;
    int rc = AEGIS_OK;

    if (src_path == NULL || tmp_dir == NULL || dest_path == NULL) {
        return ERR_INVALID_ARG;
    }
    if (aegis_gen_uuid(tmp_uuid) != AEGIS_OK) {
        return ERR_DISK_IO;
    }
    snprintf(tmp_path, sizeof(tmp_path), "%s/%s.tmp", tmp_dir, tmp_uuid);

    src_fd = open(src_path, O_RDONLY);
    if (src_fd < 0) {
        return ERR_DISK_IO;
    }

    tmp_fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (tmp_fd < 0) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }

    if (sha256_ctx_init(&md) != AEGIS_OK) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }

    for (;;) {
        ssize_t n = read(src_fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            rc = ERR_DISK_IO;
            goto cleanup;
        }
        if (n == 0) {
            break;
        }
        if (sha256_ctx_update(md, buf, (size_t)n) != AEGIS_OK) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }
        size_t off = 0;
        while (off < (size_t)n) {
            ssize_t w = write(tmp_fd, buf + off, (size_t)n - off);
            if (w < 0) {
                if (errno == EINTR) {
                    continue;
                }
                rc = ERR_DISK_IO;
                goto cleanup;
            }
            off += (size_t)w;
        }
        total += (int64_t)n;
    }

    if (fsync(tmp_fd) != 0) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }
    if (close(tmp_fd) != 0) {
        tmp_fd = -1;
        rc = ERR_DISK_IO;
        goto cleanup;
    }
    tmp_fd = -1;

    if (sha_out != NULL) {
        if (sha256_ctx_final(md, sha_out) != AEGIS_OK) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }
    } else {
        char discard[AEGIS_SHA256_HEX];
        (void)sha256_ctx_final(md, discard);
    }

    if (rename(tmp_path, dest_path) != 0) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }
    if (size_out != NULL) {
        *size_out = total;
    }

cleanup:
    if (md != NULL) {
        EVP_MD_CTX_free(md);
    }
    if (src_fd >= 0) {
        close(src_fd);
    }
    if (tmp_fd >= 0) {
        close(tmp_fd);
    }
    if (rc != AEGIS_OK) {
        unlink(tmp_path);
    }
    return rc;
}

static int exec_sql_simple(sqlite3 *db, const char *sql) {
    char *errmsg = NULL;
    if (sqlite3_exec(db, sql, NULL, NULL, &errmsg) != SQLITE_OK) {
        AEGIS_LOG_ERR("SQLite error: %s", errmsg != NULL ? errmsg : "unknown");
        sqlite3_free(errmsg);
        return ERR_DB_IO;
    }
    return AEGIS_OK;
}

int64_t client_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        return (int64_t)time(NULL) * 1000LL;
    }
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

int cache_init_db(sqlite3 *db, const char *data_dir) {
    static const char *SCHEMA_SQL =
        "PRAGMA journal_mode=WAL;"
        "PRAGMA synchronous=NORMAL;"
        "PRAGMA busy_timeout=5000;"
        "CREATE TABLE IF NOT EXISTS cached_files ("
        "  file_id     TEXT PRIMARY KEY,"
        "  name        TEXT UNIQUE NOT NULL,"
        "  version     INTEGER NOT NULL,"
        "  sha256      TEXT NOT NULL,"
        "  size_bytes  INTEGER NOT NULL,"
        "  cache_state TEXT NOT NULL,"
        "  local_path  TEXT NOT NULL,"
        "  updated_at  INTEGER NOT NULL"
        ");"
        "CREATE TABLE IF NOT EXISTS pending_ops ("
        "  operation_id  TEXT PRIMARY KEY,"
        "  op_type       TEXT NOT NULL,"
        "  file_name     TEXT NOT NULL,"
        "  base_version  INTEGER NOT NULL,"
        "  pending_path  TEXT NOT NULL,"
        "  sha256        TEXT NOT NULL,"
        "  size_bytes    INTEGER NOT NULL,"
        "  sync_state    TEXT NOT NULL,"
        "  conflict_note TEXT NOT NULL DEFAULT '',"
        "  created_at    INTEGER NOT NULL"
        ");";

    int rc = AEGIS_OK;
    if (db == NULL || data_dir == NULL) {
        return ERR_INVALID_ARG;
    }
    rc = ensure_client_dirs(data_dir);
    if (rc != AEGIS_OK) {
        return rc;
    }
    return exec_sql_simple(db, SCHEMA_SQL);
}

int cache_open_ctx(client_ctx_t *ctx, const char *data_dir,
                   const char *coord_host, uint16_t coord_port,
                   const char *client_id) {
    char db_path[320];
    int rc = AEGIS_OK;

    if (ctx == NULL || data_dir == NULL || coord_host == NULL || client_id == NULL) {
        return ERR_INVALID_ARG;
    }

    memset(ctx, 0, sizeof(*ctx));
    (void)aegis_load_config(&ctx->cfg);
    snprintf(ctx->data_dir, sizeof(ctx->data_dir), "%s", data_dir);
    snprintf(ctx->cache_dir, sizeof(ctx->cache_dir), "%s/cache", data_dir);
    snprintf(ctx->pending_dir, sizeof(ctx->pending_dir), "%s/pending", data_dir);
    snprintf(ctx->tmp_dir, sizeof(ctx->tmp_dir), "%s/tmp", data_dir);
    snprintf(ctx->coord_host, sizeof(ctx->coord_host), "%s", coord_host);
    ctx->coord_port = coord_port;
    ctx->ui_port    = AEGIS_CLIENT_UI_PORT_DEFAULT;
    snprintf(ctx->client_id, sizeof(ctx->client_id), "%s", client_id);
    ctx->next_req_id = 1u;
    ctx->running     = 1;

    if (pthread_mutex_init(&ctx->db_mutex, NULL) != 0) {
        return ERR_DB_IO;
    }
    if (pthread_mutex_init(&ctx->state_mutex, NULL) != 0) {
        pthread_mutex_destroy(&ctx->db_mutex);
        return ERR_DB_IO;
    }
    if (pthread_cond_init(&ctx->sync_cond, NULL) != 0) {
        pthread_mutex_destroy(&ctx->state_mutex);
        pthread_mutex_destroy(&ctx->db_mutex);
        return ERR_DB_IO;
    }

    rc = ensure_client_dirs(data_dir);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    snprintf(db_path, sizeof(db_path), "%s/local.db", data_dir);
    if (sqlite3_open_v2(db_path, &ctx->db,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }

    rc = cache_init_db(ctx->db, data_dir);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    if (ctx->cfg.tls_enabled) {
        ctx->tls_ctx = net_tls_client_ctx(
            ctx->cfg.tls_ca_path[0] != '\0' ? ctx->cfg.tls_ca_path : NULL);
        if (ctx->tls_ctx == NULL) {
            rc = ERR_NET_TIMEOUT;
            goto cleanup;
        }
    }

    return AEGIS_OK;

cleanup:
    cache_close_ctx(ctx);
    return rc;
}

void cache_close_ctx(client_ctx_t *ctx) {
    if (ctx == NULL) {
        return;
    }
    ctx->running = 0;
    if (ctx->tls_ctx != NULL) {
        SSL_CTX_free(ctx->tls_ctx);
        ctx->tls_ctx = NULL;
    }
    if (ctx->db != NULL) {
        sqlite3_close(ctx->db);
        ctx->db = NULL;
    }
    pthread_cond_destroy(&ctx->sync_cond);
    pthread_mutex_destroy(&ctx->state_mutex);
    pthread_mutex_destroy(&ctx->db_mutex);
}

int cache_put_local(client_ctx_t *ctx, const aegis_file_meta_t *meta, const char *src_path) {
    static const char *UPSERT_SQL =
        "INSERT INTO cached_files "
        "(file_id, name, version, sha256, size_bytes, cache_state, local_path, updated_at) "
        "VALUES (?1, ?2, ?3, ?4, ?5, 'VALID', ?6, ?7) "
        "ON CONFLICT(file_id) DO UPDATE SET "
        "name=excluded.name, version=excluded.version, sha256=excluded.sha256, "
        "size_bytes=excluded.size_bytes, cache_state='VALID', "
        "local_path=excluded.local_path, updated_at=excluded.updated_at;";

    char expected_sha[AEGIS_SHA256_HEX];
    char actual_sha[AEGIS_SHA256_HEX];
    char cache_path[AEGIS_CLIENT_MAX_PATH_BUF];
    int64_t copied_size = 0;
    int64_t now_ms = 0;
    sqlite3_stmt *stmt = NULL;
    bool in_tx = false;
    int rc = AEGIS_OK;

    if (ctx == NULL || ctx->db == NULL || meta == NULL || src_path == NULL) {
        return ERR_INVALID_ARG;
    }
    if (!is_safe_file_id(meta->file_id) ||
        aegis_validate_logical_name(meta->name) != AEGIS_OK) {
        return ERR_INVALID_ARG;
    }

    lowercase_hex64(meta->sha256, expected_sha);
    snprintf(cache_path, sizeof(cache_path), "%s/%s", ctx->cache_dir, meta->file_id);

    /* Perform slow disk copy + fsync + SHA-256 outside db_mutex. */
    rc = copy_file_atomic(src_path, ctx->tmp_dir, cache_path, &copied_size, actual_sha);
    if (rc != AEGIS_OK) {
        return rc;
    }
    if (expected_sha[0] != '\0' && strcmp(actual_sha, expected_sha) != 0) {
        unlink(cache_path);
        return ERR_SHA256_MISMATCH;
    }

    now_ms = client_now_ms();
    pthread_mutex_lock(&ctx->db_mutex);

    rc = exec_sql_simple(ctx->db, "BEGIN IMMEDIATE;");
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    in_tx = true;

    if (sqlite3_prepare_v2(ctx->db, UPSERT_SQL, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_bind_text(stmt, 1, meta->file_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, meta->name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, meta->version);
    sqlite3_bind_text(stmt, 4, actual_sha, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 5, copied_size);
    sqlite3_bind_text(stmt, 6, cache_path, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 7, now_ms);

    if (sqlite3_step(stmt) != SQLITE_DONE) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_finalize(stmt);
    stmt = NULL;

    rc = exec_sql_simple(ctx->db, "COMMIT;");
    if (rc == AEGIS_OK) {
        in_tx = false;
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    if (in_tx) {
        (void)exec_sql_simple(ctx->db, "ROLLBACK;");
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int cache_get_entry(client_ctx_t *ctx, const char *name, aegis_cached_file_t *out_entry) {
    static const char *SELECT_SQL =
        "SELECT file_id, name, version, sha256, size_bytes, cache_state, local_path, updated_at "
        "FROM cached_files WHERE name = ?1;";

    sqlite3_stmt *stmt = NULL;
    int rc = ERR_NOT_FOUND;

    if (ctx == NULL || ctx->db == NULL || name == NULL || out_entry == NULL) {
        return ERR_INVALID_ARG;
    }
    if (aegis_validate_logical_name(name) != AEGIS_OK) {
        return ERR_INVALID_ARG;
    }

    memset(out_entry, 0, sizeof(*out_entry));
    pthread_mutex_lock(&ctx->db_mutex);

    if (sqlite3_prepare_v2(ctx->db, SELECT_SQL, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);

    int step = sqlite3_step(stmt);
    if (step == SQLITE_ROW) {
        const char *fid   = (const char *)sqlite3_column_text(stmt, 0);
        const char *fname = (const char *)sqlite3_column_text(stmt, 1);
        const char *sha   = (const char *)sqlite3_column_text(stmt, 3);
        const char *st    = (const char *)sqlite3_column_text(stmt, 5);
        const char *lpath = (const char *)sqlite3_column_text(stmt, 6);

        snprintf(out_entry->file_id, sizeof(out_entry->file_id), "%s", fid ? fid : "");
        snprintf(out_entry->name, sizeof(out_entry->name), "%s", fname ? fname : "");
        out_entry->version    = sqlite3_column_int64(stmt, 2);
        snprintf(out_entry->sha256, sizeof(out_entry->sha256), "%s", sha ? sha : "");
        out_entry->size_bytes = sqlite3_column_int64(stmt, 4);
        out_entry->cache_state = cache_state_from_str(st);
        snprintf(out_entry->local_path, sizeof(out_entry->local_path), "%s", lpath ? lpath : "");
        out_entry->updated_at_ms = sqlite3_column_int64(stmt, 7);
        rc = AEGIS_OK;
    } else if (step != SQLITE_DONE) {
        rc = ERR_DB_IO;
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int cache_list_entries(client_ctx_t *ctx, aegis_cached_file_t **out_entries, size_t *out_count) {
    static const char *LIST_SQL =
        "SELECT file_id, name, version, sha256, size_bytes, cache_state, local_path, updated_at "
        "FROM cached_files ORDER BY name ASC;";

    sqlite3_stmt *stmt = NULL;
    aegis_cached_file_t *arr = NULL;
    size_t cap = 0;
    size_t count = 0;
    int rc = AEGIS_OK;

    if (ctx == NULL || ctx->db == NULL || out_entries == NULL || out_count == NULL) {
        return ERR_INVALID_ARG;
    }
    *out_entries = NULL;
    *out_count   = 0;

    pthread_mutex_lock(&ctx->db_mutex);
    if (sqlite3_prepare_v2(ctx->db, LIST_SQL, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }

    for (;;) {
        int step = sqlite3_step(stmt);
        if (step == SQLITE_DONE) {
            break;
        }
        if (step != SQLITE_ROW) {
            rc = ERR_DB_IO;
            goto cleanup;
        }
        if (count == cap) {
            size_t new_cap = (cap == 0) ? 16u : cap * 2u;
            aegis_cached_file_t *grown = realloc(arr, new_cap * sizeof(*arr));
            if (grown == NULL) {
                rc = ERR_DB_IO;
                goto cleanup;
            }
            arr = grown;
            cap = new_cap;
        }

        aegis_cached_file_t *e = &arr[count];
        memset(e, 0, sizeof(*e));
        const char *fid   = (const char *)sqlite3_column_text(stmt, 0);
        const char *fname = (const char *)sqlite3_column_text(stmt, 1);
        const char *sha   = (const char *)sqlite3_column_text(stmt, 3);
        const char *st    = (const char *)sqlite3_column_text(stmt, 5);
        const char *lpath = (const char *)sqlite3_column_text(stmt, 6);

        snprintf(e->file_id, sizeof(e->file_id), "%s", fid ? fid : "");
        snprintf(e->name, sizeof(e->name), "%s", fname ? fname : "");
        e->version    = sqlite3_column_int64(stmt, 2);
        snprintf(e->sha256, sizeof(e->sha256), "%s", sha ? sha : "");
        e->size_bytes = sqlite3_column_int64(stmt, 4);
        e->cache_state = cache_state_from_str(st);
        snprintf(e->local_path, sizeof(e->local_path), "%s", lpath ? lpath : "");
        e->updated_at_ms = sqlite3_column_int64(stmt, 7);
        count++;
    }

    *out_entries = arr;
    *out_count   = count;
    arr = NULL;

cleanup:
    free(arr);
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int cache_invalidate_by_id(client_ctx_t *ctx, const char *file_id, int64_t new_version) {
    static const char *SQL =
        "UPDATE cached_files SET cache_state = 'INVALIDATED' "
        "WHERE file_id = ?1 AND (?2 <= 0 OR version < ?2);";

    sqlite3_stmt *stmt = NULL;
    int rc = AEGIS_OK;

    if (ctx == NULL || ctx->db == NULL || !is_safe_file_id(file_id)) {
        return ERR_INVALID_ARG;
    }

    pthread_mutex_lock(&ctx->db_mutex);
    if (sqlite3_prepare_v2(ctx->db, SQL, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_bind_text(stmt, 1, file_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, new_version);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        rc = ERR_DB_IO;
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int cache_invalidate_by_name(client_ctx_t *ctx, const char *name, int64_t new_version) {
    static const char *SQL =
        "UPDATE cached_files SET cache_state = 'INVALIDATED' "
        "WHERE name = ?1 AND (?2 <= 0 OR version < ?2);";

    sqlite3_stmt *stmt = NULL;
    int rc = AEGIS_OK;

    if (ctx == NULL || ctx->db == NULL || aegis_validate_logical_name(name) != AEGIS_OK) {
        return ERR_INVALID_ARG;
    }

    pthread_mutex_lock(&ctx->db_mutex);
    if (sqlite3_prepare_v2(ctx->db, SQL, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, new_version);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        rc = ERR_DB_IO;
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int cache_mark_all_stale_unverified(client_ctx_t *ctx) {
    static const char *SQL =
        "UPDATE cached_files SET cache_state = 'STALE_UNVERIFIED' "
        "WHERE cache_state = 'VALID';";

    int rc = AEGIS_OK;
    if (ctx == NULL || ctx->db == NULL) {
        return ERR_INVALID_ARG;
    }
    pthread_mutex_lock(&ctx->db_mutex);
    rc = exec_sql_simple(ctx->db, SQL);
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int cache_get_base_version(client_ctx_t *ctx, const char *name, int64_t *ver_out) {
    aegis_cached_file_t entry;
    int rc = AEGIS_OK;

    if (ctx == NULL || name == NULL || ver_out == NULL) {
        return ERR_INVALID_ARG;
    }
    rc = cache_get_entry(ctx, name, &entry);
    if (rc == ERR_NOT_FOUND) {
        *ver_out = 0;
        return AEGIS_OK;
    }
    if (rc != AEGIS_OK) {
        return rc;
    }
    *ver_out = entry.version;
    return AEGIS_OK;
}

static int find_latest_pending_local(client_ctx_t *ctx, const char *name,
                                     char path_out[AEGIS_CLIENT_MAX_PATH_BUF],
                                     char sha_out[AEGIS_SHA256_HEX]) {
    static const char *SQL =
        "SELECT pending_path, sha256 FROM pending_ops "
        "WHERE file_name = ?1 AND sync_state IN ('PENDING', 'IN_FLIGHT') "
        "ORDER BY created_at DESC, rowid DESC LIMIT 1;";

    sqlite3_stmt *stmt = NULL;
    int rc = ERR_NOT_FOUND;

    pthread_mutex_lock(&ctx->db_mutex);
    if (sqlite3_prepare_v2(ctx->db, SQL, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *pp  = (const char *)sqlite3_column_text(stmt, 0);
        const char *sha = (const char *)sqlite3_column_text(stmt, 1);
        snprintf(path_out, AEGIS_CLIENT_MAX_PATH_BUF, "%s", pp ? pp : "");
        lowercase_hex64(sha, sha_out);
        rc = (path_out[0] != '\0') ? AEGIS_OK : ERR_NOT_FOUND;
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

static int download_via_rpc(client_ctx_t *ctx, const char *name, const char *dest_path) {
    aegis_conn_t conn;
    rpc_file_name_req_t req;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;
    aegis_file_meta_t meta;
    char tmp_uuid[AEGIS_UUID_STR_LEN];
    char tmp_path[AEGIS_CLIENT_MAX_PATH_BUF];
    char actual_sha[AEGIS_SHA256_HEX];
    bool connected = false;
    int rc = AEGIS_OK;

    memset(&conn, 0, sizeof(conn));
    memset(&req, 0, sizeof(req));
    tmp_path[0] = '\0';

    rc = state_connect_and_auth(ctx, ctx->cfg.io_timeout_ms > 0 ? ctx->cfg.io_timeout_ms : 5000, &conn);
    if (rc != AEGIS_OK) {
        return rc;
    }
    connected = true;

    snprintf(req.name, sizeof(req.name), "%s", name);
    rc = net_send_frame(&conn, (uint8_t)OP_DOWNLOAD_FILE, state_next_req_id(ctx),
                        AEGIS_OK, &req, (uint32_t)sizeof(req));
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    rc = net_recv_frame(&conn, &hdr, &payload, (uint32_t)sizeof(aegis_file_meta_t) + 64u);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    if (hdr.msg_type != (uint8_t)OP_DOWNLOAD_META) {
        rc = ERR_NET_TIMEOUT;
        goto cleanup;
    }
    if (hdr.status_code != AEGIS_OK) {
        rc = hdr.status_code;
        goto cleanup;
    }
    if (hdr.payload_len != (uint32_t)sizeof(aegis_file_meta_t) || payload == NULL) {
        rc = ERR_INVALID_ARG;
        goto cleanup;
    }

    client_meta_from_wire((const aegis_file_meta_t *)payload, &meta);
    lowercase_hex64(meta.sha256, meta.sha256);
    free(payload);
    payload = NULL;

    if (aegis_gen_uuid(tmp_uuid) != AEGIS_OK) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }
    snprintf(tmp_path, sizeof(tmp_path), "%s/%s.dl", ctx->tmp_dir, tmp_uuid);

    rc = net_recv_file_stream(&conn, tmp_path, meta.size_bytes, actual_sha);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    if (meta.sha256[0] != '\0' && strcmp(actual_sha, meta.sha256) != 0) {
        rc = ERR_SHA256_MISMATCH;
        goto cleanup;
    }

    rc = cache_put_local(ctx, &meta, tmp_path);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    rc = copy_file_atomic(tmp_path, ctx->tmp_dir, dest_path, NULL, actual_sha);
    if (rc == AEGIS_OK) {
        AEGIS_LOG_INFO("RPC TX OP_DOWNLOAD_FILE file='%s' -> OP_DOWNLOAD_META v%lld bytes=%lld",
                       meta.name, (long long)meta.version, (long long)meta.size_bytes);
    }

cleanup:
    free(payload);
    if (tmp_path[0] != '\0') {
        unlink(tmp_path);
    }
    if (connected) {
        net_conn_close(&conn);
    }
    return rc;
}

int cache_read_file(client_ctx_t *ctx, const char *name, const char *dest_path,
                    bool no_cache, bool *used_cache_out, bool *is_stale_out) {
    aegis_cached_file_t entry;
    char actual_sha[AEGIS_SHA256_HEX];
    char pending_path[AEGIS_CLIENT_MAX_PATH_BUF];
    char pending_sha[AEGIS_SHA256_HEX];
    bool online = false;
    int rc = AEGIS_OK;

    if (used_cache_out != NULL) {
        *used_cache_out = false;
    }
    if (is_stale_out != NULL) {
        *is_stale_out = false;
    }
    if (ctx == NULL || ctx->db == NULL || name == NULL || dest_path == NULL) {
        return ERR_INVALID_ARG;
    }
    if (aegis_validate_logical_name(name) != AEGIS_OK) {
        return ERR_INVALID_ARG;
    }

    online = state_is_online(ctx);

    if (online) {
        if (!no_cache) {
            char pending_path[AEGIS_CLIENT_MAX_PATH_BUF];
            char pending_sha[AEGIS_SHA256_HEX];
            if (find_latest_pending_local(ctx, name, pending_path, pending_sha) == AEGIS_OK &&
                sha256_file(pending_path, actual_sha) == AEGIS_OK &&
                strcmp(actual_sha, pending_sha) == 0 &&
                copy_file_atomic(pending_path, ctx->tmp_dir, dest_path, NULL, actual_sha) == AEGIS_OK) {
                if (used_cache_out != NULL) {
                    *used_cache_out = true;
                }
                return AEGIS_OK;
            }
        }
        if (!no_cache && cache_get_entry(ctx, name, &entry) == AEGIS_OK &&
            entry.cache_state == CACHE_STATE_VALID && entry.local_path[0] != '\0') {
            if (sha256_file(entry.local_path, actual_sha) == AEGIS_OK &&
                strcmp(actual_sha, entry.sha256) == 0) {
                rc = copy_file_atomic(entry.local_path, ctx->tmp_dir, dest_path, NULL, actual_sha);
                if (rc == AEGIS_OK) {
                    if (used_cache_out != NULL) {
                        *used_cache_out = true;
                    }
                    AEGIS_LOG_INFO("CACHE_HIT (0 RPC) file='%s' v%lld",
                                   entry.name, (long long)entry.version);
                    return AEGIS_OK;
                }
            } else {
                (void)cache_invalidate_by_id(ctx, entry.file_id, 0);
            }
        }
        return download_via_rpc(ctx, name, dest_path);
    }

    /* Offline path: prefer latest local pending edit if present, else cached whole file. */
    if (find_latest_pending_local(ctx, name, pending_path, pending_sha) == AEGIS_OK) {
        if (sha256_file(pending_path, actual_sha) == AEGIS_OK &&
            (pending_sha[0] == '\0' || strcmp(actual_sha, pending_sha) == 0)) {
            rc = copy_file_atomic(pending_path, ctx->tmp_dir, dest_path, NULL, actual_sha);
            if (rc == AEGIS_OK) {
                if (used_cache_out != NULL) {
                    *used_cache_out = true;
                }
                if (is_stale_out != NULL) {
                    *is_stale_out = true;
                }
                return AEGIS_OK;
            }
        }
    }

    if (cache_get_entry(ctx, name, &entry) == AEGIS_OK && entry.local_path[0] != '\0') {
        if (sha256_file(entry.local_path, actual_sha) == AEGIS_OK &&
            strcmp(actual_sha, entry.sha256) == 0) {
            rc = copy_file_atomic(entry.local_path, ctx->tmp_dir, dest_path, NULL, actual_sha);
            if (rc == AEGIS_OK) {
                if (used_cache_out != NULL) {
                    *used_cache_out = true;
                }
                if (is_stale_out != NULL) {
                    *is_stale_out = true;
                }
                return AEGIS_OK;
            }
        }
        return ERR_SHA256_MISMATCH;
    }

    return ERR_UNAVAILABLE_OFFLINE;
}
