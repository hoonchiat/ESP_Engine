/*
 * bacnet_apdu.c — BACnet application layer (Protocol_Revision 23).
 *
 * Phase 1: Who-Is / I-Am.  Phase 2: ReadProperty, ReadPropertyMultiple,
 * WriteProperty over the 37-object model with typed Present_Value and
 * commandable outputs. Pure; builds on bacnet_tag. Operates on the APDU only —
 * the BVLC/NPDU layers are handled by the caller. See bacnet_apdu.h.
 */
#include "bacnet_apdu.h"
#include "bacnet_objects.h"   /* BACNET_N_OBJS */
#include "bacnet_tag.h"
#include <string.h>

/* Conformance signalling. */
#define PROTOCOL_VERSION   1
#define PROTOCOL_REVISION  23
#define MODEL_NAME         "ESP32_BACnetIP"
#define VENDOR_NAME        "DIY Open BAS"
#define FIRMWARE_REVISION  "0.2"
#define APP_SW_VERSION     "0.2"

/* PDU type octets (type << 4). */
#define PDU_CONFIRMED   0x00
#define PDU_UNCONFIRMED 0x10
#define PDU_SIMPLE_ACK  0x20
#define PDU_COMPLEX_ACK 0x30
#define PDU_ERROR       0x50
#define PDU_REJECT      0x60
#define PDU_ABORT       0x70

/* Services. */
#define SVC_I_AM           0
#define SVC_I_HAVE         1
#define SVC_UNCONF_COV_NOTIF 2 /* UnconfirmedCOVNotification (DS-COV-B) */
#define SVC_SUBSCRIBE_COV  5   /* DS-COV-B */
#define SVC_TIME_SYNC      6
#define SVC_WHO_HAS        7
#define SVC_WHO_IS         8
#define SVC_UTC_TIME_SYNC  9
#define SVC_READ_PROPERTY  12
#define SVC_READ_PROP_MULT 14
#define SVC_WRITE_PROPERTY 15
#define SVC_DCC            17   /* DeviceCommunicationControl */
#define SVC_RD             20   /* ReinitializeDevice         */

/* Property identifiers (clause 21). */
#define PROP_ACKED_TRANSITIONS 0
#define PROP_APP_SW_VERSION   12
#define PROP_EVENT_STATE      36
#define PROP_FIRMWARE_REV     44
#define PROP_MAX_APDU         62
#define PROP_MODEL_NAME       70
#define PROP_NUMBER_OF_STATES 74
#define PROP_OBJECT_ID        75
#define PROP_OBJECT_LIST      76
#define PROP_OBJECT_NAME      77
#define PROP_OBJECT_TYPE      79
#define PROP_OPTIONAL         80
#define PROP_OUT_OF_SERVICE   81
#define PROP_POLARITY         84
#define PROP_PRESENT_VALUE    85
#define PROP_COV_INCREMENT    22
#define PROP_PRIORITY_ARRAY   87
#define PROP_PROTO_OBJ_TYPES  96
#define PROP_PROTO_SERVICES   97
#define PROP_PROTOCOL_VERSION 98
#define PROP_RELINQUISH_DEF   104
#define PROP_REQUIRED         105
#define PROP_SEGMENTATION     107
#define PROP_STATE_TEXT       110
#define PROP_STATUS_FLAGS     111
#define PROP_SYSTEM_STATUS    112
#define PROP_UNITS            117
#define PROP_VENDOR_ID        120
#define PROP_VENDOR_NAME      121
#define PROP_PROTOCOL_REV     139
#define PROP_ACTIVE_COV_SUBS  152
#define PROP_DATABASE_REV     155
#define PROP_ALL              8
#define PROP_APDU_TIMEOUT     11
#define PROP_APDU_RETRIES     73
#define PROP_PROPERTY_LIST    371
#define PROP_DAYLIGHT_SAVINGS 24
#define PROP_DEVICE_ADDR_BIND 30
#define PROP_LOCAL_DATE       56
#define PROP_LOCAL_TIME       57
#define PROP_UTC_OFFSET       119

#define UNITS_NO_UNITS 95
#define SEGMENTATION_NONE 3

/* Error classes / codes, reject reason. */
#define ECLASS_DEVICE   0
#define ECLASS_OBJECT   1
#define ECLASS_PROPERTY 2
#define ECLASS_SECURITY 4   /* ASHRAE 135: SECURITY error class is 4 */
#define ECLASS_SERVICES 5
#define ECODE_PASSWORD_FAILURE 26
#define ECODE_OTHER 0
#define ECODE_UNKNOWN_OBJECT      31
#define ECODE_UNKNOWN_PROPERTY    32
#define ECODE_VALUE_OUT_OF_RANGE  37
#define ECODE_WRITE_ACCESS_DENIED 40
#define ECODE_INVALID_ARRAY_INDEX 42
#define ECODE_INVALID_DATA_TYPE   9
#define ECODE_OPT_NOT_SUPPORTED   45
#define ECODE_NOT_ARRAY           50   /* property-is-not-an-array */
/* Resources class, for a SubscribeCOV that can't be stored (table full). Per
 * ASHRAE 135 the SECURITY error class is 4 and RESOURCES is 3 (ECLASS_SECURITY
 * above carries 4, used by the DCC/RD password-failure path). */
#define ECLASS_RESOURCES 3
#define ECODE_NO_SPACE_TO_ADD_LIST_ELEMENT 19
#define REJECT_UNRECOGNIZED_SERVICE 9
#define ABORT_SEGMENTATION_NOT_SUPPORTED 4

#define OPENING_TAG(n) (uint8_t)(((n) << 4) | 0x0E)
#define CLOSING_TAG(n) (uint8_t)(((n) << 4) | 0x0F)

/* encode_object_property return codes (<0). */
#define EP_UNKNOWN_PROPERTY (-1)
#define EP_INVALID_INDEX    (-2)
#define EP_NOT_ARRAY        (-3)   /* array index given for a non-array property */

/* Intermediate buffer for one property's encoded value. Sized for the largest
 * property this device produces: Active_COV_Subscriptions (up to 16 entries of
 * ~40 bytes) and Object_List (73 object-ids). The ReadProperty/RPM handlers then
 * bound the whole response against out_cap (aborting if segmentation would be
 * needed), so this only has to hold one property. */
#define ENC_PROP_BUF 800

/* ---- object-class helpers ------------------------------------------------ */
static bool is_analog(uint16_t t)
{ return t == BACNET_OBJ_ANALOG_INPUT || t == BACNET_OBJ_ANALOG_OUTPUT || t == BACNET_OBJ_ANALOG_VALUE; }
static bool is_multistate(uint16_t t)
{ return t == BACNET_OBJ_MULTISTATE_INPUT || t == BACNET_OBJ_MULTISTATE_OUTPUT || t == BACNET_OBJ_MULTISTATE_VALUE; }
static bool is_commandable(uint16_t t)
{ return t == BACNET_OBJ_ANALOG_OUTPUT || t == BACNET_OBJ_BINARY_OUTPUT || t == BACNET_OBJ_MULTISTATE_OUTPUT
      || t == BACNET_OBJ_ANALOG_VALUE  || t == BACNET_OBJ_BINARY_VALUE  || t == BACNET_OBJ_MULTISTATE_VALUE; }
/* Polarity is a property of Binary Input / Binary Output only — NOT Binary Value. */
static bool has_polarity(uint16_t t)
{ return t == BACNET_OBJ_BINARY_INPUT || t == BACNET_OBJ_BINARY_OUTPUT; }

/* Encode a Present_Value / priority element by object class from a float. */
static int encode_pv(uint8_t *v, uint16_t t, float val)
{
    if (is_analog(t))     return bacnet_encode_real(v, val);
    uint32_t whole = val > 0.0f && val < 1e9f ? (uint32_t)(val + 0.5f) : 0;   /* NaN gives 0 */
    if (is_multistate(t)) return bacnet_encode_unsigned(v, whole);
    return bacnet_encode_enumerated(v, whole);                    /* binary */
}

