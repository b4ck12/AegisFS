#include "aegis_client_internal.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int write_file_str(const char *path, const char *content) {
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }
    size_t len = strlen(content);
    if (len > 0u && fwrite(content, 1u, len, fp) != len) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    return 0;
}

static int http_roundtrip(uint16_t port, const char *raw_req, char *resp_out, size_t resp_cap) {
    int fd = -1;
    size_t total = 0u;
    size_t req_len = strlen(raw_req);
    size_t sent = 0u;

    for (int attempt = 0; attempt < 20; ++attempt) {
        fd = net_connect("127.0.0.1", port, 2000);
        if (fd >= 0) {
            break;
        }
        struct timespec ts = {0, 50 * 1000 * 1000L};
        nanosleep(&ts, NULL);
    }
    if (fd < 0) {
        return -1;
    }

    while (sent < req_len) {
        ssize_t n = send(fd, raw_req + sent, req_len - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)n;
    }

    while (total < resp_cap - 1u) {
        ssize_t n = recv(fd, resp_out + total, resp_cap - 1u - total, 0);
        if (n <= 0) {
            break;
        }
        total += (size_t)n;
    }
    resp_out[total] = '\0';
    close(fd);
    return (int)total;
}

static void exec_sql_assert(sqlite3 *db, const char *sql) {
    char *errmsg = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &errmsg);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "SQL failed: %s\n", errmsg ? errmsg : "unknown");
        sqlite3_free(errmsg);
    }
    assert(rc == SQLITE_OK);
}

