# Plan: bringing ESP_Engine closer to the ASHRAE standards

**Status:** proposal, 2026-12-31. Nothing in this plan is built yet.

**Goal:** the AI's recipes follow the control requirements of ASHRAE 90.1 and 62.1 and the ideas of Guideline 36
by default, and the page says clearly what is met and what is not.

**Not the goal:** a claim of compliance. That covers the whole building design, and only the responsible engineer and
the local authority can confirm it. The product will say "follows the control items below", never "ASHRAE compliant".

## Where we are

| Item | Today | Gap |
| --- | --- | --- |
| Heating and cooling apart (90.1) | Fan coil recipe: 1 K between the setpoints. Rooftop recipe: 2 K. | 90.1 asks for 5 °F, about 3 K [1] |
| Off when unoccupied (90.1) | By a contact or the BMS, with setback | No clock, weekly schedule, holidays or optimum start |
| Economizer (90.1) | Rooftop: off above 18 °C outdoors. AHU: only when outdoor air is 2 K cooler than return air. | The limit is not chosen for the climate zone |
| Supply temperature reset (90.1) | AHU: 13 to 18 °C by return air | Not driven by the zones |
| Fresh air (62.1) | Damper at least 20 %, a starting value | No airflow calculation, no measured airflow |
| CO2 ventilation (62.1) | Works from a clear request | Limits are typed in, not derived |
| Sequences (Guideline 36) | Simple PID and thermostat logic | No zone requests, no trim and respond, no fault detection |
| BACnet (135) | BACnet/IP, profile B-ASC, see [PICS](PICS.md) | Not BTL tested; vendor ID 0 is a placeholder |

## Phases

Each phase can be released by itself. The order puts the largest gain for the least work first.

### Phase 1: better defaults in the recipes

No firmware change.

- 3 K between heating and cooling in the fan coil and rooftop recipes, and in the AI's rules for new applications.
- Economizer limit, minimum fresh air, setback and deadband become BACnet values with clear names, so an engineer can
  set them without editing the program.
- The AI asks for the climate zone when there is an economizer, and lists the limit it chose under "Assumed".
- New test in every recipe: heating and cooling are never on together, also while the setpoint changes.

**Done when:** all recipes pass, and the AI still gets at least 27 of its 28 test requests right, with no more than
10 % more tokens.

### Phase 2: clock and weekly schedule

Firmware, page and AI.

- Time from the network (NTP) or from the BMS. The BACnet server already receives time synchronization but does not
  use it. The board has no battery for its clock, so after a power cut the time is unknown until it is set again.
- Objects: **Schedule** (seven days, several periods a day, holidays), **OptimumStart** and **TimedOverride**.
- While the time is unknown a schedule gives a value that the user chooses, and an alarm.
- A page to edit schedules, and the AI learns to use them.

**Done when:** schedules are right across midnight, daylight saving, holidays, a power cut and a lost network, in tests
and on an ESP32-S3.

### Phase 3: ventilation by 62.1

- **Ventilation** object: floor area, people, the two rates of the space type and the zone effectiveness go in; the
  required outdoor airflow comes out: `(Rp × people + Ra × area) / Ez` [2].
- The minimum damper follows an airflow sensor, or a position measured by the balancing contractor. The page shows a
  warning until someone has entered that value.
- CO2 ventilation works between the airflow for the area alone and the full design airflow.
- The rates are typed in from the standard. We do not copy its table, because it is copyrighted.

**Done when:** worked examples checked by an engineer give the same airflow, and the sensor-failure tests pass.

### Phase 4: sequences after Guideline 36

- Three recipes: cooling-only and reheat VAV box, single-zone variable-volume AHU, and multiple-zone AHU.
- **TrimRespond** object: lowers a setpoint step by step while few zones ask for more, and raises it when they do [3].
  It serves supply temperature and duct pressure.
- VAV boxes on other ESP_Engine units send their requests over the network with the remote objects. A lost box counts
  as no request and raises an alarm.
- Size check first: the AHU recipe uses 74 of 128 objects today, so these functions must be single objects.

**Done when:** each recipe is compared line by line with the guideline, every difference is written down, and an
AHU with four boxes runs in simulation.

### Phase 5: fault detection and an ASHRAE check

- Alarms for a valve that leaks or does not open, heating and cooling at the same time, a supply temperature that
  does not follow, and an economizer that does not work.
- An **ASHRAE check** button lists each item as met, not met, or for the engineer to decide. It works without the AI.

**Done when:** each fault is found in simulation, and a healthy unit gives no false alarm in a simulated week.

### Phase 6: BACnet certification, only if you sell it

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
| Which phases first? | 1, then 2. Together they close the 90.1 gaps that affect every building. |
| Where does the time come from? | NTP, with BACnet time synchronization as the second source. |
| Who reviews the numbers? | Name an engineer before phase 3. |

## What must be checked in the published standards

This plan was written without access to the standards themselves; they are sold by ASHRAE. Someone must check these
in the edition that applies before they become defaults:

- 90.1: deadband and its exceptions, setback temperatures, when optimum start is required, economizer limits by climate
  zone, supply temperature and duct pressure reset, and when CO2 ventilation is required.
- 62.1: rates, zone effectiveness, and the rules for CO2 control and for spaces that are empty for a short time.
- Guideline 36: all setpoints, delays, and trim and respond values.

## Sources

These were read as search extracts, not in full.

1. ASHRAE, [interpretation IC 90.1-2013-12](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20intepretations/ic-90.1-2013-12.pdf): the 5 °F deadband is for thermostats that control a zone, not for equipment controlled by supply air temperature.
2. ASHRAE, [addendum s to 62.1-2016](https://www.ashrae.org/File%20Library/Technical%20Resources/Standards%20and%20Guidelines/Standards%20Addenda/62.1-2016/62_1_2016_s_20190726.pdf): the breathing-zone formula. The division by the zone effectiveness Ez is from general knowledge.
3. ASHRAE, [addendum s to Guideline 36-2021](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20addenda/g36_2021_s_20240229.pdf): trim and respond.
4. BACnet International, [BTL certification program](https://btl.org/btl-certification-program/).
