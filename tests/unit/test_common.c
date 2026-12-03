#include "aegis_common.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void test_codec(void) {
    aegis_proto_hdr_t in_hdr;
    aegis_proto_hdr_t out_hdr;
    uint8_t wire[AEGIS_HDR_SIZE];

    assert(aegis_ntohll(aegis_htonll(0x0102030405060708ULL)) == 0x0102030405060708ULL);

    memset(&in_hdr, 0, sizeof(in_hdr));
    in_hdr.magic         = AEGIS_MAGIC;
    in_hdr.version       = (uint8_t)AEGIS_PROTO_VER;
    in_hdr.msg_type      = (uint8_t)OP_UPLOAD_START;
    in_hdr.flags         = AEGIS_FLAG_RESPONSE;
    in_hdr.request_id    = 424242ULL;
    in_hdr.status_code   = AEGIS_OK;
    in_hdr.payload_len   = 128u;
    in_hdr.payload_crc32 = 0x12345678u;

    assert(codec_pack_hdr(&in_hdr, wire) == AEGIS_OK);
    assert(codec_unpack_hdr(wire, &out_hdr) == AEGIS_OK);
    assert(out_hdr.magic == AEGIS_MAGIC);
    assert(out_hdr.version == AEGIS_PROTO_VER);
    assert(out_hdr.msg_type == (uint8_t)OP_UPLOAD_START);
    assert(out_hdr.flags == AEGIS_FLAG_RESPONSE);
    assert(out_hdr.request_id == 424242ULL);
    assert(out_hdr.payload_len == 128u);
    assert(out_hdr.payload_crc32 == 0x12345678u);

    /* Giả lập lỗi 1 bit trên đường truyền -> phải bị bắt bởi header_crc32 */
    wire[10] ^= 0xFFu;
    assert(codec_unpack_hdr(wire, &out_hdr) == ERR_SHA256_MISMATCH);
    printf("[PASS] test_codec\n");
}

