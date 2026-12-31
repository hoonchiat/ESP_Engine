# AI User Guide

Describe an HVAC application or a change in plain words, and an AI builds it on the
wiresheet. You see every change before anything happens, and it goes live only when you
press **Put it live**.

The code of a script has [its own AI](#scripts) in the script editor.

This guide covers the setup, a first application step by step, and
[examples to copy](#6-examples-to-copy). It is for ESP_Engine 2.x on the ESP32-S3 and on Windows.

1. [Before you start](#1-before-you-start)
2. [Set up an AI service](#2-set-up-an-ai-service)
3. [Your first application](#3-your-first-application)
4. [Try it on the wiresheet](#4-try-it-on-the-wiresheet)
5. [How to write a request](#5-how-to-write-a-request)
6. [Examples to copy](#6-examples-to-copy)
7. [Check a change before it goes live](#7-check-a-change-before-it-goes-live)
8. [What it cannot do](#8-what-it-cannot-do)
9. [Problems and answers](#9-problems-and-answers)
10. [Schedules and ASHRAE](#10-schedules-and-ashrae)

---

## 1. Before you start

You need:

- **A unit running 2.x.** Either an ESP32-S3 ([install it](USER_GUIDE.md#2-install-the-firmware))
  or the [Windows program](../../port/win/README.md), which needs no hardware and is the easiest
  place to learn.
- **A browser with internet access.** The browser talks to the AI service. An ESP32-S3 itself
  needs no internet.
- **An account with an AI service.** A free one will do.

Keep in mind:

- **The AI makes mistakes.** The checks catch many of them, not all. A qualified person must
  review the application before it runs real equipment.
- **Wire safety shutdowns in hardware too**: smoke, freeze, high pressure and high limit.
- **Your request and the whole wiresheet go to the AI service.** Its terms decide how the data of
  a free account may be used.
- **The I/O board does not exist yet.** You type the input readings on the wiresheet, and the
  outputs drive no terminal.

---

## 2. Set up an AI service

Open the unit's web page, press **AI** at the top, then **Settings**.

<img src="img/ai-settings.png" alt="The AI settings: service, API key, model and the option to remember the key" width="340">

| You have | Choose | Cost |
| --- | --- | --- |
| A Google account | [Google Gemini](#google-gemini) | A free key works, with daily limits |
| A free ChatGPT, Gemini or Claude account, or Claude Pro | [Copy and paste](#copy-and-paste-no-key) | None beyond your account |
| An Anthropic API account | [Anthropic Claude](#anthropic-claude) | Paid per use |
| A DeepSeek API account | [DeepSeek](#deepseek) | Paid per use |
| An OpenRouter account | [OpenRouter](#openrouter) | Paid per use; some models are free, with daily limits |
| An OpenCode API account with credit | [OpenCode](#opencode-windows-version-only), Windows version only | Paid per use |
| An OpenAI API account, or another service with the same API | [OpenAI](#openai-or-another-online-service) | Paid per use |

A subscription such as Claude Pro or ChatGPT Plus does not include an API key. Use
**Copy and paste** with those.

### Google Gemini

1. Open [Google AI Studio](https://aistudio.google.com/apikey) and sign in.
2. Create an API key and copy it.
3. In **Settings**, choose **Google Gemini (free or paid key)** and paste it in **API key**.
4. Leave **Model** at `gemini-flash-latest`, or press **List models** and type the name of another.
5. Press **List models**. "The key works" means you are ready. Press **Done**.

With a free key a model is often busy, or at its limit for the day. The panel then asks another
Gemini model and tells you which one built the result. "Lite" models have higher limits but make
more mistakes.

### Anthropic Claude

1. Create a key in the [Claude Console](https://platform.claude.com/settings/keys). The account
   needs credit.
2. In **Settings**, choose **Anthropic Claude (API key)** and paste the key.
3. Press **List models** and type one of the names in **Model**. It is empty at first and must be
   filled in. Press **Done**.

### DeepSeek

1. Create a key on the [DeepSeek platform](https://platform.deepseek.com/api_keys). The account needs credit: a key without it
   answers "402".
2. In **Settings**, choose **DeepSeek (API key)** and paste the key.
3. Leave **Model** at `deepseek-flash`, or press **List models** and type the name of another.
4. Press **List models**. "The key works" means you are ready. Press **Done**.

DeepSeek thinks before it answers. In our tests most answers took 10 to 30 seconds, and a complete AHU about a minute.
DeepSeek is a company in China. Check its terms, and your site's rules, before you send a customer's application.

### OpenRouter

One OpenRouter key gives you models from many makers. It works on the ESP32-S3 and on Windows.

1. Create a key in the [OpenRouter settings](https://openrouter.ai/settings/keys). Add credit there, unless you only use
   free models. You can give the key its own spending limit.
2. In **Settings**, choose **OpenRouter (API key)** and paste the key.
3. Leave **Model** at `deepseek/deepseek-v4.1-flash`, or press **List models** and type part of a name in **Model** to find another.
4. "The key works" means you are ready. Press **Done**.

- In our tests with `deepseek/deepseek-v4.1-flash` most answers took 10 to 50 seconds, and the slowest a minute and a half.
- **Free models** have names ending in `:free`. `openrouter/free` picks one of them for you. There is a limit for each day, and
  they are more often busy or wrong.
- Your request goes to OpenRouter and on to the company that runs the model. Check in OpenRouter's privacy settings which ones
  you allow, before you send a customer's application.

### OpenCode (Windows version only)

One OpenCode key gives you models from several makers. OpenCode does not answer requests that come from a web page,
so `ESP_Engine.exe` sends them for the page. An ESP32-S3 cannot do this, and does not show OpenCode.

1. Create a key in the [OpenCode console](https://opencode.ai/console) and add credit there. Without credit it answers "402".
2. Open the wiresheet on the same PC, at `http://127.0.0.1:8080/`. From another address OpenCode is not shown.
3. In **Settings**, choose **OpenCode (API key)** and paste the key.
4. Leave **Model** at `deepseek-v4.1-flash`, or press **List models** and type the name of another. Press **Done**.
   The list does not check the key: your first request does.

- In our tests with `deepseek-v4.1-flash` most answers took 25 to 80 seconds, and the slowest, a complete AHU, 4 minutes.
- Only models with OpenAI's chat API are listed. For Claude and Gemini models, use their own keys.
- Models ending in `-free` may answer "Free models work in OpenCode": OpenCode keeps them for its own program.
- OpenCode Go, the monthly plan, is made for coding tools and is not supported.

### OpenAI or another online service

1. Create a key at [OpenAI](https://platform.openai.com/api-keys). The account needs credit.
2. In **Settings**, choose **OpenAI or another online service (API key)** and paste the key.
3. For another service with the same API, change **Service address**. It must start with `https://`.
4. Press **List models**, type one of the names in **Model** and press **Done**.

Models that run on your own PC are not supported.

### Copy and paste (no key)

1. In **Settings**, choose **Copy and paste (no key)** and press **Done**.
2. Type your request and press **Send**.
3. Press **Copy prompt**, paste it into a **new** chat on the AI's website and send it.
4. Copy the AI's **whole** answer, paste it into the panel and press **Use this answer**.
5. Stay in the same chat for the rest of that request. If you get choices to make, press
   **Build it**, then **Copy my answer**. If the answer has a mistake, press **Copy the problems**.
   Paste it in the chat and bring the new answer back.

### Keep the key safe

- The key is stored in your browser and sent only to the AI service, never to the controller.
  With OpenCode it goes through `ESP_Engine.exe` on your PC, which does not save it.
- Set a spending limit on the key. The controller's page is not encrypted, so somebody who can
  tamper with your network could take it.
- On a shared computer, untick **Remember the key in this browser**. The key is then forgotten
  when you close the tab.

---

## 3. Your first application

This builds a fan coil unit on an empty wiresheet. If there is something on the sheet you want to
keep, press **Backup** first, then **Clear**.

**1. Ask.** Type this and press **Send**:

```text
Fan coil unit for a meeting room
```

The page first asks **Metric or imperial units?** and waits for your click. See [Units](#units).

<img src="img/ai-units.png" alt="The question Metric or imperial units, with the buttons Metric, Imperial and Discard" width="340">

While the AI works, a clock counts the time and the line beside it says what it is doing. Most answers take
10 to 80 seconds, a large application a few minutes. You can go on using the wiresheet meanwhile.

Nearly all of that time is the AI service thinking and writing; the checks and the simulation take less than a
second. "Asking the AI to fix 1 problem" means that a check or a test failed. The AI then sends only the correction,
and the whole application is checked and simulated again before you see it.

The last line of an answer shows the tokens used so far. See [Use fewer tokens](#use-fewer-tokens).

**2. Choose.** You did not name any terminals, so you first get a plan: the I/O it needs, what it
will assume, and the choices to make. The usual choice is already selected.

<img src="img/ai-plan.png" alt="A plan with the I/O list, the assumptions and three questions with options" width="340">

- Pick another option, or type your own under **Other**.
- To change something else, type it in the box below, for example `the room sensor is PT1000`.
  You get a new plan.
- **Copy I/O list** gives a table for a spreadsheet or for the electrician.

Nothing is built yet. Press **Build it** when the plan is right.

**3. Read.** The AI writes the program, and the page checks and simulates it. If it finds
mistakes, the AI gets up to four chances to correct them. Then you see the result, marked
**Not live yet**.

<img src="img/ai-review.png" alt="A result that is not live yet, with its changes, I/O list and simulated tests" width="340">

Is everything you asked for in the tests? If not, type what is missing, for example
`the fan must stop when the condensate switch trips`. [Section 7](#7-check-a-change-before-it-goes-live)
says what to look for.

**4. Put it live.** The program appears on the wiresheet and starts to run. When you change a
program later, new objects are outlined in green and changed ones in amber.

![The finished fan coil unit on the wiresheet](img/ai-live.png)

Not what you wanted? **Undo** takes the AI's latest change back and keeps edits you made since.

---

## 4. Try it on the wiresheet

Until the I/O board exists, you play the part of the sensors.

1. Click an input, such as **RoomTemp**. In its properties, type a value under **bench reading**.
   It is in °C or °F for a temperature sensor, as its **units** say, in V for a 0-10 V signal and in mA for a 4-20 mA signal.
   An empty value is a sensor fault.
2. Click a contact, such as **CondensateHigh**, and tick **closed** under **bench contact**.
3. **Schedule** comes from the BMS. Without one, change its **fallback** to try the modes. After 15 minutes the alarm comes on,
   because no BMS writes; set **timeoutMin** to 0 while you test.
4. Watch the outputs at the right end of the sheet.

These steps, in this order, are for the fan coil unit in the picture above, in °C. Yours can have other
names and values.

| Do this | Expect |
| --- | --- |
| RoomTemp 23, Schedule occupied | Fan on at 30 %, both valves at 0 |
| RoomTemp 27 | Cooling valve and fan go up to 100 % |
| CondensateHigh closed | Cooling valve closes, Alarm on, fan at 30 % |
| CondensateHigh open, RoomTemp 19 | Heating valve opens, cooling valve at 0, Alarm off |
| Empty the RoomTemp reading | Both valves close, Alarm on, fan keeps running |
| RoomTemp 23, Schedule unoccupied | Fan stops after 2 minutes |

Do this for every application: normal running, each safety contact, and each sensor empty. A
typed-in value does not react to the outputs, so this does not show how well the control is tuned.

---

## 5. How to write a request

You can be brief or exact:

| How | What you get |
| --- | --- |
| Name the equipment: `air handling unit for an office floor` | A plan first, with the I/O and choices |
| Ask: `what I/O do I need for two duty/standby pumps?` | A plan with the I/O list |
| Name the terminals and values: `room sensor on UI1, setpoint 23 C` | The result, without questions |
| Add `use the usual choices, don't ask` | The result, with what it assumed. The page still asks for the units |

### Units

Every new application is metric or imperial, and you decide which. The page asks before the AI starts, which costs no
tokens. It does not ask when the request already says it: `imperial units`, or values such as `23 C`, `74 F` or
`1.5 in. w.c.`

- **Metric**: °C, Pa, L/s. **Imperial**: °F, in. w.c., CFM.
- The choice covers sensors, setpoints, tests and the units that the BMS sees. A program that mixes °C and °F is sent
  back to the AI.
- A change keeps the units of the sheet. To convert a sheet, ask for it: `change everything to imperial units`.

### What to say

For an exact request, say:

1. **What the equipment is**: 4-pipe fan coil, rooftop unit with two compressors.
2. **Which terminal each point is on**: UI1 to UI16, AO1 to AO8, DO1 to DO8.
3. **What each signal is**: 10k type 2, 10k type 3, PT1000, 0-10 V or 4-20 mA with its range, or
   a contact.
4. **What a closed contact means**: closed = occupied, or "normally closed, opens on smoke".
5. **The numbers**: setpoints, limits and times.
6. **What happens when something is wrong**: no fan status, a failed sensor, a trip.
7. **How an alarm is reset**: by itself, or "latches until BV1 is written true".

| Instead of | Write |
| --- | --- |
| Add a filter alarm | Add a dirty filter contact on UI5 (closed = dirty). It should only raise the alarm. Keep the unit running. |
| Make it warmer | Raise the room setpoint to 24 C. |
| Protect the compressor | Set the compressor minimum off time to 5 minutes and the minimum on time to 3 minutes. |
| Fix the fan | Wait 60 seconds instead of 30 before a supply fan failure. |

For a change, use the names on your wiresheet, such as `CoolValve`. Ask for one change at a time:
it is easier to check and to undo.

### Use fewer tokens

AI services count text in **tokens**, and price or limit you by them. A token is a few letters. Below each
answer the panel shows what the request has used so far:

- **read**: the instructions for the AI, your wiresheet and the conversation. The instructions come again with every
  request. Many services charge less for text that is repeated within a few minutes.
- **written**: the answer, and the thinking that you do not see.

There is no count with **Copy and paste**, or when a service does not report one.

To use fewer:

- **Name the terminals**, such as "room sensor on UI1". A new application is then usually built without the planning step.
- **Say everything in one message**, also when you correct something.
- **Correct before you press Put it live**, not after. The AI then sends only what changes.
- **Ask for a change, not for the whole application again.**
- **A cheaper model is not always cheaper.** One that makes mistakes has to repair them, and each repair reads everything again.

---

## 6. Examples to copy

Requests marked ✔ came out right in at least one scored test with Gemini 3.5 Flash-Lite. **Many
of those also came out wrong in another try**, so check every result. Requests marked D came
out right with DeepSeek V4.1 Flash and have not been tried with Gemini. The others have not been tried.

If a request does not say the units, the page asks for them first.

### Start from a short request

You get the I/O list and the choices first.

| Request | |
| --- | --- |
| I need control for a fan coil unit. | ✔ |
| Typical BMS control for an air handling unit serving an office floor. | ✔ |
| VAV box controller | ✔ |
| Rooftop unit with two compressors, gas heating and an economizer | |
| Fan coil unit for a hotel room. Use the usual choices, don't ask. (Built without questions) | |

### Ask what you need

| Request | |
| --- | --- |
| What sensors and I/O do I need for a duty/standby pump set with automatic changeover? | ✔ |
| What I/O do I need for two chillers with their own pumps? | |
| What do I need to add humidity control to this unit? (With a program on the sheet, the plan lists only what the change adds) | |

### Fan coil units

✔ 4-pipe, with modulating valves:

```text
Create a 4-pipe FCU. Room temperature 10k type 2 on UI4, occupancy contact on UI5 (closed = occupied), condensate high switch on UI6 (closed = high water). Modulating chilled water valve on AO1, hot water valve on AO2, fan speed on AO3, fan start on DO1. Occupied setpoint 23 C. When the space is empty, only run if it gets very hot (above 28) or very cold (below 17). High condensate closes the chilled water valve.
```

✔ 2-pipe with changeover:

```text
2-pipe fan coil with changeover. Room sensor UI1 and pipe water temperature UI2, both 10k type 2. Occupancy contact UI3. One on/off valve on DO2 and a single-speed fan on DO1. Setpoint 23 C with a 1 degree deadband (0.5 each side). Water above 30 C means heating is available, below 18 C means cooling is available. Only open the valve when the water can do what the room needs. The fan runs while occupied; everything is off when unoccupied.
```

D In imperial units, with the schedule of the BMS:

```text
4-pipe FCU. Room temperature 10k type 2 on UI1. Chilled water valve on AO1, hot water valve on AO2, fan speed on AO3, fan start on DO1. Occupied from BACnet BV2. Room setpoint 73, adjustable at AV0. Imperial units.
```

### Rooftop unit

✔ One compressor and one heating stage:

```text
Simple rooftop unit: one compressor on DO2, one electric heat stage on DO3, supply fan on DO1. Room sensor 10k type 2 on UI1, fan status contact UI2 (closed = running), occupancy contact UI3. Setpoint 23 C, cool above 24, heat below 22. Unoccupied cool above 29 and heat below 16. Compressor minimum off time 5 minutes and minimum on time 3 minutes. Cooling and heating need fan status. If the fan has no status for 30 seconds, stop and latch until BV1 is written true.
```

### Air handling unit

✔ Constant volume, with return fan and economizer:

```text
Constant volume AHU with return fan and economizer. Supply air temp UI1, return air temp UI2, mixed air temp UI3, outdoor air temp UI4, all 10k type 2. Supply fan status UI5, return fan status UI6, freezestat UI7 (normally closed, opens on freeze), smoke detector UI8 (normally closed, opens on smoke), occupancy UI9. Chilled water valve AO1, hot water valve AO2, outdoor damper AO3, return damper AO4 (opposite to the outdoor damper), supply fan speed AO5, return fan speed AO6. Supply fan DO1, return fan DO2, common alarm DO3. Supply air setpoint 16 C, adjustable at AV0. Minimum outdoor damper 20 % while running. Use outdoor air for cooling first when it is cooler than return air. Freezestat trip stops the fans, closes the outdoor damper, opens the hot water valve fully and latches until BV1 is written true.
```

The AI's air handlers also find leaking or stuck valves, a stuck damper and wrong sensors, and raise the common alarm. How that works, and
examples for other units, are in the [Fault Guide](FAULT_GUIDE.md).

### VAV box and ventilation

How VAV boxes and their air handler work together, and how to connect them, is in the [VAV Guide](VAV_GUIDE.md).

```text
AHU for four VAV boxes on other ESP_Engine controllers. Duct pressure 0-10 V = 0-750 Pa on UI10. You choose the rest.
```

```text
Two more VAV boxes were added. Read their requests too.
```

✔ Cooling-only VAV box:

```text
Cooling-only VAV box. Room temp 10k type 2 on UI1, occupancy contact UI2, damper on AO1. Setpoint 23 C at AV0. Occupied: damper from 15 % minimum at setpoint, opening toward 100 % as the room gets hotter. Unoccupied: closed. If the room sensor fails while occupied, hold 50 %.
```

✔ Fresh air by CO2:

```text
Demand ventilation for a meeting room. CO2 sensor 0-10 V = 0-2000 ppm on UI1, occupancy contact UI2, outdoor air damper AO1, supply fan DO1. While occupied the fan runs and the damper goes from 20 % at 600 ppm to 100 % at 1200 ppm. Unoccupied: off and closed. If the CO2 sensor fails, hold the damper at 50 % while occupied and raise BV0.
```

✔ Supply fan by duct pressure:

```text
Variable speed supply fan. Duct static pressure 4-20 mA = 0-500 Pa on UI1, run contact UI2, high pressure cutout UI3 (normally closed, opens on high pressure). Fan start DO1, fan speed AO1. Hold 250 Pa, adjustable at AV0, never below 20 % speed while running. The cutout stops the fan and latches until BV1 is written true. If the pressure sensor fails, run at 50 %.
```

✔ Electrical room exhaust fan:

```text
Electrical room exhaust fan. Room temperature 10k type 2 on UI1, fan on DO1, fan status contact on UI2. Start above 30 C, stop below 27 C. If the fan is commanded but has no status for 20 seconds, turn on an alarm lamp on DO2 (keep trying to run the fan). Also alarm above 40 C.
```

Car park exhaust by CO. Do not use it in place of a certified gas detection system:

```text
Car park exhaust. Two CO sensors on UI1 and UI2, both 4-20 mA = 0-100 ppm. Fan start DO1, fan speed AO1. Use the higher of the two sensors. Start the fan above 25 ppm at 40 % speed, rising to 100 % speed at 50 ppm. Stop below 15 ppm. If either sensor fails, run the fan at 100 % and raise an alarm on BV0.
```

### Moist air

D Chilled ceiling. The AI uses the [Psychrometric](OBJECT_GUIDE.md#psychrometric--moist-air) object for the dew point:

```text
Chilled ceiling in an office: room temperature on UI1, room humidity 0-10 V 0-100 % on UI2, water temperature on UI3, mixing valve on AO1. Keep the water above the dew point. Use the usual choices, don't ask.
```

### Pumps, hot water and others

✔ Two chilled water pumps:

```text
Two chilled water pumps, lead on DO1 and standby on DO2. Run request contact UI1, pump 1 status UI2, pump 2 status UI3. Pump 1 runs on request. If pump 1 has no status for 10 seconds, latch it as failed, stop it and run pump 2 instead. Alarm on BV0 when pump 1 has failed. Writing BV1 true resets the failure.
```

✔ Heating water with outdoor reset:

```text
Heating water loop. Outdoor temperature UI1 and supply water temperature UI2, both PT1000. Mixing valve on AO1, pump on DO1. Supply water setpoint 70 C at -10 C outdoors, falling to 35 C at 18 C outdoors. The pump runs when it is below 18 C outdoors and stops above 20 C. The valve is closed when the pump is off.
```

Two boilers:

```text
Two boilers in duty/standby. Boiler 1 enable on DO1, boiler 2 enable on DO2, common pump on DO3. Supply water temperature on UI1, 10k type 2. Heating request contact on UI2. Boiler 1 fault contact on UI3 (closed = fault). When heating is requested, run the pump and boiler 1. If boiler 1 has a fault, stop it and run boiler 2 instead. Stop both boilers above 85 C and allow them again below 75 C. Alarm on BV0 when boiler 1 has a fault.
```

Water tank:

```text
Water tank. Level sensor on UI1, 4-20 mA = 0-100 %. Fill valve on DO1, alarm lamp on DO2. Open the fill valve below 40 % and close it above 80 %. Alarm lamp on below 20 % or above 95 %. If the level sensor fails, close the valve and turn on the lamp.
```

Cold room:

```text
Cold room. Room temperature on UI1, PT1000. Door contact on UI2 (closed = door closed). Compressor on DO1, evaporator fan on DO2, alarm lamp on DO3. Compressor on above 5 C and off below 3 C, with at least 3 minutes off between starts. The fan runs with the compressor but stops while the door is open. Alarm if the room is above 8 C for 20 minutes.
```

### Change what is on the wiresheet

The AI reads your wiresheet with every request, so just say what should be different. These examples
fit a fan coil unit, rooftop unit or air handling unit. Use terminals that are free on your sheet.

| Request | |
| --- | --- |
| **Settings** | |
| Raise the minimum fan speed from 30 % to 40 %. | ✔ |
| Change the default room setpoint to 21 C, and when unoccupied let it rise 6 degrees before cooling. | ✔ |
| Change the compressor minimum off time to 4 minutes for both compressors. | ✔ |
| The supply fan is slow to start. Wait 60 seconds instead of 30 before a supply fan failure. | ✔ |
| **Add a point** | |
| Add a window contact on UI4 (closed = window closed). When the window is open, close both valves and stop the fan. Start again when it is closed. | ✔ |
| Add a dirty filter switch on UI6 (closed = dirty). It should only raise the common alarm, nothing else. | ✔ |
| Add a hot water pump on DO4. Start it when the hot water valve is above 5 %, and stop it 5 minutes after the valve goes below 2 %. | ✔ |
| Add a CO2 sensor on UI11, 4-20 mA = 0-2000 ppm. Raise the minimum outdoor damper position from 20 % at 800 ppm to 60 % at 1200 ppm. If the CO2 sensor fails, use 20 % and raise the common alarm. | ✔ |
| **Change how it works** | |
| Lock out both heating stages when it is above 18 C outdoors. Allow heating again below 16 C. | ✔ |
| Use enthalpy instead of temperature to decide on free cooling. Outdoor humidity is 4-20 mA, 0-100 %, on UI10, return humidity 4-20 mA, 0-100 %, on UI11. (Air handling unit) | D |
| Lock out the hot water valve when it is above 65 outdoors, and allow it again below 60. The freezestat must still open it. (Air handling unit in °F) | D |
| Raise the alarm if the room stays below 12 C for 10 minutes. | |
| Add a BACnet value BV1 called Boost. While it is true and the space is occupied, run the fan at 100 %. | |
| **Remove or rename** | |
| This unit has no return fan. Remove the return fan start, speed, status and its alarm. Leave the rest. | ✔ |
| Rename Cool1 to Compressor1 and Cool2 to Compressor2. Change nothing else. | |

### Scripts

There are two AIs, each with its own work:

| | Works on | Where |
| --- | --- | --- |
| **Wiresheet AI** | Objects, wires and settings | The **AI** button on top of the page |
| **Script AI** | The text of one [script](SCRIPT_GUIDE.md) | The **AI** tab in the script editor. See the [Script Guide](SCRIPT_GUIDE.md#10-let-the-ai-write-it) |

The wiresheet AI can add, wire and set script objects, like any other object. It cannot see or change their text:

| Request |
| --- |
| Add an object of my script RunHours for the return fan. Its status contact is on UI5. |
| Show the Hours output of FanHours on BACnet AV0. |
| Set the change-over time of LeadLag to 168 hours. |

If you ask it for code, it changes nothing. Press **New script** or **Open ...** in its answer: that opens the script
editor and takes your request along.

### Correct a plan or a result

Type these before you press **Build it** or **Put it live**. The AI then sends only what changes, and the whole
application is checked and simulated again. With **Copy and paste** it writes the whole answer again:

```text
The room sensor is PT1000, and the fan start is on DO3.
```

```text
Leave out the condensate switch.
```

```text
The fan must keep running for 2 minutes after the space becomes unoccupied.
```

```text
Add a test for a failed room sensor.
```

### Build in steps

For a larger unit, start simple and add one thing at a time. Put each step live and try it before
the next:

1. `4-pipe FCU. Room temperature 10k type 2 on UI1, occupancy contact on UI2 (closed = occupied). Cooling valve on AO1, heating valve on AO2, fan speed on AO3, fan start on DO1. Setpoint 23 C, adjustable at AV0.`
2. `Add a condensate high switch on UI3 (closed = high water). It closes the cooling valve and raises an alarm on BV0.`
3. `Add a window contact on UI4 (closed = window closed). When the window is open, close both valves and stop the fan.`
4. `Add a dirty filter contact on UI5 (closed = dirty). It should only raise the alarm.`

---

## 7. Check a change before it goes live

The AI writes the tests as well as the program. If it misunderstood you, both can be wrong in the
same way. So read the result against your request, sentence by sentence:

- **Please check**: warnings from the page's own checks. Read each one.
- **Assumed**: values the AI chose because you did not give them.
- **Changes**: for a small change, only a few objects should be listed. Is something changed or
  removed that you did not mention?
- **I/O list**: does every terminal match your wiring, with the right signal and range?
- **Tests**: `at 0 s RoomTemp 27, Schedule occupied → at 60 s CoolValve >50` means that with the room
  at 27 °C and occupied, the cooling valve is more than half open after a minute.

Ask yourself:

- Does every sentence of my request have a test?
- What must be **off**, and is that tested? For the window contact: both valves **and** the fan.
- Does it start again by itself when it should, and stay off when it should latch?
- What happens when each sensor fails?
- Which way does each safety contact work? A normally closed one is true when all is well, so it
  has a name like `SmokeOK`.

If something is missing, type it. The AI corrects the change and you review it again.

---

## 8. What it cannot do

- **Keep the time.** The controller has no clock. The BMS supervisor writes the schedule, see
  [Schedules and ASHRAE](#10-schedules-and-ashrae).
- **Confirm that a design complies with ASHRAE.** Only the responsible engineer can do that.
- **Answer general questions**, such as "how does this program work?" or "why is the valve
  closed?". It only makes plans and changes, and it does not see live values.
- **Tune control loops.** Simulated sensors do not react to the outputs, so tune on the real
  equipment.
- **Write scripts.** The [AI in the script editor](#scripts) does that.
- **Build the dashboard**, or use ESP32 pins or points on other controllers. Do those by hand.
- **Go past the board or the program size**: 16 UI, 8 AO, 8 DO, 128 objects and 300 links.
  Six 4-pipe fan coils with their own fan speed need 18 AO, so they do not fit one controller.
- **Remember earlier requests.** After **Put it live**, **Discard** or a page reload, the next
  request starts fresh from what is on the wiresheet.

---

## 9. Problems and answers

| You see | Do this |
| --- | --- |
| No **AI** button | Open the **Wiresheet** view. The unit must run 2.x, not 1.x. The **AI** tab of the script editor needs 2.1.0. |
| **DeepSeek**, **OpenRouter** or **OpenCode** is not in the list | DeepSeek and OpenCode need 2.2.0, OpenRouter needs 2.3.0. OpenCode is only in the Windows version, and only at `http://127.0.0.1:8080/` on the same PC. After an update, press **Ctrl+F5**. |
| Settings opens when you press **Send** | The key or the **Model** is missing. |
| The clock keeps counting | The AI is still working. The panel waits up to 10 minutes for each answer, and may ask again to repair a mistake. To give up, reload the page: nothing has changed on the controller. |
| "Google's models are busy or at their limit for this key" | Wait a few minutes and press **Try again**. Your request and choices are kept. If a daily limit is reached, wait until tomorrow or use **Copy and paste**. |
| "... answered 400", "401" or "403" | The key is wrong, was deleted or may not use this model. Create a new key and press **List models** to test it. |
| "DeepSeek answered 402" | The DeepSeek account has no credit left. Add some on its website. |
| "OpenRouter answered 402" | There is not enough credit for this model. Add some, or choose a free model. |
| "OpenRouter answered 404" | No company runs this model with what is needed, or your privacy settings leave none. Choose another model. |
| "OpenCode answered 402" | The OpenCode account has no credit left. Add some in its console. |
| "could not reach ..." | This browser has no internet access, or a firewall blocks the AI service. |
| "The AI's answer did not pass the checks" | Press **Try again**. If it fails again, press **Start over**, give more detail or ask for less at once, or choose a stronger model. |
| "the reply is not a valid JSON object" in copy and paste | Copy the whole answer. If it is complete, press **Copy the problems** and paste that in the same chat. |
| "The wiresheet was edited in the meantime, and this change no longer passes the checks" | Send the request again. It then uses the wiresheet as it is now. |
| The unit wants a token before it accepts the change | Press the lock at the top and enter the [device token](DEVICE_TOKEN_GUIDE.md). |
| It asks questions you do not care about | Press **Build it** to accept the usual choices, or add `use the usual choices, don't ask`. |
| It asks **Metric or imperial units?** again | The answer you typed does not say which. Press a button, or type `metric` or `imperial`. |
| A temperature is far too high after an update | The program converts °C to °F itself, and a sensor with **units** °F now does that too. Remove the conversion. |
| It says that this needs a script | Press the button in its answer. The script editor opens with your request in its **AI** tab. |
| It is live and wrong | Press **Undo** in the AI panel, or restore a **Backup**. |

---

## 10. Schedules and ASHRAE

### The schedule comes from the BMS

The controller has no clock. The supervisor keeps the time, the weekly schedule, holidays and optimum
start, and writes the result to one BACnet object in the controller:

| Object | Value | In the program |
| --- | --- | --- |
| Multi-state Value, normally **MSV0** | 1 occupied, 2 unoccupied, 3 warm-up, 4 cool-down | `Schedule` |

- **The supervisor must write at least every 5 minutes**, also when nothing changes. After 15 minutes without a write the
  unit runs as occupied and raises the alarm. The [Supervisor Guide](SUPERVISOR_GUIDE.md) shows how to set this up.
- During **warm-up** and **cool-down** the unit works toward the comfort setpoints without the minimum outdoor air.
- BACnet works only while the sheet has a **BACnetServer** object. The AI adds one called `BACnet` with device
  **instance** 100. Give every controller on the network its own number. The page warns when it is missing.
- After a restart of the controller the unit runs as occupied until the supervisor writes. To choose otherwise, say so: `stay
  off when the supervisor is lost`.
- For a supervisor with only on/off schedules, say `the BMS writes occupied to a Binary Value`.
- For a button that asks for more time, say `add an after-hours button on UI5 for two more hours`.
- Programs from 2.5.0 or older use a Binary Value called `Occupied`. They still work;
  [this is how to change them](SUPERVISOR_GUIDE.md#6-older-programs).

To use a contact instead, say so: `occupancy contact on UI2 (closed = occupied)`.

### What follows ASHRAE

New applications use these values unless you ask for others. The setpoints are BACnet values, so an engineer can
change them without editing the program:

| Item | Default | Who decides |
| --- | --- | --- |
| Heating and cooling of a room apart (90.1) | 3 K (5 °F), `Deadband`. The recipes limit it to 3 to 10 K (5 to 18 °F). | You can ask for less; the AI then tells you |
| Unoccupied setback (90.1) | Cooling 4 to 5 K (7 to 9 °F) higher, heating 5 K (9 °F) lower | Engineer |
| Economizer limit (90.1) | Rooftop unit: 18 °C (65 °F) outdoors, `EconLimit`. AHU: outdoor air cooler than return air. | Engineer, by climate zone |
| Minimum outdoor air (62.1) | Damper at 20 %, `MinOutdoorAir`, a starting value. **⚠ Outdoor air** stays on until the real values are entered. | Engineer and balancing contractor, see the [Ventilation Guide](VENTILATION_GUIDE.md) |
| Duct pressure and supply temperature reset | By the requests of the VAV boxes, with starting values | Engineer, see the [VAV Guide](VAV_GUIDE.md) |
| Fault detection (Guideline 36) | Air handlers with four air temperature sensors | Technician, see the [Fault Guide](FAULT_GUIDE.md) |

To see what your program has and what is missing, press **ASHRAE** at the top of the wiresheet. It works for every program, also for one that
you made by hand.

**This does not make a building comply with ASHRAE.** Only the responsible engineer can confirm that, for the edition
your code uses. The [ASHRAE plan](ASHRAE_PLAN.md) lists what is still missing.

---

*Companion docs: [User Guide](USER_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [Security](SECURITY.md) · [How AI_wiresheet works](../../agent/README.md) · [README](../../README.md)*