/* ---- small PDU helpers --------------------------------------------------- */
static int put_context_object_id(uint8_t *b, uint8_t tag, uint16_t type, uint32_t inst)
{
    b[0] = (uint8_t)((tag << 4) | 0x08 | 0x04);
    uint32_t v = (((uint32_t)type & 0x3FF) << 22) | (inst & 0x3FFFFF);
    b[1] = (uint8_t)(v >> 24); b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 8);  b[4] = (uint8_t)v;
    return 5;
}

/* ---- context-tagged primitives not in bacnet_tag (local) ----------------- */
/* Context Boolean: context tag (length 1) + one content octet (0/1) -- matches
 * this stack's context-boolean decode (value in the content octet). */
static int put_context_boolean(uint8_t *b, uint8_t tag, bool val)
{
    b[0] = (uint8_t)((tag << 4) | 0x08 | 0x01);
    b[1] = val ? 1 : 0;
    return 2;
}
/* Context REAL: context tag (length 4) + 4 big-endian IEEE-754 octets. */
static int put_context_real(uint8_t *b, uint8_t tag, float val)
{
    uint32_t u; memcpy(&u, &val, 4);
    b[0] = (uint8_t)((tag << 4) | 0x08 | 0x04);
    b[1] = (uint8_t)(u >> 24); b[2] = (uint8_t)(u >> 16);
    b[3] = (uint8_t)(u >> 8);  b[4] = (uint8_t)u;
    return 5;
}
/* Application OCTET STRING (tag 6): length in the nibble when <5, else one
 * extended-length octet (callers here pass len < 254). */
static int put_octet_string(uint8_t *b, const uint8_t *data, int len)
{
    int n = 0;
    if (len < 5) b[n++] = (uint8_t)(0x60 | len);
    else       { b[n++] = 0x65; b[n++] = (uint8_t)len; }
    memcpy(b + n, data, (size_t)len); n += len;
    return n;
}

/* Encode one BACnetCOVSubscription element (clause 21) for the device
 * Active_COV_Subscriptions list. The subscriber is encoded as a BACnetRecipient
 * `address` (BACnet/IP MAC = 4 IP octets + 2 port octets) since the transport
 * knows the socket address, not the subscriber's Device instance. */
static int encode_cov_subscription(uint8_t *v, const bacnet_cov_sub_view_t *s)
{
    int n = 0;
    /* recipient [0] BACnetRecipientProcess */
    n += bacnet_encode_opening_tag(v + n, 0);
        /* recipient [0] BACnetRecipient : address [1] BACnetAddress */
        n += bacnet_encode_opening_tag(v + n, 0);
            n += bacnet_encode_opening_tag(v + n, 1);
                n += bacnet_encode_unsigned(v + n, 0);         /* network-number 0 (local) */
                uint8_t mac[6];
                mac[0] = (uint8_t)(s->addr);       mac[1] = (uint8_t)(s->addr >> 8);
                mac[2] = (uint8_t)(s->addr >> 16); mac[3] = (uint8_t)(s->addr >> 24);
                mac[4] = (uint8_t)(s->port >> 8);  mac[5] = (uint8_t)(s->port);
                n += put_octet_string(v + n, mac, 6);          /* IP(4) + port(2) */
            n += bacnet_encode_closing_tag(v + n, 1);
        n += bacnet_encode_closing_tag(v + n, 0);
        n += bacnet_encode_context_unsigned(v + n, 1, s->process_id);
    n += bacnet_encode_closing_tag(v + n, 0);
    /* monitoredPropertyReference [1] BACnetObjectPropertyReference */
    n += bacnet_encode_opening_tag(v + n, 1);
        n += put_context_object_id(v + n, 0, s->obj_type, s->obj_inst);
        n += bacnet_encode_context_unsigned(v + n, 1, PROP_PRESENT_VALUE);
    n += bacnet_encode_closing_tag(v + n, 1);
    /* issueConfirmedNotifications [2], timeRemaining [3], covIncrement [4] (opt) */
    n += put_context_boolean(v + n, 2, s->confirmed);
    n += bacnet_encode_context_unsigned(v + n, 3, s->time_remaining);
    if (s->has_increment) n += put_context_real(v + n, 4, s->cov_increment);
    return n;
}

static int error_pdu(uint8_t *out, uint8_t svc, uint8_t invoke, uint32_t ec, uint32_t co)
{
    int n = 0;
    out[n++] = PDU_ERROR; out[n++] = invoke; out[n++] = svc;
    n += bacnet_encode_enumerated(out + n, ec);
    n += bacnet_encode_enumerated(out + n, co);
    return n;
}

/* Abort-PDU. The SRV (server) bit (0x01) is set because we are the responder. */
static int abort_pdu(uint8_t *out, uint8_t invoke, uint8_t reason)
{
    out[0] = (uint8_t)(PDU_ABORT | 0x01);
    out[1] = invoke;
    out[2] = reason;
    return 3;
}

static void set_bit(uint8_t *octets, int idx) { octets[idx / 8] |= (uint8_t)(0x80 >> (idx % 8)); }

/* ---- property list ------------------------------------------------------- */
/* Property_List contents (excludes object-id/name/type and property-list). */
static int property_list_ids(uint16_t otype, bool is_device, uint32_t *ids)
{
    if (is_device) {
        static const uint32_t L[] = {
            PROP_SYSTEM_STATUS, PROP_VENDOR_NAME, PROP_VENDOR_ID, PROP_MODEL_NAME,
            PROP_FIRMWARE_REV, PROP_APP_SW_VERSION, PROP_PROTOCOL_VERSION, PROP_PROTOCOL_REV,
            PROP_PROTO_SERVICES, PROP_PROTO_OBJ_TYPES, PROP_OBJECT_LIST, PROP_MAX_APDU,
            PROP_SEGMENTATION, PROP_APDU_TIMEOUT, PROP_APDU_RETRIES, PROP_DATABASE_REV,
            PROP_DEVICE_ADDR_BIND,                      /* required */
            PROP_ACTIVE_COV_SUBS,                       /* required: device executes SubscribeCOV */
            PROP_LOCAL_DATE, PROP_LOCAL_TIME,           /* DM-TS-B */
            PROP_UTC_OFFSET, PROP_DAYLIGHT_SAVINGS };   /* DM-UTC-B */
        memcpy(ids, L, sizeof L); return (int)(sizeof L / sizeof L[0]);
    }
    int n = 0;
    ids[n++] = PROP_PRESENT_VALUE;
    ids[n++] = PROP_STATUS_FLAGS;
    ids[n++] = PROP_EVENT_STATE;
    ids[n++] = PROP_OUT_OF_SERVICE;
    if (is_analog(otype))     { ids[n++] = PROP_UNITS; ids[n++] = PROP_COV_INCREMENT; }
    if (has_polarity(otype))  ids[n++] = PROP_POLARITY;
    if (is_multistate(otype)) { ids[n++] = PROP_NUMBER_OF_STATES; ids[n++] = PROP_STATE_TEXT; }
    if (is_commandable(otype)) { ids[n++] = PROP_PRIORITY_ARRAY; ids[n++] = PROP_RELINQUISH_DEF; }
    return n;
}

/* Full ordered property set incl. object-id/name/type (for the ALL/REQUIRED
 * special property identifiers). */
static int all_property_ids(uint16_t otype, bool is_device, uint32_t *ids)
{
    int n = 0;
    ids[n++] = PROP_OBJECT_ID; ids[n++] = PROP_OBJECT_NAME; ids[n++] = PROP_OBJECT_TYPE;
    n += property_list_ids(otype, is_device, ids + n);
    ids[n++] = PROP_PROPERTY_LIST;
    return n;
}

