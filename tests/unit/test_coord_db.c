#include "aegis_coord_internal.h"

#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- Test-only mocks for P3 (callbacks.c) and P6 (replication.c / repair.c) ---- */

struct cb_hub {
    pthread_mutex_t mu;
    int             event_count;
    uint8_t         last_event_type;
    char            last_file_name[AEGIS_MAX_NAME];
    int             subscriber_count;
};

static char            g_mock_obj_dir[256];
static pthread_mutex_t g_mock_repl_mu = PTHREAD_MUTEX_INITIALIZER;
static int             g_mock_repl_writes = 0;

cb_hub_t *cb_hub_create(void) {
    cb_hub_t *hub = (cb_hub_t *)calloc(1, sizeof(*hub));
    if (hub == NULL) {
        return NULL;
    }
    if (pthread_mutex_init(&hub->mu, NULL) != 0) {
        free(hub);
        return NULL;
    }
    return hub;
}

void cb_hub_destroy(cb_hub_t *hub) {
    if (hub == NULL) {
        return;
    }
    pthread_mutex_destroy(&hub->mu);
    free(hub);
}

void cb_register_subscriber(cb_hub_t *hub, const char *client_id, aegis_conn_t *conn) {
    (void)client_id;
    (void)conn;
    if (hub == NULL) {
        return;
    }
    pthread_mutex_lock(&hub->mu);
    hub->subscriber_count++;
    pthread_mutex_unlock(&hub->mu);
}

void cb_unregister_subscriber(cb_hub_t *hub, const char *client_id) {
    (void)client_id;
    if (hub == NULL) {
        return;
    }
    pthread_mutex_lock(&hub->mu);
    hub->subscriber_count--;
    pthread_mutex_unlock(&hub->mu);
}

void cb_broadcast_event(cb_hub_t *hub, uint8_t ev_type, const aegis_file_meta_t *meta,
                        const char *origin_client_id, const char *detail) {
    (void)origin_client_id;
    (void)detail;
    if (hub == NULL) {
        return;
    }
    pthread_mutex_lock(&hub->mu);
    hub->event_count++;
    hub->last_event_type = ev_type;
    if (meta != NULL) {
        snprintf(hub->last_file_name, sizeof(hub->last_file_name), "%s", meta->name);
    }
    pthread_mutex_unlock(&hub->mu);
}

void *coord_http_api_thread(void *coord_ctx) {
    (void)coord_ctx;
    return NULL;
}

static int copy_file_checked(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    FILE *out = NULL;
    uint8_t buf[16384];
    int rc = AEGIS_OK;

    if (in == NULL) {
        return ERR_DISK_IO;
    }
    out = fopen(dst, "wb");
    if (out == NULL) {
        fclose(in);
        return ERR_DISK_IO;
    }

    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), in);
        if (n > 0 && fwrite(buf, 1, n, out) != n) {
            rc = ERR_DISK_IO;
            break;
        }
        if (n < sizeof(buf)) {
            if (ferror(in)) {
                rc = ERR_DISK_IO;
            }
            break;
        }
    }

    fclose(out);
    fclose(in);
    return rc;
}

int repl_write_rf2(coord_ctx_t *ctx, const char *storage_key, const char *staged_tmp_path,
                   const char *expected_sha256, char out_node_ids[2][32]) {
    char dst_path[384];
    char calc_sha[AEGIS_SHA256_HEX];
    int rc = AEGIS_OK;

    (void)ctx;
    rc = sha256_file(staged_tmp_path, calc_sha);
    if (rc != AEGIS_OK) {
        return rc;
    }
    if (strcmp(calc_sha, expected_sha256) != 0) {
        return ERR_SHA256_MISMATCH;
    }

    snprintf(dst_path, sizeof(dst_path), "%s/%s.dat", g_mock_obj_dir, storage_key);
    rc = copy_file_checked(staged_tmp_path, dst_path);
    if (rc != AEGIS_OK) {
        return rc;
    }

    snprintf(out_node_ids[0], sizeof(out_node_ids[0]), "storage-1");
    snprintf(out_node_ids[1], sizeof(out_node_ids[1]), "storage-2");

    pthread_mutex_lock(&g_mock_repl_mu);
    g_mock_repl_writes++;
    pthread_mutex_unlock(&g_mock_repl_mu);
    return AEGIS_OK;
}

