#include "aegis_coord_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *k_schema_sql =
    "PRAGMA journal_mode=WAL;"
    "PRAGMA synchronous=NORMAL;"
    "PRAGMA busy_timeout=5000;"
    "CREATE TABLE IF NOT EXISTS files ("
    "    file_id         TEXT PRIMARY KEY,"
    "    name            TEXT UNIQUE NOT NULL,"
    "    current_version INTEGER NOT NULL,"
    "    sha256          TEXT NOT NULL,"
    "    size_bytes      INTEGER NOT NULL,"
    "    status          TEXT NOT NULL,"
    "    updated_at      INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS replicas ("
    "    file_id         TEXT NOT NULL,"
    "    version         INTEGER NOT NULL,"
    "    node_id         TEXT NOT NULL,"
    "    storage_key     TEXT NOT NULL,"
    "    verified_at     INTEGER NOT NULL,"
    "    PRIMARY KEY (file_id, version, node_id)"
    ");"
    "CREATE TABLE IF NOT EXISTS operations ("
    "    operation_id    TEXT PRIMARY KEY,"
    "    file_id         TEXT NOT NULL,"
    "    result_version  INTEGER NOT NULL,"
    "    status          TEXT NOT NULL,"
    "    result_name     TEXT NOT NULL,"
    "    created_at      INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS storage_nodes ("
    "    node_id         TEXT PRIMARY KEY,"
    "    address         TEXT NOT NULL,"
    "    status          TEXT NOT NULL,"
    "    free_bytes      INTEGER NOT NULL,"
    "    last_seen       INTEGER NOT NULL"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_replicas_file_ver ON replicas(file_id, version);"
    "CREATE INDEX IF NOT EXISTS idx_operations_file ON operations(file_id);";

int64_t coord_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

static int exec_simple_sql(sqlite3 *db, const char *sql) {
    char *errmsg = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &errmsg);
    if (rc != SQLITE_OK) {
        AEGIS_LOG_ERR("sqlite3_exec failed (%d): %s", rc, errmsg != NULL ? errmsg : "unknown");
        sqlite3_free(errmsg);
        return ERR_DB_IO;
    }
    return AEGIS_OK;
}

static void copy_col_text(sqlite3_stmt *stmt, int col, char *dst, size_t dst_sz) {
    const unsigned char *txt = sqlite3_column_text(stmt, col);
    if (dst == NULL || dst_sz == 0) {
        return;
    }
    if (txt == NULL) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, dst_sz, "%s", (const char *)txt);
}

static void parse_host_port(const char *addr_in, char host_out[AEGIS_MAX_HOST], uint16_t *port_out) {
    const char *colon = NULL;

    host_out[0] = '\0';
    *port_out   = 0u;
    if (addr_in == NULL || addr_in[0] == '\0') {
        return;
    }

    colon = strrchr(addr_in, ':');
    if (colon != NULL && colon != addr_in && colon[1] != '\0') {
        size_t hlen = (size_t)(colon - addr_in);
        char *end = NULL;
        long p = strtol(colon + 1, &end, 10);

        if (hlen >= AEGIS_MAX_HOST) {
            hlen = AEGIS_MAX_HOST - 1u;
        }
        memcpy(host_out, addr_in, hlen);
        host_out[hlen] = '\0';
        if (end != colon + 1 && *end == '\0' && p > 0 && p <= 65535) {
            *port_out = (uint16_t)p;
        }
    } else {
        snprintf(host_out, AEGIS_MAX_HOST, "%s", addr_in);
    }
}

static const char *health_to_sql_status(uint8_t health) {
    switch (health) {
        case FILE_HEALTHY:     return "HEALTHY";
        case FILE_DEGRADED:    return "DEGRADED";
        case FILE_UNAVAILABLE: return "UNAVAILABLE";
        default:               return "UNAVAILABLE";
    }
}

/* Recompute files.status from ONLINE replica counts for one file or all files (file_id == NULL). */
static int sync_file_health_unlocked(sqlite3 *db, const char *file_id) {
    sqlite3_stmt *stmt = NULL;
    int rc = ERR_DB_IO;

    /* COALESCE treats unregistered test node IDs as ONLINE unless explicitly marked OFFLINE. */
    const char *sql_one =
        "UPDATE files SET status = ("
        "  SELECT CASE"
        "    WHEN COUNT(*) >= 2 THEN 'HEALTHY'"
        "    WHEN COUNT(*) = 1  THEN 'DEGRADED'"
        "    ELSE 'UNAVAILABLE'"
        "  END"
        "  FROM replicas r"
        "  LEFT JOIN storage_nodes s ON s.node_id = r.node_id"
        "  WHERE r.file_id = files.file_id"
        "    AND r.version = files.current_version"
        "    AND COALESCE(s.status, 'ONLINE') = 'ONLINE'"
        ") WHERE file_id = ?1;";

    const char *sql_all =
        "UPDATE files SET status = ("
        "  SELECT CASE"
        "    WHEN COUNT(*) >= 2 THEN 'HEALTHY'"
        "    WHEN COUNT(*) = 1  THEN 'DEGRADED'"
        "    ELSE 'UNAVAILABLE'"
        "  END"
        "  FROM replicas r"
        "  LEFT JOIN storage_nodes s ON s.node_id = r.node_id"
        "  WHERE r.file_id = files.file_id"
        "    AND r.version = files.current_version"
        "    AND COALESCE(s.status, 'ONLINE') = 'ONLINE'"
        ");";

    if (file_id != NULL) {
        if (sqlite3_prepare_v2(db, sql_one, -1, &stmt, NULL) != SQLITE_OK) {
            goto cleanup;
        }
        if (sqlite3_bind_text(stmt, 1, file_id, -1, SQLITE_STATIC) != SQLITE_OK) {
            goto cleanup;
        }
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            goto cleanup;
        }
        rc = AEGIS_OK;
    } else {
        rc = exec_simple_sql(db, sql_all);
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    return rc;
}

