/*
 * bacnet_tag.c — BACnet APDU primitive encode/decode (clause 20.2).
 */
#include "bacnet_tag.h"
#include <string.h>

/* minimal big-endian byte length of an unsigned value (>=1) */
static int uint_len(uint32_t v)
{
    if (v < 0x100U) return 1;
    if (v < 0x10000U) return 2;
    if (v < 0x1000000U) return 3;
    return 4;
}

static int put_uint_be(uint8_t *buf, uint32_t v, int n)
{
    for (int i = 0; i < n; ++i) buf[i] = (uint8_t)(v >> (8 * (n - 1 - i)));
    return n;
}

/* Write a tag octet (+ extended length) for tag_number < 15, len <= 65535. */
static int encode_tag(uint8_t *buf, uint8_t tag_number, bool context, uint32_t lvt)
{
    int n = 0;
    uint8_t t = (uint8_t)((tag_number & 0x0F) << 4);
    if (context) t |= 0x08;
    if (lvt <= 4) {
        buf[n++] = (uint8_t)(t | (lvt & 0x07));
    } else {
        buf[n++] = (uint8_t)(t | 0x05);     /* extended length follows */
        if (lvt <= 253) {
            buf[n++] = (uint8_t)lvt;
        } else {
            buf[n++] = 254;
            buf[n++] = (uint8_t)(lvt >> 8);
            buf[n++] = (uint8_t)(lvt & 0xff);
        }
    }
    return n;
}

int bacnet_encode_unsigned(uint8_t *buf, uint32_t value)
{
    int n = uint_len(value);
    int t = encode_tag(buf, BACNET_TAG_UNSIGNED_INT, false, (uint32_t)n);
    return t + put_uint_be(buf + t, value, n);
}

int bacnet_encode_enumerated(uint8_t *buf, uint32_t value)
{
    int n = uint_len(value);
    int t = encode_tag(buf, BACNET_TAG_ENUMERATED, false, (uint32_t)n);
    return t + put_uint_be(buf + t, value, n);
}

/* minimal 2's-complement byte length of a signed value (>=1) */
static int sint_len(int32_t v)
{
    if (v >= -128 && v <= 127) return 1;
    if (v >= -32768 && v <= 32767) return 2;
    if (v >= -8388608 && v <= 8388607) return 3;
    return 4;
}

int bacnet_encode_signed(uint8_t *buf, int32_t value)
{
    int n = sint_len(value);
    int t = encode_tag(buf, BACNET_TAG_SIGNED_INT, false, (uint32_t)n);
    for (int i = 0; i < n; ++i) buf[t + i] = (uint8_t)((uint32_t)value >> (8 * (n - 1 - i)));
    return t + n;
}

int bacnet_encode_date(uint8_t *buf, uint8_t year_minus_1900, uint8_t month,
                       uint8_t day, uint8_t day_of_week)
{
    int t = encode_tag(buf, BACNET_TAG_DATE, false, 4);
    buf[t] = year_minus_1900; buf[t + 1] = month; buf[t + 2] = day; buf[t + 3] = day_of_week;
    return t + 4;
}

int bacnet_encode_time(uint8_t *buf, uint8_t hour, uint8_t minute,
                       uint8_t second, uint8_t hundredths)
{
    int t = encode_tag(buf, BACNET_TAG_TIME, false, 4);
    buf[t] = hour; buf[t + 1] = minute; buf[t + 2] = second; buf[t + 3] = hundredths;
    return t + 4;
}

int bacnet_encode_real(uint8_t *buf, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);               /* host float -> 32-bit pattern */
    int t = encode_tag(buf, BACNET_TAG_REAL, false, 4);
    return t + put_uint_be(buf + t, bits, 4);   /* BACnet REAL is big-endian */
}

int bacnet_encode_object_id(uint8_t *buf, uint16_t object_type, uint32_t instance)
{
    uint32_t v = (((uint32_t)object_type & 0x3FF) << 22) | (instance & 0x3FFFFF);
    int t = encode_tag(buf, BACNET_TAG_OBJECT_ID, false, 4);
    return t + put_uint_be(buf + t, v, 4);
}

int bacnet_encode_character_string(uint8_t *buf, size_t cap, const char *s)
{
    size_t slen = s ? strlen(s) : 0;
    uint32_t lvt = (uint32_t)(slen + 1);    /* +1 for the encoding octet */
    /* worst-case header is 4 bytes; bail if it can't fit */
    if (cap < lvt + 4) return -1;
    int t = encode_tag(buf, BACNET_TAG_CHARACTER_STRING, false, lvt);
    buf[t] = 0x00;                          /* character set: ANSI X3.4 / UTF-8 */
    if (slen) memcpy(buf + t + 1, s, slen);
    return t + 1 + (int)slen;
}

int bacnet_encode_status_flags(uint8_t *buf, bool in_alarm, bool fault,
                               bool overridden, bool out_of_service)
{
    int t = encode_tag(buf, BACNET_TAG_BIT_STRING, false, 2);
    buf[t] = 4;                             /* number of unused bits in last octet */
    buf[t + 1] = (uint8_t)((in_alarm ? 0x80 : 0) | (fault ? 0x40 : 0) |
                           (overridden ? 0x20 : 0) | (out_of_service ? 0x10 : 0));
    return t + 2;
}

