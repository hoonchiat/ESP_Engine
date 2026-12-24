# BACnet Priority Guide — commandable outputs & values

> **ESP_Engine 1.x** (last release 1.8.3; ESP32-C6, ESP32-WROOM, ESP32-S3). For 2.x, see [the 2.x documentation](../v2/PRIORITY_GUIDE.md).

How ESP_Engine's **commandable** BACnet objects arbitrate between the control engine
and a BMS using the BACnet **16-level priority array**, with worked examples.

This is the companion to the slot tables in the
**[Object Guide](OBJECT_GUIDE.md#commandable-outputs--values--the-priority-model)** and the
conformance statement in **[PICS.md](PICS.md)**.

---

## 1. What is commandable?

Four object types are **commandable** — instead of a single input they carry a BACnet
**`Priority_Array`** of 16 slots plus a **`Relinquish_Default`**:

| Object | BACnet type | `out` | Drives |
|--------|-------------|-------|--------|
| `BinaryOutput` | Binary Output (BO) | bool | a GPIO pin |
| `AnalogOutput` | Analog Output (AO) | float | a DAC pin (WROOM); engine value elsewhere |
| `BACnetAV` | Analog Value (AV) | float | a shared setpoint/value (no pin) |
| `BACnetBV` | Binary Value (BV) | bool | a shared flag (no pin) |

A non-commandable point (`AnalogInput`, `BinaryInput`) is read-only: it has no array.

## 2. The idea — 16 writers, one winner

Many sources may want to control the same point: a scheduler, a critical-equipment
interlock, a manual override, an operator at a BMS workstation. Rather than fight, each
writes into its **own numbered slot** of the priority array. Each slot holds either a
**value** or **NULL** (meaning "I'm not commanding right now").

**Arbitration rule:** the effective `Present_Value` is the value in the
**lowest-numbered (highest-priority) non-NULL slot**. If *every* slot is NULL, the point
falls back to its **`Relinquish_Default`**.

```
priority  1  ← highest   engine in1 / en1   (override — life-safety / manual)
          2
          3
          4
          5  ←           engine in5 / en5   (critical equipment control)
          6
          7
          8  ←           typical BMS operator override (WriteProperty)
          9 … 15
          16 ← lowest     engine in16 / en16 (normal automation / default)
          ───────────────────────────────────────────────────────────────
          Relinquish_Default   (used only when ALL 16 slots are NULL)
```

Lower number = **wins**. A value at priority 1 beats a value at 8; a value at 8 beats
one at 16; the default is used only when nobody is commanding.

## 3. How a value is resolved

```mermaid
flowchart TD
    subgraph SRC["Who writes each slot"]
      E1["engine: in1 / en1  → priority 1"]
      E5["engine: in5 / en5  → priority 5"]
      E16["engine: in16 / en16 → priority 16"]
      BMS["BMS: WriteProperty → any priority (often 8)"]
    end
    SRC --> ARR
    subgraph ARR["Priority_Array — 16 slots, each NULL or a value"]
      direction LR
      A["[1] [2] [3] … [5] … [8] … [16]"]
    end
    ARR --> SCAN{"scan 1 → 16:<br/>first non-NULL slot?"}
    SCAN -->|"found at level N"| PV["Present_Value = that value<br/>prio = N (1–16)"]
    SCAN -->|"all 16 are NULL"| RD["Present_Value = Relinquish_Default<br/>prio = 0"]
    PV --> OUT["out slot drives the GPIO / DAC / value"]
    RD --> OUT
```

The engine recomputes this every scan. `out` reports the winning value; **`prio`**
reports the level that won (**1–16**, or **0** when it fell back to the default).

## 4. How the engine commands priorities 1, 5 and 16

The engine owns three slots. Each commandable object exposes **`in1` / `in5` / `in16`**
(the values) paired with boolean **enable gates `en1` / `en5` / `en16`**:

> **A priority P is active only when `inP` is wired AND `enP` is true.**
> `active(P) = inP wired AND enP`

- `enP` **defaults to true**, so simply **wiring `inP`** commands that priority.
- Driving `enP` **false** writes **NULL** to slot P — it **relinquishes**, letting a
  lower level (or the BMS, or the default) take over. This is the clean way to release
  control; a plain boolean link can only ever send true/false, never NULL.
- An **unwired `inP` never commands**, whatever `enP` says.

Everything the engine doesn't use — priorities **2, 3, 4, 6, 7, 8–15** — is free for a
BMS to write over BACnet. By convention an operator override from a workstation lands on
**priority 8**.

```mermaid
flowchart LR
    W["wire a value to inP ?"] -->|no| NULL["slot P = NULL (relinquished)"]
    W -->|yes| G{"enP true ?"}
    G -->|no| NULL
    G -->|yes| CMD["slot P = inP value (commanding)"]
```

## 5. Worked examples

Assume an `AnalogOutput` (a damper, 0–100 %). The engine wires a scheduler to **`in16`**.

### A. Normal automation
Only the scheduler commands. `in16` = 40, `en16` = true; nothing on 1 or 5.

| 1 | 5 | 8 (BMS) | 16 | → `out` | `prio` |
|:-:|:-:|:-:|:-:|:-:|:-:|
| NULL | NULL | NULL | **40** | **40** | **16** |

### B. Operator override from the BMS
An operator at the workstation writes `75` to **priority 8** (`WriteProperty
Present_Value 75 @ priority 8`). It outranks the scheduler at 16.

| 1 | 5 | 8 (BMS) | 16 | → `out` | `prio` |
|:-:|:-:|:-:|:-:|:-:|:-:|
| NULL | NULL | **75** | 40 | **75** | **8** |

When the operator writes **NULL** to priority 8 (relinquish), the scheduler at 16 resumes
automatically — `out` → 40, `prio` → 16.

### C. Safety / manual override from the engine (priority 1)
A hardware interlock drives `in1` = 0 with an "override active" boolean on `en1`. While
active it beats everything — even the BMS at 8.

| 1 | 5 | 8 (BMS) | 16 | → `out` | `prio` |
|:-:|:-:|:-:|:-:|:-:|:-:|
| **0** | NULL | 75 | 40 | **0** | **1** |

Set `en1` false and priority 1 relinquishes (slot → NULL); the next-highest non-NULL slot
(the BMS at 8) takes over — `out` → 75, `prio` → 8. **No stuck last value.**

### D. Everyone relinquished → the default
All enable gates false (or nothing wired) and no BMS write: every slot is NULL, so the
point uses its **`relinqDef`** config slot.

| 1 | 5 | 8 | 16 | → `out` | `prio` |
|:-:|:-:|:-:|:-:|:-:|:-:|
| NULL | NULL | NULL | NULL | **`relinqDef`** | **0** |

## 6. Talking to the point over BACnet

A BMS client sees a fully standard commandable object:

- **Write a priority:** `WriteProperty` `Present_Value` with a **Priority** (1–16). Writing
  a value commands that slot; writing **NULL** relinquishes it.
- **Read the whole array:** `ReadProperty` `Priority_Array` (property 87) returns all 16
  slots (value or NULL); `Relinquish_Default` (property 104) returns the fallback.
- **The engine's slots are not special to BACnet** — priorities 1/5/16 just happen to be
  driven by the controller. A client *can* write them, but the engine re-commands its
  active ones every scan, so an engine-held slot effectively reverts within one scan.
- Pick a free level (**8** is the operator convention) to override without fighting the
  controller, and write **NULL** there to hand control back.

> A client requesting *confirmed* COV notifications is sent *unconfirmed* ones; see
> **[PICS.md](PICS.md)**. The effective `Present_Value` is what COV reports.

## 7. Watching it work

- The object's **`prio`** output slot shows the live winning level (1–16, or 0 = default)
  — wire it to a dashboard label to see which source is in control.
- `out` shows the resolved value.
- Over HTTP, `GET /api/program` and the live `/ws` stream carry `out` and `prio`; over
  BACnet, read `Present_Value`, `Priority_Array` and `Relinquish_Default`.

## 8. Quick reference

| Concept | Where |
|---------|-------|
| Engine-owned priorities | **1** (override), **5** (critical), **16** (automation) |
| Enable gate default | `enP` = **true** (a wired `inP` commands) |
| Relinquish a slot | `enP` = false, or BMS writes **NULL** |
| Winner | lowest-numbered non-NULL slot |
| No winner | `relinqDef` (and `prio` = 0) |
| Operator override (convention) | BMS writes **priority 8** |

---

*Implementation: the array + arbitration live in
[`components/bacnet/bacnet_objects.c`](https://github.com/hoonchiat/ESP_Engine/blob/v1.8.3/components/bacnet/bacnet_objects.c)
(`effective()`, `io_set_priority()`, `bacnet_objects_active_priority()`); the engine
commands slots 1/5/16 through [`main/bacnet_bridge.c`](https://github.com/hoonchiat/ESP_Engine/blob/v1.8.3/main/bacnet_bridge.c)
(`bacnet_cmd`) from the `inP`/`enP` logic in
[`main/objects.c`](https://github.com/hoonchiat/ESP_Engine/blob/v1.8.3/main/objects.c).*

*Companion docs: [Object Guide](OBJECT_GUIDE.md) · [User Guide](USER_GUIDE.md) · [BACnet PICS](PICS.md) · [README](README.md)*
