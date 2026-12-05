#include "aegis_coord_internal.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

int cb_handle_watch(cb_hub_t *hub, aegis_conn_t *conn,
                    const aegis_proto_hdr_t *request_hdr);
int cb_events_json_snapshot(char *out, size_t capacity, size_t *written_out);

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static void make_pair(const char *client_id, aegis_conn_t *server,
                      aegis_conn_t *client) {
    int fds[2];

    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    CHECK(net_conn_init(server, fds[0], NULL, true, 2000) == AEGIS_OK);
    CHECK(net_conn_init(client, fds[1], NULL, false, 2000) == AEGIS_OK);
    CHECK(snprintf(server->peer_id, sizeof(server->peer_id), "%s", client_id) > 0);
}

static aegis_proto_hdr_t receive_frame(aegis_conn_t *conn,
                                       rpc_event_push_t *event_out) {
    aegis_proto_hdr_t header;
    void *payload = NULL;

    memset(&header, 0, sizeof(header));
    CHECK(net_recv_frame(conn, &header, &payload,
                         (uint32_t)sizeof(rpc_event_push_t)) == AEGIS_OK);
    if (header.msg_type == (uint8_t)OP_EVENT_PUSH) {
        CHECK(header.payload_len == sizeof(rpc_event_push_t));
        CHECK(payload != NULL);
        memcpy(event_out, payload, sizeof(*event_out));
    } else {
        CHECK(header.payload_len == 0u);
    }
    free(payload);
    return header;
}

static void expect_no_frame(aegis_conn_t *client) {
    struct pollfd descriptor = {client->fd, POLLIN, 0};
    int rc;

    do {
        rc = poll(&descriptor, 1u, 300);
    } while (rc < 0 && errno == EINTR);
    CHECK(rc == 0);
}

static cb_hub_t *test_callback_stream_and_audit(void) {
    aegis_conn_t server_a;
    aegis_conn_t server_b;
    aegis_conn_t client_a;
    aegis_conn_t client_b;
    aegis_proto_hdr_t watch;
    aegis_proto_hdr_t received;
    aegis_file_meta_t file;
    rpc_event_push_t event;
    cb_hub_t *hub = cb_hub_create();
    char audit[16384];
    char *ring_audit = malloc(512u * 1024u);
    size_t audit_length = 0u;
    size_t ring_length = 0u;
    size_t i;

    CHECK(hub != NULL);
    CHECK(ring_audit != NULL);
    make_pair("client-a", &server_a, &client_a);
    make_pair("client-b", &server_b, &client_b);

    memset(&watch, 0, sizeof(watch));
    watch.msg_type = (uint8_t)OP_WATCH_EVENTS;
    watch.request_id = 101u;
    CHECK(cb_handle_watch(hub, &server_a, &watch) == AEGIS_OK);
    memset(&event, 0, sizeof(event));
    received = receive_frame(&client_a, &event);
    CHECK(received.msg_type == (uint8_t)OP_WATCH_EVENTS);
    CHECK(received.request_id == 101u);
    CHECK(received.status_code == AEGIS_OK);

    memset(&watch, 0, sizeof(watch));
    watch.msg_type = (uint8_t)OP_WATCH_EVENTS;
    watch.request_id = 202u;
    CHECK(cb_handle_watch(hub, &server_b, &watch) == AEGIS_OK);
    received = receive_frame(&client_b, &event);
    CHECK(received.msg_type == (uint8_t)OP_WATCH_EVENTS);
    CHECK(received.request_id == 202u);

    memset(&file, 0, sizeof(file));
    (void)snprintf(file.file_id, sizeof(file.file_id),
                   "00000000-0000-4000-8000-000000000001");
    (void)snprintf(file.name, sizeof(file.name), "report.txt");
    (void)snprintf(file.sha256, sizeof(file.sha256), "%064d", 0);
    file.version = 7;
    file.size_bytes = 4096;
    file.health = FILE_HEALTHY;
    file.replica_count = 1u;
    (void)snprintf(file.replica_nodes[0], sizeof(file.replica_nodes[0]),
                   "storage-1");
    file.updated_unix_ms = 1700000000000LL;

    cb_broadcast_event(hub, EVENT_FILE_UPDATED, &file, "client-a",
                       "upload \"committed\"\n");
    memset(&event, 0, sizeof(event));
    received = receive_frame(&client_b, &event);
    CHECK(received.msg_type == (uint8_t)OP_EVENT_PUSH);
    CHECK(received.request_id != 0u);
    CHECK(event.event_type == EVENT_FILE_UPDATED);
    CHECK(aegis_ntohll((uint64_t)event.file.version) == 7u);
    CHECK(strcmp(event.file.name, "report.txt") == 0);
    expect_no_frame(&client_a);

    cb_broadcast_event(hub, EVENT_FILE_CONFLICT, &file, "client-b", "base version changed");
    memset(&event, 0, sizeof(event));
    received = receive_frame(&client_a, &event);
    CHECK(received.msg_type == (uint8_t)OP_EVENT_PUSH);
    CHECK(event.event_type == EVENT_FILE_CONFLICT);
    expect_no_frame(&client_b);

    CHECK(cb_events_json_snapshot(audit, sizeof(audit), &audit_length) == AEGIS_OK);
    CHECK(audit_length == strlen(audit));
    CHECK(strstr(audit, "FILE_UPDATED") != NULL);
    CHECK(strstr(audit, "upload \\\"committed\\\"\\u000a") != NULL);
    CHECK(strstr(audit, "FILE_CONFLICT") != NULL);
    CHECK(strstr(audit, "base version changed") != NULL);

    cb_unregister_subscriber(hub, "client-b");
    cb_broadcast_event(hub, EVENT_REPAIR_DONE, &file, "client-b", "repair done");
    memset(&event, 0, sizeof(event));
    received = receive_frame(&client_a, &event);
    CHECK(received.msg_type == (uint8_t)OP_EVENT_PUSH);
    CHECK(event.event_type == EVENT_REPAIR_DONE);
    expect_no_frame(&client_b);

    net_conn_close(&client_a);
    cb_broadcast_event(hub, EVENT_FILE_UPDATED, &file, "client-b", "peer closed");
    cb_unregister_subscriber(hub, "client-a");
    net_conn_close(&server_a);
    net_conn_close(&server_b);
    net_conn_close(&client_b);

    for (i = 0u; i < 205u; i++)
        cb_broadcast_event(hub, EVENT_REPAIR_DONE, NULL, NULL, "ring event");
    CHECK(cb_events_json_snapshot(ring_audit, 512u * 1024u,
                                  &ring_length) == AEGIS_OK);
    CHECK(ring_length == strlen(ring_audit));
    CHECK(strstr(ring_audit, "\"event_id\":9,") == NULL);
    CHECK(strstr(ring_audit, "\"event_id\":10,") != NULL);
    CHECK(strstr(ring_audit, "\"event_id\":209,") != NULL);
    CHECK(strstr(ring_audit, "ring event") != NULL);
    free(ring_audit);
    printf("[PASS] callback stream, origin filtering, audit, and cleanup\n");
    return hub;
}

