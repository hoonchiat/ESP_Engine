# AI_wiresheet

Describe an HVAC application (FCU, RTU, AHU, VAV) or a change to one, in the controller's own web page. The AI writes it, the page checks it and simulates it with the firmware's own engine code, and it goes live on the wiresheet when you approve it. Nothing needs installing.

## Use it

Step by step, with many examples: [AI User Guide](../docs/v2/AI_GUIDE.md). In short:

1. Open the wiresheet of an ESP32-S3 or of the [Windows program](../port/win/README.md), and press **AI**.
2. Choose an AI service in Settings:
   - **Google Gemini** with an AI Studio key (free or paid)
   - **Anthropic Claude** with an API key
   - **DeepSeek** with an API key
   - **OpenRouter** with an API key: models of many makers, some of them free
   - **OpenCode** with an API key, in the Windows version only: `ESP_Engine.exe` sends the requests, because OpenCode refuses those of a web page
   - **OpenAI**, or another online service with the same API, with a key
   - **Copy and paste**, for free ChatGPT, Gemini and Claude accounts and Claude Pro
3. Type a request and press Send. For a new application the page asks **Metric or imperial units?**, unless the request says it.

**With a free Gemini key**, a model is often busy ("high demand") or at its daily limit. The agent then asks another Gemini model and says so. If all are busy, your plan and choices are kept: press **Try again** later. After two failed attempts of a "Lite" model, the agent asks a full Flash model for help. On 2026-12-25 a free key allowed 20 requests a day for a full Flash model; an application takes 2 to 6. Full models have not been scored yet.

Models that run on your own PC are not supported.

**Not sure of the details? Say what you know**, such as "air handling unit for an office floor", or ask "what I/O do I need for two duty/standby pumps?". The AI answers with a plan: the I/O list with terminals and signal types, what it will assume, and the choices to make, with a recommendation for each. Pick the options, type a correction if something is wrong, and press **Build it**. Nothing goes on the wiresheet before that. **Copy I/O list** gives a table you can paste into a spreadsheet.

**Scripts have their own AI**, in the **AI** tab of the script editor. It writes only the text of the open script, in the [script language](../docs/v2/SCRIPT_LANGUAGE.md). The text is compiled and simulated, you see it line by line, and it goes into the editor; **Save** puts it on the controller. The AI panel of the wiresheet works with objects: it can place and wire a script object, but not write its text.

A request that is already clear, such as one that names its terminals, is built straight away. So is one that says "you choose".

The browser needs internet access; the controller does not. A change that fails the checks or its own tests is never sent to the controller. One that passes is shown to you first, with every change, the assumptions and what each test checks. **Put it live** sends it to the controller, **Discard** drops it, and typing a correction has the AI change it: it sends only what changes, and everything is checked and simulated again. A line below each answer shows the tokens used. Look for what the tests leave out: the AI wrote them itself. If the wiresheet was edited in the meantime, the change is checked again before it goes live. New objects are outlined in green and changed ones in amber. **Undo** reverses the AI's change and keeps edits made since.

**The control engine is not restarted.** Objects the change does not touch keep their timers, PID state and outputs.

## Know before you use it

- The request and the whole wiresheet go to the AI service; from the script editor, only the open script and what it is wired to. Its terms decide how free accounts' data may be used.
- The key is kept in the browser and sent only to the AI service; with OpenCode, through `ESP_Engine.exe` on the same PC. The controller's page is plain HTTP, so somebody who can tamper with your network could alter the page and take the key. Use a key with a spending limit, and untick "Remember" on a shared computer.
- If the controller has a device token, changes need it, as for any other edit.
- The simulation proves logic, interlocks and timing, not PID tuning: simulated sensors do not react to the outputs. Values are checked once a second.
- The recipes are starting points. A qualified person must review them for the equipment and the local code. Wire life-safety and freeze shutdowns in hardware as well.
- `OffDelay` is on for its full delay after every power-up, even if its input was never on. The recipes avoid it and the checker warns about it.

## Board points

The AI builds with UI1-UI16, AO1-AO8 and DO1-DO8. The board is not designed yet, so `main/board_io_bench.c` stands in for it: select a `UniversalInput` or `UniversalContact` and type what it should read, in °C or °F as its `units` say. An input reads as faulted until it has a value. Outputs show their value on the sheet but drive no terminal. The hardware driver replaces that one file.

