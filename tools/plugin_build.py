#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""LOOM-8's firmware build with its engines as plugins (./build.sh runs this for the standard firmware).

fm1-base's build (base/tools/build.py, not changed) is run with three things added: -DLOOM_PLUGINS=1,
the app area ending at APP_END instead of 0x97000, and a linker script that puts each engine's sections
in a slot of its own between APP_END and 0x97000, one after another on ALIGN boundaries (so they share sectors,
app/plugins.c). After the link each slot is written out as a plugin image, checked, and packed into
app/build/NAME.plugins (tools/loom_plugins.py installs from it)."""
import os
import re
import struct
import subprocess
import sys
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "base" / "tools"))
import build  # noqa: E402
import plugin_pack  # noqa: E402

# the order is dsp/plug.h's PL_* (saved in each header)
NAMES = ("knit", "rayon", "jacquard", "bellows", "braids", "sample", "tulle", "lace", "tartan", "acid", "kit",
         "dirt", "motion", "delay", "reverb")
# what each holds, where that is not its name (the plugins page and loom_plugins.py list show it); the effects' groups
# are app/dsp/efx.c EFX_PLUG's
ENGINES = {"braids": "cane, voile", "sample": "sample, slice",
           "dirt": "effects: drive, rat, fold, crush, ring, tilt, tape, sampler, lofi",
           "motion": "effects: tremolo, gate, phaser, univibe, chorus, juno, autowah",
           "delay": "effect: delay", "reverb": "effects: reverb, rumble"}
# what each is, for the plugins page (the pack's about.txt: kind and description a line, as an added plugin's .about)
EFFECTS = ("dirt", "motion", "delay", "reverb")
ABOUT = {"knit": "the everyday subtractive synth", "rayon": "FM: e-pianos, bells, mallets",
         "jacquard": "wavetables, scanned and bent", "bellows": "an organ with a rotary speaker",
         "braids": "modelled instruments and voices", "sample": "plays a sample, or slices one",
         "tulle": "a cloud of grains from a sample", "lace": "struck and bowed resonators",
         "tartan": "a four-note chord from each key", "acid": "a TB-303 bass line",
         "kit": "drum kits: 30 models, any key", "dirt": "distortion and lofi grit",
         "motion": "modulation: sweeps and swirls", "delay": "rhythmic echoes",
         "reverb": "a reverb, and a dark rumble"}
assert all(len(a) < 32 for a in ABOUT.values()) and set(ABOUT) == set(NAMES)
ALIASES = {"cane": "braids", "voile": "braids", "slice": "sample", "drum": "kit", "drums": "kit",
           "drumline": "kit", "d909": "kit", "digisophie": "kit"}
# where the firmware ends and the plugins' area starts: the one trade between the two (code above the firmware's end is
# the area's bytes; a firmware built with a higher end takes room from the added plugins, one with a lower end gives
# it back). 0x7A000 until 2027-01 (the firmware was full), then 0x7C000 (8 KB more for the firmware), 0x74000 since the
# effects became plugins (their 32 KB out of the firmware and into the area: the same room left on each side)
APP_END_DEFAULT = 0x74000
APP_END = int(os.environ.get("LOOM_APP_END") or hex(APP_END_DEFAULT), 0)
DATA_LO = 0x97000
SECTOR = 0x1000
ALIGN = 64                  # (app/dsp/loomplug.h LP_ALIGN)
HDR = 32
MAGIC = 0x32504C4C          # (app/plugins.c PLUG_MAGIC)
MARK = struct.pack("<2I", 0x4D4F4F4C, 0x44495550)


def xip(off):
    return 0x02000000 + off - 0x4000


def tool(name, *args):
    r = subprocess.run([str(build.open_tc() / name), *map(str, args)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"plugins: {name} failed:\n{r.stderr}")
    return r.stdout


def section_sizes(objs):
    """each plugin's bytes in the objects, with room for alignment between them"""
    size = dict.fromkeys(NAMES, HDR)
    for o in objs:
        for line in tool("llvm-readelf", "-S", "--wide", o).splitlines():
            m = re.match(r"\s*\[\s*\d+\]\s+\.plug\.(\w+)\.(?:text|rodata)\S*\s+\S+\s+\S+\s+\S+\s+([0-9a-f]+)"
                         r"\s+\S+\s+\S*\s+\d+\s+\d+\s+(\d+)", line)
            if m:
                size[m[1]] += int(m[2], 16) + int(m[3])
    return size


