#include "aegis_common.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

void net_ignore_sigpipe(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_IGN;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPIPE, &sa, NULL);
}

static int apply_socket_timeouts(int fd, int timeout_ms) {
    struct timeval tv;

    if (fd < 0) {
        return ERR_INVALID_ARG;
    }
    if (timeout_ms <= 0) {
        return AEGIS_OK;
    }

    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0) {
        return ERR_NET_TIMEOUT;
    }
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) != 0) {
        return ERR_NET_TIMEOUT;
    }
    return AEGIS_OK;
}

SSL_CTX *net_tls_server_ctx(const char *cert_path, const char *key_path) {
    SSL_CTX *ctx = NULL;

    if (cert_path == NULL || key_path == NULL) {
        return NULL;
    }
    ctx = SSL_CTX_new(TLS_server_method());
    if (ctx == NULL) {
        return NULL;
    }
    if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1 ||
        SSL_CTX_use_certificate_file(ctx, cert_path, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, key_path, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_check_private_key(ctx) != 1) {
        SSL_CTX_free(ctx);
        return NULL;
    }
    return ctx;
}

SSL_CTX *net_tls_client_ctx(const char *ca_path) {
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    if (ctx == NULL) {
        return NULL;
    }
    if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1) {
        SSL_CTX_free(ctx);
        return NULL;
    }
    if (ca_path != NULL && ca_path[0] != '\0') {
        if (SSL_CTX_load_verify_locations(ctx, ca_path, NULL) != 1) {
            SSL_CTX_free(ctx);
            return NULL;
        }
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    }
    return ctx;
}

int net_conn_init(aegis_conn_t *c, int fd, SSL_CTX *ctx, bool is_server, int timeout_ms) {
    int rc = AEGIS_OK;

    if (c == NULL || fd < 0) {
        return ERR_INVALID_ARG;
    }
    memset(c, 0, sizeof(*c));
    c->fd         = fd;
    c->timeout_ms = timeout_ms;

    rc = apply_socket_timeouts(fd, timeout_ms);
    if (rc != AEGIS_OK) {
        return rc;
    }

    if (ctx != NULL) {
        SSL *ssl = SSL_new(ctx);
        if (ssl == NULL) {
            return ERR_UNAUTHORIZED;
        }
        if (SSL_set_fd(ssl, fd) != 1) {
            SSL_free(ssl);
            return ERR_UNAUTHORIZED;
        }
        int hs = is_server ? SSL_accept(ssl) : SSL_connect(ssl);
        if (hs != 1) {
            SSL_free(ssl);
            return ERR_UNAUTHORIZED;
        }
        c->ssl     = ssl;
        c->use_tls = true;
    }

    return AEGIS_OK;
}

void net_conn_close(aegis_conn_t *c) {
    if (c == NULL) {
        return;
    }
    if (c->ssl != NULL) {
        SSL_shutdown(c->ssl);
        SSL_free(c->ssl);
        c->ssl = NULL;
    }
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
    }
    c->use_tls = false;
}

int net_listen(const char *ip, uint16_t port, int backlog) {
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char port_str[16];
    int fd = -1;
    int opt = 1;

    if (port == 0 || backlog <= 0) {
        return -1;
    }

    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_PASSIVE;

    snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);
    if (getaddrinfo((ip != NULL && ip[0] != '\0') ? ip : NULL, port_str, &hints, &res) != 0) {
        return -1;
    }

    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) {
            continue;
        }
        if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) == 0 &&
            bind(fd, p->ai_addr, p->ai_addrlen) == 0 &&
            listen(fd, backlog) == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

