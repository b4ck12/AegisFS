#include "aegis_coord_internal.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define REPL_INFLIGHT_CAP 64u
#define REPL_STAGED_CAP   256u

typedef struct {
    bool           active;
    const sqlite3 *db;
    char           key[AEGIS_STORAGE_KEY_LEN];
} repl_inflight_entry_t;

typedef struct {
    bool           active;
    const sqlite3 *db;
    char           key[AEGIS_STORAGE_KEY_LEN];
    char           sha256[AEGIS_SHA256_HEX];
    uint64_t       seq;
} repl_staged_entry_t;

/* Lock discipline: repl_state_mutex ONLY protects the in-memory inflight/staged tables.
   It is NEVER held across network/disk I/O and NEVER nested with ctx->db_mutex. */
static pthread_mutex_t       repl_state_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t        repl_state_cond  = PTHREAD_COND_INITIALIZER;
static repl_inflight_entry_t inflight_keys[REPL_INFLIGHT_CAP];
static repl_staged_entry_t   staged_keys[REPL_STAGED_CAP];
static uint64_t              staged_seq = 0;

static bool parse_storage_key(const char *key, char file_id_out[AEGIS_UUID_STR_LEN],
                              int64_t *version_out) {
    if (key == NULL || strlen(key) < 39u || key[36] != '_' || key[37] != 'v') {
        return false;
    }
    char *end = NULL;
    errno = 0;
    intmax_t ver = strtoimax(key + 38, &end, 10);
    if (errno != 0 || end == key + 38 || *end != '\0' || ver <= 0 || ver > INT64_MAX) {
        return false;
    }
    memcpy(file_id_out, key, 36u);
    file_id_out[36] = '\0';
    *version_out = (int64_t)ver;
    return true;
}

static int is_key_committed_unlocked(sqlite3 *db, const char *key, bool *committed_out,
                                     char committed_sha_out[AEGIS_SHA256_HEX]) {
    const char *sql_rep = "SELECT 1 FROM replicas WHERE storage_key = ?1 LIMIT 1;";
    const char *sql_file = "SELECT current_version, sha256 FROM files WHERE file_id = ?1;";
    sqlite3_stmt *stmt = NULL;
    bool committed = false;
    char file_id[AEGIS_UUID_STR_LEN];
    int64_t key_ver = 0;
    int rc = ERR_DB_IO;

    *committed_out = false;
    if (committed_sha_out != NULL) {
        committed_sha_out[0] = '\0';
    }

    if (sqlite3_prepare_v2(db, sql_rep, -1, &stmt, NULL) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 1, key, -1, SQLITE_STATIC) != SQLITE_OK) {
        goto cleanup;
    }
    int step = sqlite3_step(stmt);
    if (step == SQLITE_ROW) {
        committed = true;
    } else if (step != SQLITE_DONE) {
        goto cleanup;
    }
    if (sqlite3_finalize(stmt) != SQLITE_OK) {
        stmt = NULL;
        goto cleanup;
    }
    stmt = NULL;

    if (parse_storage_key(key, file_id, &key_ver)) {
        if (sqlite3_prepare_v2(db, sql_file, -1, &stmt, NULL) != SQLITE_OK ||
            sqlite3_bind_text(stmt, 1, file_id, -1, SQLITE_STATIC) != SQLITE_OK) {
            goto cleanup;
        }
        step = sqlite3_step(stmt);
        if (step == SQLITE_ROW) {
            int64_t cur_ver = sqlite3_column_int64(stmt, 0);
            if (cur_ver >= key_ver) {
                committed = true;
                if (cur_ver == key_ver && committed_sha_out != NULL) {
                    const unsigned char *sha = sqlite3_column_text(stmt, 1);
                    if (sha != NULL) {
                        snprintf(committed_sha_out, AEGIS_SHA256_HEX, "%s", (const char *)sha);
                    }
                }
            }
        } else if (step != SQLITE_DONE) {
            goto cleanup;
        }
        if (sqlite3_finalize(stmt) != SQLITE_OK) {
            stmt = NULL;
            goto cleanup;
        }
        stmt = NULL;
    }

    *committed_out = committed;
    rc = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    return rc;
}