/* Is this property an array on this object (so an array index is meaningful)? */
static bool is_array_property(uint32_t propid, bool is_device, uint16_t otype)
{
    if (propid == PROP_PROPERTY_LIST) return true;
    if (propid == PROP_OBJECT_LIST && is_device) return true;
    if (propid == PROP_PRIORITY_ARRAY && is_commandable(otype)) return true;
    if (propid == PROP_STATE_TEXT && is_multistate(otype)) return true;
    return false;
}

/* Does `propid` exist on this object (used to pick unknown-property vs denied)? */
static bool prop_in_object(uint16_t otype, bool is_device, uint32_t propid)
{
    uint32_t ids[32];
    int m = all_property_ids(otype, is_device, ids);
    for (int i = 0; i < m; ++i) if (ids[i] == propid) return true;
    return false;
}

/* Encode an array property element-or-whole per the (optional) array index. */
static int encode_id_array(uint8_t *v, const uint32_t *elems, int n, int is_objid, int32_t idx)
{
    if (idx == 0) return bacnet_encode_unsigned(v, (uint32_t)n);
    if (idx > 0) {
        if (idx > n) return EP_INVALID_INDEX;
        return is_objid
            ? bacnet_encode_object_id(v, (uint16_t)(elems[idx - 1] >> 22), elems[idx - 1] & 0x3FFFFF)
            : bacnet_encode_enumerated(v, elems[idx - 1]);
    }
    int b = 0;
    for (int i = 0; i < n; ++i)
        b += is_objid
            ? bacnet_encode_object_id(v + b, (uint16_t)(elems[i] >> 22), elems[i] & 0x3FFFFF)
            : bacnet_encode_enumerated(v + b, elems[i]);
    return b;
}

/* Encode a Priority_Array (16 slots; NULL where relinquished) with optional idx. */
static int encode_priority_array(uint8_t *v, uint16_t type, uint32_t inst,
                                 const bacnet_object_io_t *io, int32_t idx)
{
    if (idx == 0) return bacnet_encode_unsigned(v, 16);
    if (idx > 0) {
        if (idx > 16) return EP_INVALID_INDEX;
        float val;
        if (io->get_priority && io->get_priority(type, inst, (uint8_t)idx, &val))
            return encode_pv(v, type, val);
        v[0] = 0x00; return 1;                      /* NULL element */
    }
    int b = 0;
    for (uint8_t slot = 1; slot <= 16; ++slot) {
        float val;
        if (io->get_priority && io->get_priority(type, inst, slot, &val))
            b += encode_pv(v + b, type, val);
        else
            v[b++] = 0x00;                           /* NULL */
    }
    return b;
}

/* Build a property value into v[] (content between the [3]/[4] tags). */
static int encode_object_property(uint8_t *v, uint16_t otype, uint32_t oinst,
                                  uint32_t propid, int32_t arrayidx, bool is_device,
                                  const bacnet_device_info_t *dev,
                                  const bacnet_object_io_t *io)
{
    if (is_device) {
        switch (propid) {
        case PROP_OBJECT_ID:       return bacnet_encode_object_id(v, BACNET_OBJ_DEVICE, dev->device_instance);
        case PROP_OBJECT_TYPE:     return bacnet_encode_enumerated(v, BACNET_OBJ_DEVICE);
        case PROP_OBJECT_NAME:     return bacnet_encode_character_string(v, 128, dev->device_name ? dev->device_name : "");
        case PROP_SYSTEM_STATUS:   return bacnet_encode_enumerated(v, 0 /* operational */);
        case PROP_VENDOR_NAME:     return bacnet_encode_character_string(v, 64, VENDOR_NAME);
        case PROP_VENDOR_ID:       return bacnet_encode_unsigned(v, dev->vendor_id);
        case PROP_MODEL_NAME:      return bacnet_encode_character_string(v, 64, MODEL_NAME);
        case PROP_FIRMWARE_REV:    return bacnet_encode_character_string(v, 32, FIRMWARE_REVISION);
        case PROP_APP_SW_VERSION:  return bacnet_encode_character_string(v, 32, APP_SW_VERSION);
        case PROP_PROTOCOL_VERSION:return bacnet_encode_unsigned(v, PROTOCOL_VERSION);
        case PROP_PROTOCOL_REV:    return bacnet_encode_unsigned(v, PROTOCOL_REVISION);
        case PROP_MAX_APDU:        return bacnet_encode_unsigned(v, dev->max_apdu);
        case PROP_SEGMENTATION:    return bacnet_encode_enumerated(v, SEGMENTATION_NONE);
        case PROP_DATABASE_REV:    return bacnet_encode_unsigned(v, 1);
        case PROP_APDU_TIMEOUT:    return bacnet_encode_unsigned(v, 3000);
        case PROP_APDU_RETRIES:    return bacnet_encode_unsigned(v, 3);
        case PROP_DEVICE_ADDR_BIND: return 0;     /* Device_Address_Binding: empty list */
        case PROP_ACTIVE_COV_SUBS: {
            /* List of BACnetCOVSubscription (empty when none / no accessor). Bounded
             * to what fits the intermediate buffer; the whole response is then bounded
             * against out_cap by the RP/RPM caller (segmentation abort if too large). */
            if (!dev->cov_sub_at) return 0;
            int b = 0;
            bacnet_cov_sub_view_t s1;
            for (int i = 0; dev->cov_sub_at(i, &s1); i++) {
                if (b + 64 > ENC_PROP_BUF) break;     /* 64 >= one encoded element */
                b += encode_cov_subscription(v + b, &s1);
            }
            return b;
        }
        case PROP_UTC_OFFSET:      return bacnet_encode_signed(v, 0);
        case PROP_DAYLIGHT_SAVINGS:return bacnet_encode_boolean(v, false);
        case PROP_LOCAL_DATE: {
            uint8_t yb = 0xFF, mo = 0xFF, d = 0xFF, dow = 0xFF;   /* unspecified */
            bacnet_date_t dt; bacnet_time_t tt;
            if (dev->clock_get && dev->clock_get(&dt, &tt)) {
                yb = (uint8_t)(dt.year - 1900); mo = dt.month; d = dt.day; dow = dt.weekday;
            }
            return bacnet_encode_date(v, yb, mo, d, dow);
        }
        case PROP_LOCAL_TIME: {
            uint8_t hh = 0xFF, mm = 0xFF, ss = 0xFF, hs = 0xFF;   /* unspecified */
            bacnet_date_t dt; bacnet_time_t tt;
            if (dev->clock_get && dev->clock_get(&dt, &tt)) {
                hh = tt.hour; mm = tt.minute; ss = tt.second; hs = tt.hundredths;
            }
            return bacnet_encode_time(v, hh, mm, ss, hs);
        }
        case PROP_PROTO_SERVICES: {
            uint8_t b[5] = {0};        /* 40-bit BACnetServicesSupported */
            set_bit(b, 5);                                    /* subscribeCOV (DS-COV-B) */
            set_bit(b, 12); set_bit(b, 14); set_bit(b, 15);   /* RP / RPM / WP */
            set_bit(b, 17); set_bit(b, 20);                   /* DCC / ReinitializeDevice */
            set_bit(b, 26); set_bit(b, 27);                   /* i-Am / i-Have */
            set_bit(b, 28);                                   /* unconfirmedCOVNotification (DS-COV-B) */
            set_bit(b, 32); set_bit(b, 33); set_bit(b, 34);   /* timeSync / who-Has / who-Is */
            set_bit(b, 36);                                   /* utcTimeSync */
            return bacnet_encode_bitstring(v, b, 40);
        }
        case PROP_PROTO_OBJ_TYPES: {
            /* Only the object types this device actually instantiates: BTL checks
             * that every bit set is an object type the device can contain. */
            uint8_t b[3] = {0};        /* bits 0..19 */
            set_bit(b, 0); set_bit(b, 1); set_bit(b, 2);      /* AI AO AV */
            set_bit(b, 3); set_bit(b, 4); set_bit(b, 5);      /* BI BO BV */
            set_bit(b, 8);                                    /* Device */
            set_bit(b, 19);                                   /* MSV */
            return bacnet_encode_bitstring(v, b, 20);
        }
        case PROP_OBJECT_LIST: {
            uint32_t elems[1 + BACNET_N_OBJS]; int n = 0;     /* Device + every point */
            elems[n++] = ((uint32_t)BACNET_OBJ_DEVICE << 22) | (dev->device_instance & 0x3FFFFF);
            uint32_t cnt = io->count();
            for (uint32_t k = 0; k < cnt && n < (int)(sizeof elems / sizeof elems[0]); ++k) {
                uint16_t t; uint32_t i2;
                if (io->at(k, &t, &i2)) elems[n++] = ((uint32_t)t << 22) | (i2 & 0x3FFFFF);
            }
            return encode_id_array(v, elems, n, 1 /*objid*/, arrayidx);
        }
        case PROP_PROPERTY_LIST: {
            uint32_t ids[32]; int n = property_list_ids(0, true, ids);
            return encode_id_array(v, ids, n, 0, arrayidx);
        }
        default: return EP_UNKNOWN_PROPERTY;
        }
    }

    /* non-device object */
    const char *name = NULL; bool w; uint16_t units = UNITS_NO_UNITS, num_states = 0;
    io->info(otype, oinst, &name, &w, &units, &num_states);
    switch (propid) {
    case PROP_OBJECT_ID:   return bacnet_encode_object_id(v, otype, oinst);
    case PROP_OBJECT_TYPE: return bacnet_encode_enumerated(v, otype);
    case PROP_OBJECT_NAME: return bacnet_encode_character_string(v, 64, name ? name : "");
    case PROP_EVENT_STATE: return bacnet_encode_enumerated(v, 0 /* normal */);
    case PROP_OUT_OF_SERVICE: return bacnet_encode_boolean(v, io->get_oos && io->get_oos(otype, oinst));
    case PROP_STATUS_FLAGS: {
        bool valid = true; io->get(otype, oinst, &valid);
        bool oos = io->get_oos && io->get_oos(otype, oinst);
        /* overridden is a local physical-override indication (not applicable
         * here) and is independent of Out_Of_Service -> always FALSE. */
        return bacnet_encode_status_flags(v, false, !valid, false, oos);
    }
    case PROP_PRESENT_VALUE: {
        bool valid; float val = io->get(otype, oinst, &valid);
        return encode_pv(v, otype, val);
    }
    case PROP_UNITS:
        if (!is_analog(otype)) return EP_UNKNOWN_PROPERTY;
        return bacnet_encode_enumerated(v, units);
    case PROP_COV_INCREMENT: {
        if (!is_analog(otype)) return EP_UNKNOWN_PROPERTY;
        float inc = 0.1f;
        if (io->get_cov_increment) io->get_cov_increment(otype, oinst, &inc);
        return bacnet_encode_real(v, inc);
    }
    case PROP_NUMBER_OF_STATES:
        if (!is_multistate(otype)) return EP_UNKNOWN_PROPERTY;
        return bacnet_encode_unsigned(v, num_states);
    case PROP_STATE_TEXT: {
        if (!is_multistate(otype)) return EP_UNKNOWN_PROPERTY;
        if (arrayidx == 0) return bacnet_encode_unsigned(v, num_states);
        if (arrayidx > num_states) return EP_INVALID_INDEX;
        if (arrayidx > 0) return bacnet_encode_character_string(v, 64, bacnet_mode_text((uint32_t)arrayidx));
        int b = 0;
        for (uint32_t s = 1; s <= num_states; ++s) b += bacnet_encode_character_string(v + b, 64, bacnet_mode_text(s));
        return b;
    }
    case PROP_POLARITY:
        if (!has_polarity(otype)) return EP_UNKNOWN_PROPERTY;
        return bacnet_encode_enumerated(v, 0 /* normal */);
    case PROP_PRIORITY_ARRAY:
        if (!is_commandable(otype)) return EP_UNKNOWN_PROPERTY;
        return encode_priority_array(v, otype, oinst, io, arrayidx);
    case PROP_RELINQUISH_DEF: {
        if (!is_commandable(otype)) return EP_UNKNOWN_PROPERTY;
        float rd = 0.0f;
        if (io->get_relinquish_default) io->get_relinquish_default(otype, oinst, &rd);
        return encode_pv(v, otype, rd);
    }
    case PROP_PROPERTY_LIST: {
        uint32_t ids[32]; int n = property_list_ids(otype, false, ids);
        return encode_id_array(v, ids, n, 0, arrayidx);
    }
    default: return EP_UNKNOWN_PROPERTY;
    }
}