int net_connect(const char *host, uint16_t port, int timeout_ms) {
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char port_str[16];
    int fd = -1;

    if (host == NULL || host[0] == '\0' || port == 0) {
        return -1;
    }

    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);
    if (getaddrinfo(host, port_str, &hints, &res) != 0) {
        return -1;
    }

    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
        int flags = 0;
        int rc = 0;

        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) {
            continue;
        }

        flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            close(fd);
            fd = -1;
            continue;
        }

        rc = connect(fd, p->ai_addr, p->ai_addrlen);
        if (rc != 0 && errno != EINPROGRESS) {
            close(fd);
            fd = -1;
            continue;
        }

        if (rc != 0) {
            struct pollfd pfd;
            int so_err = 0;
            socklen_t slen = (socklen_t)sizeof(so_err);

            pfd.fd      = fd;
            pfd.events  = POLLOUT;
            pfd.revents = 0;

            if (poll(&pfd, 1, timeout_ms > 0 ? timeout_ms : -1) <= 0 ||
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) != 0 ||
                so_err != 0) {
                close(fd);
                fd = -1;
                continue;
            }
        }

        if (fcntl(fd, F_SETFL, flags) < 0 ||
            apply_socket_timeouts(fd, timeout_ms) != AEGIS_OK) {
            close(fd);
            fd = -1;
            continue;
        }
        break;
    }

    freeaddrinfo(res);
    return fd;
}

int net_send_all(aegis_conn_t *c, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;

    if (c == NULL || c->fd < 0 || (buf == NULL && len > 0)) {
        return ERR_INVALID_ARG;
    }

    while (sent < len) {
        ssize_t n = 0;
        size_t rem = len - sent;

        if (c->use_tls && c->ssl != NULL) {
            int chunk = (rem > 65536u) ? 65536 : (int)rem;
            n = SSL_write(c->ssl, p + sent, chunk);
            if (n <= 0) {
                int err = SSL_get_error(c->ssl, (int)n);
                if (err == SSL_ERROR_SYSCALL && errno == EINTR) {
                    continue;
                }
                /* Blocking socket with SO_SNDTIMEO/SO_RCVTIMEO: WANT_WRITE/WANT_READ indicates timeout. */
                return ERR_NET_TIMEOUT;
            }
        } else {
            n = send(c->fd, p + sent, rem, MSG_NOSIGNAL);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    return ERR_NET_TIMEOUT;
                }
                return ERR_UNAVAILABLE_OFFLINE;
            }
            if (n == 0) {
                return ERR_UNAVAILABLE_OFFLINE;
            }
        }
        sent += (size_t)n;
    }

    return AEGIS_OK;
}

int net_recv_all(aegis_conn_t *c, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t recvd = 0;

    if (c == NULL || c->fd < 0 || (buf == NULL && len > 0)) {
        return ERR_INVALID_ARG;
    }

    while (recvd < len) {
        ssize_t n = 0;
        size_t rem = len - recvd;

        if (c->use_tls && c->ssl != NULL) {
            int chunk = (rem > 65536u) ? 65536 : (int)rem;
            n = SSL_read(c->ssl, p + recvd, chunk);
            if (n <= 0) {
                int err = SSL_get_error(c->ssl, (int)n);
                if (err == SSL_ERROR_SYSCALL && errno == EINTR) {
                    continue;
                }
                if (err == SSL_ERROR_ZERO_RETURN) {
                    return ERR_UNAVAILABLE_OFFLINE;
                }
                /* Blocking socket with SO_RCVTIMEO: WANT_READ/WANT_WRITE indicates timeout (EAGAIN). */
                return ERR_NET_TIMEOUT;
            }
        } else {
            n = recv(c->fd, p + recvd, rem, 0);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    return ERR_NET_TIMEOUT;
                }
                return ERR_UNAVAILABLE_OFFLINE;
            }
            if (n == 0) {
                return ERR_UNAVAILABLE_OFFLINE;
            }
        }
        recvd += (size_t)n;
    }

    return AEGIS_OK;
}

