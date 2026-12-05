#include "aegis_client_internal.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>

int queue_init_db(sqlite3 *db)
{
    const char *schema =
        "CREATE TABLE IF NOT EXISTS pending_ops ("
        "operation_id TEXT PRIMARY KEY,"
        "op_type TEXT NOT NULL,"
        "file_name TEXT NOT NULL,"
        "base_version INTEGER NOT NULL,"
        "pending_path TEXT NOT NULL,"
        "sha256 TEXT NOT NULL,"
        "size_bytes INTEGER NOT NULL,"
        "sync_state TEXT NOT NULL,"
        "conflict_note TEXT NOT NULL DEFAULT '',"
        "created_at INTEGER NOT NULL"
        ");";

    char *error_message = NULL;
    int rc;

    if (db == NULL) {
        return ERR_INVALID_ARG;
    }

    rc = sqlite3_exec(
        db,
        "PRAGMA journal_mode=WAL;"
        "PRAGMA synchronous=NORMAL;"
        "PRAGMA busy_timeout=5000;",
        NULL,
        NULL,
        &error_message
    );

    if (rc != SQLITE_OK) {
        fprintf(stderr, "Queue DB configuration failed: %s\n",
                error_message != NULL
                    ? error_message
                    : sqlite3_errmsg(db));

        sqlite3_free(error_message);
        return ERR_DB_IO;
    }

    rc = sqlite3_exec(
        db,
        schema,
        NULL,
        NULL,
        &error_message
    );

    if (rc != SQLITE_OK) {
        fprintf(stderr, "Queue schema creation failed: %s\n",
                error_message != NULL
                    ? error_message
                    : sqlite3_errmsg(db));

        sqlite3_free(error_message);
        return ERR_DB_IO;
    }

    return AEGIS_OK;
}

int queue_copy_file(const char *src_path,
                    const char *dest_path,
                    int64_t *size_out)
{
    int src_fd = -1;
    int dest_fd = -1;
    int result = ERR_DISK_IO;

    bool dest_created = false;

    unsigned char buffer[AEGIS_CHUNK_SLICE];

    int64_t total_size = 0;
    struct stat file_stat;

    if (src_path == NULL ||
        dest_path == NULL ||
        size_out == NULL) {
        return ERR_INVALID_ARG;
    }

    *size_out = 0;

    src_fd = open(src_path, O_RDONLY | O_NONBLOCK);

    if (src_fd < 0) {
        goto cleanup;
    }

    if (fstat(src_fd, &file_stat) != 0) {
        goto cleanup;
    }

    if (!S_ISREG(file_stat.st_mode) ||
        file_stat.st_size < 0 ||
        file_stat.st_size > AEGIS_MAX_FILE_SIZE) {
        result = ERR_INVALID_ARG;
        goto cleanup;
    }

    dest_fd = open(
        dest_path,
        O_WRONLY | O_CREAT | O_EXCL,
        0600
    );

    if (dest_fd < 0) {
        goto cleanup;
    }

    dest_created = true;

    for (;;) {
        ssize_t bytes_read;

        bytes_read = read(
            src_fd,
            buffer,
            sizeof(buffer)
        );

        if (bytes_read < 0) {
            if (errno == EINTR) {
                continue;
            }

            goto cleanup;
        }

        if (bytes_read == 0) {
            break;
        }

        if (total_size + bytes_read >
            AEGIS_MAX_FILE_SIZE) {
            result = ERR_INVALID_ARG;
            goto cleanup;
        }

        ssize_t offset = 0;

        while (offset < bytes_read) {
            ssize_t bytes_written;

            bytes_written = write(
                dest_fd,
                buffer + offset,
                (size_t)(bytes_read - offset)
            );

            if (bytes_written < 0 &&
                errno == EINTR) {
                continue;
            }

            if (bytes_written <= 0) {
                goto cleanup;
            }

            offset += bytes_written;
        }

        total_size += bytes_read;
    }

    /* Persist file contents before publishing the queue entry. */
    if (fsync(dest_fd) != 0) {
        goto cleanup;
    }

    result = AEGIS_OK;

cleanup:
    if (src_fd >= 0 && close(src_fd) != 0) {
        result = ERR_DISK_IO;
    }

    if (dest_fd >= 0 && close(dest_fd) != 0) {
        result = ERR_DISK_IO;
    }

    if (result != AEGIS_OK && dest_created) {
        if (unlink(dest_path) != 0) {
            AEGIS_LOG_ERR(
                "Cannot remove incomplete file: %s",
                dest_path
            );
        }
    }

    if (result == AEGIS_OK) {
        *size_out = total_size;
    }

    return result;
}

