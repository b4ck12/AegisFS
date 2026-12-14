#include "aegis_client_internal.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void sleep_interruptible_ms(client_ctx_t *ctx, int total_ms) {
    int remaining = total_ms;
    while (ctx->running && remaining > 0) {
        int step = remaining > 200 ? 200 : remaining;
        struct timespec ts;
        ts.tv_sec  = step / 1000;
        ts.tv_nsec = (long)(step % 1000) * 1000000L;
        nanosleep(&ts, NULL);
        remaining -= step;
    }
}

uint64_t state_next_req_id(client_ctx_t *ctx) {
    uint64_t id = 1u;
    if (ctx == NULL) {
        return 1u;
    }
    pthread_mutex_lock(&ctx->state_mutex);
    id = ctx->next_req_id++;
    if (ctx->next_req_id == 0u) {
        ctx->next_req_id = 1u;
    }
    pthread_mutex_unlock(&ctx->state_mutex);
    return id;
}

int state_connect_and_auth(client_ctx_t *ctx, int timeout_ms, aegis_conn_t *conn_out) {
    rpc_auth_handshake_t hs;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;
    int fd = -1;
    int rc = AEGIS_OK;

    if (ctx == NULL || conn_out == NULL || ctx->coord_host[0] == '\0' || ctx->coord_port == 0u) {
        return ERR_INVALID_ARG;
    }

    memset(conn_out, 0, sizeof(*conn_out));
    fd = net_connect(ctx->coord_host, ctx->coord_port, timeout_ms);
    if (fd < 0) {
        return ERR_UNAVAILABLE_OFFLINE;
    }

    rc = net_conn_init(conn_out, fd, ctx->tls_ctx, false, timeout_ms);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    memset(&hs, 0, sizeof(hs));
    snprintf(hs.token, sizeof(hs.token), "%s", ctx->cfg.auth_token);
    snprintf(hs.client_id, sizeof(hs.client_id), "%s", ctx->client_id);

    rc = net_send_frame(conn_out, (uint8_t)OP_AUTH_HANDSHAKE, state_next_req_id(ctx),
                        AEGIS_OK, &hs, (uint32_t)sizeof(hs));
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    rc = net_recv_frame(conn_out, &hdr, &payload, 1024u);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    if (hdr.msg_type != (uint8_t)OP_AUTH_HANDSHAKE) {
        rc = ERR_NET_TIMEOUT;
        goto cleanup;
    }
    if (hdr.status_code != AEGIS_OK) {
        rc = hdr.status_code;
        goto cleanup;
    }

cleanup:
    free(payload);
    if (rc != AEGIS_OK) {
        net_conn_close(conn_out);
    }
    return rc;
}

bool state_is_online(client_ctx_t *ctx) {
    bool online = false;
    if (ctx == NULL) {
        return false;
    }
    pthread_mutex_lock(&ctx->state_mutex);
    online = ctx->is_online;
    pthread_mutex_unlock(&ctx->state_mutex);
    return online;
}

int64_t state_last_ping_ms(client_ctx_t *ctx) {
    int64_t ts = 0;
    if (ctx == NULL) {
        return 0;
    }
    pthread_mutex_lock(&ctx->state_mutex);
    ts = ctx->last_ping_ms;
    pthread_mutex_unlock(&ctx->state_mutex);
    return ts;
}

void state_set_online(client_ctx_t *ctx, bool online, int64_t now_ms) {
    bool was_online = false;
    bool became_online = false;
    bool became_offline = false;

    if (ctx == NULL) {
        return;
    }

    pthread_mutex_lock(&ctx->state_mutex);
    was_online = ctx->is_online;
    ctx->is_online = online;
    if (now_ms > 0) {
        ctx->last_ping_ms = now_ms;
    }
    became_online  = (!was_online && online);
    became_offline = (was_online && !online);
    if (became_online) {
        pthread_cond_broadcast(&ctx->sync_cond);
    }
    pthread_mutex_unlock(&ctx->state_mutex);

    if (became_online) {
        AEGIS_LOG_INFO("Client '%s' transitioned OFFLINE -> ONLINE", ctx->client_id);
    } else if (became_offline) {
        AEGIS_LOG_WARN("Client '%s' transitioned ONLINE -> OFFLINE", ctx->client_id);
        /* Tag cached entries outside state_mutex to preserve state_mutex -> db_mutex order. */
        (void)cache_mark_all_stale_unverified(ctx);
    }
}

