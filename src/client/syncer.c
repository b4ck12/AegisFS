
#include "aegis_common.h"

#include <sqlite3.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>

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