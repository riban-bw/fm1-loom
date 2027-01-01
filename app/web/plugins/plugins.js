// SPDX-License-Identifier: MPL-2.0
// LOOM-8's engine plugins over USB (app/plugins.c), for the plugins page; tools/loom_plugins.py does the
// same from the command line. The page inlines this after fm1ports.js and loom_samples.js
// (tools/plugins_page.py)
import { crc32, pack7 } from "../samples/loom_samples.js";

export const PL_INFO = 48, PL_ERASE = 49, PL_WRITE = 50, PL_END = 51;
export const PL_XINFO = 52, PL_XERASE = 53, PL_XWRITE = 54, PL_XMAP = 56, PL_XREMOVE = 57;
export const PL_RC = { 1: "a size or offset", 2: "erasing", 3: "writing", 4: "another plugin is there",
  6: "the written data is wrong", 7: "the flash there is not erased" };
const SECTOR = 0x1000, NEED_ERASE = 7;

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
  if (r.length < 12) throw new Error("This firmware has no engine plugins, or an older kind. Install this LOOM-8 build's firmware.");
  return { count: r[0], build: num(r.slice(1, 6)), running: num(r.slice(6, 8)), stored: num(r.slice(8, 10)),
    kept: num(r.slice(10, 12)) };
}

async function ask(link, cmd, args, ms, what) {
  const r = await link.retry(cmd, args, ms);
  const rc = r[r.length - 1];
  if (rc !== 0) throw new Error(`${what} failed: ${PL_RC[rc] || rc}.`);
  return r;
}

// the plugins' area (app/plugins.c PL_XINFO, PL_XMAP) -> { abi, align, units, lo (its flash offset), end (where the
// firmware's plugins end: an update writes up to there), plugs: [{ kind (1 the build's, 2 added), id (its index or
// engine), at (area offset), size, live, running, whole, crc, name }], erased: [a unit's bytes all erased] };
// null: a firmware without that
export async function areaInfo(link) {
  const r = await link.retry(PL_XINFO, [], 3000).catch(() => []);
  if (r.length < 7) return null;
  const align = r[1] * 16, plugs = [];
  let a = 7;
  for (let i = 0; i < r[6]; i++) {
    if (r.length < a + 13) return null;
    const p = { kind: r[a], id: r[a + 1], at: num(r.slice(a + 2, a + 4)) * align, size: num(r.slice(a + 4, a + 7)),
      live: !!(r[a + 7] & 1), running: !!(r[a + 7] & 2), whole: !!(r[a + 7] & 4), crc: num(r.slice(a + 8, a + 13)), name: null };
    a += 13;
    if (p.kind === 2) {
      const n = r.slice(a, a + 11);
      p.name = String.fromCharCode(...n.slice(0, n.indexOf(0) < 0 ? 11 : n.indexOf(0)));
      a += 11;
    }
    plugs.push(p);
  }
  const m = await link.retry(PL_XMAP, [], 3000);
  const units = num(m.slice(0, 2)), erased = [];
  for (const b of m.slice(2)) for (let j = 0; j < 7; j++) erased.push(!!((b >> j) & 1));
  erased.length = units;
  if (units !== num(r.slice(2, 4))) return null;
  const end = Math.max(0, ...plugs.filter((p) => p.kind === 1).map((p) => p.at + p.size));
  return { abi: r[0], align, units, lo: num(r.slice(4, 6)) * SECTOR, end: Math.ceil(end / align) * align, plugs, erased };
}

// image in pages of 256, its header's last (whole there only once all of it is): 0, or NEED_ERASE
async function write(link, image, req, what, progress) {
  const offs = [];
  for (let off = 256; off < image.length; off += 256) offs.push(off);
  offs.push(0);
  for (let i = 0; i < offs.length; i++) {
    const off = offs[i];
    const r = await link.retry(...req(off, pack7(image.subarray(off, off + 256))), 5000);
    const rc = r[r.length - 1];
    if (rc === NEED_ERASE) return NEED_ERASE;
    if (rc !== 0) throw new Error(`${what}: writing failed: ${PL_RC[rc] || rc}.`);
    progress((i + 1) / offs.length);
  }
  return 0;
}

const sectorsOf = (lo, hi) => { const s = []; for (let x = Math.floor(lo / SECTOR); x <= Math.floor((hi - 1) / SECTOR); x++) s.push(x); return s; };

async function erase(link, sectors, what) {
  const s = [...new Set(sectors)].sort((a, b) => a - b);
  while (s.length) {
    let n = 1;
    while (n < s.length && s[n] === s[0] + n && n < 127) n++;
    await ask(link, PL_XERASE, [s[0], n], 30000, `${what}: erasing`);
    s.splice(0, n);
  }
}