int net_send_frame(aegis_conn_t *c, uint8_t op, uint64_t req_id,
                   int32_t status, const void *buf, uint32_t len) {
    aegis_proto_hdr_t hdr;
    uint8_t wire_hdr[AEGIS_HDR_SIZE];
    int rc = AEGIS_OK;

    if (c == NULL || (buf == NULL && len > 0)) {
        return ERR_INVALID_ARG;
    }

    memset(&hdr, 0, sizeof(hdr));
    hdr.magic         = AEGIS_MAGIC;
    hdr.version       = (uint8_t)AEGIS_PROTO_VER;
    hdr.msg_type      = op;
    hdr.flags         = 0u;
    hdr.request_id    = req_id;
    hdr.status_code   = status;
    hdr.payload_len   = len;
    hdr.payload_crc32 = (len > 0) ? crc32_compute(buf, len) : 0u;

    rc = codec_pack_hdr(&hdr, wire_hdr);
    if (rc != AEGIS_OK) {
        return rc;
    }

    rc = net_send_all(c, wire_hdr, AEGIS_HDR_SIZE);
    if (rc != AEGIS_OK) {
        return rc;
    }

    if (len > 0) {
        rc = net_send_all(c, buf, len);
    }
    return rc;
}

int net_recv_frame(aegis_conn_t *c, aegis_proto_hdr_t *hdr,
                   void **payload_out, uint32_t max_len) {
    uint8_t wire_hdr[AEGIS_HDR_SIZE];
    void *buf = NULL;
    int rc = AEGIS_OK;

    if (c == NULL || hdr == NULL || payload_out == NULL) {
        return ERR_INVALID_ARG;
    }
    *payload_out = NULL;

    rc = net_recv_all(c, wire_hdr, AEGIS_HDR_SIZE);
    if (rc != AEGIS_OK) {
        return rc;
    }

    rc = codec_unpack_hdr(wire_hdr, hdr);
    if (rc != AEGIS_OK) {
        return rc;
    }

    if (hdr->payload_len > max_len) {
        return ERR_INVALID_ARG;
    }

    if (hdr->payload_len > 0) {
        buf = malloc(hdr->payload_len);
        if (buf == NULL) {
            return ERR_DISK_IO;
        }
        rc = net_recv_all(c, buf, hdr->payload_len);
        if (rc != AEGIS_OK) {
            free(buf);
            return rc;
        }
        if (crc32_compute(buf, hdr->payload_len) != hdr->payload_crc32) {
            free(buf);
            return ERR_SHA256_MISMATCH;
        }
        *payload_out = buf;
    }

    return AEGIS_OK;
}

int net_send_file_stream(aegis_conn_t *c, const char *local_path,
                         char sha256_hex_out[65]) {
    int rc = AEGIS_OK;
    FILE *fp = NULL;
    EVP_MD_CTX *ctx = NULL;
    uint8_t *slice = NULL;
    int64_t total_sent = 0;
    rpc_data_end_t end_msg;

    if (c == NULL || local_path == NULL || sha256_hex_out == NULL) {
        return ERR_INVALID_ARG;
    }

    fp = fopen(local_path, "rb");
    if (fp == NULL) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }

    slice = (uint8_t *)malloc(AEGIS_CHUNK_SLICE);
    if (slice == NULL) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }

    rc = sha256_ctx_init(&ctx);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    for (;;) {
        size_t n = fread(slice, 1, AEGIS_CHUNK_SLICE, fp);
        if (n > 0) {
            if ((uint64_t)total_sent + (uint64_t)n > (uint64_t)AEGIS_MAX_FILE_SIZE) {
                rc = ERR_INVALID_ARG;
                goto cleanup;
            }
            rc = sha256_ctx_update(ctx, slice, n);
            if (rc != AEGIS_OK) {
                goto cleanup;
            }
            rc = net_send_frame(c, (uint8_t)OP_DATA_CHUNK, 0u, AEGIS_OK, slice, (uint32_t)n);
            if (rc != AEGIS_OK) {
                goto cleanup;
            }
            total_sent += (int64_t)n;
        }
        if (n < AEGIS_CHUNK_SLICE) {
            if (ferror(fp)) {
                rc = ERR_DISK_IO;
                goto cleanup;
            }
            break;
        }
    }

    rc = sha256_ctx_final(ctx, sha256_hex_out);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    memset(&end_msg, 0, sizeof(end_msg));
    memcpy(end_msg.sha256, sha256_hex_out, AEGIS_SHA256_HEX);
    end_msg.total_size = (int64_t)aegis_htonll((uint64_t)total_sent);

    rc = net_send_frame(c, (uint8_t)OP_DATA_END, 0u, AEGIS_OK,
                        &end_msg, (uint32_t)sizeof(end_msg));

