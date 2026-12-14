
#include "aegis_client_internal.h"

#include <sqlite3.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>

static int syncer_copy_column(
    sqlite3_stmt *stmt,
    int column,
    char *dest,
    size_t capacity)
{
    const unsigned char *value =
        sqlite3_column_text(stmt, column);

    int length = sqlite3_column_bytes(stmt, column);

    if (value == NULL ||
        length <= 0 ||
        (size_t)length >= capacity ||
        memchr(value, '\0', (size_t)length) != NULL) {
        return ERR_DB_IO;
    }

    memcpy(dest, value, (size_t)length);
    dest[length] = '\0';

    return AEGIS_OK;
}

int syncer_claim_next(
    sqlite3 *db,
    rpc_upload_start_t *upload_out,
    char pending_path_out[512])
{
    sqlite3_stmt *stmt = NULL;
    rpc_upload_start_t upload = {0};
    char pending_path[512] = {0};

    bool transaction_started = false;
    int result = ERR_DB_IO;
    int rc;

    const char *sql =
        "UPDATE pending_ops "
        "SET sync_state='IN_FLIGHT' "
        "WHERE rowid=("
        "SELECT rowid FROM pending_ops "
        "WHERE sync_state='PENDING' "
        "ORDER BY created_at ASC, rowid ASC "
        "LIMIT 1"
        ") AND sync_state='PENDING' "
        "AND NOT EXISTS ("
        "SELECT 1 FROM pending_ops "
        "WHERE sync_state='IN_FLIGHT'"
        ") "
        "RETURNING operation_id, file_name, "
        "base_version, pending_path, "
        "sha256, size_bytes;";

    if (db == NULL ||
        upload_out == NULL ||
        pending_path_out == NULL) {
        return ERR_INVALID_ARG;
    }

    memset(upload_out, 0, sizeof(*upload_out));
    pending_path_out[0] = '\0';

    rc = sqlite3_exec(
        db, "BEGIN IMMEDIATE;",
        NULL, NULL, NULL
    );

    if (rc != SQLITE_OK) {
        goto cleanup;
    }

    transaction_started = true;

    rc = sqlite3_prepare_v2(
        db, sql, -1, &stmt, NULL
    );

    if (rc != SQLITE_OK) {
        goto cleanup;
    }

    rc = sqlite3_step(stmt);

    if (rc == SQLITE_DONE) {
        result = ERR_NOT_FOUND;
        goto cleanup;
    }

    if (rc != SQLITE_ROW) {
        goto cleanup;
    }

    if (syncer_copy_column(
            stmt, 0,
            upload.operation_id,
            sizeof(upload.operation_id)
        ) != AEGIS_OK ||
        syncer_copy_column(
            stmt, 1,
            upload.name,
            sizeof(upload.name)
        ) != AEGIS_OK ||
        syncer_copy_column(
            stmt, 3,
            pending_path,
            sizeof(pending_path)
        ) != AEGIS_OK ||
        syncer_copy_column(
            stmt, 4,
            upload.expected_sha256,
            sizeof(upload.expected_sha256)
        ) != AEGIS_OK) {
        goto cleanup;
    }

    upload.base_version =
        sqlite3_column_int64(stmt, 2);

    upload.total_size =
        sqlite3_column_int64(stmt, 5);

    if (upload.base_version < 0 ||
        upload.total_size < 0 ||
        upload.total_size > AEGIS_MAX_FILE_SIZE ||
        strlen(upload.operation_id) !=
            AEGIS_UUID_STR_LEN - 1 ||
        strlen(upload.expected_sha256) !=
            AEGIS_SHA256_HEX - 1 ||
        aegis_validate_logical_name(upload.name)
            != AEGIS_OK) {
        goto cleanup;
    }

    if (sqlite3_step(stmt) != SQLITE_DONE) {
        goto cleanup;
    }

    rc = sqlite3_finalize(stmt);
    stmt = NULL;

    if (rc != SQLITE_OK) {
        goto cleanup;
    }

    rc = sqlite3_exec(
        db, "COMMIT;",
        NULL, NULL, NULL
    );

    if (rc != SQLITE_OK) {
        goto cleanup;
    }

    transaction_started = false;

    *upload_out = upload;

    memcpy(
        pending_path_out,
        pending_path,
        sizeof(pending_path)
    );

    result = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        if (sqlite3_finalize(stmt) != SQLITE_OK) {
            result = ERR_DB_IO;
        }
    }

    if (transaction_started &&
        !sqlite3_get_autocommit(db)) {
        if (sqlite3_exec(
                db, "ROLLBACK;",
                NULL, NULL, NULL
            ) != SQLITE_OK) {
            AEGIS_LOG_ERR(
                "Syncer rollback failed: %s",
                sqlite3_errmsg(db)
            );

            result = ERR_DB_IO;
        }
    }

    return result;
}