static int populate_replicas_and_health_unlocked(sqlite3 *db, aegis_file_meta_t *meta) {
    const char *sql =
        "SELECT r.node_id, COALESCE(s.status, 'ONLINE')"
        " FROM replicas r"
        " LEFT JOIN storage_nodes s ON s.node_id = r.node_id"
        " WHERE r.file_id = ?1 AND r.version = ?2"
        " ORDER BY (CASE WHEN COALESCE(s.status, 'ONLINE') = 'ONLINE' THEN 0 ELSE 1 END),"
        "          r.node_id ASC;";
    sqlite3_stmt *stmt = NULL;
    size_t online_cnt = 0;
    size_t total_cnt = 0;
    int rc = ERR_DB_IO;

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, meta->file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, meta->version) != SQLITE_OK) {
        goto cleanup;
    }

    for (;;) {
        int step_rc = sqlite3_step(stmt);
        if (step_rc == SQLITE_ROW) {
            const unsigned char *st = sqlite3_column_text(stmt, 1);
            bool is_online = (st != NULL && strcmp((const char *)st, "ONLINE") == 0);
            if (is_online) {
                online_cnt++;
            }
            if (total_cnt < 4u) {
                copy_col_text(stmt, 0, meta->replica_nodes[total_cnt],
                              sizeof(meta->replica_nodes[total_cnt]));
            }
            if (total_cnt < 255u) {
                total_cnt++;
            }
        } else if (step_rc == SQLITE_DONE) {
            break;
        } else {
            goto cleanup;
        }
    }

    meta->replica_count = (uint8_t)total_cnt;
    if (online_cnt >= 2u) {
        meta->health = (uint8_t)FILE_HEALTHY;
    } else if (online_cnt == 1u) {
        meta->health = (uint8_t)FILE_DEGRADED;
    } else {
        meta->health = (uint8_t)FILE_UNAVAILABLE;
    }
    rc = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    return rc;
}

static int load_file_meta_unlocked(sqlite3 *db, const char *name, aegis_file_meta_t *out_meta) {
    const char *sql =
        "SELECT file_id, name, current_version, sha256, size_bytes, updated_at"
        " FROM files WHERE name = ?1;";
    sqlite3_stmt *stmt = NULL;
    int step_rc = 0;
    int rc = ERR_DB_IO;

    memset(out_meta, 0, sizeof(*out_meta));

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC) != SQLITE_OK) {
        goto cleanup;
    }

    step_rc = sqlite3_step(stmt);
    if (step_rc == SQLITE_DONE) {
        rc = ERR_NOT_FOUND;
        goto cleanup;
    }
    if (step_rc != SQLITE_ROW) {
        goto cleanup;
    }

    copy_col_text(stmt, 0, out_meta->file_id, sizeof(out_meta->file_id));
    copy_col_text(stmt, 1, out_meta->name, sizeof(out_meta->name));
    out_meta->version         = sqlite3_column_int64(stmt, 2);
    copy_col_text(stmt, 3, out_meta->sha256, sizeof(out_meta->sha256));
    out_meta->size_bytes      = sqlite3_column_int64(stmt, 4);
    out_meta->updated_unix_ms = sqlite3_column_int64(stmt, 5);

    sqlite3_finalize(stmt);
    stmt = NULL;

    rc = populate_replicas_and_health_unlocked(db, out_meta);

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    return rc;
}

static int check_op_dedup_unlocked(sqlite3 *db, const char *operation_id, const char *req_name,
                                   bool *found_out, rpc_upload_result_t *res_out) {
    const char *sql =
        "SELECT status, result_name FROM operations WHERE operation_id = ?1;";
    sqlite3_stmt *stmt = NULL;
    char op_status[32];
    char res_name[AEGIS_MAX_NAME];
    int step_rc = 0;
    int rc = ERR_DB_IO;

    *found_out = false;
    memset(res_out, 0, sizeof(*res_out));

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, operation_id, -1, SQLITE_STATIC) != SQLITE_OK) {
        goto cleanup;
    }

    step_rc = sqlite3_step(stmt);
    if (step_rc == SQLITE_DONE) {
        rc = AEGIS_OK;
        goto cleanup;
    }
    if (step_rc != SQLITE_ROW) {
        goto cleanup;
    }

    copy_col_text(stmt, 0, op_status, sizeof(op_status));
    copy_col_text(stmt, 1, res_name, sizeof(res_name));
    sqlite3_finalize(stmt);
    stmt = NULL;

    *found_out      = true;
    res_out->status = (uint8_t)OP_STATUS_DEDUP;

    if (req_name != NULL && req_name[0] != '\0') {
        int mrc = load_file_meta_unlocked(db, req_name, &res_out->committed_file);
        if (mrc != AEGIS_OK && mrc != ERR_NOT_FOUND) {
            rc = mrc;
            goto cleanup;
        }
    }
    if (strcmp(op_status, "CONFLICT") == 0 && res_name[0] != '\0') {
        int crc = load_file_meta_unlocked(db, res_name, &res_out->conflict_file);
        if (crc != AEGIS_OK && crc != ERR_NOT_FOUND) {
            rc = crc;
            goto cleanup;
        }
    }
    snprintf(res_out->message, sizeof(res_out->message),
             "idempotent duplicate (%.16s: %.64s)", op_status, res_name);
    rc = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    return rc;
}

