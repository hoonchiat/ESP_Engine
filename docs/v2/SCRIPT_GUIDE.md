# Script Guide

A **script** is a wiresheet object that you write yourself. You decide its inputs, outputs and
settings, and write what it does in a small language that looks like C or Arduino. It needs
ESP_Engine 2.1.0 or later, on the ESP32-S3 or on Windows.

Use ordinary blocks for ordinary logic, because anybody can read them on the sheet. A script is
better for counting, run hours, rotation, step sequences, averages over time, or anything that
would take more than about ten blocks.

1. [Your first script](#1-your-first-script)
2. [The editor](#2-the-editor)
3. [Inputs, outputs and settings](#3-inputs-outputs-and-settings)
4. [start() and loop()](#4-start-and-loop)
5. [Variables, and what is kept](#5-variables-and-what-is-kept)
6. [The language](#6-the-language)
7. [Time and timers](#7-time-and-timers)
8. [Functions](#8-functions)
9. [Use one script many times](#9-use-one-script-many-times)
10. [Examples to copy](#10-examples-to-copy)
11. [Let the AI write it](#11-let-the-ai-write-it)
12. [When a script is stopped](#12-when-a-script-is-stopped)
13. [Limits](#13-limits)
14. [Differences from Arduino](#14-differences-from-arduino)
15. [API](#15-api)

---

## 1. Your first script

![The script editor beside the wiresheet](img/script-editor.png)

1. In the library on the left, under **Scripts**, click **+ New script**. A new object appears on
   the sheet and the editor opens with a small working example.
2. Change the text. This one runs a fan above a temperature limit:

   ```c
   input  bool  Request;
   input  float RoomTemp = 22;
   output bool  Fan;
   config float Limit = 25;

   loop() {
     Fan = Request && RoomTemp > Limit;
   }
   ```
3. Open the **Test** tab under the text. Tick `Request`, type `30` for `RoomTemp`, and press
   **1 s**. `Fan` turns true. Nothing has gone to the controller yet.
4. Press **Save** (Ctrl+S). The script now runs on the controller, and the object on the sheet has
   the ports `Request`, `RoomTemp` and `Fan`. Wire them like those of any other object.
5. Click the object to set `Limit` in the property panel.

---

## 2. The editor

Open it with **Edit script** in the property panel or the right-click menu, or by double-clicking
the object. The wiresheet stays usable beside it. Drag its edge to change the width.

| Part | What it does |
| --- | --- |
| Colours | Words of the language, types, functions, names, numbers and comments each have their own |
| Suggestions | Appear while you type, including your own names. **Enter** or **Tab** accepts, **Esc** closes, **Ctrl+Space** opens them |
| Mistakes | The place is underlined, the line number turns red and the line below the text says what is wrong. **Save** works again when it is corrected |
| **Live** | Values on the controller: beside the lines that set them, and in a list. The `print()` log and the steps used are here too. With several copies, choose which one to watch |
| **Test** | Runs the text in your browser, saved or not. Type the inputs, then let 1 second, 10 seconds, or up to an hour pass at once. The controller and the equipment are not touched |
| **Help** | Every word and function. Click one to insert it |
| **Discard changes** | Back to the text that runs on the controller |
| **Rename** | Changes the script's name. Nothing restarts |
| **Restart** | Starts the script again in every object that uses it |

Keys: **Ctrl+S** save, **Ctrl+/** comment lines in or out, **Tab** and **Shift+Tab** move lines in
or out, **Ctrl+Z** undo in the text.

Text that you have not saved is kept in this browser, also when you close the editor or the page.

**Saving restarts the script**, in every object that uses it. Other objects keep running. Wires stay
where a slot keeps its name and type. Settings, typed inputs and `retain` variables keep their values.
**Undo** on the toolbar brings the previous text back.

---

## 3. Inputs, outputs and settings

Declare each slot at the top of the script: what it is, its type, its name and its start value.

```c
input  float RoomTemp = 22 "Room temperature in C";
output bool  Alarm;
config int   Stages = 2 "Number of stages, 1 to 4";

loop() {
  Alarm = RoomTemp > 30 && Stages > 0;
}
```

| Word | On the wiresheet | In the script |
| --- | --- | --- |
| `input` | A port on the left. Without a wire, type its value in the property panel | Read only |
| `output` | A port on the right | Set it whenever you like. It keeps its value until you change it |
| `config` | A setting in the property panel, **saved with the program**, separate for each object | Read only |

- The types are `bool` (`true` or `false`), `int` (whole number) and `float` (with decimals).
- Without a start value a slot begins at `0` or `false`.
- The text in quotes is optional. It shows up as a note in the property panel.
- On the sheet an `int` is a number like any other. Decimals that arrive at an `int` input are
  cut off.
- Changing a start value in the text affects new objects. Objects that exist keep their setting.
- Every script object also has the output `fault`. See [section 12](#12-when-a-script-is-stopped).

A script reaches the outside world only through its wires. To read a terminal, wire a
`UniversalInput` to it; to publish a value on BACnet, wire it to a `BACnetAV`.

---

## 4. start() and loop()

```c
output int Count;

start() {
  Count = 10;
}

loop() {
  Count = Count + 1;
}
```

- **`start()`** runs once: after power-up, after a save and after **Restart**. You may leave it out.
- **`loop()`** runs once in every scan, normally 20 times a second. Every script needs it.
- Never wait inside `loop()`. It must finish at once, so that the other objects can run. To do
  something later, use a [timer](#7-time-and-timers).

---

## 5. Variables, and what is kept

```c
input  bool  Run;
output float Hours;
config float Installed = 0 "Hours at installation";

retain int   minutes;      // survives a power cut
const  float HOUR = 60;    // never changes
float  seconds;            // kept from one loop to the next
float  history[24];        // 24 values: history[0] to history[23]

loop() {
  float counted = 0;       // exists only in here
  if (Run) seconds += dt;
  if (seconds >= 60) {
    seconds -= 60;
    minutes++;
  }
  counted = minutes / HOUR;
  Hours = Installed + counted;
}
```

| | Kept from one loop to the next | After saving the script | After a restart or power cut |
| --- | --- | --- | --- |
| `config` | yes | kept | kept |
| `retain` | yes | kept, if name and type are the same | kept, see below |
| Other variables at the top, timers, outputs | yes | start again | start again |
| Variables inside `{ }` | no | | |

`retain` values are written to flash at most **every 5 minutes**, and only if they changed. A
restart from the page or the console saves them first. A power cut can lose the last 5 minutes. Use
`retain` for totals and the state of a rotation, not for everything.

A script has at most 500 retained values, and an array can hold 1 to 500 values. Declare arrays
at the top, and fill them in `start()`.

---

## 6. The language

| | |
| --- | --- |
| Arithmetic | `+ - * / %` and `+= -= *= /= ++ --` |
| Compare | `== != < <= > >=` |
| Logic | `&&` and, `\|\|` or, `!` not |
| Choose | `if … else`, `switch … case … default`, `condition ? a : b` |
| Repeat | `for`, `while`, with `break` and `continue` |
| Comments | `// to the end of the line` and `/* … */` |

A few rules prevent common mistakes:

- **A condition must be true or false.** Write `if (n > 0)`, not `if (n)`.
- **`=` sets and `==` compares.** `if (a = b)` is refused.
- **A float does not go into an int by itself.** `int(x)` cuts the decimals off; `int(round(x))`
  rounds. An int goes into a float without help.
- **Dividing two ints gives an int**: `7 / 2` is `3`. Write `7.0 / 2` for `3.5`.
- **Dividing by zero gives 0** and does not stop the script.

**Functions for numbers**

| | |
| --- | --- |
| `min(a, b)` `max(a, b)` `abs(x)` | Smaller, larger, without sign |
| `clamp(x, low, high)` | `x`, kept between two limits |
| `scale(x, inLow, inHigh, outLow, outHigh)` | From one range to another, held at the ends: `scale(T, 20, 24, 0, 100)` |
| `round(x)` `floor(x)` `ceil(x)` | Whole numbers, given as a float |
| `sqrt` `pow(x, y)` `exp` `ln` `log10` | Roots, powers and logarithms |
| `sin` `cos` `tan` `atan2(y, x)` | In radians |

**`print("text", value, …)`** writes a line to the log in the **Live** and **Test** tabs. It adds no
spaces: `print("T=", RoomTemp)` gives `T=22`. The log keeps the last 512 characters, so print
when something happens and not in every loop.

---

## 7. Time and timers

**`dt`** is the time since the last loop, in seconds. Add it up to measure time. Do not count
loops, because the scan period can change.

```c
input  bool Run;
output bool TooLong;
float seconds;

loop() {
  seconds = Run ? seconds + dt : 0;
  TooLong = seconds > 600;
}
```

For most jobs a **timer** is easier. Declare it at the top and use each timer in one place only.
Call it in every loop, not inside an `if`, or it misses changes.

```c
input  bool FlowOK = true;
input  bool Command;
output bool Alarm;
output bool Fan;
output int  Starts;

timer noFlow;
timer runOn;
timer edge;

loop() {
  Alarm = on_delay(noFlow, Command && !FlowOK, 30);
  Fan   = off_delay(runOn, Command, 120);
  if (rising(edge, Command)) Starts++;
}
```

| | |
| --- | --- |
| `on_delay(t, in, seconds)` | True once `in` has been true for that long |
| `off_delay(t, in, seconds)` | True with `in`, and for that long after it goes false |
| `pulse(t, in, seconds)` | True for that long when `in` turns true |
| `every(t, seconds)` | True for one loop, each time that many seconds have passed |
| `rising(t, in)` `falling(t, in)` | True for one loop when `in` turns true, or false |
| `elapsed(t)` | Seconds the timer has counted |
| `reset(t)` | Sets the timer back to zero |
| `uptime()` | Seconds since this script started |

The controller has no clock, so a script does not know the time of day.

---

## 8. Functions

Write your own function for something you need more than once. Give the type of its answer, or
`void` if it has none.

```c
input  float SupplyTemp = 12;
input  float ReturnTemp = 24;
input  float Flow = 0.5 "l/s";
output float Power "kW";

float kW(float flow, float difference) {
  return flow * 4.19 * abs(difference);
}

loop() {
  Power = kW(Flow, ReturnTemp - SupplyTemp);
}
```

---

## 9. Use one script many times

A script is an object type. Once saved, it is in the library under **Scripts**, and you can drag it
onto the sheet as often as you like, or copy and paste its object.

- Each object has its own wires, settings, variables and `retain` values.
- When you save a change, all of them get it.
- To make a different version, create a new script and copy the text.
- Delete a script with the **✕** beside its name, once no object uses it.
- **Backup** and **My Library** groups include the scripts that their objects use. If a different
  script with the same name exists already, the one that comes in gets a new name.

---

## 10. Examples to copy

### Run hours with a service reminder

```c
input  bool  Run "Fan status";
input  bool  ServiceDone;
output float Hours;
output bool  Service;
config float Limit = 2000 "Hours between services";
retain int minutes;
float seconds;

loop() {
  if (ServiceDone) minutes = 0;
  if (Run) seconds += dt;
  if (seconds >= 60) {
    seconds -= 60;
    minutes++;
  }
  Hours = minutes / 60.0;
  Service = Hours >= Limit;
}
```

Count long totals in an `int`, as here. A `float` has about 7 digits: `total += dt / 3600` in every
scan stops growing at about 256 hours, because each step is too small to change it.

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

### Average of the last 15 minutes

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

---

## 11. Let the AI write it

[AI_wiresheet](AI_GUIDE.md) writes and changes scripts too, and wires them. Say that you want a script:

```text
Write a script that counts the run hours of the supply fan and raises a service reminder at 2000 hours. Show the hours on BACnet AV5.
```

```text
Change the LeadLag script so that it changes over after 168 run hours instead of 24.
```

The change is compiled and simulated first. You see the script text, with added and removed lines
marked, and it goes live when you press **Put it live**. Read it before you do.

---

## 12. When a script is stopped

The engine stops a script that makes one of these mistakes while it runs:

- It takes too many steps, for example in a loop that never ends.
- It uses a place outside an array.
- Its functions call each other too deeply.

Then its outputs go to their **start values** and its `fault` output turns true. The object gets a
red outline, and the editor shows the line. The other objects keep running. The script stays stopped until
you save a correction, press **Restart** or restart the controller.

So choose start values that are safe: usually `false` and `0`. For a script that matters, wire
`fault` to an alarm.

A script is not a safety device. Wire freeze protection, smoke and high-pressure cut-outs in
hardware.

---

## 13. Limits

| | |
| --- | --- |
| Scripts in a program | 32 |
| Text | 8000 characters in a script, 24000 in all |
| Slots | 16 inputs; 33 inputs, outputs and settings together |
| Names | 23 characters: letters, digits and `_` |
| Memory for variables | 1024 values, arrays included |
| Steps in one `start()` or `loop()` | 20000. The **Live** tab shows how many it uses |
| Steps of all scripts in one scan | 100000 |
| `int` | −2147483648 to 2147483647 |
| `float` | About 7 digits. [Count long totals in an `int`](#run-hours-with-a-service-reminder) |

---

## 14. Differences from Arduino

- There is no `void` before `start()` and `loop()`, and `setup()` is called `start()`.
- There is no `delay()`, `millis()`, `digitalWrite()` or `Serial`. Use timers, `dt`, wires and `print()`.
- There are no classes, pointers, structs, text variables or `#include`.
- A `config` slot replaces a constant that you would edit in the code.

---

## 15. API

| | |
| --- | --- |
| `GET /api/scripts` | Every script with its slots |
| `GET /api/script?id=N` | Live state of object N: variables, print log, steps used, fault |
| `POST /api/script` | `{"name", "src"}` adds or replaces a script, `"rename"` gives it a new name, `{"name", "delete": true}` removes it. A mistake is answered with 400 and `{"ok": false, "error", "line", "col"}` |

`GET /api/program` and backups hold the scripts as `"scripts": [{"name", "src"}]`, and an object
that uses one has the type `"Script:<name>"`.

---

*Companion docs: [User Guide](USER_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [Formula Guide](FORMULA_GUIDE.md) · [AI User Guide](AI_GUIDE.md) · [README](../../README.md)*
