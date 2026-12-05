#include "aegis_coord_internal.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define AEGIS_HB_SENTINEL_COMPLETE "__AEGIS_INVENTORY_COMPLETE__"
#define AEGIS_HB_SENTINEL_PARTIAL  "__AEGIS_INVENTORY_PARTIAL__"
#define AEGIS_HB_MAX_KEYS          32760u

int repl_put_node(coord_ctx_t *, const aegis_node_info_t *, const char *,
                  const char *, const char *);
int repl_delete_node(coord_ctx_t *, const aegis_node_info_t *, const char *);
int repl_fetch_verified(coord_ctx_t *, const char *, int64_t, const char *, const char *);
int repl_snapshot_active_keys(coord_ctx_t *ctx,
                              char (**out_keys)[AEGIS_STORAGE_KEY_LEN],
                              size_t *out_count);

typedef struct {
    char    file_id[AEGIS_UUID_STR_LEN];
    int64_t version;
} missing_replica_t;

static int cmp_cstr_ptr(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static bool key_in_sorted(const char *const *sorted, size_t count, const char *key) {
    if (sorted == NULL || count == 0) {
        return false;
    }
    return bsearch(&key, sorted, count, sizeof(*sorted), cmp_cstr_ptr) != NULL;
}

static bool key_in_active(char (*active)[AEGIS_STORAGE_KEY_LEN], size_t count, const char *key) {
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(active[i], key) == 0) {
            return true;
        }
    }
    return false;
}