int syncer_recover_inflight(sqlite3 *db)
{
    int rc;

    if (db == NULL) {
        return ERR_INVALID_ARG;
    }

    rc = sqlite3_exec(
        db,
        "UPDATE pending_ops "
        "SET sync_state='PENDING' "
        "WHERE sync_state='IN_FLIGHT';",
        NULL,
        NULL,
        NULL
    );

    if (rc != SQLITE_OK) {
        AEGIS_LOG_ERR(
            "Failed to recover IN_FLIGHT operations: %s",
            sqlite3_errmsg(db)
        );

        return ERR_DB_IO;
    }

    return AEGIS_OK;
}

int syncer_finish_operation(
    sqlite3 *db,
    const char *operation_id,
    aegis_op_status_t status,
    const char *conflict_note)
{
    sqlite3_stmt *stmt = NULL;
    const char *new_state = NULL;
    const char *note = "";
    int result = ERR_DB_IO;
    int rc;

    const char *sql =
        "UPDATE pending_ops "
        "SET sync_state=?, conflict_note=? "
        "WHERE operation_id=? "
        "AND sync_state='IN_FLIGHT';";

    if (db == NULL ||
        operation_id == NULL ||
        strlen(operation_id) != AEGIS_UUID_STR_LEN - 1) {
        return ERR_INVALID_ARG;
    }

    switch (status) {
        case OP_STATUS_COMMITTED:
        case OP_STATUS_DEDUP:
            new_state = "SYNCED";
            break;

        case OP_STATUS_CONFLICT:
            if (conflict_note == NULL ||
                conflict_note[0] == '\0') {
                return ERR_INVALID_ARG;
            }

            new_state = "CONFLICT";
            note = conflict_note;
            break;

        default:
            return ERR_INVALID_ARG;
    }

    rc = sqlite3_prepare_v2(
        db, sql, -1, &stmt, NULL
    );

    if (rc != SQLITE_OK) {
        goto cleanup;
    }

    if (sqlite3_bind_text(
            stmt, 1, new_state, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_text(
            stmt, 2, note, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_text(
            stmt, 3, operation_id, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK) {
        goto cleanup;
    }

    rc = sqlite3_step(stmt);

    if (rc != SQLITE_DONE) {
        goto cleanup;
    }

    if (sqlite3_changes(db) != 1) {
        result = ERR_NOT_FOUND;
        goto cleanup;
    }

    result = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        if (sqlite3_finalize(stmt) != SQLITE_OK) {
            result = ERR_DB_IO;
        }
    }

    return result;
}

unsigned int syncer_backoff_seconds(
    unsigned int retry_count)
{
    const unsigned int max_delay = 30u;

    if (retry_count >= 5u) {
        return max_delay;
    }

    return 1u << retry_count;
}


int syncer_get_inflight(
    sqlite3 *db,
    rpc_upload_start_t *upload_out,
    char pending_path_out[512])
{
    sqlite3_stmt *stmt = NULL;
    rpc_upload_start_t upload = {0};
    char pending_path[512] = {0};

    int result = ERR_DB_IO;
    int rc;

    const char *sql =
        "SELECT operation_id, file_name, "
        "base_version, pending_path, "
        "sha256, size_bytes "
        "FROM pending_ops "
        "WHERE sync_state='IN_FLIGHT' "
        "ORDER BY created_at ASC, rowid ASC "
        "LIMIT 1;";

    if (db == NULL ||
        upload_out == NULL ||
        pending_path_out == NULL) {
        return ERR_INVALID_ARG;
    }

    memset(upload_out, 0, sizeof(*upload_out));
    pending_path_out[0] = '\0';

    rc = sqlite3_prepare_v2(
        db, sql, -1, &stmt, NULL
    );

    if (rc != SQLITE_OK) {
        goto cleanup;
    }

    rc = sqlite3_step(stmt);

    if (rc == SQLITE_DONE) {
        result = ERR_NOT_FOUND;
        goto cleanup;
    }

    if (rc != SQLITE_ROW) {
        goto cleanup;
    }

    if (syncer_copy_column(
            stmt, 0,
            upload.operation_id,
            sizeof(upload.operation_id)
        ) != AEGIS_OK ||
        syncer_copy_column(
            stmt, 1,
            upload.name,
            sizeof(upload.name)
        ) != AEGIS_OK ||
        syncer_copy_column(
            stmt, 3,
            pending_path,
            sizeof(pending_path)
        ) != AEGIS_OK ||
        syncer_copy_column(
            stmt, 4,
            upload.expected_sha256,
            sizeof(upload.expected_sha256)
        ) != AEGIS_OK) {
        goto cleanup;
    }

    upload.base_version =
        sqlite3_column_int64(stmt, 2);

    upload.total_size =
        sqlite3_column_int64(stmt, 5);

    if (upload.base_version < 0 ||
        upload.total_size < 0 ||
        upload.total_size > AEGIS_MAX_FILE_SIZE ||
        strlen(upload.operation_id) !=
            AEGIS_UUID_STR_LEN - 1 ||
        strlen(upload.expected_sha256) !=
            AEGIS_SHA256_HEX - 1 ||
        aegis_validate_logical_name(upload.name)
            != AEGIS_OK) {
        goto cleanup;
    }

    result = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        if (sqlite3_finalize(stmt) != SQLITE_OK) {
            result = ERR_DB_IO;
        }
    }

    if (result == AEGIS_OK) {
        *upload_out = upload;

        memcpy(
            pending_path_out,
            pending_path,
            sizeof(pending_path)
        );
    }

    return result;
}

int syncer_send_upload(
    aegis_conn_t *conn,
    const rpc_upload_start_t *upload,
    const char *pending_path,
    uint64_t request_id)
{
    rpc_upload_start_t wire = {0};
    char actual_sha256[AEGIS_SHA256_HEX] = {0};
    int result;

    if (conn == NULL ||
        upload == NULL ||
        pending_path == NULL ||
        pending_path[0] == '\0' ||
        request_id == 0) {
        return ERR_INVALID_ARG;
    }

    if (strnlen(upload->operation_id,
                sizeof(upload->operation_id))
            != AEGIS_UUID_STR_LEN - 1 ||
        strnlen(upload->expected_sha256,
                sizeof(upload->expected_sha256))
            != AEGIS_SHA256_HEX - 1 ||
        strnlen(upload->name,
                sizeof(upload->name))
            >= sizeof(upload->name) ||
        strnlen(upload->client_id,
                sizeof(upload->client_id))
            >= sizeof(upload->client_id) ||
        upload->client_id[0] == '\0' ||
        upload->base_version < 0 ||
        upload->total_size < 0 ||
        upload->total_size > AEGIS_MAX_FILE_SIZE) {
        return ERR_INVALID_ARG;
    }

    result = aegis_validate_logical_name(
        upload->name
    );

    if (result != AEGIS_OK) {
        return result;
    }

    /* Verify staged data before starting the RPC. */
    result = sha256_file(
        pending_path,
        actual_sha256
    );

    if (result != AEGIS_OK) {
        return result;
    }

    if (strcmp(actual_sha256,
               upload->expected_sha256) != 0) {
        return ERR_SHA256_MISMATCH;
    }

    memcpy(wire.operation_id,
           upload->operation_id,
           strlen(upload->operation_id) + 1);

    memcpy(wire.client_id,
           upload->client_id,
           strlen(upload->client_id) + 1);

    memcpy(wire.name,
           upload->name,
           strlen(upload->name) + 1);

    memcpy(wire.expected_sha256,
           upload->expected_sha256,
           AEGIS_SHA256_HEX);

    wire.base_version = (int64_t)aegis_htonll(
        (uint64_t)upload->base_version
    );

    wire.total_size = (int64_t)aegis_htonll(
        (uint64_t)upload->total_size
    );

    result = net_send_frame(
        conn,
        OP_UPLOAD_START,
        request_id,
        AEGIS_OK,
        &wire,
        (uint32_t)sizeof(wire)
    );

    if (result != AEGIS_OK) {
        return result;
    }

    result = net_send_file_stream(
        conn,
        pending_path,
        actual_sha256
    );

    if (result != AEGIS_OK) {
        return result;
    }

    if (strcmp(actual_sha256,
               upload->expected_sha256) != 0) {
        return ERR_SHA256_MISMATCH;
    }

    return AEGIS_OK;
}

static int syncer_decode_file_meta(
    aegis_file_meta_t *meta)
{
    uint64_t version;
    uint64_t size_bytes;
    uint64_t updated_at;

    version = aegis_ntohll(
        (uint64_t)meta->version
    );

    size_bytes = aegis_ntohll(
        (uint64_t)meta->size_bytes
    );

    updated_at = aegis_ntohll(
        (uint64_t)meta->updated_unix_ms
    );

    if (version > INT64_MAX ||
        size_bytes > AEGIS_MAX_FILE_SIZE ||
        updated_at > INT64_MAX) {
        return ERR_INVALID_ARG;
    }

    if (memchr(meta->file_id, '\0',
               sizeof(meta->file_id)) == NULL ||
        memchr(meta->name, '\0',
               sizeof(meta->name)) == NULL ||
        memchr(meta->sha256, '\0',
               sizeof(meta->sha256)) == NULL ||
        meta->replica_count > 4) {
        return ERR_INVALID_ARG;
    }

    for (size_t i = 0; i < meta->replica_count; i++) {
        if (memchr(meta->replica_nodes[i], '\0',
                   sizeof(meta->replica_nodes[i])) == NULL) {
            return ERR_INVALID_ARG;
        }
    }

    meta->version = (int64_t)version;
    meta->size_bytes = (int64_t)size_bytes;
    meta->updated_unix_ms = (int64_t)updated_at;

    return AEGIS_OK;
}

int syncer_recv_upload_result(
    aegis_conn_t *conn,
    uint64_t request_id,
    rpc_upload_result_t *result_out)
{
    aegis_proto_hdr_t hdr = {0};
    rpc_upload_result_t response = {0};
    void *payload = NULL;
    int result;

    if (conn == NULL ||
        result_out == NULL ||
        request_id == 0) {
        return ERR_INVALID_ARG;
    }

    memset(result_out, 0, sizeof(*result_out));

    result = net_recv_frame(
        conn,
        &hdr,
        &payload,
        (uint32_t)sizeof(response)
    );

    if (result != AEGIS_OK) {
        goto cleanup;
    }

    if (hdr.msg_type != OP_UPLOAD_RESULT ||
        hdr.request_id != request_id) {
        result = ERR_INVALID_ARG;
        goto cleanup;
    }

    if (hdr.status_code != AEGIS_OK) {
        result = hdr.status_code;
        goto cleanup;
    }

    if (payload == NULL ||
        hdr.payload_len != sizeof(response)) {
        result = ERR_INVALID_ARG;
        goto cleanup;
    }

    memcpy(&response, payload, sizeof(response));

    if (memchr(response.message, '\0',
               sizeof(response.message)) == NULL) {
        result = ERR_INVALID_ARG;
        goto cleanup;
    }

    switch (response.status) {
        case OP_STATUS_COMMITTED:
        case OP_STATUS_DEDUP:
            result = syncer_decode_file_meta(
                &response.committed_file
            );
            if (result == AEGIS_OK &&
                response.status == OP_STATUS_DEDUP &&
                response.conflict_file.file_id[0] != '\0') {
                result = syncer_decode_file_meta(&response.conflict_file);
            }
            break;

        case OP_STATUS_CONFLICT:
            result = syncer_decode_file_meta(
                &response.committed_file
            );

            if (result == AEGIS_OK) {
                result = syncer_decode_file_meta(
                    &response.conflict_file
                );
            }
            break;

        case OP_STATUS_ERROR:
            result = AEGIS_OK;
            break;

        default:
            result = ERR_INVALID_ARG;
            break;
    }

    if (result != AEGIS_OK) {
        goto cleanup;
    }

    *result_out = response;

cleanup:
    free(payload);

    return result;
}

int syncer_send_auth(
    aegis_conn_t *conn,
    const char *token,
    const char *client_id,
    uint64_t request_id)
{
    rpc_auth_handshake_t auth = {0};

    if (conn == NULL ||
        token == NULL ||
        client_id == NULL ||
        client_id[0] == '\0') {
        return ERR_INVALID_ARG;
    }

    if (strlen(token) >= sizeof(auth.token) ||
        strlen(client_id) >= sizeof(auth.client_id)) {
        return ERR_INVALID_ARG;
    }

    /* Local deployments may run without authentication. */
    if (token[0] == '\0') {
        return AEGIS_OK;
    }

    memcpy(auth.token, token, strlen(token) + 1);

    memcpy(auth.client_id,
           client_id,
           strlen(client_id) + 1);

    return net_send_frame(
        conn,
        OP_AUTH_HANDSHAKE,
        request_id,
        AEGIS_OK,
        &auth,
        (uint32_t)sizeof(auth)
    );
}
static int syncer_refresh_cache(client_ctx_t *ctx, const char *name)
{
    char path[AEGIS_CLIENT_MAX_PATH_BUF];
    int length = snprintf(path, sizeof(path), "%s/sync-XXXXXX", ctx->tmp_dir);
    if (length < 0 || (size_t)length >= sizeof(path)) {
        return ERR_INVALID_ARG;
    }

    int fd = mkstemp(path);
    if (fd < 0) {
        return ERR_DISK_IO;
    }

    bool stale = false;
    int rc = close(fd) == 0
        ? cache_read_file(ctx, name, path, true, NULL, &stale)
        : ERR_DISK_IO;
    if (unlink(path) != 0 && errno != ENOENT) {
        AEGIS_LOG_WARN("Cannot remove temporary sync download: %s", path);
    }
    return rc == AEGIS_OK && stale ? ERR_UNAVAILABLE_OFFLINE : rc;
}

/* Rebase any queued follow-up offline edits on old_name@old_base_version so
 * chained offline edits (or edits following a conflict sibling creation) do not
 * re-trigger spurious self-conflicts on the next sync pass.
 */
static int syncer_rebase_followups(sqlite3 *db, const char *old_name, int64_t old_base_version,
                                   const char *new_name, int64_t new_version) {
    static const char *SQL =
        "UPDATE pending_ops "
        "SET file_name = ?3, base_version = ?4, op_type = 'UPDATE' "
        "WHERE file_name = ?1 AND base_version = ?2 AND sync_state = 'PENDING';";
    sqlite3_stmt *stmt = NULL;
    int rc;

    if (db == NULL || old_name == NULL || new_name == NULL ||
        old_name[0] == '\0' || new_name[0] == '\0' ||
        old_base_version < 0 || new_version <= 0) {
        return ERR_INVALID_ARG;
    }

    rc = sqlite3_prepare_v2(db, SQL, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        AEGIS_LOG_ERR("Failed to prepare rebase statement: %s", sqlite3_errmsg(db));
        return ERR_DB_IO;
    }

    if (sqlite3_bind_text(stmt, 1, old_name, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, old_base_version) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 3, new_name, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 4, new_version) != SQLITE_OK) {
        sqlite3_finalize(stmt);
        return ERR_DB_IO;
    }

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        AEGIS_LOG_ERR("Failed to rebase follow-up pending ops: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return ERR_DB_IO;
    }

    int changed = sqlite3_changes(db);
    if (sqlite3_finalize(stmt) != SQLITE_OK) {
        return ERR_DB_IO;
    }

    if (changed > 0) {
        AEGIS_LOG_INFO("Rebased %d queued follow-up op(s): %s@v%lld -> %s@v%lld",
                       changed, old_name, (long long)old_base_version,
                       new_name, (long long)new_version);
    }
    return AEGIS_OK;
}

