#include "aegis_coord_internal.h"

#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define AEGIS_HB_SENTINEL_COMPLETE "__AEGIS_INVENTORY_COMPLETE__"
#define AEGIS_HB_SENTINEL_PARTIAL  "__AEGIS_INVENTORY_PARTIAL__"

int      disk_validate_key(const char *key);
uint64_t disk_get_publish_epoch(void);
int      disk_receive_object(aegis_conn_t *conn, const char *dir, const char *key,
                             int64_t size, const char *expected, char hash[AEGIS_SHA256_HEX]);
int      disk_delete_object(const char *dir, const char *key);
int      disk_prune_object(const char *dir, const char *key,
                           uint64_t scan_epoch, bool *skipped_out);

static const char k_file_id[] = "a58d9850-1000-4000-a000-100000000001";
static const char k_key_v1[]  = "a58d9850-1000-4000-a000-100000000001_v1";
static const char k_key_v2[]  = "a58d9850-1000-4000-a000-100000000001_v2";
static const char k_key_v3[]  = "a58d9850-1000-4000-a000-100000000001_v3";
static const char k_key_v4[]  = "a58d9850-1000-4000-a000-100000000001_v4";

static void write_file_bytes(const char *path, const char *bytes, char sha_out[AEGIS_SHA256_HEX]) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    assert(fwrite(bytes, 1, strlen(bytes), fp) == strlen(bytes));
    assert(fclose(fp) == 0);
    if (sha_out != NULL) {
        assert(sha256_file(path, sha_out) == AEGIS_OK);
    }
}

static void make_storage_dirs(const char *root) {
    char sub[512];
    assert(mkdir(root, 0700) == 0 || errno == EEXIST);
    assert(snprintf(sub, sizeof(sub), "%s/objects", root) > 0);
    assert(mkdir(sub, 0700) == 0 || errno == EEXIST);
    assert(snprintf(sub, sizeof(sub), "%s/tmp", root) > 0);
    assert(mkdir(sub, 0700) == 0 || errno == EEXIST);
}

static void remove_storage_dirs(const char *root) {
    char sub[512];
    assert(snprintf(sub, sizeof(sub), "%s/objects", root) > 0);
    assert(rmdir(sub) == 0);
    assert(snprintf(sub, sizeof(sub), "%s/tmp", root) > 0);
    assert(rmdir(sub) == 0);
    assert(rmdir(root) == 0);
}

/* Returns an ephemeral loopback port that is immediately closed so connects fail fast. */
static uint16_t get_closed_port(void) {
    struct sockaddr_in addr;
    socklen_t sz = sizeof(addr);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    assert(bind(fd, (struct sockaddr *)&addr, sz) == 0);
    assert(getsockname(fd, (struct sockaddr *)&addr, &sz) == 0);
    uint16_t port = ntohs(addr.sin_port);
    assert(close(fd) == 0);
    return port;
}

typedef struct {
    int          listen_fd;
    uint16_t     port;
    char         dir[256];
    volatile int stop;
    pthread_t    thread;
} mini_storage_t;

static void *mini_storage_loop(void *arg) {
    mini_storage_t *st = arg;
    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = st->listen_fd;
    pfd.events = POLLIN;

    while (!st->stop) {
        int ready = poll(&pfd, 1, 20);
        if (ready <= 0) {
            continue;
        }
        int fd = accept(st->listen_fd, NULL, NULL);
        if (fd < 0) {
            continue;
        }
        aegis_conn_t conn;
        aegis_proto_hdr_t h;
        void *p = NULL;
        char hash[AEGIS_SHA256_HEX];
        char path[512];

        memset(&conn, 0, sizeof(conn));
        memset(&h, 0, sizeof(h));
        conn.fd = -1;
        if (net_conn_init(&conn, fd, NULL, true, 2000) == AEGIS_OK &&
            net_recv_frame(&conn, &h, &p, sizeof(rpc_put_file_start_t)) == AEGIS_OK) {
            int rc = ERR_INVALID_ARG;
            if (h.msg_type == OP_PUT_FILE_START && h.payload_len == sizeof(rpc_put_file_start_t)) {
                rpc_put_file_start_t put;
                memset(&put, 0, sizeof(put));
                memcpy(&put, p, sizeof(put));
                rc = disk_receive_object(&conn, st->dir, put.storage_key,
                                         (int64_t)aegis_ntohll((uint64_t)put.total_size),
                                         put.expected_sha256, hash);
            } else if (h.payload_len == sizeof(rpc_storage_key_req_t)) {
                rpc_storage_key_req_t req;
                memset(&req, 0, sizeof(req));
                memcpy(&req, p, sizeof(req));
                if (h.msg_type == OP_GET_FILE) {
                    assert(snprintf(path, sizeof(path), "%s/objects/%s.dat",
                                    st->dir, req.storage_key) > 0);
                    rc = net_send_file_stream(&conn, path, hash);
                    if (rc == AEGIS_OK) {
                        free(p);
                        net_conn_close(&conn);
                        continue;
                    }
                } else if (h.msg_type == OP_DELETE_FILE) {
                    rc = disk_delete_object(st->dir, req.storage_key);
                }
            }
            bool ack = (h.msg_type == OP_PUT_FILE_START && rc == AEGIS_OK);
            (void)net_send_frame(&conn, h.msg_type, h.request_id, rc,
                                 ack ? hash : NULL, ack ? sizeof(hash) : 0u);
        }
        free(p);
        net_conn_close(&conn);
    }
    return NULL;
}

