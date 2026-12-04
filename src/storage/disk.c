#include "aegis_common.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static pthread_mutex_t publish_mutex = PTHREAD_MUTEX_INITIALIZER;

int disk_validate_key(const char *key) {
    if (key == NULL || strnlen(key, AEGIS_STORAGE_KEY_LEN) >= AEGIS_STORAGE_KEY_LEN ||
        strlen(key) < 39u) {
        return ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < 36u; ++i) {
        if (i == 8u || i == 13u || i == 18u || i == 23u) {
            if (key[i] != '-') return ERR_INVALID_ARG;
        } else if (strchr("0123456789abcdef", key[i]) == NULL) {
            return ERR_INVALID_ARG;
        }
    }
    if (key[36] != '_' || key[37] != 'v' || key[38] < '1' || key[38] > '9')
        return ERR_INVALID_ARG;
    for (size_t i = 39; key[i]; ++i)
        if (key[i] < '0' || key[i] > '9') return ERR_INVALID_ARG;
    errno = 0;
    intmax_t version = strtoimax(key + 38, NULL, 10);
    return errno || version > INT64_MAX ? ERR_INVALID_ARG : AEGIS_OK;
}

int disk_receive_object(aegis_conn_t *conn, const char *dir, const char *key,
                        int64_t size, const char *expected, char hash[AEGIS_SHA256_HEX]) {
    char tmp[PATH_MAX], dest[PATH_MAX], objects[PATH_MAX];
    char existing[AEGIS_SHA256_HEX];
    int rc = ERR_DISK_IO;
    int directory_fd = -1;
    bool locked = false;
    if (!conn || !dir || !expected || !hash || disk_validate_key(key) != AEGIS_OK ||
        size < 0 || size > AEGIS_MAX_FILE_SIZE) return ERR_INVALID_ARG;
    int a = snprintf(tmp, sizeof(tmp), "%s/tmp/put-XXXXXX", dir);
    int b = snprintf(dest, sizeof(dest), "%s/objects/%s.dat", dir, key);
    int c = snprintf(objects, sizeof(objects), "%s/objects", dir);
    if (a < 0 || a >= PATH_MAX || b < 0 || b >= PATH_MAX || c < 0 || c >= PATH_MAX)
        return ERR_INVALID_ARG;
    int fd = mkstemp(tmp);
    if (fd < 0) return ERR_DISK_IO;
    if (close(fd) != 0) goto cleanup;
    rc = net_recv_file_stream(conn, tmp, size, hash);
    if (rc != AEGIS_OK) goto cleanup;
    if (strcmp(expected, hash) != 0) {
        rc = ERR_SHA256_MISMATCH;
        goto cleanup;
    }
    rc = ERR_DISK_IO;
    directory_fd = open(objects, O_RDONLY | O_DIRECTORY);
    if (directory_fd < 0 || pthread_mutex_lock(&publish_mutex) != 0) goto cleanup;
    locked = true;
    if (access(dest, F_OK) == 0) {
        rc = sha256_file(dest, existing);
        if (rc == AEGIS_OK && strcmp(existing, hash) != 0) rc = ERR_SHA256_MISMATCH;
    } else if (errno == ENOENT && rename(tmp, dest) == 0) {
        rc = AEGIS_OK;
    }
cleanup:
    if (locked && pthread_mutex_unlock(&publish_mutex) != 0) rc = ERR_DISK_IO;
    if (rc == AEGIS_OK && fsync(directory_fd) != 0) rc = ERR_DISK_IO;
    if (directory_fd >= 0 && close(directory_fd) != 0) rc = ERR_DISK_IO;
    if (unlink(tmp) != 0 && errno != ENOENT) rc = ERR_DISK_IO;
    return rc;
}
