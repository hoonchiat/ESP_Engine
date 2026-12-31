# VAV Guide: variable air volume after Guideline 36

Three ready-made applications and three objects for variable air volume. They use ideas of ASHRAE Guideline 36: each zone
asks for what it needs, and the air handler gives no more than that.

**Read first:** we have read published ASHRAE addenda to Guideline 36, not the whole guideline, which ASHRAE sells. Some numbers are
commonly published starting values. [Section 7](#7-compared-with-guideline-36) lists what follows the guideline, what differs, and what an engineer must
check. **Nothing here has run on a real air handler yet.**

1. [The three applications](#1-the-three-applications)
2. [How requests work](#2-how-requests-work)
3. [Connect the boxes](#3-connect-the-boxes)
4. [Trim and respond](#4-trim-and-respond)
5. [Values to set on site](#5-values-to-set-on-site)
6. [When something is wrong](#6-when-something-is-wrong)
7. [Compared with Guideline 36](#7-compared-with-guideline-36)

---

## 1. The three applications

The AI starts from one of these. Each works in metric and imperial.

| Say for example | What you get | Objects |
| --- | --- | --- |
| `VAV box with hot water reheat, you choose the rest` | One box: airflow control, reheat, requests to the air handler | 42 of 128 |
| `Cooling-only VAV box with airflow sensor, you choose the rest` | The same without reheat | fewer |
| `Single zone AHU with variable speed fan, you choose the rest` | Supply temperature first, then fan speed, by one room | 85 of 128 |
| `AHU for four VAV boxes, you choose the rest` | Duct pressure and supply temperature by the requests of the boxes | 113 of 128 |

**VAV box.** The room temperature sets an airflow between the minimum and the cooling airflow, and the damper follows the airflow
sensor. For heating, the reheat valve comes first. More air comes only when the discharge air is warm. Reheat needs a measured
airflow.

**Single-zone air handler.** More cooling first lowers the supply air from the room setpoint to 13 °C (55 °F) at the lowest fan speed,
and then raises the fan speed. Heating works the same way, up to 32 °C (90 °F).

**Air handler for several zones.** The fan holds a duct pressure. That pressure and the supply temperature move by
[trim and respond](#4-trim-and-respond).

## 2. How requests work

Every box has a **`ZoneRequests`** object. It gives two numbers:

| Requests | `tempReq`: colder supply air | `pressReq`: more duct pressure |
| --- | --- | --- |
| 3 | Room 3 K (5 °F) too warm for 2 minutes, cooling loop above 95 % | Damper above 95 % and less than half the airflow for 1 minute |
| 2 | Room 2 K (3 °F) too warm for 2 minutes, cooling loop above 95 % | Damper above 95 % and less than 70 % of the airflow for 1 minute |
| 1 | Cooling loop above 95 %, until it is below 85 % | Damper above 95 %, until it is below 85 % |
| 0 | Otherwise, and when the zone is unoccupied | Otherwise |

`importance` multiplies both. Use 2 for a room that matters more, and 0 for one that must never change the air handler.

In the air handler, **`RequestTotal`** adds up four boxes. A box that cannot be reached counts as no request, and raises the alarm after
one minute.

## 3. Connect the boxes

Each box and the air handler is an ESP_Engine controller on the same network.

1. Make the application of each box and put it live. Give every controller its own BACnet instance number.
2. In the air handler, select `Box1Temp`. In its properties choose the **device** (box 1), the **object** `Requests` and the **slot** `tempReq`.
3. Select `Box1Press` and choose the same device and object, and the slot `pressReq`.
4. Repeat this for the other boxes. `online` of each object must be on.
5. **Remove the inputs of boxes that you do not have**, and their wires to `Requests`. Otherwise they count as lost and raise the
   alarm.

The AI cannot do steps 2 to 4, because it does not know your controllers.

**Limits:** a controller can read from at most 8 others, so 8 boxes for one air handler. For boxes 5 to 8 ask the AI to add them: it adds a
second `RequestTotal`. With more boxes, let the BMS add up the requests and write the totals to two BACnet Analog Values.

**Note:** when you replace the application of a box, its objects can get new numbers. Check the connections in the air handler afterwards.

## 4. Trim and respond

**`TrimRespond`** moves a setpoint in small steps:

1. While the fan is off, the setpoint is `start`.
2. After the fan has run for `delayMin`, a step follows every `stepMin`.
3. Each step adds `trim`, which saves energy.
4. With more requests than `ignore`, it also adds `respond` for each request above that, at most `respondMax`.
5. The setpoint stays between `min` and `max`.

| Setting | Duct pressure | Imperial | Supply air | Imperial |
| --- | --- | --- | --- | --- |
| `start` | 120 Pa | 0.5 in. w.c. | 18 °C | 65 °F |
| `min` to `max` | 25 to 250 Pa | 0.1 to 1 in. w.c. | 13 to 18 °C | 55 to 65 °F |
| `delayMin`, `stepMin` | 10 and 2 min | same | 10 and 2 min | same |
| `ignore` | 1 | 1 | 0 | 0 |
| `trim` | −12 Pa | −0.05 in. w.c. | +0.1 K | +0.2 °F |
| `respond` | +15 Pa | +0.06 in. w.c. | −0.2 K | −0.3 °F |
| `respondMax` | 32 Pa | 0.13 in. w.c. | −0.6 K | −1 °F |

**Worked example, duct pressure, `ignore` 1:** the setpoint is 100 Pa. With 1 request it falls to 88 Pa. With 3 requests the step is
−12 + 15 × 2 = +18, so it rises to 118 Pa. With 6 requests, 15 × 5 = 75 is limited to 32, so it rises by 20 to 120 Pa.

**Why `ignore` is low here:** with four boxes, one box is a quarter of the building. In our simulation, ignoring two requests left one
room at 27 °C with a cooling setpoint of 24.5 °C. With many boxes use 2 or more, so that one faulty box does not rule the whole system.

Outdoor temperature also counts: at 21 °C (70 °F) outdoors and above, the supply air is always the coldest, 13 °C (55 °F). At 16 °C
(60 °F) and below, the requests decide alone.

## 5. Values to set on site

| Value | Where | Who |
| --- | --- | --- |
| Minimum airflow of a box | `MinFlow`, a BACnet value | Engineer |
| Cooling and heating airflow of a box | `a` and `b` of `FlowSP` | Engineer |
| Lowest airflow for reheat | `AirFlowing` | Engineer, heater maker |
| Highest duct pressure setpoint | `max` of `PressReset` | Balancing contractor |
| Coldest and warmest supply air | `min` and `max` of `TempReset`, `a` of `OutdoorReset` | Engineer |
| Outdoor airflow | `Ventilation`, see the [Ventilation Guide](VENTILATION_GUIDE.md) | Engineer and balancing contractor |
| Outdoor damper at lowest and highest fan speed (single zone) | `MinPosLowSpeed`, `MinPosHighSpeed` | Balancing contractor |
| Lowest fan speed | `a` of `FanSpeed`, and in the fan drive | Engineer |
| PID settings | Every `PID` object | Commissioning |

**The high duct pressure switch must also stop the fan in hardware.** `DuctOK` also stops the fans in the program and keeps
them off until `AlarmReset`, but a program is no replacement for a hard-wired switch.

## 6. When something is wrong

| What happens | What the program does |
| --- | --- |
| A box is lost | Counts as no request, alarm after 1 minute |
| Duct pressure sensor fails | Fan at a fixed 40 %, alarm |
| Airflow sensor of a box fails | Damper follows the room directly, reheat off, alarm |
| Discharge sensor of a box fails | Reheat off, alarm |
| Room sensor of a box fails | Minimum airflow, reheat off, no requests, alarm |
| Outdoor airflow sensor fails | Fixed minimum damper position, alarm |
| One room keeps the supply air cold | Look at that box first. If the room cannot get cooler, set its `importance` to 0 |

Reheat at night works only when the air handler runs. Let the BMS write *warm-up* to the air handler and the boxes.

## 7. Compared with Guideline 36

*Confirmed* means that we read it in a published ASHRAE addendum. *To check* means that it comes from general
knowledge.

| Topic | Here | Source |
| --- | --- | --- |
| Trim and respond: start, delay, step, ignored requests, limit per step | Same method | Confirmed [1] |
| Values of trim and respond, supply air | As in section 4, but the addendum ignores 2 requests | Confirmed [1] |
| Values of trim and respond, duct pressure | As in section 4. The example in the addendum uses 10, 15 and 37 Pa. | To check |
| Requests for colder supply air | 3, 2, 1 as in section 2 | Confirmed [2] |
| Requests for duct pressure | 3, 2, 1 as in section 2 | Confirmed [2] |
| Ignored requests | 1 for pressure and 0 for temperature | Chosen for a few boxes. The guideline has them set for each application [1] |
| Supply temperature by outdoor temperature, 16 to 21 °C | Same idea | To check |
| Reheat first, then more air | Same idea, at half of the heating loop | To check |
| Highest discharge temperature: heating setpoint + 11 K (20 °F) | Same idea | To check |

**Known differences:**

- Requests are not held back after a setpoint change. After the change to occupied, warm rooms ask at once; the 10-minute delay covers only the start
  of the fan.
- No requests for the heating plant or the chilled water plant.
- No zone groups: each box has its own mode, and the air handler does not start by itself when a room gets too cold at night.
- The minimum airflow of a box is a fixed value. It does not change with CO2, people or windows.
- The return fan follows the speed of the supply fan. It does not control the building pressure.
- The single-zone air handler has one supply temperature setpoint for heating, economizer and cooling, with 1 K between heating and cooling.
- Fault detection for the air handler only, see the [Fault Guide](FAULT_GUIDE.md). None for the boxes.
- No fan-powered, dual-duct or parallel boxes.

**This does not make a building comply with an ASHRAE standard.** Only the responsible engineer can confirm that.

### Sources

1. ASHRAE, [addendum s to Guideline 36-2021](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20addenda/g36_2021_s_20240229.pdf) and [addendum b to Guideline 36-2018](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20addenda/g36_2018_b_20190827.pdf): trim and respond.
2. ASHRAE, [addendum h to Guideline 36-2021](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20addenda/g36_2021_h_20240229.pdf): requests for supply air temperature and duct pressure.

---

*Companion docs: [AI User Guide](AI_GUIDE.md) · [Ventilation Guide](VENTILATION_GUIDE.md) · [Supervisor Guide](SUPERVISOR_GUIDE.md) · [Fault Guide](FAULT_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [ASHRAE plan](ASHRAE_PLAN.md) · [User Guide](USER_GUIDE.md)*
