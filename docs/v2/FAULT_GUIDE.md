# Fault Guide: fault detection and the ASHRAE check

Two helpers, both new after 2.5.0:

- The **`AirFaults`** object watches an air handler while it runs, and raises an alarm when a valve, a damper or a sensor does
  not work. The AI's three air handler applications include it.
- The **ASHRAE** button checks the program on the wiresheet and lists what is met, what is missing, and what the
  engineer must decide.

**Read first:** the rules follow the published fault conditions for air handlers of ASHRAE Guideline 36 [1], but not all of them, and with
differences. They were tested in simulation. **Nothing here has run on a real air handler yet.**

1. [What it finds](#1-what-it-finds)
2. [What to do when an alarm comes](#2-what-to-do-when-an-alarm-comes)
3. [When it looks, and when it does not](#3-when-it-looks-and-when-it-does-not)
4. [Settings](#4-settings)
5. [Add it to your own program](#5-add-it-to-your-own-program)
6. [How each fault is recognized](#6-how-each-fault-is-recognized)
7. [Compared with Guideline 36](#7-compared-with-guideline-36)
8. [The ASHRAE check](#8-the-ashrae-check)

---

## 1. What it finds

| Code | Output | Fault |
| --- | --- | --- |
| 1 | `sensors` | The mixed air is colder or warmer than both the return and the outdoor air. A sensor is wrong. |
| 2 | `coolLeak` | The air gets colder although both valves are closed |
| 3 | `heatLeak` | The air gets warmer although both valves are closed |
| 4 | `noHeat` | Heating is on, and the air does not get warm |
| 5 | `noCool` | Cooling is on, and the air does not get cold |
| 6 | `both` | Heating and cooling are open together |
| 7 | `offSetpoint` | The supply temperature stays away from its setpoint, and no valve is fully open |
| 8 | `economizer` | The amount of outdoor air does not fit the damper command, or free cooling is not used |

`any` is true when there is at least one. `code` is the number of the first one in the table, and 0 when there is none.

In the AI's applications `any` goes to the common alarm, and `code` to the BACnet value `FaultCode` (**AV7**), so the BMS can
show which fault it is.

## 2. What to do when an alarm comes

| Fault | Look at |
| --- | --- |
| `sensors` | The mixed air sensor first: is it an averaging sensor across the whole duct? Then the return and outdoor sensors |
| `coolLeak`, `heatLeak` | Close the valve by hand at the coil. If the air changes, the valve or its actuator leaks |
| `noHeat` | Hot water supply and pump, valve stuck closed. **Also a leaking chilled water valve** |
| `noCool` | Chilled water supply and pump, valve stuck closed, dirty coil. **Also a leaking hot water valve** |
| `both` | A command from the BMS or a person that holds a valve open |
| `offSetpoint` | PID settings, a sticking valve |
| `economizer` | Damper actuator and linkage: stuck, slipping or not connected |

**A leaking valve can show as the other valve.** While the hot water valve leaks, the chilled water valve opens to correct it. In our
simulation a leaking hot water valve was therefore mostly reported as `noCool`. Check both valves.

An alarm ends by itself when the condition has been gone for a while. `AlarmReset` (BV1) clears it at once; when the fault is still
there, it comes back after `delayMin`.

## 3. When it looks, and when it does not

- Only while the fan is proven (`enable`).
- Not in the first 30 minutes after a start or a change of mode (`modeMin`).
- Not while a sensor has failed (`sensorBad`). The sensor has its own alarm.
- A fault must last 30 minutes (`delayMin`). So the first alarm comes at least **one hour after the start**.
- While it does not look, an alarm that is already there stays.

Some faults need the right weather or load. A leaking valve shows only when that valve should be closed, and a stuck damper needs at
least 6 K between return and outdoor air. **No alarm does not prove that all is well.**

## 4. Settings

Change them in the properties of `Faults`. The defaults are the published ones where the guideline has one [1], and lean toward few false
alarms.

| Setting | Default | °F | Meaning |
| --- | --- | --- | --- |
| `fanRise` | 1 K | 2 | How much the supply fan warms the air |
| `supplyErr` | 1 K | 2 | Error of the supply and return sensors |
| `mixedErr` | 3 K | 5 | Error of the mixed air sensor |
| `outdoorErr` | 1 K | 2 | Error of the outdoor sensor. Use 3 K (5 °F) when it is not at the unit |
| `minDiff` | 6 K | 10 | Judge the amount of outdoor air only with this difference between return and outdoor air |
| `flowErr` | 30 % | same | How much outdoor air may differ from the damper command |
| `follow` | 3 K | 5 | How far the supply temperature may stay from its setpoint. 0 = the unit has no setpoint |
| `modeMin` | 30 min | same | Wait after a start or a change of mode |
| `delayMin` | 30 min | same | How long a fault must last |
| `ignore` | 0 | same | Codes to leave out, written one after another: 27 leaves out 2 and 7 |

**To test it during commissioning:** set `modeMin` and `delayMin` to 1, hold a valve or the damper with the BMS or by hand, and wait
for the alarm. Then set both back to 30.

**Too many alarms?** Measure first: compare the sensors with a good thermometer. Only then raise the error of the sensor that is wrong.

## 5. Add it to your own program

It needs four sensors: supply, mixed, return and outdoor air. The AI's fan coil and rooftop applications do not have them all, so they have no fault
detection. Ask for it:

```text
Add fault detection. New sensors, all 10k type 2: supply air UI5, mixed air UI6, return air UI7. The unit has no supply temperature setpoint. Raise the common alarm and publish the number of the fault as AV4.
```

```text
Change the fault detection: do not report economizer faults for now, because the damper is being repaired.
```

By hand, wire these inputs:

| Input | Wire it to |
| --- | --- |
| `enable` | Fan proven |
| `supply`, `mixed`, `ret`, `outdoor` | The four sensors. In a unit for one room, `ret` can be the room sensor |
| `supplySP` | Supply temperature setpoint. None: set `follow` to 0 |
| `heat`, `cool`, `damper` | The commands as they go to the outputs, 0 to 100 %. For stages use a `NumericSwitch`: 100 while a stage runs, otherwise 0 |
| `econOK` | True while the economizer may cool |
| `sensorBad` | True when one of the sensors has failed |
| `mode` | `mode` of the Supervisor object |
| `reset` | Alarm reset |

Each setting and output is in the [Object Guide](OBJECT_GUIDE.md#airfaults--faults-of-an-air-handler).

## 6. How each fault is recognized

SAT, MAT, RAT and OAT are the supply, mixed, return and outdoor temperatures. "Closed" is at most 1 %, "open" at least 5 %, "fully open" at least 99 %.

| Fault | Condition |
| --- | --- |
| `sensors` | MAT + `mixedErr` below both RAT − `supplyErr` and OAT − `outdoorErr`, or the same upward |
| `coolLeak` | Both valves closed, and SAT − `fanRise` lower than MAT by more than E |
| `heatLeak` | Both valves closed, and SAT − `fanRise` higher than MAT by more than E |
| `noHeat` | Only heating open, and SAT + `supplyErr` not above MAT − `mixedErr` + `fanRise`; or heating fully open and SAT below setpoint by more than `supplyErr` |
| `noCool` | Only cooling open, and SAT − `supplyErr` − `fanRise` not below MAT + `mixedErr`; or cooling fully open and SAT above setpoint by more than `supplyErr` |
| `both` | Both valves open |
| `offSetpoint` | SAT more than `follow` from its setpoint, and no valve fully open |
| `economizer` | Outdoor air differs from the damper command by more than `flowErr` (20 % more above half open); or the damper is fully open and MAT is not OAT, or OAT alone would be cold enough while cooling runs; or free cooling is allowed, outdoor air is `minDiff` colder than return air, cooling runs and the damper is below 90 % |

E is √(`supplyErr`² + `mixedErr`²), 3.2 K with the defaults. While `sensors` is true, the faults that need the mixed air are not judged. Without a
setpoint, `noHeat` and `noCool` also come when the valve is fully open and the air changes by less than `mixedErr`.

**Worked example.** Both valves closed, damper 20 %, RAT 24 °C, OAT 10 °C. The mixed air should be 24 − 14 × 0.2 = 21.2 °C, and the supply air
22.2 °C. With SAT 18.5 °C: 18.5 − 1 = 17.5, and 21.2 − 3.2 = 18.0. 17.5 is lower, so after 30 minutes `coolLeak` comes. With SAT 19.5 °C there
is no alarm: a small leak stays unseen.

**In simulation:** each of eight faults was put into each of the three applications, and every one raised the alarm. A healthy unit ran for a week, with
sensor noise and outdoor air from about 1 to 35 °C, without any alarm. The model of the building is simple; a real one can behave differently.

## 7. Compared with Guideline 36

- The guideline sorts the running unit into operating states and has one condition for each. Here one output collects the conditions with the same
  cause.
- It uses averages over 5 minutes. Here a condition must be there most of the time: seconds with it count up, seconds without it count down six times as fast.
- It restarts the wait at every change of the operating state. Here it restarts only after a start of the fan or a change of the mode.
- The leak through a closed coil is judged only with both valves closed, because there is no temperature sensor between the coils.
- Not built: duct pressure too low with the fan at full speed, and too many changes of the operating state.
- `both` and `offSetpoint` are ours.
- No fault detection for VAV boxes.

## 8. The ASHRAE check

Press **ASHRAE** at the top of the wiresheet. It looks at the program in the controller. It works without an AI service, and nothing leaves
your browser.

![The ASHRAE check of an air handler](img/ashrae_check.png)

| Group | Meaning |
| --- | --- |
| **Not met** | Missing in the program, or not set up |
| **For the engineer** | The program cannot decide it, for example the climate zone or the edition of the standard |
| **Met** | Found in the program |

Click an object to see it on the wiresheet. **Copy list** copies the whole list as text, for example for a report. After a change, press
**Check again**.

| Item | What it looks for |
| --- | --- |
| Schedule, lost BMS (90.1) | A `Supervisor` object, and its `fault` in an alarm |
| Heating and cooling apart (90.1) | It runs the program in the simulator and reads the setpoints of the room: at least 3 K (5 °F) apart |
| Setback, off when unoccupied (90.1) | Other setpoints when unoccupied, or a fan that follows the schedule |
| Minimum outdoor air, CO2 (62.1) | A `Ventilation` object with its airflow, damper position and `occupied` |
| Economizer (90.1) | A damper that follows the outdoor temperature |
| Supply temperature and duct pressure reset (90.1) | A setpoint that is calculated, and `TrimRespond` for the pressure |
| Requests, fault detection (Guideline 36) | The connections to the VAV boxes, and `AirFaults` in an alarm |
| BACnet (135) | A `BACnetServer` object |

**It is a help, not a proof:**

- It follows wires, types and sometimes names. A damper that is called `Output3` is not recognized as an outdoor damper.
- "Met" means that the function is there. It does not mean that its values are right.
- It uses the general rules and does not know the exceptions in the standards.
- It does not see values that the BMS has written, or scripts that do the same job.

**It never shows that a building complies with a standard.** Only the responsible engineer can confirm that.

### Sources

1. ASHRAE, [addendum u to Guideline 36-2018](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20addenda/g36_2018_u_20210330.pdf) and [addendum p to Guideline 36-2021](https://www.ashrae.org/file%20library/technical%20resources/standards%20and%20guidelines/standards%20addenda/g36_2021_p_20240229.pdf): fault conditions of air handlers.

---

*Companion docs: [AI User Guide](AI_GUIDE.md) · [VAV Guide](VAV_GUIDE.md) · [Ventilation Guide](VENTILATION_GUIDE.md) · [Supervisor Guide](SUPERVISOR_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [ASHRAE plan](ASHRAE_PLAN.md) · [User Guide](USER_GUIDE.md)*
