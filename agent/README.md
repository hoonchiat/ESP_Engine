# ESP_Engine AI agent (Phase 1)

Describe an HVAC application, or a change to one, in plain words. An AI drafts it, the software checks it, and the firmware's own engine code simulates it on your PC. You get a program file and a picture of the wiresheet.

**Phase 1 has no connection to a controller.** The 16 UI / 8 AO / 8 DO board points are simulated. Programs that use them will not load on today's firmware, because no firmware build includes those objects yet.

## Set up

You need Node.js 20 or later and gcc (on Windows, MinGW-w64). There are no npm packages to install.

```bash
cd agent
npm run build
npm test
```

## Use it with a Gemini key

Create a key in Google AI Studio and put it in the `GEMINI_API_KEY` environment variable. Then:

```bash
node src/cli.js draft "4-pipe FCU, room sensor on UI1, occupancy contact on UI2" --out fcu
```

```bash
node src/cli.js draft "add a window contact on UI4 that stops the unit" --sheet fcu.json --out fcu2
```

Each run uses one to three AI requests. Your description and the current sheet are sent to Google; Google's terms for free keys decide how that data may be used. Use `node src/cli.js models` to see which models your key offers, and `--model` to choose one.

## Use it with any chat website

This works with free ChatGPT, Gemini or Claude accounts and needs no key.

1. `node src/cli.js prompt "4-pipe FCU ..."` writes `prompt.txt`. Paste it into a new chat.
2. Save the answer as `reply.txt` and run `node src/cli.js load reply.txt`.
3. If there are problems, paste the `fix.txt` it writes into the same chat and load the new answer.

For a change, add `--sheet current.json` to both commands.

## Without an AI

`example fcu|rtu|ahu` writes a ready-made application, `check FILE` checks a program, and `preview FILE` draws it.

## How it works

| Part | Job |
| --- | --- |
| `sim/engine_sim.c` | Builds `main/engine.c`, `objects.c` and `expr.c` for the PC, with a simulated board and BACnet |
| `src/draft.js` | The draft program and strict edits, by object name |
| `src/check.js` | Catches mistakes the engine accepts silently, then loads the draft into the engine |
| `src/simulate.js` | Runs test scenarios and judges the results |
| `src/layout.js`, `src/preview.js` | Places new objects and draws the sheet |
| `src/agent.js`, `src/prompt.js` | Request, reply, check, and fix rounds |
| `knowledge/` | The rules the AI gets, and the FCU, RTU and AHU recipes |
| `eval/` | 20 cases that score an AI with tests it never sees |

The board objects (`UniversalInput`, `UniversalContact`, `BoardAnalogOutput`, `BoardBinaryOutput`) are in `main/objects.c` behind `ESP_ENGINE_BOARD_IO`, which no firmware target sets. `main/board_io.h` is the interface the hardware driver must implement later. The real BACnet object store also has to grow to 16 AI, 16 BI and 8 AO at that point.

## Score an AI

```bash
npm run eval
```

The Phase 1 target is 18 of 20.

## Limits

- Simulated inputs do not react to the outputs. The tests prove logic, interlocks and timing, not PID tuning. Tune on the real unit.
- Values are sampled once a second, so a test cannot see a shorter pulse.
- The recipes are starting points. A qualified person must review them for the equipment and the local code. Wire life-safety and freeze shutdowns in hardware as well.
- `OffDelay` in the engine is on for its full delay after every power-up, even if its input was never on. The recipes avoid it and the checker warns about it.
