#include "aegis_common.h"
#include <sys/socket.h>
#include <sqlite3.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/stat.h>

typedef enum {
    CLI_HELP = 0,
    CLI_UPLOAD,
    CLI_DOWNLOAD,
    CLI_LS,
    CLI_STATUS,
    CLI_SYNC,
    CLI_DAEMON
} cli_command_t;

typedef struct {
    cli_command_t command;
    const char *local_path;
    const char *dfs_name;
    bool no_cache;
    uint16_t ui_port;
} cli_options_t;

int cli_parse_args(
    int argc,
    char *argv[],
    cli_options_t *options_out);

int syncer_send_upload(
    aegis_conn_t *conn,
    const rpc_upload_start_t *upload,
    const char *pending_path,
    uint64_t request_id);

int syncer_recv_upload_result(
    aegis_conn_t *conn,
    uint64_t request_id,
    rpc_upload_result_t *result_out);

int queue_init_db(sqlite3 *db);
int queue_copy_file(const char *src_path,
                    const char *dest_path,
                    int64_t *size_out);

int queue_stage_file(
    const char *pending_dir,
    const char *local_src,
    char op_id_out[AEGIS_UUID_STR_LEN],
    char path_out[512],
    char sha256_out[AEGIS_SHA256_HEX],
    int64_t *size_out);

int queue_enqueue_local(
    sqlite3 *db,
    const char *pending_dir,
    const char *local_src,
    const char *dfs_name,
    int64_t base_version,
    char op_id_out[AEGIS_UUID_STR_LEN]);

int queue_latest_local_path(
    sqlite3 *db,
    const char *dfs_name,
    char path_out[512]);

static void test_queue_init_db(void)
{
    sqlite3 *db = NULL;
    sqlite3_stmt *stmt = NULL;

    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);

    assert(queue_init_db(db) == AEGIS_OK);
    assert(queue_init_db(db) == AEGIS_OK);

    assert(sqlite3_prepare_v2(
        db,
        "SELECT name FROM sqlite_master "
        "WHERE type='table' AND name='pending_ops';",
        -1, &stmt, NULL
    ) == SQLITE_OK);

    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(sqlite3_finalize(stmt) == SQLITE_OK);
    assert(sqlite3_close(db) == SQLITE_OK);

    printf("[PASS] queue_init_db\n");
}

static void test_queue_invalid_db(void)
{
    assert(queue_init_db(NULL) == ERR_INVALID_ARG);

    printf("[PASS] queue_invalid_db\n");
}

static void test_queue_db_reopen(void)
{
    char db_path[] = "/tmp/aegis-sync-XXXXXX";
    sqlite3 *db = NULL;
    sqlite3_stmt *stmt = NULL;

    int fd = mkstemp(db_path);

    assert(fd >= 0);
    assert(close(fd) == 0);

    assert(sqlite3_open(db_path, &db) == SQLITE_OK);
    assert(queue_init_db(db) == AEGIS_OK);

    assert(sqlite3_prepare_v2(
        db,
        "INSERT INTO pending_ops VALUES "
        "(?, 'UPLOAD', 'report.txt', 0, "
        "'pending/test-op-001', 'test-hash', "
        "100, 'PENDING', '', 1);",
        -1, &stmt, NULL
    ) == SQLITE_OK);

    assert(sqlite3_bind_text(
        stmt, 1, "test-op-001", -1, SQLITE_STATIC
    ) == SQLITE_OK);

    assert(sqlite3_step(stmt) == SQLITE_DONE);
    assert(sqlite3_finalize(stmt) == SQLITE_OK);
    assert(sqlite3_close(db) == SQLITE_OK);

    db = NULL;
    stmt = NULL;

    assert(sqlite3_open(db_path, &db) == SQLITE_OK);
    assert(queue_init_db(db) == AEGIS_OK);

    assert(sqlite3_prepare_v2(
        db,
        "SELECT COUNT(*) FROM pending_ops "
        "WHERE operation_id=? "
        "AND sync_state='PENDING';",
        -1, &stmt, NULL
    ) == SQLITE_OK);

    assert(sqlite3_bind_text(
        stmt, 1, "test-op-001", -1, SQLITE_STATIC
    ) == SQLITE_OK);

    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(sqlite3_column_int(stmt, 0) == 1);

    assert(sqlite3_finalize(stmt) == SQLITE_OK);
    assert(sqlite3_close(db) == SQLITE_OK);
    assert(unlink(db_path) == 0);

    printf("[PASS] queue_db_reopen\n");
}


static void test_queue_copy_file(void)
{
    char src_path[] = "/tmp/aegis-src-XXXXXX";
    char dest_path[] = "/tmp/aegis-dst-XXXXXX";

    const char content[] = "AegisFS offline upload test";
    char buffer[sizeof(content)] = {0};

    int64_t copied_size = 0;

    int src_fd = mkstemp(src_path);
    assert(src_fd >= 0);

    assert(write(src_fd, content, sizeof(content))
           == (ssize_t)sizeof(content));

    assert(close(src_fd) == 0);

    int dest_fd = mkstemp(dest_path);
    assert(dest_fd >= 0);
    assert(close(dest_fd) == 0);
    assert(unlink(dest_path) == 0);

    assert(queue_copy_file(
        src_path,
        dest_path,
        &copied_size
    ) == AEGIS_OK);

    assert(copied_size == (int64_t)sizeof(content));

    FILE *file = fopen(dest_path, "rb");
    assert(file != NULL);

    assert(fread(buffer, 1, sizeof(buffer), file)
           == sizeof(content));

    assert(memcmp(content, buffer, sizeof(content)) == 0);
    assert(fgetc(file) == EOF);
    assert(fclose(file) == 0);

    assert(unlink(src_path) == 0);
    assert(unlink(dest_path) == 0);

    printf("[PASS] queue_copy_file\n");
}

