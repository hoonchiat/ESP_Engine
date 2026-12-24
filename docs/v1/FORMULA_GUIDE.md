# Formula Object — Detailed User Guide

> **ESP_Engine 1.x** (last release 1.8.3; ESP32-C6, ESP32-WROOM, ESP32-S3). For 2.x, see [the 2.x documentation](../v2/FORMULA_GUIDE.md).

The **Formula** object computes one floating-point output from a math expression you
type, over four inputs **`X`**, **`Y`**, **`Z`**, **`W`**, plus four property-panel
**tunable constants** **`a`**, **`b`**, **`c`**, **`d`**:

```
out = f(X, Y, Z, W)      with tunable constants a, b, c, d
```

It is the general-purpose "calculator" block of the control engine: unit conversions,
sensor scaling, linear reset schedules, simple proportional control, selecting and
combining signals, and the HVAC/chiller/BMS math in the library at the end of this
guide.

This is the in-depth companion to the one-paragraph entry in
[`OBJECT_GUIDE.md`](OBJECT_GUIDE.md#formula--typed-math-expression-out--fx-y-z-w). It
documents **every operator and function with worked examples**, the safety guards and
limits, common idioms, and a ready-to-use formula library.

---

## 1. How it works

| | |
| --- | --- |
| **Category** | Control |
| **Inputs** | `X`, `Y`, `Z`, `W` — float (each defaults to `0` when unwired) |
| **Params** | `a`, `b`, `c`, `d` — tunable float constants, set in the property panel (default `0`) |
| **Output** | `out` — float (`0` while the expression is empty or invalid) |
| **Expression** | typed in the property panel's **`formula`** field — it is *not* a wire slot |

- **Compiled once.** When you **Program** the sheet (or live-edit the formula), the
  text is parsed and compiled into a compact token program. The scan never re-parses
  text. The params `a`–`d` are **baked in as constants** at compile time; editing a
  param recompiles the formula with the new value (see [§2](#parameters-a-b-c-d)).
- **Recompute on change.** Each scan the output is re-evaluated **only when one of
  `X`, `Y`, `Z`, `W` actually changes**. An idle Formula costs about four float
  comparisons per scan.
- **Stateless.** The output is a pure function of the *current* `X`, `Y`, `Z`, `W`
  (and the params). A Formula has **no memory** — it cannot integrate, accumulate,
  time, or detect edges. For those, use a stateful block (see
  [§8](#8-when-to-use-another-object-instead)).
- **Single precision.** All math is 32-bit `float`. Trig is in **radians**.
- **Never faults.** Every math edge is guarded so a formula can never crash or stall
  the scan (see [§5](#5-safety-guards--limits)).

### Entering and editing a formula

1. Drop a **Formula** object on the wiresheet and wire signals into `X`, `Y`, `Z`, `W`
   (use as many as you need — unwired inputs read `0`). If your expression uses the
   tunable constants `a`–`d`, set them in the property panel.
2. In the property panel, type the expression in the **`formula`** field.
3. **Program** the sheet to compile and run it. An invalid expression is rejected
   with a message and the **1-based column** of the problem.
4. The expression persists with the program (saved to NVS, included in
   `/api/program` and in backups), so it survives reboot.

**Live edit (no reprogram):** `POST /api/expr {"id": <objId>, "expr": "<text>"}`, or
from the browser console `ENG.setExpr(id, "X*9/5+32")`. The expression recompiles on
the running program and persists; an invalid expression is rejected with the error
column and the previous expression keeps running.

---

## 2. Language reference

### Variables
`X`, `Y`, `Z`, `W` — the four input slots. **Case-insensitive**: `x` and `X` are the
same variable. An unwired input reads its stored literal (default `0`).

### Parameters `a`, `b`, `c`, `d`
Four **tunable float constants**, edited in the property panel like any config field
(default `0`). Use them anywhere a number can appear — reset breakpoints, gains, scale
factors, selectable setpoints — so you can **retune from the panel without editing the
expression text**. Also case-insensitive.

- **Baked in at compile time.** Each `a`–`d` reference compiles to its current numeric
  value. Changing a param in the panel recompiles the formula with the new value and
  re-primes the next recompute, so the change takes effect immediately.
- **Params are constants, not live inputs.** A param slot *can* be wired, but a wired
  value is applied only when the formula is (re)compiled (on program / edit), not every
  scan. For a value that must track continuously, use an **input** (`X`–`W`), not a param.
- `a`–`d` never collide with functions (function names are multi-character) or with the
  constant `e` (checked first; the params are `a`–`d` only).

### Constants
| Name | Value |
| --- | --- |
| `pi` | 3.14159265… |
| `e` | 2.71828182… |

### Numbers
Decimal float literals: `0`, `42`, `3.14`, `.5`, `100.0`. (No hex, no exponent form,
no thousands separators.)

### Operators

| Operator | Meaning | Notes |
| --- | --- | --- |
| `+` `-` | add, subtract | binary; unary `+` is a no-op, unary `-` negates |
| `*` `/` `%` | multiply, divide, remainder | `/0` → `0`; `%` is `fmod` (see below) |
| `^` | power | right-associative; `2^3^2` = `2^(3^2)` = 512 |
| `<` `>` `<=` `>=` | comparisons | yield **`1`** (true) or **`0`** (false) |
| `==` `!=` | equal / not-equal | use `==` for equality — a single `=` is an error |

Because comparisons yield `1`/`0`, they combine with arithmetic and `if(...)`:
`(X>Y)` is `1` or `0`, so `(X>Y)*Z` passes `Z` only when `X>Y`.

### Precedence (high → low)

| Level | Operators | Associativity |
| --- | --- | --- |
| 1 (highest) | `^` | right |
| 2 | unary `-` | right |
| 3 | `*` `/` `%` | left |
| 4 | `+` `-` | left |
| 5 (lowest) | `<` `>` `<=` `>=` `==` `!=` | left |

Use parentheses when in doubt: `X*9/5+32` is `((X*9)/5)+32`, but write it explicitly
if it reads clearer. Nesting with `(` and function calls is allowed up to depth 24.

### Evaluation notes
- **No short-circuit.** In `if(c, a, b)` **both** `a` and `b` are always evaluated
  (the engine uses a stack machine, not lazy branches). You don't need `if` to avoid a
  divide-by-zero or domain error — the guards already handle those — but don't assume a
  branch is "skipped".
- **No chained comparisons.** `0 < X < 10` parses as `(0<X)<10`, i.e. `(1 or 0)<10`,
  which is always `1`. Write a range test as `(X>0)*(X<10)` or
  `if(X>0, X<10, 0)`.

---

## 3. Function reference

Every built-in function, grouped by kind. Examples show an expression and the result
for the stated inputs.

### 3.1 Rounding and sign

| Function | Returns | Example | Result |
| --- | --- | --- | --- |
| `abs(a)` | absolute value | `abs(X)`, X = −4.2 | `4.2` |
| `sign(a)` | `1` if a>0, `-1` if a<0, `0` if a=0 | `sign(X)`, X = −7 | `-1` |
| `floor(a)` | round toward −∞ | `floor(X)`, X = 2.7 | `2` |
| `ceil(a)` | round toward +∞ | `ceil(X)`, X = 2.1 | `3` |
| `round(a)` | round to nearest, halves away from 0 | `round(X)`, X = 2.5 | `3` |
| `mod(a, b)` | remainder of `a/b` | `mod(X, 3)`, X = 7 | `1` |

- `mod` uses C `fmod`: the result takes the **sign of the dividend**. `mod(-7, 3)` =
  `-1` (not `2`). `mod(a, 0)` → `0`.
- To round to a resolution `r`: `round(X/r)*r`. Nearest 0.5: `round(X*2)/2`.

### 3.2 Powers and roots

| Function | Returns | Example | Result |
| --- | --- | --- | --- |
| `sqrt(a)` | square root; `sqrt(<0)` → `0` | `sqrt(X*X+Y*Y)`, X=3,Y=4 | `5` |
| `pow(a, b)` | `a` to the power `b` (same as `a^b`) | `pow(2, 10)` | `1024` |

- `a^b` with a **negative base** and a **non-integer exponent** → `0` (guarded NaN).
  So you cannot write `(-8)^(1/3)` directly. For a real cube root of a possibly-negative
  value: `sign(X)*abs(X)^(1/3)`.

### 3.3 Min / max / clamp

| Function | Returns | Example | Result |
| --- | --- | --- | --- |
| `min(a, b)` | smaller of two | `min(X, 100)`, X=120 | `100` |
| `max(a, b)` | larger of two | `max(X, 0)`, X=−5 | `0` |
| `clamp(v, lo, hi)` | limit `v` to `[lo, hi]` | `clamp(X, 0, 100)`, X=137 | `100` |

- `clamp` is `min(max(v, lo), hi)`. **Require `lo ≤ hi`** — if `lo > hi` the result is
  always `hi`.
- Three-way select: `max(max(X, Y), Z)` (highest of three), `min(min(X,Y),Z)` (lowest).

### 3.4 Exponential and logarithm

| Function | Returns | Example | Result |
| --- | --- | --- | --- |
| `exp(a)` | eᵃ | `exp(1)` | `2.718…` |
| `ln(a)` | natural log; `ln(≤0)` → `0` | `ln(e)` | `1` |
| `log10(a)` | base-10 log; `log10(≤0)` → `0` | `log10(1000)` | `3` |

### 3.5 Trigonometry (radians)

| Function | Returns | Example | Result |
| --- | --- | --- | --- |
| `sin(a)` | sine | `sin(pi/2)` | `1` |
| `cos(a)` | cosine | `cos(0)` | `1` |
| `tan(a)` | tangent | `tan(0)` | `0` |
| `asin(a)` | arcsine; arg clamped to `[-1, 1]` | `asin(1)` | `1.5708` (π/2) |
| `acos(a)` | arccosine; arg clamped to `[-1, 1]` | `acos(1)` | `0` |
| `atan(a)` | arctangent | `atan(1)` | `0.7854` (π/4) |
| `atan2(y, x)` | angle of point (x, y), full quadrant | `atan2(1, 1)` | `0.7854` |

- Convert degrees to radians with `*pi/180`, and radians to degrees with `*180/pi`.
  Example — sine of `X` degrees: `sin(X*pi/180)`.

### 3.6 Conditional

| Function | Returns | Example | Result |
| --- | --- | --- | --- |
| `if(c, a, b)` | `a` when `c ≠ 0`, else `b` | `if(X>Y, X, Y)`, X=3,Y=8 | `8` |

- Both `a` and `b` are evaluated (no short-circuit). Nest for piecewise logic:
  `if(X<Y, 0, if(X>Z, 2, 1))`.

### 3.7 Boolean logic from arithmetic

Comparisons give `1`/`0`, so logic is just arithmetic on those (assume inputs are
`0`/`1`):

| Logic | Expression |
| --- | --- |
| NOT a | `1 - a` |
| a AND b | `a * b` |
| a OR b | `max(a, b)` |
| a XOR b | `abs(a - b)` |
| a AND b AND c | `a * b * c` |
| at least one of a,b,c | `max(max(a, b), c)` |

---

## 4. Worked examples

| Expression | Meaning |
| --- | --- |
| `X*Y + Z` | product plus offset |
| `(X + Y + Z) / 3` | average of the three inputs |
| `X*Z + Y*(1-Z)` | weighted blend: `Z` (0–1) = weight on `X` |
| `clamp(X, 0, 100)` | limit `X` to 0–100 |
| `max(X, Y)` / `min(X, Y)` | high / low select |
| `if(X > Y, X, Y)` | the larger of `X`, `Y` |
| `X * 9/5 + 32` | °C → °F |
| `(X - 32) * 5/9` | °F → °C |
| `sqrt(X*X + Y*Y)` | vector magnitude |
| `round(X*2)/2` | round `X` to the nearest 0.5 |
| `(X>0)*(X<10)` | `1` only when `0 < X < 10` |
| `sign(X)*abs(X)^(1/3)` | real cube root (works for negative `X`) |
| `X*Y + Z*W` | two independent products summed — uses all four inputs |
| `if(X > Y, a, b)` | select tunable constant `a` or `b` by a comparison |
| `a*X + b` | tunable gain `a` and offset `b` (retune from the panel) |
| `clamp(a + (b-a)*(X-c)/(d-c), min(a,b), max(a,b))` | fully tunable linear reset: `a`,`b` = output range, `c`,`d` = input breakpoints |
| `(X + Y + Z + W) / 4` | average of all four inputs |
| `max(max(X,Y), max(Z,W))` | highest of four inputs (lowest: use `min`) |
| `a*X + b*Y + c*Z + d*W` | weighted sum of four inputs — tunable weights `a`–`d` |
| `a + b*X + c*X^2 + d*X^3` | cubic polynomial in `X` (sensor linearization) |
| `X*W + Y*(1-W)` | crossfade `Y`→`X` by live fraction `W` (0–1) |
| `clamp(a*X + b, c, d)` | tunable gain `a`, offset `b`, output limits `c`,`d` |

### 4.1 Showcases for the new inputs & params (v1.8.3)

The 4th input `W` and the tunable params `a`–`d` unlock patterns that three inputs and
literal-only constants made awkward. **Every result below is computed by the engine.**

**General linear combiner** — weighted sum of up to four signals, weights on the panel:
`a*X + b*Y + c*Z + d*W`. With `a=b=c=d=0.25` and `X,Y,Z,W = 20,22,24,26` → **23** (a
four-sensor average). Use unequal weights to trust some sensors more, or make it a true
weighted average with `(a*X + b*Y + c*Z + d*W)/(a+b+c+d)`.

**Cubic sensor linearization** — `a + b*X + c*X^2 + d*X^3`, with `X` = raw reading and
`a`–`d` the calibration coefficients. Set `d=0` for a quadratic, `c=d=0` for a straight
line. With `a=1,b=2,c=d=0,X=3` → **7**. Params are also the only way to use a coefficient
you can't type as a literal (e.g. `8.78e-8`) — the expression has no exponent form, but a
panel field takes any float.

**Fully tunable, clamped reset** — `clamp(a + (b-a)*(X-c)/(d-c), min(a,b), max(a,b))`:
`a`,`b` = output endpoints, `c`,`d` = input (driver) endpoints. The `min`/`max` clamp
handles a falling (`b<a`) or rising (`b>a`) schedule alike. A CHW reset of 7 °C @16 →
5 °C @27 is `a=7,b=5,c=16,d=27`; at `X=21.5` → **6**. Retune the whole schedule from the
panel, no expression edit.

**Flow-weighted mix of two streams** — `(X*Y + Z*W)/(X+Z)`, using all four inputs: `X`,`Z`
= the two flows, `Y`,`W` = their temperatures (dual-duct discharge, or two blended water
loops). `1000 cfm @ 12 °C` + `500 cfm @ 35 °C` → **19.67 °C**. (If both flows can be 0,
the `/0` guard returns 0.)

**Dual proportional / cascade trim** — `clamp(a*(Y-X) + b*(W-Z), c, d)`: `X`,`Y` = SP/PV
of the main loop, `Z`,`W` = SP/PV of a trim loop, `a`,`b` = the two gains, `c`,`d` =
output limits. With `a=5,b=2`, a main error of `+2` and trim error of `+5` → **20 %**.

**NTC → °C, Steinhart–Hart** — `1/(a + b*ln(X) + c*ln(X)^3) - 273.15`, with `X` =
resistance Ω and `a`,`b`,`c` the sensor's coefficients. More accurate than the single-β
model ([§7.6](#76-sensor-scaling--signal-conditioning)) and retunable per sensor. A 10 kΩ
NTC (`a=1.129e-3, b=2.341e-4, c=8.78e-8`) at `X=10000` → **≈25 °C**.

---

## 5. Safety guards & limits

### Guards — a formula never faults the scan

| Situation | Result |
| --- | --- |
| `a / 0` | `0` |
| `mod(a, 0)` / `a % 0` | `0` |
| `sqrt(a)`, a < 0 | `0` |
| `asin(a)` / `acos(a)`, \|a\| > 1 | argument clamped to `[-1, 1]` |
| `ln(a)` / `log10(a)`, a ≤ 0 | `0`† |
| `a ^ b`, a < 0 and b not an integer | `0`† |
| any non-finite result (NaN/∞) | `0`† |

† These produce NaN internally, which the engine's **scan-level backstop** forces to
`0`, so the output is always a finite number.

### Limits

| Limit | Value |
| --- | --- |
| Expression length | **128 characters** |
| Compiled tokens | **64** |
| Nesting depth (`(` and function calls) | **24** |
| Identifier length | 15 characters |

If you hit "formula too complex" or "formula too long", **split the calculation across
two Formula objects** — wire the first object's `out` into the second object's `X`. (A
Formula's output can feed another Formula's input, so with four inputs per block plus
chaining you can build up as many effective inputs and as long a pipeline as you need.)

### Compile errors (shown with the column)
`empty formula` · `bad number` · `unknown name` · `name too long` ·
`expected '(' after function` · `wrong number of arguments` · `unexpected ','` ·
`mismatched '('` · `mismatched ')'` · `use '==' for equality` · `unexpected '!'` ·
`unexpected operator` · `unexpected character` · `formula too long` ·
`formula too complex` · `formula nested too deep` · `malformed formula`.

---

## 6. Idioms and building blocks

Reusable patterns. Wire the named quantities into `X`, `Y`, `Z`, `W`; where a pattern
has fixed numbers (setpoints, gains, breakpoints) you can put them in the tunable params
`a`–`d` to retune from the panel.

| Goal | Formula | Notes |
| --- | --- | --- |
| **Linear scale** raw→EU | `euLo + (euHi-euLo)*(X-rawLo)/(rawHi-rawLo)` | substitute the four numbers |
| **Two-point calibration** | `(X - rawLo) * span + euLo` | `span = (euHi-euLo)/(rawHi-rawLo)` |
| **Deadband** around setpoint | `if(abs(X-Y) < Z, 0, X-Y)` | X=PV, Y=SP, Z=half-band → 0 inside band |
| **Range alarm** (1 = outside) | `(X < Y) + (X > Z)` | X=value, Y=lo, Z=hi |
| **Enable above threshold** | `X > Y` | → 1/0 |
| **Select by flag** | `if(Z, X, Y)` | Z=1 → `X`, else `Y` |
| **Weighted blend** | `X*Z + Y*(1-Z)` | Z = weight on X (0–1) |
| **Linear reset / interpolate** | `clamp(y0 + (y1-y0)*(X-x0)/(x1-x0), min(y0,y1), max(y0,y1))` | map driver X in [x0,x1] → [y0,y1] |
| **Response shaping** | `sqrt(X)` (soften) · `X^2` (sharpen) | X normalized 0–1 |
| **Linear combiner** | `a*X + b*Y + c*Z + d*W` | weighted sum of up to 4 inputs; weights = params |
| **Average of up to 4** | `(X+Y+Z+W)/4` | drop unused terms; weighted avg = combiner ÷ `(a+b+c+d)` |
| **Highest / lowest of 4** | `max(max(X,Y),max(Z,W))` / `min(min(X,Y),min(Z,W))` | fan-in select |
| **Tunable scale + clamp** | `clamp(a*X + b, c, d)` | gain `a`, offset `b`, output limits `c`,`d` |
| **Polynomial (≤ cubic)** | `a + b*X + c*X^2 + d*X^3` | set higher coeffs `0` to reduce degree |
| **Live crossfade** | `X*W + Y*(1-W)` | `W` (0–1) = live weight on `X` |
| **Priority select to params** | `if(X, a, if(Y, b, c))` | first true flag `X`,`Y` → `a`,`b`; else `c` |
| **Tunable multi-stage** | `(X>a) + (X>b) + (X>c)` | integer stage count 0–3 from thresholds `a<b<c` |

> **Stateless reminder:** true hysteresis, running averages, totalization, edge
> detection and timing need a stateful object — a Formula cannot remember its last
> output.

---

## 7. HVAC / Chiller / BMS formula library

Copy-paste formulas for common building-controls math. Each stays within the 128-char
limit. **Wire the listed quantities into `X`, `Y`, `Z`, `W`.** Where a formula needs
fixed parameters (breakpoints, coefficients), they are shown as literals — edit them for
your plant, **or move them into the tunable params `a`–`d`** so you can retune from the
property panel without touching the expression (e.g. the CHW reset below becomes
`clamp(a + (b-a)*(X-c)/(d-c), min(a,b), max(a,b))` with `a,b` = the setpoint range and
`c,d` = the OAT breakpoints).

### 7.1 Unit conversions

| Conversion | Inputs | Formula |
| --- | --- | --- |
| °C → °F | X = °C | `X*9/5 + 32` |
| °F → °C | X = °F | `(X-32)*5/9` |
| K → °C | X = K | `X - 273.15` |
| kPa → psi | X = kPa | `X*0.145038` |
| psi → kPa | X = psi | `X*6.89476` |
| bar → kPa | X = bar | `X*100` |
| Pa → inWC | X = Pa | `X*0.0040146` |
| L/s → CFM | X = L/s | `X*2.11888` |
| CFM → L/s | X = CFM | `X*0.471947` |
| GPM → L/s | X = GPM | `X*0.0630902` |
| kW → tons (refrig.) | X = kW | `X/3.5168` |
| tons → kW | X = tons | `X*3.5168` |
| **Generic linear** (tunable) | X = raw | `a*X + b` (`a` = scale, `b` = offset) |
| **Generic 2-point** (tunable) | X = raw | `a + (b-a)*(X-c)/(d-c)` (`a,b` = EU ends, `c,d` = raw ends) |

### 7.2 Air-side (AHU / VAV)

| Quantity | Inputs | Formula |
| --- | --- | --- |
| **Mixed-air temp** | X = %OA (0–1), Y = OAT, Z = RAT | `X*Y + (1-X)*Z` |
| **Economizer %OA from temps** | X = MAT, Y = RAT, Z = OAT | `clamp((X-Y)/(Z-Y), 0, 1)` |
| **Sensible heat** (IP, BTU/h) | X = CFM, Y = ΔT °F | `1.08*X*Y` |
| **Sensible heat** (SI, W) | X = L/s, Y = ΔT °C | `1.21*X*Y` |
| **Supply-air ΔT** | X = RAT, Y = SAT | `X - Y` |
| **VAV airflow from command** | X = cmd 0–1, Y = min cfm, Z = max cfm | `Y + (Z-Y)*X` |
| **Dry-bulb economizer OK** (1 = use OA) | X = OAT, Y = changeover °C | `X < Y` |
| **Enthalpy economizer OK** (1 = use OA) | X = OA enthalpy, Y = RA enthalpy | `X < Y` |
| **Moist-air enthalpy** (SI, kJ/kg) | X = T °C, Y = humidity ratio kg/kg | `1.006*X + Y*(2501 + 1.86*X)` |
| **Flow-weighted mix, 2 streams** | X,Z = flows, Y,W = temps | `(X*Y + Z*W)/(X+Z)` |
| **Dual-duct discharge temp** | X = cold cfm, Y = cold °C, Z = hot cfm, W = hot °C | `(X*Y + Z*W)/(X+Z)` |
| **Crossfade by live fraction** | X,Y = signals, W = fraction 0–1 | `X*W + Y*(1-W)` |

### 7.3 Reset schedules (linear, clamped)

Replace the breakpoints with your sequence of operations. Driver (e.g. OAT or load) =
`X`.

| Reset | Inputs | Formula |
| --- | --- | --- |
| **Fully tunable reset** (recommended) | X = driver | `clamp(a + (b-a)*(X-c)/(d-c), min(a,b), max(a,b))` — `a,b` = output ends, `c,d` = input ends |
| **CHW supply reset by OAT** (7 °C @16, 5 °C @27) | X = OAT °C | `clamp(7 + (5-7)*(X-16)/(27-16), 5, 7)` |
| **HW supply reset by OAT** (70 °C @−5, 40 °C @18) | X = OAT °C | `clamp(70 + (40-70)*(X+5)/(18+5), 40, 70)` |
| **SAT reset by zone demand** (13 °C @0 %, 18 °C @100 %) | X = demand % | `clamp(13 + (18-13)*X/100, 13, 18)` |
| **Duct-static reset by damper %** | X = max damper % | `clamp(125 + (375-125)*(X-50)/(95-50), 125, 375)` (Pa) |

### 7.4 Hydronic / chiller plant

| Quantity | Inputs | Formula |
| --- | --- | --- |
| **Water cooling load** (IP, tons) | X = GPM, Y = ΔT °F | `X*Y/24` |
| **Water cooling load** (IP, BTU/h) | X = GPM, Y = ΔT °F | `500*X*Y` |
| **Water load** (SI, kW) | X = L/s, Y = ΔT °C | `4.19*X*Y` |
| **Chilled-water ΔT** | X = return °C, Y = supply °C | `X - Y` |
| **Chiller efficiency** (kW/ton) | X = chiller kW, Y = tons | `X/Y` |
| **COP from kW/ton** | X = kW/ton | `3.5168/X` |
| **COP from power** | X = load kW, Y = input kW | `X/Y` |
| **Chiller % load** | X = current tons, Y = design tons | `X/Y*100` |
| **Condenser approach** | X = leaving CW °C, Y = sat cond °C | `Y - X` |
| **Chiller lift** | X = cond temp, Y = evap temp | `X - Y` |
| **Tower range** | X = CW in, Y = CW out | `X - Y` |
| **Tower approach** | X = CW out, Y = wet-bulb | `X - Y` |

### 7.5 Pump / fan affinity laws (VFD)

| Quantity | Inputs | Formula |
| --- | --- | --- |
| **Flow at speed ratio** | X = speed 0–1, Y = nominal flow | `Y*X` |
| **Head at speed ratio** | X = speed 0–1, Y = nominal head | `Y*X^2` |
| **Power at speed ratio** | X = speed 0–1, Y = nominal power | `Y*X^3` |
| **Flow from differential pressure** | X = ΔP, Y = meter K | `Y*sqrt(X)` |

> Put the nominal / K value in a param to free an input: `a*X` (flow), `a*X^2` (head),
> `a*X^3` (power), `a*sqrt(X)` (flow from ΔP) — `a` set on the panel.

### 7.6 Sensor scaling / signal conditioning

| Input | Inputs | Formula |
| --- | --- | --- |
| **4–20 mA → EU** | X = mA | `euLo + (euHi-euLo)*(X-4)/16` |
| 4–20 mA → 0–100 % | X = mA | `(X-4)*6.25` |
| **0–10 V → EU** | X = V | `euLo + (euHi-euLo)*X/10` |
| 0–10 V → 0–50 °C | X = V | `X*5` |
| **NTC thermistor → °C** (β-model, 10 k, β 3950) | X = resistance Ω | `1/(1/298.15 + ln(X/10000)/3950) - 273.15` |
| **NTC → °C** (Steinhart–Hart, tunable) | X = resistance Ω | `1/(a + b*ln(X) + c*ln(X)^3) - 273.15` (`a,b,c` = SH coeffs) |
| **RTD Pt100/Pt1000 → °C** (tunable) | X = resistance Ω | `(X - a)/b` (`a` = R0, `b` = Ω/°C: 0.385 Pt100, 3.85 Pt1000) |
| **4–20 mA → EU** (tunable range) | X = mA | `a + (b-a)*(X-4)/16` (`a` = euLo, `b` = euHi) |
| **0–10 V → EU** (tunable range) | X = V | `a + (b-a)*X/10` |
| **Polynomial linearization** (≤ cubic) | X = raw | `a + b*X + c*X^2 + d*X^3` |

### 7.7 Control helpers

| Helper | Inputs | Formula |
| --- | --- | --- |
| **P-only output, cooling** (reverse) | X = SP, Y = PV, Z = Kp %/unit | `clamp(Z*(Y-X), 0, 100)` |
| **P-only output, heating** (direct) | X = SP, Y = PV, Z = Kp | `clamp(Z*(X-Y), 0, 100)` |
| **P-only, tunable gain + limits** (reverse) | X = SP, Y = PV | `clamp(a*(Y-X), c, d)` (`a` = Kp, `c,d` = out limits) |
| **P-only, tunable** (direct) | X = SP, Y = PV | `clamp(a*(X-Y), c, d)` |
| **Dual proportional / cascade trim** | X,Y = SP/PV 1; Z,W = SP/PV 2 | `clamp(a*(Y-X) + b*(W-Z), c, d)` |
| **Remote setpoint + bias** | X = SP, Y = PV, W = bias | `clamp(a*(X-Y) + W, 0, 100)` |
| **Multi-stage count** (tunable) | X = load/demand | `(X>a) + (X>b) + (X>c)` → 0–3 (`a<b<c`) |
| **Mode select to setpoints** | X,Y = mode flags | `if(X, a, if(Y, b, c))` (`a,b,c` = setpoints) |
| **Deadband error** | X = PV, Y = SP, Z = half-band | `if(abs(X-Y)<Z, 0, X-Y)` |
| **Occupied/setback setpoint** | X = occ SP, Y = setback SP, Z = occupied 0/1 | `if(Z, X, Y)` |
| **Freeze-stat trip** (1 = trip) | X = coil temp °C, Y = limit (e.g. 2) | `X < Y` |
| **Dewpoint °C** (Magnus) | X = T °C, Y = RH % | `243.04*(ln(Y/100)+17.625*X/(243.04+X))/(17.625-ln(Y/100)-17.625*X/(243.04+X))` |

> The **dewpoint** formula is near the token budget. If the engine reports "formula too
> complex", compute the intermediate `g = ln(Y/100)+17.625*X/(243.04+X)` in one Formula
> and `243.04*g/(17.625-g)` in a second.

> **PID note:** for real closed-loop control with integral/derivative action and
> anti-windup, use the dedicated **PID** object. The P-only rows above are open-loop
> proportional helpers, useful for simple resets and valve/damper positioning.

---

## 8. When to use another object instead

A Formula is stateless, with four inputs (`X`–`W`) and four tunable constants (`a`–`d`).
Reach for a purpose-built block when you need memory, timing, or more I/O:

| Need | Use |
| --- | --- |
| Closed-loop control with integral action | **PID** |
| Slew-rate / ramp limiting of a signal | **RateLimiter** |
| Generate a ramp / triangle / sawtooth | **Ramp** |
| On/off delay, debounce, minimum on/off time | **Delay** |
| Fixed-width pulse on an edge | **OneShot** |
| Latch / hold a state (SR) | latch / flip-flop blocks |
| Count events / totalize | counter blocks |
| More than 4 inputs, or a long pipeline | **chain Formulas** (`out` → next `X`) |

---

*Implementation: [`main/expr.c`](https://github.com/hoonchiat/ESP_Engine/blob/v1.8.3/main/expr.c) (compiler + evaluator),
[`main/objects.c`](https://github.com/hoonchiat/ESP_Engine/blob/v1.8.3/main/objects.c) (the Formula object). Introduced in v1.8.0;
4th input `W` and tunable params `a`–`d` added in v1.8.3.*

*Companion docs: [User Guide](USER_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [Control Engine](CONTROL_ENGINE.md) · [README](README.md)*