int syncer_run_once(client_ctx_t *ctx)
{
    rpc_upload_start_t upload = {0};
    rpc_upload_result_t response = {0};
    aegis_conn_t conn = {0};
    char path[AEGIS_CLIENT_MAX_PATH_BUF];
    char lock_path[AEGIS_CLIENT_MAX_PATH_BUF];
    int lock_fd = -1;
    int rc;

    if (ctx == NULL || ctx->db == NULL) {
        return ERR_INVALID_ARG;
    }
    if (!state_is_online(ctx)) {
        return ERR_UNAVAILABLE_OFFLINE;
    }

    int length = snprintf(lock_path, sizeof(lock_path), "%s/sync.lock", ctx->data_dir);
    if (length < 0 || (size_t)length >= sizeof(lock_path)) {
        return ERR_INVALID_ARG;
    }
    lock_fd = open(lock_path, O_CREAT | O_CLOEXEC | O_RDWR, 0600);
    if (lock_fd < 0) {
        return ERR_DISK_IO;
    }

    /* CLI commands and the daemon share local.db across processes. A crash
       releases the lock so the next worker can replay the same operation ID. */
    do {
        rc = flock(lock_fd, LOCK_EX);
    } while (rc < 0 && errno == EINTR);
    if (rc != 0) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }

    if (pthread_mutex_lock(&ctx->db_mutex) != 0) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    rc = syncer_recover_inflight(ctx->db);
    if (rc == AEGIS_OK) {
        rc = syncer_claim_next(ctx->db, &upload, path);
    }
    if (pthread_mutex_unlock(&ctx->db_mutex) != 0) {
        rc = ERR_DB_IO;
    }
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    length = snprintf(upload.client_id, sizeof(upload.client_id), "%s", ctx->client_id);
    if (length <= 0 || (size_t)length >= sizeof(upload.client_id)) {
        rc = ERR_INVALID_ARG;
        goto cleanup;
    }

    rc = state_connect_and_auth(ctx, AEGIS_CLIENT_PING_TIMEOUT_MS, &conn);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    uint64_t request_id = state_next_req_id(ctx);
    AEGIS_LOG_INFO("RPC TX [client=%s req=%llu] OP_UPLOAD_START file='%s' base_ver=%lld bytes=%lld",
                   ctx->client_id, (unsigned long long)request_id,
                   upload.name, (long long)upload.base_version, (long long)upload.total_size);
    rc = syncer_send_upload(&conn, &upload, path, request_id);
    if (rc == AEGIS_OK) {
        rc = syncer_recv_upload_result(&conn, request_id, &response);
    }
    net_conn_close(&conn);
    if (rc != AEGIS_OK) {
        /* ERR_NOT_FOUND from an RPC is distinct from an empty queue. */
        if (rc == ERR_NOT_FOUND) {
            rc = ERR_NET_TIMEOUT;
        }
        goto cleanup;
    }
    if (response.status == OP_STATUS_ERROR) {
        AEGIS_LOG_WARN("Coordinator rejected queued upload: %s", response.message);
        rc = ERR_REPLICA_FAILED;
        goto cleanup;
    }

    bool conflict = response.status == OP_STATUS_CONFLICT ||
        (response.status == OP_STATUS_DEDUP && response.conflict_file.file_id[0] != '\0');
    const aegis_file_meta_t *meta = conflict
        ? &response.conflict_file : &response.committed_file;
    AEGIS_LOG_INFO("RPC RX [client=%s req=%llu] OP_UPLOAD_RESULT status=%s file='%s' v%lld",
                   ctx->client_id, (unsigned long long)request_id,
                   conflict ? "CONFLICT" :
                   (response.status == OP_STATUS_DEDUP ? "DEDUP" : "COMMITTED"),
                   meta->name, (long long)meta->version);
    if (strcmp(upload.expected_sha256, meta->sha256) == 0) {
        rc = cache_put_local(ctx, meta, path);
    } else {
        /* A dedup response can describe a version newer than the staged bytes. */
        rc = syncer_refresh_cache(ctx, meta->name);
    }
    if (rc == AEGIS_OK && conflict) {
        rc = syncer_refresh_cache(ctx, upload.name);
    }
    if (rc != AEGIS_OK) {
        if (rc == ERR_NOT_FOUND) {
            rc = ERR_NET_TIMEOUT;
        }
        goto cleanup;
    }

    if (pthread_mutex_lock(&ctx->db_mutex) != 0) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    rc = syncer_finish_operation(ctx->db, upload.operation_id,
                                 conflict ? OP_STATUS_CONFLICT : response.status,
                                 conflict ? meta->name : NULL);
    if (rc == AEGIS_OK) {
        rc = syncer_rebase_followups(ctx->db, upload.name, upload.base_version,
                                     meta->name, meta->version);
    }
    if (pthread_mutex_unlock(&ctx->db_mutex) != 0 || rc == ERR_NOT_FOUND) {
        rc = ERR_DB_IO;
    }
    if (rc == AEGIS_OK && unlink(path) != 0 && errno != ENOENT) {
        AEGIS_LOG_WARN("Cannot remove acknowledged pending file: %s", path);
    }