static void mini_storage_start(mini_storage_t *st, const char *dir) {
    struct sockaddr_in addr;
    socklen_t sz = sizeof(addr);
    memset(st, 0, sizeof(*st));
    memset(&addr, 0, sizeof(addr));
    snprintf(st->dir, sizeof(st->dir), "%s", dir);
    make_storage_dirs(st->dir);

    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    st->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(st->listen_fd >= 0);
    assert(bind(st->listen_fd, (struct sockaddr *)&addr, sz) == 0);
    assert(listen(st->listen_fd, 16) == 0);
    assert(getsockname(st->listen_fd, (struct sockaddr *)&addr, &sz) == 0);
    st->port = ntohs(addr.sin_port);
    assert(pthread_create(&st->thread, NULL, mini_storage_loop, st) == 0);
}

static void mini_storage_stop(mini_storage_t *st) {
    st->stop = 1;
    assert(pthread_join(st->thread, NULL) == 0);
    assert(close(st->listen_fd) == 0);
}

static void put_via_pair(const char *root, const char *source, const char *key,
                         const char *bytes, const char *expected, int result) {
    aegis_conn_t sender, receiver;
    char sent[AEGIS_SHA256_HEX], received[AEGIS_SHA256_HEX];
    int pair[2];

    memset(&sender, 0, sizeof(sender));
    memset(&receiver, 0, sizeof(receiver));
    write_file_bytes(source, bytes, NULL);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(net_conn_init(&sender, pair[0], NULL, false, 2000) == AEGIS_OK);
    assert(net_conn_init(&receiver, pair[1], NULL, false, 2000) == AEGIS_OK);
    assert(net_send_file_stream(&sender, source, sent) == AEGIS_OK);
    assert(disk_receive_object(&receiver, root, key, (int64_t)strlen(bytes),
                               expected ? expected : sent, received) == result);
    net_conn_close(&sender);
    net_conn_close(&receiver);
}

static void test_disk_validation_and_pruning(const char *base) {
    char dir[256], source[320], obj1[320], obj2[320];
    char expected[AEGIS_SHA256_HEX], actual[AEGIS_SHA256_HEX];
    bool skipped = false;

    assert(disk_validate_key(k_key_v1) == AEGIS_OK);
    assert(disk_validate_key(NULL) == ERR_INVALID_ARG);
    assert(disk_validate_key("../etc/passwd") == ERR_INVALID_ARG);
    assert(disk_validate_key("a58d9850-1000-4000-a000-100000000001_v0") == ERR_INVALID_ARG);
    assert(disk_validate_key("a58d9850-1000-4000-a000-100000000001_v01") == ERR_INVALID_ARG);
    assert(disk_validate_key("A58d9850-1000-4000-a000-100000000001_v1") == ERR_INVALID_ARG);
    assert(disk_validate_key("a58d9850-1000-4000-a000-100000000001_v9223372036854775808") ==
           ERR_INVALID_ARG);
    assert(disk_validate_key("a58d9850-1000-4000-a000-100000000001_v1x") == ERR_INVALID_ARG);

    assert(snprintf(dir, sizeof(dir), "%s/disk_unit", base) > 0);
    assert(snprintf(source, sizeof(source), "%s/src.bin", base) > 0);
    assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", dir, k_key_v1) > 0);
    assert(snprintf(obj2, sizeof(obj2), "%s/objects/%s.dat", dir, k_key_v2) > 0);
    make_storage_dirs(dir);

    uint64_t before_pub = disk_get_publish_epoch();
    put_via_pair(dir, source, k_key_v1, "original", NULL, AEGIS_OK);
    assert(sha256_file(source, expected) == AEGIS_OK);
    /* Idempotent retry and mismatched overwrite rejection. */
    put_via_pair(dir, source, k_key_v1, "original", NULL, AEGIS_OK);
    put_via_pair(dir, source, k_key_v1, "other", expected, ERR_SHA256_MISMATCH);
    put_via_pair(dir, source, k_key_v1, "other", NULL, ERR_SHA256_MISMATCH);
    assert(sha256_file(obj1, actual) == AEGIS_OK && strcmp(actual, expected) == 0);

    /* Pruning with a stale scan_epoch from before publish must skip and keep the file. */
    assert(disk_prune_object(dir, k_key_v1, before_pub, &skipped) == AEGIS_OK);
    assert(skipped == true && access(obj1, F_OK) == 0);

    /* Ring wraparound (>256 epoch advances) must conservatively skip pruning too. */
    uint64_t wrap_epoch = disk_get_publish_epoch();
    for (int i = 0; i < 130; ++i) {
        put_via_pair(dir, source, k_key_v2, "churn", NULL, AEGIS_OK);
        assert(disk_delete_object(dir, k_key_v2) == AEGIS_OK);
    }
    assert(disk_prune_object(dir, k_key_v1, wrap_epoch, &skipped) == AEGIS_OK);
    assert(skipped == true && access(obj1, F_OK) == 0);

    /* Fresh scan_epoch after all publishes allows pruning and unlinks obj1. */
    uint64_t fresh_epoch = disk_get_publish_epoch();
    assert(disk_prune_object(dir, k_key_v1, fresh_epoch, &skipped) == AEGIS_OK);
    assert(skipped == false && access(obj1, F_OK) != 0);
    assert(disk_delete_object(dir, k_key_v1) == AEGIS_OK);

    assert(unlink(source) == 0);
    remove_storage_dirs(dir);
}

