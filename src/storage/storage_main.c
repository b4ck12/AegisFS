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

#define AEGIS_HB_SENTINEL_COMPLETE "__AEGIS_INVENTORY_COMPLETE__"
#define AEGIS_HB_SENTINEL_PARTIAL  "__AEGIS_INVENTORY_PARTIAL__"
#define AEGIS_HB_MAX_KEYS          32760u
#define AEGIS_HB_MAX_REAL_KEYS     32759u

int      disk_validate_key(const char *key);
uint64_t disk_get_publish_epoch(void);
int      disk_receive_object(aegis_conn_t *, const char *, const char *, int64_t,
                             const char *, char *);
int      disk_delete_object(const char *dir, const char *key);
int      disk_prune_object(const char *dir, const char *key,
                           uint64_t scan_epoch, bool *skipped_out);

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

static void stop_node(int sig) {
    (void)sig;
    stopping = 1;
}

static int install_signal_handlers(void) {
    struct sigaction sa;
    net_ignore_sigpipe();
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = stop_node;
    sigemptyset(&sa.sa_mask);
    /* Omit SA_RESTART so poll() wakes immediately on SIGINT/SIGTERM. */
    sa.sa_flags = 0;
    if (sigaction(SIGTERM, &sa, NULL) != 0 || sigaction(SIGINT, &sa, NULL) != 0) {
        return ERR_DISK_IO;
    }
    return AEGIS_OK;
}

static int ensure_dir_recursive(const char *dir_path) {
    char tmp[PATH_MAX];
    size_t len = 0;
    if (dir_path == NULL || dir_path[0] == '\0') {
        return ERR_INVALID_ARG;
    }
    len = strlen(dir_path);
    if (len >= sizeof(tmp)) {
        return ERR_INVALID_ARG;
    }
    memcpy(tmp, dir_path, len + 1u);
    if (len > 1u && tmp[len - 1u] == '/') {
        tmp[len - 1u] = '\0';
    }
    for (char *p = tmp + 1; *p != '\0'; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0700) != 0 && errno != EEXIST) {
                return ERR_DISK_IO;
            }
            *p = '/';
        }
    }
    if (mkdir(tmp, 0700) != 0 && errno != EEXIST) {
        return ERR_DISK_IO;
    }
    return AEGIS_OK;
}

