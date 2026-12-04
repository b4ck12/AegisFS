#include "aegis_coord_internal.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int repl_put_node(coord_ctx_t *, const aegis_node_info_t *, const char *, const char *, const char *);
int repl_fetch_verified(coord_ctx_t *, const char *, int64_t, const char *, const char *);
/* Only committed versions with two other recorded, online copies can be pruned.
 * An unrecognized key can still belong to an upload awaiting its DB commit. */
static int prune_allowed(coord_ctx_t *ctx, const char *key, const char *node, bool *allowed) {
    const char sql[] = "SELECT EXISTS(SELECT 1 FROM replicas r JOIN files f ON f.file_id=r.file_id"
        " AND f.current_version=r.version JOIN storage_nodes s ON s.node_id=r.node_id"
        " WHERE r.storage_key=?1 AND s.status='ONLINE' AND r.node_id<>?2 GROUP BY r.file_id,r.version"
        " HAVING COUNT(*)>=2) AND NOT EXISTS(SELECT 1 FROM replicas WHERE storage_key=?1 AND node_id=?2)";
    sqlite3_stmt *stmt = NULL;
    if (pthread_mutex_lock(&ctx->db_mutex)) return ERR_DB_IO;
    int rc = ERR_DB_IO;
    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) == SQLITE_OK &&
        sqlite3_bind_text(stmt, 1, key, -1, SQLITE_STATIC) == SQLITE_OK &&
        sqlite3_bind_text(stmt, 2, node, -1, SQLITE_STATIC) == SQLITE_OK &&
        sqlite3_step(stmt) == SQLITE_ROW) {
        *allowed = sqlite3_column_int(stmt, 0) != 0;
        rc = AEGIS_OK;
    }
    if (sqlite3_finalize(stmt) != SQLITE_OK) rc = ERR_DB_IO;
    if (pthread_mutex_unlock(&ctx->db_mutex)) rc = ERR_DB_IO;
    return rc;
}

int repair_handle_heartbeat(coord_ctx_t *ctx, const rpc_storage_hb_t *hb, const char *keys,
                            aegis_conn_t *conn) {
    if (!ctx || !hb || !conn || !hb->node_id[0] || !hb->address[0] || !hb->port ||
        (hb->key_count && !keys) || hb->key_count > 32766) return ERR_INVALID_ARG;
    if (!memchr(hb->node_id, 0, sizeof(hb->node_id)) ||
        !memchr(hb->address, 0, sizeof(hb->address)) ||
        (conn->peer_id[0] && strcmp(conn->peer_id, hb->node_id) != 0))
        return ERR_INVALID_ARG;
    /* Validate the entire inventory before refreshing the node's liveness. */
    for (size_t i = 0; i < hb->key_count; ++i) {
        if (!memchr(keys + i * AEGIS_STORAGE_KEY_LEN, 0, AEGIS_STORAGE_KEY_LEN))
            return ERR_INVALID_ARG;
    }
    size_t length = sizeof(rpc_storage_hb_resp_t);
    unsigned char *reply = calloc(1, length + (size_t)hb->key_count * AEGIS_STORAGE_KEY_LEN);
    if (!reply) return ERR_DISK_IO;
    int rc = coord_db_upsert_node(ctx, hb->node_id, hb->address, hb->port,
                                 hb->free_bytes, coord_now_ms());
    uint32_t count = 0;
    for (size_t i = 0; rc == AEGIS_OK && i < hb->key_count; ++i) {
        const char *key = keys + i * AEGIS_STORAGE_KEY_LEN;
        bool allowed = false;
        rc = prune_allowed(ctx, key, hb->node_id, &allowed);
        if (rc == AEGIS_OK && allowed) {
            memcpy(reply + length, key, AEGIS_STORAGE_KEY_LEN);
            length += AEGIS_STORAGE_KEY_LEN;
            ++count;
        }
    }
    ((rpc_storage_hb_resp_t *)reply)->delete_count = htonl(count);
    int sent = net_send_frame(conn, OP_STORAGE_HB_RESP, 0, rc, rc ? NULL : reply,
                              rc ? 0 : (uint32_t)length);
    free(reply);
    return rc ? rc : sent;
}

/* Replace the lost placement and update health in one conditional transaction.
 * A version or membership change during the copy invalidates this placement. */