typedef struct {
    coord_ctx_t *ctx;
    const char  *key;
    const char  *path;
    const char  *sha;
    int          rc;
    char         nodes[2][32];
} race_arg_t;

static void *race_write_worker(void *arg) {
    race_arg_t *ra = arg;
    ra->rc = repl_write_rf2(ra->ctx, ra->key, ra->path, ra->sha, ra->nodes);
    return NULL;
}

static void test_rf2_partial_orphan_commit_and_concurrency(const char *base) {
    coord_ctx_t ctx;
    mini_storage_t s1, s2;
    char d1[256], d2[256], src_a[320], src_b[320], src_c[320], obj1[320], obj2[320];
    char sha_a[AEGIS_SHA256_HEX], sha_b[AEGIS_SHA256_HEX], sha_c[AEGIS_SHA256_HEX];
    char disk_sha[AEGIS_SHA256_HEX];
    char out_nodes[2][32];

    memset(&ctx, 0, sizeof(ctx));
    assert(coord_db_open(&ctx, ":memory:") == AEGIS_OK);
    assert(snprintf(ctx.tmp_dir, sizeof(ctx.tmp_dir), "%s", base) > 0);
    assert(snprintf(d1, sizeof(d1), "%s/rf2_s1", base) > 0);
    assert(snprintf(d2, sizeof(d2), "%s/rf2_s2", base) > 0);
    assert(snprintf(src_a, sizeof(src_a), "%s/rf2_a.bin", base) > 0);
    assert(snprintf(src_b, sizeof(src_b), "%s/rf2_b.bin", base) > 0);
    assert(snprintf(src_c, sizeof(src_c), "%s/rf2_c.bin", base) > 0);
    write_file_bytes(src_a, "alpha-payload-v1", sha_a);
    write_file_bytes(src_b, "beta-payload-v2", sha_b);
    write_file_bytes(src_c, "gamma-payload-v3", sha_c);

    mini_storage_start(&s1, d1);
    mini_storage_start(&s2, d2);
    int64_t now = coord_now_ms();
    assert(coord_db_upsert_node(&ctx, "storage-1", "127.0.0.1", s1.port, 100000, now) == AEGIS_OK);
    assert(coord_db_upsert_node(&ctx, "storage-2", "127.0.0.1", s2.port, 100000, now) == AEGIS_OK);

    /* 1. Happy path RF=2 write + commit in coordinator.db. */
    assert(repl_write_rf2(&ctx, k_key_v1, src_a, sha_a, out_nodes) == AEGIS_OK);
    rpc_upload_start_t req;
    rpc_upload_result_t res;
    memset(&req, 0, sizeof(req));
    memset(&res, 0, sizeof(res));
    snprintf(req.operation_id, sizeof(req.operation_id), "11111111-1000-4000-a000-000000000001");
    snprintf(req.client_id, sizeof(req.client_id), "client-1");
    snprintf(req.name, sizeof(req.name), "report.txt");
    req.base_version = 0;
    req.total_size = (int64_t)strlen("alpha-payload-v1");
    snprintf(req.expected_sha256, sizeof(req.expected_sha256), "%s", sha_a);
    assert(coord_db_commit_upload(&ctx, &req, k_file_id, 1, false,
                                  (const char (*)[32])out_nodes, 2u, &res) == AEGIS_OK);

    /* 2. Committed key protection: writing different content to committed v1 is rejected. */
    assert(repl_write_rf2(&ctx, k_key_v1, src_b, sha_b, out_nodes) == ERR_SHA256_MISMATCH);
    assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", d1, k_key_v1) > 0);
    assert(snprintf(obj2, sizeof(obj2), "%s/objects/%s.dat", d2, k_key_v1) > 0);
    assert(sha256_file(obj1, disk_sha) == AEGIS_OK && strcmp(disk_sha, sha_a) == 0);
    assert(sha256_file(obj2, disk_sha) == AEGIS_OK && strcmp(disk_sha, sha_a) == 0);

    /* 3. Partial RF=2 failure: 2nd node unreachable -> rollback deletes uncommitted v2 from s1,
          then retrying v2 with DIFFERENT content succeeds cleanly. */
    uint16_t dead_port = get_closed_port();
    assert(coord_db_upsert_node(&ctx, "storage-2", "127.0.0.1", dead_port, 100000, now) == AEGIS_OK);
    /* Also verify safe rollback NEVER deletes an already-committed replica on s1. */
    assert(repl_write_rf2(&ctx, k_key_v1, src_a, sha_a, out_nodes) == ERR_REPLICA_FAILED);
    assert(access(obj1, F_OK) == 0);

    assert(repl_write_rf2(&ctx, k_key_v2, src_a, sha_a, out_nodes) == ERR_REPLICA_FAILED);
    assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", d1, k_key_v2) > 0);
    assert(access(obj1, F_OK) != 0);

    assert(coord_db_upsert_node(&ctx, "storage-2", "127.0.0.1", s2.port, 100000, now) == AEGIS_OK);
    assert(repl_write_rf2(&ctx, k_key_v2, src_b, sha_b, out_nodes) == AEGIS_OK);
    assert(snprintf(obj2, sizeof(obj2), "%s/objects/%s.dat", d2, k_key_v2) > 0);
    assert(sha256_file(obj1, disk_sha) == AEGIS_OK && strcmp(disk_sha, sha_b) == 0);
    assert(sha256_file(obj2, disk_sha) == AEGIS_OK && strcmp(disk_sha, sha_b) == 0);

    /* Commit v2 so v1 becomes a superseded historical version, and verify repl_write_rf2
       rejects writes targeting superseded v1 even with v1's original hash. */
    memset(&req, 0, sizeof(req));
    memset(&res, 0, sizeof(res));
    snprintf(req.operation_id, sizeof(req.operation_id), "11111111-1000-4000-a000-000000000002");
    snprintf(req.client_id, sizeof(req.client_id), "client-1");
    snprintf(req.name, sizeof(req.name), "report.txt");
    req.base_version = 1;
    req.total_size = (int64_t)strlen("beta-payload-v2");
    snprintf(req.expected_sha256, sizeof(req.expected_sha256), "%s", sha_b);
    assert(coord_db_commit_upload(&ctx, &req, k_file_id, 2, false,
                                  (const char (*)[32])out_nodes, 2u, &res) == AEGIS_OK);
    assert(repl_write_rf2(&ctx, k_key_v1, src_a, sha_a, out_nodes) == ERR_SHA256_MISMATCH);

    /* 4. Post-crash uncommitted orphan on s1 is cleaned and replaced on retry. */
    assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", d1, k_key_v3) > 0);
    assert(snprintf(obj2, sizeof(obj2), "%s/objects/%s.dat", d2, k_key_v3) > 0);
    write_file_bytes(obj1, "stale-orphan-bytes", NULL);
    assert(repl_write_rf2(&ctx, k_key_v3, src_c, sha_c, out_nodes) == AEGIS_OK);
    assert(sha256_file(obj1, disk_sha) == AEGIS_OK && strcmp(disk_sha, sha_c) == 0);
    assert(sha256_file(obj2, disk_sha) == AEGIS_OK && strcmp(disk_sha, sha_c) == 0);

    /* 5. Concurrent repl_write_rf2 on same uncommitted key with different content:
          exactly one wins, the other gets ERR_SHA256_MISMATCH, and pre-commit staged_keys
          continues protecting the winner even before coord_db_commit_upload(). */
    race_arg_t r1 = {.ctx = &ctx, .key = k_key_v4, .path = src_a, .sha = sha_a};
    race_arg_t r2 = {.ctx = &ctx, .key = k_key_v4, .path = src_b, .sha = sha_b};
    pthread_t t1, t2;
    assert(pthread_create(&t1, NULL, race_write_worker, &r1) == 0);
    assert(pthread_create(&t2, NULL, race_write_worker, &r2) == 0);
    assert(pthread_join(t1, NULL) == 0);
    assert(pthread_join(t2, NULL) == 0);
    assert((r1.rc == AEGIS_OK && r2.rc == ERR_SHA256_MISMATCH) ||
           (r2.rc == AEGIS_OK && r1.rc == ERR_SHA256_MISMATCH));
    const char *winner_sha = (r1.rc == AEGIS_OK) ? sha_a : sha_b;
    assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", d1, k_key_v4) > 0);
    assert(snprintf(obj2, sizeof(obj2), "%s/objects/%s.dat", d2, k_key_v4) > 0);
    assert(sha256_file(obj1, disk_sha) == AEGIS_OK && strcmp(disk_sha, winner_sha) == 0);
    assert(sha256_file(obj2, disk_sha) == AEGIS_OK && strcmp(disk_sha, winner_sha) == 0);
    assert(repl_write_rf2(&ctx, k_key_v4, src_c, sha_c, out_nodes) == ERR_SHA256_MISMATCH);

    mini_storage_stop(&s1);
    mini_storage_stop(&s2);
    coord_db_close(&ctx);

    const char *keys[] = {k_key_v1, k_key_v2, k_key_v3, k_key_v4};
    for (size_t i = 0; i < 4u; ++i) {
        assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", d1, keys[i]) > 0);
        assert(snprintf(obj2, sizeof(obj2), "%s/objects/%s.dat", d2, keys[i]) > 0);
        (void)unlink(obj1);
        (void)unlink(obj2);
    }
    assert(unlink(src_a) == 0 && unlink(src_b) == 0 && unlink(src_c) == 0);
    remove_storage_dirs(d1);
    remove_storage_dirs(d2);
}