static int object_path(const char *key, char path[PATH_MAX]) {
    if (disk_validate_key(key) != AEGIS_OK) {
        return ERR_INVALID_ARG;
    }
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

    memset(&conn, 0, sizeof(conn));
    memset(&h, 0, sizeof(h));
    conn.fd = -1;

    int rc = net_conn_init(&conn, fd, NULL, true, 3000);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    rc = net_recv_frame(&conn, &h, &p, sizeof(rpc_auth_handshake_t));
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    if (h.msg_type == OP_AUTH_HANDSHAKE) {
        rpc_auth_handshake_t auth;
        memset(&auth, 0, sizeof(auth));
        if (h.payload_len == sizeof(auth) && p != NULL) {
            memcpy(&auth, p, sizeof(auth));
            rc = memchr(auth.token, 0, sizeof(auth.token)) != NULL
                     ? auth_verify_handshake(cfg.auth_token, auth.token)
                     : ERR_INVALID_ARG;
        } else {
            rc = ERR_INVALID_ARG;
        }
        if (net_send_frame(&conn, OP_AUTH_HANDSHAKE, h.request_id, rc, NULL, 0) != AEGIS_OK ||
            rc != AEGIS_OK) {
            goto cleanup;
        }
        free(p);
        p = NULL;
        memset(&h, 0, sizeof(h));
        if (net_recv_frame(&conn, &h, &p, sizeof(rpc_put_file_start_t)) != AEGIS_OK) {
            goto cleanup;
        }
    } else if (cfg.auth_token[0] != '\0') {
        goto cleanup;
    }

    rc = ERR_INVALID_ARG;
    if (h.msg_type == OP_PUT_FILE_START && h.payload_len == sizeof(rpc_put_file_start_t) &&
        p != NULL) {
        rpc_put_file_start_t put;
        memset(&put, 0, sizeof(put));
        memcpy(&put, p, sizeof(put));
        if (memchr(put.storage_key, 0, sizeof(put.storage_key)) != NULL &&
            strnlen(put.expected_sha256, sizeof(put.expected_sha256)) == 64u) {
            rc = disk_receive_object(&conn, root, put.storage_key,
                                     (int64_t)aegis_ntohll((uint64_t)put.total_size),
                                     put.expected_sha256, hash);
            AEGIS_LOG_INFO("RPC RX [storage=%s req=%llu] OP_PUT_FILE_START key=%s -> rc=%d",
                           node, (unsigned long long)h.request_id, put.storage_key, rc);
        }
    } else if (h.payload_len == sizeof(rpc_storage_key_req_t) && p != NULL) {
        rpc_storage_key_req_t req;
        memset(&req, 0, sizeof(req));
        memcpy(&req, p, sizeof(req));
        if (memchr(req.storage_key, 0, sizeof(req.storage_key)) != NULL) {
            if (h.msg_type == OP_GET_FILE) {
                if (object_path(req.storage_key, path) == AEGIS_OK) {
                    rc = net_send_file_stream(&conn, path, hash);
                    AEGIS_LOG_INFO("RPC RX [storage=%s req=%llu] OP_GET_FILE key=%s -> rc=%d",
                                   node, (unsigned long long)h.request_id, req.storage_key, rc);
                    if (rc == AEGIS_OK) {
                        goto cleanup;
                    }
                }
            } else if (h.msg_type == OP_DELETE_FILE) {
                rc = disk_delete_object(root, req.storage_key);
                AEGIS_LOG_INFO("RPC RX [storage=%s req=%llu] OP_DELETE_FILE key=%s -> rc=%d",
                               node, (unsigned long long)h.request_id, req.storage_key, rc);
            }
        }
    }

    bool ack = (h.msg_type == OP_PUT_FILE_START && rc == AEGIS_OK);
    if (net_send_frame(&conn, h.msg_type, h.request_id, rc,
                       ack ? hash : NULL, ack ? sizeof(hash) : 0u) != AEGIS_OK) {
        AEGIS_LOG_WARN("Storage reply failed");
    }

cleanup:
    free(p);
    net_conn_close(&conn);
}

static void populate_hb_header(rpc_storage_hb_t *hb, uint64_t free_bytes, size_t key_count) {
    memset(hb, 0, sizeof(*hb));
    snprintf(hb->node_id, sizeof(hb->node_id), "%s", node);
    snprintf(hb->address, sizeof(hb->address), "%s", advertised);
    hb->port = htons(port);
    hb->free_bytes = aegis_htonll(free_bytes);
    hb->key_count = htonl((uint32_t)key_count);
}

/* Opens a fresh Coordinator connection per batch so slow directory scans never
   trigger an idle-socket timeout on the Coordinator side. */
