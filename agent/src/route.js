// The wiresheet's own link router (main/route.js, a plain script) for use under Node.
import { readFileSync } from "node:fs";
export const ROUTE = new Function(readFileSync(new URL("../../main/route.js", import.meta.url), "utf8") + "\nreturn ROUTE;")();
