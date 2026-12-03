#include "aegis_common.h"

#include <arpa/inet.h>
#include <string.h>

uint64_t aegis_htonll(uint64_t v) {
    if (htonl(1u) == 1u) {
        return v;
    }
    uint32_t hi = htonl((uint32_t)(v >> 32));
    uint32_t lo = htonl((uint32_t)(v & 0xFFFFFFFFu));
    return ((uint64_t)lo << 32) | (uint64_t)hi;
}

uint64_t aegis_ntohll(uint64_t v) {
    return aegis_htonll(v);
}

int codec_pack_hdr(const aegis_proto_hdr_t *hdr, uint8_t out[AEGIS_HDR_SIZE]) {
    uint32_t be_magic, be_status, be_plen, be_pcrc, be_hcrc;
    uint16_t be_flags;
    uint64_t be_req;

    if (hdr == NULL || out == NULL) {
        return ERR_INVALID_ARG;
    }

    be_magic  = htonl(hdr->magic);
    be_flags  = htons(hdr->flags);
    be_req    = aegis_htonll(hdr->request_id);
    be_status = htonl((uint32_t)hdr->status_code);
    be_plen   = htonl(hdr->payload_len);
    be_pcrc   = htonl(hdr->payload_crc32);

    memcpy(out + 0,  &be_magic,  4);
    out[4] = hdr->version;
    out[5] = hdr->msg_type;
    memcpy(out + 6,  &be_flags,  2);
    memcpy(out + 8,  &be_req,    8);
    memcpy(out + 16, &be_status, 4);
    memcpy(out + 20, &be_plen,   4);
    memcpy(out + 24, &be_pcrc,   4);

    be_hcrc = htonl(crc32_compute(out, 28u));
    memcpy(out + 28, &be_hcrc,   4);

    return AEGIS_OK;
}

int codec_unpack_hdr(const uint8_t in[AEGIS_HDR_SIZE], aegis_proto_hdr_t *hdr_out) {
    uint32_t be_magic, be_status, be_plen, be_pcrc, be_hcrc;
    uint16_t be_flags;
    uint64_t be_req;
    uint32_t calc_crc;

    if (in == NULL || hdr_out == NULL) {
        return ERR_INVALID_ARG;
    }
    memset(hdr_out, 0, sizeof(*hdr_out));

    memcpy(&be_magic,  in + 0,  4);
    memcpy(&be_flags,  in + 6,  2);
    memcpy(&be_req,    in + 8,  8);
    memcpy(&be_status, in + 16, 4);
    memcpy(&be_plen,   in + 20, 4);
    memcpy(&be_pcrc,   in + 24, 4);
    memcpy(&be_hcrc,   in + 28, 4);

    hdr_out->magic         = ntohl(be_magic);
    hdr_out->version       = in[4];
    hdr_out->msg_type      = in[5];
    hdr_out->flags         = ntohs(be_flags);
    hdr_out->request_id    = aegis_ntohll(be_req);
    hdr_out->status_code   = (int32_t)ntohl(be_status);
    hdr_out->payload_len   = ntohl(be_plen);
    hdr_out->payload_crc32 = ntohl(be_pcrc);
    hdr_out->header_crc32  = ntohl(be_hcrc);

    if (hdr_out->magic != AEGIS_MAGIC || hdr_out->version != AEGIS_PROTO_VER) {
        return ERR_INVALID_ARG;
    }

    calc_crc = crc32_compute(in, 28u);
    if (hdr_out->header_crc32 != calc_crc) {
        return ERR_SHA256_MISMATCH;
    }

    return AEGIS_OK;
}