static void test_queue_copy_no_overwrite(void)
{
    char src_path[] = "/tmp/aegis-src-XXXXXX";
    char dest_path[] = "/tmp/aegis-dst-XXXXXX";

    int64_t copied_size = 0;
    const char original[] = "Existing pending data";
    char buffer[sizeof(original)] = {0};

    int src_fd = mkstemp(src_path);
    assert(src_fd >= 0);
    assert(close(src_fd) == 0);

    int dest_fd = mkstemp(dest_path);
    assert(dest_fd >= 0);

    assert(write(dest_fd, original, sizeof(original))
           == (ssize_t)sizeof(original));

    assert(close(dest_fd) == 0);

    assert(queue_copy_file(
        src_path,
        dest_path,
        &copied_size
    ) == ERR_DISK_IO);

    FILE *file = fopen(dest_path, "rb");
    assert(file != NULL);

    assert(fread(buffer, 1, sizeof(buffer), file)
           == sizeof(original));

    assert(memcmp(original, buffer, sizeof(original)) == 0);
    assert(fgetc(file) == EOF);
    assert(fclose(file) == 0);

    assert(unlink(src_path) == 0);
    assert(unlink(dest_path) == 0);

    printf("[PASS] queue_copy_no_overwrite\n");
}

static void test_queue_copy_oversized(void)
{
    char src_path[] = "/tmp/aegis-large-XXXXXX";
    char dest_path[] = "/tmp/aegis-dst-XXXXXX";

    int64_t copied_size = 0;

    int src_fd = mkstemp(src_path);
    assert(src_fd >= 0);

    assert(ftruncate(
        src_fd,
        (off_t)AEGIS_MAX_FILE_SIZE + 1
    ) == 0);

    assert(close(src_fd) == 0);

    int dest_fd = mkstemp(dest_path);
    assert(dest_fd >= 0);
    assert(close(dest_fd) == 0);
    assert(unlink(dest_path) == 0);

    assert(queue_copy_file(
        src_path,
        dest_path,
        &copied_size
    ) == ERR_INVALID_ARG);

    assert(access(dest_path, F_OK) != 0);
    assert(unlink(src_path) == 0);

    printf("[PASS] queue_copy_oversized\n");
}


static void test_queue_stage_file(void)
{
    char pending_dir[] = "/tmp/aegis-pending-XXXXXX";
    char src_path[] = "/tmp/aegis-source-XXXXXX";

    char op_id[AEGIS_UUID_STR_LEN] = {0};
    char staged_path[512] = {0};
    char hash[AEGIS_SHA256_HEX] = {0};
    char expected_path[512] = {0};
    char temp_path[512] = {0};

    const char expected_hash[] =
        "ba7816bf8f01cfea414140de5dae2223"
        "b00361a396177a9cb410ff61f20015ad";

    int64_t size_bytes = 0;

    assert(mkdtemp(pending_dir) != NULL);

    int fd = mkstemp(src_path);
    assert(fd >= 0);
    assert(write(fd, "abc", 3) == 3);
    assert(close(fd) == 0);

    assert(queue_stage_file(
        pending_dir,
        src_path,
        op_id,
        staged_path,
        hash,
        &size_bytes
    ) == AEGIS_OK);

    assert(strlen(op_id) == 36);
    assert(strlen(hash) == 64);
    assert(strcmp(hash, expected_hash) == 0);
    assert(size_bytes == 3);

    int n = snprintf(
        expected_path,
        sizeof(expected_path),
        "%s/%s",
        pending_dir,
        op_id
    );

    assert(n > 0);
    assert((size_t)n < sizeof(expected_path));
    assert(strcmp(staged_path, expected_path) == 0);

    n = snprintf(
        temp_path,
        sizeof(temp_path),
        "%s/%s.tmp",
        pending_dir,
        op_id
    );

    assert(n > 0);
    assert((size_t)n < sizeof(temp_path));
    assert(access(temp_path, F_OK) != 0);

    /* The staged file must survive source removal. */
    assert(unlink(src_path) == 0);

    FILE *file = fopen(staged_path, "rb");
    assert(file != NULL);

    char buffer[3] = {0};

    assert(fread(buffer, 1, sizeof(buffer), file) == 3);
    assert(memcmp(buffer, "abc", 3) == 0);
    assert(fgetc(file) == EOF);
    assert(fclose(file) == 0);

    assert(unlink(staged_path) == 0);
    assert(rmdir(pending_dir) == 0);

    printf("[PASS] queue_stage_file\n");
}

static void test_queue_stage_unique_ids(void)
{
    char pending_dir[] = "/tmp/aegis-pending-XXXXXX";
    char src_path[] = "/tmp/aegis-source-XXXXXX";

    char op_id_1[AEGIS_UUID_STR_LEN] = {0};
    char op_id_2[AEGIS_UUID_STR_LEN] = {0};

    char path_1[512] = {0};
    char path_2[512] = {0};

    char hash_1[AEGIS_SHA256_HEX] = {0};
    char hash_2[AEGIS_SHA256_HEX] = {0};

    int64_t size_1 = 0;
    int64_t size_2 = 0;

    assert(mkdtemp(pending_dir) != NULL);

    int fd = mkstemp(src_path);
    assert(fd >= 0);
    assert(write(fd, "abc", 3) == 3);
    assert(close(fd) == 0);

    assert(queue_stage_file(
        pending_dir, src_path,
        op_id_1, path_1, hash_1, &size_1
    ) == AEGIS_OK);

    assert(queue_stage_file(
        pending_dir, src_path,
        op_id_2, path_2, hash_2, &size_2
    ) == AEGIS_OK);

    assert(strcmp(op_id_1, op_id_2) != 0);
    assert(strcmp(path_1, path_2) != 0);
    assert(strcmp(hash_1, hash_2) == 0);
    assert(size_1 == size_2);
    assert(size_1 == 3);

    assert(access(path_1, F_OK) == 0);
    assert(access(path_2, F_OK) == 0);

    assert(unlink(path_1) == 0);
    assert(unlink(path_2) == 0);
    assert(unlink(src_path) == 0);
    assert(rmdir(pending_dir) == 0);

    printf("[PASS] queue_stage_unique_ids\n");
}


