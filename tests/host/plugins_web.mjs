// SPDX-License-Identifier: MPL-2.0
// the plugins page's library (app/web/plugins/plugins.js, over the samples page's Link) against
// app/plugins.c built for the host: run by tests/host/plugins_test.py, its harness and a pack as arguments
import { spawn } from "node:child_process";
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";
import { Link, HDR } from "../../app/web/samples/loom_samples.js";
import { readPack, pluginInfo, installPlugin, removePlugin } from "../../app/web/plugins/plugins.js";

const [exe, packFile] = process.argv.slice(2);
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
assert.equal(pack.plugs.length, 12);

let i = await pluginInfo(link);
assert.deepEqual([i.build, i.count, i.running, i.stored], [pack.build, 12, 0, 0]);
for (const p of pack.plugs) await installPlugin(link, p);
i = await pluginInfo(link);
assert.deepEqual([i.running, i.stored], [0, 0xFFF], "stored, not running before a restart");
await restart();
assert.equal((await pluginInfo(link)).running, 0xFFF);
await assert.rejects(installPlugin({ retry: (c, a, ms) => (c === 49 ? Promise.resolve([0, 0]) : link.retry(c, a, ms)) },
                                   pack.plugs[0]), /in use/, "no write over a running plugin");
await removePlugin(link, pack.plugs[8]);
i = await pluginInfo(link);
assert.deepEqual([i.running, i.stored], [0xEFF, 0xEFF]);
await assert.rejects(readPack(new Uint8Array(100)), /not a plugin pack/);
dev.stdin.end();
console.log("plugins-web: ok");