static bool file_name_exists_unlocked(sqlite3 *db, const char *name, int *err_out) {
    const char *sql = "SELECT 1 FROM files WHERE name = ?1;";
    sqlite3_stmt *stmt = NULL;
    bool exists = false;

    *err_out = AEGIS_OK;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        *err_out = ERR_DB_IO;
        return false;
    }
    if (sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC) != SQLITE_OK) {
        sqlite3_finalize(stmt);
        *err_out = ERR_DB_IO;
        return false;
    }

    int step_rc = sqlite3_step(stmt);
    if (step_rc == SQLITE_ROW) {
        exists = true;
    } else if (step_rc != SQLITE_DONE) {
        *err_out = ERR_DB_IO;
    }
    sqlite3_finalize(stmt);
    return exists;
}

static bool is_valid_hex64(const char *s) {
    if (s == NULL) {
        return false;
    }
    for (size_t i = 0; i < 64u; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!isxdigit(c)) {
            return false;
        }
    }
    return s[64] == '\0';
}

int coord_db_open(coord_ctx_t *ctx, const char *db_path) {
    sqlite3 *db = NULL;
    bool db_mu_ok = false;
    bool node_mu_ok = false;
    int rc = ERR_DB_IO;

    if (ctx == NULL || db_path == NULL || db_path[0] == '\0') {
        return ERR_INVALID_ARG;
    }

    if (pthread_mutex_init(&ctx->db_mutex, NULL) != 0) {
        goto fail;
    }
    db_mu_ok = true;

    if (pthread_mutex_init(&ctx->node_table_mutex, NULL) != 0) {
        goto fail;
    }
    node_mu_ok = true;

    if (sqlite3_open_v2(db_path, &db,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        NULL) != SQLITE_OK) {
        AEGIS_LOG_ERR("sqlite3_open_v2(%s) failed: %s",
                      db_path, db != NULL ? sqlite3_errmsg(db) : "oom");
        goto fail;
    }

    rc = exec_simple_sql(db, k_schema_sql);
    if (rc != AEGIS_OK) {
        goto fail;
    }

    ctx->db = db;
    return AEGIS_OK;

fail:
    if (db != NULL) {
        sqlite3_close(db);
    }
    if (node_mu_ok) {
        pthread_mutex_destroy(&ctx->node_table_mutex);
    }
    if (db_mu_ok) {
        pthread_mutex_destroy(&ctx->db_mutex);
    }
    ctx->db = NULL;
    return rc;
}

void coord_db_close(coord_ctx_t *ctx) {
    if (ctx == NULL || ctx->db == NULL) {
        return;
    }
    pthread_mutex_lock(&ctx->db_mutex);
    sqlite3_close_v2(ctx->db);
    ctx->db = NULL;
    pthread_mutex_unlock(&ctx->db_mutex);

    pthread_mutex_destroy(&ctx->node_table_mutex);
    pthread_mutex_destroy(&ctx->db_mutex);
}

int coord_db_format_conflict_name(const char *orig_name, const char *client_id,
                                  int64_t unix_sec, int attempt,
                                  char out_name[AEGIS_MAX_NAME]) {
    char safe_client[32];
    char tag[96];
    const char *last_dot = NULL;
    const char *ext = "";
    size_t stem_len = 0;
    size_t ext_len = 0;
    size_t tag_len = 0;
    size_t max_stem = 0;
    size_t ci = 0;

    if (orig_name == NULL || out_name == NULL || attempt < 0) {
        return ERR_INVALID_ARG;
    }
    if (aegis_validate_logical_name(orig_name) != AEGIS_OK) {
        return ERR_INVALID_ARG;
    }

    if (client_id != NULL) {
        for (size_t i = 0; client_id[i] != '\0' && ci < sizeof(safe_client) - 1u; ++i) {
            unsigned char c = (unsigned char)client_id[i];
            if (isalnum(c) || c == '-' || c == '_') {
                safe_client[ci++] = (char)c;
            } else {
                safe_client[ci++] = '_';
            }
        }
    }
    if (ci == 0) {
        snprintf(safe_client, sizeof(safe_client), "client");
    } else {
        safe_client[ci] = '\0';
    }

    if (attempt == 0) {
        snprintf(tag, sizeof(tag), ".conflict-%s-%lld", safe_client, (long long)unix_sec);
    } else {
        snprintf(tag, sizeof(tag), ".conflict-%s-%lld-%d",
                 safe_client, (long long)unix_sec, attempt);
    }
    tag_len = strlen(tag);

    last_dot = strrchr(orig_name, '.');
    if (last_dot != NULL && last_dot != orig_name && last_dot[1] != '\0') {
        stem_len = (size_t)(last_dot - orig_name);
        ext      = last_dot;
        ext_len  = strlen(ext);
        if (ext_len > 64u) {
            ext     = "";
            ext_len = 0u;
            stem_len = strlen(orig_name);
        }
    } else {
        stem_len = strlen(orig_name);
    }

    if (tag_len + ext_len + 1u >= AEGIS_MAX_NAME) {
        return ERR_INVALID_ARG;
    }
    max_stem = (size_t)(AEGIS_MAX_NAME - 1) - tag_len - ext_len;
    if (stem_len > max_stem) {
        stem_len = max_stem;
    }
    if (stem_len == 0) {
        return ERR_INVALID_ARG;
    }

    memcpy(out_name, orig_name, stem_len);
    memcpy(out_name + stem_len, tag, tag_len);
    if (ext_len > 0) {
        memcpy(out_name + stem_len + tag_len, ext, ext_len);
    }
    out_name[stem_len + tag_len + ext_len] = '\0';

    return aegis_validate_logical_name(out_name);
}

