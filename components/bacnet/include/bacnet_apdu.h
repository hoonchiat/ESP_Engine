/*
 * bacnet_apdu — BACnet application layer (ASHRAE 135, Protocol_Revision 23).
 *
 * Pure C, host-testable, transport-agnostic: it is handed the APDU bytes (the
 * BVLC + NPDU layers are peeled off by the caller) and writes a response APDU.
 *
 * PHASE 1: device discovery (Who-Is -> I-Am).
 * PHASE 2 (this file): the data-sharing object server — ReadProperty,
 *   ReadPropertyMultiple and WriteProperty across the 37-object model, with
 *   typed Present_Value (REAL / ENUMERATED / Unsigned by class) and commandable
 *   outputs (16-level Priority_Array + Relinquish_Default). Object access is
 *   injected through bacnet_object_io_t so the layer stays decoupled from the
 *   point store. DeviceCommunicationControl / ReinitializeDevice are Phase 3.
 */
#ifndef BACNET_APDU_H
#define BACNET_APDU_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* PDU types (clause 20.1.2.2), high nibble of octet 0. */
enum {
    BACNET_PDU_CONFIRMED_REQUEST   = 0,
    BACNET_PDU_UNCONFIRMED_REQUEST = 1,
    BACNET_PDU_SIMPLE_ACK          = 2,
    BACNET_PDU_COMPLEX_ACK         = 3,
    BACNET_PDU_SEGMENT_ACK         = 4,
    BACNET_PDU_ERROR               = 5,
    BACNET_PDU_REJECT              = 6,
    BACNET_PDU_ABORT               = 7,
};

/* Unconfirmed service choices (clause 21). */
enum {
    BACNET_UNCONF_I_AM    = 0,
    BACNET_UNCONF_I_HAVE  = 1,
    BACNET_UNCONF_WHO_HAS = 7,
    BACNET_UNCONF_WHO_IS  = 8,
};

/* Confirmed service choices handled in Phases 2-3. */
enum {
    BACNET_CONF_READ_PROPERTY          = 12,
    BACNET_CONF_READ_PROPERTY_MULTIPLE = 14,
    BACNET_CONF_WRITE_PROPERTY         = 15,
    BACNET_CONF_DEVICE_COMM_CONTROL    = 17,
    BACNET_CONF_REINITIALIZE_DEVICE    = 20,
};

/* Unconfirmed services also handled in Phase 3. */
enum {
    BACNET_UNCONF_TIME_SYNC     = 6,
    BACNET_UNCONF_UTC_TIME_SYNC = 9,
};

/* Segmentation-supported enumeration. */
enum {
    BACNET_SEGMENTATION_BOTH     = 0,
    BACNET_SEGMENTATION_TRANSMIT = 1,
    BACNET_SEGMENTATION_RECEIVE  = 2,
    BACNET_SEGMENTATION_NONE     = 3,
};

/* Object types in this device's model (clause 21). */
enum {
    BACNET_OBJ_ANALOG_INPUT     = 0,
    BACNET_OBJ_ANALOG_OUTPUT    = 1,
    BACNET_OBJ_ANALOG_VALUE     = 2,
    BACNET_OBJ_BINARY_INPUT     = 3,
    BACNET_OBJ_BINARY_OUTPUT    = 4,
    BACNET_OBJ_BINARY_VALUE     = 5,
    BACNET_OBJ_DEVICE           = 8,
    BACNET_OBJ_MULTISTATE_INPUT = 13,
    BACNET_OBJ_MULTISTATE_OUTPUT= 14,
    BACNET_OBJ_MULTISTATE_VALUE = 19,
};

/* Wall-clock date/time for TimeSync and the Device Local_Date/Local_Time
 * properties. `year` is the full year (e.g. 2026); `weekday` is 1=Mon..7=Sun
 * (0xFF = unspecified), matching BACnet Date. */
typedef struct { uint16_t year; uint8_t month, day, weekday; } bacnet_date_t;
typedef struct { uint8_t hour, minute, second, hundredths; } bacnet_time_t;