int repl_read_failover(coord_ctx_t *ctx, const char *file_id, int64_t version,
                       const char *expected_sha256, aegis_conn_t *client_conn) {
    char src_path[384];
    char sent_sha[AEGIS_SHA256_HEX];
    int rc = AEGIS_OK;

    (void)ctx;
    snprintf(src_path, sizeof(src_path), "%s/%s_v%lld.dat",
             g_mock_obj_dir, file_id, (long long)version);

    rc = sha256_file(src_path, sent_sha);
    if (rc != AEGIS_OK) {
        return ERR_NO_HEALTHY_STORAGE;
    }
    if (strcmp(sent_sha, expected_sha256) != 0) {
        return ERR_SHA256_MISMATCH;
    }

    return net_send_file_stream(client_conn, src_path, sent_sha);
}

int repair_handle_heartbeat(coord_ctx_t *ctx, const rpc_storage_hb_t *hb,
                            const char *keys, aegis_conn_t *conn) {
    rpc_storage_hb_resp_t resp;
    int rc = AEGIS_OK;

    (void)keys;
    rc = coord_db_upsert_node(ctx, hb->node_id, hb->address, hb->port,
                              hb->free_bytes, coord_now_ms());
    if (rc != AEGIS_OK) {
        return rc;
    }

    memset(&resp, 0, sizeof(resp));
    resp.delete_count = htonl(0u);
    return net_send_frame(conn, (uint8_t)OP_STORAGE_HB_RESP, 0u,
                          AEGIS_OK, &resp, (uint32_t)sizeof(resp));
}

void *coord_repair_thread(void *coord_ctx) {
    (void)coord_ctx;
    return NULL;
}

/* ---- Unit Tests: Day 1 (coord_db.c) ---- */

static void remove_db_files(const char *db_path) {
    char wal[320];
    char shm[320];
    snprintf(wal, sizeof(wal), "%s-wal", db_path);
    snprintf(shm, sizeof(shm), "%s-shm", db_path);
    unlink(db_path);
    unlink(wal);
    unlink(shm);
}

static void test_schema_wal_and_conflict_names(void) {
    const char *db_path = "/tmp/aegis_test_coord_wal.db";
    coord_ctx_t ctx;
    sqlite3_stmt *stmt = NULL;
    aegis_file_meta_t *files = NULL;
    aegis_file_meta_t single;
    size_t count = 99;
    char cname[AEGIS_MAX_NAME];
    char long_orig[AEGIS_MAX_NAME];

    remove_db_files(db_path);
    memset(&ctx, 0, sizeof(ctx));

    assert(coord_db_open(&ctx, db_path) == AEGIS_OK);

    assert(sqlite3_prepare_v2(ctx.db, "PRAGMA journal_mode;", -1, &stmt, NULL) == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_ROW);
    assert(strcmp((const char *)sqlite3_column_text(stmt, 0), "wal") == 0);
    sqlite3_finalize(stmt);

    assert(coord_db_list_files(&ctx, &files, &count) == AEGIS_OK);
    assert(count == 0);
    assert(files == NULL);
    assert(coord_db_get_file(&ctx, "missing.txt", &single) == ERR_NOT_FOUND);
    assert(coord_db_get_file(&ctx, "../passwd", &single) == ERR_INVALID_ARG);

    assert(coord_db_format_conflict_name("report.txt", "client-a", 1700000300LL, 0, cname) == AEGIS_OK);
    assert(strcmp(cname, "report.conflict-client-a-1700000300.txt") == 0);

    assert(coord_db_format_conflict_name("report.txt", "client-a", 1700000300LL, 2, cname) == AEGIS_OK);
    assert(strcmp(cname, "report.conflict-client-a-1700000300-2.txt") == 0);

    assert(coord_db_format_conflict_name("README", "laptop/1", 1700000300LL, 0, cname) == AEGIS_OK);
    assert(strcmp(cname, "README.conflict-laptop_1-1700000300") == 0);

    memset(long_orig, 'a', 240);
    memcpy(long_orig + 240, ".log", 5);
    assert(coord_db_format_conflict_name(long_orig, "client-a", 1700000300LL, 0, cname) == AEGIS_OK);
    assert(strlen(cname) < AEGIS_MAX_NAME);
    assert(strcmp(cname + strlen(cname) - 4, ".log") == 0);

    assert(coord_db_format_conflict_name("../bad.txt", "client-a", 1700000300LL, 0, cname) == ERR_INVALID_ARG);

    coord_db_close(&ctx);
    remove_db_files(db_path);
    printf("[PASS] test_schema_wal_and_conflict_names\n");
}

