#ifndef AEGIS_COMMON_H
#define AEGIS_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include "aegis_proto.h"
#include "aegis_types.h"

typedef struct {
    int  fd;
    SSL *ssl;
    bool use_tls;
    int  timeout_ms;
    char peer_id[AEGIS_MAX_HOST];
} aegis_conn_t;

typedef struct {
    char     bind_ip[AEGIS_MAX_HOST];
    uint16_t port;
    char     auth_token[AEGIS_TOKEN_MAX_LEN];
    bool     tls_enabled;
    char     tls_cert_path[256];
    char     tls_key_path[256];
    char     tls_ca_path[256];
    int      io_timeout_ms;
} aegis_config_t;

typedef enum {
    AEGIS_LOG_LVL_DEBUG = 0,
    AEGIS_LOG_LVL_INFO  = 1,
    AEGIS_LOG_LVL_WARN  = 2,
    AEGIS_LOG_LVL_ERR   = 3
} aegis_log_level_t;

/* ---- log.c ---- */
void aegis_log_set_level(aegis_log_level_t level);
void aegis_log_msg(aegis_log_level_t level, const char *file, int line,
                   const char *fmt, ...);

#define AEGIS_LOG_DEBUG(...) aegis_log_msg(AEGIS_LOG_LVL_DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#define AEGIS_LOG_INFO(...)  aegis_log_msg(AEGIS_LOG_LVL_INFO,  __FILE__, __LINE__, __VA_ARGS__)
#define AEGIS_LOG_WARN(...)  aegis_log_msg(AEGIS_LOG_LVL_WARN,  __FILE__, __LINE__, __VA_ARGS__)
#define AEGIS_LOG_ERR(...)   aegis_log_msg(AEGIS_LOG_LVL_ERR,   __FILE__, __LINE__, __VA_ARGS__)

/* ---- crypto_hash.c ---- */
uint32_t crc32_compute(const void *data, size_t len);
int      sha256_file(const char *path, char hex_out[AEGIS_SHA256_HEX]);
int      sha256_ctx_init(EVP_MD_CTX **ctx_out);
int      sha256_ctx_update(EVP_MD_CTX *ctx, const void *data, size_t len);
int      sha256_ctx_final(EVP_MD_CTX *ctx, char hex_out[AEGIS_SHA256_HEX]);
int      aegis_gen_uuid(char out[AEGIS_UUID_STR_LEN]);

/* ---- codec.c ---- */
uint64_t aegis_htonll(uint64_t v);
uint64_t aegis_ntohll(uint64_t v);
int      codec_pack_hdr(const aegis_proto_hdr_t *hdr, uint8_t out[AEGIS_HDR_SIZE]);
int      codec_unpack_hdr(const uint8_t in[AEGIS_HDR_SIZE], aegis_proto_hdr_t *hdr_out);

/* ---- auth_config.c ---- */
int aegis_load_config(aegis_config_t *cfg);
int auth_verify_handshake(const char *expected_token, const char *provided_token);
int aegis_validate_logical_name(const char *name);

/* ---- threadpool.c ---- */
typedef struct aegis_pool aegis_pool_t;
typedef void (*aegis_task_fn)(void *arg);

aegis_pool_t *pool_create(size_t num_workers, size_t queue_capacity);
int           pool_submit(aegis_pool_t *pool, aegis_task_fn fn, void *arg);
void          pool_destroy(aegis_pool_t *pool);

/* ---- net.c ---- */
void     net_ignore_sigpipe(void);
SSL_CTX *net_tls_server_ctx(const char *cert_path, const char *key_path);
SSL_CTX *net_tls_client_ctx(const char *ca_path);
int      net_conn_init(aegis_conn_t *c, int fd, SSL_CTX *ctx, bool is_server, int timeout_ms);
void     net_conn_close(aegis_conn_t *c);

int net_listen(const char *ip, uint16_t port, int backlog);
int net_connect(const char *host, uint16_t port, int timeout_ms);
int net_send_all(aegis_conn_t *c, const void *buf, size_t len);
int net_recv_all(aegis_conn_t *c, void *buf, size_t len);
int net_send_frame(aegis_conn_t *c, uint8_t op, uint64_t req_id,
                   int32_t status, const void *buf, uint32_t len);
int net_recv_frame(aegis_conn_t *c, aegis_proto_hdr_t *hdr,
                   void **payload_out, uint32_t max_len);
int net_send_file_stream(aegis_conn_t *c, const char *local_path,
                         char sha256_hex_out[65]);
int net_recv_file_stream(aegis_conn_t *c, const char *tmp_path,
                         int64_t expected_size, char sha256_hex_out[65]);

#endif /* AEGIS_COMMON_H */
