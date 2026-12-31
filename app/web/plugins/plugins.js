// SPDX-License-Identifier: MPL-2.0
// LOOM-8's engine plugins over USB (app/plugins.c), for the plugins page; tools/loom_plugins.py does the
// same from the command line. The page inlines this after fm1ports.js and loom_samples.js
// (tools/plugins_page.py)
import { pack7 } from "../samples/loom_samples.js";

export const PL_INFO = 48, PL_ERASE = 49, PL_WRITE = 50, PL_END = 51;
export const PL_XINFO = 52, PL_XERASE = 53, PL_XWRITE = 54, PL_XEND = 55;
export const PL_RC = { 1: "a size or offset", 2: "erasing", 3: "writing", 4: "the space is in use",
  5: "an added plugin is in its space: remove that first", 6: "the written data is wrong" };
const SECTOR = 0x1000;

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

// ---- plugins built on their own (.lplug, PLUGINS.md): they need no pack, only the same plugin interface

// a .lplug file -> { abi, engine, name, size, first, images, presets (how many it brings) }
export async function readPlug(bytes) {
  const files = await unzip(bytes);
  const text = files.has("index.txt") ? new TextDecoder().decode(files.get("index.txt")) : "";
  const f = Object.fromEntries(text.trim().split("\n").map((l) => [l.split(" ")[0], l.slice(l.indexOf(" ") + 1)]));
  const blob = files.get("images.bin");
  const size = Number(f.size), [first, count] = (f.sectors || "").split(" ").map(Number);
  if (f.lplug !== "1" || !blob || blob.length !== size * count) throw new Error("not a plugin file (.lplug)");
  return { abi: Number(f.abi), engine: Number(f.engine), name: f.name, size, first, presets: Number(f.presets || 0),
    images: Array.from({ length: count }, (_, i) => blob.subarray(i * size, (i + 1) * size)) };
}

// -> { abi, first (the area's first flash sector), area (0 free, 1 built, 2 added), plugs }; null: the
// firmware takes no added plugins
export async function addedInfo(link) {
  const r = await link.retry(PL_XINFO, [], 3000).catch(() => []);
  if (r.length < 5 || r.length < 5 + r[1]) return null;
  const n = r[1], plugs = [];
  let at = 5 + n;
  for (let i = 0; i < r[4 + n]; i++, at += 15) {
    const name = r.slice(at + 4, at + 15);
    plugs.push({ engine: r[at], sector: r[at + 1], sectors: r[at + 2], running: r[at + 3] === 1,
      name: String.fromCharCode(...name.slice(0, name.indexOf(0) < 0 ? 11 : name.indexOf(0))) });
  }
  return { abi: r[0], first: num(r.slice(2, 4)), area: Array.from(r.slice(4, 4 + n)), plugs };
}

export const removeAdded = (link, p) => ask(link, PL_XERASE, [p.sector, 0], 10000, `${p.name}: removing`);

// into the highest free sectors (above what a firmware update writes)
export async function addPlugin(link, plug, progress = () => {}) {
  const info = await addedInfo(link);
  if (!info) throw new Error("This firmware takes no added plugins. Install a LOOM-8 build that does.");
  const { abi, first, area, plugs } = info;
  if (abi !== plug.abi) throw new Error(`${plug.name} was built for plugin interface ${plug.abi}, the firmware has ${abi}: build it again.`);
  const old = plugs.find((p) => p.engine === plug.engine);
  if (old && old.name !== plug.name) throw new Error(`Engine number ${plug.engine} is taken by ${old.name}: remove that first.`);
  const need = Math.ceil(plug.size / SECTOR);
  const free = area.map((x, i) => x === 0 || (!!old && i >= old.sector && i < old.sector + old.sectors));
  let at = area.length - need;
  while (at >= 0 && !(free.slice(at, at + need).every(Boolean) && plug.images[first + at - plug.first])) at--;
  if (at < 0) {
    throw new Error(`No room for ${plug.name}: it needs ${need * 4} KB in one piece and ` +
      `${free.filter(Boolean).length * 4} KB are free. Remove a plugin.`);
  }
  const image = plug.images[first + at - plug.first];
  if (old) await removeAdded(link, old);
  await ask(link, PL_XERASE, [at, need], 20000, `${plug.name}: erasing`);
  const offs = [];
  for (let off = 256; off < image.length; off += 256) offs.push(off);
  offs.push(0);
  for (let i = 0; i < offs.length; i++) {
    const off = offs[i];
    await ask(link, PL_XWRITE, [at, off & 0x7F, (off >> 7) & 0x7F, (off >> 14) & 0x7F,
      ...pack7(image.subarray(off, off + 256))], 5000, `${plug.name}: writing`);
    progress((i + 1) / offs.length);
  }
  await ask(link, PL_XEND, [at], 10000, `${plug.name}: checking`);
}