cleanup:
    if (ctx != NULL) {
        EVP_MD_CTX_free(ctx);
    }
    free(slice);
    if (fp != NULL) {
        fclose(fp);
    }
    return rc;
}

int net_recv_file_stream(aegis_conn_t *c, const char *tmp_path,
                         int64_t expected_size, char sha256_hex_out[65]) {
    int rc = AEGIS_OK;
    FILE *fp = NULL;
    EVP_MD_CTX *ctx = NULL;
    void *payload = NULL;
    int64_t received = 0;

    if (c == NULL || tmp_path == NULL || sha256_hex_out == NULL) {
        return ERR_INVALID_ARG;
    }

    fp = fopen(tmp_path, "wb");
    if (fp == NULL) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }

    rc = sha256_ctx_init(&ctx);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    for (;;) {
        aegis_proto_hdr_t hdr;
        payload = NULL;

        rc = net_recv_frame(c, &hdr, &payload, AEGIS_CHUNK_SLICE);
        if (rc != AEGIS_OK) {
            goto cleanup;
        }

        if (hdr.msg_type == (uint8_t)OP_DATA_CHUNK) {
            if ((uint64_t)received + (uint64_t)hdr.payload_len > (uint64_t)AEGIS_MAX_FILE_SIZE) {
                rc = ERR_INVALID_ARG;
                goto cleanup;
            }
            if (hdr.payload_len > 0) {
                if (fwrite(payload, 1, hdr.payload_len, fp) != hdr.payload_len) {
                    rc = ERR_DISK_IO;
                    goto cleanup;
                }
                rc = sha256_ctx_update(ctx, payload, hdr.payload_len);
                if (rc != AEGIS_OK) {
                    goto cleanup;
                }
                received += (int64_t)hdr.payload_len;
            }
            free(payload);
            payload = NULL;
        } else if (hdr.msg_type == (uint8_t)OP_DATA_END) {
            rpc_data_end_t end_msg;
            int64_t peer_total = 0;

            if (hdr.payload_len != (uint32_t)sizeof(end_msg) || payload == NULL) {
                rc = ERR_INVALID_ARG;
                goto cleanup;
            }
            memcpy(&end_msg, payload, sizeof(end_msg));
            free(payload);
            payload = NULL;

            rc = sha256_ctx_final(ctx, sha256_hex_out);
            if (rc != AEGIS_OK) {
                goto cleanup;
            }

            peer_total = (int64_t)aegis_ntohll((uint64_t)end_msg.total_size);
            if (peer_total != received ||
                (expected_size >= 0 && received != expected_size)) {
                rc = ERR_SHA256_MISMATCH;
                goto cleanup;
            }
            if (memcmp(end_msg.sha256, sha256_hex_out, 64) != 0) {
                rc = ERR_SHA256_MISMATCH;
                goto cleanup;
            }
            if (fflush(fp) != 0 || fsync(fileno(fp)) != 0) {
                rc = ERR_DISK_IO;
                goto cleanup;
            }
            break;
        } else {
            rc = ERR_INVALID_ARG;
            goto cleanup;
        }
    }

cleanup:
    free(payload);
    if (ctx != NULL) {
        EVP_MD_CTX_free(ctx);
    }
    if (fp != NULL) {
        fclose(fp);
    }
    return rc;
}