static int is_key_committed_in_db(coord_ctx_t *ctx, const char *key, bool *committed_out,
                                  char committed_sha_out[AEGIS_SHA256_HEX]) {
    if (ctx == NULL || ctx->db == NULL || key == NULL || committed_out == NULL) {
        return ERR_INVALID_ARG;
    }
    if (pthread_mutex_lock(&ctx->db_mutex) != 0) {
        return ERR_DB_IO;
    }
    int rc = is_key_committed_unlocked(ctx->db, key, committed_out, committed_sha_out);
    if (pthread_mutex_unlock(&ctx->db_mutex) != 0) {
        rc = ERR_DB_IO;
    }
    return rc;
}

/* Reclaims staged_keys entries once coordinator.db has permanently committed them.
   Uses a three-phase snapshot so repl_state_mutex and ctx->db_mutex never nest. */
static void compact_staged_keys(coord_ctx_t *ctx) {
    char (*snap)[AEGIS_STORAGE_KEY_LEN] = NULL;
    bool *committed = NULL;
    size_t count = 0;

    if (ctx == NULL || ctx->db == NULL) {
        return;
    }
    if (pthread_mutex_lock(&repl_state_mutex) != 0) {
        return;
    }
    for (size_t i = 0; i < REPL_STAGED_CAP; ++i) {
        if (staged_keys[i].active && staged_keys[i].db == ctx->db) {
            ++count;
        }
    }
    if (count > 0) {
        snap = calloc(count, sizeof(*snap));
        committed = calloc(count, sizeof(*committed));
        if (snap != NULL && committed != NULL) {
            size_t idx = 0;
            for (size_t i = 0; i < REPL_STAGED_CAP && idx < count; ++i) {
                if (staged_keys[i].active && staged_keys[i].db == ctx->db) {
                    snprintf(snap[idx], AEGIS_STORAGE_KEY_LEN, "%s", staged_keys[i].key);
                    ++idx;
                }
            }
            count = idx;
        } else {
            count = 0;
        }
    }
    pthread_mutex_unlock(&repl_state_mutex);

    if (count == 0) {
        free(snap);
        free(committed);
        return;
    }

    if (pthread_mutex_lock(&ctx->db_mutex) == 0) {
        for (size_t i = 0; i < count; ++i) {
            bool is_comm = false;
            if (is_key_committed_unlocked(ctx->db, snap[i], &is_comm, NULL) == AEGIS_OK &&
                is_comm) {
                committed[i] = true;
            }
        }
        pthread_mutex_unlock(&ctx->db_mutex);
    }

    if (pthread_mutex_lock(&repl_state_mutex) == 0) {
        for (size_t i = 0; i < count; ++i) {
            if (!committed[i]) {
                continue;
            }
            for (size_t j = 0; j < REPL_STAGED_CAP; ++j) {
                if (staged_keys[j].active && staged_keys[j].db == ctx->db &&
                    strcmp(staged_keys[j].key, snap[i]) == 0) {
                    staged_keys[j].active = false;
                }
            }
        }
        pthread_mutex_unlock(&repl_state_mutex);
    }

    free(snap);
    free(committed);
}

static int acquire_inflight_key(const sqlite3 *db, const char *key) {
    if (pthread_mutex_lock(&repl_state_mutex) != 0) {
        return ERR_DISK_IO;
    }
    for (;;) {
        bool busy = false;
        size_t free_idx = REPL_INFLIGHT_CAP;
        for (size_t i = 0; i < REPL_INFLIGHT_CAP; ++i) {
            if (inflight_keys[i].active) {
                if (inflight_keys[i].db == db && strcmp(inflight_keys[i].key, key) == 0) {
                    busy = true;
                    break;
                }
            } else if (free_idx == REPL_INFLIGHT_CAP) {
                free_idx = i;
            }
        }
        if (!busy && free_idx < REPL_INFLIGHT_CAP) {
            inflight_keys[free_idx].active = true;
            inflight_keys[free_idx].db = db;
            snprintf(inflight_keys[free_idx].key, sizeof(inflight_keys[free_idx].key), "%s", key);
            pthread_mutex_unlock(&repl_state_mutex);
            return AEGIS_OK;
        }
        pthread_cond_wait(&repl_state_cond, &repl_state_mutex);
    }
}

