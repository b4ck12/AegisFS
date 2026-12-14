#include "aegis_coord_internal.h"

#include <ctype.h>
#include <errno.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* Allow OP_STORAGE_HB startup scans carrying thousands of 64B keys up to 2 MiB. */
#define AEGIS_COORD_MAX_CTRL_PAYLOAD (2u * 1024u * 1024u)

static void lowercase_hex64(char s[AEGIS_SHA256_HEX]) {
    for (size_t i = 0; i < 64u && s[i] != '\0'; ++i) {
        s[i] = (char)tolower((unsigned char)s[i]);
    }
    s[AEGIS_SHA256_HEX - 1] = '\0';
}

static int handle_auth_handshake(coord_ctx_t *ctx, aegis_conn_t *conn,
                                 const aegis_proto_hdr_t *hdr, const void *payload,
                                 bool *authed_io) {
    rpc_auth_handshake_t hs;
    int rc = AEGIS_OK;

    if (hdr->payload_len != (uint32_t)sizeof(rpc_auth_handshake_t) || payload == NULL) {
        (void)net_send_frame(conn, (uint8_t)OP_AUTH_HANDSHAKE, hdr->request_id,
                             ERR_INVALID_ARG, NULL, 0u);
        return ERR_INVALID_ARG;
    }

    memset(&hs, 0, sizeof(hs));
    memcpy(&hs, payload, sizeof(hs));
    hs.token[sizeof(hs.token) - 1]         = '\0';
    hs.client_id[sizeof(hs.client_id) - 1] = '\0';

    rc = auth_verify_handshake(ctx->cfg.auth_token, hs.token);
    if (rc != AEGIS_OK) {
        AEGIS_LOG_WARN("Rejected unauthorized handshake from client_id='%s'", hs.client_id);
        (void)net_send_frame(conn, (uint8_t)OP_AUTH_HANDSHAKE, hdr->request_id,
                             ERR_UNAUTHORIZED, NULL, 0u);
        return ERR_UNAUTHORIZED;
    }

    if (hs.client_id[0] != '\0') {
        snprintf(conn->peer_id, sizeof(conn->peer_id), "%s", hs.client_id);
    }
    *authed_io = true;
    AEGIS_LOG_INFO("RPC RX [peer=%s req=%llu] OP_AUTH_HANDSHAKE -> AEGIS_OK",
                   conn->peer_id[0] != '\0' ? conn->peer_id : "anonymous",
                   (unsigned long long)hdr->request_id);

    return net_send_frame(conn, (uint8_t)OP_AUTH_HANDSHAKE, hdr->request_id,
                          AEGIS_OK, NULL, 0u);
}

static int handle_list_files(coord_ctx_t *ctx, aegis_conn_t *conn,
                             const aegis_proto_hdr_t *hdr) {
    aegis_file_meta_t *files = NULL;
    size_t count = 0;
    int rc = coord_db_list_files(ctx, &files, &count);

    if (rc != AEGIS_OK) {
        (void)net_send_frame(conn, (uint8_t)OP_LIST_FILES, hdr->request_id, rc, NULL, 0u);
        return AEGIS_OK;
    }

    if (count == 0) {
        free(files);
        return net_send_frame(conn, (uint8_t)OP_LIST_FILES, hdr->request_id,
                              AEGIS_OK, NULL, 0u);
    }

    if (count > (size_t)(UINT32_MAX / sizeof(aegis_file_meta_t))) {
        free(files);
        (void)net_send_frame(conn, (uint8_t)OP_LIST_FILES, hdr->request_id,
                             ERR_DB_IO, NULL, 0u);
        return AEGIS_OK;
    }

    for (size_t i = 0; i < count; ++i) {
        aegis_file_meta_t wire_meta;
        coord_meta_to_wire(&files[i], &wire_meta);
        files[i] = wire_meta;
    }

    rc = net_send_frame(conn, (uint8_t)OP_LIST_FILES, hdr->request_id,
                        AEGIS_OK, files, (uint32_t)(count * sizeof(aegis_file_meta_t)));
    free(files);
    return rc;
}