static int create_api_database(const char *path) {
    static const char schema[] =
        "CREATE TABLE files(file_id TEXT PRIMARY KEY,name TEXT,current_version INTEGER,"
        "sha256 TEXT,size_bytes INTEGER,status TEXT,updated_at INTEGER);"
        "CREATE TABLE replicas(file_id TEXT,version INTEGER,node_id TEXT,storage_key TEXT,"
        "verified_at INTEGER,PRIMARY KEY(file_id,version,node_id));"
        "CREATE TABLE storage_nodes(node_id TEXT PRIMARY KEY,address TEXT,status TEXT,"
        "free_bytes INTEGER,last_seen INTEGER);"
        "INSERT INTO files VALUES('file-1','report.txt',2,'abc',4096,'DEGRADED',1234);"
        "INSERT INTO replicas VALUES('file-1',2,'storage-1','key',1234);"
        "INSERT INTO storage_nodes VALUES('storage-1','127.0.0.1:9101','ONLINE',8192,1234);"
        "INSERT INTO storage_nodes VALUES('storage-2','127.0.0.1:9102','OFFLINE',0,1200);";
    sqlite3 *db = NULL;
    int rc = sqlite3_open(path, &db);

    if (rc == SQLITE_OK) rc = sqlite3_exec(db, schema, NULL, NULL, NULL);
    if (db != NULL && sqlite3_close(db) != SQLITE_OK && rc == SQLITE_OK)
        rc = SQLITE_ERROR;
    return rc == SQLITE_OK ? AEGIS_OK : ERR_DB_IO;
}