/* Reconciles DB replicas against a COMPLETE inventory inside the caller's BEGIN IMMEDIATE tx. */
static int reconcile_missing_replicas_unlocked(sqlite3 *db, const char *node_id,
                                               const char *const *sorted_keys, size_t real_count,
                                               char (*active_keys)[AEGIS_STORAGE_KEY_LEN],
                                               size_t active_count) {
    const char *sql_sel =
        "SELECT file_id, version, storage_key FROM replicas WHERE node_id = ?1;";
    const char *sql_del =
        "DELETE FROM replicas WHERE file_id = ?1 AND version = ?2 AND node_id = ?3;";
    sqlite3_stmt *stmt = NULL;
    missing_replica_t *missing = NULL;
    size_t missing_cnt = 0, missing_cap = 0;
    int rc = ERR_DB_IO;

    if (sqlite3_prepare_v2(db, sql_sel, -1, &stmt, NULL) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 1, node_id, -1, SQLITE_STATIC) != SQLITE_OK) {
        goto cleanup;
    }
    for (;;) {
        int step = sqlite3_step(stmt);
        if (step == SQLITE_DONE) {
            break;
        }
        if (step != SQLITE_ROW) {
            goto cleanup;
        }
        const unsigned char *fid = sqlite3_column_text(stmt, 0);
        int64_t ver = sqlite3_column_int64(stmt, 1);
        const unsigned char *skey = sqlite3_column_text(stmt, 2);
        if (fid == NULL || skey == NULL) {
            continue;
        }
        if (key_in_sorted(sorted_keys, real_count, (const char *)skey) ||
            key_in_active(active_keys, active_count, (const char *)skey)) {
            continue;
        }
        if (missing_cnt == missing_cap) {
            size_t new_cap = (missing_cap == 0) ? 16u : (missing_cap * 2u);
            missing_replica_t *next = realloc(missing, new_cap * sizeof(*missing));
            if (next == NULL) {
                goto cleanup;
            }
            missing = next;
            missing_cap = new_cap;
        }
        memset(&missing[missing_cnt], 0, sizeof(missing[missing_cnt]));
        snprintf(missing[missing_cnt].file_id, sizeof(missing[missing_cnt].file_id),
                 "%s", (const char *)fid);
        missing[missing_cnt].version = ver;
        ++missing_cnt;
    }
    if (sqlite3_finalize(stmt) != SQLITE_OK) {
        stmt = NULL;
        goto cleanup;
    }
    stmt = NULL;

    if (missing_cnt > 0) {
        if (sqlite3_prepare_v2(db, sql_del, -1, &stmt, NULL) != SQLITE_OK) {
            goto cleanup;
        }
        for (size_t i = 0; i < missing_cnt; ++i) {
            sqlite3_reset(stmt);
            sqlite3_clear_bindings(stmt);
            if (sqlite3_bind_text(stmt, 1, missing[i].file_id, -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_bind_int64(stmt, 2, missing[i].version) != SQLITE_OK ||
                sqlite3_bind_text(stmt, 3, node_id, -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_step(stmt) != SQLITE_DONE) {
                goto cleanup;
            }
        }
        if (sqlite3_finalize(stmt) != SQLITE_OK) {
            stmt = NULL;
            goto cleanup;
        }
        stmt = NULL;
    }
    rc = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    free(missing);
    return rc;
}

int repair_handle_heartbeat(coord_ctx_t *ctx, const rpc_storage_hb_t *hb, const char *keys,
                            aegis_conn_t *conn) {
    const char *sql_upsert =
        "INSERT INTO storage_nodes (node_id, address, status, free_bytes, last_seen)"
        " VALUES (?1, ?2, 'ONLINE', ?3, ?4)"
        " ON CONFLICT(node_id) DO UPDATE SET"
        "   address    = excluded.address,"
        "   status     = 'ONLINE',"
        "   free_bytes = excluded.free_bytes,"
        "   last_seen  = excluded.last_seen;";
    /* Only committed versions with two other recorded, online copies can be pruned.
       An unrecognized key can still belong to an upload awaiting its DB commit. */
    const char *sql_prune =
        "SELECT EXISTS("
        "  SELECT 1 FROM replicas r"
        "  JOIN files f ON f.file_id = r.file_id AND f.current_version = r.version"
        "  JOIN storage_nodes s ON s.node_id = r.node_id"
        "  WHERE r.storage_key = ?1 AND s.status = 'ONLINE' AND r.node_id <> ?2"
        "  GROUP BY r.file_id, r.version HAVING COUNT(*) >= 2"
        ") AND NOT EXISTS("
        "  SELECT 1 FROM replicas WHERE storage_key = ?1 AND node_id = ?2"
        ");";
    const char *sql_sync_health =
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

    const char **real_keys = NULL;
    char (*active_keys)[AEGIS_STORAGE_KEY_LEN] = NULL;
    unsigned char *reply = NULL;
    sqlite3_stmt *stmt = NULL;
    size_t real_count = 0, active_count = 0;
    size_t reply_len = sizeof(rpc_storage_hb_resp_t);
    uint32_t delete_count = 0;
    bool has_complete = false, has_partial = false;
    bool db_locked = false, in_tx = false;
    int rc = ERR_DB_IO;

    if (!ctx || !ctx->db || !hb || !conn || !hb->node_id[0] || !hb->address[0] || !hb->port ||
        (hb->key_count && !keys) || hb->key_count > AEGIS_HB_MAX_KEYS) {
        return ERR_INVALID_ARG;
    }
    if (!memchr(hb->node_id, 0, sizeof(hb->node_id)) ||
        !memchr(hb->address, 0, sizeof(hb->address)) ||
        (conn->peer_id[0] && strcmp(conn->peer_id, hb->node_id) != 0)) {
        return ERR_INVALID_ARG;
    }
    /* Validate the entire inventory before mutating node liveness or replicas. */
    for (size_t i = 0; i < hb->key_count; ++i) {
        if (!memchr(keys + i * AEGIS_STORAGE_KEY_LEN, 0, AEGIS_STORAGE_KEY_LEN)) {
            return ERR_INVALID_ARG;
        }
    }

    if (hb->key_count > 0) {
        real_keys = calloc(hb->key_count, sizeof(*real_keys));
        if (real_keys == NULL) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }
        for (size_t i = 0; i < hb->key_count; ++i) {
            const char *k = keys + i * AEGIS_STORAGE_KEY_LEN;
            if (strcmp(k, AEGIS_HB_SENTINEL_COMPLETE) == 0) {
                has_complete = true;
            } else if (strcmp(k, AEGIS_HB_SENTINEL_PARTIAL) == 0) {
                has_partial = true;
            } else {
                real_keys[real_count++] = k;
            }
        }
        if (real_count > 1u) {
            qsort(real_keys, real_count, sizeof(*real_keys), cmp_cstr_ptr);
        }
    }

    /* Snapshot in-flight/staged keys BEFORE acquiring db_mutex so locks never nest. */
    bool do_reverse = (has_complete && !has_partial);
    if (do_reverse) {
        rc = repl_snapshot_active_keys(ctx, &active_keys, &active_count);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
    }

    reply = calloc(1, reply_len + real_count * AEGIS_STORAGE_KEY_LEN);
    if (reply == NULL) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }

    char address[AEGIS_MAX_HOST + 8];
    if (strchr(hb->address, ':') != NULL) {
        snprintf(address, sizeof(address), "%s", hb->address);
    } else {
        snprintf(address, sizeof(address), "%s:%u", hb->address, (unsigned)hb->port);
    }

    if (pthread_mutex_lock(&ctx->db_mutex) != 0) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    db_locked = true;

    if (sqlite3_exec(ctx->db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    in_tx = true;

    if (do_reverse) {
        rc = reconcile_missing_replicas_unlocked(ctx->db, hb->node_id, real_keys, real_count,
                                                 active_keys, active_count);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
    }

    /* Upsert ONLINE status atomically AFTER reverse reconciliation so an OFFLINE node
       returning with a wiped disk is never visible as ONLINE with phantom replicas. */
    if (sqlite3_prepare_v2(ctx->db, sql_upsert, -1, &stmt, NULL) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 1, hb->node_id, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 2, address, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 3, (int64_t)hb->free_bytes) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 4, coord_now_ms()) != SQLITE_OK ||
        sqlite3_step(stmt) != SQLITE_DONE) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_finalize(stmt) != SQLITE_OK) {
        stmt = NULL;
        rc = ERR_DB_IO;
        goto cleanup;
    }
    stmt = NULL;

    if (real_count > 0) {
        if (sqlite3_prepare_v2(ctx->db, sql_prune, -1, &stmt, NULL) != SQLITE_OK) {
            rc = ERR_DB_IO;
            goto cleanup;
        }
        for (size_t i = 0; i < real_count; ++i) {
            if (i > 0 && strcmp(real_keys[i], real_keys[i - 1]) == 0) {
                continue;
            }
            sqlite3_reset(stmt);
            sqlite3_clear_bindings(stmt);
            if (sqlite3_bind_text(stmt, 1, real_keys[i], -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_bind_text(stmt, 2, hb->node_id, -1, SQLITE_STATIC) != SQLITE_OK ||
                sqlite3_step(stmt) != SQLITE_ROW) {
                rc = ERR_DB_IO;
                goto cleanup;
            }
            if (sqlite3_column_int(stmt, 0) != 0) {
                snprintf((char *)(reply + reply_len), AEGIS_STORAGE_KEY_LEN, "%s", real_keys[i]);
                reply_len += AEGIS_STORAGE_KEY_LEN;
                ++delete_count;
            }
        }
        if (sqlite3_finalize(stmt) != SQLITE_OK) {
            stmt = NULL;
            rc = ERR_DB_IO;
            goto cleanup;
        }
        stmt = NULL;
    }

    if (sqlite3_exec(ctx->db, sql_sync_health, NULL, NULL, NULL) != SQLITE_OK ||
        sqlite3_exec(ctx->db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    in_tx = false;
    if (pthread_mutex_unlock(&ctx->db_mutex) != 0) {
        db_locked = false;
        rc = ERR_DB_IO;
        goto cleanup;
    }
    db_locked = false;
    rc = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    if (in_tx) {
        (void)sqlite3_exec(ctx->db, "ROLLBACK;", NULL, NULL, NULL);
    }
    if (db_locked) {
        pthread_mutex_unlock(&ctx->db_mutex);
    }

    rpc_storage_hb_resp_t resp;
    memset(&resp, 0, sizeof(resp));
    resp.delete_count = htonl(delete_count);
    if (reply != NULL) {
        memcpy(reply, &resp, sizeof(resp));
    }
    int sent = net_send_frame(conn, OP_STORAGE_HB_RESP, 0, rc,
                              (rc == AEGIS_OK && reply != NULL) ? reply : NULL,
                              (rc == AEGIS_OK && reply != NULL) ? (uint32_t)reply_len : 0u);
    free(reply);
    free(active_keys);
    free(real_keys);
    return rc != AEGIS_OK ? rc : sent;
}

/* Replace the lost placement and update health in one conditional transaction.
   A version or membership change during the copy invalidates this placement. */
static int publish_repair(coord_ctx_t *ctx, const aegis_file_meta_t *file, const char *key,
                          const char *dest) {
    const char *steps[] = {
        "INSERT INTO replicas(file_id,version,node_id,storage_key,verified_at)"
        " SELECT ?1,?2,?3,?4,?5"
        " WHERE EXISTS(SELECT 1 FROM files WHERE file_id=?1 AND current_version=?2)"
        " AND EXISTS(SELECT 1 FROM storage_nodes WHERE node_id=?3 AND status='ONLINE')"
        " AND NOT EXISTS(SELECT 1 FROM replicas WHERE file_id=?1 AND version=?2 AND node_id=?3)"
        " AND 1=(SELECT COUNT(*) FROM replicas JOIN storage_nodes USING(node_id)"
        " WHERE file_id=?1 AND version=?2 AND status='ONLINE')",
        "DELETE FROM replicas WHERE file_id=?1 AND version=?2 AND node_id IN"
        " (SELECT node_id FROM storage_nodes WHERE status='OFFLINE')",
        "UPDATE files SET status='HEALTHY' WHERE file_id=?1 AND current_version=?2"
    };
    if (pthread_mutex_lock(&ctx->db_mutex) != 0) {
        return ERR_DB_IO;
    }
    bool tx = sqlite3_exec(ctx->db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) == SQLITE_OK;
    bool ok = tx;
    for (size_t i = 0; ok && i < 3u; ++i) {
        sqlite3_stmt *s = NULL;
        ok = sqlite3_prepare_v2(ctx->db, steps[i], -1, &s, NULL) == SQLITE_OK &&
             sqlite3_bind_text(s, 1, file->file_id, -1, SQLITE_STATIC) == SQLITE_OK &&
             sqlite3_bind_int64(s, 2, file->version) == SQLITE_OK;
        if (ok && i == 0) {
            ok = sqlite3_bind_text(s, 3, dest, -1, SQLITE_STATIC) == SQLITE_OK &&
                 sqlite3_bind_text(s, 4, key, -1, SQLITE_STATIC) == SQLITE_OK &&
                 sqlite3_bind_int64(s, 5, coord_now_ms()) == SQLITE_OK;
        }
        ok = ok && sqlite3_step(s) == SQLITE_DONE && (i != 0 || sqlite3_changes(ctx->db) == 1);
        if (sqlite3_finalize(s) != SQLITE_OK) {
            ok = false;
        }
    }
    if (ok) {
        ok = sqlite3_exec(ctx->db, "COMMIT;", NULL, NULL, NULL) == SQLITE_OK;
    }
    if (tx && !ok && sqlite3_exec(ctx->db, "ROLLBACK;", NULL, NULL, NULL) != SQLITE_OK) {
        AEGIS_LOG_ERR("Repair rollback failed");
    }
    if (pthread_mutex_unlock(&ctx->db_mutex) != 0) {
        ok = false;
    }
    return ok ? AEGIS_OK : ERR_DB_IO;
}

static bool is_repair_candidate(const aegis_node_info_t *cand,
                                const aegis_replica_info_t *reps, size_t rep_count) {
    if (cand->status != AEGIS_NODE_ONLINE || cand->host[0] == '\0' || cand->port == 0) {
        return false;
    }
    for (size_t j = 0; j < rep_count; ++j) {
        if (strcmp(cand->node_id, reps[j].node_id) == 0) {
            return false;
        }
        if (reps[j].node_status == AEGIS_NODE_ONLINE &&
            cand->port == reps[j].port && strcmp(cand->host, reps[j].host) == 0) {
            return false;
        }
    }
    return true;
}

static bool node_in_replicas_db(coord_ctx_t *ctx, const char *file_id, int64_t version,
                                const char *node_id) {
    aegis_replica_info_t reps[4];
    size_t count = 0;
    memset(reps, 0, sizeof(reps));
    if (coord_db_get_replicas(ctx, file_id, version, reps, 4, &count) != AEGIS_OK) {
        return true; /* Fail closed: never delete if DB state cannot be verified. */
    }
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(reps[i].node_id, node_id) == 0) {
            return true;
        }
    }
    return false;
}

