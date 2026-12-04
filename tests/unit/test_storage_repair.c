#include "aegis_coord_internal.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

int disk_validate_key(const char *key);
int disk_receive_object(aegis_conn_t *conn, const char *dir, const char *key,
                        int64_t size, const char *expected, char hash[AEGIS_SHA256_HEX]);

static const char key[] = "a58d9850-1000-4000-a000-100000000001_v1";

static void put(const char *root, const char *source, const char *bytes,
                const char *expected, int result) {
    aegis_conn_t sender = {0}, receiver = {0};
    char sent[AEGIS_SHA256_HEX], received[AEGIS_SHA256_HEX];
    int pair[2];
    FILE *fp = fopen(source, "wb");
    assert(fp);
    assert(fwrite(bytes, 1, strlen(bytes), fp) == strlen(bytes));
    assert(fclose(fp) == 0);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(net_conn_init(&sender, pair[0], NULL, false, 2000) == AEGIS_OK);
    assert(net_conn_init(&receiver, pair[1], NULL, false, 2000) == AEGIS_OK);
    assert(net_send_file_stream(&sender, source, sent) == AEGIS_OK);
    assert(disk_receive_object(&receiver, root, key, (int64_t)strlen(bytes),
                               expected ? expected : sent, received) == result);
    net_conn_close(&sender);
    net_conn_close(&receiver);
}

static void test_heartbeat_timeout(void) {
    coord_ctx_t ctx = {0};
    rpc_storage_hb_t hb = {0};
    aegis_conn_t coord, storage;
    aegis_proto_hdr_t hdr;
    void *reply = NULL;
    size_t count = 0, marked = 0;
    aegis_node_info_t *nodes = NULL;
    int pair[2];
    assert(pthread_mutex_init(&ctx.db_mutex, NULL) == 0);
    assert(coord_db_open(&ctx, ":memory:") == AEGIS_OK);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(net_conn_init(&coord, pair[0], NULL, false, 2000) == AEGIS_OK);
    assert(net_conn_init(&storage, pair[1], NULL, false, 2000) == AEGIS_OK);
    memcpy(hb.node_id, "storage-1", sizeof("storage-1"));
    memcpy(hb.address, "localhost", sizeof("localhost"));
    hb.port = 9101;
    hb.free_bytes = 100000000;
    char malformed[AEGIS_STORAGE_KEY_LEN];
    memset(malformed, 'x', sizeof(malformed));
    hb.key_count = 1;
    assert(repair_handle_heartbeat(&ctx, &hb, malformed, &coord) == ERR_INVALID_ARG);
    hb.key_count = 0;
    memcpy(coord.peer_id, "storage-2", sizeof("storage-2"));
    assert(repair_handle_heartbeat(&ctx, &hb, NULL, &coord) == ERR_INVALID_ARG);
    assert(coord_db_list_nodes(&ctx, &nodes, &count) == AEGIS_OK && count == 0);
    free(nodes);
    coord.peer_id[0] = 0;
    assert(repair_handle_heartbeat(&ctx, &hb, NULL, &coord) == AEGIS_OK);
    assert(net_recv_frame(&storage, &hdr, &reply, sizeof(rpc_storage_hb_resp_t)) == AEGIS_OK);
    assert(hdr.msg_type == OP_STORAGE_HB_RESP && hdr.status_code == AEGIS_OK);
    free(reply);
    assert(coord_db_list_nodes(&ctx, &nodes, &count) == AEGIS_OK && count == 1);
    assert(nodes[0].status == AEGIS_NODE_ONLINE && nodes[0].port == hb.port);
    int64_t seen = nodes[0].last_seen_ms;
    free(nodes);
    assert(coord_db_mark_stale_nodes_offline(&ctx, seen, &marked) == AEGIS_OK && !marked);
    assert(coord_db_mark_stale_nodes_offline(&ctx, seen + 1, &marked) == AEGIS_OK && marked == 1);
    char ids[2][32] = {{0}};
    assert(repl_write_rf2(&ctx, key, "unused", "unused", ids) == ERR_NO_HEALTHY_STORAGE);
    net_conn_close(&coord);
    net_conn_close(&storage);
    coord_db_close(&ctx);
    assert(pthread_mutex_destroy(&ctx.db_mutex) == 0);
}

struct read_peer {
    int listen_fd;
    uint16_t port;
    const char *path;
    pthread_t thread;
};

static void *serve_object(void *arg) {
    struct read_peer *peer = arg;
    int fd = accept(peer->listen_fd, NULL, NULL);
    assert(fd >= 0);
    aegis_conn_t conn;
    aegis_proto_hdr_t hdr;
    void *request = NULL;
    char sha[AEGIS_SHA256_HEX];
    assert(net_conn_init(&conn, fd, NULL, true, 2000) == AEGIS_OK);
    assert(net_recv_frame(&conn, &hdr, &request, sizeof(rpc_storage_key_req_t)) == AEGIS_OK);
    assert(hdr.msg_type == OP_GET_FILE && hdr.payload_len == sizeof(rpc_storage_key_req_t));
    assert(strcmp(((rpc_storage_key_req_t *)request)->storage_key, key) == 0);
    free(request);
    assert(net_send_file_stream(&conn, peer->path, sha) == AEGIS_OK);
    net_conn_close(&conn);
    return NULL;
}