static int handle_get_version(coord_ctx_t *ctx, aegis_conn_t *conn,
                              const aegis_proto_hdr_t *hdr, const void *payload) {
    rpc_file_name_req_t req;
    aegis_file_meta_t meta;
    aegis_file_meta_t wire_meta;
    int rc = AEGIS_OK;

    if (hdr->payload_len != (uint32_t)sizeof(rpc_file_name_req_t) || payload == NULL) {
        (void)net_send_frame(conn, (uint8_t)OP_GET_VERSION, hdr->request_id,
                             ERR_INVALID_ARG, NULL, 0u);
        return ERR_INVALID_ARG;
    }

    memset(&req, 0, sizeof(req));
    memcpy(&req, payload, sizeof(req));
    req.name[sizeof(req.name) - 1] = '\0';

    rc = coord_db_get_file(ctx, req.name, &meta);
    if (rc != AEGIS_OK) {
        return net_send_frame(conn, (uint8_t)OP_GET_VERSION, hdr->request_id, rc, NULL, 0u);
    }

    coord_meta_to_wire(&meta, &wire_meta);
    return net_send_frame(conn, (uint8_t)OP_GET_VERSION, hdr->request_id,
                          AEGIS_OK, &wire_meta, (uint32_t)sizeof(wire_meta));
}

static int handle_upload_start(coord_ctx_t *ctx, aegis_conn_t *conn,
                               const aegis_proto_hdr_t *hdr, const void *payload) {
    rpc_upload_start_t req;
    rpc_upload_result_t res;
    rpc_upload_result_t wire_res;
    char stage_uuid[AEGIS_UUID_STR_LEN];
    char staged_path[384];
    char recv_sha256[AEGIS_SHA256_HEX];
    char target_file_id[AEGIS_UUID_STR_LEN];
    char storage_key[AEGIS_STORAGE_KEY_LEN];
    char replica_nodes[2][32];
    int64_t target_ver = 0;
    bool is_dedup = false;
    bool expect_conflict = false;
    bool staged_created = false;
    int rc = AEGIS_OK;

    memset(&res, 0, sizeof(res));
    memset(replica_nodes, 0, sizeof(replica_nodes));
    staged_path[0] = '\0';

    if (hdr->payload_len != (uint32_t)sizeof(rpc_upload_start_t) || payload == NULL) {
        (void)net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id,
                             ERR_INVALID_ARG, NULL, 0u);
        return ERR_INVALID_ARG;
    }

    coord_upload_start_from_wire((const rpc_upload_start_t *)payload, &req);
    lowercase_hex64(req.expected_sha256);

    if (req.client_id[0] == '\0' && conn->peer_id[0] != '\0') {
        snprintf(req.client_id, sizeof(req.client_id), "%s", conn->peer_id);
    }
    AEGIS_LOG_INFO("RPC RX [peer=%s req=%llu] OP_UPLOAD_START file='%s' base_ver=%lld size=%lld",
                   req.client_id[0] != '\0' ? req.client_id : "unknown",
                   (unsigned long long)hdr->request_id,
                   req.name, (long long)req.base_version, (long long)req.total_size);

    if (req.total_size < 0 || (uint64_t)req.total_size > (uint64_t)AEGIS_MAX_FILE_SIZE) {
        (void)net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id,
                             ERR_INVALID_ARG, NULL, 0u);
        return ERR_INVALID_ARG;
    }

    rc = aegis_gen_uuid(stage_uuid);
    if (rc != AEGIS_OK) {
        (void)net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id, rc, NULL, 0u);
        return rc;
    }

    snprintf(staged_path, sizeof(staged_path), "%s/upload_%s.tmp",
             ctx->tmp_dir[0] != '\0' ? ctx->tmp_dir : "/tmp", stage_uuid);

    /* Drain the client's OP_DATA_CHUNK + OP_DATA_END stream first so TCP framing remains
       synchronized even when operation_id deduplication or validation rejects the upload. */
    staged_created = true;
    rc = net_recv_file_stream(conn, staged_path, req.total_size, recv_sha256);
    if (rc != AEGIS_OK) {
        (void)net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id, rc, NULL, 0u);
        goto cleanup;
    }

    if (memcmp(recv_sha256, req.expected_sha256, 64u) != 0) {
        rc = ERR_SHA256_MISMATCH;
        (void)net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id, rc, NULL, 0u);
        goto cleanup;
    }

    rc = coord_db_prepare_upload(ctx, &req, &is_dedup, &res,
                                 target_file_id, &target_ver, &expect_conflict);
    if (rc != AEGIS_OK) {
        (void)net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id, rc, NULL, 0u);
        rc = AEGIS_OK;
        goto cleanup;
    }

    if (is_dedup) {
        AEGIS_LOG_INFO("RPC TX [peer=%s req=%llu] OP_UPLOAD_RESULT status=DEDUP file='%s' v%lld",
                       req.client_id[0] != '\0' ? req.client_id : "unknown",
                       (unsigned long long)hdr->request_id,
                       res.committed_file.name, (long long)res.committed_file.version);
        coord_upload_result_to_wire(&res, &wire_res);
        rc = net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id,
                            AEGIS_OK, &wire_res, (uint32_t)sizeof(wire_res));
        goto cleanup;
    }

    /* Replicate to RF=2 Storage Nodes outside all mutexes, retrying once with a fresh
       conflict UUID if a concurrent online upload raced ahead during network I/O. */
    for (int attempt = 0; attempt < 2; ++attempt) {
        int n = snprintf(storage_key, sizeof(storage_key), "%s_v%lld",
                         target_file_id, (long long)target_ver);
        if (n <= 0 || (size_t)n >= sizeof(storage_key)) {
            rc = ERR_INVALID_ARG;
            break;
        }

        memset(replica_nodes, 0, sizeof(replica_nodes));
        rc = repl_write_rf2(ctx, storage_key, staged_path, req.expected_sha256, replica_nodes);
        if (rc != AEGIS_OK) {
            break;
        }

        rc = coord_db_commit_upload(ctx, &req, target_file_id, target_ver, expect_conflict,
                                    (const char (*)[32])replica_nodes, 2u, &res);
        if (rc == AEGIS_ERR_CONFLICT_RETRY && attempt == 0) {
            rc = aegis_gen_uuid(target_file_id);
            if (rc != AEGIS_OK) {
                break;
            }
            target_ver      = 1;
            expect_conflict = true;
            continue;
        }
        break;
    }

    if (rc != AEGIS_OK) {
        (void)net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id, rc, NULL, 0u);
        rc = AEGIS_OK;
        goto cleanup;
    }

    if (ctx->cb_hub != NULL) {
        if (res.status == (uint8_t)OP_STATUS_COMMITTED) {
            cb_broadcast_event(ctx->cb_hub, (uint8_t)EVENT_FILE_UPDATED,
                               &res.committed_file, req.client_id, res.message);
        } else if (res.status == (uint8_t)OP_STATUS_CONFLICT) {
            cb_broadcast_event(ctx->cb_hub, (uint8_t)EVENT_FILE_CONFLICT,
                               &res.conflict_file, req.client_id, res.message);
        }
    }

    {
        const char *st_str = (res.status == (uint8_t)OP_STATUS_CONFLICT) ? "CONFLICT" :
                             (res.status == (uint8_t)OP_STATUS_DEDUP)    ? "DEDUP" : "COMMITTED";
        const aegis_file_meta_t *outm = (res.status == (uint8_t)OP_STATUS_CONFLICT)
                                            ? &res.conflict_file
                                            : &res.committed_file;
        AEGIS_LOG_INFO("RPC TX [peer=%s req=%llu] OP_UPLOAD_RESULT status=%s file='%s' v%lld",
                       req.client_id[0] != '\0' ? req.client_id : "unknown",
                       (unsigned long long)hdr->request_id,
                       st_str, outm->name, (long long)outm->version);
    }

    coord_upload_result_to_wire(&res, &wire_res);
    rc = net_send_frame(conn, (uint8_t)OP_UPLOAD_RESULT, hdr->request_id,
                        AEGIS_OK, &wire_res, (uint32_t)sizeof(wire_res));