const fwWrite = (link, p, progress = () => {}) => write(link, p.image,
  (off, data) => [PL_WRITE, [p.k, off & 0x7F, (off >> 7) & 0x7F, (off >> 14) & 0x7F, ...data]], p.name, progress);

// the build's plugin p: over its own bytes if they are still there (written again, then taken back: no erase), else
// its sectors erased first, with the build's plugins beside it in them written again (all: the pack's plugins).
// -> the names of those written again
export async function installPlugin(link, p, progress = () => {}, all = []) {
  if (!(await fwWrite(link, p, progress))) {
    const r = await link.retry(PL_END, [p.k], 10000);
    if (r[r.length - 1] === 0) return [];
  }
  const a = await areaInfo(link);
  const me = a.plugs.find((q) => q.kind === 1 && q.id === p.k);
  const secs = new Set(sectorsOf(me.at, me.at + p.image.length));
  const near = a.plugs.filter((q) => q.live && !(q.kind === 1 && q.id === p.k) &&
    sectorsOf(q.at, q.at + q.size).some((x) => secs.has(x)));
  const others = [];
  for (const q of near) {
    if (q.kind === 2) throw new Error(`${q.name} is in ${p.name}'s space: remove ${q.name}, install ${p.name}, then ${q.name} again.`);
    const o = all.find((x) => x.k === q.id);
    if (!o) throw new Error(`${p.name} needs its flash erased, and plugin ${q.id} shares it.`);
    others.push(o);
  }
  for (const o of others) await ask(link, PL_ERASE, [o.k], 10000, `${p.name}: making room`);
  await erase(link, [...secs], p.name);
  if (await fwWrite(link, p, progress)) throw new Error(`${p.name}: not erased after an erase.`);
  await ask(link, PL_END, [p.k], 10000, `${p.name}: checking`);
  for (const o of others) {
    if (await fwWrite(link, o)) throw new Error(`${o.name}: not erased after an erase.`);
    await ask(link, PL_END, [o.k], 10000, `${o.name}: checking`);
  }
  return others.map((o) => o.name);
}

export const removePlugin = (link, p) => ask(link, PL_ERASE, [p.k], 10000, `${p.name}: removing`);

// ---- plugins built on their own (.lplug, PLUGINS.md): they need no pack, only the same plugin interface

// a .lplug file -> { abi, engine, name, size, base (the flash offset its image is linked for), image, relocs (the
// offsets of the words in it that hold an address of its own), presets (how many it brings) }
export async function readPlug(bytes) {
  const files = await unzip(bytes);
  const text = files.has("index.txt") ? new TextDecoder().decode(files.get("index.txt")) : "";
  const f = Object.fromEntries(text.trim().split("\n").map((l) => [l.split(" ")[0], l.slice(l.indexOf(" ") + 1)]));
  const image = files.get("image.bin"), rel = files.get("relocs.bin");
  if (f.lplug !== "2" || !image || !rel || image.length !== Number(f.size) || rel.length % 4) {
    throw new Error(f.lplug === "1" ? "an older kind of plugin file: build it again" : "not a plugin file (.lplug)");
  }
  const rv = new DataView(rel.buffer, rel.byteOffset, rel.byteLength);
  return { abi: Number(f.abi), engine: Number(f.engine), name: f.name, size: image.length, base: Number(f.base), image,
    relocs: Array.from({ length: rel.length / 4 }, (_, i) => rv.getUint32(4 * i, true)), presets: Number(f.presets || 0) };
}

// its image for flash offset at (tools/plugin_pack.py relocate)
export function relocate(plug, at) {
  const out = Uint8Array.from(plug.image), v = new DataView(out.buffer), d = at - plug.base;
  for (const r of plug.relocs) v.setUint32(r, (v.getUint32(r, true) + d) >>> 0, true);
  v.setUint32(12, at, true);
  v.setUint32(24, (v.getUint32(24, true) + d) >>> 0, true);
  v.setUint32(20, crc32(out.subarray(48)), true);
  return out;
}

// it would put an update record's mark ("AT" at 0xF06 of a sector) at area offset off
export function marked(image, off) {
  for (let p = off - (off % SECTOR) + 0xF06; p < off + image.length - 1; p += SECTOR) {
    if (p >= off && image[p - off] === 0x41 && image[p - off + 1] === 0x54) return true;
  }
  return false;
}