/* Parse ctx[0] object-id + ctx[1] property-id + optional ctx[2] array index. */
static int parse_object_and_property(const uint8_t *p, int rem, uint16_t *otype,
                                     uint32_t *oinst, uint32_t *propid, int32_t *arrayidx)
{
    uint8_t tn; bool ctx; uint32_t lvt; const uint8_t *p0 = p;
    int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || !ctx || tn != 0 || lvt != 4) return -1;
    if (bacnet_decode_object_id(p + c, rem - c, otype, oinst) < 0) return -1;
    p += c + 4; rem -= c + 4;

    c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || !ctx || tn != 1) return -1;
    if (bacnet_decode_unsigned(p + c, rem - c, lvt, propid) < 0) return -1;
    p += c + lvt; rem -= c + lvt;

    *arrayidx = -1;
    if (rem > 0) {
        c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
        if (c > 0 && ctx && tn == 2) {
            uint32_t ai; if (bacnet_decode_unsigned(p + c, rem - c, lvt, &ai) >= 0) {
                *arrayidx = (int32_t)ai; p += c + lvt;
            }
        }
    }
    return (int)(p - p0);
}

static int read_prop_ack_header(uint8_t *out, uint8_t invoke, uint16_t otype,
                                uint32_t oinst, uint32_t propid, int32_t arrayidx)
{
    int n = 0;
    out[n++] = PDU_COMPLEX_ACK; out[n++] = invoke; out[n++] = SVC_READ_PROPERTY;
    n += put_context_object_id(out + n, 0, otype, oinst);
    n += bacnet_encode_context_unsigned(out + n, 1, propid);
    if (arrayidx >= 0) n += bacnet_encode_context_unsigned(out + n, 2, (uint32_t)arrayidx);
    return n;
}

static int handle_read_property(const uint8_t *p, int rem, uint8_t invoke,
                                const bacnet_device_info_t *dev,
                                const bacnet_object_io_t *io, uint8_t *out, uint16_t out_cap)
{
    uint16_t otype; uint32_t oinst, propid; int32_t arrayidx;
    if (parse_object_and_property(p, rem, &otype, &oinst, &propid, &arrayidx) < 0) return 0;

    bool is_device = (otype == BACNET_OBJ_DEVICE && oinst == dev->device_instance);
    const char *nm; bool w; uint16_t u, ns;
    if (!is_device && !io->info(otype, oinst, &nm, &w, &u, &ns))
        return error_pdu(out, SVC_READ_PROPERTY, invoke, ECLASS_OBJECT, ECODE_UNKNOWN_OBJECT);

    uint8_t v[ENC_PROP_BUF];
    int vn = encode_object_property(v, otype, oinst, propid, arrayidx, is_device, dev, io);
    if (vn == EP_UNKNOWN_PROPERTY)
        return error_pdu(out, SVC_READ_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_UNKNOWN_PROPERTY);
    if (vn == EP_INVALID_INDEX)
        return error_pdu(out, SVC_READ_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_INVALID_ARRAY_INDEX);
    if (arrayidx >= 0 && !is_array_property(propid, is_device, otype))
        return error_pdu(out, SVC_READ_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_NOT_ARRAY);

    int n = read_prop_ack_header(out, invoke, otype, oinst, propid, arrayidx);
    n += bacnet_encode_opening_tag(out + n, 3);
    if ((uint16_t)(n + vn + 1) > out_cap)           /* response won't fit, no segmentation */
        return abort_pdu(out, invoke, ABORT_SEGMENTATION_NOT_SUPPORTED);
    memcpy(out + n, v, vn); n += vn;
    n += bacnet_encode_closing_tag(out + n, 3);
    return n;
}

