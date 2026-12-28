# Script Guide

A **script** is a wiresheet object that you write yourself. You decide its inputs, outputs and
settings, and write what it does in a small language that looks like C or Arduino. It needs
ESP_Engine 2.1.0 or later, on the ESP32-S3 or on Windows.

This guide shows how to use scripts. There are three companions:

- **[Script Examples](SCRIPT_EXAMPLES.md)**: 25 scripts to copy, from a thermostat to pump rotation.
- **[Script Functions](SCRIPT_FUNCTIONS.md)**: every built-in function, with a full description and an example.
- **[Script Language](SCRIPT_LANGUAGE.md)**: every word, function, limit and error message.

**Blocks or a script?** Use ordinary blocks for ordinary logic, because anybody can read them on the
sheet. A script is better for counting, run hours, rotation, step sequences, averages over time, or
anything that would take more than about ten blocks.

1. [Your first script](#1-your-first-script)
2. [The editor](#2-the-editor)
3. [Build one step by step](#3-build-one-step-by-step)
4. [Wire it up](#4-wire-it-up)
5. [Test it before it runs](#5-test-it-before-it-runs)
6. [Watch it and find a fault](#6-watch-it-and-find-a-fault)
7. [What is kept, and when](#7-what-is-kept-and-when)
8. [Use one script many times](#8-use-one-script-many-times)
9. [When a script is stopped](#9-when-a-script-is-stopped)
10. [Let the AI write it](#10-let-the-ai-write-it)
11. [Questions and answers](#11-questions-and-answers)
12. [API](#12-api)

---

## 1. Your first script

![The script editor beside the wiresheet, with the tabs Live, Test, AI and Help](img/script-editor.png)

1. In the library on the left, under **Scripts**, click **+ New script**. A new object appears on
   the sheet and the editor opens with a small working example.
2. Replace the text. This one runs a fan above a temperature limit:

   ```c
   input  bool  Request;
   input  float RoomTemp = 22;
   output bool  Fan;
   config float Limit = 25;

   loop() {
     Fan = Request && RoomTemp > Limit;
   }
   ```
3. Open the **Test** tab under the text. Press **1 s**: the script now runs a loop every second. Tick
   `Request` and type `30` for `RoomTemp`. `Fan` turns true. Press **Stop**. Nothing has gone to the controller yet.
4. Press **Save** (Ctrl+S). The script now runs on the controller, and the object on the sheet has
   the ports `Request`, `RoomTemp` and `Fan`. Wire them like those of any other object.
5. Click the object to set `Limit` in the property panel.

How to read it: the first four lines say what the object shows on the sheet. `loop()` runs in every
scan, normally 20 times a second, and sets the output.

---

## 2. The editor

Open it with **Edit script** in the property panel or the right-click menu, or by double-clicking
the object. Select another script object to switch to its script. The **✕**, or selecting anything
else on the sheet, closes the editor. The wiresheet stays usable beside it. Drag its edge to change the width.

| Part | What it does |
| --- | --- |
| Colours | Words of the language, types, functions, names, numbers and comments each have their own |
| Suggestions | Appear while you type, including your own names. **Enter** or **Tab** accepts, **Esc** closes, **Ctrl+Space** opens them |
| Mistakes | The place is underlined, the line number turns red and the line below the text says what is wrong. **Save** works again when it is corrected |
| **Save** | Puts the text on the controller. It says **Saved ✓** for 3 seconds, then turns grey until you change the text again. Beside the script's name you always see **saved** or **not saved** |
| **Live** | Values on the controller: beside the lines that declare them, and in a list. The `print()` log and the steps used are here too. With several copies, choose which one to watch |
| **Test** | Runs the text in your browser, saved or not. See [section 5](#5-test-it-before-it-runs) |
| **AI** | Writes or changes this script for you. See [section 10](#10-let-the-ai-write-it) |
| **Help** | Every word and function. Click one to insert it |
| **Discard changes** | Back to the text that runs on the controller |
| **Rename** | Changes the script's name. Nothing restarts |
| **Restart** | Starts the script again in every object that uses it |

Keys: **Ctrl+S** save, **Ctrl+/** comment lines in or out, **Tab** and **Shift+Tab** move lines in
or out, **Ctrl+Z** undo in the text.

Text that you have not saved is kept in this browser for this address, also when you close the editor or the page.

---

## 3. Build one step by step

A cooling fan for a plant room, from simple to complete. Save after each step and see what changes.

**Step 1. On and off with a dead band.** An output keeps its value until you change it, so between
the two limits the fan stays as it is.

```c
input  float RoomTemp = 22;
output bool  Fan;
config float On = 28;
config float Off = 25;

loop() {
  if (RoomTemp > On) Fan = true;
  if (RoomTemp < Off) Fan = false;
}
```

**Step 2. An alarm if the fan does not run.** The status contact gets 10 seconds. `on_delay` needs a
`timer` of its own.

```c
input  float RoomTemp = 22;
input  bool  Status "Fan runs";
output bool  Fan;
output bool  Alarm;
config float On = 28;
config float Off = 25;
config float ProveTime = 10 "Seconds for the fan to start";
timer prove;

loop() {
  if (RoomTemp > On) Fan = true;
  if (RoomTemp < Off) Fan = false;
  Alarm = on_delay(prove, Fan && !Status, ProveTime);
}
```

**Step 3. Run hours that survive a power cut.** `run_hours()` counts the seconds in a variable
that is marked `retain`, and gives the hours.

```c
input  float RoomTemp = 22;
input  bool  Status "Fan runs";
output bool  Fan;
output bool  Alarm;
output float Hours;
config float On = 28;
config float Off = 25;
config float ProveTime = 10 "Seconds for the fan to start";
timer prove;
retain int seconds;

loop() {
  if (RoomTemp > On) Fan = true;
  if (RoomTemp < Off) Fan = false;
  Alarm = on_delay(prove, Fan && !Status, ProveTime);

  Hours = run_hours(seconds, Status);
}
```

When you save step 2, the wires and settings of step 1 are still there. Only the new ports are empty.

**Ready-made HVAC functions.** Besides `run_hours()` there are `pid()`, `hysteresis()`, `min_on_off()`, `ramp()`, `pwm()`,
`dewpoint()`, `enthalpy()` and more. [Script Functions](SCRIPT_FUNCTIONS.md) describes each one, with an example.

**Do something once when an input changes.** Add `change()`, and ask with `changed(Name)` which input it was. The
example [the last setpoint wins](SCRIPT_EXAMPLES.md#the-last-setpoint-wins) uses it, and
[React to a change](SCRIPT_LANGUAGE.md#react-to-a-change) explains it.

**Three habits that help**

- Never wait inside `loop()`. It has to finish at once. To do something later, use a timer.
- Call each timer in every loop, in one place only.
- Give outputs a safe start value. It is also what they show if the script is stopped.

---

## 4. Wire it up

A script reaches the outside world only through its wires.

| To | Wire |
| --- | --- |
| Read a temperature or a 0–10 V signal | `UniversalInput` → an `input float` |
| Read a contact | `UniversalContact` → an `input bool` |
| Switch a relay | An `output bool` → `in16` of a `BoardBinaryOutput`, with `en16` on |
| Drive a valve or speed | An `output float` in percent → `in16` of a `BoardAnalogOutput`, with `en16` on |
| Show a value on BACnet | An output → `in16` of a `BACnetAV` or `BACnetBV`, with `en16` on |
| Let the BMS set a value | `out` of a `BACnetAV` or `BACnetBV` → an input |
| Use it on the dashboard | Bind a widget to a slot of the script object |

True/false ports connect to true/false ports, and numbers to numbers. An `int` counts as a number.

An input without a wire uses the value typed in the property panel. A `config` never has a
port. Use `input` if another object may have to change it, and `config` if only a person does.

---

## 5. Test it before it runs

The **Test** tab runs the text in your browser with the same engine code, but not on the controller
and without touching the equipment.

| Press | What it does |
| --- | --- |
| **1 loop** | Runs `loop()` once for each click, to follow the logic step by step |
| **0.5 s**, **1 s**, **2 s**, **5 s** or **10 s** | Keeps running, one loop every time that long, until you press **Stop**. Change the inputs while it runs and watch the outputs |
| **+1 s**, **+10 s**, **+1 min**, **+10 min** or **+1 h** | Jumps ahead: that much time passes at once. For long delays and run hours |
| **Start over** | Begins again from `start()`, with the inputs that you typed |

Type the inputs and settings under **Type in the inputs**. The outputs and variables are beside them. When you change
the text of the script, a running test starts again with the new text.

**Timers keep real time while it runs.** With **2 s**, each loop counts for 2 seconds, so a delay of 10 seconds ends after 5
loops. The controller runs `loop()` much more often, 20 times a second at a scan of 50 ms. **1 loop** and **Jump ahead** use
that scan. See [Every loop, or by time](SCRIPT_LANGUAGE.md#every-loop-or-by-time) for the difference it makes in a script.

For the alarm of step 2 above: type 30 for `RoomTemp` and press **1 s**. `Fan` is true, and about 10 seconds later
`Alarm` is true. Tick `Status`: the alarm is gone with the next loop.

Test what should *not* happen too: a sensor that fails, a request that ends early, a status that never
comes.

---

## 6. Watch it and find a fault

The **Live** tab shows every input, output, setting and variable on the controller, once a second.

If something happens too quickly to see, print it. Print when something *changes*, not in every
loop, because the log keeps only the last 512 characters:

```c
input  bool Request;
input  bool DamperOpen;
output int  Step;
int    old;

loop() {
  if (!Request) Step = 0;
  else if (Step == 0) Step = 1;
  else if (DamperOpen) Step = 2;

  if (Step != old) {
    print(uptime(), " s: step ", old, " to ", Step);
    old = Step;
  }
}
```

The log then reads `12 s: step 0 to 1`.

---

## 7. What is kept, and when

**Saving restarts the script**, in every object that uses it. Other objects keep running.

| | After saving the script | After a power cut |
| --- | --- | --- |
| Wires | Kept, where a slot has the same name and type | Kept |
| `config` settings, typed inputs | Kept | Kept |
| `retain` variables | Kept | Kept, but up to 5 minutes old |
| Other variables, timers, outputs | Start again | Start again |

- If you rename a slot, its wire is removed. The editor tells you how many.
- Changing the start value of a `config` in the text affects new objects only. Objects that exist keep
  their setting.
- **Undo** on the toolbar brings the previous text back.
- Use `retain` for totals and for the state of a rotation, not for everything.

---

## 8. Use one script many times

A script is an object type. Once saved, it is in the library under **Scripts**. Drag it onto the sheet
as often as you like, or copy and paste its object.

- Each object has its own wires, settings, variables and `retain` values.
- When you save a change, all of them get it.
- To make a different version, create a new script and copy the text.
- Delete a script with the **✕** beside its name, once no object uses it.

### Share a script

**With My Library**, to take the script object with its settings to another unit or browser:

1. Press **Save** in the script editor if you changed the text.
2. Click the script object on the sheet. If there is none, drag the script from the **Scripts** list onto the
   sheet first. To take more along, drag a box around the objects: wires between selected objects come too.
3. Press the **Save** icon beside **My Library** (or **Ctrl+G**) and type a name.
4. Press the **down arrow** beside **My Library**. You get a file `user_library_….json` with all your groups.
5. On the other unit, press the **up arrow** beside **My Library** and choose the file.
6. Drag the group from **My Library** onto the sheet. That adds the script to the unit.

Nothing on the other unit is replaced. If it has the same script with the same text, the new object uses it. If the
text differs, yours is added under a new name, such as `RunHours_2`. The other unit must run 2.1.0 or later.

**By copying the text**, for one script without its settings: click in the text, press **Ctrl+A** and **Ctrl+C**, and send
it. On the other unit click **+ New script**, click in the text, press **Ctrl+A** and **Ctrl+V**, then **Save**.

### Back up your scripts

**Backup** on the toolbar saves all scripts in the **Scripts** list, used or not, with the wiresheet and the
dashboard. It has the saved text, and not the totals in `retain` variables. **Restore** replaces everything on the unit,
also its scripts, so do not use it to share a single script. My Library groups are not in the backup:
[what is in which file](USER_GUIDE.md#backup--restore).

---

## 9. When a script is stopped

The engine stops a script that makes one of these mistakes while it runs:

| Message | Meaning |
| --- | --- |
| it takes too long; look for a loop that does not end | A `for` or `while` that never finishes, or far too much work for one scan |
| a place outside the array was used | For example `a[4]` in an array of 4, which ends at `a[3]` |
| too many function calls inside each other | A function that calls itself without an end |
| all scripts together take too long | Shorten the loops, or use fewer copies |

Its outputs then go to their **start values** and its `fault` output turns true. The object gets a red
outline, and the editor shows the line. The other objects keep running. The script stays stopped until you save a
correction, press **Restart** or restart the controller.

So choose start values that are safe: usually `false` and `0`. For a script that matters, wire
`fault` to an alarm.

> **A script is not a safety device.** Wire freeze protection, smoke and high-pressure cut-outs in
> hardware.

---

## 10. Let the AI write it

The script editor has its own AI, in the **AI** tab under the text. It writes or changes **only the text
of the script that is open**. It never adds, wires or changes objects on the wiresheet.

1. Open the script, or click **+ New script** in the library.
2. Press the **AI** tab. The first time, press **Settings** there and [set up an AI service](AI_GUIDE.md#2-set-up-an-ai-service).
   The AI panel of the wiresheet uses the same service and key.
3. Say what the script should do, and press **Send**. If something important is missing, the AI asks
   first: choose the answers and press **Write it**.
4. Read the new text. Added and removed lines are marked, and you see the tests that it passed. To correct
   something, type it in the same box.
<img src="img/script-ai.png" alt="The AI tab with the new lines marked and the buttons Use this text and Discard" width="560">

5. Press **Use this text**. The text is now in the editor, **not yet on the controller**.
6. Try it in the **Test** tab, change what you like, and press **Save** to run it.

Changed your mind? Before you save, **Ctrl+Z** in the text or **Discard changes** takes it back. After you
save, use **Undo** on top of the page.

Examples to copy:

| Request |
| --- |
| Keep the fan running after the cooling request ends. Input Request, output Fan. The run-on time is a setting in minutes, 5 to start with. |
| Count the run hours of a fan. Input Run, output Hours. It has to survive a power cut. A Service output turns on at a limit that I can set, 2000 to start with. |
| Two pumps in lead/lag: input Request, outputs Pump1 and Pump2. Change over after every 2 hours of running. The time is a setting. |
| Add a fault input for each pump. A pump with a fault stops and the other one takes over at once. |
| Turn on an output Alarm when Status is missing for 10 seconds while Fan is on. |
| Add comments that explain each part. Change nothing else. |

- Name the inputs, outputs and settings. The AI works with these names, not with terminals such as UI1.
- The AI reads the text in the editor, saved or not, and which slots are wired. It does not see the rest of the
  wiresheet or the live values.
- If the new text renames or removes a wired slot, **Please check** says which wire you will lose.
- Every script has its own conversation, until you reload the page.

These requests have not been scored with a real model yet, so read the text before you save it.

To wire the script afterwards, do it by hand or ask the [AI panel of the wiresheet](AI_GUIDE.md#scripts).

---

## 11. Questions and answers

| | |
| --- | --- |
| I see no **Scripts** in the library | The unit runs a version before 2.1.0. The version is at the top of the page |
| **Save** is grey | There is nothing to save, or a mistake is marked. See [Mistakes and what they mean](SCRIPT_LANGUAGE.md#12-mistakes-and-what-they-mean) |
| It says that the script was changed on the controller | Somebody else saved it after you opened it. Cancel to keep theirs, or replace it with yours |
| A wire disappeared | Its slot was renamed, removed or given another type |
| The output does not reach the terminal | Is `en16` on in the output object? Does a higher priority hold it? See the [Priority Guide](PRIORITY_GUIDE.md) |
| An input does not follow what I type | It has a wire, and the wire wins |
| Can a script use the time of day? | Not by itself. [Count from a midnight signal](SCRIPT_EXAMPLES.md#daily-times-from-a-midnight-signal) |
| Can two scripts share a variable? | No. Wire an output of one to an input of the other |
| Which object runs first? | The one that feeds the other, as for all objects. A value goes through a chain in one scan |
| How do I share a script, or move it to another unit? | With **My Library**, or copy the text. See [Share a script](#share-a-script) |
| My groups are missing on another unit | My Library is kept for each address. **Export** it on the first and **Import** it on the other |
| My Library has an old version of my script | A group keeps the text from when you saved it. Save the object again under the same name |

---

## 12. API

| | |
| --- | --- |
| `GET /api/scripts` | Every script with its slots |
| `GET /api/script?id=N` | Live state of object N: variables, print log, steps used, fault |
| `POST /api/script` | `{"name", "src"}` adds or replaces a script, `"rename"` gives it a new name, `{"name", "delete": true}` removes it. A mistake is answered with 400 and `{"ok": false, "error", "line", "col"}` |

`GET /api/program` and backups hold the scripts as `"scripts": [{"name", "src"}]`, and an object
that uses one has the type `"Script:<name>"`.

---

*Companion docs: [Script Examples](SCRIPT_EXAMPLES.md) · [Script Language](SCRIPT_LANGUAGE.md) · [User Guide](USER_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [Formula Guide](FORMULA_GUIDE.md) · [AI User Guide](AI_GUIDE.md) · [README](../../README.md)*