static void test_read_failover_and_bitrot_eviction(const char *base) {
    coord_ctx_t ctx;
    mini_storage_t s1, s2;
    char d1[256], d2[256], src[320], dl[320], obj1[320], obj2[320];
    char expected[AEGIS_SHA256_HEX], sha[AEGIS_SHA256_HEX];
    char out_nodes[2][32];

    memset(&ctx, 0, sizeof(ctx));
    assert(coord_db_open(&ctx, ":memory:") == AEGIS_OK);
    assert(snprintf(ctx.tmp_dir, sizeof(ctx.tmp_dir), "%s", base) > 0);
    assert(snprintf(d1, sizeof(d1), "%s/bitrot_s1", base) > 0);
    assert(snprintf(d2, sizeof(d2), "%s/bitrot_s2", base) > 0);
    assert(snprintf(src, sizeof(src), "%s/bitrot_src.bin", base) > 0);
    assert(snprintf(dl, sizeof(dl), "%s/bitrot_dl.bin", base) > 0);
    write_file_bytes(src, "healthy-verified-data", expected);

    mini_storage_start(&s1, d1);
    mini_storage_start(&s2, d2);
    int64_t now = coord_now_ms();
    assert(coord_db_upsert_node(&ctx, "storage-1", "127.0.0.1", s1.port, 100000, now) == AEGIS_OK);
    assert(coord_db_upsert_node(&ctx, "storage-2", "127.0.0.1", s2.port, 100000, now) == AEGIS_OK);
    assert(repl_write_rf2(&ctx, k_key_v1, src, expected, out_nodes) == AEGIS_OK);

    rpc_upload_start_t req;
    rpc_upload_result_t res;
    memset(&req, 0, sizeof(req));
    memset(&res, 0, sizeof(res));
    snprintf(req.operation_id, sizeof(req.operation_id), "22222222-1000-4000-a000-000000000001");
    snprintf(req.client_id, sizeof(req.client_id), "client-1");
    snprintf(req.name, sizeof(req.name), "bitrot.txt");
    req.base_version = 0;
    req.total_size = (int64_t)strlen("healthy-verified-data");
    snprintf(req.expected_sha256, sizeof(req.expected_sha256), "%s", expected);
    assert(coord_db_commit_upload(&ctx, &req, k_file_id, 1, false,
                                  (const char (*)[32])out_nodes, 2u, &res) == AEGIS_OK);

    /* Corrupt storage-1's disk copy; read must fail over to storage-2, evict storage-1
       from replicas (DEGRADED), and clean up storage-1's corrupt object via OP_DELETE_FILE. */
    assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", d1, k_key_v1) > 0);
    assert(snprintf(obj2, sizeof(obj2), "%s/objects/%s.dat", d2, k_key_v1) > 0);
    write_file_bytes(obj1, "corrupted-bitrot-data", NULL);

    int pair[2];
    aegis_conn_t coord, client;
    memset(&coord, 0, sizeof(coord));
    memset(&client, 0, sizeof(client));
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(net_conn_init(&coord, pair[0], NULL, false, 2000) == AEGIS_OK);
    assert(net_conn_init(&client, pair[1], NULL, false, 2000) == AEGIS_OK);
    assert(repl_read_failover(&ctx, k_file_id, 1, expected, &coord) == AEGIS_OK);
    assert(net_recv_file_stream(&client, dl, -1, sha) == AEGIS_OK && strcmp(sha, expected) == 0);
    net_conn_close(&coord);
    net_conn_close(&client);

    aegis_file_meta_t meta;
    assert(coord_db_get_file(&ctx, "bitrot.txt", &meta) == AEGIS_OK);
    assert(meta.health == FILE_DEGRADED && meta.replica_count == 1u);
    assert(strcmp(meta.replica_nodes[0], "storage-2") == 0);
    assert(access(obj1, F_OK) != 0);

    mini_storage_stop(&s1);
    mini_storage_stop(&s2);
    coord_db_close(&ctx);
    assert(unlink(obj2) == 0 && unlink(src) == 0 && unlink(dl) == 0);
    remove_storage_dirs(d1);
    remove_storage_dirs(d2);
}