static void test_queue_enqueue_reopen(void)
{
    char db_path[] = "/tmp/aegis-db-XXXXXX";
    char pending_dir[] = "/tmp/aegis-pending-XXXXXX";
    char src_path[] = "/tmp/aegis-source-XXXXXX";

    char op_id[AEGIS_UUID_STR_LEN] = {0};
    char staged_path[512] = {0};
    char buffer[3] = {0};

    sqlite3 *db = NULL;
    sqlite3_stmt *stmt = NULL;

    const char expected_hash[] =
        "ba7816bf8f01cfea414140de5dae2223"
        "b00361a396177a9cb410ff61f20015ad";

    assert(mkdtemp(pending_dir) != NULL);

    int fd = mkstemp(db_path);
    assert(fd >= 0);
    assert(close(fd) == 0);

    fd = mkstemp(src_path);
    assert(fd >= 0);
    assert(write(fd, "abc", 3) == 3);
    assert(close(fd) == 0);

    assert(sqlite3_open(db_path, &db) == SQLITE_OK);
    assert(queue_init_db(db) == AEGIS_OK);

    /* Enqueue a real offline upload. */
    assert(queue_enqueue_local(
        db,
        pending_dir,
        src_path,
        "report.txt",
        0,
        op_id
    ) == AEGIS_OK);

    assert(strlen(op_id) == 36);

    /* Simulate closing the client. */
    assert(sqlite3_close(db) == SQLITE_OK);
    db = NULL;

    /* Remove the original file. */
    assert(unlink(src_path) == 0);

    /* Reopen the persistent queue. */
    assert(sqlite3_open(db_path, &db) == SQLITE_OK);
    assert(queue_init_db(db) == AEGIS_OK);

    assert(sqlite3_prepare_v2(
        db,
        "SELECT file_name, base_version, "
        "pending_path, sha256, size_bytes, sync_state "
        "FROM pending_ops WHERE operation_id=?;",
        -1, &stmt, NULL
    ) == SQLITE_OK);

    assert(sqlite3_bind_text(
        stmt, 1, op_id, -1, SQLITE_STATIC
    ) == SQLITE_OK);

    assert(sqlite3_step(stmt) == SQLITE_ROW);

    assert(strcmp(
        (const char *)sqlite3_column_text(stmt, 0),
        "report.txt"
    ) == 0);

    assert(sqlite3_column_int64(stmt, 1) == 0);

    const char *path =
        (const char *)sqlite3_column_text(stmt, 2);

    assert(path != NULL);
    assert(strlen(path) < sizeof(staged_path));

    memcpy(staged_path, path, strlen(path) + 1);

    assert(strcmp(
        (const char *)sqlite3_column_text(stmt, 3),
        expected_hash
    ) == 0);

    assert(sqlite3_column_int64(stmt, 4) == 3);

    assert(strcmp(
        (const char *)sqlite3_column_text(stmt, 5),
        "PENDING"
    ) == 0);

    assert(sqlite3_step(stmt) == SQLITE_DONE);
    assert(sqlite3_finalize(stmt) == SQLITE_OK);
    assert(sqlite3_close(db) == SQLITE_OK);

    /* Verify that the staged contents still exist. */
    FILE *file = fopen(staged_path, "rb");

    assert(file != NULL);
    assert(fread(buffer, 1, sizeof(buffer), file) == 3);
    assert(memcmp(buffer, "abc", 3) == 0);
    assert(fgetc(file) == EOF);
    assert(fclose(file) == 0);

    /* Clean up test fixtures only. */
    assert(unlink(staged_path) == 0);
    assert(rmdir(pending_dir) == 0);
    assert(unlink(db_path) == 0);

    printf("[PASS] queue_enqueue_reopen\n");
}


static void test_queue_inflight_protection(void)
{
    char pending_dir[] = "/tmp/aegis-pending-XXXXXX";
    char src_path[] = "/tmp/aegis-source-XXXXXX";

    char op_id_1[AEGIS_UUID_STR_LEN] = {0};
    char op_id_2[AEGIS_UUID_STR_LEN] = {0};

    char path_1[512] = {0};
    char path_2[512] = {0};
    char buffer[3] = {0};

    sqlite3 *db = NULL;
    sqlite3_stmt *stmt = NULL;

    assert(mkdtemp(pending_dir) != NULL);

    int fd = mkstemp(src_path);
    assert(fd >= 0);
    assert(write(fd, "old", 3) == 3);
    assert(close(fd) == 0);

    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    assert(queue_init_db(db) == AEGIS_OK);

    assert(queue_enqueue_local(
        db, pending_dir, src_path,
        "report.txt", 1, op_id_1
    ) == AEGIS_OK);

    /* Simulate the syncer claiming the first operation. */
    assert(sqlite3_prepare_v2(
        db,
        "UPDATE pending_ops "
        "SET sync_state='IN_FLIGHT' "
        "WHERE operation_id=?;",
        -1, &stmt, NULL
    ) == SQLITE_OK);

    assert(sqlite3_bind_text(
        stmt, 1, op_id_1, -1, SQLITE_STATIC
    ) == SQLITE_OK);

    assert(sqlite3_step(stmt) == SQLITE_DONE);
    assert(sqlite3_changes(db) == 1);
    assert(sqlite3_finalize(stmt) == SQLITE_OK);
    stmt = NULL;

    /* The user edits the source while OP1 is in flight. */
    FILE *file = fopen(src_path, "wb");

    assert(file != NULL);
    assert(fwrite("new", 1, 3, file) == 3);
    assert(fclose(file) == 0);

    assert(queue_enqueue_local(
        db, pending_dir, src_path,
        "report.txt", 1, op_id_2
    ) == AEGIS_OK);

    assert(strcmp(op_id_1, op_id_2) != 0);

    assert(sqlite3_prepare_v2(
        db,
        "SELECT operation_id, sync_state, pending_path "
        "FROM pending_ops WHERE file_name=?;",
        -1, &stmt, NULL
    ) == SQLITE_OK);

    assert(sqlite3_bind_text(
        stmt, 1, "report.txt", -1, SQLITE_STATIC
    ) == SQLITE_OK);

    int count = 0;
    int rc;

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        const char *id =
            (const char *)sqlite3_column_text(stmt, 0);

        const char *state =
            (const char *)sqlite3_column_text(stmt, 1);

        const char *path =
            (const char *)sqlite3_column_text(stmt, 2);

        assert(id != NULL);
        assert(state != NULL);
        assert(path != NULL);
        assert(strlen(path) < sizeof(path_1));

        if (strcmp(id, op_id_1) == 0) {
            assert(strcmp(state, "IN_FLIGHT") == 0);
            memcpy(path_1, path, strlen(path) + 1);
        } else {
            assert(strcmp(id, op_id_2) == 0);
            assert(strcmp(state, "PENDING") == 0);
            memcpy(path_2, path, strlen(path) + 1);
        }

        count++;
    }

    assert(rc == SQLITE_DONE);
    assert(count == 2);
    assert(path_1[0] != '\0');
    assert(path_2[0] != '\0');
    assert(strcmp(path_1, path_2) != 0);

    assert(sqlite3_finalize(stmt) == SQLITE_OK);
    assert(sqlite3_close(db) == SQLITE_OK);

    /* OP1 must retain its original contents. */
    file = fopen(path_1, "rb");
    assert(file != NULL);
    assert(fread(buffer, 1, 3, file) == 3);
    assert(memcmp(buffer, "old", 3) == 0);
    assert(fgetc(file) == EOF);
    assert(fclose(file) == 0);

    /* OP2 must contain the new edit. */
    file = fopen(path_2, "rb");
    assert(file != NULL);
    assert(fread(buffer, 1, 3, file) == 3);
    assert(memcmp(buffer, "new", 3) == 0);
    assert(fgetc(file) == EOF);
    assert(fclose(file) == 0);

    /* Remove test fixtures only. */
    assert(unlink(path_1) == 0);
    assert(unlink(path_2) == 0);
    assert(unlink(src_path) == 0);
    assert(rmdir(pending_dir) == 0);

    printf("[PASS] queue_inflight_protection\n");
}


