#include "aegis_client_internal.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define TEST_ASSERT(cond)                                                       \
    do {                                                                        \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            return 1;                                                           \
        }                                                                       \
    } while (0)

static int write_text_file(const char *path, const char *text) {
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }
    size_t len = strlen(text);
    if (len > 0 && fwrite(text, 1, len, fp) != len) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    return 0;
}

static int read_text_file(const char *path, char *buf, size_t cap) {
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return -1;
    }
    size_t n = fread(buf, 1, cap - 1u, fp);
    buf[n] = '\0';
    fclose(fp);
    return 0;
}

static void make_temp_dir(char out[128]) {
    snprintf(out, 128, "/tmp/aegis_p4_test_XXXXXX");
    if (mkdtemp(out) == NULL) {
        snprintf(out, 128, "/tmp/aegis_p4_test_fallback");
    }
}

static int open_ephemeral_loopback_listener(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    struct sockaddr_in addr;

    if (fd < 0) {
        return -1;
    }
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port        = 0;

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(fd, 8) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

typedef struct {
    int             listen_fd;
    uint16_t        port;
    volatile int    running;
    int64_t         server_version;
    char            file_id[AEGIS_UUID_STR_LEN];
    char            file_name[AEGIS_MAX_NAME];
    char            file_path[256];
    char            file_sha[AEGIS_SHA256_HEX];
    int64_t         file_size;
    bool            send_watch_push;
} mock_server_t;

static void *mock_server_thread(void *arg) {
    mock_server_t *srv = (mock_server_t *)arg;

    while (srv->running) {
        struct sockaddr_in peer;
        socklen_t plen = (socklen_t)sizeof(peer);
        int cfd = accept(srv->listen_fd, (struct sockaddr *)&peer, &plen);
        if (cfd < 0) {
            continue;
        }

        aegis_conn_t conn;
        if (net_conn_init(&conn, cfd, NULL, true, 3000) != AEGIS_OK) {
            close(cfd);
            continue;
        }

        for (;;) {
            aegis_proto_hdr_t hdr;
            void *payload = NULL;
            if (net_recv_frame(&conn, &hdr, &payload, 65536u) != AEGIS_OK) {
                free(payload);
                break;
            }

            if (hdr.msg_type == (uint8_t)OP_AUTH_HANDSHAKE) {
                (void)net_send_frame(&conn, (uint8_t)OP_AUTH_HANDSHAKE,
                                     hdr.request_id, AEGIS_OK, NULL, 0u);
            } else if (hdr.msg_type == (uint8_t)OP_PING) {
                (void)net_send_frame(&conn, (uint8_t)OP_PING,
                                     hdr.request_id, AEGIS_OK, NULL, 0u);
            } else if (hdr.msg_type == (uint8_t)OP_GET_VERSION) {
                aegis_file_meta_t meta;
                aegis_file_meta_t wire_meta;
                memset(&meta, 0, sizeof(meta));
                snprintf(meta.file_id, sizeof(meta.file_id), "%s", srv->file_id);
                snprintf(meta.name, sizeof(meta.name), "%s", srv->file_name);
                meta.version    = srv->server_version;
                snprintf(meta.sha256, sizeof(meta.sha256), "%s", srv->file_sha);
                meta.size_bytes = srv->file_size;
                meta.health     = (uint8_t)FILE_HEALTHY;
                client_meta_to_wire(&meta, &wire_meta);
                (void)net_send_frame(&conn, (uint8_t)OP_GET_VERSION,
                                     hdr.request_id, AEGIS_OK,
                                     &wire_meta, (uint32_t)sizeof(wire_meta));
            } else if (hdr.msg_type == (uint8_t)OP_DOWNLOAD_FILE) {
                aegis_file_meta_t meta;
                aegis_file_meta_t wire_meta;
                char dummy_sha[AEGIS_SHA256_HEX];
                memset(&meta, 0, sizeof(meta));
                snprintf(meta.file_id, sizeof(meta.file_id), "%s", srv->file_id);
                snprintf(meta.name, sizeof(meta.name), "%s", srv->file_name);
                meta.version    = srv->server_version;
                snprintf(meta.sha256, sizeof(meta.sha256), "%s", srv->file_sha);
                meta.size_bytes = srv->file_size;
                meta.health     = (uint8_t)FILE_HEALTHY;
                client_meta_to_wire(&meta, &wire_meta);
                if (net_send_frame(&conn, (uint8_t)OP_DOWNLOAD_META,
                                   hdr.request_id, AEGIS_OK,
                                   &wire_meta, (uint32_t)sizeof(wire_meta)) == AEGIS_OK) {
                    (void)net_send_file_stream(&conn, srv->file_path, dummy_sha);
                }
            } else if (hdr.msg_type == (uint8_t)OP_WATCH_EVENTS) {
                (void)net_send_frame(&conn, (uint8_t)OP_WATCH_EVENTS,
                                     hdr.request_id, AEGIS_OK, NULL, 0u);
                if (srv->send_watch_push) {
                    rpc_event_push_t push;
                    memset(&push, 0, sizeof(push));
                    push.event_type = (uint8_t)EVENT_FILE_UPDATED;
                    aegis_file_meta_t m;
                    memset(&m, 0, sizeof(m));
                    snprintf(m.file_id, sizeof(m.file_id), "%s", srv->file_id);
                    snprintf(m.name, sizeof(m.name), "%s", srv->file_name);
                    m.version = srv->server_version + 1;
                    client_meta_to_wire(&m, &push.file);
                    (void)net_send_frame(&conn, (uint8_t)OP_EVENT_PUSH, 0u, AEGIS_OK,
                                         &push, (uint32_t)sizeof(push));
                }
                free(payload);
                break;
            }
            free(payload);
        }

        net_conn_close(&conn);
    }

    return NULL;
}

static int test_cache_init_put_and_warm_hit(void) {
    char dir[128];
    char src[256];
    char dst[256];
    char buf[128];
    client_ctx_t ctx;
    aegis_file_meta_t meta;
    bool used_cache = false;
    bool is_stale = true;

    make_temp_dir(dir);
    snprintf(src, sizeof(src), "%s/src.txt", dir);
    snprintf(dst, sizeof(dst), "%s/dst.txt", dir);
    TEST_ASSERT(write_text_file(src, "hello aegisfs venus cache!") == 0);

    TEST_ASSERT(cache_open_ctx(&ctx, dir, "127.0.0.1", 0u, "client-a") == AEGIS_OK);
    memset(&meta, 0, sizeof(meta));
    TEST_ASSERT(aegis_gen_uuid(meta.file_id) == AEGIS_OK);
    snprintf(meta.name, sizeof(meta.name), "report.txt");
    meta.version = 1;
    TEST_ASSERT(sha256_file(src, meta.sha256) == AEGIS_OK);
    meta.size_bytes = 26;

    TEST_ASSERT(cache_put_local(&ctx, &meta, src) == AEGIS_OK);
    state_set_online(&ctx, true, client_now_ms());

    TEST_ASSERT(cache_read_file(&ctx, "report.txt", dst, false, &used_cache, &is_stale) == AEGIS_OK);
    TEST_ASSERT(used_cache == true);
    TEST_ASSERT(is_stale == false);
    TEST_ASSERT(read_text_file(dst, buf, sizeof(buf)) == 0);
    TEST_ASSERT(strcmp(buf, "hello aegisfs venus cache!") == 0);

    cache_close_ctx(&ctx);
    return 0;
}

static int test_cache_sha256_tamper_rejected(void) {
    char dir[128];
    char src[256];
    char dst[256];
    client_ctx_t ctx;
    aegis_file_meta_t meta;
    aegis_cached_file_t entry;
    bool used_cache = false;
    bool is_stale = false;

    make_temp_dir(dir);
    snprintf(src, sizeof(src), "%s/src.txt", dir);
    snprintf(dst, sizeof(dst), "%s/dst.txt", dir);
    TEST_ASSERT(write_text_file(src, "integrity-check-payload") == 0);

    TEST_ASSERT(cache_open_ctx(&ctx, dir, "127.0.0.1", 0u, "client-a") == AEGIS_OK);
    memset(&meta, 0, sizeof(meta));
    TEST_ASSERT(aegis_gen_uuid(meta.file_id) == AEGIS_OK);
    snprintf(meta.name, sizeof(meta.name), "notes.txt");
    meta.version = 1;
    snprintf(meta.sha256, sizeof(meta.sha256),
             "0000000000000000000000000000000000000000000000000000000000000000");
    TEST_ASSERT(cache_put_local(&ctx, &meta, src) == ERR_SHA256_MISMATCH);

    TEST_ASSERT(sha256_file(src, meta.sha256) == AEGIS_OK);
    TEST_ASSERT(cache_put_local(&ctx, &meta, src) == AEGIS_OK);
    TEST_ASSERT(cache_get_entry(&ctx, "notes.txt", &entry) == AEGIS_OK);

    /* Corrupt cached file on disk and verify offline read rejects tampered bytes. */
    TEST_ASSERT(write_text_file(entry.local_path, "TAMPERED!") == 0);
    state_set_online(&ctx, false, client_now_ms());
    TEST_ASSERT(cache_read_file(&ctx, "notes.txt", dst, false, &used_cache, &is_stale) == ERR_SHA256_MISMATCH);

    cache_close_ctx(&ctx);
    return 0;
}

static int test_cache_invalidation_and_base_version(void) {
    char dir[128];
    char src[256];
    client_ctx_t ctx;
    aegis_file_meta_t meta;
    aegis_cached_file_t entry;
    int64_t ver = -1;

    make_temp_dir(dir);
    snprintf(src, sizeof(src), "%s/src.txt", dir);
    TEST_ASSERT(write_text_file(src, "version-one") == 0);

    TEST_ASSERT(cache_open_ctx(&ctx, dir, "127.0.0.1", 0u, "client-b") == AEGIS_OK);
    TEST_ASSERT(cache_get_base_version(&ctx, "missing.txt", &ver) == AEGIS_OK);
    TEST_ASSERT(ver == 0);

    memset(&meta, 0, sizeof(meta));
    TEST_ASSERT(aegis_gen_uuid(meta.file_id) == AEGIS_OK);
    snprintf(meta.name, sizeof(meta.name), "spec.txt");
    meta.version = 1;
    TEST_ASSERT(sha256_file(src, meta.sha256) == AEGIS_OK);
    TEST_ASSERT(cache_put_local(&ctx, &meta, src) == AEGIS_OK);

    TEST_ASSERT(cache_get_base_version(&ctx, "spec.txt", &ver) == AEGIS_OK);
    TEST_ASSERT(ver == 1);

    TEST_ASSERT(cache_invalidate_by_id(&ctx, meta.file_id, 2) == AEGIS_OK);
    TEST_ASSERT(cache_get_entry(&ctx, "spec.txt", &entry) == AEGIS_OK);
    TEST_ASSERT(entry.cache_state == CACHE_STATE_INVALIDATED);

    cache_close_ctx(&ctx);
    return 0;
}

static int test_offline_stale_read_and_uncached_error(void) {
    char dir[128];
    char src[256];
    char dst[256];
    char buf[128];
    client_ctx_t ctx;
    aegis_file_meta_t meta;
    bool used_cache = false;
    bool is_stale = false;

    make_temp_dir(dir);
    snprintf(src, sizeof(src), "%s/src.txt", dir);
    snprintf(dst, sizeof(dst), "%s/dst.txt", dir);
    TEST_ASSERT(write_text_file(src, "offline-cached-ok") == 0);

    TEST_ASSERT(cache_open_ctx(&ctx, dir, "127.0.0.1", 0u, "client-a") == AEGIS_OK);
    memset(&meta, 0, sizeof(meta));
    TEST_ASSERT(aegis_gen_uuid(meta.file_id) == AEGIS_OK);
    snprintf(meta.name, sizeof(meta.name), "cached.txt");
    meta.version = 1;
    TEST_ASSERT(sha256_file(src, meta.sha256) == AEGIS_OK);
    TEST_ASSERT(cache_put_local(&ctx, &meta, src) == AEGIS_OK);

    state_set_online(&ctx, true, client_now_ms());
    state_set_online(&ctx, false, client_now_ms());

    TEST_ASSERT(cache_read_file(&ctx, "cached.txt", dst, false, &used_cache, &is_stale) == AEGIS_OK);
    TEST_ASSERT(used_cache == true);
    TEST_ASSERT(is_stale == true);
    TEST_ASSERT(read_text_file(dst, buf, sizeof(buf)) == 0);
    TEST_ASSERT(strcmp(buf, "offline-cached-ok") == 0);

    TEST_ASSERT(cache_read_file(&ctx, "never_cached.txt", dst, false, &used_cache, &is_stale) == ERR_UNAVAILABLE_OFFLINE);

    cache_close_ctx(&ctx);
    return 0;
}

static int test_loopback_ping_download_poll_and_watch_push(void) {
    char srv_dir[128];
    char cli_dir[128];
    char dst[256];
    char buf[128];
    mock_server_t srv;
    struct sockaddr_in addr;
    socklen_t alen = (socklen_t)sizeof(addr);
    pthread_t srv_tid;
    client_ctx_t ctx;
    aegis_cached_file_t entry;
    bool used_cache = true;
    bool is_stale = true;

    make_temp_dir(srv_dir);
    make_temp_dir(cli_dir);
    memset(&srv, 0, sizeof(srv));
    TEST_ASSERT(aegis_gen_uuid(srv.file_id) == AEGIS_OK);
    snprintf(srv.file_name, sizeof(srv.file_name), "shared.txt");
    snprintf(srv.file_path, sizeof(srv.file_path), "%s/shared.txt", srv_dir);
    TEST_ASSERT(write_text_file(srv.file_path, "from-coordinator-rpc") == 0);
    TEST_ASSERT(sha256_file(srv.file_path, srv.file_sha) == AEGIS_OK);
    srv.file_size       = 20;
    srv.server_version  = 1;
    srv.send_watch_push = true;

    srv.listen_fd = open_ephemeral_loopback_listener();
    TEST_ASSERT(srv.listen_fd >= 0);
    TEST_ASSERT(getsockname(srv.listen_fd, (struct sockaddr *)&addr, &alen) == 0);
    srv.port    = ntohs(addr.sin_port);
    srv.running = 1;

    TEST_ASSERT(pthread_create(&srv_tid, NULL, mock_server_thread, &srv) == 0);

    TEST_ASSERT(cache_open_ctx(&ctx, cli_dir, "127.0.0.1", srv.port, "client-b") == AEGIS_OK);
    TEST_ASSERT(state_ping_once(&ctx) == AEGIS_OK);
    TEST_ASSERT(state_is_online(&ctx) == true);

    /* Cold download via RPC. */
    snprintf(dst, sizeof(dst), "%s/out1.txt", cli_dir);
    TEST_ASSERT(cache_read_file(&ctx, "shared.txt", dst, false, &used_cache, &is_stale) == AEGIS_OK);
    TEST_ASSERT(used_cache == false);
    TEST_ASSERT(is_stale == false);
    TEST_ASSERT(read_text_file(dst, buf, sizeof(buf)) == 0);
    TEST_ASSERT(strcmp(buf, "from-coordinator-rpc") == 0);

    /* Warm cache hit on second read. */
    snprintf(dst, sizeof(dst), "%s/out2.txt", cli_dir);
    TEST_ASSERT(cache_read_file(&ctx, "shared.txt", dst, false, &used_cache, &is_stale) == AEGIS_OK);
    TEST_ASSERT(used_cache == true);

    /* Polling detects server version bump v1 -> v2 and invalidates cache. */
    srv.server_version = 2;
    TEST_ASSERT(state_poll_versions_once(&ctx) == AEGIS_OK);
    TEST_ASSERT(cache_get_entry(&ctx, "shared.txt", &entry) == AEGIS_OK);
    TEST_ASSERT(entry.cache_state == CACHE_STATE_INVALIDATED);

    /* Direct OP_EVENT_PUSH handler test for v3. */
    rpc_event_push_t push;
    memset(&push, 0, sizeof(push));
    push.event_type = (uint8_t)EVENT_FILE_UPDATED;
    aegis_file_meta_t m;
    memset(&m, 0, sizeof(m));
    snprintf(m.file_id, sizeof(m.file_id), "%s", srv.file_id);
    m.version = 3;
    client_meta_to_wire(&m, &push.file);
    TEST_ASSERT(state_handle_event_push(&ctx, &push) == AEGIS_OK);

    /* Closing mock server causes state_ping_once to transition ONLINE -> OFFLINE. */
    srv.running = 0;
    shutdown(srv.listen_fd, SHUT_RDWR);
    close(srv.listen_fd);
    pthread_join(srv_tid, NULL);

    TEST_ASSERT(state_ping_once(&ctx) != AEGIS_OK);
    TEST_ASSERT(state_is_online(&ctx) == false);

    cache_close_ctx(&ctx);
    return 0;
}

int main(void) {
    net_ignore_sigpipe();
    aegis_log_set_level(AEGIS_LOG_LVL_WARN);

    if (test_cache_init_put_and_warm_hit() != 0) return 1;
    if (test_cache_sha256_tamper_rejected() != 0) return 1;
    if (test_cache_invalidation_and_base_version() != 0) return 1;
    if (test_offline_stale_read_and_uncached_error() != 0) return 1;
    if (test_loopback_ping_download_poll_and_watch_push() != 0) return 1;

    printf("ALL test_cache TESTS PASSED\n");
    return 0;
}
