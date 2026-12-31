# Supervisor Guide: schedules from the BMS

The controller has no clock. A supervisor, normally the BMS, keeps the time, the weekly schedule, the holidays and the
optimum start. It writes the result to one BACnet value in the controller. The **`Supervisor`** object on the wiresheet
reads that value, notices when the supervisor is gone, and handles an after-hours button.

1. [How it works](#1-how-it-works)
2. [Set up the controller](#2-set-up-the-controller)
3. [Set up the supervisor](#3-set-up-the-supervisor)
4. [After-hours button](#4-after-hours-button)
5. [Test it](#5-test-it)
6. [Older programs](#6-older-programs)
7. [When something is wrong](#7-when-something-is-wrong)

---

## 1. How it works

The supervisor writes one of four modes to a Multi-state Value:

| Value | Mode | `run` | `occupied` | What an AI application does |
| --- | --- | --- | --- | --- |
| 1 | Occupied | on | on | Comfort setpoints, fan on, at least the minimum outdoor air |
| 2 | Unoccupied | off | off | Off, or setback setpoints; outdoor air closed |
| 3 | Warm-up | on | off | Comfort setpoints before people arrive, outdoor air closed |
| 4 | Cool-down | on | off | Comfort setpoints before people arrive, no minimum outdoor air; free cooling may open the damper |

**The supervisor must write again at least every 5 minutes, also when the mode has not changed.** That is how the
controller knows that it is still there. After 15 minutes without a write (`timeoutMin`):

- the `fault` output goes on, which AI applications wire to the alarm;
- the unit runs in the mode set in `fallback`, normally occupied;
- the next write ends both.

After a restart of the controller the written mode is gone. The unit runs in the `fallback` mode until the next write, and the
alarm comes only if none arrives within `timeoutMin`.

## 2. Set up the controller

AI applications include all of this. To add it by hand:

1. Add a **BACnetServer** object, unless the sheet has one. Give it an **instance** that no other device on the network has.
2. Add a **Supervisor** object from **Inputs**.
3. Set its **inst**: 0 means the value MSV-0 in the BACnet device.
4. Wire **run** to what works in every mode but unoccupied, such as the setpoint switches and the fan. Wire **occupied** to
   what is only for people, such as the minimum outdoor air. Wire **fault** to the alarm.
5. Choose the **fallback** mode and the **timeoutMin**.

All slots are in the [Object Guide](OBJECT_GUIDE.md#supervisor--mode-from-the-bms).

## 3. Set up the supervisor

What every BMS needs, under the names of the BACnet standard:

1. **Find the controller.** Discover devices, or add it by its IP address, UDP port 47808 and device instance.
2. **Add the point** Multi-state Value 0, `MSV-0`. Its State_Text gives the names Occupied, Unoccupied, Warm-up and
   Cool-down.
3. **Make a Schedule** with whole numbers (Unsigned) as values: 1 for the hours of use, 2 for the rest. Make the default
   value 2. Add holidays as exceptions.
4. **Let the schedule write** to Present_Value of `MSV-0`: add it to List_Of_Object_Property_References. Set
   Priority_For_Writing between 9 and 15, so that an operator can override it at priority 8.
5. **Repeat the write every 5 minutes or less.** Many supervisors write only when the value changes. Look for a setting such as a
   maximum write time, a refresh or a heartbeat. In Niagara it is **Max Write Time** in the tuning policy of the point.
   If there is none, let a small program in the supervisor write the present mode again.
6. **Warm-up and cool-down** are optional. If the supervisor has optimum start, let it write 3 or 4 from the start time until
   the hours of use begin. The room temperature is readable from the controller.

Good to know:

- **On/off schedules only?** Tick **binary**. The object then reads a Binary Value: active = occupied, inactive =
  unoccupied. Choose an **inst** that no `BACnetBV` object uses.
- **Writing NULL** gives the value back. The unit then uses the `fallback` mode without an alarm, because the
  supervisor is still there. A write at any priority counts, and so does a NULL.
- **Reading does not count**, and neither does a COV subscription. Only a write to this one value shows that the schedule
  still works.
- **When the supervisor is lost**, `MSV-0` still shows the last mode that was written, while the unit runs in the
  `fallback` mode. The `mode` output on the wiresheet shows what is used.
- **No repeat possible?** Set **timeoutMin** to 0. The unit then keeps the last mode for as long as the controller runs, and
  nobody is told when the supervisor is gone.

## 4. After-hours button

Wire a contact (`UniversalContact` or `BinaryInput`) to **afterHours**. Each press gives occupied for **afterMin** minutes, normally 120,
counted from that press. It works in every mode, also while the supervisor is lost. It needs no time of day.

- Pressing again starts the full time again. There is no early end; 0 in **afterMin** turns the button off.
- A restart of the controller ends the extra time. Press again.
- A button that is closed at power-up does not count until it is released and pressed again.

You can ask the AI for it: `add an after-hours button on UI5 for two more hours`.

## 5. Test it

Without a BMS you can use a BACnet explorer, such as YABE, from a computer on the same network. For a shorter wait, set
**timeoutMin** to 2 during the test.

| Do this | Expect on the Supervisor object |
| --- | --- |
| Restart the controller, write nothing | `mode` is the fallback; `fault` comes on after `timeoutMin` |
| Write 2 to `MSV-0` | `mode` 2, `run` off, `fault` off |
| Write 3 | `mode` 3, `warmUp` and `run` on, `occupied` off; the outdoor damper stays closed |
| Write 1 | `mode` 1, `run` and `occupied` on |
| Write 2, then nothing for `timeoutMin` | `fault` on, `mode` is the fallback |
| Write 2 again | `fault` off, `mode` 2 |
| Press the after-hours button | `mode` 1 for `afterMin` minutes, then 2 if the supervisor is still writing 2 |

Then set **timeoutMin** back, and leave the real supervisor running for an hour. `fault` must stay off.

## 6. Older programs

A program that the AI built with 2.5.0 or older has a `BACnetBV` object called `Occupied`. It still works as before, but it does not notice a lost
supervisor. To change it, ask the AI: `replace Occupied by a Supervisor object, raise the alarm when it is lost, and
keep outdoor air closed during warm-up`. Then let the supervisor write to the new value.

## 7. When something is wrong

| What you see | What to do |
| --- | --- |
| `fault` comes on and goes off again and again | The supervisor writes less often than `timeoutMin`. Shorten its write interval. Keep it to a third of `timeoutMin` or less. |
| `fault` stays on, but the BMS shows the right mode | It reads the value but does not write it. See step 5 of [Set up the supervisor](#3-set-up-the-supervisor). |
| The BMS cannot find `MSV-0` | The sheet has no `BACnetServer`, its **enabled** is off, or the BMS kept an old list of points. Discover them again. |
| Writing gives an error "value out of range" | Only 1 to 4 exist. |
| The mode does not follow the schedule | Something else writes at a higher priority. Read Priority_Array of `MSV-0` and release that priority with NULL. |
| Occupied outside the schedule | `fault` is on, the after-hours time still runs, or nothing was written since the restart. |

---

*Companion docs: [User Guide](USER_GUIDE.md) · [AI User Guide](AI_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [BACnet Priority Guide](PRIORITY_GUIDE.md) · [PICS](PICS.md)*