static void test_tx_dedup_conflict_health_and_restart(void) {
    const char *db_path = "/tmp/aegis_test_coord_tx.db";
    const char *sha_v1 = "1111111111111111111111111111111111111111111111111111111111111111";
    const char *sha_v2 = "2222222222222222222222222222222222222222222222222222222222222222";
    const char *sha_cf = "3333333333333333333333333333333333333333333333333333333333333333";
    const char nodes_12[2][32] = { "storage-1", "storage-2" };
    coord_ctx_t ctx;
    rpc_upload_start_t req1;
    rpc_upload_start_t req2;
    rpc_upload_start_t req_cf;
    rpc_upload_result_t res;
    rpc_upload_result_t dedup_res;
    aegis_file_meta_t meta;
    aegis_file_meta_t *list = NULL;
    aegis_node_info_t *nodes = NULL;
    aegis_replica_info_t reps[4];
    size_t cnt = 0;
    size_t marked = 0;
    char target_id[AEGIS_UUID_STR_LEN];
    char primary_file_id[AEGIS_UUID_STR_LEN];
    char conflict_name[AEGIS_MAX_NAME];
    int64_t target_ver = 0;
    bool is_dedup = false;
    bool expect_conflict = false;

    remove_db_files(db_path);
    memset(&ctx, 0, sizeof(ctx));
    assert(coord_db_open(&ctx, db_path) == AEGIS_OK);

    assert(coord_db_upsert_node(&ctx, "storage-1", "127.0.0.1", 9101, 1000000ULL, 1000LL) == AEGIS_OK);
    assert(coord_db_upsert_node(&ctx, "storage-2", "127.0.0.1", 9102, 1000000ULL, 1000LL) == AEGIS_OK);
    assert(coord_db_upsert_node(&ctx, "storage-3", "127.0.0.1", 9103, 1000000ULL, 1000LL) == AEGIS_OK);

    /* 1. Upload report.txt v1 (base_version = 0). */
    memset(&req1, 0, sizeof(req1));
    snprintf(req1.operation_id, sizeof(req1.operation_id), "00000000-0000-4000-8000-000000000001");
    snprintf(req1.client_id, sizeof(req1.client_id), "client-a");
    snprintf(req1.name, sizeof(req1.name), "report.txt");
    req1.base_version = 0;
    snprintf(req1.expected_sha256, sizeof(req1.expected_sha256), "%s", sha_v1);
    req1.total_size = 1024;

    assert(coord_db_prepare_upload(&ctx, &req1, &is_dedup, &dedup_res,
                                   target_id, &target_ver, &expect_conflict) == AEGIS_OK);
    assert(!is_dedup);
    assert(!expect_conflict);
    assert(target_ver == 1);
    snprintf(primary_file_id, sizeof(primary_file_id), "%s", target_id);

    assert(coord_db_commit_upload(&ctx, &req1, target_id, target_ver, expect_conflict,
                                  nodes_12, 2u, &res) == AEGIS_OK);
    assert(res.status == OP_STATUS_COMMITTED);
    assert(res.committed_file.version == 1);
    assert(res.committed_file.health == FILE_HEALTHY);
    assert(res.committed_file.replica_count == 2);

    /* 2. Idempotent retry of req1 operation_id must return OP_STATUS_DEDUP and stay at v1. */
    assert(coord_db_prepare_upload(&ctx, &req1, &is_dedup, &dedup_res,
                                   target_id, &target_ver, &expect_conflict) == AEGIS_OK);
    assert(is_dedup);
    assert(dedup_res.status == OP_STATUS_DEDUP);
    assert(dedup_res.committed_file.version == 1);

    assert(coord_db_commit_upload(&ctx, &req1, primary_file_id, 1, false,
                                  nodes_12, 2u, &res) == AEGIS_OK);
    assert(res.status == OP_STATUS_DEDUP);
    assert(res.committed_file.version == 1);

    /* 3. Online Client B commits v2 (base_version = 1). */
    memset(&req2, 0, sizeof(req2));
    snprintf(req2.operation_id, sizeof(req2.operation_id), "00000000-0000-4000-8000-000000000002");
    snprintf(req2.client_id, sizeof(req2.client_id), "client-b");
    snprintf(req2.name, sizeof(req2.name), "report.txt");
    req2.base_version = 1;
    snprintf(req2.expected_sha256, sizeof(req2.expected_sha256), "%s", sha_v2);
    req2.total_size = 2048;

    assert(coord_db_prepare_upload(&ctx, &req2, &is_dedup, &dedup_res,
                                   target_id, &target_ver, &expect_conflict) == AEGIS_OK);
    assert(!is_dedup && !expect_conflict);
    assert(strcmp(target_id, primary_file_id) == 0);
    assert(target_ver == 2);

    assert(coord_db_commit_upload(&ctx, &req2, target_id, target_ver, expect_conflict,
                                  nodes_12, 2u, &res) == AEGIS_OK);
    assert(res.status == OP_STATUS_COMMITTED);
    assert(res.committed_file.version == 2);

    /* 4. Offline Client A reconnects with stale base_version = 1 -> Conflict! */
    memset(&req_cf, 0, sizeof(req_cf));
    snprintf(req_cf.operation_id, sizeof(req_cf.operation_id), "00000000-0000-4000-8000-000000000003");
    snprintf(req_cf.client_id, sizeof(req_cf.client_id), "client-a");
    snprintf(req_cf.name, sizeof(req_cf.name), "report.txt");
    req_cf.base_version = 1;
    snprintf(req_cf.expected_sha256, sizeof(req_cf.expected_sha256), "%s", sha_cf);
    req_cf.total_size = 1536;

    /* Verify concurrent online race guard returns AEGIS_ERR_CONFLICT_RETRY cleanly. */
    assert(coord_db_commit_upload(&ctx, &req_cf, primary_file_id, 2, false,
                                  nodes_12, 2u, &res) == AEGIS_ERR_CONFLICT_RETRY);

    assert(coord_db_prepare_upload(&ctx, &req_cf, &is_dedup, &dedup_res,
                                   target_id, &target_ver, &expect_conflict) == AEGIS_OK);
    assert(!is_dedup && expect_conflict);
    assert(strcmp(target_id, primary_file_id) != 0);
    assert(target_ver == 1);

    assert(coord_db_commit_upload(&ctx, &req_cf, target_id, target_ver, expect_conflict,
                                  nodes_12, 2u, &res) == AEGIS_OK);
    assert(res.status == OP_STATUS_CONFLICT);
    assert(res.committed_file.version == 2);
    assert(strcmp(res.committed_file.sha256, sha_v2) == 0);
    assert(res.conflict_file.version == 1);
    assert(strcmp(res.conflict_file.sha256, sha_cf) == 0);
    assert(strncmp(res.conflict_file.name, "report.conflict-client-a-", 25) == 0);
    snprintf(conflict_name, sizeof(conflict_name), "%s", res.conflict_file.name);

    /* Replay conflict operation_id -> OP_STATUS_DEDUP with both metadata structs intact. */
    assert(coord_db_prepare_upload(&ctx, &req_cf, &is_dedup, &dedup_res,
                                   target_id, &target_ver, &expect_conflict) == AEGIS_OK);
    assert(is_dedup);
    assert(dedup_res.status == OP_STATUS_DEDUP);
    assert(dedup_res.committed_file.version == 2);
    assert(strcmp(dedup_res.conflict_file.name, conflict_name) == 0);

    /* 5. Node failure (storage-2 stale) -> DEGRADED -> Repair on storage-3 -> HEALTHY. */
    assert(coord_db_upsert_node(&ctx, "storage-1", "127.0.0.1", 9101, 1000000ULL, 5000LL) == AEGIS_OK);
    assert(coord_db_upsert_node(&ctx, "storage-3", "127.0.0.1", 9103, 1000000ULL, 5000LL) == AEGIS_OK);
    assert(coord_db_mark_stale_nodes_offline(&ctx, 3000LL, &marked) == AEGIS_OK);
    assert(marked == 1);

    assert(coord_db_get_file(&ctx, "report.txt", &meta) == AEGIS_OK);
    assert(meta.health == FILE_DEGRADED);

    char repair_key[AEGIS_STORAGE_KEY_LEN];
    snprintf(repair_key, sizeof(repair_key), "%s_v2", primary_file_id);
    assert(coord_db_add_replica(&ctx, primary_file_id, 2, "storage-3", repair_key) == AEGIS_OK);

    assert(coord_db_get_file(&ctx, "report.txt", &meta) == AEGIS_OK);
    assert(meta.health == FILE_HEALTHY);

    assert(coord_db_get_replicas(&ctx, primary_file_id, 2, reps, 4u, &cnt) == AEGIS_OK);
    assert(cnt == 3u);
    assert(reps[0].node_status == AEGIS_NODE_ONLINE);
    assert(reps[1].node_status == AEGIS_NODE_ONLINE);
    assert(reps[2].node_status == AEGIS_NODE_OFFLINE);
    assert(strcmp(reps[2].node_id, "storage-2") == 0);

    /* 6. Close and reopen coordinator.db -> verify restart durability. */
    coord_db_close(&ctx);
    memset(&ctx, 0, sizeof(ctx));
    assert(coord_db_open(&ctx, db_path) == AEGIS_OK);

    assert(coord_db_list_files(&ctx, &list, &cnt) == AEGIS_OK);
    assert(cnt == 2u);
    free(list);

    assert(coord_db_list_nodes(&ctx, &nodes, &cnt) == AEGIS_OK);
    assert(cnt == 3u);
    free(nodes);

    assert(coord_db_get_file(&ctx, "report.txt", &meta) == AEGIS_OK);
    assert(meta.version == 2);
    assert(strcmp(meta.sha256, sha_v2) == 0);

    assert(coord_db_get_file(&ctx, conflict_name, &meta) == AEGIS_OK);
    assert(meta.version == 1);
    assert(strcmp(meta.sha256, sha_cf) == 0);

    coord_db_close(&ctx);
    remove_db_files(db_path);
    printf("[PASS] test_tx_dedup_conflict_health_and_restart\n");
}

