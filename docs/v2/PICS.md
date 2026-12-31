# BACnet Protocol Implementation Conformance Statement (PICS)

**Date:** 2026-12-31
**Vendor Name:** DIY Open BAS
**Vendor Identifier:** 0 (unassigned placeholder — set per device via the `BACnetServer` object)
**Product Name:** ESP_Engine
**Product Model Number:** ESP32-S3
**Application Software Version:** 2.5.0
**Firmware Revision:** 2.5.0 (built on ESP-IDF v5.4.4)
**BACnet Protocol Revision:** 23

> Format follows ASHRAE Standard 135 Annex A. The identity fields the Device
> object reports (Device instance, Vendor_Identifier, Object_Name) are set at run
> time by the **`BACnetServer`** wiresheet object. This statement describes the
> protocol conformance of the firmware; it is **not** a BTL certification.
> Vendor_Identifier 0 is an unassigned placeholder — a real ASHRAE-assigned
> Vendor ID is required before certification or deployment.

## 1. Product Description

ESP_Engine is a Niagara-style control engine with a BACnet/IP server, for the
ESP32-S3. The BACnet stack is implemented from scratch
(Apache-2.0, no third-party/GPL stack): Wi-Fi station → UDP :47808 → BVLC
(Annex J) → NPDU → APDU. It exposes a fixed object model — **16 each of Analog
Input and Binary Input, 8 each of Analog Output, Analog Value, Binary Output,
Binary Value and Multi-state Value, plus the Device object** — readable/writable from standard BACnet client
tools (e.g. YABE, VTS). The points are bridged to the control engine: an
`AnalogInput` or `UniversalInput` object publishes to an AI, a `BinaryInput` or
`UniversalContact` to a BI, a `BinaryOutput` or `BoardBinaryOutput` to a BO, an
`AnalogOutput` or `BoardAnalogOutput` to an AO; the `BACnetAV`/`BACnetBV` objects drive AV/BV, and a `Supervisor` object reads an MSV or a BV. The **Analog/Binary Output and
Analog/Binary/Multi-state Value objects are all commandable** — each has a 16-level
Priority_Array and a Relinquish_Default. The engine commands priorities 1, 5 and
16 (the `in1`/`in5`/`in16` inputs of the corresponding wiresheet object) and a
BACnet client may command the other levels; Present_Value is the arbitrated
effective value.

## 2. BACnet Standardized Device Profile (Annex L)

- [ ] BACnet Operator Workstation (B-OWS)
- [ ] BACnet Building Controller (B-BC)
- [ ] BACnet Advanced Application Controller (B-AAC)
- [x] **BACnet Application Specific Controller (B-ASC)**
- [ ] BACnet Smart Sensor (B-SS)
- [ ] BACnet Smart Actuator (B-SA)

## 3. BACnet Interoperability Building Blocks Supported (Annex K)

| BIBB | Name | Role |
|------|------|------|
| DS-RP-B   | Data Sharing — ReadProperty             | B (executes) |
| DS-RPM-B  | Data Sharing — ReadPropertyMultiple     | B (executes) |
| DS-WP-B   | Data Sharing — WriteProperty            | B (executes) |
| DS-COV-B  | Data Sharing — Change of Value (SubscribeCOV execute, COVNotification initiate) | B |
| DM-DDB-B  | Device Management — Dynamic Device Binding (Who-Is / I-Am) | B |
| DM-DOB-B  | Device Management — Dynamic Object Binding (Who-Has / I-Have) | B |
| DM-DCC-B  | Device Management — DeviceCommunicationControl | B (executes, once a password is set) |
| DM-RD-B   | Device Management — ReinitializeDevice  | B (executes, once a password is set) |
| DM-TS-B   | Device Management — TimeSynchronization | B (receives; no effect, there is no clock) |
| DM-UTC-B  | Device Management — UTCTimeSynchronization | B (receives; no effect, there is no clock) |

### Application Services detail