int queue_stage_file(
    const char *pending_dir,
    const char *local_src,
    char op_id_out[AEGIS_UUID_STR_LEN],
    char path_out[512],
    char sha256_out[AEGIS_SHA256_HEX],
    int64_t *size_out)
{
    char operation_id[AEGIS_UUID_STR_LEN] = {0};
    char sha256[AEGIS_SHA256_HEX] = {0};
    char temp_path[512] = {0};
    char final_path[512] = {0};

    int64_t size_bytes = 0;
    int dir_fd = -1;
    int result;
    int written;

    bool temp_created = false;
    bool final_created = false;

    if (pending_dir == NULL ||
        local_src == NULL ||
        op_id_out == NULL ||
        path_out == NULL ||
        sha256_out == NULL ||
        size_out == NULL) {
        return ERR_INVALID_ARG;
    }

    op_id_out[0] = '\0';
    path_out[0] = '\0';
    sha256_out[0] = '\0';
    *size_out = 0;

    result = aegis_gen_uuid(operation_id);

    if (result != AEGIS_OK) {
        return result;
    }

    written = snprintf(
        final_path, sizeof(final_path),
        "%s/%s", pending_dir, operation_id
    );

    if (written < 0 ||
        (size_t)written >= sizeof(final_path)) {
        return ERR_INVALID_ARG;
    }

    written = snprintf(
        temp_path, sizeof(temp_path),
        "%s/%s.tmp", pending_dir, operation_id
    );

    if (written < 0 ||
        (size_t)written >= sizeof(temp_path)) {
        return ERR_INVALID_ARG;
    }

    dir_fd = open(
        pending_dir,
        O_RDONLY | O_DIRECTORY
    );

    if (dir_fd < 0) {
        return ERR_DISK_IO;
    }

    result = queue_copy_file(
        local_src,
        temp_path,
        &size_bytes
    );

    if (result != AEGIS_OK) {
        goto cleanup;
    }

    temp_created = true;

    result = sha256_file(temp_path, sha256);

    if (result != AEGIS_OK) {
        goto cleanup;
    }

    /*
     * Publish the completed file atomically without
     * overwriting any existing operation.
     */
    if (link(temp_path, final_path) != 0) {
        result = ERR_DISK_IO;
        goto cleanup;
    }

    final_created = true;

    if (unlink(temp_path) != 0) {
        result = ERR_DISK_IO;
        goto cleanup;
    }

    temp_created = false;

    /*
     * Persist the directory entry before allowing
     * the operation to be recorded in SQLite.
     */
    if (fsync(dir_fd) != 0) {
        result = ERR_DISK_IO;
        goto cleanup;
    }

    result = AEGIS_OK;

cleanup:
    if (result != AEGIS_OK) {
        if (temp_created &&
            unlink(temp_path) != 0) {
            AEGIS_LOG_ERR(
                "Cannot remove temporary file: %s",
                temp_path
            );
        }

        if (final_created &&
            unlink(final_path) != 0) {
            AEGIS_LOG_ERR(
                "Cannot remove unpublished file: %s",
                final_path
            );
        }
    }

    if (close(dir_fd) != 0) {
        AEGIS_LOG_ERR(
            "Cannot close pending directory: %s",
            pending_dir
        );

        if (result == AEGIS_OK) {
            result = ERR_DISK_IO;
        }
    }

    if (result == AEGIS_OK) {
        memcpy(
            op_id_out, operation_id,
            sizeof(operation_id)
        );

        memcpy(
            path_out, final_path,
            strlen(final_path) + 1
        );

        memcpy(
            sha256_out, sha256,
            sizeof(sha256)
        );

        *size_out = size_bytes;
    }

    return result;
}