static void release_inflight_key(const sqlite3 *db, const char *key) {
    if (pthread_mutex_lock(&repl_state_mutex) != 0) {
        return;
    }
    for (size_t i = 0; i < REPL_INFLIGHT_CAP; ++i) {
        if (inflight_keys[i].active && inflight_keys[i].db == db &&
            strcmp(inflight_keys[i].key, key) == 0) {
            inflight_keys[i].active = false;
            inflight_keys[i].db = NULL;
            inflight_keys[i].key[0] = '\0';
            break;
        }
    }
    pthread_cond_broadcast(&repl_state_cond);
    pthread_mutex_unlock(&repl_state_mutex);
}

static bool lookup_staged_key(const sqlite3 *db, const char *key,
                              char sha_out[AEGIS_SHA256_HEX]) {
    bool found = false;
    if (sha_out != NULL) {
        sha_out[0] = '\0';
    }
    if (pthread_mutex_lock(&repl_state_mutex) != 0) {
        return false;
    }
    for (size_t i = 0; i < REPL_STAGED_CAP; ++i) {
        if (staged_keys[i].active && staged_keys[i].db == db &&
            strcmp(staged_keys[i].key, key) == 0) {
            found = true;
            if (sha_out != NULL) {
                snprintf(sha_out, AEGIS_SHA256_HEX, "%s", staged_keys[i].sha256);
            }
            break;
        }
    }
    pthread_mutex_unlock(&repl_state_mutex);
    return found;
}

static void record_staged_key(const sqlite3 *db, const char *key, const char *sha256) {
    if (pthread_mutex_lock(&repl_state_mutex) != 0) {
        return;
    }
    size_t target = REPL_STAGED_CAP;
    size_t oldest = 0;
    uint64_t oldest_seq = UINT64_MAX;
    for (size_t i = 0; i < REPL_STAGED_CAP; ++i) {
        if (staged_keys[i].active && staged_keys[i].db == db &&
            strcmp(staged_keys[i].key, key) == 0) {
            target = i;
            break;
        }
        if (!staged_keys[i].active && target == REPL_STAGED_CAP) {
            target = i;
        }
        if (staged_keys[i].active && staged_keys[i].seq < oldest_seq) {
            oldest_seq = staged_keys[i].seq;
            oldest = i;
        }
    }
    if (target == REPL_STAGED_CAP) {
        target = oldest;
    }
    staged_keys[target].active = true;
    staged_keys[target].db = db;
    staged_keys[target].seq = ++staged_seq;
    snprintf(staged_keys[target].key, sizeof(staged_keys[target].key), "%s", key);
    snprintf(staged_keys[target].sha256, sizeof(staged_keys[target].sha256), "%s", sha256);
    pthread_mutex_unlock(&repl_state_mutex);
}

int repl_snapshot_active_keys(coord_ctx_t *ctx,
                              char (**out_keys)[AEGIS_STORAGE_KEY_LEN],
                              size_t *out_count) {
    char (*arr)[AEGIS_STORAGE_KEY_LEN] = NULL;
    size_t count = 0;

    if (ctx == NULL || ctx->db == NULL || out_keys == NULL || out_count == NULL) {
        return ERR_INVALID_ARG;
    }
    *out_keys = NULL;
    *out_count = 0;

    /* Reclaim already-committed staged keys first (outside repl_state_mutex) so a
       restarted node with a wiped disk is never skipped by stale staged entries. */
    compact_staged_keys(ctx);

    const sqlite3 *db = ctx->db;
    if (pthread_mutex_lock(&repl_state_mutex) != 0) {
        return ERR_DISK_IO;
    }
    for (size_t i = 0; i < REPL_INFLIGHT_CAP; ++i) {
        if (inflight_keys[i].active && inflight_keys[i].db == db) {
            ++count;
        }
    }
    for (size_t i = 0; i < REPL_STAGED_CAP; ++i) {
        if (staged_keys[i].active && staged_keys[i].db == db) {
            ++count;
        }
    }
    if (count > 0) {
        arr = calloc(count, sizeof(*arr));
        if (arr == NULL) {
            pthread_mutex_unlock(&repl_state_mutex);
            return ERR_DISK_IO;
        }
        size_t idx = 0;
        for (size_t i = 0; i < REPL_INFLIGHT_CAP && idx < count; ++i) {
            if (inflight_keys[i].active && inflight_keys[i].db == db) {
                snprintf(arr[idx++], AEGIS_STORAGE_KEY_LEN, "%s", inflight_keys[i].key);
            }
        }
        for (size_t i = 0; i < REPL_STAGED_CAP && idx < count; ++i) {
            if (staged_keys[i].active && staged_keys[i].db == db) {
                snprintf(arr[idx++], AEGIS_STORAGE_KEY_LEN, "%s", staged_keys[i].key);
            }
        }
        *out_keys = arr;
        *out_count = idx;
    }
    pthread_mutex_unlock(&repl_state_mutex);
    return AEGIS_OK;
}

