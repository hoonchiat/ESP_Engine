/*
 * bacnet_bvlc — BACnet/IP Virtual Link Control (ASHRAE 135 Annex J).
 *
 * Pure C, host-testable. Decodes a received UDP payload's BVLC header and
 * exposes the inner NPDU; encodes outbound Original-Unicast / Original-Broadcast
 * wrappers, BVLC-Result NAKs, and (client role) Register-Foreign-Device.
 *
 * No socket or ESP dependency: operates purely on byte buffers. The BVLC header
 * is  [0x81][function][length:2 BE]  where length is the TOTAL message length
 * including the 4 header octets.
 */
#ifndef BACNET_BVLC_H
#define BACNET_BVLC_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BVLC_TYPE_BIP    0x81   /* first octet of every BACnet/IP message */
#define BVLC_HEADER_LEN  4      /* type + function + length(2) */
#define BVLC_FWD_ADDR_LEN 6     /* Forwarded-NPDU B/IP address: 4 IP + 2 port */

/* BVLL function codes (Annex J.2). */
enum {
    BVLC_RESULT                 = 0x00,
    BVLC_WRITE_BDT              = 0x01,
    BVLC_READ_BDT              = 0x02,
    BVLC_READ_BDT_ACK          = 0x03,
    BVLC_FORWARDED_NPDU        = 0x04,
    BVLC_REGISTER_FD           = 0x05,
    BVLC_READ_FDT              = 0x06,
    BVLC_READ_FDT_ACK          = 0x07,
    BVLC_DELETE_FDT_ENTRY      = 0x08,
    BVLC_DISTRIBUTE_BROADCAST  = 0x09,
    BVLC_ORIGINAL_UNICAST      = 0x0A,
    BVLC_ORIGINAL_BROADCAST    = 0x0B,
    BVLC_SECURE                = 0x0C,
};

/* BVLC-Result result codes (Annex J.2.3). */
enum {
    BVLC_RESULT_SUCCESS                 = 0x0000,
    BVLC_RESULT_WRITE_BDT_NAK           = 0x0010,
    BVLC_RESULT_READ_BDT_NAK            = 0x0020,
    BVLC_RESULT_REGISTER_FD_NAK         = 0x0030,
    BVLC_RESULT_READ_FDT_NAK            = 0x0040,
    BVLC_RESULT_DELETE_FDT_NAK          = 0x0050,
    BVLC_RESULT_DISTRIBUTE_BROADCAST_NAK = 0x0060,
};

typedef struct {
    uint8_t        function;     /* BVLC_* */
    const uint8_t *npdu;         /* pointer into the input buffer, or NULL */
    uint16_t       npdu_len;     /* inner NPDU length, 0 if none */
    bool           has_origin;   /* true for Forwarded-NPDU */
    uint8_t        origin_ip[4]; /* originating device B/IP address (network order) */
    uint16_t       origin_port;  /* originating device UDP port (host order) */
    uint16_t       result_code;  /* valid when function == BVLC_RESULT */
} bvlc_decoded_t;

/* Decode one received UDP payload. Returns 0 on success, <0 when the payload is
 * not BACnet/IP, is truncated, or the length field disagrees with `len`. */
int bvlc_decode(const uint8_t *buf, size_t len, bvlc_decoded_t *out);

/* Wrap an NPDU in an Original-Unicast (0x0A) or Original-Broadcast (0x0B)
 * message. `function` must be one of those two. Returns total bytes written to
 * `buf`, or <0 on bad args / insufficient capacity. */
int bvlc_encode_npdu(uint8_t *buf, size_t cap, uint8_t function,
                     const uint8_t *npdu, uint16_t npdu_len);

/* Encode a BVLC-Result (0x00) carrying `result_code`. Returns 6, or <0. */
int bvlc_encode_result(uint8_t *buf, size_t cap, uint16_t result_code);

/* Encode a Register-Foreign-Device (0x05) with a time-to-live in seconds
 * (client role: sent TO a BBMD). Returns 6, or <0. */
int bvlc_encode_register_fd(uint8_t *buf, size_t cap, uint16_t ttl_seconds);

#ifdef __cplusplus
}
#endif

#endif /* BACNET_BVLC_H */