/* ---- Integration Unit Tests: Day 2 (coord_service.c over Loopback TCP) ---- */

typedef struct {
    coord_ctx_t *ctx;
    int          cfd;
} srv_conn_arg_t;

static void srv_worker_fn(void *arg) {
    srv_conn_arg_t *sa = (srv_conn_arg_t *)arg;
    aegis_conn_t conn;
    if (net_conn_init(&conn, sa->cfd, NULL, true, 5000) == AEGIS_OK) {
        coord_service_handle_conn(sa->ctx, &conn);
        net_conn_close(&conn);
    } else {
        close(sa->cfd);
    }
    free(sa);
}

static void *srv_accept_loop(void *arg) {
    coord_ctx_t *ctx = (coord_ctx_t *)arg;
    while (ctx->running) {
        struct pollfd pfd;
        pfd.fd      = ctx->listen_fd;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        int prc = poll(&pfd, 1, 100);
        if (prc <= 0) {
            continue;
        }
        int cfd = accept(ctx->listen_fd, NULL, NULL);
        if (cfd < 0) {
            continue;
        }
        srv_conn_arg_t *sa = (srv_conn_arg_t *)malloc(sizeof(*sa));
        assert(sa != NULL);
        sa->ctx = ctx;
        sa->cfd = cfd;
        if (pool_submit(ctx->pool, srv_worker_fn, sa) != AEGIS_OK) {
            close(cfd);
            free(sa);
        }
    }
    return NULL;
}