static int http_get(const char *path, char *response, size_t capacity) {
    aegis_conn_t conn;
    char request[2048];
    char *header_end;
    char *content_length;
    char *parse_end;
    size_t received = 0u;
    size_t body_length;
    size_t body_received;
    int fd = net_connect("127.0.0.1", AEGIS_COORD_HTTP_PORT_DEFAULT, 500);
    int request_length;
    int rc = ERR_NET_TIMEOUT;

    if (fd < 0) return ERR_UNAVAILABLE_OFFLINE;
    if (net_conn_init(&conn, fd, NULL, false, 2000) != AEGIS_OK) {
        close(fd);
        return ERR_NET_TIMEOUT;
    }
    request_length = snprintf(request, sizeof(request),
        "GET %s HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n", path);
    if (request_length < 0 || (size_t)request_length >= sizeof(request) ||
        net_send_all(&conn, request, (size_t)request_length) != AEGIS_OK)
        goto cleanup;

    while (received + 1u < capacity) {
        if (net_recv_all(&conn, response + received, 1u) != AEGIS_OK) goto cleanup;
        received++;
        if (received >= 4u &&
            memcmp(response + received - 4u, "\r\n\r\n", 4u) == 0) break;
    }
    if (received + 1u >= capacity) goto cleanup;
    response[received] = '\0';
    header_end = strstr(response, "\r\n\r\n");
    content_length = strstr(response, "Content-Length: ");
    if (header_end == NULL || content_length == NULL) goto cleanup;
    body_length = (size_t)strtoul(content_length + strlen("Content-Length: "),
                                  &parse_end, 10);
    if (parse_end == content_length + strlen("Content-Length: ") ||
        body_length >= capacity) goto cleanup;
    body_received = received - (size_t)(header_end + 4 - response);
    while (body_received < body_length) {
        size_t chunk = body_length - body_received;
        if (chunk > capacity - received - 1u) goto cleanup;
        if (net_recv_all(&conn, response + received, chunk) != AEGIS_OK) goto cleanup;
        received += chunk;
        body_received += chunk;
    }
    response[received] = '\0';
    rc = AEGIS_OK;

cleanup:
    net_conn_close(&conn);
    return rc;
}

static void test_http_endpoints(void) {
    char directory[] = "/tmp/aegis_p3_test_XXXXXX";
    char database[512];
    coord_ctx_t ctx;
    const size_t response_capacity = 2u * 1024u * 1024u;
    char *response = malloc(response_capacity);
    pthread_t server;
    struct timespec pause = {0, 100000000L};
    bool ready = false;
    int i;

    CHECK(response != NULL);
    CHECK(mkdtemp(directory) != NULL);
    CHECK(snprintf(database, sizeof(database), "%s/coordinator.db", directory) > 0);
    CHECK(create_api_database(database) == AEGIS_OK);
    CHECK(setenv("AEGIS_BIND_IP", "127.0.0.1", 1) == 0);
    CHECK(setenv("AEGIS_TLS_ENABLED", "0", 1) == 0);
    CHECK(unsetenv("AEGIS_CLIENT_TOKEN") == 0);
    CHECK(setenv("AEGIS_DATA_DIR", "./p3-api-must-use-coord-context", 1) == 0);
    memset(&ctx, 0, sizeof(ctx));
    CHECK(aegis_load_config(&ctx.cfg) == AEGIS_OK);
    ctx.http_port = AEGIS_COORD_HTTP_PORT_DEFAULT;
    CHECK(snprintf(ctx.data_dir, sizeof(ctx.data_dir), "%s", directory) > 0);
    ctx.running = 1;
    CHECK(pthread_create(&server, NULL, coord_http_api_thread, &ctx) == 0);

    for (i = 0; i < 50; i++) {
        if (http_get("/api/status", response, response_capacity) == AEGIS_OK &&
            strstr(response, "\"total_files\":1") != NULL) {
            ready = true;
            break;
        }
        (void)nanosleep(&pause, NULL);
    }
    CHECK(ready);
    CHECK(strstr(response, "\"alive_nodes\":1") != NULL);
    CHECK(strstr(response, "\"offline_nodes\":1") != NULL);
    CHECK(strstr(response, "\"degraded_files\":1") != NULL);

    CHECK(http_get("/api/files", response, response_capacity) == AEGIS_OK);
    CHECK(strstr(response, "\"name\":\"report.txt\"") != NULL);
    CHECK(strstr(response, "\"replicas\":[\"storage-1\"]") != NULL);
    CHECK(http_get("/api/nodes", response, response_capacity) == AEGIS_OK);
    CHECK(strstr(response, "\"last_seen_ms\":1234") != NULL);
    CHECK(http_get("/api/events", response, response_capacity) == AEGIS_OK);
    CHECK(strstr(response, "\"event_type\":\"REPAIR_DONE\"") != NULL);
    CHECK(strstr(response, "ring event") != NULL);

    ctx.running = 0;
    CHECK(pthread_join(server, NULL) == 0);
    CHECK(unlink(database) == 0);
    CHECK(rmdir(directory) == 0);
    free(response);
    printf("[PASS] HTTP status, files, nodes, and events endpoints\n");
}

int main(void) {
    cb_hub_t *hub;

    aegis_log_set_level(AEGIS_LOG_LVL_WARN);
    net_ignore_sigpipe();
    hub = test_callback_stream_and_audit();
    test_http_endpoints();
    cb_hub_destroy(hub);
    printf("ALL CALLBACK UNIT TESTS PASSED!\n");
    return 0;
}