static void test_queue_latest_path(void)
{
    sqlite3 *db = NULL;
    char path[512] = {0};

    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    assert(queue_init_db(db) == AEGIS_OK);

    /* An empty queue must not return a path. */
    assert(queue_latest_local_path(
        db, "report.txt", path
    ) == ERR_NOT_FOUND);

    assert(path[0] == '\0');

    const char *sql =
        "INSERT INTO pending_ops ("
        "operation_id, op_type, file_name, "
        "base_version, pending_path, sha256, "
        "size_bytes, sync_state, created_at"
        ") VALUES "
        "('op1', 'UPDATE', 'report.txt', "
        "1, 'pending/op1', 'hash1', "
        "3, 'IN_FLIGHT', 100), "
        "('op2', 'UPDATE', 'report.txt', "
        "1, 'pending/op2', 'hash2', "
        "3, 'PENDING', 100), "
        "('op3', 'UPDATE', 'report.txt', "
        "1, 'pending/op3', 'hash3', "
        "3, 'SYNCED', 200), "
        "('op4', 'UPDATE', 'other.txt', "
        "1, 'pending/op4', 'hash4', "
        "3, 'PENDING', 300);";

    assert(sqlite3_exec(
        db, sql, NULL, NULL, NULL
    ) == SQLITE_OK);

    /* The newest active edit takes priority. */
    assert(queue_latest_local_path(
        db, "report.txt", path
    ) == AEGIS_OK);

    assert(strcmp(path, "pending/op2") == 0);

    /* Operations for another file remain isolated. */
    assert(queue_latest_local_path(
        db, "other.txt", path
    ) == AEGIS_OK);

    assert(strcmp(path, "pending/op4") == 0);

    assert(sqlite3_exec(
        db,
        "UPDATE pending_ops "
        "SET sync_state='SYNCED' "
        "WHERE operation_id='op2';",
        NULL, NULL, NULL
    ) == SQLITE_OK);

    /* IN_FLIGHT remains readable. */
    assert(queue_latest_local_path(
        db, "report.txt", path
    ) == AEGIS_OK);

    assert(strcmp(path, "pending/op1") == 0);

    assert(sqlite3_exec(
        db,
        "UPDATE pending_ops "
        "SET sync_state='SYNCED' "
        "WHERE operation_id='op1';",
        NULL, NULL, NULL
    ) == SQLITE_OK);

    assert(queue_latest_local_path(
        db, "report.txt", path
    ) == ERR_NOT_FOUND);

    assert(path[0] == '\0');

    assert(sqlite3_close(db) == SQLITE_OK);

    printf("[PASS] queue_latest_path\n");
}


int syncer_claim_next(
    sqlite3 *db,
    rpc_upload_start_t *upload_out,
    char pending_path_out[512]);

static void test_syncer_fifo(void)
{
    sqlite3 *db = NULL;
    rpc_upload_start_t upload = {0};
    char pending_path[512] = {0};

    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    assert(queue_init_db(db) == AEGIS_OK);

    const char *sql =
        "INSERT INTO pending_ops VALUES "
        "('00000000-0000-4000-8000-000000000001',"
        "'UPLOAD','first.txt',0,'pending/first',"
        "'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',"
        "10,'PENDING','',100),"

        "('00000000-0000-4000-8000-000000000002',"
        "'UPLOAD','second.txt',0,'pending/second',"
        "'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
        "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',"
        "20,'PENDING','',100),"

        "('00000000-0000-4000-8000-000000000003',"
        "'UPLOAD','third.txt',0,'pending/third',"
        "'cccccccccccccccccccccccccccccccc"
        "cccccccccccccccccccccccccccccccc',"
        "30,'PENDING','',200);";

    assert(sqlite3_exec(
        db, sql, NULL, NULL, NULL
    ) == SQLITE_OK);

    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == AEGIS_OK);

    assert(strcmp(upload.name, "first.txt") == 0);
    assert(strcmp(pending_path, "pending/first") == 0);
    assert(upload.total_size == 10);

    /* A second claim must not bypass an active upload. */
    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == ERR_NOT_FOUND);

    /* Simulate completion using test fixtures only. */
    assert(sqlite3_exec(
        db,
        "UPDATE pending_ops SET sync_state='SYNCED' "
        "WHERE file_name='first.txt' "
        "AND sync_state='IN_FLIGHT';",
        NULL, NULL, NULL
    ) == SQLITE_OK);

    assert(sqlite3_changes(db) == 1);

    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == AEGIS_OK);

    assert(strcmp(upload.name, "second.txt") == 0);
    assert(strcmp(pending_path, "pending/second") == 0);
    assert(upload.total_size == 20);

    assert(sqlite3_exec(
        db,
        "UPDATE pending_ops SET sync_state='SYNCED' "
        "WHERE file_name='second.txt' "
        "AND sync_state='IN_FLIGHT';",
        NULL, NULL, NULL
    ) == SQLITE_OK);

    assert(sqlite3_changes(db) == 1);

    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == AEGIS_OK);

    assert(strcmp(upload.name, "third.txt") == 0);
    assert(strcmp(pending_path, "pending/third") == 0);
    assert(upload.total_size == 30);

    assert(sqlite3_exec(
        db,
        "UPDATE pending_ops SET sync_state='SYNCED' "
        "WHERE file_name='third.txt' "
        "AND sync_state='IN_FLIGHT';",
        NULL, NULL, NULL
    ) == SQLITE_OK);

    assert(sqlite3_changes(db) == 1);

    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == ERR_NOT_FOUND);

    assert(sqlite3_close(db) == SQLITE_OK);

    printf("[PASS] syncer_fifo\n");
}