static int queue_enqueue_local_impl(
    sqlite3 *db,
    const char *pending_dir,
    const char *local_src,
    const char *dfs_name,
    int64_t base_version,
    char op_id_out[AEGIS_UUID_STR_LEN],
    pthread_mutex_t *db_mutex)
{
    sqlite3_stmt *stmt = NULL;

    char operation_id[AEGIS_UUID_STR_LEN] = {0};
    char pending_path[512] = {0};
    char sha256[AEGIS_SHA256_HEX] = {0};

    int64_t size_bytes = 0;

    bool transaction_started = false;
    bool staged = false;
    bool insert_attempted = false;
    bool db_locked = false;

    int result;
    int rc;

    const char *sql =
        "INSERT INTO pending_ops ("
        "operation_id, op_type, file_name, "
        "base_version, pending_path, sha256, "
        "size_bytes, sync_state, conflict_note, "
        "created_at"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, "
        "'PENDING', '', ?);";

    if (db == NULL ||
        pending_dir == NULL ||
        local_src == NULL ||
        dfs_name == NULL ||
        op_id_out == NULL ||
        base_version < 0) {
        return ERR_INVALID_ARG;
    }

    op_id_out[0] = '\0';

    result = aegis_validate_logical_name(dfs_name);

    if (result != AEGIS_OK) {
        return result;
    }

    time_t now = time(NULL);

    if (now == (time_t)-1) {
        return ERR_DISK_IO;
    }

    result = queue_stage_file(
        pending_dir,
        local_src,
        operation_id,
        pending_path,
        sha256,
        &size_bytes
    );

    if (result != AEGIS_OK) {
        return result;
    }

    staged = true;
    result = ERR_DB_IO;

    /* Keep file staging and SHA-256 outside the database mutex. */
    if (db_mutex != NULL) {
        if (pthread_mutex_lock(db_mutex) != 0) {
            result = ERR_DB_IO;
            goto cleanup;
        }

        db_locked = true;
    }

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

    if (sqlite3_bind_text(
            stmt, 1, operation_id,
            -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_text(
            stmt, 2,
            base_version == 0 ? "UPLOAD" : "UPDATE",
            -1, SQLITE_STATIC
        ) != SQLITE_OK ||
        sqlite3_bind_text(
            stmt, 3, dfs_name,
            -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_int64(
            stmt, 4, base_version
        ) != SQLITE_OK ||
        sqlite3_bind_text(
            stmt, 5, pending_path,
            -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_text(
            stmt, 6, sha256,
            -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_int64(
            stmt, 7, size_bytes
        ) != SQLITE_OK ||
        sqlite3_bind_int64(
            stmt, 8, (sqlite3_int64)now
        ) != SQLITE_OK) {
        goto cleanup;
    }

    insert_attempted = true;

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

    memcpy(
        op_id_out,
        operation_id,
        sizeof(operation_id)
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
                "Queue transaction rollback failed: %s",
                sqlite3_errmsg(db)
            );
        }
    }

    if (db_locked) {
        if (pthread_mutex_unlock(db_mutex) != 0) {
            AEGIS_LOG_ERR(
                "Cannot unlock client database mutex"
            );
            result = ERR_DB_IO;
        }
    }

    /*
     * Preserve staged data if the database outcome
     * might be uncertain after an attempted insert.
     */
    if (result != AEGIS_OK &&
        staged && !insert_attempted) {
        if (unlink(pending_path) != 0) {
            AEGIS_LOG_ERR(
                "Cannot remove unqueued file: %s",
                pending_path
            );
        }
    }

    return result;
}

/* Legacy API for existing unit tests. */
int queue_enqueue_local(
    sqlite3 *db,
    const char *pending_dir,
    const char *local_src,
    const char *dfs_name,
    int64_t base_version,
    char op_id_out[AEGIS_UUID_STR_LEN])
{
    return queue_enqueue_local_impl(
        db,
        pending_dir,
        local_src,
        dfs_name,
        base_version,
        op_id_out,
        NULL
    );
}

/* Person 5 API defined in aegis_client_internal.h. */
int queue_enqueue_upload(
    client_ctx_t *ctx,
    const char *local_src,
    const char *dfs_name,
    int64_t base_version,
    char op_id_out[AEGIS_UUID_STR_LEN])
{
    if (ctx == NULL ||
        ctx->db == NULL ||
        ctx->pending_dir[0] == '\0') {
        return ERR_INVALID_ARG;
    }

    return queue_enqueue_local_impl(
        ctx->db,
        ctx->pending_dir,
        local_src,
        dfs_name,
        base_version,
        op_id_out,
        &ctx->db_mutex
    );
}

static int queue_latest_local_path_impl(
    sqlite3 *db,
    const char *dfs_name,
    char path_out[512],
    pthread_mutex_t *db_mutex)
{
    sqlite3_stmt *stmt = NULL;
    int result = ERR_DB_IO;
    int rc;
    bool db_locked = false;

    const char *sql =
        "SELECT pending_path FROM pending_ops "
        "WHERE file_name=? "
        "AND sync_state IN ('PENDING', 'IN_FLIGHT') "
        "ORDER BY created_at DESC, rowid DESC "
        "LIMIT 1;";

    if (db == NULL ||
        dfs_name == NULL ||
        path_out == NULL) {
        return ERR_INVALID_ARG;
    }

    path_out[0] = '\0';

    result = aegis_validate_logical_name(dfs_name);

    if (result != AEGIS_OK) {
        return result;
    }

    result = ERR_DB_IO;
    if (db_mutex != NULL) {
        if (pthread_mutex_lock(db_mutex) != 0) {
            result = ERR_DB_IO;
            goto cleanup;
        }

        db_locked = true;
    }

    rc = sqlite3_prepare_v2(
        db, sql, -1, &stmt, NULL
    );

    if (rc != SQLITE_OK) {
        goto cleanup;
    }

    rc = sqlite3_bind_text(
        stmt, 1, dfs_name,
        -1, SQLITE_TRANSIENT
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

    const unsigned char *path =
        sqlite3_column_text(stmt, 0);

    if (path == NULL) {
        goto cleanup;
    }

    int path_length = sqlite3_column_bytes(stmt, 0);

    if (path_length <= 0 ||
        path_length >= 512 ||
        memchr(path, '\0', (size_t)path_length) != NULL) {
        goto cleanup;
    }

    memcpy(path_out, path, (size_t)path_length);
    path_out[path_length] = '\0';

    result = AEGIS_OK;

cleanup:
    if (stmt != NULL) {
        if (sqlite3_finalize(stmt) != SQLITE_OK) {
            result = ERR_DB_IO;
        }
    }
    if (db_locked) {
        if (pthread_mutex_unlock(db_mutex) != 0) {
            AEGIS_LOG_ERR(
                "Cannot unlock client database mutex"
            );
            result = ERR_DB_IO;
        }
    }

    if (result != AEGIS_OK) {
        path_out[0] = '\0';
    }

    return result;
}

/* Legacy API for existing unit tests. */
int queue_latest_local_path(
    sqlite3 *db,
    const char *dfs_name,
    char path_out[512])
{
    return queue_latest_local_path_impl(
        db,
        dfs_name,
        path_out,
        NULL
    );
}

/* Person 5 API defined in aegis_client_internal.h. */
int queue_latest_pending_path(
    client_ctx_t *ctx,
    const char *dfs_name,
    char path_out[AEGIS_CLIENT_MAX_PATH_BUF])
{
    if (ctx == NULL || ctx->db == NULL) {
        return ERR_INVALID_ARG;
    }

    return queue_latest_local_path_impl(
        ctx->db,
        dfs_name,
        path_out,
        &ctx->db_mutex
    );
}