static void test_repair_multi_candidate_and_corrupt_target(const char *base) {
    coord_ctx_t ctx;
    mini_storage_t s1, s3;
    char d1[256], d3[256], src[320], obj1[320], obj3[320];
    char expected[AEGIS_SHA256_HEX], actual[AEGIS_SHA256_HEX];
    const char replicas[2][32] = {"storage-1", "storage-2"};

    memset(&ctx, 0, sizeof(ctx));
    assert(coord_db_open(&ctx, ":memory:") == AEGIS_OK);
    assert(snprintf(ctx.tmp_dir, sizeof(ctx.tmp_dir), "%s", base) > 0);
    assert(snprintf(d1, sizeof(d1), "%s/rep_s1", base) > 0);
    assert(snprintf(d3, sizeof(d3), "%s/rep_s3", base) > 0);
    assert(snprintf(src, sizeof(src), "%s/rep_src.bin", base) > 0);
    write_file_bytes(src, "heal-me-payload", expected);

    mini_storage_start(&s1, d1);
    mini_storage_start(&s3, d3);
    assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", d1, k_key_v1) > 0);
    assert(snprintf(obj3, sizeof(obj3), "%s/objects/%s.dat", d3, k_key_v1) > 0);
    write_file_bytes(obj1, "heal-me-payload", NULL);
    /* Pre-seed a corrupt stale file on storage-3 that repair_file must delete & replace. */
    write_file_bytes(obj3, "corrupt-stale-on-s3", NULL);

    int64_t now = coord_now_ms();
    uint16_t broken_port = get_closed_port();
    assert(coord_db_upsert_node(&ctx, "storage-1", "127.0.0.1", s1.port, 100000, now) == AEGIS_OK);
    assert(coord_db_upsert_node(&ctx, "storage-2", "127.0.0.1", broken_port, 100000, 1) == AEGIS_OK);
    /* storage-2b sorts BEFORE storage-3 and is unreachable; repair must not abort on it. */
    assert(coord_db_upsert_node(&ctx, "storage-2b", "127.0.0.1", broken_port, 100000, now) ==
           AEGIS_OK);
    assert(coord_db_upsert_node(&ctx, "storage-3", "127.0.0.1", s3.port, 100000, now) == AEGIS_OK);

    rpc_upload_start_t req;
    rpc_upload_result_t res;
    memset(&req, 0, sizeof(req));
    memset(&res, 0, sizeof(res));
    snprintf(req.operation_id, sizeof(req.operation_id), "33333333-1000-4000-a000-000000000001");
    snprintf(req.client_id, sizeof(req.client_id), "client-1");
    snprintf(req.name, sizeof(req.name), "heal.txt");
    req.base_version = 0;
    req.total_size = (int64_t)strlen("heal-me-payload");
    snprintf(req.expected_sha256, sizeof(req.expected_sha256), "%s", expected);
    assert(coord_db_commit_upload(&ctx, &req, k_file_id, 1, false, replicas, 2u, &res) == AEGIS_OK);

    ctx.running = 1;
    pthread_t repair_tid;
    assert(pthread_create(&repair_tid, NULL, coord_repair_thread, &ctx) == 0);

    aegis_file_meta_t meta;
    bool healed = false;
    for (int i = 0; i < 100; ++i) {
        if (coord_db_get_file(&ctx, "heal.txt", &meta) == AEGIS_OK &&
            meta.health == FILE_HEALTHY && meta.replica_count == 2u) {
            bool has_s3 = strcmp(meta.replica_nodes[0], "storage-3") == 0 ||
                          strcmp(meta.replica_nodes[1], "storage-3") == 0;
            if (has_s3) {
                healed = true;
                break;
            }
        }
        struct pollfd p = {.fd = -1};
        (void)poll(&p, 0, 25);
    }
    ctx.running = 0;
    assert(pthread_join(repair_tid, NULL) == 0);
    assert(healed);
    assert(sha256_file(obj3, actual) == AEGIS_OK && strcmp(actual, expected) == 0);

    mini_storage_stop(&s1);
    mini_storage_stop(&s3);
    coord_db_close(&ctx);
    assert(unlink(obj1) == 0 && unlink(obj3) == 0 && unlink(src) == 0);
    remove_storage_dirs(d1);
    remove_storage_dirs(d3);
}

