// node check.mjs <ESP_Engine-flasher.html> <version>: is the page's newest firmware a whole ESP32-S3 image?
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";

const [file, version] = process.argv.slice(2), page = readFileSync(file, "utf8");
assert.ok(page.includes("globalThis.esptool={"), "esptool-js is missing");
const s3 = page.slice(page.indexOf(`"${version}":[`)).match(/^"[\d.]+":\[(.*?)\]/s)?.[1];
assert.ok(s3, `no ESP32-S3 firmware ${version} in the page`);
const parts = [...s3.matchAll(/addr:(\d+),md5:"(\w+)",b64:"([^"]+)"/g)].map(m => [Number(m[1]), Buffer.from(m[3], "base64"), m[2]]);
for (const [at, b, md5] of parts) { assert.equal(createHash("md5").update(b).digest("hex"), md5, `wrong checksum at ${at}`); assert.equal(b.length % 4, 0); }
assert.deepEqual(parts.map(p => p[0]), [0, 0x8000, 0x30000]);
for (const [at, b] of [parts[0], parts[2]]) {                    // bootloader and app are ESP images
  assert.equal(b[0], 0xe9, `no image at ${at}`);
  assert.equal(b.readUInt16LE(12), 9, `image at ${at} is not for the ESP32-S3`);
  assert.equal(createHash("sha256").update(b.subarray(0, -32)).digest("hex"), b.subarray(-32).toString("hex"), `image at ${at} is damaged`);
}
assert.equal(parts[1][1].readUInt16LE(0), 0x50aa, "no partition table");
assert.ok(parts[2][1].length <= 0x170000, "the app does not fit its partition");
assert.equal(parts[2][1].toString("latin1", 48, 80).replace(/\0.*/s, ""), version, "the app has another version");   // the flasher reads it from a board
console.log(`ok  flasher holds ESP32-S3 firmware ${version}, ${parts[2][1].length} bytes`);
