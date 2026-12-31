#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""install and uninstall LOOM-8's engine plugins over USB (app/plugins.c).

  tools/loom_plugins.py list                      what is installed
  tools/loom_plugins.py install NAME... | all     by plugin or engine name (cane, voile, slice ...)
  tools/loom_plugins.py uninstall NAME... | all
  options: --pack FILE (default app/build/loom.plugins)

The pack comes from the same ./build.sh as the firmware on the FM-1: they carry the same build id.
An installed engine plays after the FM-1 is switched off and on; an uninstalled one stops at once.
Needs mido and a backend (pip install mido python-rtmidi)."""
import argparse
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from loom_samples import Link, pack7  # noqa: E402

INFO, ERASE, WRITE, END = 48, 49, 50, 51
ALIASES = {"cane": "braids", "voile": "braids", "slice": "sample", "drum": "kit", "drums": "kit"}
RC = {1: "size or offset", 2: "erase failed", 3: "write failed", 4: "plugin in use", 6: "the written data is wrong"}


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
    if not a.pack.exists():
        sys.exit(f"{a.pack}: not there (./build.sh makes it)")
    run(Link(), a.command, a.names, read_pack(a.pack))


if __name__ == "__main__":
    main()
