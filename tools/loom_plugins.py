#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""install and uninstall LOOM-8's engine plugins over USB (app/plugins.c).

  tools/loom_plugins.py list                      what is installed
  tools/loom_plugins.py install NAME... | all     by plugin or engine name (cane, voile, slice ...)
  tools/loom_plugins.py uninstall NAME... | all
  tools/loom_plugins.py install FILE.lplug...     add plugins built on their own (PLUGINS.md)
  tools/loom_plugins.py uninstall NAME...         remove them, by their names
  tools/loom_plugins.py restart                   restart the FM-1, to play what was installed (not while it
                                                  plays or has changes not saved); install --restart does it after
  options: --pack FILE (default app/build/loom.plugins), --restart

The pack comes from the same ./build.sh as the firmware on the FM-1: they carry the same build id. A .lplug file
needs no pack: it runs on any firmware with the same plugin interface. "all" means the pack's plugins.
An installed engine plays after the FM-1 restarts (restart, or switch it off and on); an uninstalled one stops at
once. Uninstalling
keeps a plugin's bytes until their space is wanted, so the build's plugins come back at once; an added plugin goes
where there is room (anywhere in the plugins' area, sharing sectors), first above what a firmware update writes.
Needs mido and a backend (pip install mido python-rtmidi)."""
import argparse
import struct
import sys
import zipfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from loom_samples import Link, pack7  # noqa: E402

XINFO, XERASE, XWRITE, XMAP, XREMOVE, XRESTART = 52, 53, 54, 56, 57, 58   # (48..51: the build's plugins' own, until 2027-01)
SECTOR = 0x1000
NEED_ERASE = 7
ENGINES = 16                               # (app/dsp/loomplug.h LP_ENGINES: the added engines at most)
EFFECTS = 16                               # (LP_EFFECTS: the added effects at most)
ADDED = (2, 3)                             # (PL_XINFO's kinds: an added engine, an added effect)
ALIASES = {"cane": "braids", "voile": "braids", "slice": "sample", "drum": "kit", "drums": "kit"}
RC = {1: "size or offset", 2: "erase failed", 3: "write failed", 4: "another plugin is there",
      6: "the written data is wrong", 7: "the flash there is not erased",
      8: "not now: the FM-1 is playing or has changes not saved (stop it and save, then restart)"}


def read_pack(path):
    """-> (build id, [(index, name, image, engines)])"""
    with zipfile.ZipFile(path) as z:
        lines = z.read("index.txt").decode().splitlines()
        build = int(lines[0].split()[1], 16)
        plugs = []
        for line in lines[1:]:
            i, name, _, _, engines = line.split(" ", 4)
            plugs.append((int(i), name, z.read(name + ".bin"), engines))
    return build, plugs


def num(a):
    return sum(x << (7 * k) for k, x in enumerate(a))


def info(link):
    """-> (number of plugins, build id, running mask, mask there in the flash, mask whole there but removed): the
    build's plugins, from area()"""
    a = area(link)
    if a is None:
        sys.exit("no answer, or a firmware without plugins (install this build's firmware)")
    fw = [p for p in a["plugs"] if p["kind"] == 1]
    mask = lambda f: sum(1 << p["id"] for p in fw if f(p))   # noqa: E731
    return (len(fw), a["build"], mask(lambda p: p["running"]), mask(lambda p: p["live"]),
            mask(lambda p: p["whole"] and not p["live"]))


def check(r, what):
    if not r or r[-1]:
        sys.exit(f"{what} failed ({RC.get(r[-1], r[-1]) if r else 'no answer'})")


def area(link):
    """-> what the plugins' area holds (app/plugins.c PL_XINFO, PL_XMAP): {abi, align, units, lo (its flash offset),
    build (the build's plugin id), end (where the firmware's plugins end: a firmware update writes up to there),
    plugs: [{kind (1 the build's, 2 an added engine, 3 an added effect), id (its index, or what it runs as: an engine's
    number, an effect's place (app/dsp/efx.h EF_PLUG0..); 0 none yet), at (area offset),
    size, live, running, whole; added: pid (its plugin id), name}], erased: [a unit's bytes all erased]}; None: a
    firmware without that"""
    plugs, r = [], None
    while r is None or len(plugs) < r[11]:     # (in parts: as many entries as a reply holds, then from the next)
        try:
            r = link.req(XINFO, [len(plugs)], 5.0)
        except TimeoutError:
            return None
        if len(r) < 12:
            return None
        align, a, got = r[1] * 16, 12, len(plugs)
        while a < len(r) and len(plugs) < r[11]:
            if len(r) < a + 8:
                return None
            p = {"kind": r[a], "id": r[a + 1], "at": num(r[a + 2:a + 4]) * align, "size": num(r[a + 4:a + 7]),
                 "live": bool(r[a + 7] & 1), "running": bool(r[a + 7] & 2), "whole": bool(r[a + 7] & 4), "name": None}
            a += 8
            if p["kind"] in ADDED:
                if len(r) < a + 15:
                    return None
                p["pid"] = num(r[a:a + 4])
                p["name"] = bytes(r[a + 4:a + 15]).split(b"\0")[0].decode("ascii", "replace")
                a += 15
            plugs.append(p)
        if len(plugs) == got and len(plugs) < r[11]:
            return None                        # (a reply with none: not this firmware's)
    m = link.req(XMAP, [], 5.0)
    units = num(m[:2])
    erased = [bool(b >> j & 1) for b in m[2:] for j in range(7)][:units]
    if units != num(r[2:4]) or len(erased) != units:
        return None
    end = max([p["at"] + p["size"] for p in plugs if p["kind"] == 1] + [0])
    return {"abi": r[0], "align": align, "units": units, "lo": num(r[4:6]) * SECTOR, "build": num(r[6:11]),
            "end": -(-end // align) * align, "plugs": plugs, "erased": erased}


def write(link, image, req, what):
    """image in pages of 256, its header's last (so it is whole there only once all of it is): 0, or NEED_ERASE"""
    for off in [*range(256, len(image), 256), 0]:
        r = req(off, pack7(image[off:off + 256]))
        if r and r[-1] == NEED_ERASE:
            return NEED_ERASE
        check(r, f"{what}: write at {off:#x}")
    return 0


def erase(link, sectors, what):
    """the area's sectors, in runs"""
    sectors = sorted(set(sectors))
    while sectors:
        n = 1
        while n < len(sectors) and sectors[n] == sectors[0] + n and n < 127:
            n += 1
        check(link.req(XERASE, [sectors[0], n], 30.0), f"{what}: erase")
        sectors = sectors[n:]


def sectors_of(lo, hi):
    return range(lo // SECTOR, (hi - 1) // SECTOR + 1)


def units(at, align=64):
    return [at // align & 0x7F, at // align >> 7]


def fw_of(a, k):
    return next(p for p in a["plugs"] if p["kind"] == 1 and p["id"] == k)


def fw_write(link, at, k, image):
    """the build's plugin k's image into its slot at area offset at: 0, or NEED_ERASE"""
    return write(link, image, lambda off, data: link.req(XWRITE, [(at + off) & 0x7F, (at + off) >> 7 & 0x7F,
                                                                  (at + off) >> 14 & 0x7F] + data, 5.0), f"plugin {k}")


def fw_take(link, k):
    """after its writes: the build's plugin k whole there, taken back if its state said removed (its old bytes
    written again). True: it is there"""
    me = fw_of(area(link), k)
    if me["whole"] and not me["live"]:
        check(link.req(XREMOVE, units(me["at"]), 10.0), f"plugin {k}: take back")
        me = fw_of(area(link), k)
    return me["whole"] and me["live"]


def install(link, k, name, image, images=None):
    """the build's plugin k: over its own bytes if they are still there (written again, then taken back: no erase),
    else its sectors erased first, with the build's plugins beside it in them written again (images: k -> image)"""
    a = area(link)
    me = fw_of(a, k)
    if not fw_write(link, me["at"], k, image) and fw_take(link, k):
        return []
    a = area(link)
    secs = set(sectors_of(me["at"], me["at"] + len(image)))
    near = [p for p in a["plugs"] if p["live"] and not (p["kind"] == 1 and p["id"] == k) and
            secs & set(sectors_of(p["at"], p["at"] + p["size"]))]
    for p in near:
        if p["kind"] in ADDED:
            sys.exit(f"{name}: {p['name']} is in its space: uninstall {p['name']}, install {name}, then "
                     f"{p['name']} again")
        if not images or p["id"] not in images:
            sys.exit(f"{name}: needs its sectors erased, and plugin {p['id']} shares them")
    for p in near:
        check(link.req(XREMOVE, units(p["at"]), 10.0), f"{name}: make room")
    erase(link, secs, name)
    if fw_write(link, me["at"], k, image):
        sys.exit(f"{name}: not erased after an erase")
    if not fw_take(link, k):
        sys.exit(f"{name}: check failed (the written data is wrong)")
    for p in near:
        if fw_write(link, p["at"], p["id"], images[p["id"]]):
            sys.exit(f"plugin {p['id']}: not erased after an erase")
        if not fw_take(link, p["id"]):
            sys.exit(f"plugin {p['id']}: check failed (the written data is wrong)")
    return [p["id"] for p in near]


def read_lplug(path):
    """a .lplug file (tools/plugin_pack.py) -> {abi, kind ("engine" or "effect"), engine (the one it would like, 0
    any), id, name, size, base, image, relocs}"""
    with zipfile.ZipFile(path) as z:
        f = dict(line.split(" ", 1) for line in z.read("index.txt").decode().splitlines())
        if f.get("lplug") != "1":
            raise ValueError(f"{path}: not a plugin file (tools/plugin_pack.py)")
        blob, rel = z.read("image.bin"), z.read("relocs.bin")
    if len(blob) != int(f["size"]) or len(rel) % 4:
        raise ValueError(f"{path}: cut short")
    return {"abi": int(f["abi"]), "kind": f["kind"], "engine": int(f["engine"]), "id": int(f["id"]),
            "name": f["name"], "size": len(blob),
            "base": int(f["base"]), "image": blob, "relocs": list(struct.unpack(f"<{len(rel) // 4}I", rel))}


def relocate(plug, at):
    """its image for flash offset at (tools/plugin_pack.py relocate)"""
    d, out = at - plug["base"], bytearray(plug["image"])
    for r in plug["relocs"]:
        struct.pack_into("<I", out, r, (struct.unpack_from("<I", out, r)[0] + d) & 0xFFFFFFFF)
    struct.pack_into("<I", out, 12, at)
    struct.pack_into("<I", out, 24, (struct.unpack_from("<I", out, 24)[0] + d) & 0xFFFFFFFF)
    struct.pack_into("<I", out, 20, zlib.crc32(bytes(out[48:])))
    return bytes(out)


def marked(image, off):
    """it would put an update record's mark ("AT" at 0xF06 of a sector) at area offset off"""
    return any(image[p - off:p - off + 2] == b"AT" for p in range(off - off % SECTOR + 0xF06, off + len(image) - 1, SECTOR)
               if p >= off)


def place(plug, a):
    """-> (area offset, its image there, the sectors to erase first) or None: no room. Where the flash is erased, or
    in sectors no plugin that is there has bytes in; first above what a firmware update writes, then where a removed
    plugin of the build's is not (it comes back without a write), then with the fewest erases, then the highest"""
    align, spu, units = a["align"], SECTOR // a["align"], a["units"]
    m = -(-plug["size"] // align)
    live = [(p["at"], p["at"] + p["size"]) for p in a["plugs"] if p["live"]]
    kept = [(p["at"], p["at"] + p["size"]) for p in a["plugs"] if p["kind"] == 1 and p["whole"] and not p["live"]]
    taken = {s for lo, hi in live for s in sectors_of(lo, hi)}
    er = a["erased"]
    ok = [er[u] or u // spu not in taken for u in range(units)]
    safe = -(-a["end"] // SECTOR) * SECTOR
    cands = []
    for u in range(units - m, -1, -1):
        if not all(ok[u:u + m]):
            continue
        lo, hi = u * align, u * align + plug["size"]
        wipes = sum(1 for k0, k1 in kept if k0 < hi and k1 > lo)
        erases = {x // spu for x in range(u, u + m) if not er[x]}
        cands.append(((lo >= safe, -wipes, -len(erases), u), lo, erases))
    for _, lo, erases in sorted(cands, reverse=True):
        image = relocate(plug, a["lo"] + lo)
        if not marked(image, lo):
            return lo, image, erases
    return None


def free_kb(a):
    live = [(p["at"], p["at"] + p["size"]) for p in a["plugs"] if p["live"]]
    taken = {s for lo, hi in live for s in sectors_of(lo, hi)}
    spu = SECTOR // a["align"]
    return sum(1 for u in range(a["units"]) if a["erased"][u] or u // spu not in taken) * a["align"] // 1024


def added(link):
    """the added plugins that are there: [{kind ("engine", "effect"), engine (what it runs as: 0 none till a
    restart), id, name, at, size, running}]; None: a firmware without them"""
    a = area(link)
    return None if a is None else [{"kind": "effect" if p["kind"] == 3 else "engine", "engine": p["id"], "id": p["pid"],
                                    "name": p["name"], "at": p["at"], "size": p["size"], "running": p["running"]}
                                   for p in a["plugs"] if p["kind"] in ADDED]


def add(link, plug):
    """install a .lplug where place() says"""
    name = plug["name"]
    a = area(link)
    if a is None:
        sys.exit("no answer: is the FM-1 running a LOOM-8 build that takes added plugins?")
    if a["abi"] != plug["abi"]:
        sys.exit(f"{name}: built for plugin interface {plug['abi']}, the firmware has {a['abi']}: build it again")
    kind = 3 if plug.get("kind") == "effect" else 2
    old = [p for p in a["plugs"] if p["kind"] in ADDED and p["pid"] == plug["id"]]   # (an older one: replaced)
    others = [p["name"] for p in a["plugs"] if p["kind"] == kind and p["pid"] != plug["id"]]
    most, what = (EFFECTS, "effects") if kind == 3 else (ENGINES, "engines")
    if len(others) >= most:
        sys.exit(f"{name}: {most} added {what} at most, and {', '.join(others)} are installed: uninstall one")
    for p in old:
        check(link.req(XREMOVE, [p["at"] // a["align"] & 0x7F, p["at"] // a["align"] >> 7], 10.0),
              f"{name}: remove the old one")
    a = area(link) if old else a
    got = place(plug, a)
    if got is None:
        sys.exit(f"{name}: no room: it needs {plug['size'] / 1024:.1f} KB in one piece and {free_kb(a)} KB are free: "
                 "uninstall a plugin")
    at, image, erases = got
    if erases:
        erase(link, erases, name)
    if write(link, image, lambda off, data: link.req(XWRITE, [(at + off) & 0x7F, (at + off) >> 7 & 0x7F,
                                                              (at + off) >> 14 & 0x7F] + data, 5.0), name):
        sys.exit(f"{name}: not erased where it goes")
    got = area(link)                           # (listed once it is whole and its CRC right)
    if not got or not any(p["kind"] in ADDED and p["at"] == at and p["pid"] == plug["id"] for p in got["plugs"]):
        sys.exit(f"{name}: check: it is not whole where it was written")
    return at


def remove(link, plugin, align=64):
    u = plugin["at"] // align
    check(link.req(XREMOVE, [u & 0x7F, u >> 7], 10.0), f"{plugin['name']}: uninstall")


def pick(words, plugs):
    if [w.lower() for w in words] == ["all"]:
        return plugs
    by_name = {p[1]: p for p in plugs}
    out = []
    for w in words:
        n = ALIASES.get(w.lower(), w.lower())
        if n not in by_name:
            sys.exit(f"no plugin {w!r}: there are {', '.join(by_name)}")
        if by_name[n] not in out:
            out.append(by_name[n])
    return out


def run(link, command, words, pack):
    """pack: read_pack()'s, or None (only added plugins can be listed, installed and uninstalled then)"""
    files = [w for w in words if w.lower().endswith(".lplug")]
    words = [w for w in words if w not in files]
    if files and command != "install":
        sys.exit("uninstall a plugin by its name, not its file")
    a = area(link)
    extra = [p for p in a["plugs"] if p["kind"] in ADDED] if a else []
    if command == "list" and a:
        for p in extra:
            state = "installed" if p["running"] else "installed, plays after a restart"
            print(f"{p['name']:9} {p['size'] / 1024:5.1f} KB  {state:33} added "
                  + ("effect" if p["kind"] == 3 else "engine" + (f" {p['id']}" if p["id"] else "")))
        print(f"free for added plugins: {free_kb(a)} KB")
    if command == "uninstall":
        gone = [p for p in extra if p["name"] in words]
        for p in gone:
            remove(link, p, a["align"])
            print(f"{p['name']}: uninstalled")
        words = [w for w in words if w not in {p["name"] for p in gone}]
        if gone and not words:
            return
    for f in files:
        try:
            plug = read_lplug(f)
        except (OSError, KeyError, ValueError, zipfile.BadZipFile) as e:
            sys.exit(f"{f}: {e}")
        add(link, plug)
        print(f"{plug['name']}: installed")
    if files and not words:
        print("Restart the FM-1 (restart, or switch it off and on) to play what was installed.")
        return
    if not pack:
        if command == "list":
            return
        sys.exit(f"{command}: no plugin pack (./build.sh makes it) for {' '.join(words) or 'nothing'}: "
                 "name an added plugin or a .lplug file")
    build, plugs = pack
    count, on_device, running, stored, kept = info(link)
    if on_device != build or count != len(plugs):
        sys.exit(f"the FM-1's firmware (build {on_device:08X}) is not this pack's (build {build:08X}): "
                 "install the loom.fwsc built with the pack first")
    if command == "list":
        for k, name, image, engines in plugs:
            state = ("installed" if running >> k & stored >> k & 1 else
                     "installed, plays after a restart" if stored >> k & 1 else
                     "not installed (its flash kept: installs at once)" if kept >> k & 1 else "not installed")
            print(f"{name:9} {len(image) / 1024:5.1f} KB  {state:33} {engines}")
        return
    if not words:
        sys.exit(f"{command}: name the plugins, or all")
    images = {k: image for k, _, image, _ in plugs}
    for k, name, image, _ in pick(words, plugs):
        if command == "install":
            if running >> k & stored >> k & 1:
                print(f"{name}: already installed")
                continue
            again = install(link, k, name, image, images)
            print(f"{name}: installed" + (f" (and {', '.join(plugs[j][1] for j in again)} written again beside it)"
                                          if again else ""))
            _, _, running, stored, kept = info(link)
        elif not stored >> k & 1:
            print(f"{name}: not installed")
        else:
            check(link.req(XREMOVE, units(fw_of(area(link), k)["at"]), 10.0), f"{name}: uninstall")
            print(f"{name}: uninstalled")
    if command == "install":
        print("Restart the FM-1 (restart, or switch it off and on) to play what was installed.")


def restart(link):
    """the FM-1 restarted (app/plugins.c PL_XRESTART): what was installed plays; exits if it is busy"""
    check(link.req(XRESTART, [], 5.0), "restart")
    print("The FM-1 is restarting.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("list", "install", "uninstall", "restart"))
    ap.add_argument("names", nargs="*")
    ap.add_argument("--pack", type=Path, default=Path(__file__).resolve().parents[1] / "app" / "build" / "loom.plugins")
    ap.add_argument("--restart", action="store_true", help="restart the FM-1 after installing")
    a = ap.parse_args()
    link = Link()
    if a.command == "restart":
        restart(link)
        return
    run(link, a.command, a.names, read_pack(a.pack) if a.pack.exists() else None)
    if a.restart and a.command == "install":
        restart(link)


if __name__ == "__main__":
    main()
