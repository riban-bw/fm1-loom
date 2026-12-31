#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""build one engine plugin into a .lplug file (PLUGINS.md).

  tools/plugin_pack.py plugins/NAME [-o FILE] [--wav FILE] [--no-check]

The folder holds NAME.c, and its presets in presets.py if it has any (tools/plugin_presets.py). The file goes to app/build/NAME.lplug unless -o says otherwise. --wav keeps the notes
it was tried with, to listen to. It needs fm1-base's open toolchain (as ./build.sh); the try needs a C compiler."""
import argparse
import array
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "base" / "tools"))
import build  # noqa: E402
sys.path.insert(0, str(ROOT / "tools"))
import plugin_presets  # noqa: E402

ABI, MAGIC, HDR, SECTOR, ID_FIRST, ENGINES, NAME_LEN = 1, 0x31584C4C, 48, 0x1000, 15, 4, 12
AREA_LO, AREA_HI = 0x70000, 0x97000


def xip(off):
    return 0x02000000 + off - 0x4000


def tool(name, *args):
    r = subprocess.run([str(build.open_tc() / name), *map(str, args)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"plugin: {name} failed:\n{r.stderr}")
    if r.stderr:
        print(r.stderr, end="", file=sys.stderr)
    return r.stdout


def try_it(src, wav):
    """compile the plugin for this computer and play it (tools/plugin_check.c)"""
    cc = os.environ.get("CC") or shutil.which("cc")
    if not cc:
        print("plugin   not tried: no C compiler")
        return
    with tempfile.TemporaryDirectory() as d:
        exe, raw = Path(d) / "check", Path(d) / "notes.f32"
        r = subprocess.run([cc, "-O1", "-std=c11", "-Wall", "-ffp-contract=off", f"-I{ROOT / 'app' / 'dsp'}",
                            f"-I{ROOT / 'base' / 'include'}", f'-DPLUGIN_SOURCE="{src}"', "-o", str(exe),
                            str(ROOT / "tools" / "plugin_check.c"), "-lm"])
        if r.returncode or subprocess.run([str(exe), str(raw)]).returncode:
            raise SystemExit(f"plugin: {src.name} did not pass (--no-check skips the try)")
        if wav:
            f = array.array("f", raw.read_bytes())
            pcm = array.array("h", (int(max(-1.0, min(1.0, x * 0.7)) * 32767) for x in f))
            with wave.open(str(wav), "wb") as w:
                w.setnchannels(2)
                w.setsampwidth(2)
                w.setframerate(44100)
                w.writeframes(pcm.tobytes())


def link(obj, tmp, off, presets=b""):
    """-> the image (header and body) linked for flash offset off, the presets (loomplug.h) after its code"""
    ld, elf, out = tmp / "p.ld", tmp / "p.elf", tmp / "p.bin"
    ld.write_text(f"""SECTIONS {{
    .img {xip(off) + HDR:#x} : {{ *(.text .text.*) *(.rodata .rodata.*) }}
    .data : {{ *(.data .data.*) }}
    .bss : {{ *(.bss .bss.*) *(COMMON) }}
    ASSERT(SIZEOF(.data) + SIZEOF(.bss) == 0, "a plugin has no RAM: no writable global or static variables")
}}
""")
    tool("ld.lld", "-e", "lp_plugin", "-T", ld, "-o", elf, obj)
    tool("llvm-objcopy", "-O", "binary", "-j", ".img", elf, out)
    body = out.read_bytes()
    desc = next((int(p[0], 16) for p in (l.split() for l in tool("llvm-nm", elf).splitlines())
                 if len(p) == 3 and p[2] == "lp_plugin"), None)
    if desc is None:
        raise SystemExit("plugin: no lp_desc_t named LP_SYMBOL")
    at = desc - xip(off) - HDR
    abi, engine = struct.unpack_from("<2I", body, at)
    name = body[at + 8:at + 8 + NAME_LEN].split(b"\0")[0]
    if abi != ABI:
        raise SystemExit(f"plugin: its .abi is {abi}: LP_ABI is {ABI}")
    if not ID_FIRST <= engine < ID_FIRST + ENGINES:
        raise SystemExit(f"plugin: .engine {engine}: {ID_FIRST}..{ID_FIRST + ENGINES - 1}")
    if not 1 <= len(name) < NAME_LEN or not all(33 <= c < 127 or c == 32 for c in name):
        raise SystemExit(f"plugin: .name: 1..{NAME_LEN - 1} plain characters")
    at = HDR + len(body) if presets else 0
    body += presets
    head = struct.pack("<8I16s", MAGIC, ABI, engine, off // SECTOR, len(body), zlib.crc32(body), desc, at, name)
    blob = head + body
    if any(blob[s + 0xF06:s + 0xF08] == b"AT" for s in range(0, len(blob), SECTOR)):
        raise SystemExit("plugin: it holds an update record's mark at 0xF06 of a sector: change its code a little")
    return blob, engine, name.decode()


def pack(folder, out=None, wav=None, check=True):
    folder = Path(folder).resolve()
    src = folder / f"{folder.name}.c"
    if not src.exists():
        raise SystemExit(f"plugin: {src}: not there (the source is named as its folder)")
    if check:
        try_it(src, wav)
    out = Path(out) if out else ROOT / "app" / "build" / f"{folder.name}.lplug"
    out.parent.mkdir(parents=True, exist_ok=True)
    presets = plugin_presets.blob(folder)
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        obj = tmp / "p.o"
        tool("clang", "-target", "pi32v2", f"-mcpu={build.CPU}", "-Os", "-ffp-contract=off", "-fno-builtin",
             "-fno-common", "-ffunction-sections", "-fdata-sections", "-Wall", "-Wno-unused-function",
             f"-I{ROOT / 'app' / 'dsp'}", f"-I{ROOT / 'base' / 'include'}", "-c", src, "-o", obj)
        images, engine, name = [], None, None
        first = AREA_LO // SECTOR
        size = len(link(obj, tmp, AREA_LO, presets)[0])
        sectors = (size + SECTOR - 1) // SECTOR
        for s in range(first, AREA_HI // SECTOR - sectors + 1):
            blob, engine, name = link(obj, tmp, s * SECTOR, presets)
            if len(blob) != size:
                raise SystemExit("plugin: its size depends on where it is linked")
            images.append(blob)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("index.txt", f"lplug 1\nabi {ABI}\nengine {engine}\nname {name}\nsize {size}\n"
                                f"sectors {first} {len(images)}\npresets {presets[0] if presets else 0}\n")
        z.writestr("images.bin", b"".join(images))
    print(f"plugin   {out}  {name}: engine {engine}, {size} B ({sectors * SECTOR // 1024} KB of flash), "
          f"{presets[0] if presets else 0} presets")
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder", type=Path)
    ap.add_argument("-o", "--out", type=Path)
    ap.add_argument("--wav", type=Path)
    ap.add_argument("--no-check", action="store_true")
    a = ap.parse_args()
    pack(a.folder, a.out, a.wav, not a.no_check)


if __name__ == "__main__":
    main()
