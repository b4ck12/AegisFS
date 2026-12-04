#include "aegis_coord_internal.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop_signal = 0;
static coord_ctx_t          *g_active_ctx  = NULL;

typedef struct {
    coord_ctx_t *ctx;
    int          cfd;
} conn_task_t;

static void handle_stop_signal(int sig) {
    (void)sig;
    g_stop_signal = 1;
    if (g_active_ctx != NULL) {
        g_active_ctx->running = 0;
    }
}

static int install_signal_handlers(void) {
    struct sigaction sa;
    net_ignore_sigpipe();

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop_signal;
    sigemptyset(&sa.sa_mask);

    if (sigaction(SIGINT, &sa, NULL) != 0 ||
        sigaction(SIGTERM, &sa, NULL) != 0) {
        return ERR_DISK_IO;
    }
    return AEGIS_OK;
}

static int ensure_dir_recursive(const char *dir_path) {
    char tmp[320];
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
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
                return ERR_DISK_IO;
            }
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
        return ERR_DISK_IO;
    }
    return AEGIS_OK;
}

static uint16_t parse_env_port(const char *name, uint16_t fallback) {
    const char *val = getenv(name);
    char *end = NULL;
    long p = 0;

    if (val == NULL || val[0] == '\0') {
        return fallback;
    }
    p = strtol(val, &end, 10);
    if (end != val && *end == '\0' && p > 0 && p <= 65535) {
        return (uint16_t)p;
    }
    return fallback;
}

static int parse_cli_and_env(coord_ctx_t *ctx, int argc, char **argv) {
    const char *data_env = NULL;
    const char *tls_alt = NULL;
    int rc = aegis_load_config(&ctx->cfg);
    if (rc != AEGIS_OK) {
        return rc;
    }

    if (getenv("AEGIS_PORT") == NULL) {
        ctx->cfg.port = parse_env_port("AEGIS_COORD_PORT", ctx->cfg.port);
    }
    ctx->http_port = parse_env_port("AEGIS_HTTP_PORT",
                                    parse_env_port("AEGIS_UI_PORT",
                                                   AEGIS_COORD_HTTP_PORT_DEFAULT));

    tls_alt = getenv("AEGIS_TLS_ENABLE");
    if (!ctx->cfg.tls_enabled && tls_alt != NULL &&
        (strcmp(tls_alt, "1") == 0 || strcmp(tls_alt, "true") == 0)) {
        ctx->cfg.tls_enabled = true;
    }

    data_env = getenv("AEGIS_DATA_DIR");
    if (data_env != NULL && data_env[0] != '\0') {
        snprintf(ctx->data_dir, sizeof(ctx->data_dir), "%s", data_env);
    } else {
        snprintf(ctx->data_dir, sizeof(ctx->data_dir), "./data");
    }

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            char *end = NULL;
            long p = strtol(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || p <= 0 || p > 65535) {
                return ERR_INVALID_ARG;
            }
            ctx->cfg.port = (uint16_t)p;
        } else if (strcmp(argv[i], "--http-port") == 0 && i + 1 < argc) {
            char *end = NULL;
            long p = strtol(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || p <= 0 || p > 65535) {
                return ERR_INVALID_ARG;
            }
            ctx->http_port = (uint16_t)p;
        } else if (strcmp(argv[i], "--data-dir") == 0 && i + 1 < argc) {
            snprintf(ctx->data_dir, sizeof(ctx->data_dir), "%s", argv[++i]);
        } else {
            return ERR_INVALID_ARG;
        }
    }

    snprintf(ctx->tmp_dir, sizeof(ctx->tmp_dir), "%s/tmp", ctx->data_dir);
    return AEGIS_OK;
}

static void conn_worker_task(void *arg) {
    conn_task_t *task = (conn_task_t *)arg;
    aegis_conn_t conn;

    if (task == NULL) {
        return;
    }

    if (net_conn_init(&conn, task->cfd, task->ctx->tls_ctx,
                      true, task->ctx->cfg.io_timeout_ms) != AEGIS_OK) {
        close(task->cfd);
        free(task);
        return;
    }

    coord_service_handle_conn(task->ctx, &conn);
    net_conn_close(&conn);
    free(task);
}