int state_ping_once(client_ctx_t *ctx) {
    aegis_conn_t conn;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;
    int rc = AEGIS_OK;

    if (ctx == NULL) {
        return ERR_INVALID_ARG;
    }

    rc = state_connect_and_auth(ctx, AEGIS_CLIENT_PING_TIMEOUT_MS, &conn);
    if (rc != AEGIS_OK) {
        state_set_online(ctx, false, client_now_ms());
        return rc;
    }

    rc = net_send_frame(&conn, (uint8_t)OP_PING, state_next_req_id(ctx),
                        AEGIS_OK, NULL, 0u);
    if (rc == AEGIS_OK) {
        rc = net_recv_frame(&conn, &hdr, &payload, 1024u);
        if (rc == AEGIS_OK &&
            (hdr.msg_type != (uint8_t)OP_PING || hdr.status_code != AEGIS_OK)) {
            rc = (hdr.status_code != AEGIS_OK) ? hdr.status_code : ERR_NET_TIMEOUT;
        }
    }

    free(payload);
    net_conn_close(&conn);

    state_set_online(ctx, rc == AEGIS_OK, client_now_ms());
    return rc;
}

int state_handle_event_push(client_ctx_t *ctx, const rpc_event_push_t *wire_ev) {
    rpc_event_push_t ev;

    if (ctx == NULL || wire_ev == NULL) {
        return ERR_INVALID_ARG;
    }

    client_event_from_wire(wire_ev, &ev);
    if (ev.event_type == (uint8_t)EVENT_FILE_UPDATED ||
        ev.event_type == (uint8_t)EVENT_FILE_CONFLICT) {
        AEGIS_LOG_INFO("RPC RX OP_EVENT_PUSH type=%u file='%s' v%lld -> cache INVALIDATED",
                       (unsigned)ev.event_type, ev.file.name, (long long)ev.file.version);
        if (ev.file.file_id[0] != '\0') {
            return cache_invalidate_by_id(ctx, ev.file.file_id, ev.file.version);
        }
        if (ev.file.name[0] != '\0') {
            return cache_invalidate_by_name(ctx, ev.file.name, ev.file.version);
        }
    }
    return AEGIS_OK;
}

