#include "aegis_client_internal.h"

#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define UI_HTTP_REQ_MAX       4096u
#define UI_HTTP_STATIC_MAX    (2u * 1024u * 1024u)
#define UI_HTTP_IO_TIMEOUT_MS 3000
#define UI_HTTP_POLL_MS       250

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
    bool   oom;
} json_buf_t;

static void jbuf_init(json_buf_t *jb) {
    memset(jb, 0, sizeof(*jb));
}

static void jbuf_free(json_buf_t *jb) {
    free(jb->data);
    jb->data = NULL;
    jb->len  = 0u;
    jb->cap  = 0u;
}

static int jbuf_reserve(json_buf_t *jb, size_t extra) {
    size_t needed = 0u;
    size_t new_cap = 0u;
    char *grown = NULL;

    if (jb->oom) {
        return ERR_DISK_IO;
    }
    if (extra > SIZE_MAX - jb->len - 1u) {
        jb->oom = true;
        return ERR_DISK_IO;
    }
    needed = jb->len + extra + 1u;
    if (needed <= jb->cap) {
        return AEGIS_OK;
    }

    new_cap = (jb->cap == 0u) ? 512u : jb->cap;
    while (new_cap < needed) {
        if (new_cap > SIZE_MAX / 2u) {
            new_cap = needed;
            break;
        }
        new_cap *= 2u;
    }

    grown = (char *)realloc(jb->data, new_cap);
    if (grown == NULL) {
        jb->oom = true;
        return ERR_DISK_IO;
    }
    jb->data = grown;
    jb->cap  = new_cap;
    return AEGIS_OK;
}

static void jbuf_append_raw(json_buf_t *jb, const char *s, size_t n) {
    if (jb->oom || s == NULL || n == 0u) {
        return;
    }
    if (jbuf_reserve(jb, n) != AEGIS_OK) {
        return;
    }
    memcpy(jb->data + jb->len, s, n);
    jb->len += n;
    jb->data[jb->len] = '\0';
}

static void jbuf_append_str(json_buf_t *jb, const char *s) {
    if (s != NULL) {
        jbuf_append_raw(jb, s, strlen(s));
    }
}

static void jbuf_append_fmt(json_buf_t *jb, const char *fmt, ...) {
    char tmp[128];
    va_list ap;
    int n = 0;

    if (jb->oom) {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    if ((size_t)n < sizeof(tmp)) {
        jbuf_append_raw(jb, tmp, (size_t)n);
    } else {
        jbuf_append_raw(jb, tmp, sizeof(tmp) - 1u);
    }
}

/* Escape arbitrary text into a valid RFC 8259 JSON string literal with quotes. */
static void jbuf_append_json_string(json_buf_t *jb, const char *s) {
    jbuf_append_raw(jb, "\"", 1u);
    if (s != NULL) {
        for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; ++p) {
            unsigned char c = *p;
            if (c == '"') {
                jbuf_append_raw(jb, "\\\"", 2u);
            } else if (c == '\\') {
                jbuf_append_raw(jb, "\\\\", 2u);
            } else if (c == '\b') {
                jbuf_append_raw(jb, "\\b", 2u);
            } else if (c == '\f') {
                jbuf_append_raw(jb, "\\f", 2u);
            } else if (c == '\n') {
                jbuf_append_raw(jb, "\\n", 2u);
            } else if (c == '\r') {
                jbuf_append_raw(jb, "\\r", 2u);
            } else if (c == '\t') {
                jbuf_append_raw(jb, "\\t", 2u);
            } else if (c < 0x20u) {
                jbuf_append_fmt(jb, "\\u%04x", (unsigned)c);
            } else {
                char ch = (char)c;
                jbuf_append_raw(jb, &ch, 1u);
            }
        }
    }
    jbuf_append_raw(jb, "\"", 1u);
}