static uint32_t send_hb_and_read_deletes(coord_ctx_t *ctx, const char *node_id, uint16_t port,
                                         const char *keys_buf, uint32_t key_count,
                                         char first_del_out[AEGIS_STORAGE_KEY_LEN]) {
    rpc_storage_hb_t hb;
    aegis_conn_t coord, storage;
    aegis_proto_hdr_t hdr;
    rpc_storage_hb_resp_t resp;
    void *reply = NULL;
    int pair[2];

    memset(&hb, 0, sizeof(hb));
    memset(&coord, 0, sizeof(coord));
    memset(&storage, 0, sizeof(storage));
    memset(&hdr, 0, sizeof(hdr));
    memset(&resp, 0, sizeof(resp));
    if (first_del_out != NULL) {
        first_del_out[0] = '\0';
    }

    snprintf(hb.node_id, sizeof(hb.node_id), "%s", node_id);
    snprintf(hb.address, sizeof(hb.address), "127.0.0.1");
    hb.port = port;
    hb.free_bytes = 1000000;
    hb.key_count = key_count;

    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(net_conn_init(&coord, pair[0], NULL, false, 2000) == AEGIS_OK);
    assert(net_conn_init(&storage, pair[1], NULL, false, 2000) == AEGIS_OK);
    assert(repair_handle_heartbeat(ctx, &hb, keys_buf, &coord) == AEGIS_OK);
    assert(net_recv_frame(&storage, &hdr, &reply,
                          (uint32_t)(sizeof(resp) + key_count * AEGIS_STORAGE_KEY_LEN)) ==
           AEGIS_OK);
    assert(hdr.msg_type == OP_STORAGE_HB_RESP && hdr.status_code == AEGIS_OK);
    assert(hdr.payload_len >= sizeof(resp) && reply != NULL);
    memcpy(&resp, reply, sizeof(resp));
    uint32_t deletes = ntohl(resp.delete_count);
    if (deletes > 0 && first_del_out != NULL) {
        memcpy(first_del_out, (const char *)reply + sizeof(resp), AEGIS_STORAGE_KEY_LEN);
    }
    free(reply);
    net_conn_close(&coord);
    net_conn_close(&storage);
    return deletes;
}

