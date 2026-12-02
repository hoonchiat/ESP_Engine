/*
 * bacnet_bvlc.c — BACnet/IP Virtual Link Control codec (Annex J). See header.
 */
#include "bacnet_bvlc.h"
#include <string.h>

/* read a big-endian u16 */
static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
/* write a big-endian u16 */
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

int bvlc_decode(const uint8_t *buf, size_t len, bvlc_decoded_t *out)
{
    if (!buf || !out || len < BVLC_HEADER_LEN) return -1;
    if (buf[0] != BVLC_TYPE_BIP) return -1;            /* not BACnet/IP */

    uint16_t declared = rd16(&buf[2]);
    if (declared != len) return -1;                    /* length must match UDP payload */

    memset(out, 0, sizeof(*out));
    out->function = buf[1];

    switch (out->function) {
    case BVLC_ORIGINAL_UNICAST:
    case BVLC_ORIGINAL_BROADCAST:
        out->npdu     = buf + BVLC_HEADER_LEN;
        out->npdu_len = (uint16_t)(len - BVLC_HEADER_LEN);
        return 0;

    case BVLC_FORWARDED_NPDU:
        if (len < BVLC_HEADER_LEN + BVLC_FWD_ADDR_LEN) return -1;
        out->has_origin = true;
        memcpy(out->origin_ip, buf + BVLC_HEADER_LEN, 4);
        out->origin_port = rd16(buf + BVLC_HEADER_LEN + 4);
        out->npdu     = buf + BVLC_HEADER_LEN + BVLC_FWD_ADDR_LEN;
        out->npdu_len = (uint16_t)(len - BVLC_HEADER_LEN - BVLC_FWD_ADDR_LEN);
        return 0;

    case BVLC_RESULT:
        if (len != BVLC_HEADER_LEN + 2) return -1;
        out->result_code = rd16(buf + BVLC_HEADER_LEN);
        return 0;

    /* Management/BBMD functions and others: recognized but carry no NPDU for us
     * to process. The caller decides whether to NAK (we are not a BBMD). */
    default:
        return 0;
    }
}

int bvlc_encode_npdu(uint8_t *buf, size_t cap, uint8_t function,
                     const uint8_t *npdu, uint16_t npdu_len)
{
    if (!buf || !npdu) return -1;
    if (function != BVLC_ORIGINAL_UNICAST && function != BVLC_ORIGINAL_BROADCAST)
        return -1;
    size_t total = (size_t)BVLC_HEADER_LEN + npdu_len;
    if (total > 0xFFFF || cap < total) return -1;

    buf[0] = BVLC_TYPE_BIP;
    buf[1] = function;
    wr16(&buf[2], (uint16_t)total);
    memcpy(buf + BVLC_HEADER_LEN, npdu, npdu_len);
    return (int)total;
}

int bvlc_encode_result(uint8_t *buf, size_t cap, uint16_t result_code)
{
    if (!buf || cap < BVLC_HEADER_LEN + 2) return -1;
    buf[0] = BVLC_TYPE_BIP;
    buf[1] = BVLC_RESULT;
    wr16(&buf[2], BVLC_HEADER_LEN + 2);
    wr16(&buf[BVLC_HEADER_LEN], result_code);
    return BVLC_HEADER_LEN + 2;
}

int bvlc_encode_register_fd(uint8_t *buf, size_t cap, uint16_t ttl_seconds)
{
    if (!buf || cap < BVLC_HEADER_LEN + 2) return -1;
    buf[0] = BVLC_TYPE_BIP;
    buf[1] = BVLC_REGISTER_FD;
    wr16(&buf[2], BVLC_HEADER_LEN + 2);
    wr16(&buf[BVLC_HEADER_LEN], ttl_seconds);
    return BVLC_HEADER_LEN + 2;
}