int syncer_recover_inflight(sqlite3 *db);

static void test_syncer_recovery(void)
{
    sqlite3 *db = NULL;
    rpc_upload_start_t upload = {0};
    char pending_path[512] = {0};

    assert(syncer_recover_inflight(NULL)
        == ERR_INVALID_ARG);

    assert(sqlite3_open(":memory:", &db)
        == SQLITE_OK);

    assert(queue_init_db(db) == AEGIS_OK);

    const char *sql =
        "INSERT INTO pending_ops VALUES "
        "('00000000-0000-4000-8000-000000000001',"
        "'UPDATE','report.txt',1,'pending/report',"
        "'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',"
        "10,'IN_FLIGHT','',100),"

        "('00000000-0000-4000-8000-000000000002',"
        "'UPLOAD','other.txt',0,'pending/other',"
        "'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
        "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',"
        "20,'PENDING','',200);";

    assert(sqlite3_exec(
        db, sql, NULL, NULL, NULL
    ) == SQLITE_OK);

    /* Existing IN_FLIGHT blocks another claim. */
    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == ERR_NOT_FOUND);

    /* Simulate startup recovery. */
    assert(syncer_recover_inflight(db)
        == AEGIS_OK);

    assert(sqlite3_changes(db) == 1);

    /* Repeated recovery must be harmless. */
    assert(syncer_recover_inflight(db)
        == AEGIS_OK);

    assert(sqlite3_changes(db) == 0);

    /* The original operation must be retried first. */
    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == AEGIS_OK);

    assert(strcmp(
        upload.operation_id,
        "00000000-0000-4000-8000-000000000001"
    ) == 0);

    assert(strcmp(upload.name, "report.txt") == 0);
    assert(strcmp(pending_path, "pending/report") == 0);
    assert(upload.base_version == 1);
    assert(upload.total_size == 10);

    assert(sqlite3_close(db) == SQLITE_OK);

    printf("[PASS] syncer_recovery\n");
}


int syncer_finish_operation(
    sqlite3 *db,
    const char *operation_id,
    aegis_op_status_t status,
    const char *conflict_note);

static void test_syncer_conflict(void)
{
    sqlite3 *db = NULL;
    sqlite3_stmt *stmt = NULL;

    const char *op_id =
        "00000000-0000-4000-8000-000000000001";

    const char *note =
        "Version conflict: coordinator has newer version";

    assert(sqlite3_open(":memory:", &db)
        == SQLITE_OK);

    assert(queue_init_db(db) == AEGIS_OK);

    const char *sql =
        "INSERT INTO pending_ops VALUES "
        "('00000000-0000-4000-8000-000000000001',"
        "'UPDATE','report.txt',1,'pending/report',"
        "'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',"
        "10,'IN_FLIGHT','',100);";

    assert(sqlite3_exec(
        db, sql, NULL, NULL, NULL
    ) == SQLITE_OK);

    /* A conflict must include a description. */
    assert(syncer_finish_operation(
        db, op_id, OP_STATUS_CONFLICT, NULL
    ) == ERR_INVALID_ARG);

    /* An error must not mark the upload as completed. */
    assert(syncer_finish_operation(
        db, op_id, OP_STATUS_ERROR, NULL
    ) == ERR_INVALID_ARG);

    /* Simulate a coordinator conflict result. */
    assert(syncer_finish_operation(
        db, op_id, OP_STATUS_CONFLICT, note
    ) == AEGIS_OK);

    assert(sqlite3_prepare_v2(
        db,
        "SELECT sync_state, conflict_note, "
        "pending_path, base_version "
        "FROM pending_ops WHERE operation_id=?;",
        -1, &stmt, NULL
    ) == SQLITE_OK);

    assert(sqlite3_bind_text(
        stmt, 1, op_id, -1, SQLITE_TRANSIENT
    ) == SQLITE_OK);

    assert(sqlite3_step(stmt) == SQLITE_ROW);

    assert(strcmp(
        (const char *)sqlite3_column_text(stmt, 0),
        "CONFLICT"
    ) == 0);

    assert(strcmp(
        (const char *)sqlite3_column_text(stmt, 1),
        note
    ) == 0);

    assert(strcmp(
        (const char *)sqlite3_column_text(stmt, 2),
        "pending/report"
    ) == 0);

    assert(sqlite3_column_int64(stmt, 3) == 1);

    assert(sqlite3_finalize(stmt) == SQLITE_OK);

    /* A completed conflict cannot be overwritten. */
    assert(syncer_finish_operation(
        db, op_id, OP_STATUS_COMMITTED, NULL
    ) == ERR_NOT_FOUND);

    assert(sqlite3_close(db) == SQLITE_OK);

    printf("[PASS] syncer_conflict\n");
}