static int validate_upload_req(const rpc_upload_start_t *req) {
    if (req == NULL) {
        return ERR_INVALID_ARG;
    }
    if (req->operation_id[0] == '\0' || strlen(req->operation_id) >= AEGIS_UUID_STR_LEN) {
        return ERR_INVALID_ARG;
    }
    if (aegis_validate_logical_name(req->name) != AEGIS_OK) {
        return ERR_INVALID_ARG;
    }
    if (req->base_version < 0) {
        return ERR_INVALID_ARG;
    }
    if (req->total_size < 0 || (uint64_t)req->total_size > (uint64_t)AEGIS_MAX_FILE_SIZE) {
        return ERR_INVALID_ARG;
    }
    if (!is_valid_hex64(req->expected_sha256)) {
        return ERR_INVALID_ARG;
    }
    return AEGIS_OK;
}

int coord_db_prepare_upload(coord_ctx_t *ctx, const rpc_upload_start_t *req,
                            bool *is_dedup_out, rpc_upload_result_t *dedup_res_out,
                            char target_file_id_out[AEGIS_UUID_STR_LEN],
                            int64_t *target_version_out,
                            bool *expect_conflict_out) {
    const char *sql_cur = "SELECT file_id, current_version FROM files WHERE name = ?1;";
    sqlite3_stmt *stmt = NULL;
    char existing_id[AEGIS_UUID_STR_LEN];
    int64_t cur_ver = 0;
    int rc = AEGIS_OK;

    if (ctx == NULL || ctx->db == NULL || is_dedup_out == NULL ||
        dedup_res_out == NULL || target_file_id_out == NULL ||
        target_version_out == NULL || expect_conflict_out == NULL) {
        return ERR_INVALID_ARG;
    }

    rc = validate_upload_req(req);
    if (rc != AEGIS_OK) {
        return rc;
    }

    *is_dedup_out         = false;
    *target_version_out   = 0;
    *expect_conflict_out  = false;
    target_file_id_out[0] = '\0';
    existing_id[0]        = '\0';

    pthread_mutex_lock(&ctx->db_mutex);

    rc = check_op_dedup_unlocked(ctx->db, req->operation_id, req->name,
                                 is_dedup_out, dedup_res_out);
    if (rc != AEGIS_OK || *is_dedup_out) {
        goto cleanup;
    }

    if (sqlite3_prepare_v2(ctx->db, sql_cur, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, req->name, -1, SQLITE_STATIC) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }

    int step_rc = sqlite3_step(stmt);
    if (step_rc == SQLITE_ROW) {
        copy_col_text(stmt, 0, existing_id, sizeof(existing_id));
        cur_ver = sqlite3_column_int64(stmt, 1);
    } else if (step_rc != SQLITE_DONE) {
        rc = ERR_DB_IO;
        goto cleanup;
    }

    if (req->base_version == cur_ver) {
        *expect_conflict_out = false;
        *target_version_out  = cur_ver + 1;
        if (cur_ver == 0) {
            rc = aegis_gen_uuid(target_file_id_out);
        } else {
            snprintf(target_file_id_out, AEGIS_UUID_STR_LEN, "%s", existing_id);
        }
    } else {
        /* Stale base_version needs a distinct conflict UUID so Storage Nodes store
           <conflict_file_id>_v1 without colliding with <existing_file_id>_v<cur_ver>. */
        *expect_conflict_out = true;
        *target_version_out  = 1;
        rc = aegis_gen_uuid(target_file_id_out);
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

static int insert_replicas_unlocked(sqlite3 *db, const char *file_id, int64_t version,
                                    const char replica_nodes[][32], size_t replica_count,
                                    int64_t now_ms) {
    const char *sql =
        "INSERT OR REPLACE INTO replicas (file_id, version, node_id, storage_key, verified_at)"
        " VALUES (?1, ?2, ?3, ?4, ?5);";
    sqlite3_stmt *stmt = NULL;
    char storage_key[AEGIS_STORAGE_KEY_LEN];
    int rc = ERR_DB_IO;

    int n = snprintf(storage_key, sizeof(storage_key), "%s_v%lld",
                     file_id, (long long)version);
    if (n <= 0 || (size_t)n >= sizeof(storage_key)) {
        return ERR_INVALID_ARG;
    }

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }

    for (size_t i = 0; i < replica_count; ++i) {
        if (replica_nodes[i][0] == '\0') {
            rc = ERR_INVALID_ARG;
            goto cleanup;
        }
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
        if (sqlite3_bind_text(stmt, 1, file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
            sqlite3_bind_int64(stmt, 2, version) != SQLITE_OK ||
            sqlite3_bind_text(stmt, 3, replica_nodes[i], -1, SQLITE_STATIC) != SQLITE_OK ||
            sqlite3_bind_text(stmt, 4, storage_key, -1, SQLITE_STATIC) != SQLITE_OK ||
            sqlite3_bind_int64(stmt, 5, now_ms) != SQLITE_OK) {
            goto cleanup;
        }
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            goto cleanup;
        }
    }
    rc = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    return rc;
}

static int insert_operation_unlocked(sqlite3 *db, const char *operation_id,
                                     const char *file_id, int64_t result_version,
                                     const char *status, const char *result_name,
                                     int64_t now_ms) {
    const char *sql =
        "INSERT INTO operations"
        " (operation_id, file_id, result_version, status, result_name, created_at)"
        " VALUES (?1, ?2, ?3, ?4, ?5, ?6);";
    sqlite3_stmt *stmt = NULL;
    int rc = ERR_DB_IO;

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, operation_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 2, file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 3, result_version) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 4, status, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 5, result_name, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 6, now_ms) != SQLITE_OK) {
        goto cleanup;
    }
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        goto cleanup;
    }
    rc = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    return rc;
}