/* Emit one property's result inside an RPM list-of-results (property-value or
 * property-access-error). Returns bytes added, or -1 on capacity overflow. */
static int rpm_emit_one(uint8_t *out, int n, uint16_t out_cap, uint16_t otype,
                        uint32_t oinst, uint32_t propid, int32_t arrayidx,
                        bool is_device, bool known,
                        const bacnet_device_info_t *dev, const bacnet_object_io_t *io)
{
    /* The propid (context-2) + optional arrayidx (context-3) prelude is up to
     * ~10 bytes; guard it before writing, since out[] has no slack beyond
     * out_cap. The value/error block has its own checks below. */
    if ((uint16_t)(n + 10) > out_cap) return -1;
    n += bacnet_encode_context_unsigned(out + n, 2, propid);
    if (arrayidx >= 0) n += bacnet_encode_context_unsigned(out + n, 3, (uint32_t)arrayidx);

    uint8_t v[ENC_PROP_BUF];
    int vn;
    if (!known)
        vn = EP_UNKNOWN_PROPERTY;                 /* mapped to unknown-object below */
    else if (arrayidx >= 0 && !is_array_property(propid, is_device, otype))
        vn = EP_NOT_ARRAY;
    else
        vn = encode_object_property(v, otype, oinst, propid, arrayidx, is_device, dev, io);
    if (vn >= 0) {
        if ((uint16_t)(n + vn + 2) > out_cap) return -1;
        n += bacnet_encode_opening_tag(out + n, 4);
        memcpy(out + n, v, vn); n += vn;
        n += bacnet_encode_closing_tag(out + n, 4);
    } else {
        uint32_t ec = known ? ECLASS_PROPERTY : ECLASS_OBJECT;
        uint32_t co = !known ? ECODE_UNKNOWN_OBJECT
                     : (vn == EP_INVALID_INDEX ? ECODE_INVALID_ARRAY_INDEX
                     : (vn == EP_NOT_ARRAY     ? ECODE_NOT_ARRAY : ECODE_UNKNOWN_PROPERTY));
        if ((uint16_t)(n + 8) > out_cap) return -1;
        n += bacnet_encode_opening_tag(out + n, 5);
        n += bacnet_encode_enumerated(out + n, ec);
        n += bacnet_encode_enumerated(out + n, co);
        n += bacnet_encode_closing_tag(out + n, 5);
    }
    return n;
}

static int handle_read_property_multiple(const uint8_t *p, int rem, uint8_t invoke,
                                         const bacnet_device_info_t *dev,
                                         const bacnet_object_io_t *io,
                                         uint8_t *out, uint16_t out_cap)
{
    if (out_cap < 8) return 0;                      /* no room even for the ACK header */
    int n = 0;
    out[n++] = PDU_COMPLEX_ACK; out[n++] = invoke; out[n++] = SVC_READ_PROP_MULT;

    uint8_t tn; bool ctx; uint32_t lvt;
    while (rem > 0) {
        int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
        if (c <= 0 || !ctx || tn != 0 || lvt != 4) return 0;
        uint16_t otype; uint32_t oinst;
        if (bacnet_decode_object_id(p + c, rem - c, &otype, &oinst) < 0) return 0;
        p += c + 4; rem -= c + 4;
        if (rem < 1 || p[0] != OPENING_TAG(1)) return 0;
        p += 1; rem -= 1;

        bool is_device = (otype == BACNET_OBJ_DEVICE && oinst == dev->device_instance);
        const char *nm; bool w; uint16_t u, ns;
        bool known = is_device || io->info(otype, oinst, &nm, &w, &u, &ns);

        if ((uint16_t)(n + 8) > out_cap)            /* object-id header (~6) must fit */
            return abort_pdu(out, invoke, ABORT_SEGMENTATION_NOT_SUPPORTED);
        n += put_context_object_id(out + n, 0, otype, oinst);
        n += bacnet_encode_opening_tag(out + n, 1);

        while (rem >= 1 && p[0] != CLOSING_TAG(1)) {
            uint32_t propid; int32_t arrayidx = -1;
            c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
            if (c <= 0 || !ctx || tn != 0) return 0;
            if (bacnet_decode_unsigned(p + c, rem - c, lvt, &propid) < 0) return 0;
            p += c + lvt; rem -= c + lvt;
            if (rem >= 1) {
                int c2 = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
                if (c2 > 0 && ctx && tn == 1) {
                    uint32_t ai; if (bacnet_decode_unsigned(p + c2, rem - c2, lvt, &ai) >= 0) {
                        arrayidx = (int32_t)ai; p += c2 + lvt; rem -= c2 + lvt;
                    }
                }
            }

            if (known && (propid == PROP_ALL || propid == PROP_REQUIRED)) {
                uint32_t ids[32];
                int m = all_property_ids(otype, is_device, ids);
                for (int k = 0; k < m; ++k) {
                    n = rpm_emit_one(out, n, out_cap, otype, oinst, ids[k], -1,
                                     is_device, known, dev, io);
                    if (n < 0) return abort_pdu(out, invoke, ABORT_SEGMENTATION_NOT_SUPPORTED);
                }
            } else if (known && propid == PROP_OPTIONAL) {
                /* no optional properties implemented -> empty result set */
            } else {
                n = rpm_emit_one(out, n, out_cap, otype, oinst, propid, arrayidx,
                                 is_device, known, dev, io);
                if (n < 0) return abort_pdu(out, invoke, ABORT_SEGMENTATION_NOT_SUPPORTED);
            }
        }
        if (rem < 1) return 0;
        p += 1; rem -= 1;                                    /* consume CLOSING_TAG(1) */
        if ((uint16_t)(n + 1) > out_cap)
            return abort_pdu(out, invoke, ABORT_SEGMENTATION_NOT_SUPPORTED);
        n += bacnet_encode_closing_tag(out + n, 1);
    }
    return n;
}

/* Decode the value inside WriteProperty [3]..[3], and the optional [4] priority.
 * Sets *is_null on an application NULL (relinquish). Returns bytes consumed from
 * p (starting at the [3] opening tag), or <0 on malformed. */
static int decode_write_value(const uint8_t *p, int rem,
                              float *value, bool *is_null, uint8_t *priority)
{
    const uint8_t *p0 = p;
    *is_null = false; *priority = 16;
    if (rem < 1 || p[0] != OPENING_TAG(3)) return -1;
    p += 1; rem -= 1;

    uint8_t tn; bool ctx; uint32_t lvt;
    int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || ctx) return -1;
    if (tn == BACNET_TAG_NULL) {
        *is_null = true; p += c; rem -= c;      /* NULL value: tag only */
    } else if (tn == BACNET_TAG_REAL) {
        if (bacnet_decode_real(p + c, rem - c, value) < 0) return -1;
        p += c + 4; rem -= c + 4;
    } else if (tn == BACNET_TAG_UNSIGNED_INT || tn == BACNET_TAG_ENUMERATED) {
        uint32_t uu; if (bacnet_decode_unsigned(p + c, rem - c, lvt, &uu) < 0) return -1;
        *value = (float)uu; p += c + lvt; rem -= c + lvt;
    } else {
        return -2;                              /* wrong datatype */
    }
    if (rem >= 1 && p[0] == CLOSING_TAG(3)) { p += 1; rem -= 1; }

    if (rem >= 1) {                             /* optional [4] priority */
        c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
        if (c > 0 && ctx && tn == 4) {
            uint32_t pr; if (bacnet_decode_unsigned(p + c, rem - c, lvt, &pr) >= 0 && pr >= 1 && pr <= 16) {
                *priority = (uint8_t)pr; p += c + lvt;
            }
        }
    }
    return (int)(p - p0);
}

