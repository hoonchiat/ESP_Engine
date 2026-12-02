/*
 * bacnet_npdu — BACnet network layer (ASHRAE 135 clause 6).
 *
 * Pure C, host-testable. Decodes the NPCI of a received NPDU to locate the APDU
 * and read the control flags; encodes an NPDU header for an outgoing APDU
 * response. This device is an end node (not a router): network-layer messages
 * (control bit 7) are reported so the caller can ignore them, and routed replies
 * are supported only by echoing a request's source route back as the response's
 * destination.
 *
 * NPCI layout (clause 6.2.1): version, control, [DNET DLEN DADR], [SNET SLEN
 * SADR], [Hop Count], [network message type (+vendor)], then the APDU.
 */
#ifndef BACNET_NPDU_H
#define BACNET_NPDU_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NPDU_VERSION      0x01
#define NPDU_MAX_ADDR_LEN 8      /* DLEN/SLEN we will store (B/IP=6, MS/TP=1) */
#define NPDU_GLOBAL_BROADCAST 0xFFFF

/* control-octet bits (clause 6.2.2) */
#define NPDU_CTRL_NET_MSG     0x80  /* bit7: network-layer message (no APDU) */
#define NPDU_CTRL_DEST        0x20  /* bit5: DNET/DLEN/DADR present */
#define NPDU_CTRL_SRC         0x08  /* bit3: SNET/SLEN/SADR present */
#define NPDU_CTRL_EXPECT_REPLY 0x04 /* bit2 */
#define NPDU_CTRL_PRIO_MASK   0x03

/* A network/address, used both to report a decoded source and to address a
 * routed reply. For a B/IP peer, addr = 4 IP octets + 2 port octets (len 6). */
typedef struct {
    uint16_t net;
    uint8_t  len;                   /* 0 = broadcast on net */
    uint8_t  addr[NPDU_MAX_ADDR_LEN];
} npdu_addr_t;

typedef struct {
    uint8_t  version;
    bool     network_message;       /* control bit7: ignore the "APDU" */
    bool     expecting_reply;       /* control bit2 */
    uint8_t  priority;              /* control bits 1..0 */
    bool     dest_present;
    uint16_t dnet;                  /* valid if dest_present */
    bool     src_present;
    npdu_addr_t src;                /* valid if src_present (for reply routing) */
    const uint8_t *apdu;            /* NULL if network_message or malformed */
    uint16_t apdu_len;
} npdu_decoded_t;

/* Decode an NPDU. Returns 0 on success (even for a network-layer message, with
 * network_message=true and apdu=NULL), <0 if truncated or version != 1. */
int npdu_decode(const uint8_t *buf, size_t len, npdu_decoded_t *out);

/* Encode an NPDU header + APDU for a response. `dest` NULL = local (no routing);
 * non-NULL routes the reply to that network/address (echo a decoded src back).
 * `expecting_reply` is normally false for a server response. Returns total bytes
 * written (NPCI + APDU), or <0 on bad args / capacity. */
int npdu_encode(uint8_t *buf, size_t cap, bool expecting_reply,
                const npdu_addr_t *dest,
                const uint8_t *apdu, uint16_t apdu_len);

#ifdef __cplusplus
}
#endif

#endif /* BACNET_NPDU_H */
