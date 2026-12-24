// One file with two lives: the panel in the page, and the simulator in a worker.
import { startPanel } from "./panel.js";
import { startWorker } from "./worker.js";

if (typeof document === "undefined") startWorker(self);
else window.AI = startPanel(document.currentScript.src);
