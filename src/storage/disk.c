#include "aegis_common.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DISK_PUBLISH_RING_CAP 256u

typedef struct {
    uint64_t epoch;
    char     key[AEGIS_STORAGE_KEY_LEN];
} disk_publish_entry_t;

static pthread_mutex_t      publish_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint64_t             publish_epoch = 0;
static uint64_t             durable_epoch = 0;
static disk_publish_entry_t publish_ring[DISK_PUBLISH_RING_CAP];

static uint64_t record_publish_event_unlocked(const char *key) {
    ++publish_epoch;
    disk_publish_entry_t *slot = &publish_ring[publish_epoch % DISK_PUBLISH_RING_CAP];
    memset(slot, 0, sizeof(*slot));
    slot->epoch = publish_epoch;
    snprintf(slot->key, sizeof(slot->key), "%s", key);
    return publish_epoch;
}

/* Conservatively treats ring wraparound since scan_epoch as a potential match so a
   stale inventory scan can never unlink an object published after the scan began. */
static bool key_published_after_unlocked(const char *key, uint64_t scan_epoch) {
    if (publish_epoch <= scan_epoch) {
        return false;
    }
    if (publish_epoch - scan_epoch > DISK_PUBLISH_RING_CAP) {
        return true;
    }
    for (uint64_t e = scan_epoch + 1u; e <= publish_epoch; ++e) {
        const disk_publish_entry_t *slot = &publish_ring[e % DISK_PUBLISH_RING_CAP];
        if (slot->epoch == e && strcmp(slot->key, key) == 0) {
            return true;
        }
    }
    return false;
}

static int fsync_objects_dir(const char *objects_dir, uint64_t sync_epoch) {
    int dir_fd = open(objects_dir, O_RDONLY | O_DIRECTORY);
    if (dir_fd < 0) {
        return ERR_DISK_IO;
    }
    int rc = fsync(dir_fd) == 0 ? AEGIS_OK : ERR_DISK_IO;
    if (close(dir_fd) != 0) {
        rc = ERR_DISK_IO;
    }
    if (rc == AEGIS_OK && sync_epoch > 0) {
        if (pthread_mutex_lock(&publish_mutex) != 0) {
            return ERR_DISK_IO;
        }
        if (sync_epoch > durable_epoch) {
            durable_epoch = sync_epoch;
        }
        if (pthread_mutex_unlock(&publish_mutex) != 0) {
            return ERR_DISK_IO;
        }
    }
    return rc;
}

int disk_validate_key(const char *key) {
    if (key == NULL || strnlen(key, AEGIS_STORAGE_KEY_LEN) >= AEGIS_STORAGE_KEY_LEN ||
        strlen(key) < 39u) {
        return ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < 36u; ++i) {
        if (i == 8u || i == 13u || i == 18u || i == 23u) {
            if (key[i] != '-') {
                return ERR_INVALID_ARG;
            }
        } else if (!((key[i] >= '0' && key[i] <= '9') ||
                     (key[i] >= 'a' && key[i] <= 'f'))) {
            return ERR_INVALID_ARG;
        }
    }
    if (key[36] != '_' || key[37] != 'v' || key[38] < '1' || key[38] > '9') {
        return ERR_INVALID_ARG;
    }
    for (size_t i = 39u; key[i] != '\0'; ++i) {
        if (key[i] < '0' || key[i] > '9') {
            return ERR_INVALID_ARG;
        }
    }
    errno = 0;
    intmax_t version = strtoimax(key + 38, NULL, 10);
    return (errno != 0 || version <= 0 || version > INT64_MAX) ? ERR_INVALID_ARG : AEGIS_OK;
}

uint64_t disk_get_publish_epoch(void) {
    uint64_t epoch = 0;
    if (pthread_mutex_lock(&publish_mutex) == 0) {
        epoch = publish_epoch;
        pthread_mutex_unlock(&publish_mutex);
    }
    return epoch;
}