static int open_storage(coord_ctx_t *ctx, const char *host, uint16_t port, aegis_conn_t *conn) {
    memset(conn, 0, sizeof(*conn));
    conn->fd = -1;
    if (ctx == NULL || host == NULL || host[0] == '\0' || port == 0) {
        return ERR_INVALID_ARG;
    }

    int fd = net_connect(host, port, 3000);
    if (fd < 0) {
        return ERR_NET_TIMEOUT;
    }
    int rc = net_conn_init(conn, fd, NULL, false, 3000);
    if (rc != AEGIS_OK) {
        net_conn_close(conn);
        return rc;
    }
    if (ctx->cfg.auth_token[0] == '\0') {
        return AEGIS_OK;
    }

    rpc_auth_handshake_t auth;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;
    memset(&auth, 0, sizeof(auth));
    memset(&hdr, 0, sizeof(hdr));
    memcpy(auth.token, ctx->cfg.auth_token, sizeof(auth.token));
    memcpy(auth.client_id, "coordinator", sizeof("coordinator"));

    rc = net_send_frame(conn, OP_AUTH_HANDSHAKE, 1, AEGIS_OK, &auth, sizeof(auth));
    if (rc == AEGIS_OK) {
        rc = net_recv_frame(conn, &hdr, &payload, 0);
        free(payload);
        if (rc == AEGIS_OK && (hdr.msg_type != OP_AUTH_HANDSHAKE || hdr.status_code != 0)) {
            rc = ERR_UNAUTHORIZED;
        }
    }
    if (rc != AEGIS_OK) {
        net_conn_close(conn);
    }
    return rc;
}

int repl_put_node(coord_ctx_t *ctx, const aegis_node_info_t *node, const char *key,
                  const char *path, const char *expected) {
    struct stat st;
    rpc_put_file_start_t put;
    aegis_conn_t conn;
    aegis_proto_hdr_t hdr;
    char sent[AEGIS_SHA256_HEX];
    void *ack = NULL;
    int rc = ERR_INVALID_ARG;

    if (!ctx || !node || !key || !path || !expected ||
        strlen(key) >= sizeof(put.storage_key) || strlen(expected) != 64u ||
        stat(path, &st) != 0 || st.st_size < 0 || st.st_size > AEGIS_MAX_FILE_SIZE) {
        return ERR_INVALID_ARG;
    }

    memset(&put, 0, sizeof(put));
    memset(&conn, 0, sizeof(conn));
    memset(&hdr, 0, sizeof(hdr));
    memset(sent, 0, sizeof(sent));
    conn.fd = -1;

    snprintf(put.storage_key, sizeof(put.storage_key), "%s", key);
    memcpy(put.expected_sha256, expected, sizeof(put.expected_sha256));
    put.total_size = (int64_t)aegis_htonll((uint64_t)st.st_size);

    rc = open_storage(ctx, node->host, node->port, &conn);
    if (rc == AEGIS_OK) {
        rc = net_send_frame(&conn, OP_PUT_FILE_START, 2, AEGIS_OK, &put, sizeof(put));
    }
    if (rc == AEGIS_OK) {
        rc = net_send_file_stream(&conn, path, sent);
    }
    if (rc == AEGIS_OK) {
        rc = net_recv_frame(&conn, &hdr, &ack, sizeof(sent));
    }
    if (rc == AEGIS_OK) {
        /* Preserve ERR_SHA256_MISMATCH when the stream matched expected so callers can
           distinguish an existing-key hash collision from a transport failure. */
        if (hdr.msg_type == OP_PUT_FILE_START && hdr.request_id == 2 &&
            hdr.status_code == ERR_SHA256_MISMATCH && strcmp(sent, expected) == 0) {
            rc = ERR_SHA256_MISMATCH;
        } else if (hdr.msg_type != OP_PUT_FILE_START || hdr.request_id != 2 ||
                   hdr.status_code != AEGIS_OK || hdr.payload_len != sizeof(sent) ||
                   ack == NULL || memcmp(ack, expected, sizeof(sent)) != 0 ||
                   strcmp(sent, expected) != 0) {
            rc = ERR_REPLICA_FAILED;
        }
    }

    free(ack);
    if (conn.fd >= 0) {
        net_conn_close(&conn);
    }
    AEGIS_LOG_INFO("RPC TX [node=%s:%u req=2] OP_PUT_FILE_START key=%s size=%lld -> rc=%d",
                   node->node_id, (unsigned)node->port, key, (long long)st.st_size, rc);
    return rc;
}