/* Device identity. */
typedef struct {
    uint32_t    device_instance;   /* 0 .. 4194302 */
    const char *device_name;
    uint16_t    vendor_id;
    uint16_t    max_apdu;          /* Max_APDU_Length_Accepted, e.g. 1476 */
    uint8_t     segmentation;      /* BACNET_SEGMENTATION_* (NONE for this device) */
    /* Optional clock hooks (DM-TS-B / DM-UTC-B). Leave NULL on a device with no
     * real-time clock; Local_Date/Local_Time then read as unspecified (0xFF) and
     * TimeSync is accepted but has no effect. `clock_set` applies a received
     * TimeSynchronization (utc=false) or UTCTimeSynchronization (utc=true);
     * `clock_get` fills the current local date/time, returning false if unset. */
    void (*clock_set)(const bacnet_date_t *date, const bacnet_time_t *time, bool utc);
    bool (*clock_get)(bacnet_date_t *date, bacnet_time_t *time);
} bacnet_device_info_t;

/* DeviceCommunicationControl state, carried across requests (owned by caller).
 * comms_state: 0 enabled, 1 disabled, 2 disable-initiation. comms_timer_s counts
 * down a timed disable (0 = indefinite). reinit_request is set when an accepted
 * ReinitializeDevice asks for a (cold/warm) restart. */
enum {
    BACNET_COMMS_ENABLED            = 0,
    BACNET_COMMS_DISABLED           = 1,
    BACNET_COMMS_DISABLE_INITIATION = 2,
};
typedef struct {
    int         comms_state;
    uint32_t    comms_timer_s;
    bool        reinit_request;
    const char *dm_password;   /* device-mgmt password (DCC/RD); NULL/"" = none set */
} bacnet_runtime_t;

/*
 * Object-access seam, implemented by the point store (bacnet_objects).
 * Present_Value is carried as a float in all three classes: REAL directly,
 * binary as 0/1, multistate as its ordinal 1..N. The commandable hooks
 * (get_priority / get_relinquish_default / set_priority) are used only for
 * output objects; they may be left NULL on a store with no commandable objects.
 */
typedef struct {
    uint32_t (*count)(void);                                   /* # application objects */
    bool (*at)(uint32_t index, uint16_t *type, uint32_t *instance);
    /* metadata; units = 95 (no-units) and num_states = 0 when not applicable;
     * *writable reflects whether Present_Value may be written at all. */
    bool (*info)(uint16_t type, uint32_t instance, const char **name,
                 bool *writable, uint16_t *units, uint16_t *num_states);
    /* effective present value; *valid drives the Status_Flags fault bit. */
    float (*get)(uint16_t type, uint32_t instance, bool *valid);
    /* plain Present_Value write (value objects): 0 ok, 1 range, 2 denied. */
    int   (*set)(uint16_t type, uint32_t instance, float value);
    /* Out_Of_Service read/write. set_oos returns 0 ok / 2 denied. */
    bool  (*get_oos)(uint16_t type, uint32_t instance);
    int   (*set_oos)(uint16_t type, uint32_t instance, bool oos);
    /* commandable output hooks (NULL if the store has no commandable objects) */
    bool  (*get_priority)(uint16_t type, uint32_t instance, uint8_t slot /*1..16*/, float *val); /* false = NULL slot */
    bool  (*get_relinquish_default)(uint16_t type, uint32_t instance, float *val);
    int   (*set_priority)(uint16_t type, uint32_t instance, float val, uint8_t prio /*1..16*/, bool relinquish);
} bacnet_object_io_t;

/* ---- Phase 1 discovery (retained) ---------------------------------------- */
int bacnet_apdu_discovery(const uint8_t *apdu, uint16_t len,
                          const bacnet_device_info_t *dev,
                          uint8_t *out, uint16_t out_cap);
int bacnet_apdu_encode_iam(const bacnet_device_info_t *dev,
                           uint8_t *out, uint16_t out_cap);

/* ---- Phase 2-3 server ----------------------------------------------------- */
/* Process one received APDU. Writes a response APDU to `out` and returns its
 * length, or 0 when no response is warranted. The response to a Who-Is / Who-Has
 * is an unconfirmed I-Am / I-Have (the caller broadcasts it); confirmed requests
 * yield a Complex-ACK / Simple-ACK / Error / Reject (unicast to the sender).
 *
 * `rt` (may be NULL) carries DeviceCommunicationControl state across calls and
 * flags a ReinitializeDevice restart; when comms are disabled only DCC/RD are
 * answered and all initiation (I-Am/I-Have) is suppressed. TimeSync/UTCTimeSync
 * are accepted (no reply). Phase 3 services: DCC, ReinitializeDevice, Who-Has.
 */
int bacnet_apdu_process(const uint8_t *apdu, uint16_t len,
                        const bacnet_device_info_t *dev,
                        const bacnet_object_io_t *io,
                        bacnet_runtime_t *rt,
                        uint8_t *out, uint16_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* BACNET_APDU_H */
