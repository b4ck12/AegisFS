#include "aegis_common.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

int disk_validate_key(const char *key);
int disk_receive_object(aegis_conn_t *, const char *, const char *, int64_t, const char *, char *);
static aegis_config_t cfg;
static const char *root, *node, *advertised, *coord;
static uint16_t port, coord_port;
static SSL_CTX *hb_tls;
static volatile sig_atomic_t stopping;

static const char *env_value(const char *name, const char *fallback) {
    const char *value = getenv(name);
    return value && *value ? value : fallback;
}

static int parse_port(const char *value) {
    char *end;
    long p = strtol(value, &end, 10);
    return *end || p < 1 || p > 65535 ? 0 : (int)p;
}

static void stop_node(int sig) { (void)sig; stopping = 1; }

static int object_path(const char *key, char path[PATH_MAX]) {
    if (disk_validate_key(key) != AEGIS_OK) return ERR_INVALID_ARG;
    int n = snprintf(path, PATH_MAX, "%s/objects/%s.dat", root, key);
    return n < 0 || n >= PATH_MAX ? ERR_INVALID_ARG : AEGIS_OK;
}

static void serve(void *arg) {
    int fd = *(int *)arg;
    free(arg);
    aegis_conn_t conn;
    aegis_proto_hdr_t h;
    void *p = NULL;
    char hash[AEGIS_SHA256_HEX], path[PATH_MAX];
    int rc = net_conn_init(&conn, fd, NULL, true, 3000);
    if (rc != AEGIS_OK) goto cleanup;
    rc = net_recv_frame(&conn, &h, &p, sizeof(rpc_auth_handshake_t));
    if (rc != AEGIS_OK) goto cleanup;
    if (h.msg_type == OP_AUTH_HANDSHAKE) {
        rpc_auth_handshake_t *auth = p;
        rc = h.payload_len == sizeof(*auth) && memchr(auth->token, 0, sizeof(auth->token))
             ? auth_verify_handshake(cfg.auth_token, auth->token) : ERR_INVALID_ARG;
        if (net_send_frame(&conn, OP_AUTH_HANDSHAKE, h.request_id, rc, NULL, 0) || rc) goto cleanup;
        free(p);
        p = NULL;
        if (net_recv_frame(&conn, &h, &p, sizeof(rpc_put_file_start_t))) goto cleanup;
    } else if (cfg.auth_token[0]) goto cleanup;
    rc = ERR_INVALID_ARG;
    if (h.msg_type == OP_PUT_FILE_START && h.payload_len == sizeof(rpc_put_file_start_t)) {
        rpc_put_file_start_t *put = p;
        if (strnlen(put->expected_sha256, sizeof(put->expected_sha256)) == 64)
            rc = disk_receive_object(&conn, root, put->storage_key,
                    (int64_t)aegis_ntohll((uint64_t)put->total_size), put->expected_sha256, hash);
    } else if (h.payload_len == sizeof(rpc_storage_key_req_t) &&
               object_path(((rpc_storage_key_req_t *)p)->storage_key, path) == AEGIS_OK) {
        if (h.msg_type == OP_GET_FILE) {
            rc = net_send_file_stream(&conn, path, hash);
            if (rc == AEGIS_OK) goto cleanup;
        } else if (h.msg_type == OP_DELETE_FILE) {
            rc = unlink(path) == 0 || errno == ENOENT ? AEGIS_OK : ERR_DISK_IO;
        }
    }
    bool ack = h.msg_type == OP_PUT_FILE_START && rc == AEGIS_OK;
    if (net_send_frame(&conn, h.msg_type, h.request_id, rc, ack ? hash : NULL,
                       ack ? sizeof(hash) : 0)) AEGIS_LOG_WARN("Storage reply failed");
cleanup:
    free(p);
    net_conn_close(&conn);
}

