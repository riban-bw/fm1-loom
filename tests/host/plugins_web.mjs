// SPDX-License-Identifier: MPL-2.0
// the plugins page's library (app/web/plugins/plugins.js, over the samples page's Link) against
// app/plugins.c built for the host: run by tests/host/plugins_test.py, its harness and a pack as arguments
import { spawn } from "node:child_process";
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";
import { Link, HDR } from "../../app/web/samples/loom_samples.js";
import { readPack, pluginInfo, installPlugin, removePlugin, readPlug, addedInfo, addPlugin, removeAdded, relocate,
  marked } from "../../app/web/plugins/plugins.js";

const [exe, packFile, plugFile] = process.argv.slice(2);
const dev = spawn(exe, [], { stdio: ["pipe", "pipe", "inherit"] });
let got = Buffer.alloc(0), waiting = null;
dev.stdout.on("data", (d) => { got = Buffer.concat([got, d]); waiting?.(); });
const input = {};
function send(frame) {
  const body = Buffer.from(frame.slice(4, -1)), len = Buffer.alloc(4);
  assert(body.every((x) => x < 128), "a SysEx byte over 7 bits");
  len.writeUInt32LE(body.length);
  dev.stdin.write(Buffer.concat([len, body]));
  waiting = () => {
    if (got.length < 4 || got.length < 4 + got.readUInt32LE(0)) return;
    const n = got.readUInt32LE(0), r = got.subarray(4, 4 + n);
    got = got.subarray(4 + n);
    waiting = null;
    input.onmidimessage({ data: Uint8Array.from([0xF0, ...HDR, body[0], ...r, 0xF7]) });
  };
}
const link = new Link(input, { send });
const restart = () => link.req(0, []);
const pack = await readPack(new Uint8Array(readFileSync(packFile)));
assert.equal(pack.plugs.length, 11);

let i = await pluginInfo(link);
assert.deepEqual([i.build, i.count, i.running, i.stored, i.kept], [pack.build, 11, 0, 0, 0]);
for (const p of pack.plugs) await installPlugin(link, p, () => {}, pack.plugs);
i = await pluginInfo(link);
assert.deepEqual([i.running, i.stored], [0, 0x7FF], "stored, not running before a restart");
await restart();
assert.equal((await pluginInfo(link)).running, 0x7FF);
await assert.rejects(installPlugin(link, pack.plugs[0]), /another plugin is there/, "no write over a running plugin");
await removePlugin(link, pack.plugs[7]);
i = await pluginInfo(link);
assert.deepEqual([i.running, i.stored, i.kept], [0x77F, 0x77F, 0x80], "gone at once, its bytes kept");
assert.deepEqual(await installPlugin(link, pack.plugs[7]), [], "back over its own bytes");
assert.equal((await pluginInfo(link)).stored, 0x7FF);
await assert.rejects(readPack(new Uint8Array(100)), /not a plugin pack/);
const plug = await readPlug(new Uint8Array(readFileSync(plugFile)));
const ABI = Number(/#define LP_ABI (\d+)u/.exec(readFileSync(new URL("../../app/dsp/loomplug.h", import.meta.url), "utf8"))[1]);
assert.deepEqual([plug.name, plug.engine, plug.abi], ["grand", 15, ABI]);
{
  const img = relocate(plug, 0x5000), v = new DataView(img.buffer);
  assert.deepEqual([v.getUint32(12, true), v.getUint32(64, true), v.getUint32(149, true)],
    [0x5000, 0x1000000 + 0x5000 + 48, 0x1000000 + 0x5000 + 56], "moved: its header and its own addresses");
  assert.ok(marked(Uint8Array.from([0, 0, 0x41, 0x54]), 0xF04) && !marked(Uint8Array.from([0, 0, 0x41, 0x54]), 0xF03));
}
const at = await addPlugin(link, plug);
let x = await addedInfo(link);
assert.deepEqual(x.plugs.map((p) => [p.engine, p.id, p.at, p.running, p.name]), [[0, plug.id, at, false, "grand"]],
  "no engine till a restart");
assert.equal(at, Math.floor((x.area.units * x.area.align - plug.size) / 64) * 64, "at the top");
await addPlugin(link, plug);
await restart();
x = await addedInfo(link);
assert.equal(x.plugs.length, 1, "the same id: replaced");
assert.deepEqual([x.plugs[0].running, x.plugs[0].engine], [true, 15], "the engine it would like");
await assert.rejects(addPlugin(link, { ...plug, abi: 1 }), /interface/);
await removeAdded(link, x.plugs[0]);
assert.equal((await addedInfo(link)).plugs.length, 0);
dev.stdin.end();
console.log("plugins-web: ok");
