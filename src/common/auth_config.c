#include "aegis_common.h"

#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_env(const char *env_name, char *dst, size_t dst_sz) {
    const char *val = getenv(env_name);
    if (val != NULL && val[0] != '\0') {
        snprintf(dst, dst_sz, "%s", val);
    }
}

int aegis_load_config(aegis_config_t *cfg) {
    const char *val = NULL;

    if (cfg == NULL) {
        return ERR_INVALID_ARG;
    }
    memset(cfg, 0, sizeof(*cfg));

    snprintf(cfg->bind_ip, sizeof(cfg->bind_ip), "0.0.0.0");
    cfg->port          = 9000u;
    cfg->tls_enabled   = false;
    cfg->io_timeout_ms = 10000;

    copy_env("AEGIS_BIND_IP", cfg->bind_ip, sizeof(cfg->bind_ip));
    copy_env("AEGIS_CLIENT_TOKEN", cfg->auth_token, sizeof(cfg->auth_token));
    copy_env("AEGIS_TLS_CERT", cfg->tls_cert_path, sizeof(cfg->tls_cert_path));
    copy_env("AEGIS_TLS_KEY", cfg->tls_key_path, sizeof(cfg->tls_key_path));
    copy_env("AEGIS_TLS_CA", cfg->tls_ca_path, sizeof(cfg->tls_ca_path));

    val = getenv("AEGIS_PORT");
    if (val != NULL && val[0] != '\0') {
        char *end = NULL;
        long p = strtol(val, &end, 10);
        if (end != val && *end == '\0' && p > 0 && p <= 65535) {
            cfg->port = (uint16_t)p;
        }
    }

    val = getenv("AEGIS_TLS_ENABLED");
    if (val != NULL && (strcmp(val, "1") == 0 || strcmp(val, "true") == 0)) {
        cfg->tls_enabled = true;
    }

    val = getenv("AEGIS_IO_TIMEOUT_MS");
    if (val != NULL && val[0] != '\0') {
        char *end = NULL;
        long ms = strtol(val, &end, 10);
        if (end != val && *end == '\0' && ms >= 100 && ms <= 600000) {
            cfg->io_timeout_ms = (int)ms;
        }
    }

    return AEGIS_OK;
}

int auth_verify_handshake(const char *expected_token, const char *provided_token) {
    size_t exp_len = 0;
    size_t prov_len = 0;

    if (expected_token == NULL || expected_token[0] == '\0') {
        return AEGIS_OK;
    }
    if (provided_token == NULL) {
        return ERR_UNAUTHORIZED;
    }

    exp_len  = strlen(expected_token);
    prov_len = strlen(provided_token);
    if (exp_len != prov_len) {
        return ERR_UNAUTHORIZED;
    }
    if (CRYPTO_memcmp(expected_token, provided_token, exp_len) != 0) {
        return ERR_UNAUTHORIZED;
    }
    return AEGIS_OK;
}

int aegis_validate_logical_name(const char *name) {
    size_t len = 0;

    if (name == NULL || name[0] == '\0') {
        return ERR_INVALID_ARG;
    }

    for (len = 0; name[len] != '\0'; ++len) {
        unsigned char c = (unsigned char)name[len];
        if (len >= (size_t)(AEGIS_MAX_NAME - 1)) {
            return ERR_INVALID_ARG;
        }
        if (c < 0x20u || c == 0x7Fu || c == '/' || c == '\\') {
            return ERR_INVALID_ARG;
        }
    }

    if (strcmp(name, ".") == 0 || strstr(name, "..") != NULL) {
        return ERR_INVALID_ARG;
    }

    return AEGIS_OK;
}