static int send_hb_batch(const void *msg, size_t used, size_t batch_keys,
                         uint64_t scan_epoch, bool *any_skipped_out) {
    aegis_conn_t conn;
    aegis_proto_hdr_t h;
    rpc_storage_hb_resp_t resp;
    void *reply = NULL;
    int rc = ERR_NET_TIMEOUT;

    memset(&conn, 0, sizeof(conn));
    memset(&h, 0, sizeof(h));
    memset(&resp, 0, sizeof(resp));
    conn.fd = -1;

    int fd = net_connect(coord, coord_port, 3000);
    if (fd < 0) {
        goto cleanup;
    }
    rc = net_conn_init(&conn, fd, hb_tls, false, 3000);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    if (cfg.auth_token[0] != '\0') {
        rpc_auth_handshake_t auth;
        memset(&auth, 0, sizeof(auth));
        memcpy(auth.token, cfg.auth_token, sizeof(auth.token));
        snprintf(auth.client_id, sizeof(auth.client_id), "%s", node);
        if (net_send_frame(&conn, OP_AUTH_HANDSHAKE, 1, AEGIS_OK, &auth, sizeof(auth)) != AEGIS_OK ||
            net_recv_frame(&conn, &h, &reply, 0) != AEGIS_OK ||
            h.status_code != AEGIS_OK || h.msg_type != OP_AUTH_HANDSHAKE) {
            rc = ERR_UNAUTHORIZED;
            goto cleanup;
        }
        free(reply);
        reply = NULL;
        memset(&h, 0, sizeof(h));
    }

    size_t max_resp = sizeof(rpc_storage_hb_resp_t) + batch_keys * AEGIS_STORAGE_KEY_LEN;
    if (net_send_frame(&conn, OP_STORAGE_HB, 0, AEGIS_OK, msg, (uint32_t)used) != AEGIS_OK ||
        net_recv_frame(&conn, &h, &reply, (uint32_t)max_resp) != AEGIS_OK ||
        h.status_code != AEGIS_OK || h.msg_type != OP_STORAGE_HB_RESP ||
        h.payload_len < sizeof(rpc_storage_hb_resp_t) || reply == NULL) {
        rc = ERR_NET_TIMEOUT;
        goto cleanup;
    }

    memcpy(&resp, reply, sizeof(resp));
    size_t deletes = ntohl(resp.delete_count);
    if (deletes > batch_keys ||
        h.payload_len != sizeof(rpc_storage_hb_resp_t) + deletes * AEGIS_STORAGE_KEY_LEN) {
        rc = ERR_INVALID_ARG;
        goto cleanup;
    }
    for (size_t i = 0; i < deletes; ++i) {
        const char *key = (const char *)reply + sizeof(rpc_storage_hb_resp_t) +
                          i * AEGIS_STORAGE_KEY_LEN;
        bool skipped = false;
        rc = disk_prune_object(root, key, scan_epoch, &skipped);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
        if (skipped && any_skipped_out != NULL) {
            *any_skipped_out = true;
        }
    }
    rc = AEGIS_OK;

cleanup:
    if (conn.fd >= 0) {
        net_conn_close(&conn);
    }
    free(reply);
    return rc;
}

static int append_slot(unsigned char **buf_io, size_t *cap_slots_io,
                       size_t index, const char *value) {
    if (index >= *cap_slots_io) {
        size_t new_cap = (*cap_slots_io == 0) ? 64u : (*cap_slots_io * 2u);
        if (new_cap > AEGIS_HB_MAX_KEYS) {
            new_cap = AEGIS_HB_MAX_KEYS;
        }
        if (index >= new_cap) {
            return ERR_INVALID_ARG;
        }
        size_t new_bytes = sizeof(rpc_storage_hb_t) + new_cap * AEGIS_STORAGE_KEY_LEN;
        unsigned char *next = realloc(*buf_io, new_bytes);
        if (next == NULL) {
            return ERR_DISK_IO;
        }
        *buf_io = next;
        *cap_slots_io = new_cap;
    }
    char *slot = (char *)(*buf_io + sizeof(rpc_storage_hb_t) + index * AEGIS_STORAGE_KEY_LEN);
    memset(slot, 0, AEGIS_STORAGE_KEY_LEN);
    snprintf(slot, AEGIS_STORAGE_KEY_LEN, "%s", value);
    return AEGIS_OK;
}