static void open_authed_client(uint16_t port, const char *token, const char *client_id,
                               aegis_conn_t *out_conn) {
    rpc_auth_handshake_t hs;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;
    int fd = net_connect("127.0.0.1", port, 5000);
    assert(fd >= 0);
    assert(net_conn_init(out_conn, fd, NULL, false, 5000) == AEGIS_OK);

    memset(&hs, 0, sizeof(hs));
    snprintf(hs.token, sizeof(hs.token), "%s", token);
    snprintf(hs.client_id, sizeof(hs.client_id), "%s", client_id);

    assert(net_send_frame(out_conn, (uint8_t)OP_AUTH_HANDSHAKE, 1ULL,
                          AEGIS_OK, &hs, (uint32_t)sizeof(hs)) == AEGIS_OK);
    assert(net_recv_frame(out_conn, &hdr, &payload, 1024u) == AEGIS_OK);
    assert(hdr.status_code == AEGIS_OK);
    free(payload);
}

static void send_upload_rpc(aegis_conn_t *cli, const char *op_id, const char *client_id,
                            const char *dfs_name, int64_t base_ver,
                            const char *local_path, int64_t fsize, const char *sha256,
                            rpc_upload_result_t *res_out) {
    rpc_upload_start_t req;
    rpc_upload_start_t wire_req;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;
    char stream_sha[AEGIS_SHA256_HEX];

    memset(&req, 0, sizeof(req));
    snprintf(req.operation_id, sizeof(req.operation_id), "%s", op_id);
    snprintf(req.client_id, sizeof(req.client_id), "%s", client_id);
    snprintf(req.name, sizeof(req.name), "%s", dfs_name);
    req.base_version = base_ver;
    snprintf(req.expected_sha256, sizeof(req.expected_sha256), "%s", sha256);
    req.total_size = fsize;

    coord_upload_start_to_wire(&req, &wire_req);
    assert(net_send_frame(cli, (uint8_t)OP_UPLOAD_START, 10ULL,
                          AEGIS_OK, &wire_req, (uint32_t)sizeof(wire_req)) == AEGIS_OK);
    assert(net_send_file_stream(cli, local_path, stream_sha) == AEGIS_OK);
    assert(strcmp(stream_sha, sha256) == 0);

    assert(net_recv_frame(cli, &hdr, &payload, 4096u) == AEGIS_OK);
    assert(hdr.msg_type == (uint8_t)OP_UPLOAD_RESULT);
    assert(hdr.status_code == AEGIS_OK);
    assert(hdr.payload_len == (uint32_t)sizeof(rpc_upload_result_t));

    coord_upload_result_from_wire((const rpc_upload_result_t *)payload, res_out);
    free(payload);
}