int main(int argc, char **argv) {
    coord_ctx_t ctx;
    char db_path[320];
    pthread_t http_tid;
    pthread_t repair_tid;
    bool db_opened = false;
    bool http_started = false;
    bool repair_started = false;
    int exit_code = EXIT_FAILURE;

    memset(&ctx, 0, sizeof(ctx));
    ctx.listen_fd = -1;

    if (install_signal_handlers() != AEGIS_OK) {
        AEGIS_LOG_ERR("Failed to install signal handlers");
        return EXIT_FAILURE;
    }

    if (parse_cli_and_env(&ctx, argc, argv) != AEGIS_OK) {
        AEGIS_LOG_ERR("Usage: %s [--port <rpc_port>] [--http-port <http_port>] [--data-dir <dir>]",
                      argv[0]);
        return EXIT_FAILURE;
    }

    if (ensure_dir_recursive(ctx.data_dir) != AEGIS_OK ||
        ensure_dir_recursive(ctx.tmp_dir) != AEGIS_OK) {
        AEGIS_LOG_ERR("Failed to create data/tmp directories under '%s'", ctx.data_dir);
        goto cleanup;
    }

    snprintf(db_path, sizeof(db_path), "%s/coordinator.db", ctx.data_dir);
    if (coord_db_open(&ctx, db_path) != AEGIS_OK) {
        AEGIS_LOG_ERR("Failed to open SQLite database at '%s'", db_path);
        goto cleanup;
    }
    db_opened = true;

    if (ctx.cfg.tls_enabled) {
        ctx.tls_ctx = net_tls_server_ctx(ctx.cfg.tls_cert_path, ctx.cfg.tls_key_path);
        if (ctx.tls_ctx == NULL) {
            AEGIS_LOG_ERR("TLS enabled but failed to load cert='%s' key='%s'",
                          ctx.cfg.tls_cert_path, ctx.cfg.tls_key_path);
            goto cleanup;
        }
    }

    ctx.cb_hub = cb_hub_create();
    if (ctx.cb_hub == NULL) {
        AEGIS_LOG_ERR("Failed to initialize CallbackHub");
        goto cleanup;
    }

    ctx.pool = pool_create(AEGIS_COORD_POOL_WORKERS, AEGIS_COORD_POOL_QUEUE);
    if (ctx.pool == NULL) {
        AEGIS_LOG_ERR("Failed to create Coordinator worker thread pool");
        goto cleanup;
    }

    ctx.listen_fd = net_listen(ctx.cfg.bind_ip, ctx.cfg.port, 128);
    if (ctx.listen_fd < 0) {
        AEGIS_LOG_ERR("Failed to bind Coordinator RPC socket on %s:%u",
                      ctx.cfg.bind_ip, (unsigned)ctx.cfg.port);
        goto cleanup;
    }

    ctx.running  = 1;
    g_active_ctx = &ctx;

    if (pthread_create(&http_tid, NULL, coord_http_api_thread, &ctx) != 0) {
        AEGIS_LOG_ERR("Failed to start Coordinator HTTP telemetry thread");
        ctx.running = 0;
        goto cleanup;
    }
    http_started = true;

    if (pthread_create(&repair_tid, NULL, coord_repair_thread, &ctx) != 0) {
        AEGIS_LOG_ERR("Failed to start Coordinator repair monitor thread");
        ctx.running = 0;
        goto cleanup;
    }
    repair_started = true;

    AEGIS_LOG_INFO("aegis-coordinator listening on %s:%u (HTTP :%u, db='%s', tls=%s)",
                   ctx.cfg.bind_ip, (unsigned)ctx.cfg.port, (unsigned)ctx.http_port,
                   db_path, ctx.cfg.tls_enabled ? "on" : "off");

    while (ctx.running && !g_stop_signal) {
        struct pollfd pfd;
        pfd.fd      = ctx.listen_fd;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        int prc = poll(&pfd, 1, 250);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            AEGIS_LOG_ERR("Coordinator poll() failed: %s", strerror(errno));
            break;
        }
        if (prc == 0 || (pfd.revents & POLLIN) == 0) {
            continue;
        }

        int cfd = accept(ctx.listen_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            if (!ctx.running || g_stop_signal) {
                break;
            }
            AEGIS_LOG_WARN("accept() failed: %s", strerror(errno));
            continue;
        }

        conn_task_t *task = (conn_task_t *)malloc(sizeof(*task));
        if (task == NULL) {
            close(cfd);
            continue;
        }
        task->ctx = &ctx;
        task->cfd = cfd;

        if (pool_submit(ctx.pool, conn_worker_task, task) != AEGIS_OK) {
            close(cfd);
            free(task);
        }
    }

    exit_code = EXIT_SUCCESS;

cleanup:
    ctx.running  = 0;
    g_active_ctx = NULL;

    if (ctx.listen_fd >= 0) {
        close(ctx.listen_fd);
        ctx.listen_fd = -1;
    }
    if (ctx.pool != NULL) {
        pool_destroy(ctx.pool);
        ctx.pool = NULL;
    }
    if (repair_started) {
        pthread_join(repair_tid, NULL);
    }
    if (http_started) {
        pthread_join(http_tid, NULL);
    }
    if (ctx.cb_hub != NULL) {
        cb_hub_destroy(ctx.cb_hub);
        ctx.cb_hub = NULL;
    }
    if (ctx.tls_ctx != NULL) {
        SSL_CTX_free(ctx.tls_ctx);
        ctx.tls_ctx = NULL;
    }
    if (db_opened) {
        coord_db_close(&ctx);
    }

    AEGIS_LOG_INFO("aegis-coordinator stopped cleanly");
    return exit_code;
}
