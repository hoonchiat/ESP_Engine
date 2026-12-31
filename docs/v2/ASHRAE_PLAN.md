# Plan: bringing ESP_Engine closer to the ASHRAE standards

**Status:** 2026-12-31. Phase 1 is in 2.5.0. Phases 2 to 5 are built and not yet released. Phase 6 is a proposal.

**Goal:** the AI's recipes follow the control requirements of ASHRAE 90.1 and 62.1 and the ideas of Guideline 36
by default, and the page says clearly what is met and what is not.

**Decided:** the controller has no clock. A BMS supervisor keeps the time and the schedules and writes them to a BACnet
object. BACnet certification comes later.

**Not the goal:** a claim of compliance. That covers the whole building design, and only the responsible engineer and
the local authority can confirm it. The product will say "follows the control items below", never "ASHRAE compliant".

## Where we are

| Item | Today | Gap |
| --- | --- | --- |
| Heating and cooling apart (90.1) | 3 K in the fan coil and rooftop recipes, `Deadband` | Met; 90.1 asks for 5 °F, about 3 K [1] |
| Off when unoccupied (90.1) | By the schedule of the supervisor, with setback. A lost supervisor raises an alarm. | Schedule, holidays and optimum start must be set up in the supervisor |
| Economizer (90.1) | Rooftop: off above 18 °C outdoors, `EconLimit`. AHU: only when outdoor air is 2 K cooler than return air, or by enthalpy on request. | The engineer must set the limit for the climate zone |
| Supply temperature reset (90.1) | AHU: 13 to 18 °C by return air. AHU for VAV boxes: by the requests of the zones. | Starting values must be checked |
| Fresh air (62.1) | The airflow is calculated, and the damper follows a measured position, CO2 or an airflow sensor. The page warns until that is entered. | The engineer enters the rates; units with several zones need a calculated airflow |
| CO2 ventilation (62.1) | Between the airflow for the area and the full airflow | Limits are typed in, not derived |
| Sequences (Guideline 36) | Zone requests, trim and respond, single-zone variable volume, see the [VAV Guide](VAV_GUIDE.md) | Compared with some published addenda, not with the whole guideline |
| Fault detection (Guideline 36) | Air handlers: valves, damper, sensors, see the [Fault Guide](FAULT_GUIDE.md) | None for rooftop units, fan coils and VAV boxes |
| BACnet (135) | BACnet/IP, profile B-ASC, see [PICS](PICS.md) | Not BTL tested; vendor ID 0 is a placeholder |

## Phases

Each phase can be released by itself. The order puts the largest gain for the least work first.

### Phase 1: better defaults in the recipes (built)

The recipes need no new firmware; °F readings and the Psychrometric object do.

- 3 K between heating and cooling in the fan coil and rooftop recipes, and in the AI's rules for new applications.
- Occupancy is a BACnet value that the supervisor writes. A contact is still possible.
- The AI adds the `BACnetServer` object, without which the BMS cannot reach the controller, and warns when it is missing.
- Deadband, economizer limit and minimum outdoor air are BACnet values.
- Every new application is metric or imperial, as the user chooses: 3 K or 5 °F between heating and cooling.
- The `Psychrometric` object makes an economizer by enthalpy possible, on request. The recipes compare temperatures.
- The AI says which values the engineer must set, and never says that a program complies with ASHRAE.
- Tests: heating and cooling never run together between their setpoints, also when the BMS asks for a smaller deadband;
  the BMS can change the limits; the unit runs before the schedule has been written.

**Result:** 29 of 30 test requests right with DeepSeek V4.1 Flash, metric and imperial. The miss was a plan that did not ask
about the fan speed; three repeats were right. The enthalpy economizer, added later, was right 3 times out of 3.

### Phase 2: supervisor link (built)

Firmware and AI. The schedule itself stays in the supervisor.

- **Supervisor** object, one for all of this. It raises an alarm when nothing was written for a set time, and the
  program then uses a mode that the user chose.
- Occupied modes from the supervisor in one Multi-state Value: occupied, unoccupied, warm-up and cool-down. Outdoor air
  stays closed during warm-up. A Binary Value is possible for on/off schedules.
- After-hours button: a local contact that asks for two more hours. It needs no time of day.
- The [Supervisor Guide](SUPERVISOR_GUIDE.md) for setting up the Schedule object of the supervisor.

**Result:** a lost supervisor, a controller restart and a changed schedule give the right result in the tests of all
three recipes, and in the Windows program with real BACnet writes. DeepSeek V4.1 Flash got all 32 test requests right,
in one run. **Still open:** the same test on an ESP32-S3, and with a
real supervisor.

### Phase 3: ventilation by 62.1 (built)