static void test_syncer_success(void)
{
    sqlite3 *db = NULL;
    sqlite3_stmt *stmt = NULL;

    const char *op1 =
        "00000000-0000-4000-8000-000000000001";

    const char *op2 =
        "00000000-0000-4000-8000-000000000002";

    assert(sqlite3_open(":memory:", &db)
        == SQLITE_OK);

    assert(queue_init_db(db) == AEGIS_OK);

    const char *sql =
        "INSERT INTO pending_ops VALUES "
        "('00000000-0000-4000-8000-000000000001',"
        "'UPLOAD','first.txt',0,'pending/first',"
        "'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',"
        "10,'IN_FLIGHT','',100),"

        "('00000000-0000-4000-8000-000000000002',"
        "'UPLOAD','second.txt',0,'pending/second',"
        "'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
        "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',"
        "20,'PENDING','',200);";

    assert(sqlite3_exec(
        db, sql, NULL, NULL, NULL
    ) == SQLITE_OK);

    /* A PENDING operation cannot be finalized. */
    assert(syncer_finish_operation(
        db, op2, OP_STATUS_COMMITTED, NULL
    ) == ERR_NOT_FOUND);

    /* Coordinator confirms the first upload. */
    assert(syncer_finish_operation(
        db, op1, OP_STATUS_COMMITTED, NULL
    ) == AEGIS_OK);

    rpc_upload_start_t upload = {0};
    char pending_path[512] = {0};

    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == AEGIS_OK);

    assert(strcmp(upload.operation_id, op2) == 0);

    /* Coordinator recognizes a repeated operation. */
    assert(syncer_finish_operation(
        db, op2, OP_STATUS_DEDUP, NULL
    ) == AEGIS_OK);

    assert(sqlite3_prepare_v2(
        db,
        "SELECT COUNT(*) FROM pending_ops "
        "WHERE sync_state='SYNCED' "
        "AND conflict_note='';",
        -1, &stmt, NULL
    ) == SQLITE_OK);

    assert(sqlite3_step(stmt) == SQLITE_ROW);

    assert(sqlite3_column_int(stmt, 0) == 2);

    assert(sqlite3_finalize(stmt) == SQLITE_OK);

    /* Completed operations cannot be claimed again. */
    assert(syncer_claim_next(
        db, &upload, pending_path
    ) == ERR_NOT_FOUND);

    assert(sqlite3_close(db) == SQLITE_OK);

    printf("[PASS] syncer_success\n");
}


unsigned int syncer_backoff_seconds(
    unsigned int retry_count);

static void test_syncer_backoff(void)
{
    assert(syncer_backoff_seconds(0u) == 1u);
    assert(syncer_backoff_seconds(1u) == 2u);
    assert(syncer_backoff_seconds(2u) == 4u);
    assert(syncer_backoff_seconds(3u) == 8u);
    assert(syncer_backoff_seconds(4u) == 16u);
    assert(syncer_backoff_seconds(5u) == 30u);
    assert(syncer_backoff_seconds(6u) == 30u);

    /* Large retry counts must not overflow. */
    assert(syncer_backoff_seconds(100u) == 30u);
    assert(syncer_backoff_seconds(~0u) == 30u);

    printf("[PASS] syncer_backoff\n");
}


int syncer_get_inflight(
    sqlite3 *db,
    rpc_upload_start_t *upload_out,
    char pending_path_out[512]);

static void test_syncer_retry(void)
{
    sqlite3 *db = NULL;

    rpc_upload_start_t first = {0};
    rpc_upload_start_t retry = {0};

    char first_path[512] = {0};
    char retry_path[512] = {0};

    assert(sqlite3_open(":memory:", &db)
        == SQLITE_OK);

    assert(queue_init_db(db) == AEGIS_OK);

    const char *sql =
        "INSERT INTO pending_ops VALUES "
        "('00000000-0000-4000-8000-000000000001',"
        "'UPDATE','report.txt',2,'pending/first',"
        "'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',"
        "10,'PENDING','',100),"

        "('00000000-0000-4000-8000-000000000002',"
        "'UPDATE','report.txt',2,'pending/second',"
        "'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
        "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',"
        "20,'PENDING','',200);";

    assert(sqlite3_exec(
        db, sql, NULL, NULL, NULL
    ) == SQLITE_OK);

    /* No operation is IN_FLIGHT yet. */
    assert(syncer_get_inflight(
        db, &retry, retry_path
    ) == ERR_NOT_FOUND);

    /* Claim the first operation. */
    assert(syncer_claim_next(
        db, &first, first_path
    ) == AEGIS_OK);

    /* Simulate repeated retry lookups. */
    for (int i = 0; i < 3; i++) {
        assert(syncer_get_inflight(
            db, &retry, retry_path
        ) == AEGIS_OK);

        assert(strcmp(
            first.operation_id,
            retry.operation_id
        ) == 0);

        assert(strcmp(
            first.name,
            retry.name
        ) == 0);

        assert(strcmp(
            first.expected_sha256,
            retry.expected_sha256
        ) == 0);

        assert(first.base_version
            == retry.base_version);

        assert(first.total_size
            == retry.total_size);

        assert(strcmp(
            first_path, retry_path
        ) == 0);
    }

    /* The next operation must remain blocked. */
    assert(syncer_claim_next(
        db, &retry, retry_path
    ) == ERR_NOT_FOUND);

    /* Finish the first operation. */
    assert(syncer_finish_operation(
        db,
        first.operation_id,
        OP_STATUS_COMMITTED,
        NULL
    ) == AEGIS_OK);

    assert(syncer_get_inflight(
        db, &retry, retry_path
    ) == ERR_NOT_FOUND);

    /* The second operation can now be claimed. */
    assert(syncer_claim_next(
        db, &retry, retry_path
    ) == AEGIS_OK);

    assert(strcmp(
        retry.operation_id,
        "00000000-0000-4000-8000-000000000002"
    ) == 0);

    assert(sqlite3_close(db) == SQLITE_OK);

    printf("[PASS] syncer_retry\n");
}


