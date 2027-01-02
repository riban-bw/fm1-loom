// SPDX-License-Identifier: MPL-2.0
// LOOM-8's engine and effect plugins over USB (app/plugins.c), for the plugins page; tools/loom_plugins.py does the
// same from the command line. The page inlines this after fm1ports.js and loom_samples.js
// (tools/plugins_page.py)
import { crc32, pack7 } from "../samples/loom_samples.js";

export const ENGINES = 16;  // (app/dsp/loomplug.h LP_ENGINES: the added engines at most, as the RAM allows)
export const EFFECTS = 16;  // (LP_EFFECTS: the added effects at most)
const added = (p) => p.kind === 2 || p.kind === 3;   // (PL_XINFO's kinds: an added engine, an added effect)
export const PL_XINFO = 52, PL_XERASE = 53, PL_XWRITE = 54, PL_XMAP = 56, PL_XREMOVE = 57, PL_XRESTART = 58;   // (48..51 until 2027-01)
export const PL_RC = { 1: "a size or offset", 2: "erasing", 3: "writing", 4: "another plugin is there",
  6: "the written data is wrong", 7: "the flash there is not erased", 8: "busy" };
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
  const about = new Map();   // (about.txt: name, kind, what it is; a pack without it: all engines, no description)
  for (const line of files.has("about.txt") ? new TextDecoder().decode(files.get("about.txt")).trim().split("\n") : []) {
    const [name, kind, ...text] = line.split(" ");
    about.set(name, { kind, about: text.join(" ") });
  }
  const plugs = lines.slice(1).map((line) => {
    const [k, name, , , ...engines] = line.split(" ");
    const image = files.get(`${name}.bin`);
    if (!image) throw new Error("not a plugin pack");
    const a = about.get(name) || { kind: "engine", about: "" };
    return { k: Number(k), name, image, engines: engines.join(" "), kind: a.kind, about: a.about };
  });
  return { build: parseInt(lines[0].split(" ")[1], 16), plugs };
}

const num = (a) => a.reduce((s, x, i) => s + x * 128 ** i, 0);

// the build's plugins (from areaInfo) -> { count, build, running, stored (there), kept (whole there but removed) }
// (masks by plugin index)
export async function pluginInfo(link) {
  const a = await areaInfo(link);
  if (!a) throw new Error("This firmware has no plugins. Install this LOOM-8 build's firmware.");
  const fw = a.plugs.filter((p) => p.kind === 1), mask = (f) => fw.reduce((m, p) => (f(p) ? m | (1 << p.id) : m), 0);
  return { count: fw.length, build: a.build, running: mask((p) => p.running), stored: mask((p) => p.live),
    kept: mask((p) => p.whole && !p.live) };
}

async function ask(link, cmd, args, ms, what) {
  const r = await link.retry(cmd, args, ms);
  const rc = r[r.length - 1];
  if (rc !== 0) throw new Error(`${what} failed: ${PL_RC[rc] || rc}.`);
  return r;
}