static void test_heartbeat_validation_prune_and_reconcile(void) {
    coord_ctx_t ctx;
    rpc_storage_hb_t hb;
    aegis_conn_t coord, storage;
    aegis_node_info_t *nodes = NULL;
    size_t count = 0, marked = 0;
    int pair[2];

    memset(&ctx, 0, sizeof(ctx));
    memset(&hb, 0, sizeof(hb));
    memset(&coord, 0, sizeof(coord));
    memset(&storage, 0, sizeof(storage));
    assert(coord_db_open(&ctx, ":memory:") == AEGIS_OK);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(net_conn_init(&coord, pair[0], NULL, false, 2000) == AEGIS_OK);
    assert(net_conn_init(&storage, pair[1], NULL, false, 2000) == AEGIS_OK);

    snprintf(hb.node_id, sizeof(hb.node_id), "storage-1");
    snprintf(hb.address, sizeof(hb.address), "localhost");
    hb.port = 9101;
    hb.free_bytes = 100000000;

    char malformed[AEGIS_STORAGE_KEY_LEN];
    memset(malformed, 'x', sizeof(malformed));
    hb.key_count = 1;
    assert(repair_handle_heartbeat(&ctx, &hb, malformed, &coord) == ERR_INVALID_ARG);
    hb.key_count = 0;
    snprintf(coord.peer_id, sizeof(coord.peer_id), "storage-2");
    assert(repair_handle_heartbeat(&ctx, &hb, NULL, &coord) == ERR_INVALID_ARG);
    assert(coord_db_list_nodes(&ctx, &nodes, &count) == AEGIS_OK && count == 0);
    free(nodes);
    net_conn_close(&coord);
    net_conn_close(&storage);

    /* Register storage-1 and test stale cutoff + insufficient-replica write rejection. */
    assert(send_hb_and_read_deletes(&ctx, "storage-1", 9101, NULL, 0, NULL) == 0);
    assert(coord_db_list_nodes(&ctx, &nodes, &count) == AEGIS_OK && count == 1);
    int64_t seen = nodes[0].last_seen_ms;
    free(nodes);
    assert(coord_db_mark_stale_nodes_offline(&ctx, seen, &marked) == AEGIS_OK && marked == 0);
    assert(coord_db_mark_stale_nodes_offline(&ctx, seen + 1, &marked) == AEGIS_OK && marked == 1);
    char ids[2][32];
    memset(ids, 0, sizeof(ids));
    assert(repl_write_rf2(&ctx, k_key_v1, "unused", "unused", ids) == ERR_NO_HEALTHY_STORAGE);

    /* Bring storage-1 and storage-2 ONLINE and commit a file with RF=2 on them. */
    assert(send_hb_and_read_deletes(&ctx, "storage-1", 9101, NULL, 0, NULL) == 0);
    assert(send_hb_and_read_deletes(&ctx, "storage-2", 9102, NULL, 0, NULL) == 0);
    const char rep_nodes[2][32] = {"storage-1", "storage-2"};
    rpc_upload_start_t req;
    rpc_upload_result_t res;
    memset(&req, 0, sizeof(req));
    memset(&res, 0, sizeof(res));
    snprintf(req.operation_id, sizeof(req.operation_id), "44444444-1000-4000-a000-000000000001");
    snprintf(req.client_id, sizeof(req.client_id), "client-1");
    snprintf(req.name, sizeof(req.name), "prune.txt");
    req.base_version = 0;
    req.total_size = 10;
    snprintf(req.expected_sha256, sizeof(req.expected_sha256),
             "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    assert(coord_db_commit_upload(&ctx, &req, k_file_id, 1, false,
                                  rep_nodes, 2u, &res) == AEGIS_OK);

    /* Forward prune: storage-3 reports k_key_v1 when 2 other ONLINE replicas exist -> prune. */
    char inv[2][AEGIS_STORAGE_KEY_LEN];
    char del_key[AEGIS_STORAGE_KEY_LEN];
    memset(inv, 0, sizeof(inv));
    snprintf(inv[0], AEGIS_STORAGE_KEY_LEN, "%s", k_key_v1);
    snprintf(inv[1], AEGIS_STORAGE_KEY_LEN, "%s", AEGIS_HB_SENTINEL_COMPLETE);
    assert(send_hb_and_read_deletes(&ctx, "storage-3", 9103, (const char *)inv, 2, del_key) == 1u);
    assert(strcmp(del_key, k_key_v1) == 0);

    /* Reverse reconciliation: storage-2 returns with an EMPTY COMPLETE inventory ->
       its missing replica is removed from DB and prune.txt transitions to DEGRADED. */
    char empty_complete[AEGIS_STORAGE_KEY_LEN];
    memset(empty_complete, 0, sizeof(empty_complete));
    snprintf(empty_complete, sizeof(empty_complete), "%s", AEGIS_HB_SENTINEL_COMPLETE);
    assert(send_hb_and_read_deletes(&ctx, "storage-2", 9102, empty_complete, 1, NULL) == 0u);
    aegis_file_meta_t meta;
    assert(coord_db_get_file(&ctx, "prune.txt", &meta) == AEGIS_OK);
    assert(meta.health == FILE_DEGRADED && meta.replica_count == 1u);
    assert(strcmp(meta.replica_nodes[0], "storage-1") == 0);

    /* Forward prune safety: now only 1 other ONLINE replica exists -> do NOT prune storage-3. */
    assert(send_hb_and_read_deletes(&ctx, "storage-3", 9103, (const char *)inv, 2, del_key) == 0u);

    /* PARTIAL pagination safety: storage-1 sending PARTIAL without k_key_v1 must NOT wipe it. */
    char empty_partial[AEGIS_STORAGE_KEY_LEN];
    memset(empty_partial, 0, sizeof(empty_partial));
    snprintf(empty_partial, sizeof(empty_partial), "%s", AEGIS_HB_SENTINEL_PARTIAL);
    assert(send_hb_and_read_deletes(&ctx, "storage-1", 9101, empty_partial, 1, NULL) == 0u);
    assert(coord_db_get_file(&ctx, "prune.txt", &meta) == AEGIS_OK);
    assert(meta.health == FILE_DEGRADED && meta.replica_count == 1u);
    assert(strcmp(meta.replica_nodes[0], "storage-1") == 0);

    coord_db_close(&ctx);
}