| Service | Initiate (A) | Execute (B) |
|---------|:---:|:---:|
| ReadProperty                 |   | ✔ |
| ReadPropertyMultiple (incl. the `all` property reference) |   | ✔ |
| WriteProperty (commandable outputs via 16-level priority array) |   | ✔ |
| SubscribeCOV (change-of-value subscription) |   | ✔ |
| UnconfirmedCOVNotification (initial + on significant change) | ✔ |   |
| DeviceCommunicationControl (with timed re-enable; needs a password) |   | ✔ |
| ReinitializeDevice (cold/warm restart; needs a password) |   | ✔ |
| Who-Is / I-Am                | ✔ (I-Am) | ✔ (Who-Is) |
| Who-Has / I-Have             | ✔ (I-Have) | ✔ (Who-Has) |
| TimeSynchronization          |   | ✔ |
| UTCTimeSynchronization       |   | ✔ |

I-Am is transmitted unsolicited at power-up and in response to a matching
Who-Is. The advertised `Protocol_Services_Supported` bit string sets:
subscribeCOV(5), readProperty(12), readPropertyMultiple(14), writeProperty(15),
deviceCommunicationControl(17), reinitializeDevice(20), i-Am(26), i-Have(27),
unconfirmedCOVNotification(28), timeSynchronization(32), who-Has(33), who-Is(34),
utcTimeSynchronization(36).

### Change-of-Value (DS-COV-B)

A client may `SubscribeCOV` to any Analog/Binary Input, Output or Value object and any Multi-state Value. The
device replies SimpleACK and sends an **UnconfirmedCOVNotification** immediately
(current `Present_Value` + `Status_Flags`), then on every **significant change** —
analog: `|new − last| ≥ COV_Increment`; binary and multi-state: any `Present_Value` change; plus any
`Status_Flags` change — with `timeRemaining` counting down. The subscription
`lifetime` is honoured and **capped at 24 h** (a 0/absent lifetime defaults to 1 h);
a SubscribeCOV with neither the confirmed nor the lifetime field **cancels** it. Up
to **16** concurrent subscriptions. A client requesting *confirmed* notifications is
sent *unconfirmed* ones (ConfirmedCOVNotification is not initiated).

## 4. Segmentation Capability

Segmentation is **not supported** (`Segmentation_Supported` = NO-SEGMENTATION).

- Able to transmit segmented messages: **No**
- Able to receive segmented messages: **No**
- Maximum APDU length accepted: **1476 octets**

## 5. Standard Object Types Supported

All objects are statically instantiated at start-up. None is dynamically
creatable or deletable via BACnet. The `Protocol_Object_Types_Supported` bit
string sets: Analog-Input(0), Analog-Output(1), Analog-Value(2),
Binary-Input(3), Binary-Output(4), Binary-Value(5), Device(8), Multi-state-Value(19).

| Object Type | Count | Instances | Dynamically Creatable/Deletable | Writable properties |
|-------------|:-----:|:---------:|:-------------------------------:|---------------------|
| Device            | 1 | per `BACnetServer` | No | (none) |
| Analog Input      | 16 | 0–15 | No | Present_Value¹, Out_Of_Service, COV_Increment |
| Analog Output     | 8 | 0–7 | No | Present_Value² (commandable), Out_Of_Service, COV_Increment |
| Analog Value      | 8 | 0–7 | No | Present_Value² (commandable), Out_Of_Service, COV_Increment |
| Binary Input      | 16 | 0–15 | No | Present_Value¹, Out_Of_Service |
| Binary Output     | 8 | 0–7 | No | Present_Value² (commandable), Out_Of_Service |
| Binary Value      | 8 | 0–7 | No | Present_Value² (commandable), Out_Of_Service |
| Multi-state Value | 8 | 0–7 | No | Present_Value² (commandable, 1–4), Out_Of_Service |

The table is for the standard ESP32-S3 firmware and the Windows program. Built with
`-DAI_WIRESHEET=OFF`, they have 8 Analog Inputs (0–7), 8 Binary Inputs (0–7) and 2 Analog Outputs
(0–1); the other counts are the same.