static int heartbeat(bool inventory, bool *recheck_inventory_out) {
    struct statvfs fs;
    char dirpath[PATH_MAX];
    unsigned char *msg = NULL;
    size_t cap_slots = 0;
    DIR *dir = NULL;
    int rc = ERR_DISK_IO;

    if (recheck_inventory_out != NULL) {
        *recheck_inventory_out = false;
    }
    if (statvfs(root, &fs) != 0) {
        return ERR_DISK_IO;
    }
    uint64_t free_bytes = (uint64_t)fs.f_bavail * (uint64_t)fs.f_frsize;

    if (!inventory) {
        rpc_storage_hb_t hb;
        populate_hb_header(&hb, free_bytes, 0);
        return send_hb_batch(&hb, sizeof(hb), 0, 0, NULL);
    }

    int n = snprintf(dirpath, sizeof(dirpath), "%s/objects", root);
    if (n < 0 || n >= PATH_MAX) {
        return ERR_INVALID_ARG;
    }

    /* Retry up to 3 times if concurrent local publishes change publish_epoch mid-scan.
       Paginate with PARTIAL sentinels when objects/ exceeds 2 MiB so heartbeats never deadlock. */
    for (int scan_try = 0; scan_try < 3; ++scan_try) {
        uint64_t scan_epoch = disk_get_publish_epoch();
        size_t count = 0;
        bool truncated = false;
        bool any_skipped = false;

        dir = opendir(dirpath);
        if (dir == NULL) {
            goto cleanup;
        }
        for (;;) {
            errno = 0;
            struct dirent *entry = readdir(dir);
            if (entry == NULL) {
                if (errno != 0) {
                    goto cleanup;
                }
                break;
            }
            size_t len = strlen(entry->d_name);
            if (len <= 4u || len - 4u >= AEGIS_STORAGE_KEY_LEN ||
                strcmp(entry->d_name + len - 4u, ".dat") != 0) {
                continue;
            }
            char key[AEGIS_STORAGE_KEY_LEN];
            memset(key, 0, sizeof(key));
            memcpy(key, entry->d_name, len - 4u);
            if (disk_validate_key(key) != AEGIS_OK) {
                continue;
            }

            if (count == AEGIS_HB_MAX_REAL_KEYS) {
                rpc_storage_hb_t hb;
                rc = append_slot(&msg, &cap_slots, count, AEGIS_HB_SENTINEL_PARTIAL);
                if (rc != AEGIS_OK) {
                    goto cleanup;
                }
                populate_hb_header(&hb, free_bytes, count + 1u);
                memcpy(msg, &hb, sizeof(hb));
                rc = send_hb_batch(msg, sizeof(hb) + (count + 1u) * AEGIS_STORAGE_KEY_LEN,
                                   count + 1u, scan_epoch, &any_skipped);
                if (rc != AEGIS_OK) {
                    goto cleanup;
                }
                truncated = true;
                count = 0;
            }

            rc = append_slot(&msg, &cap_slots, count, key);
            if (rc != AEGIS_OK) {
                goto cleanup;
            }
            ++count;
        }
        if (closedir(dir) != 0) {
            dir = NULL;
            rc = ERR_DISK_IO;
            goto cleanup;
        }
        dir = NULL;

        if (!truncated && disk_get_publish_epoch() != scan_epoch) {
            if (scan_try < 2) {
                continue;
            }
            truncated = true;
            if (recheck_inventory_out != NULL) {
                *recheck_inventory_out = true;
            }
        }

        const char *sentinel = truncated ? AEGIS_HB_SENTINEL_PARTIAL : AEGIS_HB_SENTINEL_COMPLETE;
        rc = append_slot(&msg, &cap_slots, count, sentinel);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
        rpc_storage_hb_t hb;
        populate_hb_header(&hb, free_bytes, count + 1u);
        memcpy(msg, &hb, sizeof(hb));
        rc = send_hb_batch(msg, sizeof(hb) + (count + 1u) * AEGIS_STORAGE_KEY_LEN,
                           count + 1u, scan_epoch, &any_skipped);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }
        if (any_skipped && recheck_inventory_out != NULL) {
            *recheck_inventory_out = true;
        }
        rc = AEGIS_OK;
        break;
    }

cleanup:
    if (dir != NULL && closedir(dir) != 0) {
        rc = ERR_DISK_IO;
    }
    free(msg);
    return rc;
}

