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

**Links** copy one object's `out` slot into another's `in` slot, once per scan,
and are **type-checked** (bool→bool, float→float). The engine runs every object
once per cycle in the order **inputs → control → outputs**; a value moves **one
link-hop per scan**, and feedback loops are allowed.

**Editing values**
- Changing a **config** or an unwired **in** value in the property panel is a
  **live edit** — applied to the running device immediately, no Program needed.
- Adding/removing objects or links, moving, renaming, or changing the scan rate
  is **structural** — press **Program** to push it.

**Per-target availability**
- `AnalogOutput` exists **only on the ESP32-WROOM** (it needs a DAC).
- `RgbLed`'s default `pin` is **8** on the C6 and **48** on the S3.
- The library and pin dropdowns always reflect the board you flashed (read from
  `/api/meta`).

---

## Quick reference

| Object | Group | In | Out | Purpose |
| --- | --- | --- | --- | --- |
| **BinaryInput** | Inputs | — | `out` bool | Read a GPIO as a digital input |
| **AnalogInput** | Inputs | — | `out` float | Read an ADC GPIO (raw 0–4095) |
| **Add2** | Control | `a`,`b` float | `out` float | `out = a + b` |
| **Sub2** | Control | `a`,`b` float | `out` float | `out = a − b` |
| **CEq** | Control | `a`,`b` float | `out` bool | `out = (a == b)` |
| **CLg** | Control | `a`,`b` float | `out` bool | `out = (a > b)` |
| **CLe** | Control | `a`,`b` float | `out` bool | `out = (a < b)` |
| **CLgE** | Control | `a`,`b` float | `out` bool | `out = (a >= b)` |
| **CLeE** | Control | `a`,`b` float | `out` bool | `out = (a <= b)` |
| **And2** | Control | `a`,`b` bool | `out` bool | `out = a AND b` |
| **Or2** | Control | `a`,`b` bool | `out` bool | `out = a OR b` |
| **Xor2** | Control | `a`,`b` bool | `out` bool | `out = a XOR b` |
| **Not** | Control | `a` bool | `out` bool | `out = NOT a` |
| **PID** | Control | `sp`,`pv`,`enable` | `cv` float | PID controller (anti-windup) |
| **Multivibrator** | Control | `enable` | `q` bool | Free-running square wave |
| **Ramp** | Control | `enable` | `out` float | Sawtooth / triangle generator |
| **RateLimiter** | Control | `target` float | `out` float | Slew-rate limiter |
| **BinaryOutput** | Outputs | `val` bool | `out` bool | Drive a GPIO from a bool |
| **RgbLed** | Outputs | `r`,`g`,`b` float | — | Drive a WS2812 LED/strip |
| **AnalogOutput** † | Outputs | `in` float | `out` float | DAC output (0–255) |
| **BACnetServer** | BACnet | — | `online` bool | Configure/enable BACnet/IP |
| **BACnetAV** | BACnet | `in` float | `out` float | BACnet Analog Value (two-way) |
| **BACnetBV** | BACnet | `in` bool | `out` bool | BACnet Binary Value (two-way) |

† WROOM only. Each slot table below lists **default** values exactly as the
firmware ships them.

---

## Inputs

