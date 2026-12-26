# Scripts
A script is an object type you write yourself, in a small C-like language. Use blocks for ordinary logic, because a technician can read them on the wiresheet. Use a script when the user asks for a script, code or a program object, or for logic that blocks do badly: counting, run hours, averaging over time, lead/lag rotation, step sequences, state machines, lookups in a list, or anything that would take more than about ten blocks. When the sheet already does the job with a script, change that script.

{"op":"script","name":"RunHours","src":["input bool Run;","output float Hours;","config float Start = 0 \"Hours at installation\";","retain int minutes;","float seconds;","loop() {","  if (Run) seconds += dt;","  if (seconds >= 60) {","    seconds -= 60;","    minutes++;","  }","  Hours = Start + minutes / 60.0;","}"]}
{"op":"add","name":"Fan1Hours","type":"Script:RunHours","set":{"Run":"@FanStatus","Start":120}}
- "script" adds a script, or replaces the whole text of the one with that name. "src" is a list of lines. {"op":"removeScript","name":"RunHours"} removes one that no object uses.
- One script can be used by many objects. Each has its own wires, settings and variables. Replacing a script restarts all objects that use it; wires stay where a slot keeps its name and type.
- Its inputs and outputs are ports like those of any block. A script cannot reach terminals, BACnet or other objects by itself: wire it. Every script also has a true/false output "fault", which turns true if it was stopped for a mistake such as an endless loop; its outputs then go to their start values. Give outputs a safe start value.

The language:
- Top level: input, output and config with bool, int or float and a default (input float Temp = 20 "Note for the user";), retain (a variable that survives a power cut), const, plain variables, timer variables, arrays (float h[24];), functions (float half(float x) { return x / 2; }), then optional start() { } that runs once, optional change() { } that runs once when an input or setting changes, before loop(), and loop() { } that runs every scan.
- Inputs, config and const cannot be assigned. Outputs keep their value until they are changed. Everything except config and retain starts fresh after a power-up or a change of the script.
- if else for while switch break continue return, + - * / %, += -= *= /= ++ --, comparisons, && || !, c ? a : b. Conditions are true/false only: write if (n > 0), not if (n). A float is not put in an int by itself: int(x) cuts off decimals, round(x) gives a float.
- No objects, pointers, structs, strings, #include, delay(), millis() or Serial. Never wait inside loop(): use a timer. All loops together may do 20000 steps per scan.
- dt is the seconds since the last loop. Add dt to measure time; never count scans. A float has only 7 digits, so total += dt / 3600 stops growing after about 256 hours: count run hours and other long totals in an int, as RunHours does.
- Timers, each used at one place: on_delay(t, in, seconds), off_delay(t, in, seconds), pulse(t, in, seconds), every(t, seconds), rising(t, in), falling(t, in), elapsed(t), reset(t). Call them in every loop, not inside an if.
- changed(Name) is true for one loop when that input or setting has changed, in change() or loop(). Use changed(Name, 0.5) for a measured value, because a sensor moves a little in every scan. Not for safeties: write those in loop() from the value itself.
- abs min max clamp(x,low,high) scale(x,inLow,inHigh,outLow,outHigh) sqrt pow exp ln log10 sin cos tan atan2 floor ceil round uptime() print("text", x).
- Limits: 16 inputs, 33 slots, 8000 characters in a script, 24000 in all, 32 scripts. Slot and script names: letters, digits and _, 23 characters at most.
In tests, name a script object's output as Object.slot, for example "Fan1Hours.Hours". Inputs that are not wired can be set the same way.
