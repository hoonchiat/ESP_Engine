// Bundles the AI panel into main/ai.js, which the controller serves.
import { build } from "esbuild";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
const agent = join(dirname(fileURLToPath(import.meta.url)), "..");
export const bundle = write => build({
  entryPoints: [join(agent, "web/main.js")], outfile: join(agent, "../main/ai.js"), bundle: true, minify: true, format: "iife", target: "es2022",
  legalComments: "none", charset: "utf8", loader: { ".md": "text", ".css": "text" }, write, banner: { js: "// Built from agent/ by `npm run build`. Do not edit." },
});
if (process.argv[1] === fileURLToPath(import.meta.url)) await bundle(true);