// the plugins' area (app/plugins.c PL_XINFO, PL_XMAP) -> { abi, align, units, lo (its flash offset), build (the build's
// plugin id), end (where the firmware's plugins end: an update writes up to there), plugs: [{ kind (1 the build's, 2
// an added engine, 3 an added effect), id (its index, or what it runs as: an engine's number, an effect's place; 0
// none yet), at (area offset), size, live, running, whole; added:
// pid (its plugin id), name }], erased: [a unit's bytes all
// erased] }; null: a firmware without that
export async function areaInfo(link) {
  const plugs = [];
  let r = null, align = 0;
  while (!r || plugs.length < r[11]) {   // (in parts: as many entries as a reply holds, then from the next)
    r = await link.retry(PL_XINFO, [plugs.length], 3000).catch(() => []);
    if (r.length < 12) return null;
    align = r[1] * 16;
    const got = plugs.length;
    let a = 12;
    while (a < r.length && plugs.length < r[11]) {
      if (r.length < a + 8) return null;
      const p = { kind: r[a], id: r[a + 1], at: num(r.slice(a + 2, a + 4)) * align, size: num(r.slice(a + 4, a + 7)),
        live: !!(r[a + 7] & 1), running: !!(r[a + 7] & 2), whole: !!(r[a + 7] & 4), name: null };
      a += 8;
      if (added(p)) {
        if (r.length < a + 15) return null;
        p.pid = num(r.slice(a, a + 4));
        const n = r.slice(a + 4, a + 15);
        p.name = String.fromCharCode(...n.slice(0, n.indexOf(0) < 0 ? 11 : n.indexOf(0)));
        a += 15;
      }
      plugs.push(p);
    }
    if (plugs.length === got && plugs.length < r[11]) return null;   // (a reply with none: not this firmware's)
  }
  const m = await link.retry(PL_XMAP, [], 3000);
  const units = num(m.slice(0, 2)), erased = [];
  for (const b of m.slice(2)) for (let j = 0; j < 7; j++) erased.push(!!((b >> j) & 1));
  erased.length = units;
  if (units !== num(r.slice(2, 4))) return null;
  const end = Math.max(0, ...plugs.filter((p) => p.kind === 1).map((p) => p.at + p.size));
  return { abi: r[0], align, units, lo: num(r.slice(4, 6)) * SECTOR, build: num(r.slice(6, 11)),
    end: Math.ceil(end / align) * align, plugs, erased };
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

const units = (at) => [(at / 64) & 0x7F, (at / 64) >> 7];
const fwOf = (a, k) => a.plugs.find((q) => q.kind === 1 && q.id === k);

// the build's plugin p's image into its slot at area offset at: 0, or NEED_ERASE
const fwWrite = (link, at, p, progress = () => {}) => write(link, p.image, (off, data) => [PL_XWRITE,
  [(at + off) & 0x7F, ((at + off) >> 7) & 0x7F, ((at + off) >> 14) & 0x7F, ...data]], p.name, progress);

// after its writes: the build's plugin k whole there, taken back if its state said removed (its old bytes written
// again) -> it is there
async function fwTake(link, k, name) {
  let me = fwOf(await areaInfo(link), k);
  if (me.whole && !me.live) {
    await ask(link, PL_XREMOVE, units(me.at), 10000, `${name}: taking it back`);
    me = fwOf(await areaInfo(link), k);
  }
  return me.whole && me.live;
}

// the build's plugin p: over its own bytes if they are still there (written again, then taken back: no erase), else
// its sectors erased first, with the build's plugins beside it in them written again (all: the pack's plugins).
// -> the names of those written again
export async function installPlugin(link, p, progress = () => {}, all = []) {
  let a = await areaInfo(link);
  const me = fwOf(a, p.k);
  if (!(await fwWrite(link, me.at, p, progress)) && (await fwTake(link, p.k, p.name))) return [];
  a = await areaInfo(link);
  const secs = new Set(sectorsOf(me.at, me.at + p.image.length));
  const near = a.plugs.filter((q) => q.live && !(q.kind === 1 && q.id === p.k) &&
    sectorsOf(q.at, q.at + q.size).some((x) => secs.has(x)));
  const others = [];
  for (const q of near) {
    if (added(q)) throw new Error(`${q.name} is in ${p.name}'s space: remove ${q.name}, install ${p.name}, then ${q.name} again.`);
    const o = all.find((x) => x.k === q.id);
    if (!o) throw new Error(`${p.name} needs its flash erased, and plugin ${q.id} shares it.`);
    others.push({ o, at: q.at });
  }
  for (const { o, at } of others) await ask(link, PL_XREMOVE, units(at), 10000, `${p.name}: making room for ${o.name}`);
  await erase(link, [...secs], p.name);
  if (await fwWrite(link, me.at, p, progress)) throw new Error(`${p.name}: not erased after an erase.`);
  if (!(await fwTake(link, p.k, p.name))) throw new Error(`${p.name}: checking failed: the written data is wrong.`);
  for (const { o, at } of others) {
    if (await fwWrite(link, at, o)) throw new Error(`${o.name}: not erased after an erase.`);
    if (!(await fwTake(link, o.k, o.name))) throw new Error(`${o.name}: checking failed: the written data is wrong.`);
  }
  return others.map(({ o }) => o.name);
}

export async function removePlugin(link, p) {
  const me = fwOf(await areaInfo(link), p.k);
  if (me && me.live) await ask(link, PL_XREMOVE, units(me.at), 10000, `${p.name}: removing`);
}

// ---- plugins built on their own (.lplug, PLUGINS.md): they need no pack, only the same plugin interface

// a .lplug file -> { abi, kind ("engine" or "effect"), about (an effect's description, or ""), engine (the one it would like, 0 any), id, name, size, base (the flash offset its image is
// linked for), image, relocs (the
// offsets of the words in it that hold an address of its own), presets (how many it brings) }
export async function readPlug(bytes) {
  const files = await unzip(bytes);
  const text = files.has("index.txt") ? new TextDecoder().decode(files.get("index.txt")) : "";
  const f = Object.fromEntries(text.trim().split("\n").map((l) => [l.split(" ")[0], l.slice(l.indexOf(" ") + 1)]));
  const image = files.get("image.bin"), rel = files.get("relocs.bin");
  if (f.lplug !== "1" || !image || !rel || image.length !== Number(f.size) || rel.length % 4) {
    throw new Error("not a plugin file (.lplug)");
  }
  const rv = new DataView(rel.buffer, rel.byteOffset, rel.byteLength);
  return { abi: Number(f.abi), kind: f.kind, about: f.about || "", engine: Number(f.engine), id: Number(f.id), name: f.name,
    size: image.length,
    base: Number(f.base), image,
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

// the added plugins that are there -> { abi, free (KB), plugs: [{ kind ("engine", "effect"), engine (what it runs
// as: 0 none till a restart), id, name, at, size, running }] }; null: the
// firmware takes no added plugins
export async function addedInfo(link) {
  const a = await areaInfo(link);
  if (!a) return null;
  return { abi: a.abi, free: freeKB(a), area: a, plugs: a.plugs.filter(added)
    .map((p) => ({ kind: p.kind === 3 ? "effect" : "engine", engine: p.id, id: p.pid, name: p.name, at: p.at, size: p.size, running: p.running,
      u: p.at / a.align })) };
}

export const removeAdded = (link, p) => ask(link, PL_XREMOVE, [p.u & 0x7F, p.u >> 7], 10000, `${p.name}: removing`);

// the FM-1 restarted, so what was installed plays (app/plugins.c PL_XRESTART): it answers first, then goes off USB for
// a few seconds; refused while it plays or has changes not saved
export async function restartDevice(link) {
  const r = await link.req(PL_XRESTART, [], 3000);
  if (r[r.length - 1] === 8) {
    throw new Error("The FM-1 is playing, or has changes that aren't saved yet. Stop it and save the project, " +
      "then press Restart again.");
  }
  if (r[r.length - 1]) throw new Error(`Restarting the FM-1 failed (${PL_RC[r[r.length - 1]] || r[r.length - 1]}).`);
}

// where placePlug() says: erased flash first, above what a firmware update writes, sharing sectors
export async function addPlugin(link, plug, progress = () => {}) {
  let a = await areaInfo(link);
  if (!a) throw new Error("This firmware takes no added plugins. Install a LOOM-8 build that does.");
  if (a.abi !== plug.abi) throw new Error(`${plug.name} was built for plugin interface ${plug.abi}, the firmware has ${a.abi}: build it again.`);
  const kind = plug.kind === "effect" ? 3 : 2, most = kind === 3 ? EFFECTS : ENGINES;
  const old = a.plugs.filter((p) => added(p) && p.pid === plug.id);   // (an older one: replaced)
  const others = a.plugs.filter((p) => p.kind === kind && p.pid !== plug.id).map((p) => p.name);
  if (others.length >= most) {
    throw new Error(`${most} added ${kind === 3 ? "effects" : "engines"} at most, and ${others.join(", ")} are ` +
      "installed: remove one first.");
  }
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
  if (!now || !now.plugs.some((p) => added(p) && p.at === at && p.pid === plug.id))
    throw new Error(`${plug.name}: checking: it is not whole where it was written.`);
  return at;
}