static const char *cache_state_to_str(aegis_cache_state_t st) {
    switch (st) {
        case CACHE_STATE_VALID:            return "VALID";
        case CACHE_STATE_STALE_UNVERIFIED: return "STALE_UNVERIFIED";
        case CACHE_STATE_INVALIDATED:      return "INVALIDATED";
        default:                           return "INVALIDATED";
    }
}

static uint16_t resolve_ui_port(const client_ctx_t *ctx) {
    const char *env_port = NULL;

    if (ctx != NULL && ctx->ui_port > 0u) {
        return ctx->ui_port;
    }
    env_port = getenv("AEGIS_UI_PORT");
    if (env_port != NULL && env_port[0] != '\0') {
        char *end = NULL;
        long p = strtol(env_port, &end, 10);
        if (end != env_port && *end == '\0' && p > 0 && p <= 65535) {
            return (uint16_t)p;
        }
    }
    return AEGIS_CLIENT_UI_PORT_DEFAULT;
}

static void resolve_coord_api_url(const client_ctx_t *ctx, char out[256]) {
    const char *env_url = getenv("AEGIS_COORD_HTTP_URL");
    if (env_url != NULL && env_url[0] != '\0') {
        snprintf(out, 256, "%s", env_url);
        return;
    }
    if (ctx != NULL && ctx->coord_host[0] != '\0') {
        snprintf(out, 256, "http://%s:8080", ctx->coord_host);
        return;
    }
    snprintf(out, 256, "http://localhost:8080");
}

static int send_http_response(aegis_conn_t *conn, int status_code, const char *reason,
                              const char *content_type, const void *body, size_t body_len) {
    char header[512];
    int hlen = 0;
    int rc = AEGIS_OK;

    hlen = snprintf(header, sizeof(header),
                    "HTTP/1.1 %d %s\r\n"
                    "Content-Type: %s\r\n"
                    "Content-Length: %zu\r\n"
                    "X-Content-Type-Options: nosniff\r\n"
                    "Cache-Control: no-store\r\n"
                    "Connection: close\r\n"
                    "\r\n",
                    status_code, reason, content_type, body_len);
    if (hlen <= 0 || (size_t)hlen >= sizeof(header)) {
        return ERR_INVALID_ARG;
    }

    rc = net_send_all(conn, header, (size_t)hlen);
    if (rc != AEGIS_OK) {
        return rc;
    }
    if (body != NULL && body_len > 0u) {
        rc = net_send_all(conn, body, body_len);
    }
    return rc;
}

static int read_http_request(int fd, char *buf, size_t cap) {
    size_t used = 0u;

    if (fd < 0 || buf == NULL || cap < 16u) {
        return ERR_INVALID_ARG;
    }

    while (used < cap - 1u) {
        ssize_t n = recv(fd, buf + used, cap - 1u - used, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return (errno == EAGAIN || errno == EWOULDBLOCK)
                       ? ERR_NET_TIMEOUT
                       : ERR_UNAVAILABLE_OFFLINE;
        }
        if (n == 0) {
            break;
        }
        used += (size_t)n;
        buf[used] = '\0';
        if (strstr(buf, "\r\n\r\n") != NULL) {
            return AEGIS_OK;
        }
    }

    buf[used] = '\0';
    return (used > 0u && strstr(buf, "\r\n\r\n") != NULL) ? AEGIS_OK : ERR_INVALID_ARG;
}

static int count_active_pending_ops(client_ctx_t *ctx, int64_t *pending_out,
                                    int64_t *conflict_out) {
    static const char *SQL =
        "SELECT "
        "  COALESCE(SUM(CASE WHEN sync_state IN ('PENDING', 'IN_FLIGHT') THEN 1 ELSE 0 END), 0),"
        "  COALESCE(SUM(CASE WHEN sync_state = 'CONFLICT' THEN 1 ELSE 0 END), 0) "
        "FROM pending_ops;";
    sqlite3_stmt *stmt = NULL;
    int rc = AEGIS_OK;

    *pending_out  = 0;
    *conflict_out = 0;

    if (ctx == NULL || ctx->db == NULL) {
        return ERR_INVALID_ARG;
    }

    pthread_mutex_lock(&ctx->db_mutex);
    if (sqlite3_prepare_v2(ctx->db, SQL, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto cleanup;
    }
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        *pending_out  = sqlite3_column_int64(stmt, 0);
        *conflict_out = sqlite3_column_int64(stmt, 1);
    } else {
        rc = ERR_DB_IO;
    }

cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);
    return rc;
}

