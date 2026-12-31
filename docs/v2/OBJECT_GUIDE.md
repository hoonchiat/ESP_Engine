# ESP_Engine — Object Guide

This is the reference for every **object** (function block) in the ESP_Engine
wiresheet. For installing, wiring, and operating the device, see the
**[User Guide](USER_GUIDE.md)**.

---

## How objects work

Every object has named **slots**. A slot has a **direction** and a **type**:

**Direction**
- **config** — a setting. Edited in the property panel, never wired. Includes
  pins, gains, periods, and BACnet instance numbers.
- **in** — a left-side input port. Either **wired** from another object's `out`,
  or left to hold its configured default value.
- **out** — a right-side output port. Produced by the object each scan.

**Type**
- **float** — 32-bit floating point (all analog values).
- **bool** — true/false (all digital/logic values).
- An `int` slot of a [script](#script--an-object-you-write-yourself) is a **float** on the sheet and in links.

**Links** copy one object's `out` slot into another's `in` slot, once per scan,
and are **type-checked** (bool→bool, float→float). The engine runs every object
once per cycle in a **deterministic topological order** — each object runs after
the objects that feed it, so a feed-forward chain settles in **one scan** (not one
link-hop per scan). Feedback loops are allowed; the cycle's back-edge carries the
previous scan's value. `GET /api/exec` shows the resolved order and any back-edges.

**Editing values**
- Changing a **config** or an unwired **in** value in the property panel is
  applied to the running device **immediately** (`POST /api/slot`).
- Adding/removing objects or links, moving, renaming, or changing the scan rate
  is applied **immediately** too (`POST /api/edit`) — there is no Program step.
  **Undo / Redo** (Ctrl+Z / Ctrl+Y, 2-level) reverses recent changes.

**On the ESP32-S3**
- `AnalogOutput` is a commandable **BACnet AO** point. The chip has no DAC, so its
  `pin` slot is unused.
- `RgbLed`'s default `pin` is **48**.
- The library and pin dropdowns are read from the device (`/api/meta`).

---

## Quick reference

| Object | Group | In | Out | Purpose |
| --- | --- | --- | --- | --- |
| **BinaryInput** | Inputs | — | `out` bool | Read a GPIO as a digital input |
| **AnalogInput** | Inputs | — | `out` float | Read an ADC GPIO (raw 0–4095) |
| **UniversalInput** ‡ | Inputs | — | `out` float,`fault` bool | Sensor or 0–10 V / 4–20 mA on UI1–UI16 |
| **UniversalContact** ‡ | Inputs | — | `out` bool | Dry contact on UI1–UI16 |
| **Add** / **Subtract** | Control | `a`,`b` float | `out` float | `a ± b` |
| **Multiply** / **Divide** | Control | `a`,`b` float | `out` float | `a × b` / `a ÷ b` (÷0 → 0) |
| **Minimum** / **Maximum** | Control | `a`,`b` float | `out` float | smaller / larger of a,b |
| **Average** | Control | `a`,`b` float | `out` float | `(a + b) / 2` |
| **AbsValue** / **Negative** | Control | `a` float | `out` float | `|a|` / `−a` |
| **And** / **Or** / **Xor** | Control | `a`,`b` bool | `out` bool | boolean gate |
| **Not** | Control | `a` bool | `out` bool | `out = NOT a` |
| **Equal** / **NotEqual** | Control | `a`,`b` float | `out` bool | `a == b` / `a != b` |
| **GreaterThan** / **GreaterThanEqual** | Control | `a`,`b` float | `out` bool | `a > b` / `a >= b` |
| **LessThan** / **LessThanEqual** | Control | `a`,`b` float | `out` bool | `a < b` / `a <= b` |
| **OnDelay** / **OffDelay** | Control | `in` bool | `out` bool | delayed turn-on / turn-off (`delayMs`) |
| **OneShot** | Control | `in` bool | `out` bool | fixed pulse on rising edge (`pulseMs`) |
| **SRLatch** | Control | `set`,`reset` bool | `out` bool | set/reset latch (reset dominant) |
| **Counter** | Control | `count`,`reset` bool | `out` float | counts rising edges |
| **NumericSwitch** | Control | `sel` bool,`whenTrue`,`whenFalse` float | `out` float | pick a float by a bool |
| **BooleanSwitch** | Control | `sel`,`whenTrue`,`whenFalse` bool | `out` bool | pick a bool by a bool |
| **Select** | Control | `sel` float,`in0..in3` float | `out` float | 4-way multiplexer |
| **Hysteresis** | Control | `in` float | `out` bool | deadband comparator (`highLimit`/`lowLimit`) |
| **Reset** | Control | `in` float | `out` float | linear reset/map (clamped) |
| **Tstat** | Control | `cv`,`sp` float | `out` bool | two-position controller, centred differential + action |
| **SequenceLinear** | Control | `in` float | `out1..out4` bool | stage `numOut` outputs across `inMin..inMax` |
| **CurveFit** | Control | `in` float | `out` float | 15-point piecewise-linear lookup table |
| **Psychrometric** | Control | `temp`,`rh` float | `dewPoint`,`wetBulb`,`enthalpy`,`humRatio`,`density` float,`fault` bool | Moist air from temperature and relative humidity, metric or imperial |
| **Ventilation** | Control | `occupied`,`co2OK` bool,`designPos`,`co2` float | `flow`,`position`,`designFlow`,`areaFlow` float,`ready` bool | Outdoor airflow of a zone and the damper position for it |
| **ZoneRequests** | Control | `enable`,`flowOK` bool,`temp`,`coolSP`,`coolLoop`,`flow`,`flowSP`,`damper` float | `tempReq`,`pressReq` float | What a VAV box asks of its air handler |
| **RequestTotal** | Control | `temp1`,`press1`,`ok1` … `temp4`,`press4`,`ok4`, `tempMore`,`pressMore`,`lostMore` | `tempReq`,`pressReq` float,`lost` bool | Requests of up to four boxes, added up |
| **TrimRespond** | Control | `enable` bool,`requests` float | `out` float | A setpoint that moves in steps by requests |
| **AirFaults** | Control | `enable`,`econOK`,`sensorBad`,`reset` bool,`supply`,`mixed`,`ret`,`outdoor`,`supplySP`,`heat`,`cool`,`damper`,`mode` float | 8 faults and `any` bool,`code` float | Finds faults of an air handler |
| **PID** | Control | `sp`,`pv`,`enable` | `cv` float | PID controller (anti-windup) |
| **Multivibrator** | Control | `enable` | `out` bool | Free-running square wave |
| **Ramp** | Control | `enable` | `out` float | Sawtooth / triangle generator |
| **RateLimiter** | Control | `target` float | `out` float | Slew-rate limiter |
| **Formula** | Control | `X`,`Y`,`Z`,`W` float | `out` float | Evaluate a typed math expression `out = f(X,Y,Z,W)` (tunable params `a`–`d`) |
| **Script:…** | Control | yours | yours, and `fault` bool | An object that you write yourself, up to 16 inputs |
| **BinaryOutput** | Outputs | `in1/5/16`+`en1/5/16` | `out` bool,`prio` | Drive a GPIO (16-level priority) |
| **RgbLed** | Outputs | `r`,`g`,`b` float | — | Drive a WS2812 LED/strip |
| **AnalogOutput** † | Outputs | `in1/5/16`+`en1/5/16` | `out` float,`prio` | Commandable BACnet AO (16-level priority) |
| **BoardAnalogOutput** ‡ | Outputs | `in1/5/16`+`en1/5/16` | `out` float,`prio` | AO1–AO8 in percent (16-level priority) |
| **BoardBinaryOutput** ‡ | Outputs | `in1/5/16`+`en1/5/16` | `out` bool,`prio` | DO1–DO8 (16-level priority) |
| **BACnetServer** | BACnet | — | `online` bool | Configure/enable BACnet/IP |
| **Supervisor** | Inputs | `afterHours` bool | `mode` float,`occupied`,`run`,`warmUp`,`coolDown`,`fault` bool | Mode from the BMS, alarm when the BMS is lost, after-hours button |
| **BACnetAV** | BACnet | `in1/5/16`+`en1/5/16` | `out` float,`prio` | Commandable Analog Value (priority array) |
| **BACnetBV** | BACnet | `in1/5/16`+`en1/5/16` | `out` bool,`prio` | Commandable Binary Value (priority array) |
| **RemoteAnalogInput** / **RemoteBinaryInput** | Remote | — | `out`,`online` | Read a slot on a peer unit (float / bool) |
| **RemoteAnalogOutput** / **RemoteBinaryOutput** | Remote | `in`,`enable` | `online` | Write a slot on a peer unit (float / bool) |

† `AnalogOutput` is a commandable BACnet AO point; its `pin` is unused.

‡ For a 16 UI / 8 AO / 8 DO board that is not designed yet. Input readings are typed in on the
wiresheet, and outputs drive no terminal. The AI builds with these objects.

Each slot table below lists
**default** values exactly as the firmware ships them.

---

## Inputs

### BinaryInput — GPIO → bool
Reads a digital pin each scan and outputs its level (optionally inverted).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | −1 | GPIO to read (−1 = unset) |
| `pull` | config | float | 1 | Internal resistor: 0 = none, **1 = pull-up**, 2 = pull-down |
| `invert` | config | bool | false | If true, `out = NOT level` (for active-low wiring, e.g. a button to GND) |
| `biInst` | config | float | −1 | BACnet **BI** instance 0–15 to publish to (−1 = don't publish) |
| `out` | out | bool | — | The (optionally inverted) pin level |

*Example — a BOOT button to GND:* `pull` = 1, `invert` = true → `out` is true
while pressed.

### AnalogInput — ADC → float
Reads an ADC1 channel each scan. Output is the **raw 12-bit code 0–4095** at
12 dB attenuation (no voltage scaling).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | −1 | ADC-capable GPIO (dropdown shows valid ones for your chip) |
| `aiInst` | config | float | −1 | BACnet **AI** instance 0–15 (−1 = don't publish) |
| `out` | out | float | — | Raw ADC reading, 0–4095 |
| `units` | config | float | 62 | BACnet engineering **Units** (ASHRAE enum; default °C). Dropdown on the sheet; read-only over BACnet |

> Scale it yourself downstream (e.g. `Reset` for a linear map, `Subtract`/`Add`,
> or a `RateLimiter` for smoothing). ADC GPIOs: 1, 2, 4–10.

### UniversalInput — UI1–UI16 → float
An analog input of the planned 16 UI / 8 AO / 8 DO board. Until the board exists, select the
object and type what the terminal should read, in the signal's own unit (°C or °F, V or mA).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `ch` | config | float | −1 | Terminal 1–16 (−1 = unset). A terminal can be used once |
| `sigType` | config | float | 0 | **0** = 10k type 2, 1 = 10k type 3, 2 = PT1000, 3 = 0–10 V, 4 = 4–20 mA |
| `scaleLow` | config | float | 0 | Value at 0 V or 4 mA (types 3 and 4) |
| `scaleHigh` | config | float | 100 | Value at 10 V or 20 mA (types 3 and 4) |
| `offset` | config | float | 0 | Added to the result, for calibration |
| `aiInst` | config | float | −1 | BACnet **AI** instance 0–15 (−1 = don't publish) |
| `units` | config | float | 62 | BACnet engineering **Units** (ASHRAE enum; default °C). With **°F (64)** a temperature sensor (types 0–2) reads in °F. Any other unit is only a label |
| `out` | out | float | — | Temperature in °C, or in °F when `units` is °F; or the scaled value |
| `fault` | out | bool | — | True when there is no valid reading, or below 3.6 mA on 4–20 mA |

> Up to 2.4.1, `units` = °F was only a label and the value stayed in °C. If you converted it yourself, for example with
> `X * 9/5 + 32`, remove that conversion when you update.

> On a fault, `out` **holds its last good value**. Use `fault` in your logic to go to a safe
> state. The input is faulted until it gets its first reading, also after a restart.

### UniversalContact — UI1–UI16 → bool
A dry contact on the same terminals. Select the object to open or close it by hand until the
board exists.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `ch` | config | float | −1 | Terminal 1–16 (−1 = unset), shared with `UniversalInput` |
| `invert` | config | bool | false | If true, `out` is true while the contact is open |
| `biInst` | config | float | −1 | BACnet **BI** instance 0–15 (−1 = don't publish) |
| `out` | out | bool | — | True while the contact is closed |

---

## Control

The control library follows Niagara's kitControl naming. Math and compare blocks
take two float inputs `a`,`b` (AbsValue/Negative take one); logic blocks take
bools.

### Math
| Object | Slots (in → out) | Result |
| --- | --- | --- |
| `Add` | `a`,`b` float → `out` float | `a + b` |
| `Subtract` | `a`,`b` float → `out` float | `a − b` |
| `Multiply` | `a`,`b` float → `out` float | `a × b` |
| `Divide` | `a`,`b` float → `out` float | `a ÷ b` (÷0 → 0) |
| `Minimum` | `a`,`b` float → `out` float | smaller of a,b |
| `Maximum` | `a`,`b` float → `out` float | larger of a,b |
| `Average` | `a`,`b` float → `out` float | `(a + b) / 2` |
| `AbsValue` | `a` float → `out` float | `|a|` |
| `Negative` | `a` float → `out` float | `−a` |

### Logic & compare
Compare blocks take floats `a`,`b` and output a bool; logic gates take bools.

| Object | Slots | Result |
| --- | --- | --- |
| `And` / `Or` / `Xor` | `a`,`b` bool → `out` bool | boolean gate |
| `Not` | `a` bool → `out` bool | `NOT a` |
| `Equal` / `NotEqual` | `a`,`b` float → `out` bool | `a == b` / `a != b` |
| `GreaterThan` / `GreaterThanEqual` | `a`,`b` float → `out` bool | `a > b` / `a >= b` |
| `LessThan` / `LessThanEqual` | `a`,`b` float → `out` bool | `a < b` / `a <= b` |

### Timers & latches
| Object | Slots | Behaviour |
| --- | --- | --- |
| `OnDelay` | `delayMs` cfg; `in` bool → `out` bool | `out` turns true after `in` holds true for `delayMs`; false immediately when `in` is false |
| `OffDelay` | `delayMs` cfg; `in` bool → `out` bool | `out` turns true at once; stays true for `delayMs` after `in` falls |
| `OneShot` | `pulseMs` cfg; `in` bool → `out` bool | a rising edge on `in` makes `out` true for `pulseMs` |
| `SRLatch` | `set`,`reset` bool → `out` bool | set/reset latch; **reset dominant** |
| `Counter` | `count`,`reset` bool → `out` float | counts rising edges of `count`; `reset` (level) clears to 0 |

### Selectors & switches
| Object | Slots | Behaviour |
| --- | --- | --- |
| `NumericSwitch` | `sel` bool,`whenTrue`,`whenFalse` float → `out` float | `out = sel ? whenTrue : whenFalse` |
| `BooleanSwitch` | `sel`,`whenTrue`,`whenFalse` bool → `out` bool | boolean version |
| `Select` | `sel` float,`in0`..`in3` float → `out` float | `out = in[round(sel)]`, clamped to 0–3 |
| `Hysteresis` | `highLimit`,`lowLimit` cfg; `in` float → `out` bool | true at `in ≥ highLimit`, false at `in ≤ lowLimit`, holds between |

### Setpoint & HVAC
| Object | Slots | Behaviour |
| --- | --- | --- |
| `Reset` | `inLow`,`inHigh`,`outLow`,`outHigh` cfg; `in` float → `out` float | linear map of `in` from the input range to the output range, clamped |
| `Tstat` | `cv`,`sp` float, `diff`/`action` cfg → `out` bool | two-position control with a centred differential (`sp ± diff/2`); `action` 0 = direct (cooling: `out` on above the band), 1 = reverse (heating: `out` on below it). Hysteresis holds `out` inside the band to stop short-cycling |
| `SequenceLinear` | `in` float, `inMin`/`inMax`/`numOut` cfg → `out1`..`out4` bool | staged sequencer: energises `numOut` boolean stages one at a time as `in` rises across `inMin..inMax`, first-on / last-off (`out1` leads) |
| `CurveFit` | `in` float, `nPts` + `x1..x15`/`y1..y15` cfg → `out` float | piecewise-linear lookup: set the first `nPts` (x,y) breakpoints with **x ascending**; `out` interpolates linearly between the two surrounding points and clamps to `y1`/`y_nPts` outside the range. Edit the points in the property panel (the node shows the first rows + "N more"). Non-finite results are forced to 0. |

### Psychrometric — moist air
Calculates the state of moist air from a temperature and a relative humidity, metric or imperial. New in 2.5.0.
Typical uses: economizer by enthalpy, condensation protection of chilled ceilings, cooling tower setpoint,
dehumidification.

| Slot | Dir | Type | Default | Metric | Imperial | Meaning |
| --- | --- | --- | --- | --- | --- | --- |
| `temp` | in | float | 0 | °C | °F | Air temperature (dry bulb) |
| `rh` | in | float | 50 | % | % | Relative humidity |
| `imperial` | config | bool | false | false | true | Units of all slots of this object |
| `altitude` | config | float | 0 | m | ft | Height of the site above sea level; sets the air pressure |
| `dewPoint` | out | float | – | °C | °F | Below this surface temperature water condenses (below freezing: frost) |
| `wetBulb` | out | float | – | °C | °F | Wet-bulb temperature |
| `enthalpy` | out | float | – | kJ/kg | BTU/lb | Heat in the air, per kg or lb of dry air |
| `humRatio` | out | float | – | g/kg | gr/lb | Water in the air, per kg or lb of dry air (7000 grains = 1 lb) |
| `density` | out | float | – | kg/m³ | lb/ft³ | Density of the moist air |
| `fault` | out | bool | – | | | Input or altitude out of range: the other outputs hold their last value |

| `temp`, `rh`, at sea level | `dewPoint` | `wetBulb` | `enthalpy` | `humRatio` | `density` |
| --- | --- | --- | --- | --- | --- |
| 24 °C, 50 % | 12.9 | 17.1 | 47.8 | 9.3 | 1.18 |
| 75 °F, 50 % | 55.1 | 62.6 | 28.1 | 64.7 | 0.0738 |

- **Range:** −50 to 80 °C (−58 to 176 °F), altitude −500 to 5000 m (−1640 to 16404 ft). Humidity from −5 to 105 %
  is accepted and limited to 1 to 100 %, because a sensor may read slightly past its ends.
- **Sensor failure:** a failed `UniversalInput` holds its last value, so `fault` here stays false. Use the `fault` of the
  sensors too.
- **Do not compare metric with imperial enthalpy.** The two systems count from different zero points, so there is no
  single factor between them. Use the same setting in all Psychrometric objects of a sheet.
- **Match the sensor:** for `imperial`, the temperature sensor needs `units` °F (64).
- The equations are those of the ASHRAE Handbook – Fundamentals, chapter Psychrometrics.

**Economizer by enthalpy:** one object for the outdoor air and one for the return air. Subtract the outdoor `enthalpy`
from the return `enthalpy`, and feed the result into a `Hysteresis` with `highLimit` 2 and `lowLimit` 0 (kJ/kg; 1 and 0 in
BTU/lb). Its output allows free cooling.

**Condensation protection:** add 2 °C (4 °F) to `dewPoint`, and take the `Maximum` of that and the chilled water setpoint.

### Ventilation — minimum outdoor air
The outdoor airflow of one zone after the method of ASHRAE 62.1, and the damper position for it. New after 2.5.0. How to set it up,
with worked examples, is in the [Ventilation Guide](VENTILATION_GUIDE.md).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `occupied` | in | bool | true | Outdoor air is wanted. False: `flow` and `position` are 0 |
| `designPos` | in | float | 20 | Damper position measured at `designFlow`, in % |
| `co2` | in | float | 0 | CO2 of the zone in ppm |
| `co2OK` | in | bool | true | False: ignore `co2` and give the full airflow |
| `area` | config | float | 0 | Floor area, m² or ft² |
| `people` | config | float | 0 | Design number of people |
| `perPerson`, `perArea` | config | float | 0 | Rates, L/s or CFM per person and per m² or ft² |
| `ez` | config | float | 1 | Zone air distribution effectiveness |
| `givenFlow` | config | float | 0 | Airflow calculated by an engineer; 0 = calculate it here |
| `imperial` | config | bool | false | Only the unit labels; enter all values in that system |
| `measured` | config | bool | false | Tick when `designPos` was measured on site |
| `areaPos` | config | float | 0 | Damper position measured at `areaFlow`, in %; 0 = not measured |
| `co2Low`, `co2High` | config | float | 0 | CO2 limits in ppm; 0 = no CO2 control |
| `flow` | out | float | – | Airflow needed now |
| `position` | out | float | – | Damper position for it, in % |
| `designFlow`, `areaFlow` | out | float | – | Full airflow, and the part for the area alone |
| `ready` | out | bool | – | The airflow is known and `measured` is ticked |

Ticking `imperial` does not convert numbers that are already entered.

### ZoneRequests, RequestTotal, TrimRespond — variable air volume
New after 2.5.0. How they work together is in the [VAV Guide](VAV_GUIDE.md).

**ZoneRequests**, one in each VAV box:

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `enable` | in | bool | true | False: no requests |
| `temp`, `coolSP` | in | float | 0 | Room temperature and cooling setpoint |
| `coolLoop`, `damper` | in | float | 0 | Cooling loop and damper command, 0 to 100 % |
| `flow`, `flowSP` | in | float | 0 | Measured airflow and its setpoint, in any unit |
| `flowOK` | in | bool | true | False: the airflow sensor failed; only the damper counts |
| `importance` | config | float | 1 | Multiplies both results; 0 = this zone never asks |
| `high`, `medium` | config | float | 3, 2 | Degrees above `coolSP` for 3 and for 2 requests. Use 5 and 3 for °F |
| `tempSec`, `pressSec` | config | float | 120, 60 | How long it must last, in seconds |
| `tempReq`, `pressReq` | out | float | – | 0 to 3, times `importance` |

**RequestTotal**, in the air handler:

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `temp1`, `press1` … `temp4`, `press4` | in | float | 0 | The requests of box 1 to 4 |
| `ok1` … `ok4` | in | bool | true | The box is reachable; wire `online` of its remote input. False: its requests do not count |
| `tempMore`, `pressMore`, `lostMore` | in | – | 0 | The results of another RequestTotal, for more boxes |
| `lostSec` | config | float | 60 | Report a lost box after this many seconds |
| `tempReq`, `pressReq` | out | float | – | The totals |
| `lost` | out | bool | – | A box is lost |

**TrimRespond**:

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `enable` | in | bool | true | False: `out` is `start`. Wire it to the proven fan |
| `requests` | in | float | 0 | Total of the requests |
| `start`, `min`, `max` | config | float | 0, 0, 100 | First value and limits |
| `delayMin`, `stepMin` | config | float | 10, 2 | Minutes before the first step, and between steps |
| `ignore` | config | float | 2 | This many requests change nothing |
| `trim` | config | float | 0 | Added at each step |
| `respond` | config | float | 0 | Added for each request above `ignore`; opposite sign of `trim` |
| `respondMax` | config | float | 0 | Limit of `respond` in one step; 0 = no limit |
| `out` | out | float | – | The setpoint |

After a restart, `out` begins at `start` again.

### AirFaults — faults of an air handler
New after 2.5.0. What each fault means and how it is recognized is in the [Fault Guide](FAULT_GUIDE.md).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `enable` | in | bool | true | False: nothing is judged. Wire it to the proven fan |
| `supply`, `mixed`, `ret`, `outdoor` | in | float | 0 | The four air temperatures |
| `supplySP` | in | float | 0 | Supply temperature setpoint |
| `heat`, `cool`, `damper` | in | float | 0 | Commands, 0 to 100 % |
| `econOK` | in | bool | false | The economizer may cool |
| `sensorBad` | in | bool | false | A sensor has failed: nothing is judged |
| `mode` | in | float | 1 | A change starts the wait of `modeMin` again |
| `reset` | in | bool | false | Clears all alarms |
| `fanRise`, `supplyErr`, `mixedErr`, `outdoorErr` | config | float | 1, 1, 3, 1 | Warming by the fan, and errors of the sensors. Use 2, 2, 5, 2 for °F |
| `minDiff`, `flowErr` | config | float | 6, 30 | For the outdoor air: smallest difference in degrees (10 for °F), and allowed error in % |
| `follow` | config | float | 3 | Allowed distance from `supplySP` (5 for °F); 0 = no setpoint |
| `modeMin`, `delayMin` | config | float | 30, 30 | Minutes before the first check, and before an alarm |
| `ignore` | config | float | 0 | Codes to leave out, for example 27 for 2 and 7 |
| `sensors`, `coolLeak`, `heatLeak`, `noHeat`, `noCool`, `both`, `offSetpoint`, `economizer` | out | bool | – | The faults, codes 1 to 8 |
| `any` | out | bool | – | At least one of them |
| `code` | out | float | – | Number of the first fault, 0 = none |

A restart of the controller clears the alarms and starts the wait again.

### PID — proportional-integral-derivative controller
Standard PID with output clamping and anti-windup. `Ki` and `Kd` act in
**per-second** terms (the scan `dt` is applied internally).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `Kp` | config | float | 1 | Proportional gain |
| `Ki` | config | float | 0 | Integral gain (per second) |
| `Kd` | config | float | 0 | Derivative gain (per second) |
| `outMin` | config | float | 0 | Output lower clamp |
| `outMax` | config | float | 100 | Output upper clamp |
| `sp` | in | float | 0 | Setpoint |
| `pv` | in | float | 0 | Process variable (measurement) |
| `enable` | in | bool | true | While false, integral & output reset to 0 |
| `cv` | out | float | — | Control variable (clamped to outMin…outMax) |

*Error = `sp − pv`.* When the output saturates, the integral term is held
(anti-windup). Disabling the block zeroes the integrator for a clean restart.

### Multivibrator — square-wave generator
Free-running oscillator; output toggles between its high and low phases.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `onMs` | config | float | 500 | High-phase duration (ms, min 1) |
| `offMs` | config | float | 500 | Low-phase duration (ms, min 1) |
| `enable` | in | bool | true | While false, `out` is held low |
| `out` | out | bool | — | Square-wave output |

*Use it to blink an LED, pulse a valve, or clock other logic.*

### Ramp — sawtooth / triangle generator
Periodic analog ramp between `min` and `max`.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `min` | config | float | 0 | Ramp low value |
| `max` | config | float | 100 | Ramp high value |
| `periodMs` | config | float | 1000 | Period of one cycle (ms, min 1) |
| `mode` | config | float | 0 | **0 = sawtooth**, **1 = triangle** |
| `enable` | in | bool | true | While false, `out` holds at `min` |
| `out` | out | float | — | Ramp output |

*Drive `RgbLed` channels from Ramps for a smooth pulse/fade.*

### RateLimiter — slew-rate limiter
Moves `out` toward `target` by at most `rate` units per second — a smoothing /
soft-start block.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `rate` | config | float | 10 | Maximum change per second (units/s) |
| `target` | in | float | 0 | Desired value |
| `out` | out | float | — | Rate-limited value (reaches `target` exactly when close) |

---

### Formula — typed math expression `out = f(X, Y, Z, W)`
Computes one float output from a math expression you type in the property panel, over
four inputs `X`,`Y`,`Z`,`W` plus four tunable constants `a`–`d`. The expression is
**compiled once** (when you Program it or edit it) into a compact token program; each
scan it is only re-evaluated when one of `X`, `Y`, `Z`, `W` actually changes, so an
idle Formula costs ~four float comparisons. The expression is edited in the property
panel's **formula** field (it is not a wire slot) and persists with the program; an
invalid expression is rejected with the column of the error.

See the **[Formula Guide](FORMULA_GUIDE.md)** for the complete expression language
(operators, functions, the `W` input and params `a`–`d`) and worked HVAC / chiller /
BMS examples.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `X` | in | float | 0 | First input variable |
| `Y` | in | float | 0 | Second input variable |
| `Z` | in | float | 0 | Third input variable |
| `W` | in | float | 0 | Fourth input variable |
| `a`–`d` | config | float | 0 | Tunable constants, usable in the expression (set in the property panel) |
| `out` | out | float | — | Result of the expression (0 while the expression is empty) |

**Expression syntax**

- **Variables:** `X` `Y` `Z` `W` (case-insensitive). **Params:** `a` `b` `c` `d` —
  tunable constants set in the property panel (default `0`), usable anywhere a number
  can; baked in when the formula compiles. **Constants:** `pi`, `e`.
- **Operators:** `+ - * / % ^` (power), unary `-`. **Comparisons:** `< > <= >= == !=`
  evaluate to `1` (true) or `0` (false), so they combine with `if(...)`.
- **Functions:** `abs sqrt sin cos tan asin acos atan exp ln log10 floor ceil round
  sign` (one argument); `min max pow atan2 mod` (two); `clamp(v, lo, hi)` and
  `if(cond, a, b)` (three). Trig is in **radians**.
- **Limit guards** (never produce a fault): division and `mod` by `0` yield `0`;
  `sqrt` of a negative yields `0`; `asin`/`acos` clamp their argument to `[-1, 1]`;
  `ln`/`log10` of `≤0` and a negative base to a fractional power yield NaN, which the
  engine's scan-level backstop then forces to `0`. All math is single-precision.
- **Bounds:** up to 128 characters, 64 compiled tokens, nesting depth 24.

Examples:

| Expression | Result |
| --- | --- |
| `X*Y + Z` | product plus offset |
| `(X + Y + Z) / 3` | average of the three inputs |
| `clamp(X, 0, 100)` | limit `X` to 0–100 |
| `if(X > Y, X, Y)` | the larger of `X`, `Y` (same as `max(X, Y)`) |
| `X * 9/5 + 32` | °C → °F |
| `sqrt(X*X + Y*Y)` | vector magnitude |
| `Z * sin(X)` | amplitude `Z` at angle `X` (radians) |
| `X*Y + Z*W` | combine all four inputs |
| `a*X + b` | tunable gain `a` and offset `b` |
| `if(X > Y, a, b)` | pick tunable constant `a` or `b` |

### Script — an object you write yourself
Click **+ New script** in the library. The text declares the slots and says what happens in every
scan, in a small C-like language with variables, loops, functions, timers and
ready-made HVAC functions such as `pid()` and `dewpoint()`:

```c
input  bool  Run;
output float Hours;
retain int seconds;

loop() {
  Hours = run_hours(seconds, Run);
}
```

Each script is an object type named `Script:<name>`, and you can place it many times. Its `config`
slots are saved like those of any object. The built-in output `fault` turns true if the script was
stopped for a mistake such as an endless loop; its outputs then go to their start values. See the
**[Script Guide](SCRIPT_GUIDE.md)**, the [examples](SCRIPT_EXAMPLES.md), the [language](SCRIPT_LANGUAGE.md) and all [functions](SCRIPT_FUNCTIONS.md).

---

## Outputs

### Commandable outputs & values — the priority model

`BinaryOutput`, `AnalogOutput`, `BoardAnalogOutput`, `BoardBinaryOutput`, `BACnetAV` and
`BACnetBV` are **commandable**: each
carries a BACnet **16-level priority array** plus a **Relinquish_Default**. Instead
of a single `in`, they expose three priority inputs — **`in1`, `in5`, `in16`** —
that command BACnet priorities **1, 5 and 16**, each paired with a boolean
**enable gate** — **`en1`, `en5`, `en16`**:

- A priority is **active** (commands its value every scan) or **relinquished**
  (writes **NULL**, so a lower level or a BMS write elsewhere — e.g. operator
  priority 8 — takes over). A priority P is active when **its input `inP` is wired
  AND its enable `enP` is true**:  `active(P) = inP wired AND enP`.
- `enP` is a true/false gate (its wired value, or the stored property literal when
  unwired) that **defaults true**, so simply wiring `inP` commands that priority.
  Drive `enP` from logic to **release the priority at runtime** (`enP` = false ⇒
  NULL) — something a plain value link can't express, since a boolean link only
  ever commands true/false, never NULL. An **unwired** `inP` never commands,
  regardless of `enP`.
- The effective value is the highest-priority (lowest-numbered) non-NULL slot; if
  all are NULL it falls back to **`relinqDef`**.
- `out` reports the effective value; **`prio`** reports which priority is currently
  driving it (**1–16**, or **0** when relinquished to the default).

See the **[BACnet Priority Guide](PRIORITY_GUIDE.md)** for the full arbitration diagram
and worked override examples (scheduler, operator, safety override, relinquish).

> **Example — timed override that releases cleanly:** wire your override value to
> `in1` and an "override active" boolean to `en1`. While the boolean is true the
> point is forced at priority 1; when it goes false, priority 1 relinquishes and
> the BMS (or `relinqDef`) resumes — no stuck last value.

When mapped to a BACnet instance (`boInst`/`aoInst` ≥ 0, or any `BACnetAV`/`BACnetBV`),
these feed the real BACnet point's priority array so a BMS can read the array and
command the other levels. An unmapped `BinaryOutput`/`AnalogOutput` (`boInst`/`aoInst`
= −1) resolves the same three levels **locally**.

### BinaryOutput — bool → GPIO
Drives a digital output pin from the effective (priority-resolved) bool.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | −1 | GPIO to drive (−1 = unset) |
| `boInst` | config | float | −1 | BACnet **BO** instance 0–7 (−1 = don't publish / resolve locally) |
| `in1` | in | bool | false | Value for **priority 1** |
| `en1` | in | bool | true | Enable gate for priority 1 (**default on**: a wired `in1` commands; set false to relinquish) |
| `in5` | in | bool | false | Value for **priority 5** |
| `en5` | in | bool | true | Enable gate for priority 5 |
| `in16` | in | bool | false | Value for **priority 16** |
| `en16` | in | bool | true | Enable gate for priority 16 |
| `relinqDef` | config | bool | false | Fallback when all priorities are relinquished |
| `out` | out | bool | — | Effective value driving the pin |
| `prio` | out | float | — | Active priority (1–16, or 0 = relinquished) |

### RgbLed — WS2812 addressable LED
Drives one or more WS2812 ("NeoPixel") LEDs over RMT. Channel values are clamped
to **0–255**. All pixels show the same colour.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | **48** | WS2812 data GPIO |
| `num` | config | float | 1 | Number of LEDs (1–16) |
| `r` | in | float | 0 | Red, 0–255 |
| `g` | in | float | 0 | Green, 0–255 |
| `b` | in | float | 0 | Blue, 0–255 |

> On the YD-ESP32-S3, bridge the **"RGB" solder jumper** if the onboard LED stays dark —
> see the User Guide §10.

### AnalogOutput — commandable AO
A commandable analog output driven by the effective (priority-resolved) value.
The ESP32-S3 has no DAC, so the `pin` slot is unused and the object is a commandable
**BACnet AO** point.
Commandable — see the priority model above.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | 25 | Unused; kept so that 1.x backups load |
| `aoInst` | config | float | −1 | BACnet **AO** instance **0–7** (−1 = don't publish / resolve locally) |
| `in1` | in | float | 0 | Value for **priority 1** |
| `en1` | in | bool | true | Enable gate for priority 1 (**default on**: a wired `in1` commands; set false to relinquish) |
| `in5` | in | float | 0 | Value for **priority 5** |
| `en5` | in | bool | true | Enable gate for priority 5 |
| `in16` | in | float | 0 | Value for **priority 16** |
| `en16` | in | bool | true | Enable gate for priority 16 |
| `relinqDef` | config | float | 0 | Fallback value when all priorities are relinquished |
| `out` | out | float | — | Effective value |
| `prio` | out | float | — | Active priority (1–16, or 0 = relinquished) |
| `units` | config | float | 62 | BACnet engineering **Units** (ASHRAE enum; default °C). Dropdown on the sheet; read-only over BACnet |

### BoardAnalogOutput / BoardBinaryOutput — AO1–AO8, DO1–DO8
The outputs of the planned board. **Commandable**, see the priority model above. They work in
logic and over BACnet, but drive no terminal until the board exists.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `ch` | config | float | −1 | Terminal 1–8 (−1 = unset). A terminal can be used once |
| `aoInst` / `boInst` | config | float | −1 | BACnet **AO** / **BO** instance 0–7 (−1 = don't publish / resolve locally) |
| `in1`, `in5`, `in16` | in | float / bool | 0 / false | Values for priorities 1, 5 and 16 |
| `en1`, `en5`, `en16` | in | bool | true | Enable gates for those priorities |
| `relinqDef` | config | float / bool | 0 / false | Value when all priorities are relinquished |
| `out` | out | float / bool | — | Effective value. The analog output is a percentage, limited to 0–100 |
| `prio` | out | float | — | Active priority (1–16, or 0 = relinquished) |

---

## BACnet

ESP_Engine's BACnet/IP server is **off until a `BACnetServer` object is present**
on the sheet. Point instances run **0–7** for AI/AV/BI/BO/BV/MSV, and **0–1** for
AO. See **[PICS.md](PICS.md)** for the full conformance statement.

Clients can **subscribe to change-of-value (COV)** on any point and receive pushed
notifications on change instead of polling; analog points (AI/AO/AV) expose a
writable **`COV_Increment`** property (default 0.1) that sets the significant-change
threshold. COV is a BACnet-side feature — there is no wiresheet slot for it.

Each analog point (**AI/AO/AV**) carries a configurable **`Units`** property (BACnet
property 117): pick the engineering unit from the point's **`units`** dropdown on the
sheet — common HVAC / chiller / BMS units, **metric and imperial** (°C/°F, kPa/psi,
in. w.c., L/s / CFM / GPM, m³/h, kW / BTU/hr / tons refrigeration, %RH, RPM, Hz, …). It
defaults to **degrees-Celsius** and is **read-only over BACnet** — configure it in the
UI, not by WriteProperty. Binary points (BI/BO/BV) have no Units property.

### BACnetServer — configure & enable the server
One per program. Sets the device identity (instance, UDP port, vendor) and
starts/stops the server via `enabled`.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `instance` | config | float | 100 | BACnet **device object instance** (device id) |
| `port` | config | float | 47808 | UDP port (0xBAC0) |
| `vendor` | config | float | 0 | Vendor identifier |
| `enabled` | config | bool | true | Run the server while true |
| `online` | out | bool | — | True while the server is running |

### BACnetAV — Analog Value (commandable, two-way)
A commandable floating-point point shared with the BMS — see the priority model
above. The engine owns priorities 1/5/16 (`in1`/`in5`/`in16`); a BMS can command
any other level and read the full priority array.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `inst` | config | float | 0 | AV instance (0–7) |
| `in1` | in | float | 0 | Value for **priority 1** |
| `en1` | in | bool | true | Enable gate for priority 1 (**default on**: a wired `in1` commands; set false to relinquish) |
| `in5` | in | float | 0 | Value for **priority 5** |
| `en5` | in | bool | true | Enable gate for priority 5 |
| `in16` | in | float | 0 | Value for **priority 16** |
| `en16` | in | bool | true | Enable gate for priority 16 |
| `relinqDef` | config | float | 0 | Relinquish_Default (effective value when all priorities are NULL) |
| `out` | out | float | — | Effective Present_Value (after priority arbitration, incl. BMS writes) |
| `prio` | out | float | — | Active priority (1–16, or 0 = relinquished to default) |
| `units` | config | float | 62 | BACnet engineering **Units** (ASHRAE enum; default °C). Dropdown on the sheet; read-only over BACnet |

- **Engine → BMS:** wire a priority input; the engine commands that priority and
  the resolved value is the point's Present_Value for clients to read.
- **BMS → Engine:** a client writes at a priority (default 16, or any level the
  engine isn't commanding) and `out` follows the arbitrated result.

### BACnetBV — Binary Value (commandable, two-way)
The boolean counterpart of `BACnetAV`.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `inst` | config | float | 0 | BV instance (0–7) |
| `in1` | in | bool | false | Value for **priority 1** |
| `en1` | in | bool | true | Enable gate for priority 1 (**default on**: a wired `in1` commands; set false to relinquish) |
| `in5` | in | bool | false | Value for **priority 5** |
| `en5` | in | bool | true | Enable gate for priority 5 |
| `in16` | in | bool | false | Value for **priority 16** |
| `en16` | in | bool | true | Enable gate for priority 16 |
| `relinqDef` | config | bool | false | Relinquish_Default |
| `out` | out | bool | — | Effective Present_Value |
| `prio` | out | float | — | Active priority (1–16, or 0 = relinquished) |

---

### Supervisor — mode from the BMS
Reads the operating mode that a supervisor writes, and notices when it stops writing. It is in the palette under
**Inputs**. New after 2.5.0. How to set up the supervisor is in the [Supervisor Guide](SUPERVISOR_GUIDE.md).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `inst` | config | float | 0 | Multi-state Value instance 0–7 (with `binary`: Binary Value instance) |
| `binary` | config | bool | false | true: read a Binary Value, active = occupied, inactive = unoccupied |
| `timeoutMin` | config | float | 15 | Minutes without a write until the supervisor counts as lost; 0 = never |
| `fallback` | config | float | 1 | Mode while the supervisor is lost, before its first write, and after it writes NULL |
| `afterMin` | config | float | 120 | Minutes of occupied after a press of the button |
| `afterHours` | in | bool | false | Each change to true starts the after-hours time again |
| `mode` | out | float | 1 | Mode in use: 1 occupied, 2 unoccupied, 3 warm-up, 4 cool-down |
| `occupied` | out | bool | true | Mode 1: people are there. For the minimum outdoor air |
| `run` | out | bool | true | Every mode but unoccupied. For the fan and the comfort setpoints |
| `warmUp`, `coolDown` | out | bool | false | Mode 3, mode 4 |
| `fault` | out | bool | false | The supervisor is lost |

- **Every accepted write counts**, also of the same value, of NULL and at any priority. Reading does not count.
- `fallback` is also the Relinquish_Default of the BACnet value. With `binary`, modes 3 and 4 count as occupied there.
- The object never changes what the supervisor wrote: while it is lost, a BMS still reads the last mode.
- A live change of the wiresheet keeps the mode and the times. A restart of the controller clears them.
- Two objects cannot use the same instance. With `binary`, that includes `BACnetBV` objects.

## Publishing engine values to BACnet — summary

| To expose… | Use | Set |
| --- | --- | --- |
| An analog input reading | `AnalogInput`, `UniversalInput` | `aiInst` = 0–15 → **AI** |
| A binary input state | `BinaryInput`, `UniversalContact` | `biInst` = 0–15 → **BI** |
| A binary output state | `BinaryOutput`, `BoardBinaryOutput` | `boInst` = 0–7 → **BO** |
| A commandable analog output | `AnalogOutput`, `BoardAnalogOutput` | `aoInst` = 0–7 → **AO** |
| A commandable analog value | `BACnetAV` | `inst`; wire `in1`/`in5`/`in16` (+`en*` to release), read `out`/`prio` |
| A commandable binary value | `BACnetBV` | `inst`; wire `in1`/`in5`/`in16` (+`en*` to release), read `out`/`prio` |

`−1` on any `*Inst` slot means "don't publish". Each instance number should be
unique within its point family.

---

## Remote (network data sharing)

These objects **read and write a live slot on another ESP_Engine unit** on the same
network. Each is bound by the peer's **IP address**, the remote object's **id**, and
the remote **slot index** — in the property panel a **Device → Object → Slot** picker
fills these in for you (peers come from mDNS auto-discovery plus a manual "add by IP"
list; see the [User Guide](USER_GUIDE.md)). The `online` output shows whether the
peer is currently reachable; a read holds its last value when the peer drops.

The fetching/writing runs in the background, **off the scan**, so an unreachable peer
never stretches the scan period. The **Analog** variants carry a **float**; the
**Binary** variants carry a **bool** (so they link to boolean logic) — the two share
the same binding slots, only the data slot's type differs.

### RemoteAnalogInput / RemoteBinaryInput — read a peer's slot
Subscribes to the peer unit's live stream and copies the chosen slot to `out`.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `ip1`…`ip4` | config | float | 0 | Peer IPv4 address, one octet each (0–255) |
| `remId` | config | float | −1 | Object **id** on the peer (−1 = unbound) |
| `remIdx` | config | float | −1 | **Slot index** on that peer object (−1 = unbound) |
| `pollMs` | config | float | 1000 | Refresh cadence hint (ms) |
| `out` | out | float / **bool** | — | The peer slot's live value (bool for `RemoteBinaryInput`) |
| `online` | out | bool | — | True while the peer is reachable |

### RemoteAnalogOutput / RemoteBinaryOutput — write a peer's slot
Writes `in` to the chosen slot on the peer while `enable` is true (on change, with a
periodic refresh so it survives a peer reboot).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `ip1`…`ip4` | config | float | 0 | Peer IPv4 address, one octet each (0–255) |
| `remId` | config | float | −1 | Object **id** on the peer (−1 = unbound) |
| `remIdx` | config | float | −1 | **Slot index** on that peer object (−1 = unbound) |
| `writeMs` | config | float | 1000 | Periodic refresh cadence (ms) |
| `in` | in | float / **bool** | 0 | Value to write (bool for `RemoteBinaryOutput`) |
| `enable` | in | bool | true | While false, stops writing to the peer |
| `online` | out | bool | — | True while the last write reached the peer |

> The target slot on the peer must be writable (a `config` or `in` slot) — the same
> thing a property-panel edit or `POST /api/slot` changes.

---

*Companion docs: [User Guide](USER_GUIDE.md) · [Formula Guide](FORMULA_GUIDE.md) · [Script Guide](SCRIPT_GUIDE.md) · [Control Engine](CONTROL_ENGINE.md) · [BACnet Priority](PRIORITY_GUIDE.md) · [BACnet PICS](PICS.md) · [README](../../README.md)*