/* Verifies that a key staged via repl_write_rf2() and committed via coord_db_commit_upload()
   is immediately eligible for reverse reconciliation on an empty COMPLETE heartbeat even with
   zero subsequent repl_write_rf2() calls. */
static void test_staged_commit_immediate_reverse_reconcile(const char *base) {
    coord_ctx_t ctx;
    mini_storage_t s1, s2;
    char d1[256], d2[256], src[320], obj1[320], obj2[320];
    char sha[AEGIS_SHA256_HEX];
    char out_nodes[2][32];

    memset(&ctx, 0, sizeof(ctx));
    assert(coord_db_open(&ctx, ":memory:") == AEGIS_OK);
    assert(snprintf(ctx.tmp_dir, sizeof(ctx.tmp_dir), "%s", base) > 0);
    assert(snprintf(d1, sizeof(d1), "%s/strec_s1", base) > 0);
    assert(snprintf(d2, sizeof(d2), "%s/strec_s2", base) > 0);
    assert(snprintf(src, sizeof(src), "%s/strec_src.bin", base) > 0);
    write_file_bytes(src, "last-upload-before-wipe", sha);

    mini_storage_start(&s1, d1);
    mini_storage_start(&s2, d2);
    int64_t now = coord_now_ms();
    assert(coord_db_upsert_node(&ctx, "storage-1", "127.0.0.1", s1.port, 100000, now) == AEGIS_OK);
    assert(coord_db_upsert_node(&ctx, "storage-2", "127.0.0.1", s2.port, 100000, now) == AEGIS_OK);

    assert(repl_write_rf2(&ctx, k_key_v1, src, sha, out_nodes) == AEGIS_OK);
    rpc_upload_start_t req;
    rpc_upload_result_t res;
    memset(&req, 0, sizeof(req));
    memset(&res, 0, sizeof(res));
    snprintf(req.operation_id, sizeof(req.operation_id), "55555555-1000-4000-a000-000000000001");
    snprintf(req.client_id, sizeof(req.client_id), "client-1");
    snprintf(req.name, sizeof(req.name), "wiped_after_last_upload.txt");
    req.base_version = 0;
    req.total_size = (int64_t)strlen("last-upload-before-wipe");
    snprintf(req.expected_sha256, sizeof(req.expected_sha256), "%s", sha);
    assert(coord_db_commit_upload(&ctx, &req, k_file_id, 1, false,
                                  (const char (*)[32])out_nodes, 2u, &res) == AEGIS_OK);

    /* Immediately send an empty COMPLETE heartbeat from storage-2 with no follow-up upload. */
    char empty_complete[AEGIS_STORAGE_KEY_LEN];
    memset(empty_complete, 0, sizeof(empty_complete));
    snprintf(empty_complete, sizeof(empty_complete), "%s", AEGIS_HB_SENTINEL_COMPLETE);
    assert(send_hb_and_read_deletes(&ctx, "storage-2", s2.port, empty_complete, 1, NULL) == 0u);

    aegis_file_meta_t meta;
    assert(coord_db_get_file(&ctx, "wiped_after_last_upload.txt", &meta) == AEGIS_OK);
    assert(meta.health == FILE_DEGRADED && meta.replica_count == 1u);
    assert(strcmp(meta.replica_nodes[0], "storage-1") == 0);

    mini_storage_stop(&s1);
    mini_storage_stop(&s2);
    coord_db_close(&ctx);
    assert(snprintf(obj1, sizeof(obj1), "%s/objects/%s.dat", d1, k_key_v1) > 0);
    assert(snprintf(obj2, sizeof(obj2), "%s/objects/%s.dat", d2, k_key_v1) > 0);
    assert(unlink(obj1) == 0 && unlink(obj2) == 0 && unlink(src) == 0);
    remove_storage_dirs(d1);
    remove_storage_dirs(d2);
}

int main(void) {
    char root[] = "/tmp/aegis-p6-XXXXXX";
    assert(mkdtemp(root) != NULL);

    test_heartbeat_validation_prune_and_reconcile();
    test_staged_commit_immediate_reverse_reconcile(root);
    test_disk_validation_and_pruning(root);
    test_rf2_partial_orphan_commit_and_concurrency(root);
    test_read_failover_and_bitrot_eviction(root);
    test_repair_multi_candidate_and_corrupt_target(root);

    assert(rmdir(root) == 0);
    puts("P6 disk, RF=2 rollback/orphan/concurrency, bitrot, repair and reconcile tests passed");
    return 0;
}

/* The storage test target links P2 dispatch without P3. No subscribers are
   registered in these tests, so an unexpected callback is a test failure. */
void cb_register_subscriber(cb_hub_t *hub, const char *id, aegis_conn_t *conn) {
    (void)hub; (void)id; (void)conn; abort();
}
void cb_unregister_subscriber(cb_hub_t *hub, const char *id) {
    (void)hub; (void)id; abort();
}
void cb_broadcast_event(cb_hub_t *hub, uint8_t type, const aegis_file_meta_t *meta,
                        const char *id, const char *detail) {
    (void)hub; (void)type; (void)meta; (void)id; (void)detail; abort();
}