static int repair_file(coord_ctx_t *ctx, aegis_file_meta_t *file,
                       aegis_node_info_t *nodes, size_t count) {
    char key[AEGIS_STORAGE_KEY_LEN], tmp[PATH_MAX];
    aegis_replica_info_t reps[4];
    size_t rep_count = 0;
    bool has_candidate = false;
    bool tmp_created = false;
    int rc = ERR_NO_HEALTHY_STORAGE;

    int n = snprintf(key, sizeof(key), "%s_v%lld", file->file_id, (long long)file->version);
    if (n < 0 || (size_t)n >= sizeof(key)) {
        return ERR_INVALID_ARG;
    }
    const char *tmp_base = ctx->tmp_dir[0] != '\0' ? ctx->tmp_dir : "/tmp";
    n = snprintf(tmp, sizeof(tmp), "%s/repair-XXXXXX", tmp_base);
    if (n < 0 || n >= PATH_MAX) {
        return ERR_INVALID_ARG;
    }

    memset(reps, 0, sizeof(reps));
    rc = coord_db_get_replicas(ctx, file->file_id, file->version, reps, 4, &rep_count);
    if (rc != AEGIS_OK) {
        return rc;
    }
    for (size_t i = 0; i < count; ++i) {
        if (is_repair_candidate(&nodes[i], reps, rep_count)) {
            has_candidate = true;
            break;
        }
    }
    if (!has_candidate) {
        return ERR_NO_HEALTHY_STORAGE;
    }

    int fd = mkstemp(tmp);
    if (fd < 0) {
        return ERR_DISK_IO;
    }
    tmp_created = true;
    if (close(fd) != 0) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }
    rc = repl_fetch_verified(ctx, file->file_id, file->version, file->sha256, tmp);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    rc = ERR_NO_HEALTHY_STORAGE;
    for (size_t i = 0; i < count; ++i) {
        if (!is_repair_candidate(&nodes[i], reps, rep_count)) {
            continue;
        }
        int put_rc = repl_put_node(ctx, &nodes[i], key, tmp, file->sha256);
        if (put_rc == ERR_SHA256_MISMATCH &&
            !node_in_replicas_db(ctx, file->file_id, file->version, nodes[i].node_id)) {
            /* Clean stale or corrupt unrecorded file on the repair target and retry once. */
            if (repl_delete_node(ctx, &nodes[i], key) == AEGIS_OK) {
                put_rc = repl_put_node(ctx, &nodes[i], key, tmp, file->sha256);
            }
        }
        if (put_rc != AEGIS_OK) {
            rc = put_rc;
            continue;
        }
        int pub_rc = publish_repair(ctx, file, key, nodes[i].node_id);
        if (pub_rc != AEGIS_OK) {
            rc = pub_rc;
            continue;
        }
        aegis_file_meta_t healed;
        memset(&healed, 0, sizeof(healed));
        if (ctx->cb_hub && coord_db_get_file(ctx, file->name, &healed) == AEGIS_OK) {
            cb_broadcast_event(ctx->cb_hub, EVENT_REPAIR_DONE, &healed, NULL, nodes[i].node_id);
        }
        rc = AEGIS_OK;
        goto cleanup;
    }

