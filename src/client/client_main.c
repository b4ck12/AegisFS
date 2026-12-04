
#include "aegis_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define AEGIS_DEFAULT_UI_PORT 8081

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

    options.ui_port = AEGIS_DEFAULT_UI_PORT;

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