int repl_delete_node(coord_ctx_t *ctx, const aegis_node_info_t *node, const char *key) {
    rpc_storage_key_req_t req;
    aegis_conn_t conn;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;
    int rc = ERR_INVALID_ARG;

    if (!ctx || !node || !key || strlen(key) >= sizeof(req.storage_key)) {
        return ERR_INVALID_ARG;
    }
    memset(&req, 0, sizeof(req));
    memset(&conn, 0, sizeof(conn));
    memset(&hdr, 0, sizeof(hdr));
    conn.fd = -1;
    snprintf(req.storage_key, sizeof(req.storage_key), "%s", key);

    rc = open_storage(ctx, node->host, node->port, &conn);
    if (rc == AEGIS_OK) {
        rc = net_send_frame(&conn, OP_DELETE_FILE, 3, AEGIS_OK, &req, sizeof(req));
    }
    if (rc == AEGIS_OK) {
        rc = net_recv_frame(&conn, &hdr, &payload, 0);
    }
    if (rc == AEGIS_OK && (hdr.msg_type != OP_DELETE_FILE || hdr.request_id != 3 ||
                           hdr.status_code != AEGIS_OK)) {
        rc = (hdr.status_code != AEGIS_OK) ? hdr.status_code : ERR_REPLICA_FAILED;
    }

    free(payload);
    if (conn.fd >= 0) {
        net_conn_close(&conn);
    }
    return rc;
}

