#include "aegis_common.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

int disk_validate_key(const char *key);
int disk_receive_object(aegis_conn_t *conn, const char *dir, const char *key,
                        int64_t size, const char *expected, char hash[AEGIS_SHA256_HEX]);

static const char key[] = "a58d9850-1000-4000-a000-100000000001_v1";

static void put(const char *root, const char *source, const char *bytes,
                const char *expected, int result) {
    aegis_conn_t sender = {0}, receiver = {0};
    char sent[AEGIS_SHA256_HEX], received[AEGIS_SHA256_HEX];
    int pair[2];
    FILE *fp = fopen(source, "wb");
    assert(fp);
    assert(fwrite(bytes, 1, strlen(bytes), fp) == strlen(bytes));
    assert(fclose(fp) == 0);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(net_conn_init(&sender, pair[0], NULL, false, 2000) == AEGIS_OK);
    assert(net_conn_init(&receiver, pair[1], NULL, false, 2000) == AEGIS_OK);
    assert(net_send_file_stream(&sender, source, sent) == AEGIS_OK);
    assert(disk_receive_object(&receiver, root, key, (int64_t)strlen(bytes),
                               expected ? expected : sent, received) == result);
    net_conn_close(&sender);
    net_conn_close(&receiver);
}

int main(void) {
    char root[] = "/tmp/aegis-p6-XXXXXX";
    char tmp[128], objects[128], source[128], destination[256];
    char expected[AEGIS_SHA256_HEX], actual[AEGIS_SHA256_HEX];
    assert(disk_validate_key(key) == AEGIS_OK);
    assert(disk_validate_key("../etc/passwd") == ERR_INVALID_ARG);
    assert(disk_validate_key("a58d9850-1000-4000-a000-100000000001_v0") == ERR_INVALID_ARG);
    assert(mkdtemp(root));
    assert(snprintf(tmp, sizeof(tmp), "%s/tmp", root) > 0);
    assert(snprintf(objects, sizeof(objects), "%s/objects", root) > 0);
    assert(snprintf(source, sizeof(source), "%s/source", root) > 0);
    assert(snprintf(destination, sizeof(destination), "%s/%s.dat", objects, key) > 0);
    assert(mkdir(tmp, 0700) == 0 && mkdir(objects, 0700) == 0);
    put(root, source, "original", NULL, AEGIS_OK);
    assert(sha256_file(source, expected) == AEGIS_OK);
    put(root, source, "original", NULL, AEGIS_OK);
    put(root, source, "other", expected, ERR_SHA256_MISMATCH);
    put(root, source, "other", NULL, ERR_SHA256_MISMATCH);
    assert(sha256_file(destination, actual) == AEGIS_OK && strcmp(actual, expected) == 0);
    assert(unlink(source) == 0 && unlink(destination) == 0);
    assert(rmdir(tmp) == 0 && rmdir(objects) == 0 && rmdir(root) == 0);
    puts("P6 disk tests passed");
    return 0;
}
