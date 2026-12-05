#include "aegis_client_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>

typedef enum {
    CLI_HELP = 0,
    CLI_UPLOAD,
    CLI_DOWNLOAD,
    CLI_LS,
    CLI_STATUS,
    CLI_SYNC,
    CLI_DAEMON
} cli_command_t;

typedef struct {
    cli_command_t command;
    const char *local_path;
    const char *dfs_name;
    bool no_cache;
    uint16_t ui_port;
} cli_options_t;

void cli_print_usage(FILE *out)
{
    fprintf(out,
        "AegisFS Client\n"
        "\n"
        "Usage:\n"
        "  aegis-client upload <local_path> <dfs_name>\n"
        "  aegis-client download [--no-cache]"
        " <dfs_name> <local_path>\n"
        "  aegis-client ls\n"
        "  aegis-client status\n"
        "  aegis-client sync\n"
        "  aegis-client daemon [--ui-port <port>]\n"
        "  aegis-client --help\n");
}

static int cli_parse_port(
    const char *value,
    uint16_t *port_out)
{
    char *end = NULL;
    long port;

    if (value == NULL ||
        port_out == NULL ||
        value[0] == '\0') {
        return ERR_INVALID_ARG;
    }

    for (const char *p = value; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return ERR_INVALID_ARG;
        }
    }

    errno = 0;
    port = strtol(value, &end, 10);

    if (errno != 0 ||
        end == value ||
        *end != '\0' ||
        port < 1 ||
        port > UINT16_MAX) {
        return ERR_INVALID_ARG;
    }

    *port_out = (uint16_t)port;

    return AEGIS_OK;
}

int cli_parse_args(
    int argc,
    char *argv[],
    cli_options_t *options_out)
{
    cli_options_t options = {0};

    if (argc < 2 ||
        argv == NULL ||
        options_out == NULL) {
        return ERR_INVALID_ARG;
    }

    options.ui_port = AEGIS_CLIENT_UI_PORT_DEFAULT;

    if (strcmp(argv[1], "--help") == 0 ||
        strcmp(argv[1], "-h") == 0) {

        if (argc != 2) {
            return ERR_INVALID_ARG;
        }

        options.command = CLI_HELP;

    } else if (strcmp(argv[1], "upload") == 0) {

        if (argc != 4) {
            return ERR_INVALID_ARG;
        }

        options.command = CLI_UPLOAD;
        options.local_path = argv[2];
        options.dfs_name = argv[3];

    } else if (strcmp(argv[1], "download") == 0) {

        options.command = CLI_DOWNLOAD;

        if (argc == 5 &&
            strcmp(argv[2], "--no-cache") == 0) {

            options.no_cache = true;
            options.dfs_name = argv[3];
            options.local_path = argv[4];

        } else if (argc == 4 &&
                   argv[2][0] != '-') {

            options.dfs_name = argv[2];
            options.local_path = argv[3];

        } else {
            return ERR_INVALID_ARG;
        }

    } else if (strcmp(argv[1], "ls") == 0) {

        if (argc != 2) {
            return ERR_INVALID_ARG;
        }

        options.command = CLI_LS;

    } else if (strcmp(argv[1], "status") == 0) {

        if (argc != 2) {
            return ERR_INVALID_ARG;
        }

        options.command = CLI_STATUS;

    } else if (strcmp(argv[1], "sync") == 0) {

        if (argc != 2) {
            return ERR_INVALID_ARG;
        }

        options.command = CLI_SYNC;

    } else if (strcmp(argv[1], "daemon") == 0) {

        options.command = CLI_DAEMON;

        if (argc == 4 &&
            strcmp(argv[2], "--ui-port") == 0) {

            int rc = cli_parse_port(
                argv[3],
                &options.ui_port
            );

            if (rc != AEGIS_OK) {
                return rc;
            }

        } else if (argc != 2) {
            return ERR_INVALID_ARG;
        }

    } else {
        return ERR_INVALID_ARG;
    }

    if (options.local_path != NULL &&
        options.local_path[0] == '\0') {
        return ERR_INVALID_ARG;
    }

    if (options.dfs_name != NULL) {
        int rc = aegis_validate_logical_name(
            options.dfs_name
        );

        if (rc != AEGIS_OK) {
            return rc;
        }
    }

    *options_out = options;

    return AEGIS_OK;
}

static const char *cli_env_or_default(const char *name, const char *fallback)
{
    const char *value = getenv(name);
    return value != NULL && value[0] != '\0' ? value : fallback;
}

