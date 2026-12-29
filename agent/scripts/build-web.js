// Bundles the AI panel into main/ai.js and the script editor into main/ide.js, which the
// controller serves.
import { build } from "esbuild";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
const agent = join(dirname(fileURLToPath(import.meta.url)), "..");
const one = (from, to, write) => build({
  entryPoints: [join(agent, from)], outfile: join(agent, to), bundle: true, minify: true, format: "iife", target: "es2022",
  legalComments: "none", charset: "utf8", loader: { ".md": "text", ".css": "text" }, write, banner: { js: "// Built from agent/ by `npm run build`. Do not edit." },
});
export const bundle = write => Promise.all([one("web/main.js", "../main/ai.js", write), one("web/ide.js", "../main/ide.js", write)]);
if (process.argv[1] === fileURLToPath(import.meta.url)) await bundle(true);