def preinstalled():
    """the plugins the firmware package installs: LOOM_PLUGIN_LIST (names, commas or spaces), else the
    names in app/plugins.list; "all" and "none" stand for themselves"""
    text = os.environ.get("LOOM_PLUGIN_LIST")
    if text is None:
        text = "\n".join(line.split("#")[0] for line in (ROOT / "app" / "plugins.list").read_text().splitlines())
    want = set()
    for w in text.replace(",", " ").lower().split():
        if w == "all":
            want.update(NAMES)
        elif w != "none":
            n = ALIASES.get(w, w)
            if n not in NAMES:
                raise SystemExit(f"plugins: no plugin {w!r} (there are: {', '.join(NAMES)})")
            want.add(n)
    return [n for n in NAMES if n in want]


def layout(objs):
    """-> {name: (flash offset, slot bytes)}, on ALIGN boundaries, one after another from APP_END"""
    off, slots = APP_END, {}
    for n, s in section_sizes(objs).items():
        slots[n] = (off, (s + ALIGN - 1) // ALIGN * ALIGN)
        off += slots[n][1]
    used = off - APP_END
    print(f"plugins  {used / 1024:.1f} KB of {(DATA_LO - APP_END) // 1024} KB, packed (the rest is for added plugins)")
    if off > DATA_LO - SECTOR:                   # (the area's last sector: never the package's, app/plugins.c LP_REC)
        raise SystemExit(f"plugins: {off - (DATA_LO - SECTOR)} B too many: a lower LOOM_APP_END (now {APP_END:#x})")
    return slots


def script(ld, slots):
    text = ld.read_text()
    out = []
    for n, (off, size) in slots.items():
        out.append(f"""    .plug_{n} {xip(off):#x} : {{ __plug_{n}_lo = .; . += {HDR};
        KEEP(*(.plug.{n}.text .plug.{n}.text.*)) KEEP(*(.plug.{n}.rodata .plug.{n}.rodata.*)) }} > PLUG
    __plug_{n}_hi = {xip(off) + size:#x};
    ASSERT(SIZEOF(.plug_{n}) <= {size}, "plugin {n}: over its slot")""")
    text, n1 = re.subn(r"MEMORY\s*\{", f"MEMORY\n{{\n    PLUG (rx) : ORIGIN = {xip(APP_END):#x}, "
                       f"LENGTH = {DATA_LO - APP_END:#x}", text)
    out.append(f'    ASSERT(_etext <= {xip(APP_END):#x}, "the firmware runs into the plugins")')
    text, n2 = re.subn(r"\n\s*/DISCARD/", "\n" + "\n".join(out) + "\n    /DISCARD/", text)
    if n1 != 1 or n2 != 1:
        raise SystemExit(f"plugins: {ld.name}: MEMORY or /DISCARD/ not found")
    dst = build.OUT / "app_plugins.ld"
    dst.write_text(text)
    return dst


def check_refs(elf, slots):
    """no plugin may reach into another; the core may reach into a plugin only at the places listed in
    tools/plugin_refs.txt, each one behind a test that the plugin is installed"""
    ranges = [(xip(o), xip(o) + s, n) for n, (o, s) in slots.items()]

    def where(a):
        return next((n for lo, hi, n in ranges if lo <= a < hi), None)

    syms = []
    for line in tool("llvm-nm", "-n", "--defined-only", elf).splitlines():
        p = line.split()
        if len(p) == 3 and p[1] not in "aA" and not p[2].startswith((".L", "__plug_")):
            syms.append((int(p[0], 16), p[2]))
    addrs = [a for a, _ in syms]

    def name(a):
        import bisect
        i = bisect.bisect_right(addrs, a) - 1
        return syms[i][1].split(".")[0] if i >= 0 else "?"

    bad, used = [], set()
    for line in tool("llvm-readelf", "-r", "--wide", elf).splitlines():
        m = re.match(r"([0-9a-f]{8})\s+[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{8})\s+(\S+)(?:\s+([+-])\s+([0-9a-f]+))?", line)
        if not m:
            continue
        at, target = int(m[1], 16), int(m[3], 16) + (int(m[6], 16) * (-1 if m[5] == "-" else 1) if m[6] else 0)
        src, dst = where(at), where(int(m[3], 16))
        if m[4].startswith("__plug_") or dst is None or dst == src:
            continue
        t = name(target if where(target) == dst else int(m[3], 16))
        if src is not None:
            bad.append(f"plugin {src} ({name(at)}) reaches into plugin {dst} ({t})")
        else:
            used.add((name(at), dst, t))
    allowed = set()
    for line in (ROOT / "tools" / "plugin_refs.txt").read_text().splitlines():
        p = line.split("#")[0].split()
        if p:
            allowed.add(tuple(p))
    bad += [f"the core ({a}) reaches into plugin {p} ({t}): not in tools/plugin_refs.txt"
            for a, p, t in sorted(used) if (p, t) not in allowed]
    if bad:
        raise SystemExit("plugins:\n  " + "\n  ".join(sorted(set(bad))))


def main():
    args = set(sys.argv[1:])
    if args & {"--host", "--web", "--rfm1"} or os.environ.get("LOOM_CARD") == "1":
        return build.main()
    want = preinstalled()
    build.app_end = lambda: APP_END
    build.fm1pkg_make.XRES_WINDOWS = ((APP_END, DATA_LO), (0xE5000, 0xFC000))
    build.CFLAGS.append("-DLOOM_PLUGINS=1")
    real_tc, real_app = build.tc, build.build_app
    state = {}

    def tc(name, *a, **kw):
        a = list(a)
        if name == "pi32v2/bin/ld" and any(str(x) == str(build.OUT / (build.NAME + ".elf")) for x in a):
            i = a.index("-T") + 1
            state["slots"] = layout([x for x in a if str(x).endswith(".o")])
            a[i] = script(Path(a[i]), state["slots"])
            a[:0] = ["--emit-relocs", "--no-check-sections"]
        return real_tc(name, *a, **kw)

    def build_app():
        img, *rest = real_app()
        elf, slots = build.OUT / (build.NAME + ".elf"), state["slots"]
        check_refs(elf, slots)
        bodies = {}
        for n, (off, size) in slots.items():
            f = build.OUT / f"plug_{n}.bin"
            f.unlink(missing_ok=True)
            tool("llvm-objcopy", "-O", "binary", "-j", f".plug_{n}", elf, f)
            raw = f.read_bytes()
            f.unlink()
            if len(raw) <= HDR:
                raise SystemExit(f"plugins: {n} is empty")
            bodies[n] = raw[HDR:]
        ident = zlib.crc32(img + b"".join(bodies.values()))
        at = img.find(MARK)
        if at < 0 or img.find(MARK, at + 1) >= 0:
            raise SystemExit("plugins: plug_expect not found (once) in the image")
        img = img[:at + 8] + struct.pack("<I", ident) + img[at + 12:]
        (build.OUT / (build.NAME + ".bin")).write_bytes(img)
        pack = build.OUT / (build.NAME + ".plugins")
        region = bytearray(b"\xFF" * (max(o + s for o, s in slots.values()) - APP_END))
        every = bytearray(region)                    # (each at its place, installed or not: the mark's check)
        with zipfile.ZipFile(pack, "w", zipfile.ZIP_DEFLATED) as z:
            lines = [f"build {ident:08X}"]
            for i, (n, body) in enumerate(bodies.items()):
                # its state word (app/plugins.c PLUG_STATE) erased: there as written
                head = struct.pack("<6I", MAGIC, i, ident, len(body), zlib.crc32(body), 0xFFFFFFFF).ljust(HDR, b"\0")
                blob = head + body
                off, size = slots[n]
                every[off - APP_END:off - APP_END + len(blob)] = blob
                z.writestr(f"{n}.bin", blob)
                if n in want:
                    region[off - APP_END:off - APP_END + len(blob)] = blob
                lines.append(f"{i} {n} {len(blob)} {size} {ENGINES.get(n, n)}")
                print(f"plugin   {n:9} {len(blob):6} B  at {off:#x}")
            z.writestr("index.txt", "\n".join(lines) + "\n")
            z.writestr("about.txt", "".join(f"{n} {'effect' if n in EFFECTS else 'engine'} {ABOUT[n]}\n"
                                            for n in NAMES))
        # an update record's mark ("AT" at 0xF06 of a sector, base/include/plat.h): never, where each plugin goes
        # (APP_END is a sector's start)
        bad = [s for s in range(0, len(every), SECTOR) if every[s + 0xF06:s + 0xF08] == b"AT"]
        if bad:
            raise SystemExit(f"plugins: an update record's mark at {APP_END + bad[0] + 0xF06:#x}: change a plugin a little")
        print(f"plugins  {pack}  build {ident:08X}")
        for d in sorted(p for p in (ROOT / "plugins").iterdir() if p.is_dir() and p.name != "template"):
            # the added plugins beside the pack (none is in the firmware, PLUGINS.md): the site's plugins page offers them
            plugin_pack.pack(d, build.OUT / f"{d.name}.lplug", check=False)
        pre = build.OUT / "plugins-preinstall.bin"
        pre.write_bytes(region)
        build.CONF["extras"] = [*build.CONF.get("extras", []), f"{pre}@{APP_END:#x}"]
        print("plugins  installed with the firmware: " + (", ".join(want) or "none"))
        return (img, *rest)

    build.tc, build.build_app = tc, build_app
    return build.main()


if __name__ == "__main__":
    sys.exit(main())