static int handle_write_property(const uint8_t *p, int rem, uint8_t invoke,
                                 const bacnet_object_io_t *io, uint8_t *out)
{
    uint16_t otype; uint32_t oinst, propid; int32_t arrayidx;
    int consumed = parse_object_and_property(p, rem, &otype, &oinst, &propid, &arrayidx);
    if (consumed < 0) return 0;
    p += consumed; rem -= consumed;

    const char *nm; bool writable = false; uint16_t u, ns;
    if (!io->info(otype, oinst, &nm, &writable, &u, &ns))
        return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_OBJECT, ECODE_UNKNOWN_OBJECT);

    /* Out_Of_Service (boolean) */
    if (propid == PROP_OUT_OF_SERVICE) {
        if (rem < 1 || p[0] != OPENING_TAG(3)) return 0;
        uint8_t tn; bool ctx; uint32_t lvt;
        int c = bacnet_decode_tag(p + 1, rem - 1, &tn, &ctx, &lvt);
        if (c <= 0 || ctx || tn != BACNET_TAG_BOOLEAN)
            return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_INVALID_DATA_TYPE);
        int r = io->set_oos ? io->set_oos(otype, oinst, lvt != 0) : 2;
        if (r != 0) return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_WRITE_ACCESS_DENIED);
        int n = 0; out[n++] = PDU_SIMPLE_ACK; out[n++] = invoke; out[n++] = SVC_WRITE_PROPERTY;
        return n;
    }

    /* COV_Increment (REAL, analog objects) -- client-writable per DS-COV-B. */
    if (propid == PROP_COV_INCREMENT) {
        if (!is_analog(otype))
            return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_UNKNOWN_PROPERTY);
        if (rem < 1 || p[0] != OPENING_TAG(3)) return 0;
        uint8_t tn; bool ctx; uint32_t lvt;
        int c = bacnet_decode_tag(p + 1, rem - 1, &tn, &ctx, &lvt);
        if (c <= 0 || ctx || tn != BACNET_TAG_REAL || lvt != 4)
            return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_INVALID_DATA_TYPE);
        float inc;
        if (bacnet_decode_real(p + 1 + c, rem - 1 - c, &inc) < 0)
            return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_INVALID_DATA_TYPE);
        int r = io->set_cov_increment ? io->set_cov_increment(otype, oinst, inc) : 2;
        if (r == 1) return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_VALUE_OUT_OF_RANGE);
        if (r != 0) return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_WRITE_ACCESS_DENIED);
        int n = 0; out[n++] = PDU_SIMPLE_ACK; out[n++] = invoke; out[n++] = SVC_WRITE_PROPERTY;
        return n;
    }

    if (propid != PROP_PRESENT_VALUE) {
        /* known-but-read-only -> write-access-denied; otherwise unknown-property. */
        uint32_t co = prop_in_object(otype, false, propid)
                    ? ECODE_WRITE_ACCESS_DENIED : ECODE_UNKNOWN_PROPERTY;
        return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, co);
    }

    float value = 0.0f; bool is_null; uint8_t priority;
    int dv = decode_write_value(p, rem, &value, &is_null, &priority);
    if (dv == -2)
        return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_INVALID_DATA_TYPE);
    if (dv < 0) return 0;

    /* Priority 6 is reserved by the standard (minimum on/off time) and not
     * supported here -> reject a write (or relinquish) to it. */
    if (is_commandable(otype) && priority == 6)
        return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_WRITE_ACCESS_DENIED);

    int r;
    if (is_commandable(otype)) {
        r = io->set_priority ? io->set_priority(otype, oinst, value, priority, is_null) : 2;
    } else {
        if (is_null)   /* relinquish is meaningless on a non-commandable object */
            return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_WRITE_ACCESS_DENIED);
        r = io->set(otype, oinst, value);
    }
    if (r == 1) return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_VALUE_OUT_OF_RANGE);
    if (r == 2) return error_pdu(out, SVC_WRITE_PROPERTY, invoke, ECLASS_PROPERTY, ECODE_WRITE_ACCESS_DENIED);

    int n = 0; out[n++] = PDU_SIMPLE_ACK; out[n++] = invoke; out[n++] = SVC_WRITE_PROPERTY;
    return n;
}

/* ---- Phase 3: device management ------------------------------------------ */

/* DeviceCommunicationControl and ReinitializeDevice silence or restart the unit, and
 * BACnet has no login: without a password on the unit both are refused. A request must
 * carry the matching char-string; `pw`/`pwlen` are its body (without the leading
 * character-set octet), or NULL if the request omitted it. A wrong one costs the sender
 * two seconds (the transport counts pw_wait_s down), so that guessing is slow. */
static bool dm_password_ok(bacnet_runtime_t *rt, const uint8_t *pw, uint32_t pwlen)
{
    if (!rt || !rt->dm_password || rt->dm_password[0] == '\0' || !pw || rt->pw_wait_s) return false;
    size_t cl = strlen(rt->dm_password);
    uint8_t diff = pwlen != cl;
    for (uint32_t i = 0; i < pwlen && i < cl; i++) diff |= pw[i] ^ (uint8_t)rt->dm_password[i];
    if (diff) rt->pw_wait_s = 2;
    return !diff;
}

static int handle_dcc(const uint8_t *p, int rem, uint8_t invoke,
                      bacnet_runtime_t *rt, uint8_t *out)
{
    /* DeviceCommunicationControl: [0] time-duration (minutes, opt),
     * [1] enable-disable, [2] password (char string, opt). */
    uint32_t duration = 0; int32_t endis = -1;
    const uint8_t *pw = NULL; uint32_t pwlen = 0;
    while (rem > 0) {
        uint8_t tn; bool ctx; uint32_t lvt;
        int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
        if (c <= 0 || !ctx) break;
        if ((uint32_t)(rem - c) < lvt) break;           /* value runs past the buffer */
        if (tn == 0)       bacnet_decode_unsigned(p + c, rem - c, lvt, &duration);
        else if (tn == 1) { uint32_t e = 0; bacnet_decode_unsigned(p + c, rem - c, lvt, &e); endis = (int32_t)e; }
        else if (tn == 2 && lvt >= 1) { pw = p + c + 1; pwlen = lvt - 1; }  /* skip charset octet */
        p += c + lvt; rem -= c + lvt;                   /* in-bounds (guarded above) */
    }
    if (endis < 0 || endis > 2)
        return error_pdu(out, SVC_DCC, invoke, ECLASS_SERVICES, ECODE_OTHER);
    if (!dm_password_ok(rt, pw, pwlen))
        return error_pdu(out, SVC_DCC, invoke, ECLASS_SECURITY, ECODE_PASSWORD_FAILURE);
    rt->comms_state = (int)endis;
    rt->comms_timer_s = (duration < 60000 ? duration : 60000) * 60;   /* minutes; 0 = until enabled again */
    int n = 0; out[n++] = PDU_SIMPLE_ACK; out[n++] = invoke; out[n++] = SVC_DCC;
    return n;
}

static int handle_rd(const uint8_t *p, int rem, uint8_t invoke,
                     bacnet_runtime_t *rt, uint8_t *out)
{
    /* ReinitializeDevice: [0] reinitialized-state, [1] password (opt). */
    uint8_t tn; bool ctx; uint32_t lvt, state = 0xFFFF;
    const uint8_t *pw = NULL; uint32_t pwlen = 0;
    int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || !ctx || tn != 0 || (uint32_t)(rem - c) < lvt)
        return error_pdu(out, SVC_RD, invoke, ECLASS_DEVICE, ECODE_OPT_NOT_SUPPORTED);
    bacnet_decode_unsigned(p + c, rem - c, lvt, &state);
    p += c + lvt; rem -= c + lvt;                   /* in-bounds (guarded above) */
    /* optional [1] password char-string */
    c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c > 0 && ctx && tn == 1 && lvt >= 1 && (uint32_t)(rem - c) >= lvt) {
        pw = p + c + 1; pwlen = lvt - 1;            /* skip the character-set octet */
    }
    if (state != 0 && state != 1)                   /* only coldstart / warmstart */
        return error_pdu(out, SVC_RD, invoke, ECLASS_DEVICE, ECODE_OPT_NOT_SUPPORTED);
    if (!dm_password_ok(rt, pw, pwlen))
        return error_pdu(out, SVC_RD, invoke, ECLASS_SECURITY, ECODE_PASSWORD_FAILURE);
    rt->reinit_request = true;
    int n = 0; out[n++] = PDU_SIMPLE_ACK; out[n++] = invoke; out[n++] = SVC_RD;
    return n;
}