static void test_syncer_upload_rpc(void)
{
    int sockets[2];
    aegis_conn_t sender = {0};
    aegis_conn_t receiver = {0};

    rpc_upload_start_t upload = {0};
    rpc_upload_start_t wire = {0};
    rpc_data_end_t end = {0};

    aegis_proto_hdr_t hdr = {0};
    void *payload = NULL;

    char path[] = "/tmp/aegis-upload-XXXXXX";
    const char content[] = "Person 5 upload RPC test";
    const size_t content_size = sizeof(content) - 1;
    const uint64_t request_id = 100;

    int fd = mkstemp(path);

    assert(fd >= 0);

    assert(write(fd, content, content_size)
           == (ssize_t)content_size);

    assert(close(fd) == 0);

    snprintf(upload.operation_id,
             sizeof(upload.operation_id),
             "%s",
             "12345678-1234-4234-8234-123456789abc");

    snprintf(upload.client_id,
             sizeof(upload.client_id),
             "%s", "client-a");

    snprintf(upload.name,
             sizeof(upload.name),
             "%s", "report.txt");

    upload.base_version = 2;
    upload.total_size = (int64_t)content_size;

    assert(sha256_file(
        path,
        upload.expected_sha256
    ) == AEGIS_OK);

    assert(socketpair(
        AF_UNIX,
        SOCK_STREAM,
        0,
        sockets
    ) == 0);

    assert(net_conn_init(
        &sender, sockets[0], NULL, false, 3000
    ) == AEGIS_OK);

    assert(net_conn_init(
        &receiver, sockets[1], NULL, false, 3000
    ) == AEGIS_OK);

    assert(syncer_send_upload(
        &sender,
        &upload,
        path,
        request_id
    ) == AEGIS_OK);

    /* Verify upload metadata. */
    assert(net_recv_frame(
        &receiver,
        &hdr,
        &payload,
        sizeof(wire)
    ) == AEGIS_OK);

    assert(hdr.msg_type == OP_UPLOAD_START);
    assert(hdr.request_id == request_id);
    assert(hdr.payload_len == sizeof(wire));

    memcpy(&wire, payload, sizeof(wire));

    assert(strcmp(wire.operation_id,
                  upload.operation_id) == 0);

    assert(strcmp(wire.client_id,
                  upload.client_id) == 0);

    assert(strcmp(wire.name,
                  upload.name) == 0);

    assert(strcmp(wire.expected_sha256,
                  upload.expected_sha256) == 0);

    assert(aegis_ntohll(
        (uint64_t)wire.base_version
    ) == 2);

    assert(aegis_ntohll(
        (uint64_t)wire.total_size
    ) == content_size);

    free(payload);
    payload = NULL;

    /* Verify actual file bytes. */
    assert(net_recv_frame(
        &receiver,
        &hdr,
        &payload,
        AEGIS_CHUNK_SLICE
    ) == AEGIS_OK);

    assert(hdr.msg_type == OP_DATA_CHUNK);
    assert(hdr.payload_len == content_size);
    assert(memcmp(payload, content,
                  content_size) == 0);

    free(payload);
    payload = NULL;

    /* Verify stream termination and checksum. */
    assert(net_recv_frame(
        &receiver,
        &hdr,
        &payload,
        sizeof(end)
    ) == AEGIS_OK);

    assert(hdr.msg_type == OP_DATA_END);
    assert(hdr.payload_len == sizeof(end));

    memcpy(&end, payload, sizeof(end));

    assert(strcmp(end.sha256,
                  upload.expected_sha256) == 0);

    assert(aegis_ntohll(
        (uint64_t)end.total_size
    ) == content_size);

    free(payload);

    /* Sending alone must not delete staged data. */
    assert(access(path, F_OK) == 0);

    net_conn_close(&sender);
    net_conn_close(&receiver);

    assert(unlink(path) == 0);

    printf("[PASS] syncer_upload_rpc\n");
}


static void test_syncer_upload_result(void)
{
    int sockets[2];

    aegis_conn_t sender = {0};
    aegis_conn_t receiver = {0};

    rpc_upload_result_t wire = {0};
    rpc_upload_result_t result = {0};

    const uint64_t request_id = 200;

    assert(socketpair(
        AF_UNIX,
        SOCK_STREAM,
        0,
        sockets
    ) == 0);

    assert(net_conn_init(
        &sender, sockets[0], NULL, false, 3000
    ) == AEGIS_OK);

    assert(net_conn_init(
        &receiver, sockets[1], NULL, false, 3000
    ) == AEGIS_OK);

    /* Test COMMITTED. */
    wire.status = OP_STATUS_COMMITTED;

    snprintf(
        wire.committed_file.file_id,
        sizeof(wire.committed_file.file_id),
        "%s",
        "12345678-1234-4234-8234-123456789abc"
    );

    snprintf(
        wire.committed_file.name,
        sizeof(wire.committed_file.name),
        "%s",
        "report.txt"
    );

    wire.committed_file.version =
        (int64_t)aegis_htonll(3);

    wire.committed_file.size_bytes =
        (int64_t)aegis_htonll(1024);

    wire.committed_file.updated_unix_ms =
        (int64_t)aegis_htonll(1700000000000ULL);

    wire.committed_file.health = FILE_HEALTHY;
    wire.committed_file.replica_count = 2;

    assert(net_send_frame(
        &sender,
        OP_UPLOAD_RESULT,
        request_id,
        AEGIS_OK,
        &wire,
        sizeof(wire)
    ) == AEGIS_OK);

    assert(syncer_recv_upload_result(
        &receiver,
        request_id,
        &result
    ) == AEGIS_OK);

    assert(result.status == OP_STATUS_COMMITTED);
    assert(result.committed_file.version == 3);
    assert(result.committed_file.size_bytes == 1024);

    assert(result.committed_file.updated_unix_ms
           == 1700000000000LL);

    assert(strcmp(
        result.committed_file.name,
        "report.txt"
    ) == 0);

    /* Test DEDUP. */
    wire.status = OP_STATUS_DEDUP;

    assert(net_send_frame(
        &sender,
        OP_UPLOAD_RESULT,
        request_id + 1,
        AEGIS_OK,
        &wire,
        sizeof(wire)
    ) == AEGIS_OK);

    assert(syncer_recv_upload_result(
        &receiver,
        request_id + 1,
        &result
    ) == AEGIS_OK);

    assert(result.status == OP_STATUS_DEDUP);

    /* Test CONFLICT. */
    wire.status = OP_STATUS_CONFLICT;

    wire.conflict_file = wire.committed_file;

    wire.conflict_file.version =
        (int64_t)aegis_htonll(4);

    snprintf(
        wire.message,
        sizeof(wire.message),
        "%s",
        "Version conflict"
    );

    assert(net_send_frame(
        &sender,
        OP_UPLOAD_RESULT,
        request_id + 2,
        AEGIS_OK,
        &wire,
        sizeof(wire)
    ) == AEGIS_OK);

    assert(syncer_recv_upload_result(
        &receiver,
        request_id + 2,
        &result
    ) == AEGIS_OK);

    assert(result.status == OP_STATUS_CONFLICT);
    assert(result.conflict_file.version == 4);

    assert(strcmp(
        result.message,
        "Version conflict"
    ) == 0);

    /* Reject an incorrect request ID. */
    assert(net_send_frame(
        &sender,
        OP_UPLOAD_RESULT,
        request_id + 3,
        AEGIS_OK,
        &wire,
        sizeof(wire)
    ) == AEGIS_OK);

    assert(syncer_recv_upload_result(
        &receiver,
        request_id + 4,
        &result
    ) != AEGIS_OK);

    net_conn_close(&sender);
    net_conn_close(&receiver);

    printf("[PASS] syncer_upload_result\n");
}


