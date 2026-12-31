# Script Examples

Twenty-five scripts to copy, for the [script object](SCRIPT_GUIDE.md). Each one is compiled and run in a simulation by
ESP_Engine's own tests. They have not been tried on real equipment, so check the settings and try each
one before you rely on it.

**To use one:** click **+ New script** in the library, replace the text with the example, and try it in the
**Test** tab with the values under *Try it*. Then press **Save** and wire its ports.
New to scripts? Start with the [Script Guide](SCRIPT_GUIDE.md). Every word is explained in the
[Script Language](SCRIPT_LANGUAGE.md), and every function in [Script Functions](SCRIPT_FUNCTIONS.md).

| Control | Counting | Equipment | Alarms and signals |
| --- | --- | --- | --- |
| [Thermostat](#thermostat-with-a-dead-band) | [Run hours](#run-hours-with-a-service-reminder) | [Compressor protection](#compressor-with-minimum-on-and-off-times) | [Four alarms, first-out](#four-alarms-with-horn-and-first-out) |
| [Heating curve](#heating-curve-from-a-table) | [Energy from pulses](#energy-meter-from-pulses) | [Two pumps, lead/lag](#two-pumps-in-leadlag) | [Sensors that work](#average-of-the-sensors-that-work) |
| [Boiler stages](#boiler-stages-with-delays) | [Average over 15 minutes](#average-of-the-last-15-minutes) | [Three pumps, equal hours](#three-pumps-with-equal-run-hours) | [Three sensors, one value](#three-sensors-one-good-value) |
| [Trim and respond](#pressure-reset-trim-and-respond) | | [Start sequence](#a-start-sequence) | [Lost communication](#lost-communication) |
| [Free cooling by enthalpy](#free-cooling-by-enthalpy) | | [Defrost](#cold-room-defrost) | [Highest demand](#highest-of-four-zone-demands) |
| [Heater on an on/off output](#heater-on-an-onoff-output) | | [Open/close valve](#valve-with-an-open-and-a-close-output) | [Daily times](#daily-times-from-a-midnight-signal) |
| [The last setpoint wins](#the-last-setpoint-wins) | | [Pump exercise](#weekly-pump-exercise) | |
| [Heating and cooling PID](#heating-and-cooling-valve-with-pid) | | | |
| [Chilled ceiling](#chilled-ceiling-above-the-dew-point) | | | |

---

## Control

### Thermostat with a dead band

Cooling starts above one temperature and stops below another. In between, it stays as it is, because
an output keeps its value until the script changes it.

```c
input  float Room = 22;
output bool  Cool;
config float On = 24 "Start above";
config float Off = 22.5 "Stop below";

loop() {
  if (Room > On) Cool = true;
  if (Room < Off) Cool = false;
}
```

*Try it:* `Room` 25: on. 23: still on. 22: off. 23: still off.

### Heating curve from a table

Gives a supply temperature for each outdoor temperature, on straight lines between five points.
Shows arrays and a function. `scale()` holds at its ends.

```c
input  float Outdoor = 5;
output float Supply;
config float Shift = 0 "Moves the whole curve up or down";
float x[5];
float y[5];

start() {
  x[0] = -10; y[0] = 65;
  x[1] = 0;   y[1] = 55;
  x[2] = 5;   y[2] = 48;
  x[3] = 10;  y[3] = 40;
  x[4] = 20;  y[4] = 25;
}

float curve(float t) {
  for (int i = 1; i < 5; i++) {
    if (t <= x[i]) return scale(t, x[i - 1], x[i], y[i - 1], y[i]);
  }
  return y[4];
}

loop() {
  Supply = curve(Outdoor) + Shift;
}
```

*Try it:* `Outdoor` -20: 65. 2.5: 51.5. 30: 25.

### Boiler stages with delays

Adds a stage when the water stays too cold, and drops one when it stays too warm.

```c
input  bool  Enable;
input  float Supply = 60;
input  float Setpoint = 60;
output bool  Stage1;
output bool  Stage2;
output bool  Stage3;
config float Band = 3 "Allowed above and below the setpoint";
config float AddAfter = 300 "Seconds too cold";
config float DropAfter = 120 "Seconds too warm";
int   stages;
timer cold;
timer warm;

loop() {
  if (on_delay(cold, Enable && Supply < Setpoint - Band, AddAfter)) {
    stages = min(stages + 1, 3);
    reset(cold);
  }
  if (on_delay(warm, Supply > Setpoint + Band, DropAfter)) {
    stages = max(stages - 1, 0);
    reset(warm);
  }
  if (!Enable) stages = 0;
  Stage1 = stages >= 1;
  Stage2 = stages >= 2;
  Stage3 = stages >= 3;
}
```

*Try it:* `Enable` on, `Supply` 50, and run 10 minutes: two stages. `Supply` 65 and 2 minutes: one stage.

### Pressure reset, trim and respond

Lowers the duct pressure setpoint slowly, and raises it when enough zones ask for more air.

```c
input  int   Requests "Zones that ask for more";
output float Setpoint "Pa";
config float Lowest = 100;
config float Highest = 400;
config float Trim = 10 "Down in each step";
config float Respond = 15 "Up for each request";
config int   Ignore = 2 "Requests to ignore";
config float Period = 120 "Seconds in a step";
timer step;

start() {
  Setpoint = (Lowest + Highest) / 2;
}

loop() {
  if (every(step, Period)) {
    if (Requests > Ignore) Setpoint += min(Respond * (Requests - Ignore), 3 * Respond);
    else Setpoint -= Trim;
    Setpoint = clamp(Setpoint, Lowest, Highest);
  }
}
```

*Try it:* it starts at 250. After 2 minutes without requests: 240. With `Requests` 4 and 2 more minutes: 270.

### Free cooling by enthalpy

Allows outdoor air when it holds less heat than the return air, humidity included.

```c
input  float OutTemp = 20;
input  float OutRH = 50;
input  float RetTemp = 24;
input  float RetRH = 50;
output bool  FreeCooling;
output float OutEnthalpy "kJ/kg";
output float RetEnthalpy "kJ/kg";
config float Margin = 2 "kJ/kg needed to switch";

loop() {
  OutEnthalpy = enthalpy(OutTemp, OutRH);
  RetEnthalpy = enthalpy(RetTemp, RetRH);
  if (OutEnthalpy < RetEnthalpy - Margin) FreeCooling = true;
  if (OutEnthalpy > RetEnthalpy) FreeCooling = false;
}
```

Without a script, or in °F: two [Psychrometric](OBJECT_GUIDE.md#psychrometric--moist-air) objects and a `Hysteresis` do the same.

*Try it:* the start values allow it. `OutTemp` 23 with `OutRH` 90 does not, although it is cooler
outside.

### Heater on an on/off output

Turns a demand of 0 to 100 % into on and off time. At 25 % and a period of 60 seconds, the heater is
on for 15 seconds of each minute. For a solid-state relay, not for a mechanical contactor.

```c
input  float Demand "0 to 100 %";
output bool  Heater;
config float Period = 60 "Seconds";
timer t;

loop() {
  Heater = pwm(t, Demand, Period);
}
```

*Try it:* `Demand` 25. After 10 seconds it is on, after 20 seconds it is off.

### Heating and cooling valve with PID

One room sensor, two valves. A dead zone between the two setpoints keeps them from working against each other.

```c
input  bool  Enable = true;
input  float Room = 22;
input  float Setpoint = 22;
output float Heating "%";
output float Cooling "%";
config float DeadZone = 1 "Degrees between heating and cooling";
config float Kp = 10 "% per degree";
config float Ti = 300 "Seconds";
timer heat;
timer cool;

loop() {
  if (Enable) {
    Heating = pid(heat, Setpoint - DeadZone / 2, Room, Kp, Ti, 0);
    Cooling = pid(cool, Setpoint + DeadZone / 2, Room, -Kp, Ti, 0);   // negative: cooling
  } else {
    reset(heat);
    reset(cool);
    Heating = 0;
    Cooling = 0;
  }
}
```

*Try it:* `Room` 20.5: `Heating` starts at 10 % and rises. `Room` 25: `Cooling` starts at 25 %, and `Heating` closes.

### Chilled ceiling above the dew point

Keeps the chilled water warm enough that the ceiling stays dry, and closes the valve if it gets too close.

```c
input  float Room = 24;
input  float RH = 50 "%";
input  float Water = 16 "Supply temperature";
input  float Wanted = 16 "Wanted supply temperature";
output float Setpoint "For the mixing valve";
output float Dew "Dew point";
output bool  Close "Too close to the dew point";
config float Margin = 2 "Degrees above the dew point";
timer t;

loop() {
  Dew = dewpoint(Room, RH);
  Setpoint = max(Wanted, Dew + Margin);
  Close = hysteresis(t, Water - Dew, 1, Margin);   // on at 1 degree, off at Margin
}
```

*Try it:* the start values give a dew point of 12.9. `RH` 70: it is 18.2, the setpoint rises to 20.2 and `Close`
turns on.

### The last setpoint wins

A room panel and the BMS can both change the setpoint. Whichever changed last is used. Shows
`change()` and `changed()`.

```c
input  float Panel = 22 "From the room panel";
input  float Bms = 22 "From the BMS";
output float Setpoint;
output int   Source "1 panel, 2 BMS, 0 neither yet";
config float Lowest = 18;
config float Highest = 26;
retain float chosen = 22;
retain int   source;

change() {
  if (changed(Panel)) {
    chosen = Panel;
    source = 1;
  }
  if (changed(Bms)) {      // if both change in one scan, the BMS wins
    chosen = Bms;
    source = 2;
  }
  print("setpoint ", chosen, " from ", source);
}

loop() {
  Setpoint = clamp(chosen, Lowest, Highest);
  Source = source;
}
```

If the panel sends a measured value that never stands still, write `changed(Panel, 0.2)`.

*Try it:* `Panel` 24: the setpoint is 24, from 1. `Bms` 21: it is 21, from 2. `Panel` 23: 23, from 1.

---

## Counting

### Run hours with a service reminder

Shows `run_hours()`. It counts whole seconds in a `retain int`.

```c
input  bool  Run "Fan status";
input  bool  ServiceDone;
output float Hours;
output bool  Service;
config float Limit = 2000 "Hours between services";
retain int seconds;

loop() {
  if (ServiceDone) seconds = 0;
  Hours = run_hours(seconds, Run);
  Service = Hours >= Limit;
}
```

Do not add up hours yourself in a `float`. It has about 7 digits, so `total += dt / 3600` in every scan stops growing at about 256 hours,
because each step is too small to change it.

*Try it:* `Limit` 1, `Run` on, and run 1 hour: `Service` turns true.

### Energy meter from pulses

Each pulse must last longer than one scan, and so must the gap after it.

```c
input  bool  Pulse;
output float KWh;
output float KW;
config float PulsesPerKWh = 10;
retain int   pulses;
timer edge;
float since;
bool  known;               // the time since the last pulse is known

loop() {
  since += dt;
  if (rising(edge, Pulse)) {
    pulses++;
    if (known) KW = 3600 / (PulsesPerKWh * since);
    since = 0;
    known = true;
  }
  if (since > 900) {       // 15 minutes without a pulse
    KW = 0;
    known = false;
  }
  KWh = pulses / PulsesPerKWh;
}
```

*Try it:* two pulses 36 seconds apart give 0.2 kWh and 10 kW.

### Average of the last 15 minutes

Takes a value every minute and keeps the last 15.

```c
input  float In;
output float Average;
float samples[15];
int   next;
timer minute;

start() {
  for (int i = 0; i < 15; i++) samples[i] = In;
  Average = In;
}

loop() {
  if (every(minute, 60)) {
    samples[next] = In;
    next = (next + 1) % 15;
    float sum = 0;
    for (int i = 0; i < 15; i++) sum += samples[i];
    Average = sum / 15;
  }
}
```

*Try it:* let `In` start at 10, then type 25. The average rises over 15 minutes.

---

## Equipment

### Compressor with minimum on and off times

```c
input  bool  Call;
output bool  Run;
output bool  Waiting "Would like to change, but may not yet";
config float MinOn = 180 "Seconds";
config float MinOff = 180 "Seconds, also after a power-up";
timer t;

loop() {
  Run = min_on_off(t, Call, MinOn, MinOff);
  Waiting = Call != Run;
}
```

Wire a safety that must stop the compressor at once after this script, not into `Call`.

*Try it:* `Call` on: it waits 3 minutes, then runs. `Call` off: it runs on until 3 minutes have passed.

### Two pumps in lead/lag

Changes over after a number of run hours, and starts the other pump if one fails.

```c
input  bool  Request;
input  bool  Status1 = true "Pump 1 runs";
input  bool  Status2 = true "Pump 2 runs";
input  bool  Reset;
output bool  Pump1;
output bool  Pump2;
output bool  Alarm;
config float Hours = 168 "Change over after";
config float ProveTime = 15 "Seconds for a pump to start";

retain bool  second;       // pump 2 leads
retain int   minutes;      // since the last change-over
float seconds;
bool  failed1;
bool  failed2;
timer prove1;
timer prove2;

loop() {
  if (Reset) {
    failed1 = false;
    failed2 = false;
  }
  if (on_delay(prove1, Pump1 && !Status1, ProveTime)) failed1 = true;
  if (on_delay(prove2, Pump2 && !Status2, ProveTime)) failed2 = true;

  if (Request) seconds += dt;
  if (seconds >= 60) {
    seconds -= 60;
    minutes++;
  }
  if (minutes >= Hours * 60) {
    minutes = 0;
    second = !second;
  }

  bool use2 = second;
  if (failed1) use2 = true;
  else if (failed2) use2 = false;

  Pump1 = Request && !use2 && !failed1;
  Pump2 = Request && use2 && !failed2;
  Alarm = failed1 || failed2;
}
```

*Try it:* `Hours` 1, `Request` on, and run 1 hour: pump 2 takes over. Untick `Status2` and wait
15 seconds: pump 1 comes back, with an alarm.

### Three pumps with equal run hours

Runs as many pumps as needed. It always starts the one with the fewest hours and stops the one with
the most.

```c
input  int  Need "Pumps to run, 0 to 3";
output bool Pump1;
output bool Pump2;
output bool Pump3;
config float StepDelay = 10 "Seconds between changes";
retain int seconds[3];
bool  on[3];
timer step;

loop() {
  int need = clamp(Need, 0, 3);
  int running = 0;
  for (int i = 0; i < 3; i++) if (on[i]) running++;

  if (on_delay(step, running != need, StepDelay)) {
    reset(step);
    bool stop = running > need;
    int pick = -1;
    for (int i = 0; i < 3; i++) {
      if (on[i] != stop) continue;               // not one of those to choose from
      if (pick < 0) pick = i;
      else if (stop ? seconds[i] > seconds[pick] : seconds[i] < seconds[pick]) pick = i;
    }
    if (pick >= 0) on[pick] = !on[pick];
  }

  for (int i = 0; i < 3; i++) run_hours(seconds[i], on[i]);
  Pump1 = on[0];
  Pump2 = on[1];
  Pump3 = on[2];
}
```

*Try it:* `Need` 1: pump 1. After 10 minutes set `Need` 0, wait 10 seconds and set 1 again: pump 2.

### A start sequence

Damper, then fan, then heating. A sequence is a number that says which step it is in.

```c
input  bool  Request;
input  bool  DamperOpen;
input  bool  FanStatus;
output bool  Damper;
output bool  Fan;
output bool  HeatAllowed;
output int   Step;
config float FanRunOn = 120 "Seconds the fan runs on";
timer runOn;

loop() {
  switch (Step) {
    case 0:                                  // off
      if (Request) Step = 1;
      break;
    case 1:                                  // open the damper
      if (!Request) Step = 0;
      else if (DamperOpen) Step = 2;
      break;
    case 2:                                  // run
      if (!Request) Step = 3;
      break;
    case 3:                                  // cool the heater down
      if (Request) Step = 2;
      break;
  }
  if (on_delay(runOn, Step == 3, FanRunOn)) Step = 0;

  Damper = Step > 0;
  Fan = Step >= 2;
  HeatAllowed = Step == 2 && FanStatus;
}
```

*Try it:* `Request` on: the damper opens. `DamperOpen` on: the fan starts. `FanStatus` on: heating is allowed.
`Request` off: the fan runs on for 2 minutes.

### Cold room defrost

Defrosts every few hours until the coil is warm, then lets it drip.

```c
input  bool  Request;
input  float Coil = -8 "Coil temperature";
output bool  Compressor;
output bool  Fan;
output bool  Heater;
output int   Step "0 cooling, 1 defrost, 2 drip";
config float Interval = 6 "Hours between defrosts";
config float EndTemp = 8 "Coil temperature that ends it";
config float MaxTime = 20 "Minutes at most";
config float Drip = 120 "Seconds";
float t;                   // seconds in this step

void go(int next) {
  Step = next;
  t = 0;
}

loop() {
  t += dt;
  switch (Step) {
    case 0:
      if (t >= Interval * 3600) go(1);
      break;
    case 1:
      if (Coil >= EndTemp || t >= MaxTime * 60) go(2);
      break;
    case 2:
      if (t >= Drip) go(0);
      break;
  }
  Compressor = Step == 0 && Request;
  Fan = Compressor;
  Heater = Step == 1;
}
```

The heater needs its own high-temperature cut-out in hardware.

*Try it:* `Interval` 1, `Request` on, and run 1 hour: the heater comes on. `Coil` 10: it stops, and cooling
starts again after 2 minutes.

### Valve with an open and a close output

For an actuator that runs open or closed and does not report its position. The script estimates the
position from the running time, and finds the end again whenever the valve is fully open or closed.

```c
input  float Demand "0 to 100 %";
output bool  Open;
output bool  Close;
output float Position "Estimate in %";
config float Travel = 120 "Seconds from closed to open";
config float Band = 2 "Do not move for less than this, in %";
bool  homed;               // the position is known
timer home;
timer atClosed;
timer atOpen;

loop() {
  if (!homed) {            // after a power-up: close first
    Open = false;
    Close = true;
    Position = 0;
    if (on_delay(home, true, Travel * 1.2)) homed = true;
    return;
  }
  float step = 100 * dt / Travel;
  if (Open) Position += step;
  if (Close) Position -= step;
  Position = clamp(Position, 0, 100);

  bool closedDone = on_delay(atClosed, Demand <= 0, Travel * 1.2);
  bool openDone = on_delay(atOpen, Demand >= 100, Travel * 1.2);
  if (Demand <= 0) {
    Open = false;
    Close = !closedDone;
  } else if (Demand >= 100) {
    Close = false;
    Open = !openDone;
  } else {
    float error = Demand - Position;
    Open = error > (Open ? 0 : Band);
    Close = error < (Close ? 0 : -Band);
  }
}
```

*Try it:* `Demand` 50. It closes for 144 seconds, then opens for 60 seconds.

### Weekly pump exercise

Runs a pump for two minutes when it has stood still for a week, so that it does not seize.

```c
input  bool  Request;
output bool  Pump;
output bool  Exercising;
config float Days = 7;
config float RunTime = 120 "Seconds";
retain int idle;           // minutes without running
float seconds;
timer run;

loop() {
  bool due = idle >= Days * 1440;
  Exercising = pulse(run, due, RunTime);
  Pump = Request || Exercising;
  if (Pump) idle = 0;

  seconds += dt;
  if (seconds >= 60) {
    seconds -= 60;
    if (!Pump) idle++;
  }
}
```

*Try it:* `Days` 0.02, which is about half an hour.

---

## Alarms and signals

### Four alarms with horn and first-out

The horn sounds for each new alarm until somebody acknowledges it. `First` says which one came first.

```c
input  bool A1;
input  bool A2;
input  bool A3;
input  bool A4;
input  bool Ack "Silences the horn";
output bool Alarm;
output bool Horn;
output int  First "Number of the first alarm, 0 for none";
bool  a[4];
timer edge[4];             // one timer for each alarm

loop() {
  a[0] = A1; a[1] = A2; a[2] = A3; a[3] = A4;
  Alarm = false;
  for (int i = 0; i < 4; i++) {
    if (rising(edge[i], a[i])) {
      Horn = true;
      if (First == 0) First = i + 1;
      print("alarm ", i + 1);
    }
    if (a[i]) Alarm = true;
  }
  if (Ack) Horn = false;
  if (Ack && !Alarm) First = 0;
}
```

*Try it:* tick `A3`, then `A1`: `First` stays 3. Tick `Ack`: the horn stops.

### Average of the sensors that work

Leaves out a sensor that is outside the possible range. If all three fail, it holds the last value.

```c
input  float T1 = 20;
input  float T2 = 20;
input  float T3 = 20;
output float Average = 20;
output int   Working;
output bool  SensorAlarm;
config float Lowest = -20 "Below this, a sensor has failed";
config float Highest = 60 "Above this, a sensor has failed";
float sum;

void add(float t) {
  if (t < Lowest || t > Highest) return;
  sum += t;
  Working++;
}

loop() {
  sum = 0;
  Working = 0;
  add(T1);
  add(T2);
  add(T3);
  if (Working > 0) Average = sum / Working;
  SensorAlarm = Working < 3;
}
```

*Try it:* `T1` 21, `T2` 23, `T3` 150: the average is 22, with an alarm.

### Three sensors, one good value

Uses the middle one of three sensors, so a single wrong one does no harm, and smooths it. Reports a sensor
that is far from the others or has not moved for a long time.

```c
input  float T1 = 20;
input  float T2 = 20;
input  float T3 = 20;
output float Value = 20;
output int   Check "Sensor to look at, 0 = none";
config float Difference = 3 "Allowed distance from the middle one";
config float Frozen = 7200 "Seconds without any change";
timer filter;
timer still[3];
float s[3];

loop() {
  s[0] = T1;
  s[1] = T2;
  s[2] = T3;
  float middle = median(T1, T2, T3);
  Value = smooth(filter, middle, 30);
  Check = 0;
  for (int i = 0; i < 3; i++) {
    bool frozen = stale(still[i], s[i], Frozen);
    if (frozen || abs(s[i] - middle) > Difference) Check = i + 1;
  }
}
```

*Try it:* `T1` 21, `T2` 85, `T3` 22: `Value` goes to 22, and `Check` is 2.

### Lost communication

The BMS writes a number that keeps changing, for example to a `BACnetAV`. If it stops changing, use a
safe setpoint.

```c
input  float Heartbeat "Changes at least once a minute";
input  float BmsSetpoint = 22;
output float Setpoint = 22;
output bool  Online;
config float Timeout = 180 "Seconds";
config float SafeSetpoint = 23;
float last;
float since = 1000000;     // offline until the first change

loop() {
  since += dt;
  if (Heartbeat != last) {
    last = Heartbeat;
    since = 0;
  }
  Online = since < Timeout;
  Setpoint = Online ? BmsSetpoint : SafeSetpoint;
}
```

*Try it:* change `Heartbeat`: online. Run 10 minutes: offline, with setpoint 23.

### Highest of four zone demands

```c
input  float Zone1;
input  float Zone2;
input  float Zone3;
input  float Zone4;
output float Highest;
output int   Zone "Number of that zone";
float z[4];

loop() {
  z[0] = Zone1; z[1] = Zone2; z[2] = Zone3; z[3] = Zone4;
  int best = 0;
  for (int i = 1; i < 4; i++) {
    if (z[i] > z[best]) best = i;
  }
  Highest = z[best];
  Zone = best + 1;
}
```

*Try it:* `Zone3` 40: `Highest` is 40 and `Zone` is 3.

### Daily times from a midnight signal

The controller has no clock. If the BMS gives a short true signal at midnight, a script can count the time of
day from there. Until the first signal, and if one is missing, `ClockOK` is false and the space counts
as occupied.

```c
input  bool  Midnight;
output bool  Occupied = true;
output bool  ClockOK;
output float Hour "Hour of the day, 7.5 = 07:30";
config float From = 7;
config float To = 18.5;
int   minute;
float seconds;
timer edge;

loop() {
  seconds += dt;
  if (seconds >= 60) {
    seconds -= 60;
    minute++;
  }
  if (rising(edge, Midnight)) {
    minute = 0;
    seconds = 0;
    ClockOK = true;
  }
  if (minute > 1450) ClockOK = false;      // no signal for more than 24 hours
  Hour = minute / 60.0;
  Occupied = !ClockOK || Hour >= From && Hour < To;
}
```

*Try it:* tick `Midnight`, then run 6 hours: not occupied. Two more hours: occupied.

---

*Companion docs: [Script Guide](SCRIPT_GUIDE.md) · [Script Language](SCRIPT_LANGUAGE.md) · [Object Guide](OBJECT_GUIDE.md) · [AI User Guide](AI_GUIDE.md)*