static int publish_repair(coord_ctx_t *ctx, const aegis_file_meta_t *file, const char *key,
                          const char *dest) {
    const char *steps[] = {
        "INSERT INTO replicas(file_id,version,node_id,storage_key,verified_at)"
        " SELECT ?1,?2,?3,?4,?5 WHERE EXISTS(SELECT 1 FROM files WHERE file_id=?1 AND current_version=?2)"
        " AND EXISTS(SELECT 1 FROM storage_nodes WHERE node_id=?3 AND status='ONLINE')"
        " AND 1=(SELECT COUNT(*) FROM replicas JOIN storage_nodes USING(node_id)"
        " WHERE file_id=?1 AND version=?2 AND status='ONLINE')",
        "DELETE FROM replicas WHERE file_id=?1 AND version=?2 AND node_id IN"
        " (SELECT node_id FROM storage_nodes WHERE status='OFFLINE')",
        "UPDATE files SET status='HEALTHY' WHERE file_id=?1 AND current_version=?2"
    };
    if (pthread_mutex_lock(&ctx->db_mutex)) return ERR_DB_IO;
    bool tx = sqlite3_exec(ctx->db, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK;
    bool ok = tx;
    for (size_t i = 0; ok && i < 3; ++i) {
        sqlite3_stmt *s = NULL;
        ok = sqlite3_prepare_v2(ctx->db, steps[i], -1, &s, NULL) == SQLITE_OK &&
             sqlite3_bind_text(s, 1, file->file_id, -1, SQLITE_STATIC) == SQLITE_OK &&
             sqlite3_bind_int64(s, 2, file->version) == SQLITE_OK;
        if (ok && i == 0)
            ok = sqlite3_bind_text(s, 3, dest, -1, SQLITE_STATIC) == SQLITE_OK &&
                 sqlite3_bind_text(s, 4, key, -1, SQLITE_STATIC) == SQLITE_OK &&
                 sqlite3_bind_int64(s, 5, coord_now_ms()) == SQLITE_OK;
        ok = ok && sqlite3_step(s) == SQLITE_DONE && (i != 0 || sqlite3_changes(ctx->db) == 1);
        if (sqlite3_finalize(s) != SQLITE_OK) ok = false;
    }
    if (ok) ok = sqlite3_exec(ctx->db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK;
    if (tx && !ok && sqlite3_exec(ctx->db, "ROLLBACK", NULL, NULL, NULL) != SQLITE_OK)
        AEGIS_LOG_ERR("Repair rollback failed");
    if (pthread_mutex_unlock(&ctx->db_mutex)) ok = false;
    return ok ? AEGIS_OK : ERR_DB_IO;
}

static int repair_file(coord_ctx_t *ctx, aegis_file_meta_t *file,
                       aegis_node_info_t *nodes, size_t count) {
    char key[AEGIS_STORAGE_KEY_LEN], tmp[PATH_MAX];
    int n = snprintf(key, sizeof(key), "%s_v%lld", file->file_id, (long long)file->version);
    if (n < 0 || (size_t)n >= sizeof(key)) return ERR_INVALID_ARG;
    n = snprintf(tmp, sizeof(tmp), "%s/repair-XXXXXX", ctx->tmp_dir);
    if (n < 0 || n >= PATH_MAX) return ERR_INVALID_ARG;
    for (size_t i = 0; i < count; ++i) {
        if (nodes[i].status != AEGIS_NODE_ONLINE) continue;
        bool exists = false;
        for (size_t j = 0; j < file->replica_count && j < 4; ++j)
            if (!strcmp(nodes[i].node_id, file->replica_nodes[j])) exists = true;
        if (exists) continue;
        int fd = mkstemp(tmp);
        if (fd < 0) return ERR_DISK_IO;
        int rc = close(fd) ? ERR_DISK_IO : repl_fetch_verified(ctx, file->file_id, file->version,
                                                               file->sha256, tmp);
        if (!rc) rc = repl_put_node(ctx, &nodes[i], key, tmp, file->sha256);
        if (!rc) rc = publish_repair(ctx, file, key, nodes[i].node_id);
        if (unlink(tmp)) return ERR_DISK_IO;
        aegis_file_meta_t healed;
        if (!rc && ctx->cb_hub && !coord_db_get_file(ctx, file->name, &healed))
            cb_broadcast_event(ctx->cb_hub, EVENT_REPAIR_DONE, &healed, NULL, nodes[i].node_id);
        return rc;
    }
    return ERR_NO_HEALTHY_STORAGE;
}

void *coord_repair_thread(void *arg) {
    coord_ctx_t *ctx = arg;
    while (ctx->running) {
        aegis_node_info_t *nodes = NULL;
        aegis_file_meta_t *files = NULL;
        size_t nn = 0, nf = 0, marked = 0;
        int rc = coord_db_mark_stale_nodes_offline(ctx, coord_now_ms() - AEGIS_STORAGE_HB_TIMEOUT_MS, &marked);
        if (!rc && marked) {
            char detail[80];
            int n = snprintf(detail, sizeof(detail), "%zu storage node(s) OFFLINE", marked);
            if (n > 0 && (size_t)n < sizeof(detail)) {
                AEGIS_LOG_WARN("%s", detail);
                /* P3's callbacks.c maps event 4 to NODE_OFFLINE. */
                const uint8_t node_offline_event = 4u;
                if (ctx->cb_hub)
                    cb_broadcast_event(ctx->cb_hub, node_offline_event, NULL, NULL, detail);
            }
        }
        if (!rc) rc = coord_db_list_nodes(ctx, &nodes, &nn);
        if (!rc) rc = coord_db_list_files(ctx, &files, &nf);
        if (rc) AEGIS_LOG_WARN("Repair scan failed (%d)", rc);
        for (size_t i = 0; !rc && ctx->running && i < nf; ++i) {
            if (files[i].health == FILE_DEGRADED && repair_file(ctx, &files[i], nodes, nn))
                AEGIS_LOG_WARN("Repair deferred for %s", files[i].file_id);
        }
        free(files);
        free(nodes);
        for (int i = 0; i < 3 && ctx->running; ++i) sleep(1);
    }
    return NULL;
}