static void *send_heartbeats(void *arg) {
    bool inventory = *(bool *)arg;
    if (!inventory) {
        for (int i = 0; i < 3 && !stopping; ++i) {
            sleep(1);
        }
    }
    while (!stopping) {
        bool recheck = false;
        if (heartbeat(inventory, &recheck) != AEGIS_OK || recheck) {
            inventory = true;
        } else {
            inventory = false;
        }
        for (int i = 0; i < 3 && !stopping; ++i) {
            sleep(1);
        }
    }
    return NULL;
}

int main(void) {
    if (aegis_load_config(&cfg) != AEGIS_OK) {
        return EXIT_FAILURE;
    }
    node = env_value("AEGIS_NODE_ID", "storage-1");
    advertised = env_value("AEGIS_STORAGE_HOST", node);
    coord = env_value("AEGIS_COORD_HOST", "127.0.0.1");
    root = env_value("AEGIS_DATA_DIR", "./data");
    port = (uint16_t)parse_port(env_value("AEGIS_STORAGE_PORT", "9101"));
    coord_port = (uint16_t)parse_port(env_value("AEGIS_COORD_PORT", "9000"));
    if (!port || !coord_port || strlen(node) >= sizeof(((rpc_storage_hb_t *)0)->node_id) ||
        strlen(advertised) >= AEGIS_MAX_HOST) {
        return EXIT_FAILURE;
    }

    const char *dirs[] = {"", "/objects", "/tmp"};
    for (size_t i = 0; i < 3u; ++i) {
        char path[PATH_MAX];
        int n = snprintf(path, sizeof(path), "%s%s", root, dirs[i]);
        if (n < 0 || n >= PATH_MAX || ensure_dir_recursive(path) != AEGIS_OK) {
            return EXIT_FAILURE;
        }
    }
    if (install_signal_handlers() != AEGIS_OK) {
        return EXIT_FAILURE;
    }
    if (cfg.tls_enabled) {
        hb_tls = net_tls_client_ctx(cfg.tls_ca_path);
        if (hb_tls == NULL) {
            return EXIT_FAILURE;
        }
    }

    /* Send startup inventory BEFORE accepting writes so a wiped/restarted volume
       cannot race reverse reconciliation against incoming OP_PUT_FILE_START RPCs. */
    bool startup_inventory_pending = true;
    bool recheck = false;
    if (!stopping && heartbeat(true, &recheck) == AEGIS_OK && !recheck) {
        startup_inventory_pending = false;
    }

    int fd = -1;
    aegis_pool_t *pool = NULL;
    pthread_t tid;
    bool hb_started = false;
    int status = EXIT_FAILURE;

    fd = net_listen(cfg.bind_ip, port, 64);
    pool = pool_create(8, 64);
    if (fd < 0 || pool == NULL ||
        pthread_create(&tid, NULL, send_heartbeats, &startup_inventory_pending) != 0) {
        goto cleanup;
    }
    hb_started = true;

    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = fd;
    pfd.events = POLLIN;
    while (!stopping) {
        int ready = poll(&pfd, 1, 500);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (ready == 0) {
            continue;
        }
        int client = accept(fd, NULL, NULL);
        if (client < 0) {
            continue;
        }
        int *arg = malloc(sizeof(*arg));
        if (arg != NULL) {
            *arg = client;
        }
        if (arg == NULL || pool_submit(pool, serve, arg) != AEGIS_OK) {
            free(arg);
            if (close(client) != 0) {
                AEGIS_LOG_WARN("Storage socket close failed");
            }
        }
    }
    status = stopping ? EXIT_SUCCESS : EXIT_FAILURE;

cleanup:
    stopping = 1;
    if (hb_started && pthread_join(tid, NULL) != 0) {
        status = EXIT_FAILURE;
    }
    if (pool != NULL) {
        pool_destroy(pool);
    }
    if (fd >= 0 && close(fd) != 0) {
        status = EXIT_FAILURE;
    }
    SSL_CTX_free(hb_tls);
    return status;
}