## Work on it

Node.js 20 or later. `npm install` is needed only to rebuild the panel; `pip install ziglang` only to rebuild the simulator.

```bash
npm test
```

```bash
npm run dev 8080 knowledge/examples/fcu.json
```

`npm run dev` serves the real page with the real engine code on your computer, without hardware. After changing `main/engine.c`, `main/objects.c`, `main/expr.c`, `main/script.c` or anything in `agent/`, run `npm run build`. After changing the page, run `python port/win/tools/gen_assets.py` for the Windows build. `npm test` says when either is out of date.

| Part | Job |
| --- | --- |
| `web/` | The chat for both AIs (`panel.js`), the worker that runs checks and simulation, and the script editor (`ide.js`) |
| `src/scriptlang.js` | Words, colours and suggestions for the script editor. The compiler is `main/script.c` |
| `src/agent.js`, `src/prompt.js`, `src/providers/` | Request, reply, check, and up to four fix rounds |
| `src/correct.js` | Puts the corrections of a fix round, or a change the user asks for before the draft is live, into the last draft; what they leave out stays. The same repair of an AHU took 11 to 18 seconds instead of 31 to 56 with the whole draft (3 runs each) |
| `src/draft.js`, `src/check.js`, `src/simulate.js`, `src/layout.js` | Strict edits by name, checks, test scenarios, placement |
| `src/scriptagent.js` | Compiles and tests what the script AI writes |
| `src/plan.js` | Checks the AI's plan, lists the terminals a program uses, and settles metric or imperial |
| `sim/engine_sim.c` | Builds the firmware's engine as `main/ai_sim.wasm` |
| `knowledge/` | The rules for the wiresheet AI (`rules.md`) and the script AI (`script-rules.md`, `scripts.md`), and six recipes: FCU, RTU, AHU, VAV box, single-zone AHU and AHU for VAV boxes. They are metric; `imperial` in each holds what differs |
| `eval/` | 32 clear requests for the wiresheet and 3 for scripts, judged by tests the AI never sees, and 5 vague ones judged on the plan |

In `main/`: `route.js` routes links around objects, `mergeProgram` in `app.js` puts a change on whatever the controller runs at that moment, and `engine_update_json` in `engine.c` makes it without a restart (`POST /api/program?keep=1&rev=N`).

## Command line

The same agent without a controller. `GEMINI_API_KEY` holds the key.

```bash
node src/cli.js draft "4-pipe FCU, room sensor on UI1, occupancy contact on UI2" --units metric --out fcu
```

```bash
npm run eval
```

The target is 90 %. `deepseek-flash` got 28 of 28 on 2026-12-30 and 27 of 28 on 2026-12-31, in one run each (`--service deepseek`, with the key in `DEEPSEEK_API_KEY`). `deepseek-v4.1-flash` at OpenCode also got 28 of 28 that day, in one run (`--service opencode`, `OPENCODE_API_KEY`). `deepseek/deepseek-v4.1-flash` at OpenRouter got 27, 28 and 28 of 28, in three runs (`--service openrouter`, `OPENROUTER_API_KEY`). With the units and the ASHRAE rules it got 29 of 30 on 2026-12-31, and the enthalpy request added after that 3 of 3; the full set of 31 was not run in one go. With the Supervisor object it got 32 of 32 on 2026-12-31, in one run. With the variable air volume recipes `deepseek-flash` got 38 of 38 on 2026-12-31, in one run (`--service deepseek`). With the fault detection, `deepseek-v4.1-flash` at OpenCode passed all 40 on 2026-12-31. OpenCode gave no answer to some requests, so three of them were run again; a run without an answer is not counted. An earlier run that day found two mistakes, which were corrected first. These scores before the change were for 28 requests. `openrouter/free` got 2 of the 3 cases tried, and gave no answer to the third within 400 seconds. Gemini 3.5 Flash-Lite, a small model, got 15 of the first 25 before the changes of 2026-12-25 and 17 to 22 of 25 after them. Since 2.4 it thinks a little before it answers: 25 of 28 on 2026-12-31, in one run through OpenRouter (19 of 20 clear requests, 3 of 3 scripts, 3 of 5 plans). That has not been repeated with a Google key. A wrong answer is not always caught: read the changes and tests before you press **Put it live**, and try the application before you rely on it.