/* ---- SubscribeCOV (DS-COV-B, v1.7.2) ------------------------------------- */
/* Decode a SubscribeCOV (clause 13.14) and hand it to the transport's
 * subscription sink (rt->cov). The APDU layer validates the request shape and
 * that the monitored object exists; the sink owns the table, lifetimes and the
 * addressed notification path. Replies SimpleACK on success, else Error. */
static int handle_subscribe_cov(const uint8_t *p, int rem, uint8_t invoke,
                                const bacnet_object_io_t *io, bacnet_runtime_t *rt,
                                uint8_t *out)
{
    /* [0] subscriberProcessIdentifier (Unsigned), [1] monitoredObjectIdentifier
     * (ObjectId), [2] issueConfirmedNotifications (Boolean, opt),
     * [3] lifetime (Unsigned seconds, opt). Tags 2 AND 3 both absent => cancel. */
    bacnet_cov_sub_t s; memset(&s, 0, sizeof s);
    bool have_proc = false, have_obj = false, have_conf = false, have_life = false;
    while (rem > 0) {
        uint8_t tn; bool ctx; uint32_t lvt;
        int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
        if (c <= 0 || !ctx) break;
        if ((uint32_t)(rem - c) < lvt) break;           /* value runs past the buffer */
        if (tn == 0) {
            if (bacnet_decode_unsigned(p + c, rem - c, lvt, &s.process_id) >= 0) have_proc = true;
        } else if (tn == 1) {
            if (lvt == 4 && bacnet_decode_object_id(p + c, rem - c, &s.obj_type, &s.obj_inst) >= 0)
                have_obj = true;
        } else if (tn == 2) {                           /* context boolean: 1 value octet */
            uint32_t b = 0;
            if (bacnet_decode_unsigned(p + c, rem - c, lvt, &b) >= 0) { s.confirmed = (b != 0); have_conf = true; }
        } else if (tn == 3) {
            if (bacnet_decode_unsigned(p + c, rem - c, lvt, &s.lifetime_s) >= 0) have_life = true;
        }
        p += c + lvt; rem -= c + lvt;                   /* in-bounds (guarded above) */
    }
    if (!have_proc || !have_obj)                        /* mandatory fields missing */
        return error_pdu(out, SVC_SUBSCRIBE_COV, invoke, ECLASS_SERVICES, ECODE_OTHER);
    s.cancel = (!have_conf && !have_life);

    /* The monitored object must exist (the Device object has no Present_Value and
     * is not in the io store, so a Device subscription falls through to here). */
    const char *nm; bool w; uint16_t u, ns;
    if (!io->info(s.obj_type, s.obj_inst, &nm, &w, &u, &ns))
        return error_pdu(out, SVC_SUBSCRIBE_COV, invoke, ECLASS_OBJECT, ECODE_UNKNOWN_OBJECT);

    if (!rt || !rt->cov)                                /* COV not wired/available */
        return error_pdu(out, SVC_SUBSCRIBE_COV, invoke, ECLASS_SERVICES, ECODE_OTHER);
    if (rt->cov->subscribe(rt->cov_src_addr, rt->cov_src_port, &s) != 0)
        return error_pdu(out, SVC_SUBSCRIBE_COV, invoke, ECLASS_RESOURCES, ECODE_NO_SPACE_TO_ADD_LIST_ELEMENT);

    int n = 0; out[n++] = PDU_SIMPLE_ACK; out[n++] = invoke; out[n++] = SVC_SUBSCRIBE_COV;
    return n;
}

/* TimeSynchronization / UTCTimeSynchronization (unconfirmed, no reply): decode
 * the application-tagged Date + Time and hand them to the device clock. A short
 * or malformed payload (e.g. an empty TimeSync probe) is ignored. */
static void handle_time_sync(const uint8_t *p, int rem,
                             const bacnet_device_info_t *dev, bool utc)
{
    if (!dev->clock_set) return;
    uint8_t tn; bool ctx; uint32_t lvt;
    int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || ctx || tn != BACNET_TAG_DATE || lvt != 4) return;
    uint8_t yb, mo, d, dow;
    if (bacnet_decode_date(p + c, rem - c, &yb, &mo, &d, &dow) < 0) return;
    p += c + 4; rem -= c + 4;

    c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || ctx || tn != BACNET_TAG_TIME || lvt != 4) return;
    uint8_t hh, mm, ss, hs;
    if (bacnet_decode_time(p + c, rem - c, &hh, &mm, &ss, &hs) < 0) return;

    bacnet_date_t date = { .year = (uint16_t)(1900 + yb), .month = mo, .day = d, .weekday = dow };
    bacnet_time_t time = { .hour = hh, .minute = mm, .second = ss, .hundredths = hs };
    dev->clock_set(&date, &time, utc);
}

/* Compare an object name to a BACnet char-string body (chars, no encoding octet). */
static bool name_eq(const char *name, const uint8_t *chars, uint32_t len)
{
    if (!name) return false;
    if (strlen(name) != len) return false;
    return memcmp(name, chars, len) == 0;
}

static int handle_who_has(const uint8_t *p, int rem,
                          const bacnet_device_info_t *dev,
                          const bacnet_object_io_t *io, uint8_t *out, uint16_t out_cap)
{
    uint8_t tn; bool ctx; uint32_t lvt;
    uint32_t lo = 0, hi = 0; bool have_range = false;

    /* optional device-instance range [0]/[1] */
    int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c > 0 && ctx && tn == 0) {
        if (bacnet_decode_unsigned(p + c, rem - c, lvt, &lo) < 0) return 0;
        p += c + lvt; rem -= c + lvt;
        c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
        if (c > 0 && ctx && tn == 1) {
            if (bacnet_decode_unsigned(p + c, rem - c, lvt, &hi) < 0) return 0;
            p += c + lvt; rem -= c + lvt; have_range = true;
        }
    }
    if (have_range && (dev->device_instance < lo || dev->device_instance > hi)) return 0;

    /* object: [2] object-id OR [3] object-name */
    c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || !ctx) return 0;
    uint16_t ftype = 0; uint32_t finst = 0; const char *fname = NULL; bool found = false;

    if (tn == 2) {
        if (bacnet_decode_object_id(p + c, rem - c, &ftype, &finst) < 0) return 0;
        if (ftype == BACNET_OBJ_DEVICE && finst == dev->device_instance) {
            fname = dev->device_name; found = true;
        } else {
            const char *nm; bool w; uint16_t u, ns;
            if (io->info(ftype, finst, &nm, &w, &u, &ns)) { fname = nm; found = true; }
        }
    } else if (tn == 3) {
        const uint8_t *s = p + c; uint32_t slen = lvt;
        if (slen < 1 || (uint32_t)(rem - c) < slen) return 0;
        if (name_eq(dev->device_name, s + 1, slen - 1)) {
            ftype = BACNET_OBJ_DEVICE; finst = dev->device_instance; fname = dev->device_name; found = true;
        } else {
            uint32_t cnt = io->count();
            for (uint32_t k = 0; k < cnt && !found; ++k) {
                uint16_t t; uint32_t i2; const char *nm; bool w; uint16_t u, ns;
                if (io->at(k, &t, &i2) && io->info(t, i2, &nm, &w, &u, &ns) &&
                    name_eq(nm, s + 1, slen - 1)) {
                    ftype = t; finst = i2; fname = nm; found = true;
                }
            }
        }
    } else return 0;

    if (!found) return 0;

    /* I-Have: device-id, object-id, object-name (application-tagged). */
    int n = 0;
    out[n++] = PDU_UNCONFIRMED; out[n++] = SVC_I_HAVE;
    n += bacnet_encode_object_id(out + n, BACNET_OBJ_DEVICE, dev->device_instance);
    n += bacnet_encode_object_id(out + n, ftype, finst);
    n += bacnet_encode_character_string(out + n, (size_t)(out_cap - n), fname ? fname : "");
    return n;
}

