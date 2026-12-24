// Runs the engine simulator (ai_sim.wasm). One instance = one engine.
let module;
export async function loadEngine(bytes) { module = await WebAssembly.compile(bytes); }

// The few system calls the C library may make. None of them reach the outside.
function systemCall(name, mem) {
  if (name === "proc_exit") return code => { throw new Error("the simulator stopped (" + code + ")"); };
  if (name === "fd_write") return (fd, iov, n, out) => {      // firmware log lines: swallow them
    const v = new DataView(mem().buffer);
    let total = 0;
    for (let i = 0; i < n; i++) total += v.getUint32(iov + i * 8 + 4, true);
    v.setUint32(out, total, true);
    return 0;
  };
  return () => 52;                                            // "not supported"
}

export class Engine {
  constructor() {
    if (!module) throw new Error("the simulator is not loaded");
    const imports = {};
    for (const i of WebAssembly.Module.imports(module)) (imports[i.module] ||= {})[i.name] = systemCall(i.name, () => this.x.memory);
    this.x = new WebAssembly.Instance(module, imports).exports;
    this.x._initialize?.();
  }
  call(cmd, args = {}) {
    const text = new TextEncoder().encode(JSON.stringify({ cmd, ...args }));
    const at = this.x.sim_alloc(text.length + 1);
    if (!at) throw new Error("the simulator is out of memory");
    const buf = new Uint8Array(this.x.memory.buffer, at, text.length + 1);
    buf.set(text);
    buf[text.length] = 0;
    const out = this.x.sim_call(at), m = new Uint8Array(this.x.memory.buffer);
    return JSON.parse(new TextDecoder().decode(m.subarray(out, m.indexOf(0, out))));
  }
}