cleanup:
    if (lock_fd >= 0 && close(lock_fd) != 0 && rc == AEGIS_OK) {
        rc = ERR_DISK_IO;
    }
    return rc;
}

void *syncer_thread(void *client_ctx)
{
    client_ctx_t *ctx = client_ctx;
    unsigned int retry_count = 0;

    if (ctx == NULL) {
        return NULL;
    }

    for (;;) {
        if (pthread_mutex_lock(&ctx->state_mutex) != 0) {
            break;
        }
        int rc = 0;
        while (ctx->running && !ctx->is_online && rc == 0) {
            rc = pthread_cond_wait(&ctx->sync_cond, &ctx->state_mutex);
        }
        bool running = ctx->running != 0;
        if (pthread_mutex_unlock(&ctx->state_mutex) != 0 || !running || rc != 0) {
            break;
        }

        rc = syncer_run_once(ctx);
        if (rc == AEGIS_OK) {
            retry_count = 0;
            continue;
        }

        unsigned int delay = AEGIS_CLIENT_PING_INTERVAL_S;
        if (rc == ERR_NOT_FOUND || rc == ERR_UNAVAILABLE_OFFLINE) {
            retry_count = 0;
        } else {
            delay = syncer_backoff_seconds(retry_count);
            if (retry_count < 5u) {
                ++retry_count;
            }
            AEGIS_LOG_WARN("Queued upload will retry (error %d, delay %us)", rc, delay);
        }

        struct timespec deadline = {0};
        if (clock_gettime(CLOCK_REALTIME, &deadline) != 0 ||
            pthread_mutex_lock(&ctx->state_mutex) != 0) {
            break;
        }
        deadline.tv_sec += delay;
        rc = 0;
        while (ctx->running && ctx->is_online && rc == 0) {
            rc = pthread_cond_timedwait(&ctx->sync_cond, &ctx->state_mutex, &deadline);
            if (rc == 0 && retry_count == 0) {
                break;
            }
        }
        if (pthread_mutex_unlock(&ctx->state_mutex) != 0 ||
            (rc != 0 && rc != ETIMEDOUT)) {
            break;
        }
    }
    return NULL;
}