int bacnet_encode_boolean(uint8_t *buf, bool value)
{
    /* application boolean: the length/value field carries the value */
    buf[0] = (uint8_t)((BACNET_TAG_BOOLEAN << 4) | (value ? 1 : 0));
    return 1;
}

int bacnet_encode_bitstring(uint8_t *buf, const uint8_t *octets, int nbits)
{
    int nbytes = (nbits + 7) / 8;
    int unused = nbytes * 8 - nbits;
    int t = encode_tag(buf, BACNET_TAG_BIT_STRING, false, (uint32_t)(nbytes + 1));
    buf[t] = (uint8_t)unused;
    for (int i = 0; i < nbytes; ++i) buf[t + 1 + i] = octets[i];
    return t + 1 + nbytes;
}

int bacnet_encode_context_unsigned(uint8_t *buf, uint8_t tag_number, uint32_t value)
{
    int n = uint_len(value);
    int t = encode_tag(buf, tag_number, true, (uint32_t)n);
    return t + put_uint_be(buf + t, value, n);
}

int bacnet_encode_opening_tag(uint8_t *buf, uint8_t tag_number)
{
    buf[0] = (uint8_t)(((tag_number & 0x0F) << 4) | 0x08 | 0x06);
    return 1;
}

int bacnet_encode_closing_tag(uint8_t *buf, uint8_t tag_number)
{
    buf[0] = (uint8_t)(((tag_number & 0x0F) << 4) | 0x08 | 0x07);
    return 1;
}

/* ---- decoders ------------------------------------------------------------ */

int bacnet_decode_tag(const uint8_t *buf, size_t len, uint8_t *tag_number,
                      bool *context, uint32_t *len_value_type)
{
    if (len < 1) return -1;
    int n = 0;
    uint8_t o = buf[n++];
    uint8_t tn = (uint8_t)(o >> 4);
    bool ctx = (o & 0x08) != 0;
    uint8_t lvt3 = (uint8_t)(o & 0x07);

    if (tn == 0x0F) {                       /* extended tag number */
        if (len < (size_t)n + 1) return -1;
        tn = buf[n++];
    }
    uint32_t lvt = 0;
    if (ctx && lvt3 == 6) { lvt = 0; }      /* opening tag  */
    else if (ctx && lvt3 == 7) { lvt = 0; } /* closing tag  */
    else if (lvt3 < 5) { lvt = lvt3; }
    else {                                  /* extended length */
        if (len < (size_t)n + 1) return -1;
        uint8_t e = buf[n++];
        if (e < 254) { lvt = e; }
        else if (e == 254) {
            if (len < (size_t)n + 2) return -1;
            lvt = (uint32_t)((buf[n] << 8) | buf[n + 1]); n += 2;
        } else {
            if (len < (size_t)n + 4) return -1;
            lvt = ((uint32_t)buf[n] << 24) | ((uint32_t)buf[n + 1] << 16) |
                  ((uint32_t)buf[n + 2] << 8) | (uint32_t)buf[n + 3]; n += 4;
        }
    }
    if (tag_number) *tag_number = tn;
    if (context) *context = ctx;
    if (len_value_type) *len_value_type = lvt;
    return n;
}

int bacnet_decode_unsigned(const uint8_t *buf, size_t len, uint32_t lvt, uint32_t *value)
{
    if (lvt < 1 || lvt > 4 || len < lvt) return -1;
    uint32_t v = 0;
    for (uint32_t i = 0; i < lvt; ++i) v = (v << 8) | buf[i];
    if (value) *value = v;
    return (int)lvt;
}

int bacnet_decode_enumerated(const uint8_t *buf, size_t len, uint32_t lvt, uint32_t *value)
{
    return bacnet_decode_unsigned(buf, len, lvt, value);
}

int bacnet_decode_real(const uint8_t *buf, size_t len, float *value)
{
    if (len < 4) return -1;
    uint32_t bits = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
                    ((uint32_t)buf[2] << 8) | (uint32_t)buf[3];
    if (value) memcpy(value, &bits, 4);
    return 4;
}

int bacnet_decode_object_id(const uint8_t *buf, size_t len,
                            uint16_t *object_type, uint32_t *instance)
{
    if (len < 4) return -1;
    uint32_t v = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
                 ((uint32_t)buf[2] << 8) | (uint32_t)buf[3];
    if (object_type) *object_type = (uint16_t)((v >> 22) & 0x3FF);
    if (instance) *instance = v & 0x3FFFFF;
    return 4;
}

int bacnet_decode_date(const uint8_t *buf, size_t len, uint8_t *year_minus_1900,
                       uint8_t *month, uint8_t *day, uint8_t *day_of_week)
{
    if (len < 4) return -1;
    if (year_minus_1900) *year_minus_1900 = buf[0];
    if (month) *month = buf[1];
    if (day) *day = buf[2];
    if (day_of_week) *day_of_week = buf[3];
    return 4;
}

int bacnet_decode_time(const uint8_t *buf, size_t len, uint8_t *hour,
                       uint8_t *minute, uint8_t *second, uint8_t *hundredths)
{
    if (len < 4) return -1;
    if (hour) *hour = buf[0];
    if (minute) *minute = buf[1];
    if (second) *second = buf[2];
    if (hundredths) *hundredths = buf[3];
    return 4;
}