static void handle_local_status(client_ctx_t *ctx, aegis_conn_t *conn, uint16_t ui_port) {
    json_buf_t jb;
    char coord_api_url[256];
    bool online = false;
    int64_t last_ping = 0;
    int64_t pending_cnt = 0;
    int64_t conflict_cnt = 0;

    jbuf_init(&jb);

    /* Acquire state_mutex helpers before db_mutex helper to respect lock order. */
    online    = state_is_online(ctx);
    last_ping = state_last_ping_ms(ctx);
    if (count_active_pending_ops(ctx, &pending_cnt, &conflict_cnt) != AEGIS_OK) {
        const char *err_body = "{\"error\":\"failed to query local.db\"}";
        (void)send_http_response(conn, 500, "Internal Server Error",
                                 "application/json", err_body, strlen(err_body));
        goto cleanup;
    }

    resolve_coord_api_url(ctx, coord_api_url);

    jbuf_append_str(&jb, "{\"client_id\":");
    jbuf_append_json_string(&jb, ctx->client_id);
    jbuf_append_str(&jb, ",\"state\":");
    jbuf_append_json_string(&jb, online ? "ONLINE" : "OFFLINE");
    jbuf_append_fmt(&jb, ",\"pending_count\":%lld", (long long)pending_cnt);
    jbuf_append_fmt(&jb, ",\"conflict_count\":%lld", (long long)conflict_cnt);
    jbuf_append_fmt(&jb, ",\"last_ping_ms\":%lld", (long long)last_ping);
    jbuf_append_str(&jb, ",\"coord_host\":");
    jbuf_append_json_string(&jb, ctx->coord_host);
    jbuf_append_fmt(&jb, ",\"coord_port\":%u", (unsigned)ctx->coord_port);
    jbuf_append_fmt(&jb, ",\"ui_port\":%u", (unsigned)ui_port);
    jbuf_append_str(&jb, ",\"coord_api_url\":");
    jbuf_append_json_string(&jb, coord_api_url);
    jbuf_append_str(&jb, "}");

    if (jb.oom) {
        const char *err_body = "{\"error\":\"out of memory\"}";
        (void)send_http_response(conn, 500, "Internal Server Error",
                                 "application/json", err_body, strlen(err_body));
        goto cleanup;
    }

    (void)send_http_response(conn, 200, "OK", "application/json", jb.data, jb.len);

cleanup:
    jbuf_free(&jb);
}