static void test_coord_service_loopback_rpc(void) {
    const uint16_t port = 19552u;
    const char *db_path = "/tmp/aegis_test_coord_srv.db";
    const char *f_v1 = "/tmp/aegis_srv_v1.bin";
    const char *f_v2 = "/tmp/aegis_srv_v2.bin";
    const char *f_cf = "/tmp/aegis_srv_cf.bin";
    const char *f_dl = "/tmp/aegis_srv_dl.bin";
    char sha_v1[AEGIS_SHA256_HEX];
    char sha_v2[AEGIS_SHA256_HEX];
    char sha_cf[AEGIS_SHA256_HEX];
    char sha_dl[AEGIS_SHA256_HEX];
    coord_ctx_t ctx;
    pthread_t accept_th;
    aegis_conn_t cli;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;
    rpc_upload_result_t up_res;

    net_ignore_sigpipe();
    remove_db_files(db_path);
    snprintf(g_mock_obj_dir, sizeof(g_mock_obj_dir), "/tmp/aegis_mock_objs_%d", (int)getpid());
    mkdir(g_mock_obj_dir, 0755);

    /* Prepare 150 KiB (> 2 x 64 KiB chunks) test files. */
    FILE *fp = fopen(f_v1, "wb");
    assert(fp != NULL);
    for (int i = 0; i < 150 * 1024; ++i) {
        unsigned char b = (unsigned char)(i % 251);
        assert(fwrite(&b, 1, 1, fp) == 1);
    }
    fclose(fp);
    assert(sha256_file(f_v1, sha_v1) == AEGIS_OK);

    fp = fopen(f_v2, "wb");
    assert(fp != NULL);
    assert(fwrite("online-v2-payload", 1, 17, fp) == 17);
    fclose(fp);
    assert(sha256_file(f_v2, sha_v2) == AEGIS_OK);

    fp = fopen(f_cf, "wb");
    assert(fp != NULL);
    assert(fwrite("offline-client-a-conflict", 1, 25, fp) == 25);
    fclose(fp);
    assert(sha256_file(f_cf, sha_cf) == AEGIS_OK);

    memset(&ctx, 0, sizeof(ctx));
    assert(aegis_load_config(&ctx.cfg) == AEGIS_OK);
    snprintf(ctx.cfg.bind_ip, sizeof(ctx.cfg.bind_ip), "127.0.0.1");
    ctx.cfg.port = port;
    snprintf(ctx.cfg.auth_token, sizeof(ctx.cfg.auth_token), "team-token-xyz");
    snprintf(ctx.tmp_dir, sizeof(ctx.tmp_dir), "/tmp");

    assert(coord_db_open(&ctx, db_path) == AEGIS_OK);
    ctx.cb_hub    = cb_hub_create();
    ctx.pool      = pool_create(4u, 32u);
    ctx.listen_fd = net_listen("127.0.0.1", port, 16);
    assert(ctx.cb_hub != NULL && ctx.pool != NULL && ctx.listen_fd >= 0);

    ctx.running        = 1;
    g_mock_repl_writes = 0;
    assert(pthread_create(&accept_th, NULL, srv_accept_loop, &ctx) == 0);

    /* 1. Unauthenticated OP_PING must be rejected with ERR_UNAUTHORIZED. */
    int raw_fd = net_connect("127.0.0.1", port, 5000);
    assert(raw_fd >= 0);
    assert(net_conn_init(&cli, raw_fd, NULL, false, 5000) == AEGIS_OK);
    assert(net_send_frame(&cli, (uint8_t)OP_PING, 2ULL, AEGIS_OK, NULL, 0u) == AEGIS_OK);
    assert(net_recv_frame(&cli, &hdr, &payload, 1024u) == AEGIS_OK);
    assert(hdr.status_code == ERR_UNAUTHORIZED);
    free(payload);
    net_conn_close(&cli);

    /* 2. Authenticated connection: OP_PING + OP_STORAGE_HB + OP_UPLOAD_START (150 KiB). */
    open_authed_client(port, "team-token-xyz", "client-a", &cli);

    assert(net_send_frame(&cli, (uint8_t)OP_PING, 3ULL, AEGIS_OK, "ping", 4u) == AEGIS_OK);
    assert(net_recv_frame(&cli, &hdr, &payload, 1024u) == AEGIS_OK);
    assert(hdr.msg_type == (uint8_t)OP_PING && hdr.status_code == AEGIS_OK);
    assert(hdr.payload_len == 4u && memcmp(payload, "ping", 4u) == 0);
    free(payload);

    rpc_storage_hb_t hb;
    memset(&hb, 0, sizeof(hb));
    snprintf(hb.node_id, sizeof(hb.node_id), "storage-1");
    snprintf(hb.address, sizeof(hb.address), "127.0.0.1");
    hb.port       = htons(9101u);
    hb.free_bytes = aegis_htonll(50000000ULL);
    hb.key_count  = htonl(0u);
    assert(net_send_frame(&cli, (uint8_t)OP_STORAGE_HB, 4ULL,
                          AEGIS_OK, &hb, (uint32_t)sizeof(hb)) == AEGIS_OK);
    assert(net_recv_frame(&cli, &hdr, &payload, 1024u) == AEGIS_OK);
    assert(hdr.msg_type == (uint8_t)OP_STORAGE_HB_RESP && hdr.status_code == AEGIS_OK);
    free(payload);

    snprintf(hb.node_id, sizeof(hb.node_id), "storage-2");
    hb.port = htons(9102u);
    assert(net_send_frame(&cli, (uint8_t)OP_STORAGE_HB, 5ULL,
                          AEGIS_OK, &hb, (uint32_t)sizeof(hb)) == AEGIS_OK);
    assert(net_recv_frame(&cli, &hdr, &payload, 1024u) == AEGIS_OK);
    assert(hdr.status_code == AEGIS_OK);
    free(payload);

    /* Upload v1 (150 KiB) and verify deduplication on retry. */
    send_upload_rpc(&cli, "11111111-1111-4111-8111-111111111111", "client-a",
                    "demo.bin", 0, f_v1, 150 * 1024, sha_v1, &up_res);
    assert(up_res.status == OP_STATUS_COMMITTED);
    assert(up_res.committed_file.version == 1);
    assert(g_mock_repl_writes == 1);
    assert(ctx.cb_hub->last_event_type == EVENT_FILE_UPDATED);

    send_upload_rpc(&cli, "11111111-1111-4111-8111-111111111111", "client-a",
                    "demo.bin", 0, f_v1, 150 * 1024, sha_v1, &up_res);
    assert(up_res.status == OP_STATUS_DEDUP);
    assert(up_res.committed_file.version == 1);
    assert(g_mock_repl_writes == 1);

    /* Upload v2, then trigger conflict with stale base_version = 1. */
    send_upload_rpc(&cli, "22222222-2222-4222-8222-222222222222", "client-b",
                    "demo.bin", 1, f_v2, 17, sha_v2, &up_res);
    assert(up_res.status == OP_STATUS_COMMITTED);
    assert(up_res.committed_file.version == 2);

    send_upload_rpc(&cli, "33333333-3333-4333-8333-333333333333", "client-a",
                    "demo.bin", 1, f_cf, 25, sha_cf, &up_res);
    assert(up_res.status == OP_STATUS_CONFLICT);
    assert(up_res.committed_file.version == 2);
    assert(up_res.conflict_file.version == 1);
    assert(ctx.cb_hub->last_event_type == EVENT_FILE_CONFLICT);

    /* OP_GET_VERSION + OP_LIST_FILES + OP_DOWNLOAD_FILE verification. */
    rpc_file_name_req_t fn_req;
    aegis_file_meta_t got_meta;
    memset(&fn_req, 0, sizeof(fn_req));
    snprintf(fn_req.name, sizeof(fn_req.name), "demo.bin");

    assert(net_send_frame(&cli, (uint8_t)OP_GET_VERSION, 20ULL,
                          AEGIS_OK, &fn_req, (uint32_t)sizeof(fn_req)) == AEGIS_OK);
    assert(net_recv_frame(&cli, &hdr, &payload, 4096u) == AEGIS_OK);
    assert(hdr.status_code == AEGIS_OK && hdr.payload_len == sizeof(aegis_file_meta_t));
    coord_meta_from_wire((const aegis_file_meta_t *)payload, &got_meta);
    assert(got_meta.version == 2 && strcmp(got_meta.sha256, sha_v2) == 0);
    free(payload);

    assert(net_send_frame(&cli, (uint8_t)OP_LIST_FILES, 21ULL, AEGIS_OK, NULL, 0u) == AEGIS_OK);
    assert(net_recv_frame(&cli, &hdr, &payload, 16384u) == AEGIS_OK);
    assert(hdr.status_code == AEGIS_OK);
    assert(hdr.payload_len == 2u * (uint32_t)sizeof(aegis_file_meta_t));
    free(payload);

    /* Download conflict copy over TCP and verify SHA-256 matches f_cf. */
    snprintf(fn_req.name, sizeof(fn_req.name), "%s", up_res.conflict_file.name);
    assert(net_send_frame(&cli, (uint8_t)OP_DOWNLOAD_FILE, 22ULL,
                          AEGIS_OK, &fn_req, (uint32_t)sizeof(fn_req)) == AEGIS_OK);
    assert(net_recv_frame(&cli, &hdr, &payload, 4096u) == AEGIS_OK);
    assert(hdr.msg_type == (uint8_t)OP_DOWNLOAD_META && hdr.status_code == AEGIS_OK);
    coord_meta_from_wire((const aegis_file_meta_t *)payload, &got_meta);
    free(payload);

    assert(net_recv_file_stream(&cli, f_dl, got_meta.size_bytes, sha_dl) == AEGIS_OK);
    assert(strcmp(sha_dl, sha_cf) == 0);

    net_conn_close(&cli);

    /* Shutdown server and clean up temp artifacts. */
    ctx.running = 0;
    close(ctx.listen_fd);
    ctx.listen_fd = -1;
    pthread_join(accept_th, NULL);
    pool_destroy(ctx.pool);
    cb_hub_destroy(ctx.cb_hub);
    coord_db_close(&ctx);

    unlink(f_v1);
    unlink(f_v2);
    unlink(f_cf);
    unlink(f_dl);
    remove_db_files(db_path);

    char rm_path[384];
    snprintf(rm_path, sizeof(rm_path), "%s/%s_v1.dat",
             g_mock_obj_dir, up_res.committed_file.file_id);
    unlink(rm_path);
    snprintf(rm_path, sizeof(rm_path), "%s/%s_v2.dat",
             g_mock_obj_dir, up_res.committed_file.file_id);
    unlink(rm_path);
    snprintf(rm_path, sizeof(rm_path), "%s/%s_v1.dat",
             g_mock_obj_dir, up_res.conflict_file.file_id);
    unlink(rm_path);
    rmdir(g_mock_obj_dir);

    printf("[PASS] test_coord_service_loopback_rpc\n");
}

int main(void) {
    aegis_log_set_level(AEGIS_LOG_LVL_ERR);
    test_schema_wal_and_conflict_names();
    test_tx_dedup_conflict_health_and_restart();
    test_coord_service_loopback_rpc();
    printf("ALL COORDINATOR UNIT & RPC TESTS PASSED!\n");
    return 0;
}