static int heartbeat(bool inventory) {
    rpc_storage_hb_t hb = {0};
    struct statvfs fs;
    char dirpath[PATH_MAX];
    size_t count = 0, used = sizeof(hb);
    unsigned char *msg = malloc(used);
    DIR *dir = NULL;
    aegis_conn_t conn = {.fd = -1};
    void *reply = NULL;
    int rc = ERR_DISK_IO;
    if (!msg || statvfs(root, &fs)) goto cleanup;
    if (inventory) {
        int n = snprintf(dirpath, sizeof(dirpath), "%s/objects", root);
        if (n < 0 || n >= PATH_MAX || !(dir = opendir(dirpath))) goto cleanup;
        for (;;) {
            errno = 0;
            struct dirent *entry = readdir(dir);
            if (!entry) { if (errno) goto cleanup; break; }
            size_t len = strlen(entry->d_name);
            if (len <= 4 || len - 4 >= AEGIS_STORAGE_KEY_LEN ||
                strcmp(entry->d_name + len - 4, ".dat")) continue;
            char key[AEGIS_STORAGE_KEY_LEN] = {0};
            memcpy(key, entry->d_name, len - 4);
            if (disk_validate_key(key)) continue;
            if (used + sizeof(key) > 2u * 1024u * 1024u) goto cleanup;
            unsigned char *next = realloc(msg, used + sizeof(key));
            if (!next) goto cleanup;
            msg = next;
            memcpy(msg + used, key, sizeof(key));
            used += sizeof(key);
            ++count;
        }
    }
    memcpy(hb.node_id, node, strlen(node) + 1);
    memcpy(hb.address, advertised, strlen(advertised) + 1);
    hb.port = htons(port);
    hb.free_bytes = aegis_htonll((uint64_t)fs.f_bavail * fs.f_frsize);
    hb.key_count = htonl((uint32_t)count);
    memcpy(msg, &hb, sizeof(hb));
    int fd = net_connect(coord, coord_port, 3000);
    if (fd < 0 || net_conn_init(&conn, fd, hb_tls, false, 3000)) goto cleanup;
    aegis_proto_hdr_t h;
    if (cfg.auth_token[0]) {
        rpc_auth_handshake_t auth = {0};
        memcpy(auth.token, cfg.auth_token, sizeof(auth.token));
        memcpy(auth.client_id, node, strlen(node) + 1);
        if (net_send_frame(&conn, OP_AUTH_HANDSHAKE, 1, 0, &auth, sizeof(auth)) ||
            net_recv_frame(&conn, &h, &reply, 0) || h.status_code || h.msg_type != OP_AUTH_HANDSHAKE)
            goto cleanup;
    }
    if (net_send_frame(&conn, OP_STORAGE_HB, 0, 0, msg, (uint32_t)used) ||
        net_recv_frame(&conn, &h, &reply, (uint32_t)used) || h.status_code ||
        h.msg_type != OP_STORAGE_HB_RESP || h.payload_len < sizeof(rpc_storage_hb_resp_t)) goto cleanup;
    size_t deletes = ntohl(((rpc_storage_hb_resp_t *)reply)->delete_count);
    if (deletes > count || h.payload_len != sizeof(rpc_storage_hb_resp_t) + deletes * AEGIS_STORAGE_KEY_LEN)
        goto cleanup;
    for (size_t i = 0; i < deletes; ++i) {
        const char *key = (char *)reply + sizeof(rpc_storage_hb_resp_t) + i * AEGIS_STORAGE_KEY_LEN;
        char path[PATH_MAX];
        if (object_path(key, path) || (unlink(path) && errno != ENOENT)) goto cleanup;
    }
    rc = AEGIS_OK;
cleanup:
    if (dir && closedir(dir)) rc = ERR_DISK_IO;
    if (conn.fd >= 0) net_conn_close(&conn);
    free(reply);
    free(msg);
    return rc;
}

static void *send_heartbeats(void *arg) {
    (void)arg;
    bool inventory = true;
    while (!stopping) {
        inventory = heartbeat(inventory) != AEGIS_OK;
        for (int i = 0; i < 3 && !stopping; ++i) sleep(1);
    }
    return NULL;
}

int main(void) {
    if (aegis_load_config(&cfg)) return EXIT_FAILURE;
    node = env_value("AEGIS_NODE_ID", "storage-1");
    advertised = env_value("AEGIS_STORAGE_HOST", node);
    coord = env_value("AEGIS_COORD_HOST", "127.0.0.1");
    root = env_value("AEGIS_DATA_DIR", "./data");
    port = (uint16_t)parse_port(env_value("AEGIS_STORAGE_PORT", "9101"));
    coord_port = (uint16_t)parse_port(env_value("AEGIS_COORD_PORT", "9000"));
    if (!port || !coord_port || strlen(node) >= sizeof(((rpc_storage_hb_t *)0)->node_id) ||
        strlen(advertised) >= AEGIS_MAX_HOST) return EXIT_FAILURE;
    const char *dirs[] = {"", "/objects", "/tmp"};
    for (size_t i = 0; i < 3; ++i) {
        char path[PATH_MAX];
        int n = snprintf(path, sizeof(path), "%s%s", root, dirs[i]);
        if (n < 0 || n >= PATH_MAX || (mkdir(path, 0700) && errno != EEXIST)) return EXIT_FAILURE;
    }
    net_ignore_sigpipe();
    if (signal(SIGTERM, stop_node) == SIG_ERR || signal(SIGINT, stop_node) == SIG_ERR) return EXIT_FAILURE;
    if (cfg.tls_enabled && !(hb_tls = net_tls_client_ctx(cfg.tls_ca_path))) return EXIT_FAILURE;
    int fd = net_listen(cfg.bind_ip, port, 64);
    aegis_pool_t *pool = pool_create(8, 64);
    pthread_t tid;
    int status = EXIT_FAILURE;
    if (fd < 0 || !pool || pthread_create(&tid, NULL, send_heartbeats, NULL)) goto cleanup;
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    while (!stopping) {
        int ready = poll(&pfd, 1, 500);
        if (ready < 0 && errno != EINTR) break;
        if (ready <= 0) continue;
        int client = accept(fd, NULL, NULL);
        if (client < 0) continue;
        int *arg = malloc(sizeof(*arg));
        if (arg) *arg = client;
        if (!arg || pool_submit(pool, serve, arg)) {
            free(arg);
            if (close(client)) AEGIS_LOG_WARN("Storage socket close failed");
        }
    }
    status = stopping ? EXIT_SUCCESS : EXIT_FAILURE;
    stopping = 1;
    if (pthread_join(tid, NULL)) status = EXIT_FAILURE;
cleanup:
    if (pool) pool_destroy(pool);
    if (fd >= 0 && close(fd)) status = EXIT_FAILURE;
    SSL_CTX_free(hb_tls);
    return status;
}