static void handle_local_files(client_ctx_t *ctx, aegis_conn_t *conn) {
    aegis_cached_file_t *entries = NULL;
    size_t count = 0u;
    json_buf_t jb;
    int rc = AEGIS_OK;

    jbuf_init(&jb);

    rc = cache_list_entries(ctx, &entries, &count);
    if (rc != AEGIS_OK) {
        const char *err_body = "{\"error\":\"failed to list cached_files\"}";
        (void)send_http_response(conn, 500, "Internal Server Error",
                                 "application/json", err_body, strlen(err_body));
        goto cleanup;
    }

    jbuf_append_str(&jb, "[");
    for (size_t i = 0u; i < count; ++i) {
        if (i > 0u) {
            jbuf_append_str(&jb, ",");
        }
        jbuf_append_str(&jb, "{\"file_id\":");
        jbuf_append_json_string(&jb, entries[i].file_id);
        jbuf_append_str(&jb, ",\"name\":");
        jbuf_append_json_string(&jb, entries[i].name);
        jbuf_append_fmt(&jb, ",\"version\":%lld", (long long)entries[i].version);
        jbuf_append_str(&jb, ",\"sha256\":");
        jbuf_append_json_string(&jb, entries[i].sha256);
        jbuf_append_fmt(&jb, ",\"size_bytes\":%lld", (long long)entries[i].size_bytes);
        jbuf_append_str(&jb, ",\"cache_state\":");
        jbuf_append_json_string(&jb, cache_state_to_str(entries[i].cache_state));
        jbuf_append_str(&jb, ",\"local_path\":");
        jbuf_append_json_string(&jb, entries[i].local_path);
        jbuf_append_fmt(&jb, ",\"updated_at_ms\":%lld}", (long long)entries[i].updated_at_ms);
    }
    jbuf_append_str(&jb, "]");

    if (jb.oom) {
        const char *err_body = "{\"error\":\"out of memory\"}";
        (void)send_http_response(conn, 500, "Internal Server Error",
                                 "application/json", err_body, strlen(err_body));
        goto cleanup;
    }

    (void)send_http_response(conn, 200, "OK", "application/json", jb.data, jb.len);

cleanup:
    free(entries);
    jbuf_free(&jb);
}

static void handle_local_queue(client_ctx_t *ctx, aegis_conn_t *conn) {
    static const char *SQL =
        "SELECT operation_id, op_type, file_name, base_version, pending_path, "
        "       sha256, size_bytes, sync_state, conflict_note, created_at "
        "FROM pending_ops "
        "ORDER BY created_at DESC;";
    sqlite3_stmt *stmt = NULL;
    json_buf_t jb;
    size_t row_idx = 0u;
    int rc = AEGIS_OK;

    jbuf_init(&jb);
    if (ctx == NULL || ctx->db == NULL) {
        const char *err_body = "{\"error\":\"local.db unavailable\"}";
        (void)send_http_response(conn, 500, "Internal Server Error",
                                 "application/json", err_body, strlen(err_body));
        return;
    }

    /* Serialize pending_ops while holding db_mutex, then unlock before TCP send. */
    pthread_mutex_lock(&ctx->db_mutex);

    if (sqlite3_prepare_v2(ctx->db, SQL, -1, &stmt, NULL) != SQLITE_OK) {
        rc = ERR_DB_IO;
        goto unlock_cleanup;
    }

    jbuf_append_str(&jb, "[");
    for (;;) {
        int step = sqlite3_step(stmt);
        if (step == SQLITE_DONE) {
            break;
        }
        if (step != SQLITE_ROW) {
            rc = ERR_DB_IO;
            goto unlock_cleanup;
        }

        const char *op_id   = (const char *)sqlite3_column_text(stmt, 0);
        const char *op_type = (const char *)sqlite3_column_text(stmt, 1);
        const char *fname   = (const char *)sqlite3_column_text(stmt, 2);
        int64_t base_ver    = sqlite3_column_int64(stmt, 3);
        const char *ppath   = (const char *)sqlite3_column_text(stmt, 4);
        const char *sha     = (const char *)sqlite3_column_text(stmt, 5);
        int64_t size_b      = sqlite3_column_int64(stmt, 6);
        const char *sstate  = (const char *)sqlite3_column_text(stmt, 7);
        const char *cnote   = (const char *)sqlite3_column_text(stmt, 8);
        int64_t created_ms  = sqlite3_column_int64(stmt, 9);

        if (row_idx > 0u) {
            jbuf_append_str(&jb, ",");
        }
        jbuf_append_str(&jb, "{\"operation_id\":");
        jbuf_append_json_string(&jb, op_id ? op_id : "");
        jbuf_append_str(&jb, ",\"op_type\":");
        jbuf_append_json_string(&jb, op_type ? op_type : "");
        jbuf_append_str(&jb, ",\"file_name\":");
        jbuf_append_json_string(&jb, fname ? fname : "");
        jbuf_append_fmt(&jb, ",\"base_version\":%lld", (long long)base_ver);
        jbuf_append_str(&jb, ",\"pending_path\":");
        jbuf_append_json_string(&jb, ppath ? ppath : "");
        jbuf_append_str(&jb, ",\"sha256\":");
        jbuf_append_json_string(&jb, sha ? sha : "");
        jbuf_append_fmt(&jb, ",\"size_bytes\":%lld", (long long)size_b);
        jbuf_append_str(&jb, ",\"sync_state\":");
        jbuf_append_json_string(&jb, sstate ? sstate : "");
        jbuf_append_str(&jb, ",\"conflict_note\":");
        jbuf_append_json_string(&jb, cnote ? cnote : "");
        jbuf_append_fmt(&jb, ",\"created_at_ms\":%lld}", (long long)created_ms);
        row_idx++;
    }
    jbuf_append_str(&jb, "]");

unlock_cleanup:
    if (stmt != NULL) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&ctx->db_mutex);

    if (rc != AEGIS_OK || jb.oom) {
        const char *err_body = "{\"error\":\"failed to query pending_ops\"}";
        (void)send_http_response(conn, 500, "Internal Server Error",
                                 "application/json", err_body, strlen(err_body));
    } else {
        (void)send_http_response(conn, 200, "OK", "application/json", jb.data, jb.len);
    }

    jbuf_free(&jb);
}