int repl_write_rf2(coord_ctx_t *ctx, const char *key, const char *path, const char *expected,
                   char out_node_ids[2][32]) {
    aegis_node_info_t *nodes = NULL;
    aegis_node_info_t stored_nodes[2];
    size_t count = 0, healthy = 0, stored = 0;
    char staged_sha[AEGIS_SHA256_HEX];
    char committed_sha[AEGIS_SHA256_HEX];
    bool in_staged = false;
    bool committed = false;
    bool inflight_held = false;
    int rc = ERR_REPLICA_FAILED;

    if (!ctx || !ctx->db || !key || !key[0] || strlen(key) >= AEGIS_STORAGE_KEY_LEN ||
        !path || !expected || !out_node_ids) {
        return ERR_INVALID_ARG;
    }
    memset(stored_nodes, 0, sizeof(stored_nodes));
    memset(staged_sha, 0, sizeof(staged_sha));
    memset(committed_sha, 0, sizeof(committed_sha));

    rc = acquire_inflight_key(ctx->db, key);
    if (rc != AEGIS_OK) {
        return rc;
    }
    inflight_held = true;

    compact_staged_keys(ctx);

    in_staged = lookup_staged_key(ctx->db, key, staged_sha);
    if (in_staged && strcmp(staged_sha, expected) != 0) {
        rc = ERR_SHA256_MISMATCH;
        goto cleanup;
    }

    rc = is_key_committed_in_db(ctx, key, &committed, committed_sha);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    /* Reject writes to superseded historical versions (committed_sha empty) as well as
       mismatched hashes for the current committed version. */
    if (committed && (committed_sha[0] == '\0' || strcmp(committed_sha, expected) != 0)) {
        rc = ERR_SHA256_MISMATCH;
        goto cleanup;
    }

    rc = coord_db_list_nodes(ctx, &nodes, &count);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    for (size_t i = 0; i < count; ++i) {
        if (nodes[i].status == AEGIS_NODE_ONLINE && nodes[i].host[0] != '\0' && nodes[i].port != 0) {
            ++healthy;
        }
    }
    if (healthy < 2u) {
        rc = ERR_NO_HEALTHY_STORAGE;
        goto cleanup;
    }

    for (size_t i = 0; i < count && stored < 2u; ++i) {
        if (nodes[i].status != AEGIS_NODE_ONLINE || nodes[i].host[0] == '\0' || nodes[i].port == 0) {
            continue;
        }
        if (stored == 1u && nodes[i].port == stored_nodes[0].port &&
            strcmp(nodes[i].host, stored_nodes[0].host) == 0) {
            continue;
        }
        int put_rc = repl_put_node(ctx, &nodes[i], key, path, expected);
        if (put_rc == ERR_SHA256_MISMATCH && !in_staged && !committed) {
            /* Uncommitted orphan left by an earlier failed upload or Coordinator crash. */
            if (repl_delete_node(ctx, &nodes[i], key) == AEGIS_OK) {
                put_rc = repl_put_node(ctx, &nodes[i], key, path, expected);
            }
        }
        if (put_rc == AEGIS_OK) {
            stored_nodes[stored++] = nodes[i];
        }
    }

    if (stored != 2u) {
        /* Roll back a partial 1-of-2 write only after confirming the key is neither
           staged nor committed in DB so a committed replica is never deleted. */
        if (stored == 1u) {
            bool committed_now = true;
            bool staged_now = lookup_staged_key(ctx->db, key, NULL);
            if (!staged_now &&
                is_key_committed_in_db(ctx, key, &committed_now, NULL) == AEGIS_OK &&
                !committed_now) {
                (void)repl_delete_node(ctx, &stored_nodes[0], key);
            }
        }
        rc = ERR_REPLICA_FAILED;
        goto cleanup;
    }

    record_staged_key(ctx->db, key, expected);
    memset(out_node_ids, 0, 2u * 32u);
    memcpy(out_node_ids[0], stored_nodes[0].node_id, sizeof(out_node_ids[0]));
    memcpy(out_node_ids[1], stored_nodes[1].node_id, sizeof(out_node_ids[1]));
    rc = AEGIS_OK;

cleanup:
    free(nodes);
    if (inflight_held) {
        release_inflight_key(ctx->db, key);
    }
    return rc;
}

/* Evicts a confirmed-corrupt replica from coordinator.db (recomputing files.status so
   coord_repair_thread() heals RF=2) and deletes the corrupt object on disk best-effort. */