static void test_read_failover(const char *root, const char *bad, const char *good,
                               const char *expected) {
    coord_ctx_t ctx = {0};
    struct read_peer peers[2] = {{.path = bad}, {.path = good}};
    static const char file_id[] = "a58d9850-1000-4000-a000-100000000001";
    assert(pthread_mutex_init(&ctx.db_mutex, NULL) == 0);
    assert(coord_db_open(&ctx, ":memory:") == AEGIS_OK);
    assert(snprintf(ctx.tmp_dir, sizeof(ctx.tmp_dir), "%s", root) > 0);
    for (size_t i = 0; i < 2; ++i) {
        struct sockaddr_in addr = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        socklen_t size = sizeof(addr);
        peers[i].listen_fd = socket(AF_INET, SOCK_STREAM, 0);
        assert(peers[i].listen_fd >= 0);
        assert(bind(peers[i].listen_fd, (struct sockaddr *)&addr, size) == 0);
        assert(listen(peers[i].listen_fd, 1) == 0);
        assert(getsockname(peers[i].listen_fd, (struct sockaddr *)&addr, &size) == 0);
        peers[i].port = ntohs(addr.sin_port);
        const char *node = i ? "storage-2" : "storage-1";
        assert(coord_db_upsert_node(&ctx, node, "127.0.0.1", peers[i].port, 1000, 1) == AEGIS_OK);
        assert(coord_db_add_replica(&ctx, file_id, 1, node, key) == AEGIS_OK);
        assert(pthread_create(&peers[i].thread, NULL, serve_object, &peers[i]) == 0);
    }
    int pair[2];
    aegis_conn_t coord, client;
    char result[256], sha[AEGIS_SHA256_HEX];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(net_conn_init(&coord, pair[0], NULL, false, 2000) == AEGIS_OK);
    assert(net_conn_init(&client, pair[1], NULL, false, 2000) == AEGIS_OK);
    assert(repl_read_failover(&ctx, file_id, 1, expected, &coord) == AEGIS_OK);
    assert(snprintf(result, sizeof(result), "%s/downloaded", root) > 0);
    assert(net_recv_file_stream(&client, result, -1, sha) == AEGIS_OK && !strcmp(sha, expected));
    assert(unlink(result) == 0);
    net_conn_close(&coord);
    net_conn_close(&client);
    for (size_t i = 0; i < 2; ++i) {
        assert(pthread_join(peers[i].thread, NULL) == 0);
        assert(close(peers[i].listen_fd) == 0);
    }
    coord_db_close(&ctx);
    assert(pthread_mutex_destroy(&ctx.db_mutex) == 0);
}

int main(void) {
    test_heartbeat_timeout();
    char root[] = "/tmp/aegis-p6-XXXXXX";
    char tmp[128], objects[128], source[128], destination[256];
    char expected[AEGIS_SHA256_HEX], actual[AEGIS_SHA256_HEX];
    assert(disk_validate_key(key) == AEGIS_OK);
    assert(disk_validate_key("../etc/passwd") == ERR_INVALID_ARG);
    assert(disk_validate_key("a58d9850-1000-4000-a000-100000000001_v0") == ERR_INVALID_ARG);
    assert(mkdtemp(root));
    assert(snprintf(tmp, sizeof(tmp), "%s/tmp", root) > 0);
    assert(snprintf(objects, sizeof(objects), "%s/objects", root) > 0);
    assert(snprintf(source, sizeof(source), "%s/source", root) > 0);
    assert(snprintf(destination, sizeof(destination), "%s/%s.dat", objects, key) > 0);
    assert(mkdir(tmp, 0700) == 0 && mkdir(objects, 0700) == 0);
    put(root, source, "original", NULL, AEGIS_OK);
    assert(sha256_file(source, expected) == AEGIS_OK);
    put(root, source, "original", NULL, AEGIS_OK);
    put(root, source, "other", expected, ERR_SHA256_MISMATCH);
    put(root, source, "other", NULL, ERR_SHA256_MISMATCH);
    assert(sha256_file(destination, actual) == AEGIS_OK && strcmp(actual, expected) == 0);
    test_read_failover(root, source, destination, expected);
    assert(unlink(source) == 0 && unlink(destination) == 0);
    assert(rmdir(tmp) == 0 && rmdir(objects) == 0 && rmdir(root) == 0);
    puts("P6 disk, heartbeat and insufficient-replica tests passed");
    return 0;
}

/* The storage test target links P2 dispatch without P3. No subscribers are
 * registered in these tests, so an unexpected callback is a test failure. */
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