// -> { at (area offset), image, erases (the sectors to erase first) } or null: no room (tools/loom_plugins.py place)
export function placePlug(plug, a) {
  const { align, units, erased } = a, spu = SECTOR / align, m = Math.ceil(plug.size / align);
  const taken = new Set();
  for (const p of a.plugs) if (p.live) for (const s of sectorsOf(p.at, p.at + p.size)) taken.add(s);
  const kept = a.plugs.filter((p) => p.kind === 1 && p.whole && !p.live);
  const ok = erased.map((e, u) => e || !taken.has(Math.floor(u / spu)));
  const safe = Math.ceil(a.end / SECTOR) * SECTOR, cands = [];
  let run = 0;
  const runs = new Array(units);                 // (ok units from u on)
  for (let u = units - 1; u >= 0; u--) runs[u] = run = ok[u] ? run + 1 : 0;
  for (let u = units - m; u >= 0; u--) {
    if (runs[u] < m) continue;
    const lo = u * align, hi = lo + plug.size;
    const wipes = kept.filter((p) => p.at < hi && p.at + p.size > lo).length;
    const erases = new Set();
    for (let x = u; x < u + m; x++) if (!erased[x]) erases.add(Math.floor(x / spu));
    cands.push({ key: [lo >= safe ? 1 : 0, -wipes, -erases.size, u], lo, erases: [...erases] });
  }
  cands.sort((x, y) => { for (let i = 0; i < 4; i++) if (x.key[i] !== y.key[i]) return y.key[i] - x.key[i]; return 0; });
  for (const c of cands) {
    const image = relocate(plug, a.lo + c.lo);
    if (!marked(image, c.lo)) return { at: c.lo, image, erases: c.erases };
  }
  return null;
}

// the KB an added plugin may take: erased, or in sectors no plugin that is there has bytes in
export function freeKB(a) {
  const taken = new Set();
  for (const p of a.plugs) if (p.live) for (const s of sectorsOf(p.at, p.at + p.size)) taken.add(s);
  const spu = SECTOR / a.align;
  return Math.floor(a.erased.filter((e, u) => e || !taken.has(Math.floor(u / spu))).length * a.align / 1024);
}

// the added plugins that are there -> { abi, free (KB), plugs: [{ engine, name, at, size, running }] }; null: the
// firmware takes no added plugins
export async function addedInfo(link) {
  const a = await areaInfo(link);
  if (!a) return null;
  return { abi: a.abi, free: freeKB(a), area: a, plugs: a.plugs.filter((p) => p.kind === 2)
    .map((p) => ({ engine: p.id, name: p.name, at: p.at, size: p.size, running: p.running, u: p.at / a.align })) };
}

export const removeAdded = (link, p) => ask(link, PL_XREMOVE, [p.u & 0x7F, p.u >> 7], 10000, `${p.name}: removing`);

// where placePlug() says: erased flash first, above what a firmware update writes, sharing sectors
export async function addPlugin(link, plug, progress = () => {}) {
  let a = await areaInfo(link);
  if (!a) throw new Error("This firmware takes no added plugins. Install a LOOM-8 build that does.");
  if (a.abi !== plug.abi) throw new Error(`${plug.name} was built for plugin interface ${plug.abi}, the firmware has ${a.abi}: build it again.`);
  const old = a.plugs.filter((p) => p.kind === 2 && p.id === plug.engine);
  const other = old.find((p) => p.name !== plug.name);
  if (other) throw new Error(`Engine number ${plug.engine} is taken by ${other.name}: remove that first.`);
  for (const p of old) await removeAdded(link, { name: p.name, u: p.at / a.align });
  if (old.length) a = await areaInfo(link);
  const got = placePlug(plug, a);
  if (!got) {
    throw new Error(`No room for ${plug.name}: it needs ${(plug.size / 1024).toFixed(1)} KB in one piece and ` +
      `${freeKB(a)} KB are free. Remove a plugin.`);
  }
  if (got.erases.length) await erase(link, got.erases, plug.name);
  const { at, image } = got;
  if (await write(link, image, (off, data) => [PL_XWRITE, [(at + off) & 0x7F, ((at + off) >> 7) & 0x7F,
    ((at + off) >> 14) & 0x7F, ...data]], plug.name, progress)) throw new Error(`${plug.name}: not erased where it goes.`);
  const now = await areaInfo(link);   // (listed once it is whole and its CRC right)
  if (!now || !now.plugs.some((p) => p.kind === 2 && p.at === at && p.id === plug.engine))
    throw new Error(`${plug.name}: checking: it is not whole where it was written.`);
  return at;
}
