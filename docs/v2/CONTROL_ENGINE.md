# The Control Engine — How It Works, and How Execution Is Deterministic

This document explains the internals of the ESP_Engine **control engine**: the data
model, the per-scan execution loop, the program lifecycle, and — in detail — how
**deterministic execution order** is achieved so that a change at an input reaches the
dependent outputs in a **fixed, predictable one scan** regardless of how the blocks are
arranged on the wiresheet.

It is a companion to the [User Guide](USER_GUIDE.md) (operation), the
[Object Guide](OBJECT_GUIDE.md) (every object and slot), and the
[Formula Guide](FORMULA_GUIDE.md) (the Formula block's expression language) and the
[Script Guide](SCRIPT_GUIDE.md) (objects that you write). All code references point at
[`main/engine.c`](../../main/engine.c) and [`main/engine.h`](../../main/engine.h).

---

## 1. What the control engine is

The control engine runs a **dataflow program**: a set of **objects** (function blocks)
joined by **links**. It is the same model as a Niagara wiresheet or a Simulink diagram —
each object computes outputs from its inputs, and links carry one object's output into
another's input. A FreeRTOS **scan task** evaluates the whole program once per cycle
(default 50 ms), forever.

The program is held in a single fixed-size struct in RAM, saved to NVS flash, and
auto-run on boot. Everything the operator does in the browser (add a block, draw a wire,
drag a slider) ends up mutating that struct and re-persisting it.

```
 physical pins / BACnet / peers          the program (objects + links)         outputs
   ┌──────────┐                      ┌───────────────────────────────┐    ┌───────────┐
   │ AnalogIn │──link─▶│ Add │──link─▶│ PID │──link─▶│ AnalogOut / BO │──▶ GPIO
   └──────────┘        └─────┘        └─────┘        └────────────────┘    │ BACnet PV │
     INPUT              CONTROL        CONTROL          OUTPUT              └───────────┘
```

---

## 2. The data model

Defined in [`engine.h`](../../main/engine.h). The entire program is one `program_t`:

```c
typedef struct {
    obj_inst_t objs[MAX_OBJS];   uint16_t obj_count;   // MAX_OBJS = 128
    link_t     links[MAX_LINKS]; uint16_t link_count;  // MAX_LINKS = 300
    uint8_t    exec[MAX_OBJS];                 // object indices in execution order
    uint16_t   exec_link[MAX_LINKS];           // per-scan input index (see §3)
    uint16_t   exec_link_ofs[MAX_OBJS + 1];
    uint32_t   scan_ms;                        // scan period, 10..60000 ms
    script_def_t *scripts[MAX_SCRIPTS]; uint8_t script_count;   // MAX_SCRIPTS = 32
} program_t;
```

Because the arrays are fixed-size, `sizeof(program_t)` is a constant **~45 KB** whether
the program has 1 object or 128. That matters for the lifecycle (§5) and memory (§6).

### Objects

An **object instance** (`obj_inst_t`) is one block on the sheet:

```c
typedef struct obj_inst {
    uint16_t   id;                   // stable identity (links reference this)
    uint8_t    type;                 // index into the object-type table
    uint8_t    order;                // tie-break within a category (UI arrangement)
    char       name[OBJ_NAME_LEN];   // 24 chars
    int16_t    x, y;                 // wiresheet position (cosmetic)
    slot_val_t slots[MAX_SLOTS];     // the live values (config + in + out), 34 slots
    float      state[STATE_WORDS];   // runtime scratch (e.g. a filter's history) — not persisted
    void      *hw, *hw2;             // runtime HW handles (GPIO, RMT, …) — not persisted
    int        hw_aux;               // runtime HW aux (e.g. ADC channel)
    uint16_t   in_driven;            // runtime: which IN slots a link fed this scan
    char      *expr;                 // the expression of a Formula
    script_def_t *script;            // the script of a Script:… object
} obj_inst_t;
```

Each object *type* (`obj_type_t`) is a static descriptor shared by all instances of that
type — its name, its **category**, its slot layout, and its `eval()` function plus
optional `bind()`/`unbind()` hooks for hardware:

```c
typedef struct {
    const char       *name;        // "Add", "PID", "AnalogInput", …
    obj_cat_t         category;    // CAT_INPUT | CAT_CONTROL | CAT_OUTPUT
    uint8_t           slot_count;
    const slot_def_t *slots;
    void (*eval)(struct obj_inst *o, float dt_s);   // compute OUT slots from IN slots
    esp_err_t (*bind)(struct obj_inst *o);          // optional HW setup on apply
    void (*unbind)(struct obj_inst *o);             // optional HW teardown
} obj_type_t;
```

The three **categories** express a block's role in the dataflow:

| Category | Meaning | Examples |
|---|---|---|
| `CAT_INPUT`   | brings data **into** the program | `AnalogInput`, `BinaryInput`, `UniversalInput`, `UniversalContact`, `Ramp`, `RemoteInput` |
| `CAT_CONTROL` | computes | `Add`, `PID`, `CurveFit`, `BooleanSwitch`, logic/math |
| `CAT_OUTPUT`  | drives something **out** | `BinaryOutput`, `AnalogOutput`, `BACnetAV`, `RemoteOutput` |

### Slots

A **slot** is one named value on an object. Each has a **direction** and a **type**:

- direction `DIR_CONFIG` (a setpoint/parameter), `DIR_IN` (a wired input), or `DIR_OUT`
  (a computed output);
- type `VT_FLOAT` (32-bit float, all analog values) or `VT_BOOL`.

```c
typedef struct { val_type_t type; union { bool b; float f; } v; } slot_val_t;
```

A **script** ([Script Guide](SCRIPT_GUIDE.md)) is an object type made at run time: `script.c` compiles
its text into a slot layout and bytecode, and every object of that type runs the bytecode in
its `eval()` step like any other block. Each `loop()` may take 20000 instructions and all
scripts together 100000 per scan, so a script can be stopped but cannot stall the scan.

`config` and unwired `in` slots are the editable values (the property panel / a dashboard
widget writes them); `out` slots are produced by `eval()`.

### Links

A **link** copies one object's `out` slot into another object's `in` slot, once per scan:

```c
typedef struct {
    uint16_t src_obj, dst_obj;      // object ids
    uint8_t  src_slot, dst_slot;    // slot indices
    uint8_t  src_idx,  dst_idx;     // resolved array indices (0xFF until resolved)
} link_t;
```

Links are **type-checked** at apply time (bool→bool, float→float, OUT→IN) and an input
slot may be driven by **at most one** link. `src_idx`/`dst_idx` are *array positions*
resolved from the ids once, so the scan can follow a link by direct index instead of
searching for the object every cycle (see §3).

---

## 3. The scan loop

The scan task — [`scan_task()`](../../main/engine.c) — wakes every `scan_ms`, takes the
program lock, runs one scan, measures it, and sleeps to the next period with
`vTaskDelayUntil` (fixed cadence, not fixed delay):

```c
for (;;) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_prog && s_prog->obj_count) {
        int64_t t0 = esp_timer_get_time();
        run_scan(s_prog, ms / 1000.0f);
        s_scan_us = esp_timer_get_time() - t0;   // reported on /ws as scan_us
    }
    xSemaphoreGive(s_lock);
    vTaskDelayUntil(&last, pdMS_TO_TICKS(ms));
}
```

The scan itself — [`run_scan()`](../../main/engine.c) — is a single pass over the objects
**in execution order** (`exec[]`). For each object it **pulls** its wired inputs from the
sources' *current* values, calls `eval()`, then clamps any non-finite float output:

```c
for (uint16_t k = 0; k < p->obj_count; k++) {
    obj_inst_t *o = &p->objs[p->exec[k]];       // next object in EXECUTION order
    o->in_driven = 0;
    // pull this object's incoming links (precomputed slice, no per-link search):
    for (li = exec_link_ofs[k]; li < exec_link_ofs[k+1]; li++) {
        const link_t *lk = &p->links[p->exec_link[li]];
        o->slots[lk->dst_slot].v = p->objs[lk->src_idx].slots[lk->src_slot].v;  // copy CURRENT source value
        o->in_driven |= (1u << lk->dst_slot);
    }
    const obj_type_t *t = obj_type(o->type);
    if (t && t->eval) t->eval(o, dt);            // compute OUT from IN
    // safety net: a NaN/Inf never leaves an object (into links, UI, or BACnet)
    for (each OUT float slot) if (!isfinite(v.f)) v.f = 0.0f;
}
```

Three details to note:

- **"pull current value" is the whole trick.** Each object reads its source's slot *as it
  stands at that instant in the pass*. If the source already ran earlier this scan, the
  reader gets the **fresh** value; if the source hasn't run yet, the reader gets **last
  scan's** value. Execution **order** therefore decides latency — which is exactly what §4
  controls.
- **The input pull is O(objects + links), not O(objects × links).** `build_link_index()`
  ([`engine.c`](../../main/engine.c)) precomputes, per execution position `k`, the slice
  `exec_link[exec_link_ofs[k] .. exec_link_ofs[k+1])` of links whose destination is that
  object, and resolves each link's `src_idx`/`dst_idx`. The scan never calls `find_obj()`.
- **NaN/Inf containment.** Overflow, `0/0`, or a bad external write can produce a non-finite
  float; the engine forces such an `out` back to `0.0f` so it can't poison links, the live
  monitor, or a BACnet present-value.

`in_driven` records which IN slots a link drove this scan, so a block can tell a *wired*
input from an operator-set constant.

---

## 4. Deterministic execution order

This is the core of the question. "Deterministic" here means **two** things:

1. **Fixed latency** — a change at an input reaches the dependent outputs in a fixed number
   of scans (one, for any acyclic path), *independent of how the blocks were arranged*.
2. **Reproducibility** — the same program always produces the same execution order,
   independent of the order the objects and links were created in.

### 4.1 The problem with arrangement order

Suppose `exec[]` were ordered by **category, then the UI `order` field** (`INPUT →
CONTROL → OUTPUT`, arrangement order within each). `order` has **no relationship to the
link graph**, so latency depended on arrangement, not logic.

Take a chain `A → B → C → D` (A.out→B.in, …). Because the scan pulls the source's *current*
value:

| execution order | what happens to a fresh value at A |
|---|---|
| A, B, C, D (matches flow) | A→B→C→D propagate in **one** scan |
| D, C, B, A (reverse) | D reads C(old), C reads B(old), B reads A(old) → the change crawls **one block per scan → 4 scans** |

So a chain of N blocks would take anywhere from **1 to N scans** depending purely on how the
operator happened to lay it out. The engine avoids that non-determinism.

### 4.2 The fix: a topological sort of the link graph

Order the objects so that **every object runs _after_ all objects whose outputs feed its
inputs**. Then one scan carries a change along the entire acyclic path: the source runs,
its consumer immediately reads the fresh value and runs, *its* consumer reads fresh, and so
on to the output.

> **Result: input→output latency = exactly one scan period for any acyclic signal path,
> independent of wiresheet arrangement.**

This is computed once per edit in [`compute_exec()`](../../main/engine.c), which just calls
[`topo_order()`](../../main/engine.c) and then `build_link_index()`. The hot path
(`run_scan`) is **unchanged** — the behaviour falls out of the ordering alone.

### 4.3 The algorithm — Kahn's sort, made deterministic

[`topo_order()`](../../main/engine.c) is Kahn's topological sort with a deterministic
tie-break and a cycle-break:

1. **Compute in-degrees.** `indeg[v]` = number of links into `v` from a **different**
   object. A self-loop (src == dst) is deliberately *not* counted as a prerequisite — it is
   a cycle edge (handled in step 4), not a dependency that could block the object forever.

2. **Repeatedly emit the best ready object.** An object is *ready* when `indeg == 0` (all
   its feeders have already been placed). Among the ready objects, emit the one with the
   **smallest key `(category, order, id)`** ([`exec_key_less`](../../main/engine.c)), append
   its index to `exec[]`, and decrement `indeg` for each of its link successors; any that
   reaches 0 becomes ready.

3. **If all N objects are emitted**, the graph is a pure DAG and `exec[]` is a perfect
   forward dataflow order.

4. **Cycle break.** If no object is ready but some remain (a feedback loop exists), emit the
   smallest-key *remaining* object anyway and continue. Its still-unplaced incoming links
   become **unit delays** (§4.4).

In the code the "ready, else cycle-break" choice is the two-phase inner scan:

```c
for (int phase = 0; phase < 2 && best < 0; phase++)
    for (uint16_t i = 0; i < n; i++) {
        if (placed[i]) continue;
        if (phase == 0 && indeg[i] != 0) continue;   // phase 0: ready only
        if (best < 0 || exec_key_less(p, i, best)) best = i;   // smallest key
    }                                                 // phase 1: anything left (cycle break)
```

**Why the `(category, order, id)` tie-break matters.** When two blocks have *no* dependency
between them, the sort still falls back to inputs-before-control-before-outputs, then the
user's `order`, then `id`. So the operator's original intent survives purely as a
**tie-break**, while actual data dependencies **dominate**. Because the tie-break is total
(no two objects compare equal — ids are unique), the output is fully determined:

> The same program always produces the same `exec[]`, no matter what order the objects and
> links were added. That is the reproducibility half of "deterministic." (Verified on
> hardware: applying a program with its links shuffled yields a byte-identical order.)

### 4.4 Feedback loops (cycles)

Intentional feedback — a latch, hysteresis, a PID trim fed back — forms a cycle that cannot
be fully forward-ordered. The cycle-break emits one object of the loop "early", which means
**exactly one link per loop** reads the **previous** scan's value: a well-defined **1-scan
unit delay**. This is the standard treatment (Simulink algebraic-loop breaking, Niagara
link ordering), and it is now the *only* place any delay is introduced — every forward edge
resolves in the same scan. The delay is 1 scan, not arbitrary, and stable across re-applies.

### 4.5 Why `run_scan()` needs no change

`run_scan()` already pulls each input from the source's *current* value, then evaluates.
With a topological `exec[]`:

- a **forward** edge's source has **already run** this scan → the consumer reads fresh data
  → same-scan propagation;
- a **back-edge's** source has **not run yet** → the consumer reads last scan's value → the
  1-scan unit delay.

So the hot path and `build_link_index()` stay byte-for-byte the same; only the one-time,
per-edit ordering got smarter. **Scan cost is unchanged.**

### 4.6 Observing the order: `GET /api/exec`

[`engine_exec_json()`](../../main/engine.c) exposes the resolved order and the feedback
edges so the result is verifiable and the UI can flag loops:

```json
{ "order":     [ {"id":1,"name":"AnalogIn"}, {"id":2,"name":"Add"}, … ],
  "backEdges": [ {"src":7,"dst":3} ] }
```

`order` is `exec[]` as object id + name; a link is reported as a **back-edge** when its
destination runs at or before its source (`pos[dst] <= pos[src]`) — i.e. the links that
became 1-scan unit delays. A pure DAG reports `backEdges: []`.

---

## 5. Program lifecycle

### 5.1 Apply (hot-swap)

[`engine_apply_json()`](../../main/engine.c) turns a posted program into the running one
without stopping the scan:

1. **Allocate a new `program_t` (`np`)** pinned to internal SRAM (see §6).
2. **Parse element-by-element.** Rather than build one big cJSON tree (~45 KB struct, ~33 KB
   text), it scans the body and parses one object / one link at a time to bound peak memory.
   A body with no (or a malformed) `"objects"` array is rejected with `400` — a corrupt or
   truncated POST can't be mistaken for an empty program and silently wipe the running one.
3. **Validate.** Unknown type, bad pin for this chip, duplicate name/id, duplicate BACnet
   instance, a link to a missing object/slot, a type mismatch, or a second link into one
   input → the apply is rejected, the error **names the offending object** (and slot/value),
   and the running program is left untouched.
4. **`compute_exec(np)`** — build the deterministic order and the scan link index (§4).
5. **Hot-swap under the lock:**

   ```c
   compute_exec(np);
   xSemaphoreTake(s_lock, portMAX_DELAY);
   program_t *old = s_prog;
   if (old) objects_unbind(old);     // release the old program's HW
   s_prog = np;                      // the scan now runs the new program
   objects_bind(np);                 // claim GPIO/ADC/RMT for the new one
   xSemaphoreGive(s_lock);
   if (old) free(old);
   ```

6. **Re-bind the bridges** (`bacnet_bridge_apply_from_program`,
   `net_remote_apply_from_program`) and **schedule a persist**.

The scan task only ever sees the old program or the new one — never a half-built one —
because the pointer swap happens under `s_lock`.

**In-place update.** `POST /api/program?keep=1[&rev=N]`, which the AI's changes use, goes
through [`engine_update_json()`](../../main/engine.c). Steps 1 to 4 are the same, but step 5
runs `swap_keep()` between two scans in place of a full unbind and bind:

- An object with the same `id` and type keeps its timers, integrals, latches and outputs.
- Hardware is touched only for objects that are new, gone or reconfigured.
- An output, or a commandable BACnet priority, that no object drives any more is released.
- With `rev=N`, the update is refused with **409** if the program has changed since revision
  `N`, so an edit made meanwhile is never overwritten.

### 5.2 Persistence (debounced)

Edits are frequent (a drag fires one "move" per object; a slider writes per step), and each
persist rebuilds the whole-program JSON and commits an NVS blob (a flash erase/write). So
[`persist_task()`](../../main/engine.c) **debounces**: an edit pokes the task, which writes
**once after 1 s of quiet**. A burst of edits collapses to a single flash write ~1 s after
the last one. The in-memory program already changed synchronously under `s_lock`, so the UI
and `/ws` reflect the change immediately — only the flash write is deferred.

> **Consequence:** a POST returns `200` *before* the NVS write. A device reset within ~1 s
> of an edit can reload the previous saved program. Wait >1 s before power-cycling after an
> edit if you need it persisted.

`retain` variables of scripts are the exception to "runtime state is not saved". They have their own NVS entry, written
every 5 minutes if they changed and before a restart.

### 5.3 Boot

`engine_init()` loads the saved JSON blob from NVS and applies it (synchronously, since the
persist task doesn't exist yet), then starts the scan task — so a device **auto-runs its
last program on boot** with no host involved.

### 5.4 Incremental edits

Structural edits from the wiresheet (`engine_add_object`, `engine_del_object`,
`engine_add_link`, `engine_del_link`, `engine_move_object`, `engine_rename_object`) mutate
the *running* program in place under `s_lock` and recompute `exec[]` where needed, so other
objects keep their runtime state and HW bindings — no full reprogram. Live value edits
(`engine_set_slot` / `engine_set_slot_idx`) change a single `config`/`in` slot the same way.
All of them persist through the same debounce.

---

## 6. Concurrency, timing, and memory

- **One lock.** `s_lock` guards every access to `s_prog`: the scan, the apply swap,
  incremental edits, slot writes, and the JSON serializers all take it. The scan holds it
  only for the duration of one `run_scan` (microseconds), so edits interleave cleanly
  between scans.
- **Dual-core split.** The scan task is pinned to the
  application core while the network stack (Wi-Fi, lwIP, HTTP server, BACnet, peer sharing)
  runs on the other, so a network burst can't stretch the scan period.
- **The real-time path stays in fast RAM.** The ~45 KB `program_t` is allocated with
  `heap_caps_calloc(..., MALLOC_CAP_INTERNAL)` so that, on the S3 (which has 8 MB of slower
  external PSRAM enabled), the struct the scan reads/writes every cycle stays on fast on-chip
  SRAM. If internal RAM is momentarily full (e.g. two 45 KB programs exist briefly while an
  apply double-buffers), it falls back to any RAM so the edit still succeeds.
- **`scan_us`.** The measured duration of the last scan is published on the `/ws` live
  stream, so the real cycle cost is observable from the browser.

---

## 7. Determinism, summarized

| Property | Guarantee | Where |
|---|---|---|
| Acyclic input→output latency | **exactly 1 scan**, independent of arrangement | topological `exec[]` (§4.2) + pull-current-value scan (§3) |
| Feedback-loop latency | **exactly 1 scan** unit delay, at one link per loop | cycle-break (§4.4) |
| Same program → same order | **reproducible**, independent of insertion order | total `(category, order, id)` tie-break (§4.3) |
| Scan never sees a partial program | atomic pointer swap under the lock | hot-swap (§5.1) |
| A bad value can't propagate | NaN/Inf `out` forced to 0 each scan | `run_scan` safety net (§3) |
| Scan cost unaffected by the above | ordering is per-edit, not per-scan | `run_scan`/`build_link_index` unchanged (§4.5) |

---

## 8. Worked example

Program: `A → B → C → D` (four `Add` blocks, each passing its input through), but the
operator laid them out and so numbered them `order = D, C, B, A` (reverse of the flow).

- **Old behaviour:** `exec[] = [D, C, B, A]`. A step at A's input took **4 scans** to reach
  D's output.
- **Now:** `topo_order` sees `indeg(A)=0, indeg(B)=1, indeg(C)=1, indeg(D)=1`. It emits A
  (the only ready one), which readies B, then C, then D → `exec[] = [A, B, C, D]`. A step at
  A reaches D **in one scan**. `GET /api/exec` returns that order with `backEdges: []`.

Add a feedback wire `D.out → A.in`. Now every object has `indeg ≥ 1`, so after emitting
nothing in phase 0 the cycle-break emits the smallest-key object (A) and proceeds
`A, B, C, D`. The link `D → A` is the back-edge: A reads D's value from the *previous* scan
— one well-defined scan of delay around the loop, everything else still same-scan.
`GET /api/exec` returns `backEdges: [ {"src": <D id>, "dst": <A id>} ]`.
