#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""install and uninstall LOOM-8's engine plugins over USB (app/plugins.c).

  tools/loom_plugins.py list                      what is installed
  tools/loom_plugins.py install NAME... | all     by plugin or engine name (cane, voile, slice ...)
  tools/loom_plugins.py uninstall NAME... | all
  tools/loom_plugins.py install FILE.lplug...     add plugins built on their own (PLUGINS.md)
  tools/loom_plugins.py uninstall NAME...         remove them, by their names
  options: --pack FILE (default app/build/loom.plugins)

The pack comes from the same ./build.sh as the firmware on the FM-1: they carry the same build id. A .lplug file
needs no pack: it runs on any firmware with the same plugin interface. "all" means the pack's plugins.
An installed engine plays after the FM-1 is switched off and on; an uninstalled one stops at once.
Needs mido and a backend (pip install mido python-rtmidi)."""
import argparse
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from loom_samples import Link, pack7  # noqa: E402

INFO, ERASE, WRITE, END = 48, 49, 50, 51
XINFO, XERASE, XWRITE, XEND = 52, 53, 54, 55
SECTOR = 0x1000
ALIASES = {"cane": "braids", "voile": "braids", "slice": "sample", "drum": "kit", "drums": "kit"}
RC = {1: "size or offset", 2: "erase failed", 3: "write failed", 4: "plugin in use",
      5: "an added plugin is in its space: uninstall that first", 6: "the written data is wrong"}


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
    """-> (number of plugins, build id, running mask, mask in the flash)"""
    try:
        r = link.req(INFO, [], 5.0)
    except TimeoutError:
        sys.exit("no answer: is the FM-1 running a LOOM-8 build with plugins?")
    if len(r) < 10:
        sys.exit("this firmware has no plugin support")
    return r[0], num(r[1:6]), num(r[6:8]), num(r[8:10])


def check(r, what):
    if not r or r[-1]:
        sys.exit(f"{what} failed ({RC.get(r[-1], r[-1]) if r else 'no answer'})")


def install(link, k, name, image):
    check(link.req(ERASE, [k], 10.0), f"{name}: erase")
    for off in [*range(256, len(image), 256), 0]:
        args = [k, off & 0x7F, off >> 7 & 0x7F, off >> 14 & 0x7F] + pack7(image[off:off + 256])
        check(link.req(WRITE, args, 5.0), f"{name}: write at {off:#x}")
    check(link.req(END, [k], 10.0), f"{name}: check")


def read_lplug(path):
    """a .lplug file (tools/plugin_pack.py) -> {abi, engine, name, size, first, images}"""
    with zipfile.ZipFile(path) as z:
        f = dict(line.split(" ", 1) for line in z.read("index.txt").decode().splitlines())
        blob = z.read("images.bin")
    if f.get("lplug") != "1":
        raise ValueError(f"{path}: not a plugin file")
    size = int(f["size"])
    first, count = map(int, f["sectors"].split())
    if len(blob) != size * count:
        raise ValueError(f"{path}: cut short")
    return {"abi": int(f["abi"]), "engine": int(f["engine"]), "name": f["name"], "size": size, "first": first,
            "images": [blob[i * size:(i + 1) * size] for i in range(count)]}


def added(link):
    """-> (abi, the area's first flash sector, its map [0 free, 1 built, 2 added], [added plugins]); None: a
    firmware without added plugins"""
    try:
        r = link.req(XINFO, [], 5.0)
    except TimeoutError:
        return None
    if len(r) < 5 or len(r) < 5 + r[1]:
        return None
    n = r[1]
    lo, areas, plugs = num(r[2:4]), r[4:4 + n], []
    a = 5 + n
    for _ in range(r[4 + n]):
        engine, s, sectors, running = r[a:a + 4]
        name = bytes(r[a + 4:a + 15]).split(b"\0")[0].decode("ascii", "replace")
        plugs.append({"engine": engine, "sector": s, "sectors": sectors, "running": bool(running), "name": name})
        a += 15
    return r[0], lo, areas, plugs


def add(link, plug):
    """install a .lplug: into the highest free sectors (above what a firmware update writes)"""
    name = plug["name"]
    got = added(link)
    if got is None:
        sys.exit("no answer: is the FM-1 running a LOOM-8 build that takes added plugins?")
    abi, lo, area, plugs = got
    if abi != plug["abi"]:
        sys.exit(f"{name}: built for plugin interface {plug['abi']}, the firmware has {abi}: build it again")
    old = next((p for p in plugs if p["engine"] == plug["engine"]), None)
    if old and old["name"] != name:
        sys.exit(f"{name}: engine number {plug['engine']} is taken by {old['name']}: uninstall that first")
    need = (plug["size"] + SECTOR - 1) // SECTOR
    free = [x == 0 or bool(old) and old["sector"] <= i < old["sector"] + old["sectors"] for i, x in enumerate(area)]
    at = next((s for s in range(len(area) - need, -1, -1)
               if all(free[s:s + need]) and 0 <= lo + s - plug["first"] < len(plug["images"])), None)
    if at is None:
        sys.exit(f"{name}: no room: it needs {need * 4} KB in one piece and {sum(free) * 4} KB are free: "
                 "uninstall a plugin")
    image = plug["images"][lo + at - plug["first"]]
    if old:
        check(link.req(XERASE, [old["sector"], 0], 10.0), f"{name}: remove the old one")
    check(link.req(XERASE, [at, need], 20.0), f"{name}: erase")
    for off in [*range(256, len(image), 256), 0]:
        args = [at, off & 0x7F, off >> 7 & 0x7F, off >> 14 & 0x7F] + pack7(image[off:off + 256])
        check(link.req(XWRITE, args, 5.0), f"{name}: write at {off:#x}")
    check(link.req(XEND, [at], 10.0), f"{name}: check")


def remove(link, plugin):
    check(link.req(XERASE, [plugin["sector"], 0], 10.0), f"{plugin['name']}: uninstall")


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
    got = added(link)
    extra = got[3] if got else []
    if command == "list" and got:
        for p in extra:
            state = "installed" if p["running"] else "installed, plays after a restart"
            print(f"{p['name']:9} {p['sectors'] * 4:5} KB  {state:33} added, engine {p['engine']}")
        print(f"free for added plugins: {got[2].count(0) * 4} KB")
    if command == "uninstall":
        gone = [p for p in extra if p["name"] in words]
        for p in gone:
            remove(link, p)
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
        print("Switch the FM-1 off and on to play what was installed.")
        return
    if not pack:
        if command == "list":
            return
        sys.exit(f"{command}: no plugin pack (./build.sh makes it) for {' '.join(words) or 'nothing'}: "
                 "name an added plugin or a .lplug file")
    build, plugs = pack
    count, on_device, running, stored = info(link)
    if on_device != build or count != len(plugs):
        sys.exit(f"the FM-1's firmware (build {on_device:08X}) is not this pack's (build {build:08X}): "
                 "install the loom.fwsc built with the pack first")
    if command == "list":
        for k, name, image, engines in plugs:
            state = ("installed" if running >> k & stored >> k & 1 else
                     "installed, plays after a restart" if stored >> k & 1 else "not installed")
            print(f"{name:9} {len(image) / 1024:5.1f} KB  {state:33} {engines}")
        return
    if not words:
        sys.exit(f"{command}: name the plugins, or all")
    for k, name, image, _ in pick(words, plugs):
        if command == "install":
            if running >> k & stored >> k & 1:
                print(f"{name}: already installed")
                continue
            install(link, k, name, image)
            print(f"{name}: installed")
        elif not (running | stored) >> k & 1:
            print(f"{name}: not installed")
        else:
            check(link.req(ERASE, [k], 10.0), f"{name}: uninstall")
            print(f"{name}: uninstalled")
    if command == "install":
        print("Switch the FM-1 off and on to play what was installed.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("list", "install", "uninstall"))
    ap.add_argument("names", nargs="*")
    ap.add_argument("--pack", type=Path, default=Path(__file__).resolve().parents[1] / "app" / "build" / "loom.plugins")
    a = ap.parse_args()
    run(Link(), a.command, a.names, read_pack(a.pack) if a.pack.exists() else None)


if __name__ == "__main__":
    main()