static void handle_static_file(aegis_conn_t *conn, const char *web_dir,
                               const char *filename, const char *content_type) {
    char full_path[512];
    FILE *fp = NULL;
    char *buf = NULL;
    long fsize = 0;
    int plen = 0;

    plen = snprintf(full_path, sizeof(full_path), "%s/%s", web_dir, filename);
    if (plen <= 0 || (size_t)plen >= sizeof(full_path)) {
        const char *msg = "Invalid asset path\n";
        (void)send_http_response(conn, 500, "Internal Server Error",
                                 "text/plain; charset=utf-8", msg, strlen(msg));
        return;
    }

    fp = fopen(full_path, "rb");
    if (fp == NULL) {
        const char *msg = "Dashboard asset not found\n";
        (void)send_http_response(conn, 404, "Not Found",
                                 "text/plain; charset=utf-8", msg, strlen(msg));
        return;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        goto io_err;
    }
    fsize = ftell(fp);
    if (fsize < 0 || (size_t)fsize > UI_HTTP_STATIC_MAX) {
        goto io_err;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        goto io_err;
    }

    buf = (char *)malloc((size_t)fsize + 1u);
    if (buf == NULL) {
        goto io_err;
    }
    if (fsize > 0 && fread(buf, 1u, (size_t)fsize, fp) != (size_t)fsize) {
        goto io_err;
    }
    buf[fsize] = '\0';

    (void)send_http_response(conn, 200, "OK", content_type, buf, (size_t)fsize);
    goto cleanup;

io_err:
    {
        const char *msg = "Failed to read dashboard asset\n";
        (void)send_http_response(conn, 500, "Internal Server Error",
                                 "text/plain; charset=utf-8", msg, strlen(msg));
    }

cleanup:
    free(buf);
    if (fp != NULL) {
        fclose(fp);
    }
}

