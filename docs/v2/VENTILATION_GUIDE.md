# Ventilation Guide: minimum outdoor air

The **`Ventilation`** object calculates the outdoor airflow that a zone needs, after the method of ASHRAE 62.1, and gives
the damper position for it. The controller does the arithmetic. **People decide the numbers:** an engineer enters the
rates, and a balancing contractor measures the damper position on site.

Until both are done, the wiresheet shows **⚠ Outdoor air** at the top. Click it to see what is missing.

1. [Three ways to control the minimum](#1-three-ways-to-control-the-minimum)
2. [What the engineer enters](#2-what-the-engineer-enters)
3. [What the balancing contractor measures](#3-what-the-balancing-contractor-measures)
4. [CO2](#4-co2)
5. [Outdoor airflow sensor](#5-outdoor-airflow-sensor)
6. [Worked examples to check](#6-worked-examples-to-check)
7. [What it does not do](#7-what-it-does-not-do)

---

## 1. Three ways to control the minimum

| Way | Needs | Good for |
| --- | --- | --- |
| **Fixed position** (default) | One damper position, measured on site | Units whose supply fan runs at one speed |
| **CO2** | A CO2 sensor and two measured positions | Rooms where the number of people changes a lot |
| **Airflow sensor** | An outdoor airflow sensor | Units whose supply fan changes speed: a fixed position then gives a different airflow at each speed |

In the AI's rooftop and AHU applications the object is called `Ventilation`. The economizer can open the damper further;
it never closes it below this minimum. The damper is closed while unoccupied, during warm-up, and when the fan does not run.

You can ask the AI for each of them:

```text
Control the minimum outdoor air by airflow. Outdoor airflow sensor 4-20 mA = 0-2500 L/s on UI10. The engineer gives 700 L/s.
```

```text
Add a CO2 sensor on UI11, 4-20 mA = 0-2000 ppm. Between 600 and 1000 ppm go from the area airflow to the full airflow. The measured positions are 15 % and 45 %.
```

The AI does not fill in rates by itself. What you do not give stays empty, and the warning stays on.

## 2. What the engineer enters

```text
designFlow = (perPerson × people + perArea × area) / ez
areaFlow   =                       perArea × area  / ez
```

| Setting | Metric | Imperial (`imperial` ticked) | Where it comes from |
| --- | --- | --- | --- |
| `area` | m² | ft² | Drawings: floor area of the zone that people use |
| `people` | people | people | Design number of people |
| `perPerson` | L/s per person | CFM per person | The rate table of the edition of 62.1 that applies |
| `perArea` | L/s per m² | CFM per ft² | The same table |
| `ez` | – | – | Zone air distribution effectiveness, from the standard; it depends on how the air enters and leaves the room |
| `givenFlow` | L/s | CFM | Use this in place of the five above when the airflow was calculated elsewhere |

The rates are not in the software, because the table is copyrighted and changes between editions.

**A unit that serves several zones** needs the system calculation of 62.1, which this object does not do. The engineer calculates
the outdoor air intake for the whole unit and enters it as `givenFlow`.

## 3. What the balancing contractor measures

1. Run the unit as it normally runs, occupied, with the economizer off.
2. Read `designFlow` on the object.
3. Move the outdoor damper until the measured outdoor airflow is `designFlow`. Write down the position in percent.
4. Enter it as `designPos`. In AI applications that is the **relinqDef** of the `MinOutdoorAir` object, which a BMS can also
   change.
5. For CO2 control, do the same for `areaFlow` and enter that position as `areaPos`.
6. Tick **measured**. When the airflow has been entered too, the warning goes away and `ready` comes on.

With an airflow sensor, `designPos` is what the unit falls back to when the sensor fails. Measure it all the same, and
compare the sensor with the measured airflow.

Until then `designPos` is 20 %. That is only a starting value, not a calculated one.

## 4. CO2

Set `co2Low` and `co2High` in ppm, and wire the sensor to `co2` and Not(its fault) to `co2OK`.

- At or below `co2Low`: `areaFlow` and `areaPos`.
- At or above `co2High`: `designFlow` and `designPos`.
- In between: in proportion.

**Anything doubtful gives the full design airflow:** a failed sensor, a reading below 200 ppm (outdoor air has about 400), or limits the
wrong way round. While `areaPos` is 0 (not measured), the damper stays at `designPos`.

The two limits are the engineer's decision. They depend on the use of the room and on the CO2 outdoors.

## 5. Outdoor airflow sensor

The object gives the setpoint, `flow`. A PID moves the damper until the sensor reads it:

| Object | Settings and wires |
| --- | --- |
| `PID` | `sp` = Ventilation.flow, `pv` = sensor, `enable` = occupied and fan proven, `Kp` about 20 / designFlow, `Ki` about Kp / 30 |
| `NumericSwitch` | `sel` = sensor.fault, `whenTrue` = Ventilation.position, `whenFalse` = PID.cv |
| `Maximum` | That result, and the economizer |

Wire the fault of the sensor to the alarm too. Tune the PID on site.

## 6. Worked examples to check

**The rates below are round numbers, not those of the standard.** Please have your engineer work them by hand, and again with
the real rates of your edition.

| Input | Example 1, metric | Example 2, imperial | Example 3, given |
| --- | --- | --- | --- |
| `area` | 100 m² | 1000 ft² | 100 m² |
| `people` | 10 | 20 | 10 |
| `perPerson` | 4 L/s | 8 CFM | 4 L/s |
| `perArea` | 0.5 L/s per m² | 0.1 CFM per ft² | 0.5 L/s per m² |
| `ez` | 0.8 | 1.0 | 0.8 |
| `givenFlow` | 0 | 0 | 300 L/s |
| **`designFlow`** | (40 + 50) / 0.8 = **112.5 L/s** | (160 + 100) / 1.0 = **260 CFM** | **300 L/s** |
| **`areaFlow`** | 50 / 0.8 = **62.5 L/s** | 100 / 1.0 = **100 CFM** | 50 / 0.8 = **62.5 L/s** |

Example 1 with CO2 limits 600 and 1000 ppm, `areaPos` 15 % and `designPos` 45 %:

| CO2 | `flow` | `position` |
| --- | --- | --- |
| 450 ppm | 62.5 L/s | 15 % |
| 700 ppm | 75 L/s | 22.5 % |
| 800 ppm | 87.5 L/s | 30 % |
| 1000 ppm and above | 112.5 L/s | 45 % |
| Sensor failed | 112.5 L/s | 45 % |

These same numbers are in the automatic tests of the firmware.

## 7. What it does not do

- It does not know the rates, the edition that applies or the exceptions of the standard.
- It does not calculate the efficiency of a system with several zones.
- It does not raise an alarm when the measured airflow stays too low.
- It does not check the exhaust air, the filters or the quality of the outdoor air.
- **It does not make a building comply with ASHRAE 62.1.** Only the responsible engineer can confirm that.

---

*Companion docs: [AI User Guide](AI_GUIDE.md) · [Supervisor Guide](SUPERVISOR_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [ASHRAE plan](ASHRAE_PLAN.md) · [User Guide](USER_GUIDE.md)*