int coord_db_commit_upload(coord_ctx_t *ctx, const rpc_upload_start_t *req,
                           const char *staged_file_id, int64_t staged_version,
                           bool staged_for_conflict,
                           const char replica_nodes[][32], size_t replica_count,
                           rpc_upload_result_t *out_res) {
    const char *sql_cur = "SELECT file_id, current_version FROM files WHERE name = ?1;";
    const char *sql_ins_file =
        "INSERT INTO files"
        " (file_id, name, current_version, sha256, size_bytes, status, updated_at)"
        " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7);";
    const char *sql_upd_file =
        "UPDATE files SET current_version = ?1, sha256 = ?2, size_bytes = ?3,"
        " updated_at = ?4 WHERE file_id = ?5;";
    sqlite3_stmt *stmt = NULL;
    char existing_id[AEGIS_UUID_STR_LEN];
    char conflict_name[AEGIS_MAX_NAME];
    int64_t cur_ver = 0;
    int64_t now_ms = 0;
    bool is_dedup = false;
    bool in_tx = false;
    int rc = AEGIS_OK;

    if (ctx == NULL || ctx->db == NULL || staged_file_id == NULL ||
        staged_file_id[0] == '\0' || strlen(staged_file_id) >= AEGIS_UUID_STR_LEN ||
        staged_version <= 0 || replica_nodes == NULL || replica_count == 0 ||
        out_res == NULL) {
        return ERR_INVALID_ARG;
    }

    rc = validate_upload_req(req);
    if (rc != AEGIS_OK) {
        return rc;
    }

    memset(out_res, 0, sizeof(*out_res));
    existing_id[0]   = '\0';
    conflict_name[0] = '\0';

    pthread_mutex_lock(&ctx->db_mutex);

    rc = exec_simple_sql(ctx->db, "BEGIN IMMEDIATE;");
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    in_tx = true;

    /* 1. Idempotency check inside BEGIN IMMEDIATE prevents duplicate retries from
          bumping file versions or spawning duplicate conflict copies. */
    rc = check_op_dedup_unlocked(ctx->db, req->operation_id, req->name, &is_dedup, out_res);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    if (is_dedup) {
        rc = exec_simple_sql(ctx->db, "COMMIT;");
        if (rc == AEGIS_OK) {
            in_tx = false;
        }
        goto cleanup;
    }

    /* 2. Inspect current committed version of req->name. */
    if (sqlite3_prepare_v2(ctx->db, sql_cur, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, req->name, -1, SQLITE_STATIC) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    int step_rc = sqlite3_step(stmt);
    if (step_rc == SQLITE_ROW) {
        copy_col_text(stmt, 0, existing_id, sizeof(existing_id));
        cur_ver = sqlite3_column_int64(stmt, 1);
    } else if (step_rc != SQLITE_DONE) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_finalize(stmt);
    stmt = NULL;

    now_ms = coord_now_ms();

    /* 3. Optimistic concurrency check: commit primary update if base_version matches,
          otherwise preserve both versions via a conflict copy. */
    if (req->base_version == cur_ver && !staged_for_conflict) {
        int64_t new_ver = cur_ver + 1;
        const char *init_status = health_to_sql_status(
            replica_count >= 2u ? FILE_HEALTHY : FILE_DEGRADED);

        if (staged_version != new_ver ||
            (cur_ver > 0 && strcmp(staged_file_id, existing_id) != 0)) {
            rc = AEGIS_ERR_CONFLICT_RETRY;
            goto cleanup;
        }

        if (cur_ver == 0) {
            if (sqlite3_prepare_v2(ctx->db, sql_ins_file, -1, &stmt, NULL) != SQLITE_OK) {
                rc = ERR_DB_IO;
                goto cleanup;
            }
            if (sqlite3_bind_text(stmt, 1, staged_file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_bind_text(stmt, 2, req->name, -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_bind_int64(stmt, 3, new_ver) != SQLITE_OK ||
                sqlite3_bind_text(stmt, 4, req->expected_sha256, -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_bind_int64(stmt, 5, req->total_size) != SQLITE_OK ||
                sqlite3_bind_text(stmt, 6, init_status, -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_bind_int64(stmt, 7, now_ms) != SQLITE_OK) {
                rc = ERR_DB_IO;
                goto cleanup;
            }
        } else {
            if (sqlite3_prepare_v2(ctx->db, sql_upd_file, -1, &stmt, NULL) != SQLITE_OK) {
                rc = ERR_DB_IO;
                goto cleanup;
            }
            if (sqlite3_bind_int64(stmt, 1, new_ver) != SQLITE_OK ||
                sqlite3_bind_text(stmt, 2, req->expected_sha256, -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_bind_int64(stmt, 3, req->total_size) != SQLITE_OK ||
                sqlite3_bind_int64(stmt, 4, now_ms) != SQLITE_OK ||
                sqlite3_bind_text(stmt, 5, staged_file_id, -1, SQLITE_STATIC) != SQLITE_OK) {
                rc = ERR_DB_IO;
                goto cleanup;
            }
        }

        if (sqlite3_step(stmt) != SQLITE_DONE) {
            rc = ERR_DB_IO;
            goto cleanup;
        }
        sqlite3_finalize(stmt);
        stmt = NULL;

        rc = insert_replicas_unlocked(ctx->db, staged_file_id, new_ver,
                                      replica_nodes, replica_count, now_ms);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }

        rc = sync_file_health_unlocked(ctx->db, staged_file_id);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }

        rc = insert_operation_unlocked(ctx->db, req->operation_id, staged_file_id,
                                       new_ver, "COMMITTED", req->name, now_ms);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }

        rc = exec_simple_sql(ctx->db, "COMMIT;");
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
        in_tx = false;

        out_res->status = (uint8_t)OP_STATUS_COMMITTED;
        rc = load_file_meta_unlocked(ctx->db, req->name, &out_res->committed_file);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
        snprintf(out_res->message, sizeof(out_res->message),
                 "committed %.80s v%lld", req->name, (long long)new_ver);
    } else {
        /* Conflict branch: if caller staged under primary file_id or version != 1 due to an
           online race, ask coord_service to re-stage under a fresh <conflict_uuid>_v1 key. */
        const char *init_status = health_to_sql_status(
            replica_count >= 2u ? FILE_HEALTHY : FILE_DEGRADED);
        bool picked = false;

        if (staged_version != 1 ||
            (cur_ver > 0 && strcmp(staged_file_id, existing_id) == 0)) {
            rc = AEGIS_ERR_CONFLICT_RETRY;
            goto cleanup;
        }

        for (int attempt = 0; attempt < 100; ++attempt) {
            int exists_err = AEGIS_OK;
            rc = coord_db_format_conflict_name(req->name, req->client_id,
                                               now_ms / 1000LL, attempt, conflict_name);
            if (rc != AEGIS_OK) {
                goto cleanup;
            }
            if (!file_name_exists_unlocked(ctx->db, conflict_name, &exists_err)) {
                if (exists_err != AEGIS_OK) {
                    rc = exists_err;
                    goto cleanup;
                }
                picked = true;
                break;
            }
        }
        if (!picked) {
            rc = ERR_DB_IO;
            goto cleanup;
        }

        if (sqlite3_prepare_v2(ctx->db, sql_ins_file, -1, &stmt, NULL) != SQLITE_OK) {
            rc = ERR_DB_IO;
            goto cleanup;
        }
        if (sqlite3_bind_text(stmt, 1, staged_file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
            sqlite3_bind_text(stmt, 2, conflict_name, -1, SQLITE_STATIC) != SQLITE_OK ||
            sqlite3_bind_int64(stmt, 3, 1) != SQLITE_OK ||
            sqlite3_bind_text(stmt, 4, req->expected_sha256, -1, SQLITE_STATIC) != SQLITE_OK ||
            sqlite3_bind_int64(stmt, 5, req->total_size) != SQLITE_OK ||
            sqlite3_bind_text(stmt, 6, init_status, -1, SQLITE_STATIC) != SQLITE_OK ||
            sqlite3_bind_int64(stmt, 7, now_ms) != SQLITE_OK) {
            rc = ERR_DB_IO;
            goto cleanup;
        }
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            rc = ERR_DB_IO;
            goto cleanup;
        }
        sqlite3_finalize(stmt);
        stmt = NULL;

        rc = insert_replicas_unlocked(ctx->db, staged_file_id, 1,
                                      replica_nodes, replica_count, now_ms);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }

        rc = sync_file_health_unlocked(ctx->db, staged_file_id);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }

        rc = insert_operation_unlocked(ctx->db, req->operation_id, staged_file_id,
                                       1, "CONFLICT", conflict_name, now_ms);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }

        rc = exec_simple_sql(ctx->db, "COMMIT;");
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
        in_tx = false;

        out_res->status = (uint8_t)OP_STATUS_CONFLICT;
        if (cur_ver > 0) {
            int prc = load_file_meta_unlocked(ctx->db, req->name, &out_res->committed_file);
            if (prc != AEGIS_OK) {
                rc = prc;
                goto cleanup;
            }
        }
        rc = load_file_meta_unlocked(ctx->db, conflict_name, &out_res->conflict_file);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
        snprintf(out_res->message, sizeof(out_res->message),
                 "conflict v%lld!=v%lld -> %.64s",
                 (long long)req->base_version, (long long)cur_ver, conflict_name);
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    if (in_tx) {
        exec_simple_sql(ctx->db, "ROLLBACK;");
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int coord_db_get_file(coord_ctx_t *ctx, const char *name, aegis_file_meta_t *out_meta) {
    int rc = AEGIS_OK;

    if (ctx == NULL || ctx->db == NULL || out_meta == NULL) {
        return ERR_INVALID_ARG;
    }
    rc = aegis_validate_logical_name(name);
    if (rc != AEGIS_OK) {
        return rc;
    }

    pthread_mutex_lock(&ctx->db_mutex);
    rc = load_file_meta_unlocked(ctx->db, name, out_meta);
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int coord_db_list_files(coord_ctx_t *ctx, aegis_file_meta_t **out_files, size_t *out_count) {
    const char *sql =
        "SELECT file_id, name, current_version, sha256, size_bytes, updated_at"
        " FROM files ORDER BY name ASC;";
    sqlite3_stmt *stmt = NULL;
    aegis_file_meta_t *arr = NULL;
    size_t cap = 0;
    size_t cnt = 0;
    int rc = ERR_DB_IO;

    if (ctx == NULL || ctx->db == NULL || out_files == NULL || out_count == NULL) {
        return ERR_INVALID_ARG;
    }
    *out_files = NULL;
    *out_count = 0;

    pthread_mutex_lock(&ctx->db_mutex);

    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }

    for (;;) {
        int step_rc = sqlite3_step(stmt);
        if (step_rc == SQLITE_ROW) {
            if (cnt == cap) {
                size_t new_cap = (cap == 0) ? 16u : (cap * 2u);
                aegis_file_meta_t *tmp = (aegis_file_meta_t *)realloc(
                    arr, new_cap * sizeof(aegis_file_meta_t));
                if (tmp == NULL) {
                    rc = ERR_DB_IO;
                    goto cleanup;
                }
                arr = tmp;
                cap = new_cap;
            }
            memset(&arr[cnt], 0, sizeof(arr[cnt]));
            copy_col_text(stmt, 0, arr[cnt].file_id, sizeof(arr[cnt].file_id));
            copy_col_text(stmt, 1, arr[cnt].name, sizeof(arr[cnt].name));
            arr[cnt].version         = sqlite3_column_int64(stmt, 2);
            copy_col_text(stmt, 3, arr[cnt].sha256, sizeof(arr[cnt].sha256));
            arr[cnt].size_bytes      = sqlite3_column_int64(stmt, 4);
            arr[cnt].updated_unix_ms = sqlite3_column_int64(stmt, 5);
            cnt++;
        } else if (step_rc == SQLITE_DONE) {
            break;
        } else {
            goto cleanup;
        }
    }

    sqlite3_finalize(stmt);
    stmt = NULL;

    for (size_t i = 0; i < cnt; ++i) {
        rc = populate_replicas_and_health_unlocked(ctx->db, &arr[i]);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
    }

    *out_files = arr;
    *out_count = cnt;
    arr        = NULL;
    rc         = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    free(arr);
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int coord_db_get_replicas(coord_ctx_t *ctx, const char *file_id, int64_t version,
                          aegis_replica_info_t *out_replicas, size_t max_replicas,
                          size_t *out_count) {
    const char *sql =
        "SELECT r.node_id, COALESCE(s.address, ''), COALESCE(s.status, 'ONLINE'),"
        "       r.storage_key, r.verified_at"
        " FROM replicas r"
        " LEFT JOIN storage_nodes s ON s.node_id = r.node_id"
        " WHERE r.file_id = ?1 AND r.version = ?2"
        " ORDER BY (CASE WHEN COALESCE(s.status, 'ONLINE') = 'ONLINE' THEN 0 ELSE 1 END),"
        "          r.node_id ASC;";
    sqlite3_stmt *stmt = NULL;
    size_t cnt = 0;
    int rc = ERR_DB_IO;

    if (ctx == NULL || ctx->db == NULL || file_id == NULL || file_id[0] == '\0' ||
        version <= 0 || out_replicas == NULL || max_replicas == 0 || out_count == NULL) {
        return ERR_INVALID_ARG;
    }
    *out_count = 0;

    pthread_mutex_lock(&ctx->db_mutex);

    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, version) != SQLITE_OK) {
        goto cleanup;
    }

    for (;;) {
        int step_rc = sqlite3_step(stmt);
        if (step_rc == SQLITE_ROW) {
            if (cnt < max_replicas) {
                char addr_buf[AEGIS_MAX_HOST + 8];
                char st_buf[16];
                aegis_replica_info_t *rep = &out_replicas[cnt];

                memset(rep, 0, sizeof(*rep));
                snprintf(rep->file_id, sizeof(rep->file_id), "%s", file_id);
                rep->version = version;
                copy_col_text(stmt, 0, rep->node_id, sizeof(rep->node_id));
                copy_col_text(stmt, 1, addr_buf, sizeof(addr_buf));
                copy_col_text(stmt, 2, st_buf, sizeof(st_buf));
                copy_col_text(stmt, 3, rep->storage_key, sizeof(rep->storage_key));
                rep->verified_at_ms = sqlite3_column_int64(stmt, 4);

                parse_host_port(addr_buf, rep->host, &rep->port);
                rep->node_status = (strcmp(st_buf, "ONLINE") == 0)
                                       ? (uint8_t)AEGIS_NODE_ONLINE
                                       : (uint8_t)AEGIS_NODE_OFFLINE;
                cnt++;
            }
        } else if (step_rc == SQLITE_DONE) {
            break;
        } else {
            goto cleanup;
        }
    }

    *out_count = cnt;
    rc = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int coord_db_add_replica(coord_ctx_t *ctx, const char *file_id, int64_t version,
                         const char *node_id, const char *storage_key) {
    const char *sql =
        "INSERT OR REPLACE INTO replicas (file_id, version, node_id, storage_key, verified_at)"
        " VALUES (?1, ?2, ?3, ?4, ?5);";
    sqlite3_stmt *stmt = NULL;
    bool in_tx = false;
    int rc = ERR_DB_IO;

    if (ctx == NULL || ctx->db == NULL || file_id == NULL || file_id[0] == '\0' ||
        version <= 0 || node_id == NULL || node_id[0] == '\0' ||
        storage_key == NULL || storage_key[0] == '\0') {
        return ERR_INVALID_ARG;
    }

    pthread_mutex_lock(&ctx->db_mutex);

    rc = exec_simple_sql(ctx->db, "BEGIN IMMEDIATE;");
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    in_tx = true;

    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, version) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 3, node_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 4, storage_key, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 5, coord_now_ms()) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_finalize(stmt);
    stmt = NULL;

    rc = sync_file_health_unlocked(ctx->db, file_id);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    rc = exec_simple_sql(ctx->db, "COMMIT;");
    if (rc == AEGIS_OK) {
        in_tx = false;
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    if (in_tx) {
        exec_simple_sql(ctx->db, "ROLLBACK;");
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int coord_db_upsert_node(coord_ctx_t *ctx, const char *node_id, const char *host,
                         uint16_t port, uint64_t free_bytes, int64_t seen_unix_ms) {
    const char *sql =
        "INSERT INTO storage_nodes (node_id, address, status, free_bytes, last_seen)"
        " VALUES (?1, ?2, 'ONLINE', ?3, ?4)"
        " ON CONFLICT(node_id) DO UPDATE SET"
        "   address    = excluded.address,"
        "   status     = 'ONLINE',"
        "   free_bytes = excluded.free_bytes,"
        "   last_seen  = excluded.last_seen;";
    sqlite3_stmt *stmt = NULL;
    char address[AEGIS_MAX_HOST + 8];
    bool in_tx = false;
    int rc = ERR_DB_IO;

    if (ctx == NULL || ctx->db == NULL || node_id == NULL || node_id[0] == '\0' ||
        host == NULL || host[0] == '\0') {
        return ERR_INVALID_ARG;
    }

    if (strchr(host, ':') != NULL || port == 0) {
        snprintf(address, sizeof(address), "%s", host);
    } else {
        snprintf(address, sizeof(address), "%s:%u", host, (unsigned)port);
    }

    if (seen_unix_ms <= 0) {
        seen_unix_ms = coord_now_ms();
    }

    pthread_mutex_lock(&ctx->db_mutex);

    rc = exec_simple_sql(ctx->db, "BEGIN IMMEDIATE;");
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    in_tx = true;

    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_bind_text(stmt, 1, node_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 2, address, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 3, (int64_t)free_bytes) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 4, seen_unix_ms) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    sqlite3_finalize(stmt);
    stmt = NULL;

    rc = sync_file_health_unlocked(ctx->db, NULL);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    rc = exec_simple_sql(ctx->db, "COMMIT;");
    if (rc == AEGIS_OK) {
        in_tx = false;
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    if (in_tx) {
        exec_simple_sql(ctx->db, "ROLLBACK;");
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int coord_db_mark_stale_nodes_offline(coord_ctx_t *ctx, int64_t cutoff_unix_ms,
                                      size_t *marked_count_out) {
    const char *sql =
        "UPDATE storage_nodes SET status = 'OFFLINE'"
        " WHERE status = 'ONLINE' AND last_seen < ?1;";
    sqlite3_stmt *stmt = NULL;
    size_t changed = 0;
    bool in_tx = false;
    int rc = ERR_DB_IO;

    if (ctx == NULL || ctx->db == NULL) {
        return ERR_INVALID_ARG;
    }
    if (marked_count_out != NULL) {
        *marked_count_out = 0;
    }

    pthread_mutex_lock(&ctx->db_mutex);

    rc = exec_simple_sql(ctx->db, "BEGIN IMMEDIATE;");
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    in_tx = true;

    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_bind_int64(stmt, 1, cutoff_unix_ms) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    changed = (size_t)sqlite3_changes(ctx->db);
    sqlite3_finalize(stmt);
    stmt = NULL;

    if (changed > 0) {
        rc = sync_file_health_unlocked(ctx->db, NULL);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
    }

    rc = exec_simple_sql(ctx->db, "COMMIT;");
    if (rc == AEGIS_OK) {
        in_tx = false;
        if (marked_count_out != NULL) {
            *marked_count_out = changed;
        }
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    if (in_tx) {
        exec_simple_sql(ctx->db, "ROLLBACK;");
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

int coord_db_list_nodes(coord_ctx_t *ctx, aegis_node_info_t **out_nodes, size_t *out_count) {
    const char *sql =
        "SELECT node_id, address, status, free_bytes, last_seen"
        " FROM storage_nodes ORDER BY node_id ASC;";
    sqlite3_stmt *stmt = NULL;
    aegis_node_info_t *arr = NULL;
    size_t cap = 0;
    size_t cnt = 0;
    int rc = ERR_DB_IO;

    if (ctx == NULL || ctx->db == NULL || out_nodes == NULL || out_count == NULL) {
        return ERR_INVALID_ARG;
    }
    *out_nodes = NULL;
    *out_count = 0;

    pthread_mutex_lock(&ctx->db_mutex);

    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }

    for (;;) {
        int step_rc = sqlite3_step(stmt);
        if (step_rc == SQLITE_ROW) {
            char st_buf[16];
            if (cnt == cap) {
                size_t new_cap = (cap == 0) ? 8u : (cap * 2u);
                aegis_node_info_t *tmp = (aegis_node_info_t *)realloc(
                    arr, new_cap * sizeof(aegis_node_info_t));
                if (tmp == NULL) {
                    rc = ERR_DB_IO;
                    goto cleanup;
                }
                arr = tmp;
                cap = new_cap;
            }
            memset(&arr[cnt], 0, sizeof(arr[cnt]));
            copy_col_text(stmt, 0, arr[cnt].node_id, sizeof(arr[cnt].node_id));
            copy_col_text(stmt, 1, arr[cnt].address, sizeof(arr[cnt].address));
            copy_col_text(stmt, 2, st_buf, sizeof(st_buf));
            arr[cnt].free_bytes   = (uint64_t)sqlite3_column_int64(stmt, 3);
            arr[cnt].last_seen_ms = sqlite3_column_int64(stmt, 4);

            parse_host_port(arr[cnt].address, arr[cnt].host, &arr[cnt].port);
            arr[cnt].status = (strcmp(st_buf, "ONLINE") == 0)
                                  ? (uint8_t)AEGIS_NODE_ONLINE
                                  : (uint8_t)AEGIS_NODE_OFFLINE;
            cnt++;
        } else if (step_rc == SQLITE_DONE) {
            break;
        } else {
            goto cleanup;
        }
    }

    *out_nodes = arr;
    *out_count = cnt;
    arr        = NULL;
    rc         = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    free(arr);
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}