cleanup:
    if (tmp_created && unlink(tmp) != 0 && errno != ENOENT && rc == AEGIS_OK) {
        rc = ERR_DISK_IO;
    }
    return rc;
}

void *coord_repair_thread(void *arg) {
    coord_ctx_t *ctx = arg;
    while (ctx->running) {
        aegis_node_info_t *nodes = NULL;
        aegis_file_meta_t *files = NULL;
        size_t nn = 0, nf = 0, marked = 0;
        int rc = coord_db_mark_stale_nodes_offline(
            ctx, coord_now_ms() - AEGIS_STORAGE_HB_TIMEOUT_MS, &marked);
        if (rc == AEGIS_OK && marked > 0) {
            char detail[80];
            int n = snprintf(detail, sizeof(detail), "%zu storage node(s) OFFLINE", marked);
            if (n > 0 && (size_t)n < sizeof(detail)) {
                AEGIS_LOG_WARN("%s", detail);
                /* P3's callbacks.c maps event 4 to NODE_OFFLINE. */
                const uint8_t node_offline_event = 4u;
                if (ctx->cb_hub) {
                    cb_broadcast_event(ctx->cb_hub, node_offline_event, NULL, NULL, detail);
                }
            }
        }
        if (rc == AEGIS_OK) {
            rc = coord_db_list_nodes(ctx, &nodes, &nn);
        }
        if (rc == AEGIS_OK) {
            rc = coord_db_list_files(ctx, &files, &nf);
        }
        if (rc != AEGIS_OK) {
            AEGIS_LOG_WARN("Repair scan failed (%d)", rc);
        }
        for (size_t i = 0; rc == AEGIS_OK && ctx->running && i < nf; ++i) {
            if (files[i].health == FILE_DEGRADED &&
                repair_file(ctx, &files[i], nodes, nn) != AEGIS_OK) {
                AEGIS_LOG_WARN("Repair deferred for %s", files[i].file_id);
            }
        }
        free(files);
        free(nodes);
        for (int i = 0; i < 3 && ctx->running; ++i) {
            sleep(1);
        }
    }
    return NULL;
}
