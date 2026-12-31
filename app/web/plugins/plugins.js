// SPDX-License-Identifier: MPL-2.0
// LOOM-8's engine plugins over USB (app/plugins.c), for the plugins page; tools/loom_plugins.py does the
// same from the command line. The page inlines this after fm1ports.js and loom_samples.js
// (tools/plugins_page.py)
import { pack7 } from "../samples/loom_samples.js";

export const PL_INFO = 48, PL_ERASE = 49, PL_WRITE = 50, PL_END = 51;
export const PL_RC = { 1: "a size or offset", 2: "erasing", 3: "writing", 4: "the plugin is in use", 6: "the written data is wrong" };

export async function unzip(bytes) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  let end = bytes.length - 22;
  while (end >= 0 && v.getUint32(end, true) !== 0x06054B50) end--;
  if (end < 0) throw new Error("not a plugin pack");
  const files = new Map();
  let at = v.getUint32(end + 16, true);
  for (let n = v.getUint16(end + 10, true); n > 0; n--) {
    const method = v.getUint16(at + 10, true), size = v.getUint32(at + 20, true), nlen = v.getUint16(at + 28, true);
    const local = v.getUint32(at + 42, true);
    const name = new TextDecoder().decode(bytes.subarray(at + 46, at + 46 + nlen));
    const from = local + 30 + v.getUint16(local + 26, true) + v.getUint16(local + 28, true);
    const data = bytes.subarray(from, from + size);
    if (method !== 0 && method !== 8) throw new Error("not a plugin pack");
    files.set(name, method === 0 ? data : new Uint8Array(await new Response(
      new Blob([data]).stream().pipeThrough(new DecompressionStream("deflate-raw"))).arrayBuffer()));
    at += 46 + nlen + v.getUint16(at + 30, true) + v.getUint16(at + 32, true);
  }
  return files;
}

export async function readPack(bytes) {
  const files = await unzip(bytes);
  if (!files.has("index.txt")) throw new Error("not a plugin pack");
  const lines = new TextDecoder().decode(files.get("index.txt")).trim().split("\n");
  const plugs = lines.slice(1).map((line) => {
    const [k, name, , , ...engines] = line.split(" ");
    const image = files.get(`${name}.bin`);
    if (!image) throw new Error("not a plugin pack");
    return { k: Number(k), name, image, engines: engines.join(" ") };
  });
  return { build: parseInt(lines[0].split(" ")[1], 16), plugs };
}

const num = (a) => a.reduce((s, x, i) => s + x * 128 ** i, 0);

export async function pluginInfo(link) {
  const r = await link.retry(PL_INFO, [], 3000).catch(() => []);
  if (r.length < 10) throw new Error("This firmware has no engine plugins. Install a LOOM-8 build that has them.");
  return { count: r[0], build: num(r.slice(1, 6)), running: num(r.slice(6, 8)), stored: num(r.slice(8, 10)) };
}

async function ask(link, cmd, args, ms, what) {
  const r = await link.retry(cmd, args, ms);
  const rc = r[r.length - 1];
  if (rc !== 0) throw new Error(`${what} failed: ${PL_RC[rc] || rc}.`);
}

export async function installPlugin(link, p, progress = () => {}) {
  await ask(link, PL_ERASE, [p.k], 10000, `${p.name}: erasing`);
  const offs = [];
  for (let off = 256; off < p.image.length; off += 256) offs.push(off);
  offs.push(0);
  for (let i = 0; i < offs.length; i++) {
    const off = offs[i];
    await ask(link, PL_WRITE, [p.k, off & 0x7F, (off >> 7) & 0x7F, (off >> 14) & 0x7F,
      ...pack7(p.image.subarray(off, off + 256))], 5000, `${p.name}: writing`);
    progress((i + 1) / offs.length);
  }
  await ask(link, PL_END, [p.k], 10000, `${p.name}: checking`);
}

export const removePlugin = (link, p) => ask(link, PL_ERASE, [p.k], 10000, `${p.name}: removing`);
