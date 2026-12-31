# Script Functions

Every built-in function of the [Script Language](SCRIPT_LANGUAGE.md), with a full description and an example. For ESP_Engine
2.1.0 and later.

Each example is a complete script. To try one, click **+ New script** in the library, paste it, and open the **Test**
tab. The table under it says which inputs to set, how long to run, and what you get then: press **1 loop**, or the times under **Jump ahead**, such as
**+10 s**, until they add up. The rows follow
each other: do not start over in between. ESP_Engine's own tests run all of them at a scan period of 50 ms.

| | |
| --- | --- |
| **Time and changes** | [`on_delay`](#on_delay) · [`off_delay`](#off_delay) · [`pulse`](#pulse) · [`every`](#every) · [`rising`](#rising) · [`falling`](#falling) · [`changed`](#changed) · [`elapsed`](#elapsed) · [`reset`](#reset) · [`uptime`](#uptime) |
| **Control** | [`pid`](#pid) · [`hysteresis`](#hysteresis) · [`min_on_off`](#min_on_off) · [`ramp`](#ramp) · [`pwm`](#pwm) |
| **Sensors** | [`smooth`](#smooth) · [`stale`](#stale) · [`median`](#median) · [`run_hours`](#run_hours) |
| **Moist air** | [`dewpoint`](#dewpoint) · [`wetbulb`](#wetbulb) · [`enthalpy`](#enthalpy) |
| **Numbers** | [`abs`](#abs) · [`min`](#min) · [`max`](#max) · [`clamp`](#clamp) · [`scale`](#scale) · [`round`](#round) · [`floor`](#floor) · [`ceil`](#ceil) · [`sqrt`](#sqrt) · [`pow`](#pow) · [`exp`](#exp) · [`ln`](#ln) · [`log10`](#log10) · [`sin`](#sin) · [`cos`](#cos) · [`tan`](#tan) · [`atan2`](#atan2) |
| **Change the type** | [`int`](#int) · [`float`](#float) · [`bool`](#bool) |
| **Log** | [`print`](#print) |

---

## Time and changes

These remember something between loops. Declare a `timer` at the top for each place that uses one, and call them in
every loop, not inside an `if`.

### on_delay

```text
on_delay(timer t, bool in, float seconds)
```

Waits before it says true. The result turns true once `in` has been true without a break for `seconds`. It turns false
at once when `in` turns false, and the waiting then starts again from zero.

Use it for alarms that must not come at once, for a start after a delay, and to ignore short signals.

| | |
| --- | --- |
| `t` | A timer of its own |
| `in` | The condition to watch |
| `seconds` | How long it must stay true. 0 = no delay |
| Gives | bool |

```c
input  bool Command;
input  bool Status;
output bool Alarm;
timer prove;

loop() {
  // the fan is commanded, but gives no status for 10 seconds
  Alarm = on_delay(prove, Command && !Status, 10);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Command = true` | 9 s | `Alarm = false` |
| nothing | 2 s | `Alarm = true` |
| `Status = true` | 1 loop | `Alarm = false` |

- `elapsed(t)` gives the time waited so far.

### off_delay

```text
off_delay(timer t, bool in, float seconds)
```

Holds on after the signal has gone. The result turns true at once with `in`, and stays true for `seconds` after `in` has
turned false. If `in` comes back in that time, the result simply stays true.

Use it for a fan or pump that runs on, or for a light with a motion sensor.

| | |
| --- | --- |
| `t` | A timer of its own |
| `in` | The signal |
| `seconds` | How long the result stays true afterwards |
| Gives | bool |

```c
input  bool Heater;
output bool Fan;
timer runOn;

loop() {
  Fan = off_delay(runOn, Heater, 120);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Heater = true` | 1 loop | `Fan = true` |
| `Heater = false` | 1 min | `Fan = true` |
| nothing | 70 s | `Fan = false` |

- After a power-up the result is false until `in` has been true once.

### pulse

```text
pulse(timer t, bool in, float seconds)
```

Gives one pulse of a fixed length each time `in` turns true. The length does not depend on how long `in` stays true. `in`
must turn false and true again for the next pulse.

Use it for a horn, a flush valve, or a relay that needs an impulse.

| | |
| --- | --- |
| `t` | A timer of its own |
| `in` | The pulse starts when this turns true |
| `seconds` | Length of the pulse |
| Gives | bool |

```c
input  bool Alarm;
output bool Horn;
timer t;

loop() {
  Horn = pulse(t, Alarm, 5);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Alarm = true` | 1 s | `Horn = true` |
| nothing | 5 s | `Horn = false` |
| `Alarm = false` | 1 s | `Horn = false` |
| `Alarm = true` | 1 loop | `Horn = true` |

- If `in` turns true again during a pulse, the pulse starts over.

### every

```text
every(timer t, float seconds)
```

A clock that ticks. The result is true for one loop each time `seconds` have passed, and false in all other loops. The first
tick comes after the first `seconds`, not at once.

Use it to take samples, to change a value step by step, or to print a line now and then.

| | |
| --- | --- |
| `t` | A timer of its own |
| `seconds` | Time between two ticks |
| Gives | bool |

```c
output int Ticks;
timer t;

loop() {
  if (every(t, 60)) Ticks++;
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 59 s | `Ticks = 0` |
| nothing | 2 s | `Ticks = 1` |
| nothing | 10 min | `Ticks = 11` |

- It cannot tick more often than once in a scan.
- It stays exact over a long time, because it carries the remainder to the next tick.

### rising

```text
rising(timer t, bool in)
```

Finds the moment a signal turns on. The result is true for one loop when `in` was false in the last loop and is true now.

Use it to count starts, or to do something once at the press of a button.

| | |
| --- | --- |
| `t` | A timer of its own |
| `in` | The signal |
| Gives | bool |

```c
input  bool Button;
output bool Light;
timer t;

loop() {
  if (rising(t, Button)) Light = !Light;   // each press switches over
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Button = true` | 1 s | `Light = true` |
| `Button = false` | 1 s | `Light = true` |
| `Button = true` | 1 s | `Light = false` |

- If `in` is already true in the first loop after a power-up, that counts as turning on.

### falling

```text
falling(timer t, bool in)
```

Finds the moment a signal turns off. The result is true for one loop when `in` was true in the last loop and is false now.

Use it to count stops, or to act when something ends.

| | |
| --- | --- |
| `t` | A timer of its own |
| `in` | The signal |
| Gives | bool |

```c
input  bool Running;
output int  Stops;
timer t;

loop() {
  if (falling(t, Running)) Stops++;
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Running = true` | 10 s | `Stops = 0` |
| `Running = false` | 10 s | `Stops = 1` |

### changed

```text
changed(Input)   changed(Input, float amount)
```

Tells whether an input or a setting has a new value. With one value, the result is true for one loop after any change. With an
`amount`, it is true for one loop when the input has moved at least that far from where it was the last time.

Use it in `change()` to find out which input it was, or directly in `loop()`.

| | |
| --- | --- |
| `Input` | The name of an `input` or `config`, not a calculation |
| `amount` | For numbers only: ignore smaller movements |
| Gives | bool |

```c
input  float Setpoint = 22;
input  float Room = 22;
output int   NewSetpoints;
output int   RoomMoves;

loop() {
  if (changed(Setpoint)) NewSetpoints++;
  if (changed(Room, 0.5)) RoomMoves++;
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `NewSetpoints = 0`, `RoomMoves = 0` |
| `Setpoint = 21` | 1 s | `NewSetpoints = 1` |
| `Room = 22.3` | 1 s | `RoomMoves = 0` |
| `Room = 22.6` | 1 s | `RoomMoves = 1` |

- The values at the start are not a change.
- It needs no timer.
- More in [React to a change](SCRIPT_LANGUAGE.md#react-to-a-change).

### elapsed

```text
elapsed(timer t)
```

Reads the seconds a timer has counted, without changing it. What is counted depends on the function that uses the timer:
the time waited for `on_delay`, the time since the signal went for `off_delay`, the time since the last tick for
`every`, the time since the last change for `hysteresis` and `min_on_off`, and the time without a change for `stale`.

Use it to show the time that is left.

| | |
| --- | --- |
| `t` | A timer that another function uses |
| Gives | float |

```c
input  bool  Start;
output bool  Ready;
output float Remaining "Seconds";
timer t;

loop() {
  Ready = on_delay(t, Start, 30);
  Remaining = Start ? max(30 - elapsed(t), 0) : 30;
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Start = true` | 10 s | `Ready = false`, `Remaining = 20` |
| nothing | 25 s | `Ready = true`, `Remaining = 0` |

- It gives nothing useful for `rising` and `falling`, which count no time.

### reset

```text
reset(timer t)
```

Sets a timer back to how it was at the start, so the function that uses it begins again. For `pid` this clears the part
that has built up, for `ramp` it goes back to 0, and for `smooth` the next value is taken over at once.

Use it when a machine is switched off, or when an alarm is acknowledged.

| | |
| --- | --- |
| `t` | The timer to set back |
| Gives | nothing |

```c
input  bool Running;
input  bool ServiceDone;
output bool Service;
timer t;

loop() {
  if (ServiceDone) reset(t);
  Service = on_delay(t, Running, 3600);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Running = true` | 61 min | `Service = true` |
| `ServiceDone = true` | 1 loop | `Service = false` |
| `ServiceDone = false` | 30 min | `Service = false` |
| nothing | 31 min | `Service = true` |

- It gives no value, so write it on a line of its own.

### uptime

```text
uptime()
```

Seconds since this script started: since the power-up, or since the script was last saved or restarted.

Use it to hold something back for a while after a power-up.

| | |
| --- | --- |
| Gives | int |

```c
input  bool Fault;
output bool Alarm;

loop() {
  Alarm = Fault && uptime() >= 60;   // no alarms in the first minute
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Fault = true` | 50 s | `Alarm = false` |
| nothing | 20 s | `Alarm = true` |


---

## Control

### pid

```text
pid(timer t, float setpoint, float value, float kp, float ti, float td)
```

Works out how far to open a valve or damper so that a measured value reaches its setpoint and stays there. It adds up three parts:

- **P**, `kp` × the error: acts at once.
- **I**: keeps moving while there is an error, so that none remains. `ti` sets how fast.
- **D**: acts on how fast the value moves. `td` sets how strongly. Leave it at 0 in most HVAC work.

The result is held between 0 and 100, and the I part does not build up while the output is at its end.

| | |
| --- | --- |
| `t` | A timer of its own |
| `setpoint` | The wanted value |
| `value` | The measured value |
| `kp` | % per unit of error. Above 0 for heating, **below 0 for cooling** |
| `ti` | Seconds. Longer = calmer. 0 = no I part |
| `td` | Seconds. 0 = no D part |
| Gives | float, 0 to 100 |

```c
input  bool  Enable = true;
input  float SupplyTemp = 18;
input  float Setpoint = 18;
output float Valve "Heating valve, %";
config float Kp = 4;
config float Ti = 100;
timer t;

loop() {
  if (Enable) {
    Valve = pid(t, Setpoint, SupplyTemp, Kp, Ti, 0);
  } else {
    reset(t);
    Valve = 0;
  }
}
```

| Set | Run | Result |
| --- | --- | --- |
| `SupplyTemp = 13` | 1 loop | `Valve = 20.0` |
| nothing | 100 s | `Valve = 40.0` |
| `SupplyTemp = 18` | 1 s | `Valve = 20.0` |
| `Enable = false` | 1 loop | `Valve = 0` |

- In the table, the error is 5: the P part gives 4 × 5 = 20 % at once, and the I part adds another 20 % in 100 seconds. When the
  error is gone, the P part goes and the I part stays.
- Start with the values in [HVAC functions](SCRIPT_LANGUAGE.md#hvac-functions) and adjust on the real plant.
- If the output swings up and down, make `kp` smaller or `ti` longer.

### hysteresis

```text
hysteresis(timer t, float value, float on, float off)
```

A switch with two limits. It turns on at `on` and off at `off`; in between it stays as it was. That keeps a machine from
switching all the time when the value is close to one limit.

The order of the limits decides the direction: `on` higher than `off` for cooling, `on` lower than `off` for heating.

| | |
| --- | --- |
| `t` | A timer of its own |
| `value` | The measured value |
| `on` | Turns on when `value` reaches this |
| `off` | Turns off when `value` reaches this |
| Gives | bool |

```c
input  float Room = 22;
output bool  Cool;
output bool  Heat;
timer a;
timer b;

loop() {
  Cool = hysteresis(a, Room, 25, 23);
  Heat = hysteresis(b, Room, 19, 21);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Room = 25.5` | 1 s | `Cool = true`, `Heat = false` |
| `Room = 24` | 1 s | `Cool = true` |
| `Room = 22` | 1 s | `Cool = false`, `Heat = false` |
| `Room = 18.5` | 1 s | `Heat = true` |
| `Room = 20` | 1 s | `Heat = true` |
| `Room = 21.5` | 1 s | `Heat = false` |

- Between the limits it is off after a power-up.

### min_on_off

```text
min_on_off(timer t, bool call, float minOn, float minOff)
```

Protects a machine from starting too often. The result follows `call`, but once on it stays on for at least `minOn`, and once
off it stays off for at least `minOff`. A power-up counts as a stop, so it also waits `minOff` then.

Use it for compressors, burners and large motors.

| | |
| --- | --- |
| `t` | A timer of its own |
| `call` | True when the machine is wanted |
| `minOn` | Shortest running time in seconds |
| `minOff` | Shortest pause in seconds |
| Gives | bool |

```c
input  bool Call;
output bool Compressor;
timer t;

loop() {
  Compressor = min_on_off(t, Call, 120, 300);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Call = true` | 290 s | `Compressor = false` |
| nothing | 20 s | `Compressor = true` |
| `Call = false` | 1 min | `Compressor = true` |
| nothing | 1 min | `Compressor = false` |

- **Safeties do not belong in `call`,** because they would have to wait too. Write them after it:
  `Compressor = min_on_off(t, Call, 120, 300) && PressureOK;`

### ramp

```text
ramp(timer t, float target, float perSecond)
```

Follows a target slowly. The result moves toward `target` by at most `perSecond` in each second, up or down, and stops there.

Use it for the soft start of a fan, or to change a setpoint without a jump.

| | |
| --- | --- |
| `t` | A timer of its own |
| `target` | Where to go. It may change at any time |
| `perSecond` | Largest change in one second. 0 = stand still |
| Gives | float |

```c
input  bool  Run;
output float Speed "%";
timer t;

loop() {
  Speed = ramp(t, Run ? 80 : 0, 2);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Run = true` | 10 s | `Speed = 20.0` |
| nothing | 1 min | `Speed = 80.0` |
| `Run = false` | 5 s | `Speed = 70.0` |

- It begins at 0 after a power-up. For a setpoint, let it jump to the target first:
  `ramp(t, Target, uptime() < 1 ? 100000 : 0.01)`.
- For a fan that must stop at once, write `if (!Run) { reset(t); Speed = 0; }` and call `ramp()` in the `else`.

### pwm

```text
pwm(timer t, float percent, float period)
```

Turns a percentage into on and off time. With 25 % and a period of 60 seconds, the result is on for 15 seconds and off for 45, again and again.

Use it to drive an electric heater or a thermal valve with an on/off output.

| | |
| --- | --- |
| `t` | A timer of its own |
| `percent` | 0 = always off, 100 = always on |
| `period` | Length of one on and off cycle in seconds |
| Gives | bool |

```c
input  float Demand "%";
output bool  Heater;
timer t;

loop() {
  Heater = pwm(t, Demand, 60);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Demand = 25` | 10 s | `Heater = true` |
| nothing | 10 s | `Heater = false` |
| nothing | 45 s | `Heater = true` |
| `Demand = 100` | 1 min | `Heater = true` |

- Each period begins with the on time. A larger percentage during the off time waits for the next period.
- Each period is one switching operation. Use a solid-state relay for short periods.


---

## Sensors

### smooth

```text
smooth(timer t, float value, float seconds)
```

Takes the noise out of a measured value. The result follows `value` with a delay: after a step, 63 % has come through after
`seconds`, 95 % after three times as long.

Use it for a pressure or flow that jumps about, before a `pid()` or a comparison.

| | |
| --- | --- |
| `t` | A timer of its own |
| `value` | The measured value |
| `seconds` | Longer = calmer and slower. 0 = off |
| Gives | float |

```c
input  float Pressure = 100;
output float Calm;
timer t;

loop() {
  Calm = smooth(t, Pressure, 10);
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Calm = 100` |
| `Pressure = 200` | 10 s | `Calm = 163` |
| nothing | 20 s | `Calm = 195` |

- It begins at the first value it gets, not at 0.
- Choose it much shorter than the `ti` of a control loop, or the loop will swing.

### stale

```text
stale(timer t, float value, float seconds)
```

Finds a value that no longer moves. The result turns true once `value` has been exactly the same for `seconds`, and false at
the next change.

Use it to watch a counter that another controller sends, or to find a frozen sensor.

| | |
| --- | --- |
| `t` | A timer of its own |
| `value` | The value to watch |
| `seconds` | Allowed time without a change |
| Gives | bool |

```c
input  float Heartbeat "Counts up in the other controller";
output bool  Lost;
timer t;

loop() {
  Lost = stale(t, Heartbeat, 30);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Heartbeat = 1` | 20 s | `Lost = false` |
| `Heartbeat = 2` | 20 s | `Lost = false` |
| nothing | 15 s | `Lost = true` |
| `Heartbeat = 3` | 1 loop | `Lost = false` |

- A good sensor in a quiet room can also stand still. Choose a long time for sensors, such as 7200.

### median

```text
median(a, b, c)
```

The middle one of three values. If one sensor fails, high or low, the result is still one of the two good ones. An average
would be pulled away.

Use it for three sensors that measure the same thing.

| | |
| --- | --- |
| `a, b, c` | Three numbers. The result is an `int` if all three are ints, otherwise a `float` |
| Gives | same type |

```c
input  float T1 = 21;
input  float T2 = 22;
input  float T3 = 23;
output float Middle;

loop() {
  Middle = median(T1, T2, T3);
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Middle = 22` |
| `T3 = 150` | 1 loop | `Middle = 22` |
| `T3 = -40` | 1 loop | `Middle = 21` |

### run_hours

```text
run_hours(retain int seconds, bool running)
```

Counts running time and gives it in hours. It adds whole seconds to a variable of yours. Because that is a `retain int`, the total
survives a power cut and stays exact for years.

Use it for service intervals, and to share the running time between machines.

| | |
| --- | --- |
| `seconds` | Your variable, declared at the top as `retain int seconds;`. A place in an array works too: `n[i]` |
| `running` | True while time should count |
| Gives | float |

```c
input  bool  Status;
input  bool  Clear;
output float Hours;
retain int seconds;

loop() {
  if (Clear) seconds = 0;
  Hours = run_hours(seconds, Status);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Status = true` | 90 min | `Hours = 1.50` |
| `Status = false` | 1 h | `Hours = 1.50` |
| `Status = true`, `Clear = true` | 1 loop | `Hours = 0.00` |

- It takes no timer.
- To begin with the hours a machine already has, add them to the result: `StartHours + run_hours(seconds, Status)`.
- A power cut can lose the last 5 minutes.


---

## Moist air

These use temperatures in °C, relative humidity in %, and normal air pressure at sea level.
For imperial units or another altitude, use the [Psychrometric](OBJECT_GUIDE.md#psychrometric--moist-air) object and wire its
outputs to the script. Below 0 °C the two dew points differ slightly: the object gives the frost point.

### dewpoint

```text
dewpoint(float temp, float rh)
```

The temperature at which water begins to form on a surface in this air.

Use it to keep chilled ceilings, pipes and ducts dry.

| | |
| --- | --- |
| `temp` | Air temperature in °C |
| `rh` | Relative humidity, 0 to 100 % |
| Gives | float, °C |

```c
input  float Room = 24;
input  float RH = 50;
input  float Surface = 16;
output float Dew;
output bool  Wet;

loop() {
  Dew = dewpoint(Room, RH);
  Wet = Surface < Dew + 1;      // 1 degree of safety
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Dew = 12.9`, `Wet = false` |
| `RH = 70` | 1 loop | `Dew = 18.2`, `Wet = true` |
| `RH = 100` | 1 loop | `Dew = 24.0` |

### wetbulb

```text
wetbulb(float temp, float rh)
```

The lowest temperature that water reaches when it evaporates into this air.

Use it for the setpoint of a cooling tower, which cannot cool below the wet bulb temperature, or for evaporative coolers.

| | |
| --- | --- |
| `temp` | Air temperature in °C |
| `rh` | Relative humidity, 0 to 100 % |
| Gives | float, °C |

```c
input  float Outdoor = 30;
input  float RH = 50;
output float WetBulb;
output float TowerSetpoint;

loop() {
  WetBulb = wetbulb(Outdoor, RH);
  TowerSetpoint = max(WetBulb + 4, 18);
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `WetBulb = 22.1`, `TowerSetpoint = 26.1` |
| `Outdoor = 15` | 1 loop | `WetBulb = 9.7`, `TowerSetpoint = 18.0` |

### enthalpy

```text
enthalpy(float temp, float rh)
```

The heat held by the air and its water vapour, for each kilogram of dry air. Of two air streams, the one with the lower enthalpy needs less
cooling, even if it is the warmer one.

Use it to decide on free cooling in a humid climate.

| | |
| --- | --- |
| `temp` | Air temperature in °C |
| `rh` | Relative humidity, 0 to 100 % |
| Gives | float, kJ/kg |

```c
input  float OutTemp = 22;
input  float OutRH = 50;
input  float RetTemp = 24;
input  float RetRH = 50;
output float Outdoor "kJ/kg";
output float Return "kJ/kg";
output bool  UseOutdoorAir;

loop() {
  Outdoor = enthalpy(OutTemp, OutRH);
  Return = enthalpy(RetTemp, RetRH);
  UseOutdoorAir = Outdoor < Return;
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Outdoor = 43`, `Return = 48`, `UseOutdoorAir = true` |
| `OutRH = 90` | 1 loop | `Outdoor = 60`, `UseOutdoorAir = false` |

- For real use, add a margin so that it does not switch back and forth. See
  [Free cooling by enthalpy](SCRIPT_EXAMPLES.md#free-cooling-by-enthalpy).


---

## Numbers

These remember nothing. You can use them anywhere, also inside an `if` or in the middle of a calculation.

### abs

```text
abs(x)
```

`x` without its sign: `abs(-3)` is 3.

Use it for the distance between two values, whichever is larger.

| | |
| --- | --- |
| `x` | A number |
| Gives | same type |

```c
input  float A = 20;
input  float B = 20;
output bool  Different;

loop() {
  Different = abs(A - B) > 2;
}
```

| Set | Run | Result |
| --- | --- | --- |
| `B = 23` | 1 loop | `Different = true` |
| `B = 17` | 1 loop | `Different = true` |
| `B = 21` | 1 loop | `Different = false` |

### min

```text
min(a, b)
```

The smaller of two values. For three, write `min(a, min(b, c))`.

Use it as an upper limit, or to let the lowest demand win.

| | |
| --- | --- |
| `a, b` | Two numbers. The result is an `int` if both are ints |
| Gives | same type |

```c
input  float Demand;
input  float Limit = 80;
output float Speed;

loop() {
  Speed = min(Demand, Limit);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Demand = 50` | 1 loop | `Speed = 50` |
| `Demand = 100` | 1 loop | `Speed = 80` |

### max

```text
max(a, b)
```

The larger of two values. For three, write `max(a, max(b, c))`.

Use it as a lower limit, or to let the highest demand win.

| | |
| --- | --- |
| `a, b` | Two numbers. The result is an `int` if both are ints |
| Gives | same type |

```c
input  float Zone1;
input  float Zone2;
input  float Zone3;
output float Highest;

loop() {
  Highest = max(Zone1, max(Zone2, Zone3));
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Zone1 = 10`, `Zone2 = 60`, `Zone3 = 35` | 1 loop | `Highest = 60` |

### clamp

```text
clamp(x, low, high)
```

Keeps `x` between two limits: below `low` it gives `low`, above `high` it gives `high`.

Use it for setpoints that people or a BMS can change.

| | |
| --- | --- |
| `x` | A number |
| `low, high` | The limits. `low` must be the smaller one |
| Gives | same type |

```c
input  float Wanted = 22;
output float Setpoint;

loop() {
  Setpoint = clamp(Wanted, 18, 26);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Wanted = 23.5` | 1 loop | `Setpoint = 23.5` |
| `Wanted = 40` | 1 loop | `Setpoint = 26` |
| `Wanted = 0` | 1 loop | `Setpoint = 18` |

### scale

```text
scale(x, inLow, inHigh, outLow, outHigh)
```

Moves a value from one range to another in a straight line. At and beyond the ends of the first range, it holds the ends of the second.

Use it for sensor signals, reset schedules, and one demand for two valves.

| | |
| --- | --- |
| `x` | The value |
| `inLow, inHigh` | Its range |
| `outLow, outHigh` | The range of the result. It may run backwards |
| Gives | float |

```c
input  float Signal = 2 "2 to 10 V";
input  float Outdoor = 0;
output float Pressure "0 to 500 Pa";
output float Supply "Warmer water when it is cold";

loop() {
  Pressure = scale(Signal, 2, 10, 0, 500);
  Supply = scale(Outdoor, -10, 20, 70, 30);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Signal = 6`, `Outdoor = 5` | 1 loop | `Pressure = 250`, `Supply = 50` |
| `Signal = 11`, `Outdoor = -20` | 1 loop | `Pressure = 500`, `Supply = 70` |

### round

```text
round(x)
```

The nearest whole number. A half goes away from zero: `round(2.5)` is 3, `round(-2.5)` is -3.

To round to one decimal, multiply first and divide afterwards. For an `int`, write `int(round(x))`.

| | |
| --- | --- |
| `x` | A number |
| Gives | float |

```c
input  float Temp = 21.46;
output float Whole;
output float OneDecimal;

loop() {
  Whole = round(Temp);
  OneDecimal = round(Temp * 10) / 10;
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Whole = 21`, `OneDecimal = 21.5` |
| `Temp = -2.5` | 1 loop | `Whole = -3` |

### floor

```text
floor(x)
```

The whole number at or below `x`: `floor(2.9)` is 2, `floor(-2.1)` is -3.

Use it to count full units, such as complete hours.

| | |
| --- | --- |
| `x` | A number |
| Gives | float |

```c
input  float Seconds;
output float FullHours;

loop() {
  FullHours = floor(Seconds / 3600);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Seconds = 7100` | 1 loop | `FullHours = 1` |
| `Seconds = 7200` | 1 loop | `FullHours = 2` |

### ceil

```text
ceil(x)
```

The whole number at or above `x`: `ceil(2.1)` is 3, `ceil(-2.9)` is -2.

Use it to find how many machines are needed.

| | |
| --- | --- |
| `x` | A number |
| Gives | float |

```c
input  float Load "kW";
output int   Chillers "Each gives 200 kW";

loop() {
  Chillers = int(ceil(Load / 200));
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Load = 200` | 1 loop | `Chillers = 1` |
| `Load = 210` | 1 loop | `Chillers = 2` |
| `Load = 0` | 1 loop | `Chillers = 0` |

### sqrt

```text
sqrt(x)
```

The square root. For a negative number it gives 0.

Use it to get a flow from a differential pressure.

| | |
| --- | --- |
| `x` | A number |
| Gives | float |

```c
input  float Pressure "Pa across the fan inlet";
output float Flow "m3/h";
config float K = 120 "From the fan data sheet";

loop() {
  Flow = K * sqrt(Pressure);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Pressure = 400` | 1 loop | `Flow = 2400` |
| `Pressure = -3` | 1 loop | `Flow = 0` |

### pow

```text
pow(x, y)
```

`x` to the power `y`: `pow(2, 3)` is 8. If the result is not a number or too large, it gives 0.

Use it for the fan laws: power goes with the third power of speed.

| | |
| --- | --- |
| `x, y` | Two numbers |
| Gives | float |

```c
input  float Speed = 100 "%";
output float Power "kW";

loop() {
  Power = 15 * pow(Speed / 100, 3);    // 15 kW at full speed
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Power = 15.0` |
| `Speed = 50` | 1 loop | `Power = 1.9` |

### exp

```text
exp(x)
```

e (2.71828) to the power `x`. If the result is too large, it gives 0.

Use it for growth and decay, such as a tank that cools down.

| | |
| --- | --- |
| `x` | A number |
| Gives | float |

```c
input  float Hours;
output float Tank "Cools from 60 toward 20";

loop() {
  Tank = 20 + 40 * exp(-Hours / 12);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Hours = 0` | 1 loop | `Tank = 60` |
| `Hours = 12` | 1 loop | `Tank = 34.7` |

### ln

```text
ln(x)
```

The natural logarithm, the reverse of `exp()`. For 0 and below it gives 0.

Use it to calculate the temperature of an NTC sensor from its resistance.

| | |
| --- | --- |
| `x` | A number above 0 |
| Gives | float |

```c
input  float Ohms = 10000;
output float Temp;

loop() {
  // NTC 10k at 25 C, B value 3950
  Temp = 1 / (1 / 298.15 + ln(Ohms / 10000) / 3950) - 273.15;
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Temp = 25.0` |
| `Ohms = 5000` | 1 loop | `Temp = 41.5` |

### log10

```text
log10(x)
```

The logarithm to base 10: `log10(1000)` is 3. For 0 and below it gives 0.

Use it for decibels.

| | |
| --- | --- |
| `x` | A number above 0 |
| Gives | float |

```c
input  float Ratio = 1 "Power compared with the reference";
output float Decibels;

loop() {
  Decibels = 10 * log10(Ratio);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Ratio = 100` | 1 loop | `Decibels = 20.0` |
| `Ratio = 2` | 1 loop | `Decibels = 3.0` |

### sin

```text
sin(x)
```

The sine of an angle.

Use it for a test signal that goes up and down smoothly.

| | |
| --- | --- |
| `x` | The angle in radians. Degrees × 0.0174533 = radians |
| Gives | float, -1 to 1 |

```c
output float Test "Between 15 and 25, once a minute";
float seconds;

loop() {
  seconds += dt;
  if (seconds >= 60) seconds -= 60;
  Test = 20 + 5 * sin(seconds / 60 * 6.283185);
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 15 s | `Test = 25.0` |
| nothing | 15 s | `Test = 20.0` |
| nothing | 15 s | `Test = 15.0` |

### cos

```text
cos(x)
```

The cosine of an angle.

Use it for the free area of a butterfly damper at an angle.

| | |
| --- | --- |
| `x` | The angle in radians. Degrees × 0.0174533 = radians |
| Gives | float, -1 to 1 |

```c
input  float Angle "Degrees, 0 = closed";
output float OpenArea "%";

loop() {
  OpenArea = 100 * (1 - cos(Angle * 0.0174533));
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Angle = 0` | 1 loop | `OpenArea = 0` |
| `Angle = 60` | 1 loop | `OpenArea = 50` |
| `Angle = 90` | 1 loop | `OpenArea = 100` |

### tan

```text
tan(x)
```

The tangent of an angle. Close to 90 degrees it becomes very large.

Use it for the height that belongs to an angle and a distance.

| | |
| --- | --- |
| `x` | The angle in radians. Degrees × 0.0174533 = radians |
| Gives | float |

```c
input  float SunAngle = 45 "Degrees above the horizon";
output float Shadow "Metres behind a wall of 3 m";

loop() {
  Shadow = SunAngle > 1 ? 3 / tan(SunAngle * 0.0174533) : 100;
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Shadow = 3.0` |
| `SunAngle = 30` | 1 loop | `Shadow = 5.2` |

### atan2

```text
atan2(y, x)
```

The angle of the direction that goes `x` to the right and `y` up, in radians. Multiply by 57.29578 for degrees.

Use it to get a wind direction from two sensors.

| | |
| --- | --- |
| `y` | The part upward, or north |
| `x` | The part to the right, or east |
| Gives | float, -3.1416 to 3.1416 |

```c
input  float North;
input  float East = 1;
output float Degrees;

loop() {
  Degrees = atan2(North, East) * 57.29578;
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Degrees = 0` |
| `North = 1` | 1 loop | `Degrees = 45.0` |
| `North = 1`, `East = 0` | 1 loop | `Degrees = 90.0` |

- Mind the order: `y` comes first.


---

## Change the type

### int

```text
int(x)
```

Makes an `int`. The decimals are cut off, not rounded: `int(2.9)` is 2, `int(-2.9)` is -2. `true` becomes 1 and `false` 0.

Use it wherever a `float` has to go into an `int`, or as a place in an array.

| | |
| --- | --- |
| `x` | A `float`, `int` or `bool` |
| Gives | int |

```c
input  float Value = 2.9;
input  bool  Pump1;
input  bool  Pump2;
output int   Cut;
output int   Rounded;
output int   Running;

loop() {
  Cut = int(Value);
  Rounded = int(round(Value));
  Running = int(Pump1) + int(Pump2);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Pump2 = true` | 1 loop | `Cut = 2`, `Rounded = 3`, `Running = 1` |

### float

```text
float(x)
```

Makes a `float`. `true` becomes 1.0 and `false` 0.0.

Use it to divide two ints without losing the decimals. An `int` goes into a `float` variable by itself.

| | |
| --- | --- |
| `x` | An `int`, `float` or `bool` |
| Gives | float |

```c
input  int   Good = 1;
input  int   All = 4;
output float Wrong;
output float Right;

loop() {
  Wrong = Good / All;           // two ints: the decimals are lost
  Right = float(Good) / All;
}
```

| Set | Run | Result |
| --- | --- | --- |
| nothing | 1 loop | `Wrong = 0`, `Right = 0.25` |

### bool

```text
bool(x)
```

Makes a `bool`: 0 becomes `false`, every other number `true`.

Use it for a number from a BMS that means on or off.

| | |
| --- | --- |
| `x` | A number |
| Gives | bool |

```c
input  float Command "0 = off, 1 = on";
output bool  Pump;

loop() {
  Pump = bool(Command);
}
```

| Set | Run | Result |
| --- | --- | --- |
| `Command = 1` | 1 loop | `Pump = true` |
| `Command = 0` | 1 loop | `Pump = false` |

- `Command > 0.5` is often the better choice, because a small wrong value then counts as off.


---

## Log

### print

```text
print("text", value, ...)
```

Writes a line to the log. You see it in the editor, in the **Live** tab for the object that runs and in the **Test** tab while you
try the script. It is for you while you build and look for mistakes; nothing is saved.

| | |
| --- | --- |
| `"text"` | Any text in quotes |
| `value` | A variable or calculation of any type. Texts and values can follow each other in any order |
| Gives | nothing |

```c
input  float Room = 22.5;
input  bool  Fan;

change() {
  print("room=", Room, " fan=", Fan);
}

loop() {
}
```

| Set | Run |
| --- | --- |
| nothing | 1 loop |
| `Room = 23.25` | 1 loop |
| `Fan = true` | 1 loop |

The log then shows:

```text
room=23.25 fan=false
room=23.25 fan=true
```

- It adds no spaces. Put them in the text.
- Do not print in every loop: 20 lines a second push everything else out. Use `every()`, `changed()` or `rising()`.
- The log keeps the last 512 characters.

---

*Companion docs: [Script Guide](SCRIPT_GUIDE.md) · [Script Language](SCRIPT_LANGUAGE.md) · [Script Examples](SCRIPT_EXAMPLES.md) · [Object Guide](OBJECT_GUIDE.md)*