¹ Input Present_Value is writable only while `Out_Of_Service` is TRUE.
² Commandable Present_Value (Analog/Binary **Output** and Analog/Binary/Multi-state
**Value**): writes go to a 16-level priority array (a write of NULL
relinquishes); the effective value is the highest non-NULL priority, else
`Relinquish_Default`. `Priority_Array` / `Relinquish_Default` are readable. The
control engine commands priorities 1, 5 and 16; a client may command the rest. See the
**[BACnet Priority Guide](PRIORITY_GUIDE.md)** for the arbitration model and examples.

Present_Value datatype by class: REAL (analog), ENUMERATED/BinaryPV (binary,
0/1), Unsigned (multi-state, 1–4). A Multi-state Value also reports `Number_Of_States` (4) and `State_Text`
(Occupied, Unoccupied, Warm-up, Cool-down). All objects report `Object_Name`, `Object_Type`, `Present_Value`,
`Status_Flags`, `Event_State`, `Out_Of_Service`, `Property_List`, and
type-appropriate `Units` / `Polarity`. Each analog object's `Units` (property 117) is
**operator-configurable per point** in the engine UI (common HVAC/chiller/BMS units,
metric + imperial); it remains **readable, not writable** over BACnet. A temperature on a
`UniversalInput` is reported in the unit chosen, °C or °F. The Device object additionally implements
`Active_COV_Subscriptions` (the list of current SubscribeCOV subscriptions),
`Device_Address_Binding` (empty list) and, for DM-TS-B/DM-UTC-B, `Local_Date`,
`Local_Time`, `UTC_Offset`(0), `Daylight_Savings_Status`(FALSE). The unit has no clock yet: it accepts the
time services without an effect, and `Local_Date` and `Local_Time` read as unspecified.

## 6. Data Link Layer Options

- [x] **BACnet/IP (Annex J)** — UDP, default port 0xBAC0 (47808), set per device
      via `BACnetServer.port`
- [ ] BACnet/IPv6, MS/TP, ARCNET, Ethernet, Point-To-Point, LonTalk, ZigBee, SC

Not a BBMD; no Foreign Device registration. BVLC functions other than
Original-Unicast, Original-Broadcast and Forwarded-NPDU are ignored. Operation
is within a single IP subnet.

## 7. Device Address Binding

Static binding is not required. The device answers Who-Is with I-Am and Who-Has
with I-Have so clients can bind dynamically. It initiates no bindings itself.

## 8. Networking Options

- [ ] Router — not supported
- [ ] Annex H tunneling / BBMD — not supported
- [ ] Foreign Device registration — not supported
- [ ] Network Layer messages — not originated (received NPDU network messages ignored)

## 9. Character Sets Supported

- [x] **ANSI X3.4 / UTF-8** (encoding 0)
- [ ] IBM/Microsoft DBCS, JIS X 0208, ISO 8859-1, UCS-2, UCS-4

CharacterString values use encoding 0 and contain ASCII only (e.g. `AI-0`).

## 10. Gateway / Control-Engine Binding

Not a gateway. All objects are native BACnet objects backed by an in-RAM store.
Points are bound to the control engine (see the wiresheet):

- **Analog Input n** ← `AnalogInput` object with `aiInst = n` (raw ADC value), or
  `UniversalInput` (scaled value).
- **Binary Input n** ← `BinaryInput` object with `biInst = n` (pin state), or
  `UniversalContact` (contact state).
- **Binary Output n** ← `BinaryOutput` object with `boInst = n`: the object
  commands the point's priorities 1/5/16 from `in1`/`in5`/`in16` and drives the
  GPIO from the effective value. `BoardBinaryOutput` does the same without a GPIO.
- **Analog Output n** ← `AnalogOutput` object with `aoInst = n`, or
  `BoardAnalogOutput` (0–100 %), commanded the same way.
- **Analog/Binary Value n** ↔ `BACnetAV`/`BACnetBV` object with `inst = n`: the
  object commands priorities 1/5/16 (`in1`/`in5`/`in16`); a BACnet client may
  command other priorities. The arbitrated effective value and the active
  priority appear on the object's `out` and `prio` slots.
- **Multi-state Value n** → `Supervisor` object with `inst = n` (Binary Value n with `binary`): the object reads the
  mode a BACnet client writes, and sets only the Relinquish_Default. It commands no priority.