cleanup:
    if (staged_created && staged_path[0] != '\0') {
        unlink(staged_path);
    }
    return rc;
}

static int handle_download_file(coord_ctx_t *ctx, aegis_conn_t *conn,
                                const aegis_proto_hdr_t *hdr, const void *payload) {
    rpc_file_name_req_t req;
    aegis_file_meta_t meta;
    aegis_file_meta_t wire_meta;
    int rc = AEGIS_OK;

    if (hdr->payload_len != (uint32_t)sizeof(rpc_file_name_req_t) || payload == NULL) {
        (void)net_send_frame(conn, (uint8_t)OP_DOWNLOAD_META, hdr->request_id,
                             ERR_INVALID_ARG, NULL, 0u);
        return ERR_INVALID_ARG;
    }

    memset(&req, 0, sizeof(req));
    memcpy(&req, payload, sizeof(req));
    req.name[sizeof(req.name) - 1] = '\0';
    AEGIS_LOG_INFO("RPC RX [peer=%s req=%llu] OP_DOWNLOAD_FILE name='%s'",
                   conn->peer_id[0] != '\0' ? conn->peer_id : "anonymous",
                   (unsigned long long)hdr->request_id, req.name);

    rc = coord_db_get_file(ctx, req.name, &meta);
    if (rc != AEGIS_OK) {
        return net_send_frame(conn, (uint8_t)OP_DOWNLOAD_META, hdr->request_id, rc, NULL, 0u);
    }

    if (meta.health == (uint8_t)FILE_UNAVAILABLE || meta.replica_count == 0u) {
        return net_send_frame(conn, (uint8_t)OP_DOWNLOAD_META, hdr->request_id,
                              ERR_NO_HEALTHY_STORAGE, NULL, 0u);
    }

    AEGIS_LOG_INFO("RPC TX [peer=%s req=%llu] OP_DOWNLOAD_META file='%s' v%lld replicas=%u",
                   conn->peer_id[0] != '\0' ? conn->peer_id : "anonymous",
                   (unsigned long long)hdr->request_id,
                   meta.name, (long long)meta.version, (unsigned)meta.replica_count);
    coord_meta_to_wire(&meta, &wire_meta);
    rc = net_send_frame(conn, (uint8_t)OP_DOWNLOAD_META, hdr->request_id,
                        AEGIS_OK, &wire_meta, (uint32_t)sizeof(wire_meta));
    if (rc != AEGIS_OK) {
        return rc;
    }

    return repl_read_failover(ctx, meta.file_id, meta.version, meta.sha256, conn);
}

