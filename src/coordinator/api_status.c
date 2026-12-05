#include "aegis_coord_internal.h"

#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#include <sqlite3.h>

#define API_PORT AEGIS_COORD_HTTP_PORT_DEFAULT
#define API_REQUEST_MAX 8192u
#define API_PATH_MAX 1024u
#define API_LISTEN_BACKLOG 64
#define API_EVENT_JSON_MAX (2u * 1024u * 1024u)
#define API_TIMEOUT_MS 5000
#define API_STOP_POLL_MS 1000

static atomic_bool api_stop = ATOMIC_VAR_INIT(false);
int cb_events_json_snapshot(char *out, size_t capacity, size_t *written_out);

static const char api_status_sql[] =
    "SELECT json_object('coordinator','OK',"
    "'alive_nodes',(SELECT COUNT(*) FROM storage_nodes WHERE status='ONLINE'),"
    "'offline_nodes',(SELECT COUNT(*) FROM storage_nodes WHERE status<>'ONLINE'),"
    "'total_files',(SELECT COUNT(*) FROM files),"
    "'degraded_files',(SELECT COUNT(*) FROM files "
        "WHERE status IN ('DEGRADED','UNAVAILABLE')))";
static const char api_files_sql[] =
    "SELECT json_group_array(json(item)) FROM ("
    " SELECT json_object('file_id',f.file_id,'name',f.name,"
    " 'version',f.current_version,'sha256',f.sha256,"
    " 'size_bytes',f.size_bytes,'health',f.status,"
    " 'updated_at_ms',f.updated_at,'replicas',json(COALESCE(("
    "   SELECT json_group_array(r.node_id) FROM replicas r"
    "   WHERE r.file_id=f.file_id AND r.version=f.current_version"
    " ),'[]'))) AS item FROM files f ORDER BY f.name)";
static const char api_nodes_sql[] =
    "SELECT json_group_array(json(item)) FROM ("
    " SELECT json_object('node_id',node_id,'address',address,"
    " 'status',status,'free_bytes',free_bytes,'last_seen_ms',last_seen) AS item"
    " FROM storage_nodes ORDER BY node_id)";

static int api_query_json(sqlite3 *db, const char *sql,
                          char **body_out, size_t *length_out) {
    sqlite3_stmt *stmt = NULL;
    const unsigned char *text;
    int text_length;
    int rc = ERR_DB_IO;

    *body_out = NULL;
    *length_out = 0u;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK ||
        sqlite3_step(stmt) != SQLITE_ROW) goto cleanup;

    text = sqlite3_column_text(stmt, 0);
    text_length = sqlite3_column_bytes(stmt, 0);
    if (text == NULL || text_length < 0) goto cleanup;
    *body_out = malloc((size_t)text_length + 1u);
    if (*body_out == NULL) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }
    memcpy(*body_out, text, (size_t)text_length);
    (*body_out)[text_length] = '\0';
    *length_out = (size_t)text_length;
    rc = sqlite3_step(stmt) == SQLITE_DONE ? AEGIS_OK : ERR_DB_IO;

cleanup:
    if (stmt != NULL && sqlite3_finalize(stmt) != SQLITE_OK && rc == AEGIS_OK)
        rc = ERR_DB_IO;
    if (rc != AEGIS_OK) {
        free(*body_out);
        *body_out = NULL;
        *length_out = 0u;
    }
    return rc;
}

static bool api_has_json(sqlite3 *db) {
    sqlite3_stmt *stmt = NULL;
    bool available = false;

    if (sqlite3_prepare_v2(db, "SELECT json_valid('[]')", -1,
                           &stmt, NULL) == SQLITE_OK &&
        sqlite3_step(stmt) == SQLITE_ROW) {
        available = sqlite3_column_int(stmt, 0) == 1;
    }
    if (stmt != NULL && sqlite3_finalize(stmt) != SQLITE_OK) available = false;
    return available;
}

static int api_copy_body(const char *text, char **body_out, size_t *length_out) {
    size_t length = strlen(text);

    *body_out = malloc(length + 1u);
    if (*body_out == NULL) return ERR_DISK_IO;
    memcpy(*body_out, text, length + 1u);
    *length_out = length;
    return AEGIS_OK;
}

static int api_events_json(char **body_out, size_t *length_out) {
    char *body = malloc(API_EVENT_JSON_MAX);
    int rc;

    if (body == NULL) return ERR_DISK_IO;
    rc = cb_events_json_snapshot(body, API_EVENT_JSON_MAX, length_out);
    if (rc != AEGIS_OK) {
        free(body);
        return rc;
    }
    *body_out = body;
    return AEGIS_OK;
}