int disk_receive_object(aegis_conn_t *conn, const char *dir, const char *key,
                        int64_t size, const char *expected, char hash[AEGIS_SHA256_HEX]) {
    char tmp[PATH_MAX], dest[PATH_MAX], objects[PATH_MAX];
    char existing[AEGIS_SHA256_HEX];
    int rc = ERR_DISK_IO;
    int directory_fd = -1;
    bool tmp_created = false;
    bool need_fsync = false;
    uint64_t sync_target_epoch = 0;

    if (!conn || !dir || !expected || !hash || disk_validate_key(key) != AEGIS_OK ||
        size < 0 || size > AEGIS_MAX_FILE_SIZE) {
        return ERR_INVALID_ARG;
    }
    int a = snprintf(tmp, sizeof(tmp), "%s/tmp/put-XXXXXX", dir);
    int b = snprintf(dest, sizeof(dest), "%s/objects/%s.dat", dir, key);
    int c = snprintf(objects, sizeof(objects), "%s/objects", dir);
    if (a < 0 || a >= PATH_MAX || b < 0 || b >= PATH_MAX || c < 0 || c >= PATH_MAX) {
        return ERR_INVALID_ARG;
    }

    int fd = mkstemp(tmp);
    if (fd < 0) {
        return ERR_DISK_IO;
    }
    tmp_created = true;
    if (close(fd) != 0) {
        goto cleanup;
    }
    rc = net_recv_file_stream(conn, tmp, size, hash);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }
    if (strcmp(expected, hash) != 0) {
        rc = ERR_SHA256_MISMATCH;
        goto cleanup;
    }

    rc = ERR_DISK_IO;
    directory_fd = open(objects, O_RDONLY | O_DIRECTORY);
    if (directory_fd < 0) {
        goto cleanup;
    }

    /* Retry up to 3 times if another thread unlinks or replaces dest while we hash it
       outside publish_mutex. Never hold publish_mutex across 50 MiB SHA-256 or fsync. */
    for (int attempt = 0; attempt < 3; ++attempt) {
        struct stat st_before, st_after;
        uint64_t seen_epoch = 0;

        if (pthread_mutex_lock(&publish_mutex) != 0) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }
        if (stat(dest, &st_before) != 0) {
            if (errno == ENOENT && rename(tmp, dest) == 0) {
                sync_target_epoch = record_publish_event_unlocked(key);
                need_fsync = true;
                rc = AEGIS_OK;
            } else {
                rc = ERR_DISK_IO;
            }
            if (pthread_mutex_unlock(&publish_mutex) != 0) {
                rc = ERR_DISK_IO;
            }
            break;
        }

        seen_epoch = publish_epoch;
        if (pthread_mutex_unlock(&publish_mutex) != 0) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }

        int hash_rc = sha256_file(dest, existing);

        if (pthread_mutex_lock(&publish_mutex) != 0) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }
        if (stat(dest, &st_after) != 0) {
            int saved_errno = errno;
            if (pthread_mutex_unlock(&publish_mutex) != 0) {
                rc = ERR_DISK_IO;
                goto cleanup;
            }
            if (saved_errno == ENOENT) {
                continue;
            }
            rc = ERR_DISK_IO;
            break;
        }
        if (st_after.st_dev != st_before.st_dev ||
            st_after.st_ino != st_before.st_ino ||
            st_after.st_size != st_before.st_size ||
            key_published_after_unlocked(key, seen_epoch)) {
            if (pthread_mutex_unlock(&publish_mutex) != 0) {
                rc = ERR_DISK_IO;
                goto cleanup;
            }
            continue;
        }

        if (hash_rc != AEGIS_OK) {
            rc = hash_rc;
        } else if (strcmp(existing, hash) != 0) {
            rc = ERR_SHA256_MISMATCH;
        } else {
            rc = AEGIS_OK;
            /* A concurrent retry seeing existing dest must not ACK before fsync()
               for the original rename() has completed. */
            if (durable_epoch < seen_epoch) {
                sync_target_epoch = seen_epoch;
                need_fsync = true;
            }
        }
        if (pthread_mutex_unlock(&publish_mutex) != 0) {
            rc = ERR_DISK_IO;
        }
        break;
    }

    if (rc == AEGIS_OK && need_fsync) {
        if (fsync(directory_fd) != 0) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }
        if (pthread_mutex_lock(&publish_mutex) != 0) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }
        if (sync_target_epoch > durable_epoch) {
            durable_epoch = sync_target_epoch;
        }
        if (pthread_mutex_unlock(&publish_mutex) != 0) {
            rc = ERR_DISK_IO;
            goto cleanup;
        }
    }

cleanup:
    if (directory_fd >= 0 && close(directory_fd) != 0) {
        rc = ERR_DISK_IO;
    }
    if (tmp_created && unlink(tmp) != 0 && errno != ENOENT) {
        rc = ERR_DISK_IO;
    }
    return rc;
}

static int delete_object_internal(const char *dir, const char *key,
                                  bool check_epoch, uint64_t scan_epoch,
                                  bool *skipped_out) {
    char dest[PATH_MAX], objects[PATH_MAX];
    bool unlinked = false;
    uint64_t sync_epoch = 0;
    int rc = ERR_DISK_IO;

    if (skipped_out != NULL) {
        *skipped_out = false;
    }
    if (!dir || disk_validate_key(key) != AEGIS_OK) {
        return ERR_INVALID_ARG;
    }
    int a = snprintf(dest, sizeof(dest), "%s/objects/%s.dat", dir, key);
    int b = snprintf(objects, sizeof(objects), "%s/objects", dir);
    if (a < 0 || a >= PATH_MAX || b < 0 || b >= PATH_MAX) {
        return ERR_INVALID_ARG;
    }

    if (pthread_mutex_lock(&publish_mutex) != 0) {
        return ERR_DISK_IO;
    }
    if (check_epoch && key_published_after_unlocked(key, scan_epoch)) {
        if (skipped_out != NULL) {
            *skipped_out = true;
        }
        rc = AEGIS_OK;
    } else if (unlink(dest) == 0) {
        unlinked = true;
        /* Explicit OP_DELETE_FILE advances publish_epoch so a concurrent inventory scan
           re-scans; heartbeat pruning does not advance it to avoid self-wraparound. */
        if (!check_epoch) {
            sync_epoch = record_publish_event_unlocked(key);
        }
        rc = AEGIS_OK;
    } else if (errno == ENOENT) {
        rc = AEGIS_OK;
    } else {
        rc = ERR_DISK_IO;
    }
    if (pthread_mutex_unlock(&publish_mutex) != 0) {
        return ERR_DISK_IO;
    }

    if (rc == AEGIS_OK && unlinked) {
        rc = fsync_objects_dir(objects, sync_epoch);
    }
    return rc;
}

int disk_delete_object(const char *dir, const char *key) {
    return delete_object_internal(dir, key, false, 0, NULL);
}

int disk_prune_object(const char *dir, const char *key, uint64_t scan_epoch,
                      bool *skipped_out) {
    return delete_object_internal(dir, key, true, scan_epoch, skipped_out);
}