static int handle_watch_events(coord_ctx_t *ctx, aegis_conn_t *conn,
                               const aegis_proto_hdr_t *hdr, const void *payload) {
    char sub_id[AEGIS_MAX_HOST];
    int rc = AEGIS_OK;

    memset(sub_id, 0, sizeof(sub_id));
    if (hdr->payload_len > 0 && payload != NULL) {
        size_t copy_len = hdr->payload_len < sizeof(sub_id) - 1u
                              ? hdr->payload_len
                              : sizeof(sub_id) - 1u;
        memcpy(sub_id, payload, copy_len);
        sub_id[copy_len] = '\0';
    }
    if (sub_id[0] == '\0' && conn->peer_id[0] != '\0') {
        snprintf(sub_id, sizeof(sub_id), "%s", conn->peer_id);
    }
    if (sub_id[0] == '\0') {
        char u[AEGIS_UUID_STR_LEN];
        if (aegis_gen_uuid(u) == AEGIS_OK) {
            snprintf(sub_id, sizeof(sub_id), "watcher-%.8s", u);
        } else {
            snprintf(sub_id, sizeof(sub_id), "watcher-fd-%d", conn->fd);
        }
    }

    rc = net_send_frame(conn, (uint8_t)OP_WATCH_EVENTS, hdr->request_id, AEGIS_OK, NULL, 0u);
    if (rc != AEGIS_OK) {
        return rc;
    }

    if (ctx->cb_hub == NULL) {
        return ERR_UNAVAILABLE_OFFLINE;
    }

    cb_register_subscriber(ctx->cb_hub, sub_id, conn);
    AEGIS_LOG_INFO("RPC RX [peer=%s req=%llu] OP_WATCH_EVENTS subscribed",
                   sub_id, (unsigned long long)hdr->request_id);

    {
        int keepalive = 1;
        (void)setsockopt(conn->fd, SOL_SOCKET, SO_KEEPALIVE, &keepalive, (socklen_t)sizeof(keepalive));
#ifdef TCP_KEEPIDLE
        int idle = 15;
        (void)setsockopt(conn->fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, (socklen_t)sizeof(idle));
#endif
#ifdef TCP_KEEPINTVL
        int intvl = 5;
        (void)setsockopt(conn->fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, (socklen_t)sizeof(intvl));
#endif
#ifdef TCP_KEEPCNT
        int cnt = 3;
        (void)setsockopt(conn->fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, (socklen_t)sizeof(cnt));
#endif
    }

    /* Hold the connection open for server-pushed OP_EVENT_PUSH frames until either the
       client disconnects or Coordinator shuts down. */
    while (ctx->running) {
        struct pollfd pfd;
        pfd.fd      = conn->fd;
        pfd.events  = POLLIN | POLLHUP | POLLERR;
        pfd.revents = 0;

        int prc = poll(&pfd, 1, 200);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (prc == 0) {
            continue;
        }
        if ((pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
            break;
        }
        if ((pfd.revents & POLLIN) != 0) {
            char peek = 0;
            ssize_t n = recv(conn->fd, &peek, 1, MSG_PEEK | MSG_DONTWAIT);
            if (n == 0 ||
                (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) ||
                (conn->use_tls && n > 0)) {
                break;
            }
        }
    }

    cb_unregister_subscriber(ctx->cb_hub, sub_id);
    AEGIS_LOG_INFO("RPC [peer=%s] OP_WATCH_EVENTS closed", sub_id);
    return ERR_UNAVAILABLE_OFFLINE;
}

static int handle_storage_hb(coord_ctx_t *ctx, aegis_conn_t *conn,
                             const aegis_proto_hdr_t *hdr, const void *payload) {
    rpc_storage_hb_t hb;
    uint64_t expected_len = 0;
    const char *keys = NULL;

    if (hdr->payload_len < (uint32_t)sizeof(rpc_storage_hb_t) || payload == NULL) {
        (void)net_send_frame(conn, (uint8_t)OP_STORAGE_HB_RESP, hdr->request_id,
                             ERR_INVALID_ARG, NULL, 0u);
        return ERR_INVALID_ARG;
    }

    memset(&hb, 0, sizeof(hb));
    memcpy(&hb, payload, sizeof(hb));
    hb.node_id[sizeof(hb.node_id) - 1] = '\0';
    hb.address[sizeof(hb.address) - 1] = '\0';
    hb.port       = ntohs(hb.port);
    hb.free_bytes = aegis_ntohll(hb.free_bytes);
    hb.key_count  = ntohl(hb.key_count);

    expected_len = (uint64_t)sizeof(rpc_storage_hb_t) +
                   (uint64_t)hb.key_count * (uint64_t)AEGIS_STORAGE_KEY_LEN;
    if (expected_len != (uint64_t)hdr->payload_len) {
        (void)net_send_frame(conn, (uint8_t)OP_STORAGE_HB_RESP, hdr->request_id,
                             ERR_INVALID_ARG, NULL, 0u);
        return ERR_INVALID_ARG;
    }

    if (hb.key_count > 0u) {
        keys = (const char *)payload + sizeof(rpc_storage_hb_t);
    }

    return repair_handle_heartbeat(ctx, &hb, keys, conn);
}

int coord_service_dispatch_frame(coord_ctx_t *ctx, aegis_conn_t *conn,
                                 const aegis_proto_hdr_t *hdr, const void *payload,
                                 bool *authed_io) {
    if (ctx == NULL || conn == NULL || hdr == NULL || authed_io == NULL) {
        return ERR_INVALID_ARG;
    }

    if (hdr->msg_type == (uint8_t)OP_AUTH_HANDSHAKE) {
        return handle_auth_handshake(ctx, conn, hdr, payload, authed_io);
    }

    if (!(*authed_io)) {
        AEGIS_LOG_WARN("Closing unauthenticated connection (opcode=0x%02x)",
                       (unsigned)hdr->msg_type);
        (void)net_send_frame(conn, hdr->msg_type, hdr->request_id,
                             ERR_UNAUTHORIZED, NULL, 0u);
        return ERR_UNAUTHORIZED;
    }

    switch ((aegis_opcode_t)hdr->msg_type) {
        case OP_PING:
            return net_send_frame(conn, (uint8_t)OP_PING, hdr->request_id,
                                  AEGIS_OK, payload, hdr->payload_len);
        case OP_LIST_FILES:
            return handle_list_files(ctx, conn, hdr);
        case OP_GET_VERSION:
            return handle_get_version(ctx, conn, hdr, payload);
        case OP_UPLOAD_START:
            return handle_upload_start(ctx, conn, hdr, payload);
        case OP_DOWNLOAD_FILE:
            return handle_download_file(ctx, conn, hdr, payload);
        case OP_WATCH_EVENTS:
            return handle_watch_events(ctx, conn, hdr, payload);
        case OP_STORAGE_HB:
            return handle_storage_hb(ctx, conn, hdr, payload);
        default:
            AEGIS_LOG_WARN("Unsupported Coordinator RPC opcode 0x%02x",
                           (unsigned)hdr->msg_type);
            (void)net_send_frame(conn, hdr->msg_type, hdr->request_id,
                                 ERR_INVALID_ARG, NULL, 0u);
            return ERR_INVALID_ARG;
    }
}

void coord_service_handle_conn(coord_ctx_t *ctx, aegis_conn_t *conn) {
    bool authed = false;

    if (ctx == NULL || conn == NULL) {
        return;
    }

    authed = (ctx->cfg.auth_token[0] == '\0');

    while (ctx->running) {
        aegis_proto_hdr_t hdr;
        void *payload = NULL;
        int rc = net_recv_frame(conn, &hdr, &payload, AEGIS_COORD_MAX_CTRL_PAYLOAD);
        if (rc != AEGIS_OK) {
            free(payload);
            break;
        }

        rc = coord_service_dispatch_frame(ctx, conn, &hdr, payload, &authed);
        free(payload);
        if (rc != AEGIS_OK) {
            break;
        }
    }
}