static int api_route(sqlite3 *db, const char *path,
                     char **body_out, size_t *length_out,
                     int *status_out, const char **reason_out) {
    static const char not_found[] = "{\"error\":\"not found\"}";

    *status_out = 200;
    *reason_out = "OK";
    if (strcmp(path, "/api/status") == 0)
        return api_query_json(db, api_status_sql, body_out, length_out);
    if (strcmp(path, "/api/files") == 0)
        return api_query_json(db, api_files_sql, body_out, length_out);
    if (strcmp(path, "/api/nodes") == 0)
        return api_query_json(db, api_nodes_sql, body_out, length_out);
    if (strcmp(path, "/api/events") == 0)
        return api_events_json(body_out, length_out);
    *status_out = 404;
    *reason_out = "Not Found";
    return api_copy_body(not_found, body_out, length_out);
}

static int api_response(aegis_conn_t *conn, int status, const char *reason,
                        const char *body, size_t body_length) {
    char header[512];
    int length = snprintf(header, sizeof(header),
        "HTTP/1.1 %d %s\r\nContent-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %zu\r\nAccess-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type, Authorization\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        status, reason, body_length);

    if (length < 0 || (size_t)length >= sizeof(header)) return ERR_INVALID_ARG;
    if (net_send_all(conn, header, (size_t)length) != AEGIS_OK) return ERR_NET_TIMEOUT;
    return body_length > 0u ? net_send_all(conn, body, body_length) : AEGIS_OK;
}

static int api_read_request(aegis_conn_t *conn, char *request) {
    size_t length = 0u;

    memset(request, 0, API_REQUEST_MAX + 1u);
    while (length < API_REQUEST_MAX) {
        int rc = net_recv_all(conn, request + length, 1u);
        if (rc != AEGIS_OK) return rc;
        length++;
        if (length >= 4u && memcmp(request + length - 4u, "\r\n\r\n", 4u) == 0)
            return AEGIS_OK;
    }
    return ERR_INVALID_ARG;
}

static int api_authorize(const char *request, const char *expected) {
    const char *line = strstr(request, "\r\n");
    char token[AEGIS_TOKEN_MAX_LEN];

    if (expected == NULL || expected[0] == '\0') return AEGIS_OK;
    if (line == NULL) return ERR_UNAUTHORIZED;
    line += 2;
    while (*line != '\0' && !(line[0] == '\r' && line[1] == '\n')) {
        const char *end = strstr(line, "\r\n");

        if (end == NULL) return ERR_UNAUTHORIZED;
        if ((size_t)(end - line) >= sizeof("Authorization:") - 1u &&
            strncasecmp(line, "Authorization:", sizeof("Authorization:") - 1u) == 0) {
            const char *value = line + sizeof("Authorization:") - 1u;
            const char *bearer;
            size_t length;

            while (value < end && (*value == ' ' || *value == '\t')) value++;
            if ((size_t)(end - value) < sizeof("Bearer ") - 1u ||
                strncasecmp(value, "Bearer ", sizeof("Bearer ") - 1u) != 0)
                return ERR_UNAUTHORIZED;
            bearer = value + sizeof("Bearer ") - 1u;
            length = (size_t)(end - bearer);
            while (length > 0u &&
                   (bearer[length - 1u] == ' ' || bearer[length - 1u] == '\t'))
                length--;
            if (length == 0u || length >= sizeof(token)) return ERR_UNAUTHORIZED;
            memcpy(token, bearer, length);
            token[length] = '\0';
            return auth_verify_handshake(expected, token);
        }
        line = end + 2;
    }
    return ERR_UNAUTHORIZED;
}

static void api_handle_client(aegis_conn_t *conn, sqlite3 *db,
                              const char *expected_token) {
    static const char bad_request[] = "{\"error\":\"invalid request\"}";
    static const char unauthorized[] = "{\"error\":\"unauthorized\"}";
    static const char method_error[] = "{\"error\":\"method not allowed\"}";
    static const char db_error[] = "{\"error\":\"telemetry unavailable\"}";
    char request[API_REQUEST_MAX + 1u];
    char method[16];
    char path[API_PATH_MAX];
    char version[16];
    char *body = NULL;
    char *query;
    const char *reason = "OK";
    size_t body_length = 0u;
    int status = 200;
    int rc;

    rc = api_read_request(conn, request);
    if (rc != AEGIS_OK) {
        int code = rc == ERR_INVALID_ARG ? 431 : 400;
        (void)api_response(conn, code,
            code == 431 ? "Request Header Fields Too Large" : "Bad Request",
            bad_request, sizeof(bad_request) - 1u);
        return;
    }
    if (sscanf(request, "%15s %1023s %15s", method, path, version) != 3 ||
        (strcmp(version, "HTTP/1.1") != 0 && strcmp(version, "HTTP/1.0") != 0)) {
        (void)api_response(conn, 400, "Bad Request", "{}", 2u);
        return;
    }
    query = strchr(path, '?');
    if (query != NULL) *query = '\0';
    if (strcmp(method, "OPTIONS") == 0) {
        (void)api_response(conn, 204, "No Content", NULL, 0u);
        return;
    }
    if (strcmp(method, "GET") != 0) {
        (void)api_response(conn, 405, "Method Not Allowed",
                           method_error, sizeof(method_error) - 1u);
        return;
    }
    if (api_authorize(request, expected_token) != AEGIS_OK) {
        (void)api_response(conn, 401, "Unauthorized",
                           unauthorized, sizeof(unauthorized) - 1u);
        return;
    }
    rc = api_route(db, path, &body, &body_length, &status, &reason);
    if (rc != AEGIS_OK) {
        (void)api_response(conn, 500, "Internal Server Error",
                           db_error, sizeof(db_error) - 1u);
    } else {
        (void)api_response(conn, status, reason, body, body_length);
    }
    free(body);
}

static int api_db_path(char *path, size_t capacity,
                       const char *configured_directory) {
    const char *directory = configured_directory;
    int length;

    if (directory == NULL || directory[0] == '\0')
        directory = getenv("AEGIS_DATA_DIR");
    if (directory == NULL || directory[0] == '\0') directory = "./data";
    length = snprintf(path, capacity, "%s%scoordinator.db", directory,
                      directory[strlen(directory) - 1u] == '/' ? "" : "/");
    return length < 0 || (size_t)length >= capacity ? ERR_INVALID_ARG : AEGIS_OK;
}

static bool api_loopback(const char *ip) {
    return strcmp(ip, "127.0.0.1") == 0 || strcasecmp(ip, "localhost") == 0;
}

static bool api_allow_local_insecure_bind(void) {
    const char *value = getenv("AEGIS_HTTP_ALLOW_INSECURE_BIND");

    return value != NULL &&
           (strcmp(value, "1") == 0 || strcasecmp(value, "true") == 0);
}

void *coord_http_api_thread(void *coord_ctx) {
    coord_ctx_t *ctx = coord_ctx;
    aegis_config_t config;
    sqlite3 *db = NULL;
    SSL_CTX *tls = NULL;
    char db_path[PATH_MAX];
    bool insecure_local_bind;
    int listener = -1;
    int sqlite_rc;
    int rc;
    uint16_t port = API_PORT;

    atomic_store(&api_stop, false);
    if (ctx != NULL) {
        config = ctx->cfg;
        port = ctx->http_port;
    } else if (aegis_load_config(&config) != AEGIS_OK) {
        return NULL;
    }
    insecure_local_bind = !config.tls_enabled && config.auth_token[0] == '\0' &&
                          api_allow_local_insecure_bind();
    if (!api_loopback(config.bind_ip) &&
        (!config.tls_enabled || config.auth_token[0] == '\0') &&
        !insecure_local_bind) {
        AEGIS_LOG_ERR("api: public bind requires TLS and AEGIS_CLIENT_TOKEN");
        return NULL;
    }
    if (!api_loopback(config.bind_ip) && insecure_local_bind) {
        AEGIS_LOG_WARN("api: AEGIS_HTTP_ALLOW_INSECURE_BIND enabled; "
                       "keep unauthenticated HTTP on a local Docker network only");
    }
    if (api_db_path(db_path, sizeof(db_path),
                    ctx != NULL ? ctx->data_dir : NULL) != AEGIS_OK) return NULL;
    sqlite_rc = sqlite3_open_v2(db_path, &db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, NULL);
    if (sqlite_rc != SQLITE_OK) goto cleanup;
    sqlite_rc = sqlite3_busy_timeout(db, API_TIMEOUT_MS);
    if (sqlite_rc != SQLITE_OK) goto cleanup;
    if (!api_has_json(db)) {
        AEGIS_LOG_ERR("api: SQLite JSON support is required");
        goto cleanup;
    }
    if (config.tls_enabled) {
        tls = net_tls_server_ctx(config.tls_cert_path, config.tls_key_path);
        if (tls == NULL) goto cleanup;
    }
    listener = net_listen(config.bind_ip, port, API_LISTEN_BACKLOG);
    if (listener < 0) goto cleanup;
    net_ignore_sigpipe();

    while (!atomic_load(&api_stop) && (ctx == NULL || ctx->running != 0)) {
        struct pollfd fd = {listener, POLLIN, 0};
        int poll_rc = poll(&fd, 1u, API_STOP_POLL_MS);

        if (poll_rc == 0) continue;
        if (poll_rc < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if ((fd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) break;
        if ((fd.revents & POLLIN) == 0) continue;
        {
            int client_fd = accept(listener, NULL, NULL);
            aegis_conn_t conn;

            if (client_fd < 0) {
                if (errno == EINTR) continue;
                break;
            }
            rc = net_conn_init(&conn, client_fd, tls, true, API_TIMEOUT_MS);
            if (rc == AEGIS_OK) api_handle_client(&conn, db, config.auth_token);
            net_conn_close(&conn);
        }
    }
cleanup:
    if (listener >= 0) (void)close(listener);
    if (tls != NULL) SSL_CTX_free(tls);
    if (db != NULL) (void)sqlite3_close(db);
    return NULL;
}

void coord_http_api_stop(void) {
    atomic_store(&api_stop, true);
}
