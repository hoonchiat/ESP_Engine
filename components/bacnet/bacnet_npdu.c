/*
 * bacnet_npdu.c — BACnet network layer codec (clause 6). See header.
 */
#include "bacnet_npdu.h"
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static void     wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

int npdu_decode(const uint8_t *buf, size_t len, npdu_decoded_t *out)
{
    if (!buf || !out || len < 2) return -1;
    memset(out, 0, sizeof(*out));

    out->version = buf[0];
    if (out->version != NPDU_VERSION) return -1;

    uint8_t ctrl = buf[1];
    out->network_message = (ctrl & NPDU_CTRL_NET_MSG) != 0;
    out->expecting_reply = (ctrl & NPDU_CTRL_EXPECT_REPLY) != 0;
    out->priority        = ctrl & NPDU_CTRL_PRIO_MASK;
    out->dest_present    = (ctrl & NPDU_CTRL_DEST) != 0;
    out->src_present     = (ctrl & NPDU_CTRL_SRC) != 0;

    size_t i = 2;

    /* [DNET DLEN DADR] */
    if (out->dest_present) {
        if (i + 3 > len) return -1;
        out->dnet = rd16(buf + i); i += 2;
        uint8_t dlen = buf[i++];
        if (i + dlen > len) return -1;
        i += dlen;                       /* DADR skipped (we are the destination) */
    }

    /* [SNET SLEN SADR] */
    if (out->src_present) {
        if (i + 3 > len) return -1;
        out->src.net = rd16(buf + i); i += 2;
        uint8_t slen = buf[i++];
        if (i + slen > len) return -1;
        out->src.len = slen;
        if (slen <= NPDU_MAX_ADDR_LEN) memcpy(out->src.addr, buf + i, slen);
        i += slen;                       /* if slen > store, address still skipped */
    }

    /* [Hop Count] — present whenever a destination specifier is present */
    if (out->dest_present) {
        if (i + 1 > len) return -1;
        i += 1;
    }

    /* [network message type (+ vendor id)] */
    if (out->network_message) {
        if (i + 1 > len) return -1;
        uint8_t msg_type = buf[i++];
        if (msg_type >= 0x80) {          /* proprietary: 2-byte vendor id follows */
            if (i + 2 > len) return -1;
            i += 2;
        }
        out->apdu = NULL;                /* no APDU in a network-layer message */
        out->apdu_len = 0;
        return 0;
    }

    /* APDU */
    if (i > len) return -1;
    out->apdu = buf + i;
    out->apdu_len = (uint16_t)(len - i);
    return 0;
}

int npdu_encode(uint8_t *buf, size_t cap, bool expecting_reply,
                const npdu_addr_t *dest,
                const uint8_t *apdu, uint16_t apdu_len)
{
    if (!buf || !apdu) return -1;

    size_t need = 2;                                    /* version + control */
    if (dest) need += 2 + 1 + dest->len + 1;            /* DNET DLEN DADR + Hop */
    need += apdu_len;
    if (dest && dest->len > NPDU_MAX_ADDR_LEN) return -1;
    if (cap < need) return -1;

    size_t i = 0;
    buf[i++] = NPDU_VERSION;

    uint8_t ctrl = 0;
    if (expecting_reply) ctrl |= NPDU_CTRL_EXPECT_REPLY;
    if (dest)            ctrl |= NPDU_CTRL_DEST;
    buf[i++] = ctrl;

    if (dest) {
        wr16(buf + i, dest->net); i += 2;
        buf[i++] = dest->len;
        memcpy(buf + i, dest->addr, dest->len); i += dest->len;
        buf[i++] = 0xFF;                                /* Hop Count */
    }

    memcpy(buf + i, apdu, apdu_len); i += apdu_len;
    return (int)i;
}
