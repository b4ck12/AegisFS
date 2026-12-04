#include "aegis_coord_internal.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static int open_storage(coord_ctx_t *ctx, const char *host, uint16_t port, aegis_conn_t *conn) {
    int fd = net_connect(host, port, 3000);
    if (fd < 0) return ERR_NET_TIMEOUT;
    int rc = net_conn_init(conn, fd, NULL, false, 3000);
    if (rc != AEGIS_OK || !ctx->cfg.auth_token[0]) return rc;
    rpc_auth_handshake_t auth = {0};
    memcpy(auth.token, ctx->cfg.auth_token, sizeof(auth.token));
    memcpy(auth.client_id, "coordinator", sizeof("coordinator"));
    rc = net_send_frame(conn, OP_AUTH_HANDSHAKE, 1, AEGIS_OK, &auth, sizeof(auth));
    if (rc == AEGIS_OK) {
        aegis_proto_hdr_t hdr;
        void *payload = NULL;
        rc = net_recv_frame(conn, &hdr, &payload, 0);
        free(payload);
        if (rc == AEGIS_OK && (hdr.msg_type != OP_AUTH_HANDSHAKE || hdr.status_code != 0))
            rc = ERR_UNAUTHORIZED;
    }
    return rc;
}

int repl_put_node(coord_ctx_t *ctx, const aegis_node_info_t *node, const char *key,
                  const char *path, const char *expected) {
    struct stat st;
    rpc_put_file_start_t put = {0};
    aegis_conn_t conn = {.fd = -1};
    aegis_proto_hdr_t hdr;
    char sent[AEGIS_SHA256_HEX];
    void *ack = NULL;
    if (strlen(key) >= sizeof(put.storage_key) || strlen(expected) != 64 ||
        stat(path, &st) || st.st_size < 0 || st.st_size > AEGIS_MAX_FILE_SIZE)
        return ERR_INVALID_ARG;
    memcpy(put.storage_key, key, strlen(key) + 1);
    memcpy(put.expected_sha256, expected, sizeof(put.expected_sha256));
    put.total_size = (int64_t)aegis_htonll((uint64_t)st.st_size);
    int rc = open_storage(ctx, node->host, node->port, &conn);
    if (rc == AEGIS_OK)
        rc = net_send_frame(&conn, OP_PUT_FILE_START, 2, AEGIS_OK, &put, sizeof(put));
    if (rc == AEGIS_OK) rc = net_send_file_stream(&conn, path, sent);
    if (rc == AEGIS_OK) rc = net_recv_frame(&conn, &hdr, &ack, sizeof(sent));
    if (rc == AEGIS_OK && (hdr.msg_type != OP_PUT_FILE_START || hdr.request_id != 2 ||
            hdr.status_code != AEGIS_OK || hdr.payload_len != sizeof(sent) ||
            memcmp(ack, expected, sizeof(sent)) || strcmp(sent, expected)))
        rc = ERR_REPLICA_FAILED;
    free(ack);
    if (conn.fd >= 0) net_conn_close(&conn);
    return rc;
}

int repl_write_rf2(coord_ctx_t *ctx, const char *key, const char *path, const char *expected,
                   char out_node_ids[2][32]) {
    aegis_node_info_t *nodes = NULL;
    size_t count = 0, healthy = 0, stored = 0;
    const aegis_node_info_t *first_replica = NULL;
    char ids[2][32] = {{0}};
    if (!ctx || !key || !path || !expected || !out_node_ids) return ERR_INVALID_ARG;
    int rc = coord_db_list_nodes(ctx, &nodes, &count);
    if (rc != AEGIS_OK) return rc;
    for (size_t i = 0; i < count; ++i) {
        if (nodes[i].status == AEGIS_NODE_ONLINE) ++healthy;
    }
    if (healthy < 2) {
        free(nodes);
        return ERR_NO_HEALTHY_STORAGE;
    }
    for (size_t i = 0; i < count && stored < 2; ++i) {
        if (nodes[i].status != AEGIS_NODE_ONLINE) continue;
        if (first_replica && nodes[i].port == first_replica->port &&
            strcmp(nodes[i].host, first_replica->host) == 0)
            continue;
        if (repl_put_node(ctx, &nodes[i], key, path, expected) == AEGIS_OK) {
            if (stored == 0) first_replica = &nodes[i];
            memcpy(ids[stored++], nodes[i].node_id, sizeof(ids[0]));
        }
    }
    free(nodes);
    if (stored != 2) return ERR_REPLICA_FAILED;
    memcpy(out_node_ids, ids, sizeof(ids));
    return AEGIS_OK;
}

int repl_fetch_verified(coord_ctx_t *ctx, const char *id, int64_t version, const char *expected,
                        const char *tmp) {
    aegis_replica_info_t replicas[4];
    size_t count = 0;
    int rc = coord_db_get_replicas(ctx, id, version, replicas, 4, &count);
    if (rc != AEGIS_OK) return rc;
    rc = ERR_NO_HEALTHY_STORAGE;
    for (size_t i = 0; i < count; ++i) {
        aegis_conn_t conn = {.fd = -1};
        rpc_storage_key_req_t get = {0};
        char hash[AEGIS_SHA256_HEX];
        if (replicas[i].node_status != AEGIS_NODE_ONLINE) continue;
        memcpy(get.storage_key, replicas[i].storage_key, sizeof(get.storage_key));
        rc = open_storage(ctx, replicas[i].host, replicas[i].port, &conn);
        if (rc == AEGIS_OK) rc = net_send_frame(&conn, OP_GET_FILE, 2, 0, &get, sizeof(get));
        if (rc == AEGIS_OK) rc = net_recv_file_stream(&conn, tmp, -1, hash);
        if (conn.fd >= 0) net_conn_close(&conn);
        if (rc == AEGIS_OK && strcmp(hash, expected)) rc = ERR_SHA256_MISMATCH;
        if (rc == AEGIS_OK) break;
    }
    return rc;
}

int repl_read_failover(coord_ctx_t *ctx, const char *id, int64_t version, const char *expected,
                       aegis_conn_t *client) {
    char tmp[PATH_MAX], hash[AEGIS_SHA256_HEX];
    if (!ctx || !id || !expected || !client) return ERR_INVALID_ARG;
    int n = snprintf(tmp, sizeof(tmp), "%s/read-XXXXXX", ctx->tmp_dir);
    if (n < 0 || n >= PATH_MAX) return ERR_INVALID_ARG;
    int fd = mkstemp(tmp);
    if (fd < 0) return ERR_DISK_IO;
    int rc = close(fd) == 0 ? repl_fetch_verified(ctx, id, version, expected, tmp) : ERR_DISK_IO;
    if (rc == AEGIS_OK) rc = net_send_file_stream(client, tmp, hash);
    if (unlink(tmp) != 0) return ERR_DISK_IO;
    return rc;
}
