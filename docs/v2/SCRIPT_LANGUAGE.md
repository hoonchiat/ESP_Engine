# Script Language

The complete reference for the language of the [script object](SCRIPT_GUIDE.md), in ESP_Engine 2.1.0 and later.
To learn it step by step, start with the [Script Guide](SCRIPT_GUIDE.md). For something to copy, see the
[Script Examples](SCRIPT_EXAMPLES.md). Every built-in function has its own description and example in
[Script Functions](SCRIPT_FUNCTIONS.md).

1. [The parts of a script](#1-the-parts-of-a-script)
2. [Types](#2-types)
3. [Inputs, outputs and settings](#3-inputs-outputs-and-settings)
4. [Variables](#4-variables)
5. [Calculate and compare](#5-calculate-and-compare)
6. [Decide: if and switch](#6-decide-if-and-switch)
7. [Repeat: for and while](#7-repeat-for-and-while)
8. [Arrays](#8-arrays)
9. [Your own functions](#9-your-own-functions)
10. [Time and timers](#10-time-and-timers)
11. [All built-in functions](#11-all-built-in-functions)
12. [Mistakes and what they mean](#12-mistakes-and-what-they-mean)
13. [Limits](#13-limits)
14. [Differences from Arduino and C](#14-differences-from-arduino-and-c)

---

## 1. The parts of a script

```c
// 1. Slots: what the object shows on the wiresheet
input  bool  Request;
output bool  Fan;
config float RunOn = 60 "Seconds the fan runs on";

// 2. Variables that stay alive between loops
timer runOn;
int   starts;
bool  was;

// 3. Your own functions, if you need them
bool turnedOn(bool now) {
  bool result = now && !was;
  was = now;
  return result;
}

// 4. start() runs once
start() {
  print("started");
}

// 5. change() runs once when an input or a setting changes
change() {
  if (changed(RunOn)) print("run-on is now ", RunOn);
}

// 6. loop() runs in every scan
loop() {
  Fan = off_delay(runOn, Request, RunOn);
  if (turnedOn(Fan)) starts++;
}
```

- Every script needs `loop()`. Everything else is optional, and the order does not matter.
- Every statement ends with `;`. Curly brackets `{ }` hold statements together.
- `// …` is a comment to the end of the line. `/* … */` can span lines.
- Names have letters, digits and `_`, do not start with a digit, and are 23 characters at most.
  `Fan` and `fan` are two different names.

**When things run**

| | |
| --- | --- |
| After a power-up, a save or **Restart** | Start values are set, `retain` values come back, `start()` runs, then the first `loop()` |
| In every scan, 20 times a second as standard | Inputs are read. If one changed, `change()` runs. Then `loop()` runs, and outputs are written |

---

## 2. Types

| Type | Holds | Examples |
| --- | --- | --- |
| `bool` | True or false | `true` `false` |
| `int` | A whole number, −2147483648 to 2147483647 | `0` `25` `-3` |
| `float` | A number with decimals, about 7 digits | `22.5` `-0.1` `1.5e6` |
| `timer` | Time for the [timer functions](#10-time-and-timers) | |

A number with a decimal point is a `float`, one without is an `int`.

**From one type to another**

| From → to | |
| --- | --- |
| `int` → `float` | By itself |
| `float` → `int` | `int(x)` cuts the decimals off: `int(2.9)` is 2, `int(-2.9)` is −2. `int(round(x))` rounds |
| number → `bool` | Compare it: `x > 0`. `bool(x)` is false for 0 and true for anything else |
| `bool` → number | `int(b)` or `float(b)`: 1 or 0. Or choose: `b ? 100 : 0` |

---

## 3. Inputs, outputs and settings

```c
input  float RoomTemp = 22 "Room temperature in C";
output bool  Alarm;
config int   Stages = 2 "Number of stages, 1 to 4";

loop() {
  Alarm = RoomTemp > 30 && Stages > 0;
}
```

*what it is*, *type*, *name*, `=` *start value*, `"`*note*`"`. The start value and the note are optional.

| Word | On the wiresheet | In the script |
| --- | --- | --- |
| `input` | A port on the left. Without a wire, its value is typed in the property panel | Read only |
| `output` | A port on the right | Read and write. It keeps its value until you change it |
| `config` | A setting in the property panel, saved with the program, separate for each object | Read only |

- Without a start value a slot begins at `0` or `false`.
- A start value is a fixed value, not a calculation.
- An `int` slot is an ordinary number on the sheet. Decimals that arrive at an `int` input are cut off.
- The start value of an output is also what it shows when the [script is stopped](SCRIPT_GUIDE.md#9-when-a-script-is-stopped).
- The output `fault` is built in. You cannot use that name yourself.

---

## 4. Variables

```c
config float Installed = 100 "Hours at installation";
output float Hours;

const  int   HOUR = 60;          // never changes
retain int   minutes;            // survives a power cut
float  seconds;                  // kept between loops
float  first = Installed * 2;    // a start value may be a calculation

loop() {
  float now = minutes;           // exists only until the closing }
  seconds += dt;
  if (seconds >= HOUR) {
    seconds -= HOUR;
    minutes++;
  }
  Hours = Installed + now / HOUR;
}
```

| | Kept between loops | After a save or **Restart** | After a power cut |
| --- | --- | --- | --- |
| `config` | yes | kept | kept |
| `retain` | yes | kept, if name and type are the same | kept, but up to 5 minutes old |
| At the top, without a word | yes | starts again | starts again |
| `timer`, `output` | yes | starts again | starts again |
| Inside `{ }` | no | | |

- A variable without a start value begins at `0` or `false`.
- `retain` values are written to flash every 5 minutes if they changed, and before a restart from the
  page or the console.
- A `const` needs a fixed value. It can also give the length of an array.
- Several in one line: `float a, b = 2, c;`

> **Count long totals in an `int`.** A `float` keeps about 7 digits, so adding a very small step to a
> large number changes nothing. `hours += dt / 3600` stops growing at about 256 hours. For
> run hours use `run_hours()`, which counts whole seconds in an `int`.

---

## 5. Calculate and compare

From the strongest to the weakest. Use round brackets when in doubt.

| | | |
| --- | --- | --- |
| 1 | `!a` `-a` | Not, minus |
| 2 | `a * b` `a / b` `a % b` | Times, divided by, remainder |
| 3 | `a + b` `a - b` | Plus, minus |
| 4 | `a < b` `a <= b` `a > b` `a >= b` | Compare |
| 5 | `a == b` `a != b` | Equal, not equal |
| 6 | `a && b` | And. `b` is not looked at if `a` is false |
| 7 | `a \|\| b` | Or. `b` is not looked at if `a` is true |
| 8 | `a ? b : c` | `b` if `a` is true, otherwise `c` |

Change a variable: `=` `+=` `-=` `*=` `/=` `++` `--`. These are statements of their own: `n++;` is
right, `x = n++;` is not.

- **Two ints give an int.** `7 / 2` is 3. If one of them is a `float`, the answer is a `float`: `7 / 2.0` is 3.5.
- **Dividing by zero gives 0**, and so does any calculation without an answer, such as the root of a
  negative number. The script runs on.
- **Do not compare calculated floats with `==`.** `0.1 + 0.2` is not exactly `0.3`. Write
  `abs(a - b) < 0.01`.
- An `int` that grows past its limit wraps round to the other end.

---

## 6. Decide: if and switch

```c
input  float Temp = 22;
output int   Speed;
output bool  Heat;

loop() {
  if (Temp > 26) {
    Speed = 3;
  } else if (Temp > 24) {
    Speed = 2;
  } else {
    Speed = 1;
  }

  if (Temp < 20) Heat = true;        // one statement needs no { }
  if (Temp > 21) Heat = false;
}
```

The condition must be a `bool`. For a number, compare it: `if (n > 0)`, not `if (n)`.

`switch` picks by a whole number:

```c
input  int   Mode "0 off, 1 low, 2 high, 3 test";
output float Percent;

loop() {
  switch (Mode) {
    case 0:
      Percent = 0;
      break;
    case 1:
      Percent = 40;
      break;
    case 2:
    case 3:                          // 2 and 3 do the same
      Percent = 100;
      break;
    default:                         // anything else
      Percent = 0;
  }
}
```

End each case with `break;`. Without it, the script runs on into the next case.

---

## 7. Repeat: for and while

```c
output int Sum;
output int Halvings;

loop() {
  int sum = 0;
  for (int i = 1; i <= 10; i++) {
    if (i == 5) continue;            // skip this one
    if (i > 8) break;                // leave the loop
    sum += i;
  }
  Sum = sum;

  int n = 100;
  int count = 0;
  while (n > 1) {
    n = n / 2;
    count++;
  }
  Halvings = count;
}
```

A `for` or `while` runs **completely within one scan**. It is for going through a list, not for
waiting. `while (!Button) { }` never ends, and the engine [stops the script](SCRIPT_GUIDE.md#9-when-a-script-is-stopped).

---

## 8. Arrays

An array is a row of variables of one type, numbered from 0.

```c
input  float In;
output float Highest;
const  int   SIZE = 10;
float  last[SIZE];                   // last[0] to last[9]
retain int   counts[3];
timer  waits[4];
int    next;

start() {
  for (int i = 0; i < SIZE; i++) last[i] = In;
}

loop() {
  last[next] = In;
  next = (next + 1) % SIZE;          // 0, 1, 2 … 9, 0, 1 …
  float high = last[0];
  for (int i = 1; i < SIZE; i++) high = max(high, last[i]);
  Highest = high;
}
```

- Declare arrays at the top. They hold 1 to 500 values, and begin at `0` or `false`.
- Fill them in `start()`. There is no list form such as `{1, 2, 3}`.
- Using a place that does not exist, such as `last[10]` here, stops the script.
- Slots cannot be arrays. Copy them: `a[0] = Zone1; a[1] = Zone2;`

---

## 9. Your own functions

```c
input  float Supply = 12;
input  float Return = 24;
input  float Flow = 0.5 "l/s";
output float Power "kW";
output int   Alarms;

float kW(float flow, float difference) {     // gives a float
  return flow * 4.19 * abs(difference);
}

void check(bool bad) {                       // gives nothing
  if (!bad) return;
  Alarms++;
}

loop() {
  Alarms = 0;
  Power = kW(Flow, Return - Supply);
  check(Supply > 15);
  check(Return > 30);
}
```

- Start with the type of the answer, or `void` if there is none.
- A function takes 0 to 8 values of type `bool`, `int` or `float`. They are copies: changing them inside
  does not change the original.
- It can use all slots and variables at the top. That is also how it handles arrays and timers.
- It may stand before or after the place where it is used, and may call other functions, up to 16
  inside each other.

---

## 10. Time and timers

**`dt`** is the time since the last loop in seconds, normally `0.05`. Add it up to measure time. Do
not count loops, because the scan period can be changed.

**Timers** do the usual jobs. Declare a `timer` at the top.

```c
input  bool Command;
input  bool FlowOK = true;
output bool Alarm;
output bool Fan;
output bool Valve;
output int  Starts;
output int  Minutes;
timer noFlow;
timer runOn;
timer flush;
timer edge;
timer minute;

loop() {
  Alarm = on_delay(noFlow, Command && !FlowOK, 30);
  Fan   = off_delay(runOn, Command, 120);
  Valve = pulse(flush, Command, 10);
  if (rising(edge, Command)) Starts++;
  if (every(minute, 60)) Minutes++;
}
```

```text
Command          ____████████████________________
on_delay  3 s    _______█████████________________
off_delay 3 s    ____███████████████_____________
pulse     3 s    ____███_________________________
rising           ____█___________________________
falling          ________________█_______________
```

- **One timer, one place.** Two calls with the same timer disturb each other. For a list, use an
  array of timers: `on_delay(waits[i], …)`.
- **Call it in every loop**, not inside an `if`. A timer that is not called does not count.
- Timers begin at zero after a power-up. An `off_delay` is then off until its input has been on once.
- Seconds can have decimals and can come from a `config`.

### Which one to use

| What should happen | Example | Write |
| --- | --- | --- |
| Once, at the start | Fill a table, set the first setpoint | `start() { … }` |
| Always, at once | Fan on or off, interlocks, shutdowns, alarms | directly in `loop()` |
| Once, when an input or setting changes | The last setpoint wins, write to the log | `change() { … }` with `changed(Name)` |
| Once, when something turns true | Count starts | `if (rising(t, Run)) …` |
| Every so many seconds | Take a sample every minute | `if (every(t, 60)) …` |
| Slowly over time | Raise the fan speed | `Speed += 2 * dt;` |
| After a delay | Fan failure after 10 seconds | `on_delay(t, …, 10)` |

If in doubt, write it directly in `loop()`. Never put a safety inside `change()`, `every()` or `rising()`: a
shutdown must follow the state of its input in every loop.

### React to a change

`change()` runs **once** in the scan in which one or more inputs or settings have a new value, just
before `loop()`. `changed(Name)` tells which one it was.

```c
input  bool  Occupied;
input  float Setpoint = 22;
input  float RoomTemp = 22;
config float Limit = 28;
output int   Changes;
output int   Last "1 occupied, 2 setpoint, 3 room, 4 limit";

change() {
  if (changed(Occupied))      Last = 1;
  if (changed(Setpoint))      Last = 2;
  if (changed(RoomTemp, 0.5)) Last = 3;    // only when it has moved by 0.5
  if (changed(Limit))         Last = 4;
  Changes++;
}

loop() {
}
```

- **Several can change in the same scan.** Ask for each one with its own `if`, not with `else if`.
- **A sensor changes in nearly every scan**, so `change()` then runs nearly all the time. Give an amount:
  `changed(RoomTemp, 0.5)` is true each time the value is 0.5 or more away from where it was the last time.
- **`changed()` works in `loop()` too.** There it is true for one loop. You can leave out `change()`.
- **The values at the start are not a change.** Use `start()` for those. Inputs often change shortly after
  a power-up, when sensors and the BMS deliver their first values.
- **It tells that a value changed, not how.** For a contact, look at the input itself:
  `if (changed(Door) && Door)` is the moment it turns true.
- `changed()` takes the name of an `input` or `config`. For your own variable, keep the old value in
  another variable and compare.

### Every loop, or by time

`loop()` always runs once in every scan. What you write in it decides whether something happens in
**every loop** or **by time**. This script does both, side by side:

```c
output int   Loops;
output int   Seconds;
output float LevelByLoop;
output float LevelByTime;
timer second;

loop() {
  // In every loop: depends on the scan period
  Loops++;
  LevelByLoop = min(LevelByLoop + 0.5, 100);

  // By time: the same at any scan period
  if (every(second, 1)) Seconds++;
  LevelByTime = min(LevelByTime + 2 * dt, 100);   // 2 per second
}
```

After 10 seconds:

| Scan period | `Loops` | `LevelByLoop` | `Seconds` | `LevelByTime` |
| --- | --- | --- | --- | --- |
| 50 ms | 200 | 100 | 10 | 20 |
| 100 ms | 100 | 50 | 10 | 20 |
| 500 ms | 20 | 10 | 10 | 20 |

The left two change when somebody changes the scan period in the toolbar. The right two do not.

| Do this in every loop | Do this by time |
| --- | --- |
| Compare, switch, calculate an output: `Fan = Temp > Limit;` | Count seconds, minutes or run hours |
| Interlocks and safeties, so that they act at once | Raise or lower a value slowly: `Level += 2 * dt;` |
| Call every timer function | Take a sample, or `print()` a value: `if (every(t, 60)) …` |

- **Nothing can happen more often than once in a scan.** With a scan of 2 seconds, `every(t, 1)` is
  true once every 2 seconds.
- **To see it yourself,** paste the script into the editor and open the **Test** tab. **1 loop** runs `loop()` once,
  so `Loops` goes up by 1. **+1 s** under **Jump ahead** lets one second pass, which is 20 loops at 50 ms. **1 s** keeps
  running with one loop a second, like a controller with a scan of 1000 ms.

There is no clock and no date. For times of the day, use a signal from the BMS, or
[count from midnight](SCRIPT_EXAMPLES.md#daily-times-from-a-midnight-signal).

---

## 11. All built-in functions

This is the short list. For a full description and an example of each one, see **[Script Functions](SCRIPT_FUNCTIONS.md)**.

**Time and changes**

| | Gives | |
| --- | --- | --- |
| `on_delay(t, in, seconds)` | bool | True once `in` has been true for that long |
| `off_delay(t, in, seconds)` | bool | True with `in`, and for that long after it turns false |
| `pulse(t, in, seconds)` | bool | True for that long when `in` turns true, even if `in` ends sooner |
| `every(t, seconds)` | bool | True for one loop, each time that many seconds have passed |
| `rising(t, in)` | bool | True for one loop when `in` turns true |
| `falling(t, in)` | bool | True for one loop when `in` turns false |
| `changed(Input)` | bool | True for one loop when that input or setting has changed |
| `changed(Input, amount)` | bool | True for one loop when it has moved by that amount since the last time. For numbers |
| `elapsed(t)` | float | Seconds the timer has counted |
| `reset(t)` | | Sets the timer back to zero |
| `uptime()` | int | Seconds since this script started |

**HVAC**

| | Gives | |
| --- | --- | --- |
| `pid(t, setpoint, value, kp, ti, td)` | float | 0 to 100 %, to bring `value` to `setpoint` |
| `hysteresis(t, value, on, off)` | bool | Turns on at one limit, off at the other. For cooling, `on` is the higher one; for heating, the lower |
| `min_on_off(t, call, minOn, minOff)` | bool | Follows `call`, but stays on and off for at least that many seconds |
| `ramp(t, target, perSecond)` | float | Moves to `target` by at most that much per second |
| `pwm(t, percent, period)` | bool | On for that share of each period, in seconds |
| `smooth(t, value, seconds)` | float | `value` without its quick movements. After a step, 63 % has come through after that many seconds |
| `stale(t, value, seconds)` | bool | True once `value` has not changed for that long |
| `run_hours(seconds, running)` | float | Hours that `running` was true. Counts in a variable: `retain int seconds;` |
| `median(a, b, c)` | same | The middle one of three, so that one wrong sensor is left out |
| `dewpoint(temp, rh)` | float | Dew point in °C, from °C and % |
| `wetbulb(temp, rh)` | float | Wet bulb temperature in °C, from °C and % |
| `enthalpy(temp, rh)` | float | Heat in moist air in kJ/kg, from °C and % |

[How to use them](#hvac-functions) is explained below the lists.

**Numbers.** `abs`, `min`, `max`, `clamp` and `median` give an `int` if all their values are ints.

| | Gives | |
| --- | --- | --- |
| `abs(x)` | same | Without its sign: `abs(-3)` is 3 |
| `min(a, b)` `max(a, b)` | same | The smaller, the larger |
| `clamp(x, low, high)` | same | `x`, kept between two limits |
| `scale(x, inLow, inHigh, outLow, outHigh)` | float | From one range to another, held at the ends. `scale(22, 20, 24, 0, 100)` is 50. A range may run backwards |
| `round(x)` `floor(x)` `ceil(x)` | float | The nearest whole number, the one below, the one above |
| `sqrt(x)` `pow(x, y)` | float | Square root, `x` to the power `y` |
| `exp(x)` `ln(x)` `log10(x)` | float | e to the power `x`, natural logarithm, logarithm to base 10 |
| `sin(x)` `cos(x)` `tan(x)` `atan2(y, x)` | float | Angles in radians. Degrees × 0.0174533 = radians |
| `int(x)` `float(x)` `bool(x)` | | [Change the type](#2-types) |

**Log**

| | |
| --- | --- |
| `print("text", value, …)` | Writes a line to the log in the editor. It adds no spaces: `print("T=", 22.5)` gives `T=22.5`. In a text, write `\"` for a quote. The log keeps the last 512 characters |

### HVAC functions

Where the first value is `t`, the function has to remember something. Give each place a `timer` of its own,
as for `on_delay()`.

```c
input  bool  Enable;
input  float RoomTemp = 22;
input  float Setpoint = 21;
output float Valve "Heating valve, %";
output float FanHours;
config float Kp = 10 "% per degree";
config float Ti = 300 "Seconds";
timer loopMemory;
timer filter;
retain int seconds;

loop() {
  float t = smooth(filter, RoomTemp, 10);
  if (Enable) {
    Valve = pid(loopMemory, Setpoint, t, Kp, Ti, 0);
  } else {
    reset(loopMemory);           // begin again next time
    Valve = 0;
  }
  FanHours = run_hours(seconds, Enable);
}
```

**`pid`**

- `kp` is in % per unit: with 10, a room 1 degree too cold opens the valve by 10 %. **For cooling, make it
  negative**, such as `-10`.
- `ti` is in seconds: the time in which a lasting error adds the same amount again. A longer time is calmer. 0 turns
  this part off.
- `td` is in seconds and is nearly always 0 in HVAC.
- To begin a new control loop, try `kp` 5 to 10 and `ti` 300 for a room, or `kp` 2 to 5 and `ti` 60 to 120 for supply
  air. Then watch the real plant and adjust.
- It does not wind up while the output is at 0 or 100.
- When the plant is off, call `reset(t)` instead of `pid()`, as in the script above.

**The others**

- **`ramp`** begins at 0 after a power-up, which suits a fan speed. For a setpoint, let it jump there first:
  `ramp(t, Target, uptime() < 1 ? 100000 : 0.01)`.
- **`min_on_off`** also waits `minOff` after a power-up. Wire a safety that must stop the machine at once after the
  script, not into `call`.
- **`pwm`** begins each period with the on time. A larger percentage during the off time waits for the next period.
  Use long periods for relays: every period is one switching operation.
- **`stale`** suits a counter or a value with decimals. A good sensor can also stand still, so choose a long
  time, such as 1800.
- **`run_hours`** stays exact for years. Declare `retain int seconds;`, or an array for several machines:
  `run_hours(seconds[i], on[i])`. Set the variable to 0 to start again. A power cut can lose the last 5 minutes,
  because that is how often `retain` is written.
- **`elapsed(t)`** also works with these timers. After `hysteresis` and `min_on_off` it gives the seconds since the last
  change, after `stale` the seconds without a change.
- **The air functions** are for normal air pressure at sea level. At 1500 m, `enthalpy()` reads about 10 % low for warm,
  humid air. Values of `rh` are kept between 0.1 and 100.
- All of them are metric. For °F, convert first: `(f - 32) / 1.8`.

---

## 12. Mistakes and what they mean

The editor marks the place and says what is wrong. The most common ones:

| You wrote | It says | Write |
| --- | --- | --- |
| `Fan = true;` | 'Fan' is not declared | `output bool Fan;` at the top. Check capitals too |
| `n = 5` | expected ';' before } | `n = 5;` The mistake is often at the end of the line above |
| `if (n = 5) { }` | a single = does not compare; write == | `if (n == 5)` |
| `if (n) { }` | this must be true or false; compare the number, such as x != 0 | `if (n != 0)` |
| `n = In;` | this is a float; write int(...) or int(round(...)) to make it an int | `n = int(In);` |
| `x = b;` | this is a bool; write float(...) or use x ? 1 : 0 | `x = b ? 1 : 0;` |
| `In = 5;` | 'In' is an input; a script can only read it | Use a variable or an output |
| `Set = 5;` | 'Set' is a config setting; a script can only read it | Use a variable. Only a person changes a setting |
| `n == 5;` | use a single = to set 'n' | `n = 5;` |
| `x = list;` | 'list' is an array; write list[0] | `x = list[0];` |
| `b = on_delay(n, b, 5);` | on_delay() needs a timer here, declared with: timer t; | `timer wait;` at the top, then `on_delay(wait, b, 5)` |
| `b = changed(x);` | changed() needs the name of an input or a config setting | Keep the old value in a variable and compare |
| `x = run_hours(n, b);` | run_hours() needs a variable here, declared with: retain int seconds; | `retain int seconds;` at the top, then `run_hours(seconds, b)` |
| `timer t2;` | declare a timer at the top of the script, so that it keeps its time | Move it to the top |
| `float a[4];` | declare an array at the top of the script | Move it to the top |
| `delay(1000);` | 'delay' is not declared | Never wait. Use a [timer](#10-time-and-timers) |
| `x = max(1, 2, 3);` | max() has too many values | `max(1, max(2, 3))` |

Mistakes that the editor cannot see:

| What happens | Usual cause |
| --- | --- |
| A timer never finishes, or ends too soon | It is used in two places, or called inside an `if` |
| A calculation gives 0 | Two ints were divided: `1 / 2` is 0. Write `1.0 / 2` |
| A value is back at its start value after a power cut | It is not marked `retain` |
| An output is stuck | Nothing sets it back. Outputs keep their value |
| The script is stopped | See [When a script is stopped](SCRIPT_GUIDE.md#9-when-a-script-is-stopped) |

---

## 13. Limits

**Checked when you save.** A script that is over one of these is refused with a message, and the one that runs
stays as it is.

| | |
| --- | --- |
| Scripts in a program | 32 |
| Script text | 8000 characters in a script, 24000 in all, comments included |
| Slots | 16 inputs; 33 inputs, outputs and settings together |
| Length of a name | 23 characters |
| Names in a script | 160: slots, variables, constants and functions |
| Memory for slots and variables | 1024 values. An array uses one for each place, a timer uses four |
| Length of an array | 1 to 500 |
| Retained values | 500 in all scripts together, copies included |
| Functions | 32 with `start()`, `change()` and `loop()`, each with 8 values at most |
| Texts in quotes | About 2000 characters: `print()` texts and slot notes together |
| Blocks and brackets inside each other | 28 levels; a pair of round brackets counts as two |
| Compiled size | 4096 instructions |

**Checked while it runs.** A script that goes over one of these is
[stopped](SCRIPT_GUIDE.md#9-when-a-script-is-stopped).

| | |
| --- | --- |
| Steps in `start()`, and in `change()` and `loop()` together | 20000 each time. The **Live** tab shows how many it uses |
| Steps of all scripts in one scan | 100000 |
| Functions inside each other | 16 |

**Good to know**

| | |
| --- | --- |
| `print()` log | The last 512 characters |
| `retain` | Written every 5 minutes, if changed |
| Objects and links | 128 and 300 in a program. Each copy of a script is one object |

---

## 14. Differences from Arduino and C

| Arduino or C | Here |
| --- | --- |
| `void setup() { }` `void loop() { }` | `start() { }` `loop() { }` without `void` |
| `delay()` `millis()` | Timers and `dt` |
| `digitalRead()` `analogWrite()` | Wires to input and output objects |
| `Serial.println()` | `print()` |
| `if (n)` with a number | `if (n != 0)` |
| `int n = 2.7;` | `int n = int(2.7);` |
| `int a[3] = {1, 2, 3};` | Fill it in `start()` |
| `static` in a function | Declare the variable at the top |
| `x = n++;` `do … while` `%=` `& \| ^ << >>` `0xFF` | Not available |
| Classes, structs, pointers, text variables, `#include`, `#define` | Not available. `const` replaces `#define` |

---

*Companion docs: [Script Guide](SCRIPT_GUIDE.md) · [Script Functions](SCRIPT_FUNCTIONS.md) · [Script Examples](SCRIPT_EXAMPLES.md) · [Object Guide](OBJECT_GUIDE.md) · [Formula Guide](FORMULA_GUIDE.md)*