static void handle_http_client(client_ctx_t *ctx, aegis_conn_t *conn,
                               const char *web_dir, uint16_t ui_port) {
    char req[UI_HTTP_REQ_MAX];
    char method[16];
    char path[512];
    char version[16];
    char *query = NULL;

    if (read_http_request(conn->fd, req, sizeof(req)) != AEGIS_OK) {
        const char *msg = "{\"error\":\"bad request\"}";
        (void)send_http_response(conn, 400, "Bad Request",
                                 "application/json", msg, strlen(msg));
        return;
    }

    memset(method, 0, sizeof(method));
    memset(path, 0, sizeof(path));
    memset(version, 0, sizeof(version));

    if (sscanf(req, "%15s %511s %15s", method, path, version) != 3) {
        const char *msg = "{\"error\":\"malformed request line\"}";
        (void)send_http_response(conn, 400, "Bad Request",
                                 "application/json", msg, strlen(msg));
        return;
    }

    query = strchr(path, '?');
    if (query != NULL) {
        *query = '\0';
    }

    if (strcmp(method, "OPTIONS") == 0) {
        (void)send_http_response(conn, 204, "No Content", "text/plain", NULL, 0u);
        return;
    }

    if (strcmp(method, "GET") != 0) {
        const char *msg = "{\"error\":\"method not allowed\"}";
        (void)send_http_response(conn, 405, "Method Not Allowed",
                                 "application/json", msg, strlen(msg));
        return;
    }

    /* Route exact local API endpoints and allowlisted dashboard assets only. */
    if (strcmp(path, "/local/status") == 0) {
        handle_local_status(ctx, conn, ui_port);
    } else if (strcmp(path, "/local/files") == 0) {
        handle_local_files(ctx, conn);
    } else if (strcmp(path, "/local/queue") == 0) {
        handle_local_queue(ctx, conn);
    } else if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        handle_static_file(conn, web_dir, "index.html", "text/html; charset=utf-8");
    } else if (strcmp(path, "/app.js") == 0) {
        handle_static_file(conn, web_dir, "app.js", "application/javascript; charset=utf-8");
    } else if (strcmp(path, "/styles.css") == 0) {
        handle_static_file(conn, web_dir, "styles.css", "text/css; charset=utf-8");
    } else {
        const char *msg = "{\"error\":\"not found\"}";
        (void)send_http_response(conn, 404, "Not Found",
                                 "application/json", msg, strlen(msg));
    }
}

void *ui_http_thread(void *client_ctx) {
    client_ctx_t *ctx = (client_ctx_t *)client_ctx;
    const char *bind_ip = NULL;
    const char *web_dir = NULL;
    uint16_t port = AEGIS_CLIENT_UI_PORT_DEFAULT;
    int listen_fd = -1;

    if (ctx == NULL) {
        return NULL;
    }

    net_ignore_sigpipe();

    bind_ip = getenv("AEGIS_UI_BIND_IP");
    if (bind_ip == NULL || bind_ip[0] == '\0') {
        /* Bind 0.0.0.0 so host browsers can reach the dashboard port mapped from Docker. */
        bind_ip = "0.0.0.0";
    }

    web_dir = getenv("AEGIS_UI_WEB_DIR");
    if (web_dir == NULL || web_dir[0] == '\0') {
        web_dir = "src/ui/web";
    }

    port = resolve_ui_port(ctx);
    listen_fd = net_listen(bind_ip, port, 32);
    if (listen_fd < 0) {
        AEGIS_LOG_ERR("ui_http: failed to listen on %s:%u", bind_ip, (unsigned)port);
        return NULL;
    }

    AEGIS_LOG_INFO("ui_http: dashboard listening on http://%s:%u (web_dir='%s')",
                   bind_ip, (unsigned)port, web_dir);

    while (ctx->running) {
        struct pollfd pfd;
        int prc = 0;

        pfd.fd      = listen_fd;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        prc = poll(&pfd, 1, UI_HTTP_POLL_MS);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            AEGIS_LOG_ERR("ui_http: poll() failed: %s", strerror(errno));
            break;
        }
        if (prc == 0 || (pfd.revents & POLLIN) == 0) {
            continue;
        }

        int cfd = accept(listen_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            if (!ctx->running) {
                break;
            }
            AEGIS_LOG_WARN("ui_http: accept() failed: %s", strerror(errno));
            continue;
        }

        aegis_conn_t conn;
        if (net_conn_init(&conn, cfd, NULL, true, UI_HTTP_IO_TIMEOUT_MS) != AEGIS_OK) {
            close(cfd);
            continue;
        }

        handle_http_client(ctx, &conn, web_dir, port);
        net_conn_close(&conn);
    }

    close(listen_fd);
    AEGIS_LOG_INFO("ui_http: stopped cleanly");
    return NULL;
}