- **Ventilation** object: floor area, people, the two rates of the space type and the zone effectiveness go in; the
  required outdoor airflow comes out: `(Rp × people + Ra × area) / Ez` [2].
- The minimum damper follows an airflow sensor, or a position measured by the balancing contractor. The page shows a
  warning until someone has entered that value.
- CO2 ventilation works between the airflow for the area alone and the full design airflow.
- The rates are typed in from the standard. We do not copy its table, because it is copyrighted.

**Result:** the sensor-failure tests pass. **Still open:** an engineer must check the
[worked examples](VENTILATION_GUIDE.md#6-worked-examples-to-check). It does one zone; for a unit with several zones the engineer enters
the airflow.

### Phase 4: sequences after Guideline 36 (built)

- Three recipes: cooling-only and reheat VAV box, single-zone variable-volume AHU, and multiple-zone AHU.
- **TrimRespond** object: lowers a setpoint step by step while few zones ask for more, and raises it when they do [3].
  It serves supply temperature and duct pressure.
- VAV boxes on other ESP_Engine units send their requests over the network with the remote objects. A lost box counts
  as no request and raises an alarm.
- The air handler for four boxes uses 113 of 128 objects. At most 8 boxes can be read.

**Result:** an air handler with four boxes runs in simulation: five controllers with the firmware's own code, and a simple
model of rooms, duct and coils. Quiet rooms bring the duct pressure down, hot rooms bring colder air, and a lost box raises the alarm.
The known differences are written down in the [VAV Guide](VAV_GUIDE.md#7-compared-with-guideline-36). **Still open:** someone who has the
guideline must do the line-by-line comparison and check the values, and nothing has run on real controllers.

### Phase 5: fault detection and an ASHRAE check (built)

- **AirFaults** object: alarms for a valve that leaks or does not open, heating and cooling at the same time, a supply temperature that
  does not follow, and an economizer that does not work.
- An **ASHRAE** button lists each item as met, not met, or for the engineer to decide. It works without the AI.

**Result:** in simulation each of eight faults raises the alarm in all three air handler applications, and a healthy unit gives no alarm in a
week. A leaking valve is sometimes reported as the other valve. **Still open:** a trial on a real air handler. The rules and the known differences are
in the [Fault Guide](FAULT_GUIDE.md).

### Phase 6: BACnet certification, later

Until then the BACnet code keeps to ASHRAE 135, so that no redesign is needed.

- Get a vendor ID from ASHRAE.
- BTL certification needs a test by a recognized independent laboratory and covers all BACnet functions of the product
  [4]. Ask for a price before any work.

## What stays with people

- **Engineer:** the edition that applies, climate zone, airflows, exceptions, and the final review.
- **Balancing contractor:** measured airflow at the minimum damper position.
- **Electrician:** smoke, freeze, gas and high-limit safeties wired in hardware.

## Decisions needed

| Question | Recommendation |
| --- | --- |
| Which editions? | The ones in your local code. If there are none, the newest. |
| Which phase next? | None until an engineer has checked phases 3 to 5 and they have run on a real unit. Phase 6 needs a decision about money. |
| What should a unit do without its supervisor? | Run as occupied, with an alarm. This is the default; `fallback` changes it. |
| Who reviews the numbers? | Name an engineer. Phases 3 to 5 are waiting for a check. |

## What must be checked in the published standards

We have read some published addenda, but not the standards themselves; they are sold by ASHRAE. Someone must check these
in the edition that applies before they become defaults:

- 90.1: deadband and its exceptions, setback temperatures, when optimum start is required, economizer limits by climate
  zone, supply temperature and duct pressure reset, and when CO2 ventilation is required.
- 62.1: rates, zone effectiveness, and the rules for CO2 control and for spaces that are empty for a short time.
- Guideline 36: all setpoints, delays, and trim and respond values.

## Sources

Sources 3 and 5 were read; the others only as search extracts.

1. ASHRAE, [interpretation IC 90.1-2013-12](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20intepretations/ic-90.1-2013-12.pdf): the 5 °F deadband is for thermostats that control a zone, not for equipment controlled by supply air temperature.
2. ASHRAE, [addendum s to 62.1-2016](https://www.ashrae.org/File%20Library/Technical%20Resources/Standards%20and%20Guidelines/Standards%20Addenda/62.1-2016/62_1_2016_s_20190726.pdf): the breathing-zone formula. The division by the zone effectiveness Ez is from general knowledge.
3. ASHRAE, [addendum s to Guideline 36-2021](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20addenda/g36_2021_s_20240229.pdf): trim and respond.
4. BACnet International, [BTL certification program](https://btl.org/btl-certification-program/).
5. ASHRAE, [addendum u to Guideline 36-2018](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20addenda/g36_2018_u_20210330.pdf): fault conditions of air handlers.