int state_poll_versions_once(client_ctx_t *ctx) {
    aegis_cached_file_t *entries = NULL;
    size_t count = 0;
    aegis_conn_t conn;
    bool connected = false;
    int rc = AEGIS_OK;

    if (ctx == NULL || ctx->db == NULL) {
        return ERR_INVALID_ARG;
    }

    rc = cache_list_entries(ctx, &entries, &count);
    if (rc != AEGIS_OK || count == 0) {
        free(entries);
        return rc;
    }

    rc = state_connect_and_auth(ctx, AEGIS_CLIENT_PING_TIMEOUT_MS, &conn);
    if (rc != AEGIS_OK) {
        free(entries);
        return rc;
    }
    connected = true;

    for (size_t i = 0; i < count; ++i) {
        rpc_file_name_req_t req;
        aegis_proto_hdr_t hdr;
        void *payload = NULL;
        aegis_file_meta_t server_meta;

        memset(&req, 0, sizeof(req));
        snprintf(req.name, sizeof(req.name), "%s", entries[i].name);

        rc = net_send_frame(&conn, (uint8_t)OP_GET_VERSION, state_next_req_id(ctx),
                            AEGIS_OK, &req, (uint32_t)sizeof(req));
        if (rc != AEGIS_OK) {
            break;
        }

        rc = net_recv_frame(&conn, &hdr, &payload, (uint32_t)sizeof(aegis_file_meta_t) + 64u);
        if (rc != AEGIS_OK) {
            free(payload);
            break;
        }

        if (hdr.status_code == AEGIS_OK &&
            hdr.payload_len == (uint32_t)sizeof(aegis_file_meta_t) &&
            payload != NULL) {
            client_meta_from_wire((const aegis_file_meta_t *)payload, &server_meta);
            if (server_meta.version > entries[i].version ||
                strcmp(server_meta.sha256, entries[i].sha256) != 0) {
                (void)cache_invalidate_by_id(ctx, entries[i].file_id, server_meta.version);
            } else if (entries[i].cache_state == CACHE_STATE_STALE_UNVERIFIED) {
                static const char *REVAL_SQL =
                    "UPDATE cached_files SET cache_state = 'VALID' "
                    "WHERE file_id = ?1 AND cache_state = 'STALE_UNVERIFIED' "
                    "AND version = ?2 AND sha256 = ?3;";
                sqlite3_stmt *rstmt = NULL;
                pthread_mutex_lock(&ctx->db_mutex);
                if (sqlite3_prepare_v2(ctx->db, REVAL_SQL, -1, &rstmt, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(rstmt, 1, entries[i].file_id, -1, SQLITE_STATIC);
                    sqlite3_bind_int64(rstmt, 2, entries[i].version);
                    sqlite3_bind_text(rstmt, 3, entries[i].sha256, -1, SQLITE_STATIC);
                    (void)sqlite3_step(rstmt);
                    sqlite3_finalize(rstmt);
                }
                pthread_mutex_unlock(&ctx->db_mutex);
            }
        }
        free(payload);
    }

    if (connected) {
        net_conn_close(&conn);
    }
    free(entries);
    return rc;
}

void *state_ping_thread(void *arg) {
    client_ctx_t *ctx = (client_ctx_t *)arg;
    if (ctx == NULL) {
        return NULL;
    }

    while (ctx->running) {
        (void)state_ping_once(ctx);
        sleep_interruptible_ms(ctx, AEGIS_CLIENT_PING_INTERVAL_S * 1000);
    }
    return NULL;
}

void *state_watch_thread(void *arg) {
    client_ctx_t *ctx = (client_ctx_t *)arg;
    if (ctx == NULL) {
        return NULL;
    }

    while (ctx->running) {
        aegis_conn_t conn;
        aegis_proto_hdr_t hdr;
        void *payload = NULL;
        int rc = AEGIS_OK;

        if (!state_is_online(ctx)) {
            sleep_interruptible_ms(ctx, 500);
            continue;
        }

        /* Reconcile cached versions immediately upon entering or re-entering ONLINE state. */
        (void)state_poll_versions_once(ctx);

        rc = state_connect_and_auth(ctx, 5000, &conn);
        if (rc != AEGIS_OK) {
            sleep_interruptible_ms(ctx, AEGIS_CLIENT_POLL_INTERVAL_S * 1000);
            continue;
        }

        rc = net_send_frame(&conn, (uint8_t)OP_WATCH_EVENTS, state_next_req_id(ctx),
                            AEGIS_OK, ctx->client_id, (uint32_t)strlen(ctx->client_id) + 1u);
        if (rc == AEGIS_OK) {
            rc = net_recv_frame(&conn, &hdr, &payload, 1024u);
            free(payload);
            payload = NULL;
            if (rc != AEGIS_OK || hdr.status_code != AEGIS_OK) {
                rc = ERR_UNAVAILABLE_OFFLINE;
            } else {
                AEGIS_LOG_INFO("RPC TX [client=%s] OP_WATCH_EVENTS subscribed", ctx->client_id);
            }
        }

        while (ctx->running && rc == AEGIS_OK && state_is_online(ctx)) {
            struct pollfd pfd;
            pfd.fd      = conn.fd;
            pfd.events  = POLLIN | POLLHUP | POLLERR;
            pfd.revents = 0;

            int prc = poll(&pfd, 1, 1000);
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
                rc = net_recv_frame(&conn, &hdr, &payload,
                                    (uint32_t)sizeof(rpc_event_push_t) + 64u);
                if (rc != AEGIS_OK) {
                    free(payload);
                    payload = NULL;
                    break;
                }
                if (hdr.msg_type == (uint8_t)OP_EVENT_PUSH &&
                    hdr.payload_len == (uint32_t)sizeof(rpc_event_push_t) &&
                    payload != NULL) {
                    (void)state_handle_event_push(ctx, (const rpc_event_push_t *)payload);
                }
                free(payload);
                payload = NULL;
            }
        }

        net_conn_close(&conn);
        /* Fallback polling interval when push stream drops or is unavailable. */
        sleep_interruptible_ms(ctx, AEGIS_CLIENT_POLL_INTERVAL_S * 1000);
    }

    return NULL;
}