static int cli_list_files(client_ctx_t *ctx)
{
    if (!state_is_online(ctx)) {
        aegis_cached_file_t *entries = NULL;
        size_t count = 0;
        int rc = cache_list_entries(ctx, &entries, &count);
        if (rc == AEGIS_OK) {
            for (size_t i = 0; i < count; ++i) {
                printf("%s\tv%lld\tSTALE_UNVERIFIED\n", entries[i].name,
                       (long long)entries[i].version);
            }
        }
        free(entries);
        return rc;
    }

    aegis_conn_t conn = {0};
    aegis_proto_hdr_t hdr = {0};
    void *payload = NULL;
    int rc = state_connect_and_auth(ctx, AEGIS_CLIENT_PING_TIMEOUT_MS, &conn);
    if (rc != AEGIS_OK) {
        return rc;
    }

    uint64_t request_id = state_next_req_id(ctx);
    rc = net_send_frame(&conn, OP_LIST_FILES, request_id, AEGIS_OK, NULL, 0);
    if (rc == AEGIS_OK) {
        rc = net_recv_frame(&conn, &hdr, &payload, AEGIS_MAX_FILE_SIZE);
    }
    if (rc == AEGIS_OK) {
        if (hdr.msg_type != OP_LIST_FILES || hdr.request_id != request_id ||
            hdr.payload_len % sizeof(aegis_file_meta_t) != 0) {
            rc = ERR_INVALID_ARG;
        } else {
            rc = hdr.status_code;
        }
    }

    if (rc == AEGIS_OK) {
        const aegis_file_meta_t *files = payload;
        size_t count = hdr.payload_len / sizeof(*files);
        for (size_t i = 0; i < count; ++i) {
            aegis_file_meta_t meta = {0};
            client_meta_from_wire(&files[i], &meta);
            printf("%s\tv%lld\t%s\n", meta.name, (long long)meta.version, meta.sha256);
        }
    }
    free(payload);
    net_conn_close(&conn);
    return rc;
}

static int cli_sync_queue(client_ctx_t *ctx)
{
    int rc;
    do {
        rc = syncer_run_once(ctx);
    } while (rc == AEGIS_OK);
    return rc == ERR_NOT_FOUND ? AEGIS_OK : rc;
}

static int cli_report_upload(client_ctx_t *ctx, const char *op_id)
{
    sqlite3_stmt *stmt = NULL;
    const char *sql = "SELECT sync_state, conflict_note FROM pending_ops WHERE operation_id=?";
    int rc = ERR_DB_IO;

    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) == SQLITE_OK &&
        sqlite3_bind_text(stmt, 1, op_id, -1, SQLITE_STATIC) == SQLITE_OK &&
        sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char *state = sqlite3_column_text(stmt, 0);
        const unsigned char *note = sqlite3_column_text(stmt, 1);
        if (state != NULL && note != NULL) {
            printf("%s %s", (const char *)state, op_id);
            if (note[0] != '\0') {
                printf(" %s", (const char *)note);
            }
            putchar('\n');
            rc = AEGIS_OK;
        }
    }
    if (sqlite3_finalize(stmt) != SQLITE_OK) {
        rc = ERR_DB_IO;
    }
    return rc;
}

static int cli_upload(client_ctx_t *ctx, const cli_options_t *options)
{
    char op_id[AEGIS_UUID_STR_LEN] = {0};
    int64_t base_version = 0;
    int rc = cache_get_base_version(ctx, options->dfs_name, &base_version);
    if (rc == AEGIS_OK) {
        rc = queue_enqueue_upload(ctx, options->local_path,
                                  options->dfs_name, base_version, op_id);
    }
    if (rc != AEGIS_OK) {
        return rc;
    }

    if (state_is_online(ctx)) {
        rc = cli_sync_queue(ctx);
        if (rc != AEGIS_OK) {
            fprintf(stderr, "Upload saved locally (%s), sync error %d\n", op_id, rc);
        }
    }
    int report_rc = cli_report_upload(ctx, op_id);
    return rc == AEGIS_OK ? report_rc : rc;
}