static void test_cli_valid_args(void)
{
    cli_options_t options = {0};

    char *help[] = {
        "aegis-client", "--help"
    };

    char *upload[] = {
        "aegis-client", "upload",
        "/tmp/report.txt", "report.txt"
    };

    char *download[] = {
        "aegis-client", "download",
        "report.txt", "/tmp/report.txt"
    };

    char *download_no_cache[] = {
        "aegis-client", "download",
        "--no-cache",
        "report.txt", "/tmp/report.txt"
    };

    char *ls[] = {
        "aegis-client", "ls"
    };

    char *status[] = {
        "aegis-client", "status"
    };

    char *sync[] = {
        "aegis-client", "sync"
    };

    char *daemon[] = {
        "aegis-client", "daemon"
    };

    char *daemon_port[] = {
        "aegis-client", "daemon",
        "--ui-port", "9090"
    };

    assert(cli_parse_args(
        2, help, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_HELP);

    assert(cli_parse_args(
        4, upload, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_UPLOAD);

    assert(strcmp(
        options.local_path,
        "/tmp/report.txt"
    ) == 0);

    assert(strcmp(
        options.dfs_name,
        "report.txt"
    ) == 0);

    assert(cli_parse_args(
        4, download, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_DOWNLOAD);
    assert(options.no_cache == false);

    assert(strcmp(
        options.dfs_name,
        "report.txt"
    ) == 0);

    assert(strcmp(
        options.local_path,
        "/tmp/report.txt"
    ) == 0);

    assert(cli_parse_args(
        5, download_no_cache, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_DOWNLOAD);
    assert(options.no_cache == true);

    assert(cli_parse_args(
        2, ls, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_LS);

    assert(cli_parse_args(
        2, status, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_STATUS);

    assert(cli_parse_args(
        2, sync, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_SYNC);

    assert(cli_parse_args(
        2, daemon, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_DAEMON);
    assert(options.ui_port == 8081);

    assert(cli_parse_args(
        4, daemon_port, &options
    ) == AEGIS_OK);

    assert(options.command == CLI_DAEMON);
    assert(options.ui_port == 9090);

    printf("[PASS] cli_valid_args\n");
}


static void test_cli_invalid_args(void)
{
    cli_options_t options = {0};

    char *missing_command[] = {
        "aegis-client"
    };

    char *unknown_command[] = {
        "aegis-client", "unknown"
    };

    char *missing_upload_arg[] = {
        "aegis-client", "upload",
        "/tmp/report.txt"
    };

    char *invalid_name[] = {
        "aegis-client", "upload",
        "/tmp/report.txt", "../report.txt"
    };

    char *invalid_port_zero[] = {
        "aegis-client", "daemon",
        "--ui-port", "0"
    };

    char *invalid_port_large[] = {
        "aegis-client", "daemon",
        "--ui-port", "65536"
    };

    char *invalid_port_text[] = {
        "aegis-client", "daemon",
        "--ui-port", "abc"
    };

    char *invalid_flag[] = {
        "aegis-client", "download",
        "--unknown",
        "report.txt", "/tmp/report.txt"
    };

    char *extra_arg[] = {
        "aegis-client", "status", "extra"
    };

    char *empty_path[] = {
        "aegis-client", "upload",
        "", "report.txt"
    };

    assert(cli_parse_args(
        1, missing_command, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        2, unknown_command, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        3, missing_upload_arg, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        4, invalid_name, &options
    ) != AEGIS_OK);

    assert(cli_parse_args(
        4, invalid_port_zero, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        4, invalid_port_large, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        4, invalid_port_text, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        5, invalid_flag, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        3, extra_arg, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        4, empty_path, &options
    ) == ERR_INVALID_ARG);

    assert(cli_parse_args(
        0, NULL, &options
    ) == ERR_INVALID_ARG);

    printf("[PASS] cli_invalid_args\n");
}


int main(void)
{
    test_queue_init_db();
    test_queue_invalid_db();
    test_queue_db_reopen();

    test_queue_copy_file();
    test_queue_copy_no_overwrite();
    test_queue_copy_oversized();

    test_queue_stage_file();
    test_queue_stage_unique_ids();

    test_queue_enqueue_reopen();
    test_queue_inflight_protection();

    test_queue_latest_path();
    test_syncer_fifo();
    test_syncer_recovery();
    test_syncer_conflict();
    test_syncer_success();
    test_syncer_backoff();
    test_syncer_retry();
    test_syncer_upload_rpc();
    test_syncer_upload_result();
    test_cli_valid_args();
    test_cli_invalid_args();

    printf("ALL QUEUE TESTS PASSED\n");

    return 0;
}