static void evict_corrupt_replica(coord_ctx_t *ctx, const char *file_id, int64_t version,
                                  const char *expected_sha, const aegis_replica_info_t *rep) {
    const char *sql_del =
        "DELETE FROM replicas"
        " WHERE file_id = ?1 AND version = ?2 AND node_id = ?3"
        "   AND EXISTS (SELECT 1 FROM files WHERE file_id = ?1"
        "               AND current_version = ?2 AND sha256 = ?4);";
    const char *sql_health =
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
    sqlite3_stmt *stmt = NULL;
    bool in_tx = false;
    bool evicted = false;

    if (ctx == NULL || ctx->db == NULL || rep == NULL) {
        return;
    }
    if (pthread_mutex_lock(&ctx->db_mutex) != 0) {
        return;
    }
    if (sqlite3_exec(ctx->db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
        goto db_cleanup;
    }
    in_tx = true;

    if (sqlite3_prepare_v2(ctx->db, sql_del, -1, &stmt, NULL) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 1, file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, version) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 3, rep->node_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 4, expected_sha, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_step(stmt) != SQLITE_DONE) {
        goto db_cleanup;
    }
    evicted = sqlite3_changes(ctx->db) > 0;
    sqlite3_finalize(stmt);
    stmt = NULL;

    if (evicted) {
        if (sqlite3_prepare_v2(ctx->db, sql_health, -1, &stmt, NULL) != SQLITE_OK ||
            sqlite3_bind_text(stmt, 1, file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
            sqlite3_step(stmt) != SQLITE_DONE) {
            evicted = false;
            goto db_cleanup;
        }
        sqlite3_finalize(stmt);
        stmt = NULL;
    }

    if (sqlite3_exec(ctx->db, "COMMIT;", NULL, NULL, NULL) == SQLITE_OK) {
        in_tx = false;
    } else {
        evicted = false;
    }

db_cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    if (in_tx) {
        (void)sqlite3_exec(ctx->db, "ROLLBACK;", NULL, NULL, NULL);
    }
    pthread_mutex_unlock(&ctx->db_mutex);

    if (evicted) {
        aegis_node_info_t node;
        memset(&node, 0, sizeof(node));
        snprintf(node.node_id, sizeof(node.node_id), "%s", rep->node_id);
        snprintf(node.host, sizeof(node.host), "%s", rep->host);
        node.port = rep->port;
        (void)repl_delete_node(ctx, &node, rep->storage_key);
    }
}

int repl_fetch_verified(coord_ctx_t *ctx, const char *id, int64_t version, const char *expected,
                        const char *tmp) {
    aegis_replica_info_t replicas[4];
    bool corrupt[4] = {false, false, false, false};
    size_t count = 0;

    memset(replicas, 0, sizeof(replicas));
    int rc = coord_db_get_replicas(ctx, id, version, replicas, 4, &count);
    if (rc != AEGIS_OK) {
        return rc;
    }

    rc = ERR_NO_HEALTHY_STORAGE;
    for (size_t i = 0; i < count; ++i) {
        aegis_conn_t conn;
        rpc_storage_key_req_t get;
        char hash[AEGIS_SHA256_HEX];
        if (replicas[i].node_status != AEGIS_NODE_ONLINE ||
            replicas[i].host[0] == '\0' || replicas[i].port == 0) {
            continue;
        }
        memset(&conn, 0, sizeof(conn));
        memset(&get, 0, sizeof(get));
        memset(hash, 0, sizeof(hash));
        conn.fd = -1;
        snprintf(get.storage_key, sizeof(get.storage_key), "%s", replicas[i].storage_key);

        rc = open_storage(ctx, replicas[i].host, replicas[i].port, &conn);
        if (rc == AEGIS_OK) {
            rc = net_send_frame(&conn, OP_GET_FILE, 2, AEGIS_OK, &get, sizeof(get));
        }
        if (rc == AEGIS_OK) {
            rc = net_recv_file_stream(&conn, tmp, -1, hash);
        }
        if (conn.fd >= 0) {
            net_conn_close(&conn);
        }
        if (rc == AEGIS_OK && strcmp(hash, expected) != 0) {
            corrupt[i] = true;
            rc = ERR_SHA256_MISMATCH;
        }
        AEGIS_LOG_INFO("RPC TX [node=%s:%u req=2] OP_GET_FILE key=%s -> rc=%d",
                       replicas[i].node_id, (unsigned)replicas[i].port,
                       replicas[i].storage_key, rc);
        if (rc == AEGIS_OK) {
            break;
        }
    }

    for (size_t i = 0; i < count; ++i) {
        if (corrupt[i]) {
            evict_corrupt_replica(ctx, id, version, expected, &replicas[i]);
        }
    }
    return rc;
}

int repl_read_failover(coord_ctx_t *ctx, const char *id, int64_t version, const char *expected,
                       aegis_conn_t *client) {
    char tmp[PATH_MAX], hash[AEGIS_SHA256_HEX];
    bool tmp_created = false;
    int rc = ERR_DISK_IO;

    if (!ctx || !id || !expected || !client) {
        return ERR_INVALID_ARG;
    }
    const char *tmp_base = ctx->tmp_dir[0] != '\0' ? ctx->tmp_dir : "/tmp";
    int n = snprintf(tmp, sizeof(tmp), "%s/read-XXXXXX", tmp_base);
    if (n < 0 || n >= PATH_MAX) {
        return ERR_INVALID_ARG;
    }
    int fd = mkstemp(tmp);
    if (fd < 0) {
        return ERR_DISK_IO;
    }
    tmp_created = true;
    if (close(fd) != 0) {
        goto cleanup;
    }
    rc = repl_fetch_verified(ctx, id, version, expected, tmp);
    if (rc == AEGIS_OK) {
        rc = net_send_file_stream(client, tmp, hash);
    }

cleanup:
    if (tmp_created && unlink(tmp) != 0 && errno != ENOENT && rc == AEGIS_OK) {
        rc = ERR_DISK_IO;
    }
    return rc;
}