### BinaryInput — GPIO → bool
Reads a digital pin each scan and outputs its level (optionally inverted).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | −1 | GPIO to read (−1 = unset) |
| `pull` | config | float | 1 | Internal resistor: 0 = none, **1 = pull-up**, 2 = pull-down |
| `invert` | config | bool | false | If true, `out = NOT level` (for active-low wiring, e.g. a button to GND) |
| `biInst` | config | float | −1 | BACnet **BI** instance 0–7 to publish to (−1 = don't publish) |
| `out` | out | bool | — | The (optionally inverted) pin level |

*Example — a BOOT button to GND:* `pull` = 1, `invert` = true → `out` is true
while pressed.

### AnalogInput — ADC → float
Reads an ADC1 channel each scan. Output is the **raw 12-bit code 0–4095** at
12 dB attenuation (no voltage scaling).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | −1 | ADC-capable GPIO (dropdown shows valid ones for your chip) |
| `aiInst` | config | float | −1 | BACnet **AI** instance 0–7 (−1 = don't publish) |
| `out` | out | float | — | Raw ADC reading, 0–4095 |

> Scale it yourself downstream (e.g. `Sub2`/`Add2`, or a `RateLimiter` for
> smoothing). ADC GPIOs: C6 = 0–6, WROOM = 32–39, S3 = 1–10.

---

## Control

### Add2 / Sub2 — arithmetic
| Slot | Dir | Type | Default |
| --- | --- | --- | --- |
| `a` | in | float | 0 |
| `b` | in | float | 0 |
| `out` | out | float | — |

`Add2`: `out = a + b`. `Sub2`: `out = a − b`.

### CEq / CLg / CLe / CLgE / CLeE — comparators
Compare two floats, output a bool. Same slots for all five.

| Slot | Dir | Type | Default |
| --- | --- | --- | --- |
| `a` | in | float | 0 |
| `b` | in | float | 0 |
| `out` | out | bool | — |

| Object | Result |
| --- | --- |
| `CEq` | `out = (a == b)` |
| `CLg` | `out = (a > b)` |
| `CLe` | `out = (a < b)` |
| `CLgE` | `out = (a >= b)` |
| `CLeE` | `out = (a <= b)` |

### And2 / Or2 / Xor2 — two-input logic gates
| Slot | Dir | Type | Default |
| --- | --- | --- | --- |
| `a` | in | bool | false |
| `b` | in | bool | false |
| `out` | out | bool | — |

`And2` = `a AND b`, `Or2` = `a OR b`, `Xor2` = `a XOR b`.

### Not — inverter
| Slot | Dir | Type | Default |
| --- | --- | --- | --- |
| `a` | in | bool | false |
| `out` | out | bool | — |

`out = NOT a`.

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
| `enable` | in | bool | true | While false, `q` is held low |
| `q` | out | bool | — | Square-wave output |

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

## Outputs

### BinaryOutput — bool → GPIO
Drives a digital output pin from a bool, and mirrors it to `out`.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | −1 | GPIO to drive (−1 = unset) |
| `boInst` | config | float | −1 | BACnet **BO** instance 0–7 (−1 = don't publish) |
| `val` | in | bool | false | Value to write to the pin |
| `out` | out | bool | — | Echo of `val` (for chaining / monitoring) |

### RgbLed — WS2812 addressable LED
Drives one or more WS2812 ("NeoPixel") LEDs over RMT. Channel values are clamped
to **0–255**. All pixels show the same colour.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | **8** (C6) / **48** (S3) | WS2812 data GPIO |
| `num` | config | float | 1 | Number of LEDs (1–16) |
| `r` | in | float | 0 | Red, 0–255 |
| `g` | in | float | 0 | Green, 0–255 |
| `b` | in | float | 0 | Blue, 0–255 |

> On the WROOM (no onboard LED) set `pin` to your external data line. On the
> YD-ESP32-S3, bridge the **"RGB" solder jumper** if the onboard LED stays dark —
> see the User Guide §10.

### AnalogOutput — DAC (WROOM only)
8-bit DAC output. Present **only** in the ESP32-WROOM build.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `pin` | config | float | 25 | DAC GPIO: **25** (DAC0) or **26** (DAC1) only |
| `aoInst` | config | float | −1 | BACnet **AO** instance **0–1** (−1 = don't publish) |
| `in` | in | float | 0 | DAC code 0–255 (clamped) → ~0–3.3 V |
| `out` | out | float | — | Echo of the applied DAC code |

---

## BACnet

ESP_Engine's BACnet/IP server is **off until a `BACnetServer` object is present**
and you Program. Point instances run **0–7** for AI/AV/BI/BO/BV, and **0–1** for
AO. See **[PICS.md](PICS.md)** for the full conformance statement.

### BACnetServer — configure & enable the server
One per program. Sets the device identity and starts/stops the server. Changes
apply on **Program** (not as a live edit).

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `instance` | config | float | 100 | BACnet **device object instance** (device id) |
| `port` | config | float | 47808 | UDP port (0xBAC0) |
| `vendor` | config | float | 0 | Vendor identifier |
| `enabled` | config | bool | true | Run the server while true |
| `online` | out | bool | — | True while the server is running |

### BACnetAV — Analog Value (two-way)
A floating-point point shared with the BMS.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `inst` | config | float | 0 | AV instance (0–7) |
| `in` | in | float | 0 | **If wired**, published to the point each scan |
| `out` | out | float | — | The point's Present_Value (what a BMS client wrote) |

- **Engine → BMS:** wire `in`; the engine value is published for clients to read.
- **BMS → Engine:** leave `in` unwired and read `out` — it follows the value a
  BACnet client **writes** (ideal for receiving a setpoint or command).

### BACnetBV — Binary Value (two-way)
The boolean counterpart of `BACnetAV`.

| Slot | Dir | Type | Default | Meaning |
| --- | --- | --- | --- | --- |
| `inst` | config | float | 0 | BV instance (0–7) |
| `in` | in | bool | false | **If wired**, published to the point each scan |
| `out` | out | bool | — | The point's Present_Value (what a BMS client wrote) |

---

## Publishing engine values to BACnet — summary

| To expose… | Use | Set |
| --- | --- | --- |
| An analog input reading | `AnalogInput` | `aiInst` = 0–7 → **AI** |
| A binary input state | `BinaryInput` | `biInst` = 0–7 → **BI** |
| A binary output state | `BinaryOutput` | `boInst` = 0–7 → **BO** |
| A DAC output (WROOM) | `AnalogOutput` | `aoInst` = 0–1 → **AO** |
| A read/write analog value | `BACnetAV` | `inst`; wire `in` to publish, read `out` for writes |
| A read/write binary value | `BACnetBV` | `inst`; wire `in` to publish, read `out` for writes |

`−1` on any `*Inst` slot means "don't publish". Each instance number should be
unique within its point family.

---

*Companion docs: [User Guide](USER_GUIDE.md) · [BACnet PICS](PICS.md) · [README](../README.md)*
