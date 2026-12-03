#include "aegis_common.h"

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <string.h>

uint32_t crc32_compute(const void *data, size_t len) {
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;

    if (bytes == NULL && len > 0) {
        return 0u;
    }
    for (size_t i = 0; i < len; ++i) {
        crc ^= (uint32_t)bytes[i];
        for (int b = 0; b < 8; ++b) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

int sha256_ctx_init(EVP_MD_CTX **ctx_out) {
    EVP_MD_CTX *ctx = NULL;

    if (ctx_out == NULL) {
        return ERR_INVALID_ARG;
    }
    *ctx_out = NULL;

    ctx = EVP_MD_CTX_new();
    if (ctx == NULL) {
        return ERR_DISK_IO;
    }
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1) {
        EVP_MD_CTX_free(ctx);
        return ERR_DISK_IO;
    }
    *ctx_out = ctx;
    return AEGIS_OK;
}

int sha256_ctx_update(EVP_MD_CTX *ctx, const void *data, size_t len) {
    if (ctx == NULL || (data == NULL && len > 0)) {
        return ERR_INVALID_ARG;
    }
    if (len == 0) {
        return AEGIS_OK;
    }
    if (EVP_DigestUpdate(ctx, data, len) != 1) {
        return ERR_DISK_IO;
    }
    return AEGIS_OK;
}

/* Caller vẫn tự gọi EVP_MD_CTX_free(ctx) trong nhãn cleanup: */
int sha256_ctx_final(EVP_MD_CTX *ctx, char hex_out[AEGIS_SHA256_HEX]) {
    static const char hex_chars[] = "0123456789abcdef";
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int dlen = 0;

    if (ctx == NULL || hex_out == NULL) {
        return ERR_INVALID_ARG;
    }
    memset(digest, 0, sizeof(digest));

    if (EVP_DigestFinal_ex(ctx, digest, &dlen) != 1 || dlen != 32u) {
        return ERR_DISK_IO;
    }
    for (unsigned int i = 0; i < 32u; ++i) {
        hex_out[i * 2u]      = hex_chars[(digest[i] >> 4) & 0x0Fu];
        hex_out[i * 2u + 1u] = hex_chars[digest[i] & 0x0Fu];
    }
    hex_out[64] = '\0';
    return AEGIS_OK;
}

int sha256_file(const char *path, char hex_out[AEGIS_SHA256_HEX]) {
    int rc = AEGIS_OK;
    FILE *fp = NULL;
    EVP_MD_CTX *ctx = NULL;
    uint8_t buf[16384];

    if (path == NULL || hex_out == NULL) {
        return ERR_INVALID_ARG;
    }

    fp = fopen(path, "rb");
    if (fp == NULL) {
        rc = ERR_DISK_IO;
        goto cleanup;
    }

    rc = sha256_ctx_init(&ctx);
    if (rc != AEGIS_OK) {
        goto cleanup;
    }

    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), fp);
        if (n > 0) {
            rc = sha256_ctx_update(ctx, buf, n);
            if (rc != AEGIS_OK) {
                goto cleanup;
            }
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) {
                rc = ERR_DISK_IO;
                goto cleanup;
            }
            break;
        }
    }

    rc = sha256_ctx_final(ctx, hex_out);

cleanup:
    if (ctx != NULL) {
        EVP_MD_CTX_free(ctx);
    }
    if (fp != NULL) {
        fclose(fp);
    }
    return rc;
}

int aegis_gen_uuid(char out[AEGIS_UUID_STR_LEN]) {
    unsigned char b[16];
    int n = 0;

    if (out == NULL) {
        return ERR_INVALID_ARG;
    }
    if (RAND_bytes(b, (int)sizeof(b)) != 1) {
        return ERR_DISK_IO;
    }

    /* RFC 4122 version 4 & variant 1 */
    b[6] = (unsigned char)((b[6] & 0x0Fu) | 0x40u);
    b[8] = (unsigned char)((b[8] & 0x3Fu) | 0x80u);

    n = snprintf(out, AEGIS_UUID_STR_LEN,
                 "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                 b[0], b[1], b[2], b[3],
                 b[4], b[5],
                 b[6], b[7],
                 b[8], b[9],
                 b[10], b[11], b[12], b[13], b[14], b[15]);
    if (n != 36) {
        return ERR_DISK_IO;
    }
    return AEGIS_OK;
}