int main(void) {
    const uint16_t port = 19881u;
    char tmp_dir[128];
    char web_dir[192];
    char path_buf[256];
    char resp[8192];
    client_ctx_t ctx;
    pthread_t ui_tid;

    net_ignore_sigpipe();
    aegis_log_set_level(AEGIS_LOG_LVL_WARN);

    snprintf(tmp_dir, sizeof(tmp_dir), "/tmp/aegis_ui_test_XXXXXX");
    assert(mkdtemp(tmp_dir) != NULL);

    snprintf(web_dir, sizeof(web_dir), "%s/web", tmp_dir);
    assert(mkdir(web_dir, 0755) == 0);

    snprintf(path_buf, sizeof(path_buf), "%s/index.html", web_dir);
    assert(write_file_str(path_buf, "<!doctype html><h1>AegisFS UI Test</h1>") == 0);
    snprintf(path_buf, sizeof(path_buf), "%s/app.js", web_dir);
    assert(write_file_str(path_buf, "console.log('aegisfs');") == 0);
    snprintf(path_buf, sizeof(path_buf), "%s/styles.css", web_dir);
    assert(write_file_str(path_buf, "body{margin:0;}") == 0);

    assert(setenv("AEGIS_UI_WEB_DIR", web_dir, 1) == 0);
    assert(setenv("AEGIS_UI_BIND_IP", "127.0.0.1", 1) == 0);
    assert(setenv("AEGIS_COORD_HTTP_URL", "http://localhost:8080", 1) == 0);

    assert(cache_open_ctx(&ctx, tmp_dir, "coordinator", 9000u, "client-a") == AEGIS_OK);
    ctx.ui_port = port;

    /* Seed real cached file on disk + cached_files and pending_ops rows into local.db. */
    char cached_path[256];
    char cached_sha[AEGIS_SHA256_HEX];
    char sql_buf[1024];
    snprintf(cached_path, sizeof(cached_path), "%s/cache/1111", tmp_dir);
    assert(write_file_str(cached_path, "cached-offline-payload") == 0);
    assert(sha256_file(cached_path, cached_sha) == AEGIS_OK);

    snprintf(sql_buf, sizeof(sql_buf),
             "INSERT INTO cached_files "
             "(file_id, name, version, sha256, size_bytes, cache_state, local_path, updated_at) "
             "VALUES "
             "('11111111-1111-4111-8111-111111111111', 'report.txt', 2, '%s', "
             " 22, 'STALE_UNVERIFIED', '%s', 1700000100000);",
             cached_sha, cached_path);
    exec_sql_assert(ctx.db, sql_buf);

    exec_sql_assert(ctx.db,
        "INSERT INTO pending_ops "
        "(operation_id, op_type, file_name, base_version, pending_path, sha256, size_bytes, "
        " sync_state, conflict_note, created_at) "
        "VALUES "
        "('22222222-2222-4222-8222-222222222222', 'UPLOAD', 'offline_notes.txt', 0, "
        " '/data/pending/2222', 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb', "
        " 512, 'PENDING', '', 1700000200000),"
        "('33333333-3333-4333-8333-333333333333', 'UPDATE', 'report.txt', 1, "
        " '/data/pending/3333', 'cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc', "
        " 2048, 'CONFLICT', 'saved \"report.conflict-client-a-1700.txt\"', 1700000300000);");

    assert(pthread_create(&ui_tid, NULL, ui_http_thread, &ctx) == 0);

    /* 1. GET /local/status while OFFLINE */
    assert(http_roundtrip(port, "GET /local/status HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "\"client_id\":\"client-a\"") != NULL);
    assert(strstr(resp, "\"state\":\"OFFLINE\"") != NULL);
    assert(strstr(resp, "\"pending_count\":1") != NULL);
    assert(strstr(resp, "\"conflict_count\":1") != NULL);
    assert(strstr(resp, "\"coord_api_url\":\"http://localhost:8080\"") != NULL);

    /* 2. Transition ONLINE -> GET /local/status reflects real state */
    state_set_online(&ctx, true, 1700000999000LL);
    assert(http_roundtrip(port, "GET /local/status?t=1 HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "\"state\":\"ONLINE\"") != NULL);
    assert(strstr(resp, "\"last_ping_ms\":1700000999000") != NULL);

    /* 3. GET /local/files */
    assert(http_roundtrip(port, "GET /local/files HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "\"name\":\"report.txt\"") != NULL);
    assert(strstr(resp, "\"cache_state\":\"STALE_UNVERIFIED\"") != NULL);

    /* 4. GET /local/queue (including JSON quote escaping check) */
    assert(http_roundtrip(port, "GET /local/queue HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "\"file_name\":\"offline_notes.txt\"") != NULL);
    assert(strstr(resp, "\"sync_state\":\"PENDING\"") != NULL);
    assert(strstr(resp, "\\\"report.conflict-client-a-1700.txt\\\"") != NULL);

    /* 5. Static assets & allowlist path-traversal guard */
    assert(http_roundtrip(port, "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "text/html") != NULL);
    assert(strstr(resp, "AegisFS UI Test") != NULL);

    assert(http_roundtrip(port, "GET /../../etc/passwd HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 404 Not Found") != NULL);

    /* 6. Same-Origin policy (no wildcard CORS *) + OPTIONS/Method guard */
    assert(strstr(resp, "Access-Control-Allow-Origin: *") == NULL);

    assert(http_roundtrip(port, "OPTIONS /local/status HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 204 No Content") != NULL);
    assert(strstr(resp, "Access-Control-Allow-Origin: *") == NULL);

    assert(http_roundtrip(port, "POST /local/status HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 405 Method Not Allowed") != NULL);

    /* 7. Interactive Upload CSRF guard, path validation, and real pending_ops enqueue */
    assert(http_roundtrip(port,
                          "POST /local/upload?name=web_note.txt HTTP/1.1\r\n"
                          "Host: localhost\r\n"
                          "Content-Length: 5\r\n\r\nhello",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 403 Forbidden") != NULL);

    assert(http_roundtrip(port,
                          "POST /local/upload?name=../escape.txt HTTP/1.1\r\n"
                          "Host: localhost\r\n"
                          "X-Aegis-UI: 1\r\n"
                          "Content-Length: 5\r\n\r\nhello",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 400 Bad Request") != NULL);

    assert(http_roundtrip(port,
                          "POST /local/upload?name=web_note.txt HTTP/1.1\r\n"
                          "Host: localhost\r\n"
                          "X-Aegis-UI: 1\r\n"
                          "Content-Length: 17\r\n\r\nuploaded from web",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 201 Created") != NULL);
    assert(strstr(resp, "\"name\":\"web_note.txt\"") != NULL);
    assert(strstr(resp, "\"queued\":true") != NULL);

    assert(http_roundtrip(port, "GET /local/queue HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "\"file_name\":\"web_note.txt\"") != NULL);

    /* 8. Interactive Download while OFFLINE (reads real cached file -> STALE_UNVERIFIED) */
    state_set_online(&ctx, false, 1700001000000LL);
    assert(http_roundtrip(port,
                          "GET /local/download?name=report.txt HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "X-Aegis-Source: STALE_UNVERIFIED") != NULL);
    assert(strstr(resp, "cached-offline-payload") != NULL);

    assert(http_roundtrip(port,
                          "GET /local/download?name=../etc/passwd HTTP/1.1\r\nHost: localhost\r\n\r\n",
                          resp, sizeof(resp)) > 0);
    assert(strstr(resp, "HTTP/1.1 400 Bad Request") != NULL);

    /* Remove pending payload staged by web_note.txt upload before rmdir cleanup. */
    char staged_pending[AEGIS_CLIENT_MAX_PATH_BUF];
    if (queue_latest_pending_path(&ctx, "web_note.txt", staged_pending) == AEGIS_OK) {
        unlink(staged_pending);
    }

    /* Clean thread shutdown & zero leaks */
    ctx.running = 0;
    assert(pthread_join(ui_tid, NULL) == 0);
    cache_close_ctx(&ctx);

    unlink(cached_path);
    snprintf(path_buf, sizeof(path_buf), "%s/index.html", web_dir);
    unlink(path_buf);
    snprintf(path_buf, sizeof(path_buf), "%s/app.js", web_dir);
    unlink(path_buf);
    snprintf(path_buf, sizeof(path_buf), "%s/styles.css", web_dir);
    unlink(path_buf);
    rmdir(web_dir);

    snprintf(path_buf, sizeof(path_buf), "%s/local.db", tmp_dir);
    unlink(path_buf);
    snprintf(path_buf, sizeof(path_buf), "%s/local.db-wal", tmp_dir);
    unlink(path_buf);
    snprintf(path_buf, sizeof(path_buf), "%s/local.db-shm", tmp_dir);
    unlink(path_buf);
    snprintf(path_buf, sizeof(path_buf), "%s/cache", tmp_dir);
    rmdir(path_buf);
    snprintf(path_buf, sizeof(path_buf), "%s/pending", tmp_dir);
    rmdir(path_buf);
    snprintf(path_buf, sizeof(path_buf), "%s/tmp", tmp_dir);
    rmdir(path_buf);
    rmdir(tmp_dir);

    printf("[PASS] test_ui_http (status, files, queue, upload, download, static, traversal-block, CORS, clean shutdown)\n");
    return 0;
}