/* ---- Phase 1 helpers (retained) ------------------------------------------ */
int bacnet_apdu_encode_iam(const bacnet_device_info_t *dev, uint8_t *out, uint16_t out_cap)
{
    if (!dev || !out || out_cap < 2) return -1;
    int n = 0;
    out[n++] = PDU_UNCONFIRMED; out[n++] = SVC_I_AM;
    n += bacnet_encode_object_id(out + n, BACNET_OBJ_DEVICE, dev->device_instance);
    n += bacnet_encode_unsigned(out + n, dev->max_apdu);
    n += bacnet_encode_enumerated(out + n, dev->segmentation);
    n += bacnet_encode_unsigned(out + n, dev->vendor_id);
    if (n > out_cap) return -1;
    return n;
}

/* true if this Who-Is (optional instance range) selects our device */
static bool whois_selects(const uint8_t *p, int rem, uint32_t inst)
{
    if (rem <= 0) return true;
    uint8_t tn; bool ctx; uint32_t lvt, lo = 0, hi = 0;
    int c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || !ctx || tn != 0) return true;
    if (bacnet_decode_unsigned(p + c, rem - c, lvt, &lo) < 0) return true;
    p += c + lvt; rem -= c + lvt;
    c = bacnet_decode_tag(p, rem, &tn, &ctx, &lvt);
    if (c <= 0 || !ctx || tn != 1) return true;
    if (bacnet_decode_unsigned(p + c, rem - c, lvt, &hi) < 0) return true;
    return inst >= lo && inst <= hi;
}

/* ---- COV notification encoder (DS-COV-B, v1.7.2) ------------------------- */
/* Encode an UnconfirmedCOVNotification (clause 13.7) for one monitored object.
 * Wire shape: [0] subscriberProcessIdentifier, [1] initiatingDeviceIdentifier,
 * [2] monitoredObjectIdentifier, [3] timeRemaining, [4] listOfValues -- the
 * standard COV pair Present_Value (encoded by object class) + Status_Flags. */
int bacnet_apdu_encode_unconf_cov(uint8_t *out, uint16_t out_cap,
                                  uint32_t process_id, uint32_t device_instance,
                                  uint16_t obj_type, uint32_t obj_inst,
                                  uint32_t time_remaining, float present_value,
                                  bool in_alarm, bool fault,
                                  bool overridden, bool out_of_service)
{
    /* The notification is bounded and tiny (<~48 bytes); one up-front guard. */
    if (!out || out_cap < 64) return 0;
    int n = 0;
    out[n++] = PDU_UNCONFIRMED;
    out[n++] = SVC_UNCONF_COV_NOTIF;
    n += bacnet_encode_context_unsigned(out + n, 0, process_id);
    n += put_context_object_id(out + n, 1, BACNET_OBJ_DEVICE, device_instance);
    n += put_context_object_id(out + n, 2, obj_type, obj_inst);
    n += bacnet_encode_context_unsigned(out + n, 3, time_remaining);
    n += bacnet_encode_opening_tag(out + n, 4);                 /* listOfValues */
        /* Present_Value */
        n += bacnet_encode_context_unsigned(out + n, 0, PROP_PRESENT_VALUE);
        n += bacnet_encode_opening_tag(out + n, 2);
        n += encode_pv(out + n, obj_type, present_value);
        n += bacnet_encode_closing_tag(out + n, 2);
        /* Status_Flags {in-alarm, fault, overridden, out-of-service} */
        n += bacnet_encode_context_unsigned(out + n, 0, PROP_STATUS_FLAGS);
        n += bacnet_encode_opening_tag(out + n, 2);
        n += bacnet_encode_status_flags(out + n, in_alarm, fault, overridden, out_of_service);
        n += bacnet_encode_closing_tag(out + n, 2);
    n += bacnet_encode_closing_tag(out + n, 4);
    return n;
}

int bacnet_apdu_discovery(const uint8_t *apdu, uint16_t len,
                          const bacnet_device_info_t *dev,
                          uint8_t *out, uint16_t out_cap)
{
    if (!apdu || !dev || len < 2) return 0;
    if ((apdu[0] >> 4) != BACNET_PDU_UNCONFIRMED_REQUEST) return 0;
    if (apdu[1] != SVC_WHO_IS) return 0;
    if (!whois_selects(apdu + 2, len - 2, dev->device_instance)) return 0;
    return bacnet_apdu_encode_iam(dev, out, out_cap);
}

/* ---- top-level dispatch -------------------------------------------------- */
int bacnet_apdu_process(const uint8_t *apdu, uint16_t len,
                        const bacnet_device_info_t *dev,
                        const bacnet_object_io_t *io,
                        bacnet_runtime_t *rt,
                        uint8_t *out, uint16_t out_cap)
{
    if (!apdu || !dev || !io || len < 2) return 0;
    uint8_t pdu = (uint8_t)(apdu[0] & 0xF0);
    int comms = rt ? rt->comms_state : BACNET_COMMS_ENABLED;

    if (pdu == PDU_UNCONFIRMED) {
        uint8_t svc = apdu[1];
        if (svc == SVC_WHO_IS) {
            if (comms != BACNET_COMMS_ENABLED) return 0;    /* I-Am is initiation */
            if (!whois_selects(apdu + 2, len - 2, dev->device_instance)) return 0;
            return bacnet_apdu_encode_iam(dev, out, out_cap);
        }
        if (svc == SVC_WHO_HAS) {
            if (comms != BACNET_COMMS_ENABLED) return 0;    /* I-Have is initiation */
            return handle_who_has(apdu + 2, len - 2, dev, io, out, out_cap);
        }
        /* TimeSync / UTCTimeSync: DM-TS-B / DM-UTC-B receiver — set the clock,
         * no reply. (Accepted regardless of comms state; it neither replies nor
         * initiates.) */
        if (svc == SVC_TIME_SYNC)     handle_time_sync(apdu + 2, len - 2, dev, false);
        else if (svc == SVC_UTC_TIME_SYNC) handle_time_sync(apdu + 2, len - 2, dev, true);
        return 0;
    }

    if (pdu == PDU_CONFIRMED) {
        if (len < 4) return 0;
        if (apdu[0] & 0x08)                            /* segmented request: unsupported */
            return abort_pdu(out, apdu[2], ABORT_SEGMENTATION_NOT_SUPPORTED);
        uint8_t invoke = apdu[2], svc = apdu[3];
        const uint8_t *p = apdu + 4; int rem = len - 4;
        /* communication disabled: answer only DCC / ReinitializeDevice */
        if (comms == BACNET_COMMS_DISABLED && svc != SVC_DCC && svc != SVC_RD)
            return 0;
        if (svc == SVC_SUBSCRIBE_COV)  return handle_subscribe_cov(p, rem, invoke, io, rt, out);
        if (svc == SVC_READ_PROPERTY)  return handle_read_property(p, rem, invoke, dev, io, out, out_cap);
        if (svc == SVC_READ_PROP_MULT) return handle_read_property_multiple(p, rem, invoke, dev, io, out, out_cap);
        if (svc == SVC_WRITE_PROPERTY) return handle_write_property(p, rem, invoke, io, out);
        if (svc == SVC_DCC)            return handle_dcc(p, rem, invoke, rt, out);
        if (svc == SVC_RD)             return handle_rd(p, rem, invoke, rt, out);
        int n = 0;
        out[n++] = PDU_REJECT; out[n++] = invoke; out[n++] = REJECT_UNRECOGNIZED_SERVICE;
        return n;
    }
    return 0;
}