static void test_crypto_hash(void) {
    const char *abc_path = "/tmp/aegis_test_abc.txt";
    char hex[AEGIS_SHA256_HEX];
    char u1[AEGIS_UUID_STR_LEN];
    char u2[AEGIS_UUID_STR_LEN];
    FILE *fp = NULL;

    /* Chuẩn IEEE 802.3 CRC32("123456789") == 0xCBF43926 */
    assert(crc32_compute("123456789", 9) == 0xCBF43926u);

    fp = fopen(abc_path, "wb");
    assert(fp != NULL);
    assert(fwrite("abc", 1, 3, fp) == 3);
    fclose(fp);

    assert(sha256_file(abc_path, hex) == AEGIS_OK);
    assert(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    unlink(abc_path);

    assert(aegis_gen_uuid(u1) == AEGIS_OK);
    assert(aegis_gen_uuid(u2) == AEGIS_OK);
    assert(strlen(u1) == 36);
    assert(u1[14] == '4');
    assert(strcmp(u1, u2) != 0);
    printf("[PASS] test_crypto_hash\n");
}

static void test_auth_and_paths(void) {
    assert(aegis_validate_logical_name("report_v1.pdf") == AEGIS_OK);
    assert(aegis_validate_logical_name("notes-2026.txt") == AEGIS_OK);
    assert(aegis_validate_logical_name("") == ERR_INVALID_ARG);
    assert(aegis_validate_logical_name("..") == ERR_INVALID_ARG);
    assert(aegis_validate_logical_name("../etc/passwd") == ERR_INVALID_ARG);
    assert(aegis_validate_logical_name("dir/file.txt") == ERR_INVALID_ARG);
    assert(aegis_validate_logical_name("bad\nname.txt") == ERR_INVALID_ARG);

    assert(auth_verify_handshake("secret-token-123", "secret-token-123") == AEGIS_OK);
    assert(auth_verify_handshake("secret-token-123", "wrong-token") == ERR_UNAUTHORIZED);
    assert(auth_verify_handshake("secret-token-123", NULL) == ERR_UNAUTHORIZED);
    assert(auth_verify_handshake("", "anything") == AEGIS_OK);
    printf("[PASS] test_auth_and_paths\n");
}

typedef struct {
    pthread_mutex_t mu;
    int             count;
} pool_counter_t;

static void inc_task(void *arg) {
    pool_counter_t *c = (pool_counter_t *)arg;
    pthread_mutex_lock(&c->mu);
    c->count++;
    pthread_mutex_unlock(&c->mu);
}

static void test_threadpool(void) {
    pool_counter_t ctr;
    aegis_pool_t *pool = NULL;

    pthread_mutex_init(&ctr.mu, NULL);
    ctr.count = 0;

    pool = pool_create(4, 8);
    assert(pool != NULL);
    for (int i = 0; i < 64; ++i) {
        assert(pool_submit(pool, inc_task, &ctr) == AEGIS_OK);
    }
    pool_destroy(pool);

    assert(ctr.count == 64);
    pthread_mutex_destroy(&ctr.mu);
    printf("[PASS] test_threadpool\n");
}

typedef struct {
    int  listen_fd;
    char dst_path[128];
    char recv_sha[AEGIS_SHA256_HEX];
    int  rc;
} stream_srv_arg_t;

static void *echo_and_stream_server(void *arg) {
    stream_srv_arg_t *sa = (stream_srv_arg_t *)arg;
    int cfd = accept(sa->listen_fd, NULL, NULL);
    aegis_conn_t conn;
    aegis_proto_hdr_t hdr;
    void *payload = NULL;

    if (cfd < 0) {
        sa->rc = ERR_UNAVAILABLE_OFFLINE;
        return NULL;
    }
    sa->rc = net_conn_init(&conn, cfd, NULL, true, 5000);
    if (sa->rc != AEGIS_OK) {
        close(cfd);
        return NULL;
    }

    /* 1. Nhận frame PING và phản hồi lại */
    sa->rc = net_recv_frame(&conn, &hdr, &payload, 4096u);
    if (sa->rc == AEGIS_OK) {
        sa->rc = net_send_frame(&conn, hdr.msg_type, hdr.request_id, AEGIS_OK,
                                payload, hdr.payload_len);
    }
    free(payload);
    payload = NULL;

    /* 2. Nhận file stream 200 KiB qua nhiều chunk 64 KiB */
    if (sa->rc == AEGIS_OK) {
        sa->rc = net_recv_file_stream(&conn, sa->dst_path, -1, sa->recv_sha);
    }

    net_conn_close(&conn);
    return NULL;
}

static void test_net_frame_and_stream(void) {
    const uint16_t port = 19451u;
    const char *src_path = "/tmp/aegis_test_stream_src.bin";
    const char *dst_path = "/tmp/aegis_test_stream_dst.bin";
    const char *msg = "hello-aegisfs-rpc";
    char send_sha[AEGIS_SHA256_HEX];
    char disk_sha[AEGIS_SHA256_HEX];
    stream_srv_arg_t sarg;
    pthread_t th;
    aegis_conn_t cli;
    aegis_proto_hdr_t hdr;
    void *reply = NULL;
    FILE *fp = NULL;
    int cfd = -1;

    net_ignore_sigpipe();

    /* Tạo file nhị phân 200 KiB (> 3 chunk 64 KiB) để test streaming */
    fp = fopen(src_path, "wb");
    assert(fp != NULL);
    for (int i = 0; i < 200 * 1024; ++i) {
        unsigned char b = (unsigned char)(i % 251);
        assert(fwrite(&b, 1, 1, fp) == 1);
    }
    fclose(fp);

    memset(&sarg, 0, sizeof(sarg));
    sarg.listen_fd = net_listen("127.0.0.1", port, 4);
    assert(sarg.listen_fd >= 0);
    snprintf(sarg.dst_path, sizeof(sarg.dst_path), "%s", dst_path);

    assert(pthread_create(&th, NULL, echo_and_stream_server, &sarg) == 0);

    cfd = net_connect("127.0.0.1", port, 5000);
    assert(cfd >= 0);
    assert(net_conn_init(&cli, cfd, NULL, false, 5000) == AEGIS_OK);

    /* Test round-trip frame */
    assert(net_send_frame(&cli, (uint8_t)OP_PING, 99ULL, AEGIS_OK,
                          msg, (uint32_t)strlen(msg)) == AEGIS_OK);
    assert(net_recv_frame(&cli, &hdr, &reply, 4096u) == AEGIS_OK);
    assert(hdr.msg_type == (uint8_t)OP_PING);
    assert(hdr.request_id == 99ULL);
    assert(hdr.payload_len == (uint32_t)strlen(msg));
    assert(memcmp(reply, msg, hdr.payload_len) == 0);
    free(reply);

    /* Test file streaming + xác minh SHA-256 */
    assert(net_send_file_stream(&cli, src_path, send_sha) == AEGIS_OK);
    net_conn_close(&cli);

    assert(pthread_join(th, NULL) == 0);
    close(sarg.listen_fd);

    assert(sarg.rc == AEGIS_OK);
    assert(strcmp(send_sha, sarg.recv_sha) == 0);
    assert(sha256_file(dst_path, disk_sha) == AEGIS_OK);
    assert(strcmp(send_sha, disk_sha) == 0);

    unlink(src_path);
    unlink(dst_path);
    printf("[PASS] test_net_frame_and_stream\n");
}

int main(void) {
    aegis_log_set_level(AEGIS_LOG_LVL_WARN);
    test_codec();
    test_crypto_hash();
    test_auth_and_paths();
    test_threadpool();
    test_net_frame_and_stream();
    printf("ALL COMMON UNIT TESTS PASSED!\n");
    return 0;
}