static int cli_daemon(client_ctx_t *ctx)
{
    void *(*const workers[])(void *) = {
        state_ping_thread, state_watch_thread, syncer_thread, ui_http_thread
    };
    pthread_t threads[sizeof(workers) / sizeof(workers[0])];
    size_t started = 0;
    sigset_t stop_signals;
    sigset_t old_mask;
    int signal_number = 0;
    int rc = AEGIS_OK;

    if (sigemptyset(&stop_signals) != 0 ||
        sigaddset(&stop_signals, SIGINT) != 0 ||
        sigaddset(&stop_signals, SIGTERM) != 0 ||
        pthread_sigmask(SIG_BLOCK, &stop_signals, &old_mask) != 0) {
        return ERR_INVALID_ARG;
    }

    for (; started < sizeof(workers) / sizeof(workers[0]); ++started) {
        if (pthread_create(&threads[started], NULL, workers[started], ctx) != 0) {
            rc = ERR_DB_IO;
            goto cleanup;
        }
    }
    if (sigwait(&stop_signals, &signal_number) != 0) {
        rc = ERR_INVALID_ARG;
    }

cleanup:
    if (pthread_mutex_lock(&ctx->state_mutex) == 0) {
        ctx->running = 0;
        if (pthread_cond_broadcast(&ctx->sync_cond) != 0) {
            rc = ERR_DB_IO;
        }
        if (pthread_mutex_unlock(&ctx->state_mutex) != 0) {
            rc = ERR_DB_IO;
        }
    } else {
        rc = ERR_DB_IO;
    }
    for (size_t i = 0; i < started; ++i) {
        if (pthread_join(threads[i], NULL) != 0) {
            rc = ERR_DB_IO;
        }
    }
    if (pthread_sigmask(SIG_SETMASK, &old_mask, NULL) != 0) {
        rc = ERR_INVALID_ARG;
    }
    return rc;
}

int main(int argc, char *argv[])
{
    cli_options_t options = {0};
    client_ctx_t ctx = {0};
    uint16_t coord_port;
    int rc = cli_parse_args(argc, argv, &options);

    if (rc != AEGIS_OK || options.command == CLI_HELP) {
        cli_print_usage(rc == AEGIS_OK ? stdout : stderr);
        return rc == AEGIS_OK ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    const char *coord_host = cli_env_or_default("AEGIS_COORD_HOST", "127.0.0.1");
    const char *data_dir = cli_env_or_default("AEGIS_DATA_DIR", "./data");
    const char *client_id = cli_env_or_default("AEGIS_CLIENT_ID", "client-a");
    if (cli_parse_port(cli_env_or_default("AEGIS_COORD_PORT", "9000"), &coord_port) != AEGIS_OK ||
        (options.command == CLI_DAEMON && argc == 2 &&
         cli_parse_port(cli_env_or_default("AEGIS_UI_PORT", "8081"), &options.ui_port) != AEGIS_OK) ||
        strlen(coord_host) >= sizeof(ctx.coord_host) ||
        strlen(data_dir) >= sizeof(ctx.data_dir) ||
        strlen(client_id) >= sizeof(ctx.client_id)) {
        fprintf(stderr, "Invalid client configuration\n");
        return EXIT_FAILURE;
    }
    net_ignore_sigpipe();
    rc = cache_open_ctx(&ctx, data_dir, coord_host, coord_port, client_id);
    if (rc != AEGIS_OK) {
        fprintf(stderr, "Cannot open client data directory (error %d)\n", rc);
        return EXIT_FAILURE;
    }

    if (options.command != CLI_DAEMON) {
        rc = state_ping_once(&ctx);
        if (rc != AEGIS_OK && rc != ERR_UNAVAILABLE_OFFLINE && rc != ERR_NET_TIMEOUT) {
            goto cleanup;
        }
    }

    switch (options.command) {
        case CLI_UPLOAD:
            rc = cli_upload(&ctx, &options);
            break;
        case CLI_DOWNLOAD: {
            bool used_cache = false;
            bool stale = false;
            rc = cache_read_file(&ctx, options.dfs_name, options.local_path,
                                 options.no_cache, &used_cache, &stale);
            if (rc == AEGIS_OK) {
                printf("%s %s\n", stale ? "STALE_UNVERIFIED" :
                       (used_cache ? "CACHE_HIT" : "DOWNLOADED"), options.local_path);
            }
            break;
        }
        case CLI_LS:
            rc = cli_list_files(&ctx);
            break;
        case CLI_STATUS:
            printf("%s\n", state_is_online(&ctx) ? "ONLINE" : "OFFLINE");
            rc = AEGIS_OK;
            break;
        case CLI_SYNC:
            rc = cli_sync_queue(&ctx);
            break;
        case CLI_DAEMON:
            ctx.ui_port = options.ui_port;
            rc = cli_daemon(&ctx);
            break;
        case CLI_HELP:
            break;
    }

cleanup:
    cache_close_ctx(&ctx);
    if (rc != AEGIS_OK) {
        fprintf(stderr, "Client command failed (error %d)\n", rc);
    }
    return rc == AEGIS_OK ? EXIT_SUCCESS : EXIT_FAILURE;
}
