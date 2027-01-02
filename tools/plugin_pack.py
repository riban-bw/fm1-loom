#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""build one engine or effect plugin into a .lplug file (PLUGINS.md).

  tools/plugin_pack.py plugins/NAME [-o FILE] [--wav FILE] [--no-check]
  tools/plugin_pack.py --id NAME           (the id a plugin named NAME has: to keep it when renaming one)

The folder holds NAME.c, and its presets in presets.py if it has any (tools/plugin_presets.py; an engine's). The file
goes to app/build/NAME.lplug unless -o says otherwise. --wav keeps the notes it was tried with (an effect: its sound,
wet, then half dry), to listen to. It needs fm1-base's open toolchain (as ./build.sh); the try needs a C compiler."""
import argparse
import array
import os
import re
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

MAGIC, HDR, SECTOR, ALIGN, ID_FIRST, ENGINES, NAME_LEN = 0x32584C4C, 48, 0x1000, 64, 15, 16, 12
ABI = int(re.search(r"#define LP_ABI (\d+)u", (Path(__file__).resolve().parent.parent / "app" / "dsp" / "loomplug.h")
                    .read_text()).group(1))   # (loomplug.h's, so the two never differ)
STATE_MAX, STATE_DEF = 3072, 272           # (app/dsp/loomplug.h LP_STATE_MAX, LP_STATE_BYTES)
AREA_LO, AREA_HI = 0x70000, 0x97000
# the relocations that hold an address of the plugin's own: a 4-byte word, low byte first, that many bytes into the
# place the linker names (pi32v2: a data word; a 32-bit move's immediate after its two bytes of opcode)
WORD_AT = {"R_PI32V2_ABS32": 0, "R_PI32V2_MOV_ABS32": 2}
DESC_STATE = 108                           # lp_desc_t.state's place (loomplug.h checks it)
_LP = (ROOT / "app" / "dsp" / "loomplug.h").read_text()
FX = int(re.search(r"#define LP_FX (0x[0-9A-Fa-f]+)u", _LP).group(1), 16)   # an effect's lp_fx_desc_t.kind
FX_MEM_MAX = int(re.search(r"#define LP_FX_MEM_MAX (\d+)u", _LP).group(1))
FX_MEM = 52                                # lp_fx_desc_t.mem's place (loomplug.h checks it)
FX_ABOUT = 60                              # and .about's
ENG_ABOUT = 180                            # lp_desc_t.about's (loomplug.h checks it)
FX_ABOUT_LEN = int(re.search(r"#define LP_ABOUT_LEN (\d+)", _LP).group(1))


ID_BITS, ID_NONE = 28, 64                  # (loomplug.h LP_ID_BITS, LP_ID_NONE)


def id_of(name):
    """a plugin's id from its name (when its lp_desc_t.id is 0): a CRC of it, in LP_ID_BITS, never 0 or LP_ID_NONE"""
    i = zlib.crc32(name.encode() if isinstance(name, str) else name) & ((1 << ID_BITS) - 1)
    return i if i not in (0, ID_NONE) else i ^ 1 << (ID_BITS - 1)


def xip(off):
    return 0x02000000 + off - 0x4000


def tool(name, *args):
    r = subprocess.run([str(build.open_tc() / name), *map(str, args)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"plugin: {name} failed:\n{r.stderr}")
    if r.stderr:
        print(r.stderr, end="", file=sys.stderr)
    return r.stdout


def is_effect(src):
    """its source defines an effect (an lp_fx_desc_t), not an engine"""
    return re.search(r"\blp_fx_desc_t\s+LP_SYMBOL\b", Path(src).read_text()) is not None


def try_it(src, wav):
    """compile the plugin for this computer and play it (tools/plugin_check.c; an effect: tools/plugin_fx_check.c)"""
    cc = os.environ.get("CC") or shutil.which("cc")
    if not cc:
        print("plugin   not tried: no C compiler")
        return
    with tempfile.TemporaryDirectory() as d:
        exe, raw = Path(d) / "check", Path(d) / "notes.f32"
        r = subprocess.run([cc, "-O1", "-std=c11", "-Wall", "-ffp-contract=off", f"-I{ROOT / 'app' / 'dsp'}",
                            f"-I{ROOT / 'base' / 'include'}", f'-DPLUGIN_SOURCE="{src}"', "-o", str(exe),
                            str(ROOT / "tools" / ("plugin_fx_check.c" if is_effect(src) else "plugin_check.c")), "-lm"])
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
    """-> (the image (header and body) linked for flash offset off, the presets (loomplug.h) after its code, the engine
    it would like (0 any), its id, its name, the offsets in it of the words that hold an address of its own)"""
    ld, elf, out = tmp / "p.ld", tmp / "p.elf", tmp / "p.bin"
    ld.write_text(f"""SECTIONS {{
    .img {xip(off) + HDR:#x} : {{ *(.text .text.*) *(.rodata .rodata.*) }}
    .data : {{ *(.data .data.*) }}
    .bss : {{ *(.bss .bss.*) *(COMMON) }}
    ASSERT(SIZEOF(.data) + SIZEOF(.bss) == 0, "a plugin has no RAM: no writable global or static variables")
}}
""")
    tool("ld.lld", "-e", "lp_plugin", "--emit-relocs", "-T", ld, "-o", elf, obj)
    tool("llvm-objcopy", "-O", "binary", "-j", ".img", elf, out)
    body = out.read_bytes()
    desc = next((int(p[0], 16) for p in (l.split() for l in tool("llvm-nm", elf).splitlines())
                 if len(p) == 3 and p[2] == "lp_plugin"), None)
    if desc is None:
        raise SystemExit("plugin: no lp_desc_t named LP_SYMBOL")
    at = desc - xip(off) - HDR
    abi, engine, pid = struct.unpack_from("<3I", body, at)
    about = b""
    name = body[at + 12:at + 12 + NAME_LEN].split(b"\0")[0]
    if abi != ABI:
        raise SystemExit(f"plugin: its .abi is {abi}: LP_ABI is {ABI}")
    if engine == FX:                          # (an effect: its memory)
        mem = struct.unpack_from("<I", body, at + FX_MEM)[0]
        if mem > FX_MEM_MAX:
            raise SystemExit(f"plugin: .mem {mem}: at most {FX_MEM_MAX} bytes")
    elif engine and not ID_FIRST <= engine < ID_FIRST + ENGINES:
        raise SystemExit(f"plugin: .engine {engine}: 0 (any) or {ID_FIRST}..{ID_FIRST + ENGINES - 1}")
    raw = body[at + (FX_ABOUT if engine == FX else ENG_ABOUT):][:FX_ABOUT_LEN]
    about = raw.split(b"\0")[0]
    if len(raw) < FX_ABOUT_LEN or len(about) >= FX_ABOUT_LEN or not all(33 <= c < 127 or c == 32 for c in about):
        raise SystemExit(f"plugin: .about: up to {FX_ABOUT_LEN - 1} plain characters")
    pid = pid or id_of(name)
    if not 0 < pid < 1 << ID_BITS or pid == ID_NONE:
        raise SystemExit(f"plugin: .id {pid:#x}: 1..{(1 << ID_BITS) - 1:#x}, not {ID_NONE}")
    if not 1 <= len(name) < NAME_LEN or not all(33 <= c < 127 or c == 32 for c in name):
        raise SystemExit(f"plugin: .name: 1..{NAME_LEN - 1} plain characters")
    state = struct.unpack_from("<H", body, at + DESC_STATE)[0] if engine != FX and at + DESC_STATE + 2 <= len(body) else 0
    if state > STATE_MAX:
        raise SystemExit(f"plugin: .state {state}: at most {STATE_MAX} bytes")
    relocs = []
    for line in tool("llvm-readelf", "-r", "--wide", elf).splitlines():
        m = line.split()
        if len(m) >= 3 and m[2].startswith("R_PI32V2_"):
            if m[2] in WORD_AT:
                relocs.append(int(m[0], 16) - xip(off) + WORD_AT[m[2]])
    at = HDR + len(body) if presets else 0
    body += presets
    head = struct.pack("<9I12s", MAGIC, ABI, pid, off, len(body), zlib.crc32(body), desc, at, 0xFFFFFFFF, name)
    return head + body, engine, pid, name.decode(), sorted(relocs), about.decode()


def relocate(blob, relocs, base, at):
    """the image linked for flash offset base, moved to at (what the installers do: app/web/plugins/plugins.js)"""
    d, out = at - base, bytearray(blob)
    for r in relocs:
        struct.pack_into("<I", out, r, (struct.unpack_from("<I", out, r)[0] + d) & 0xFFFFFFFF)
    struct.pack_into("<I", out, 12, at)
    struct.pack_into("<I", out, 24, struct.unpack_from("<I", out, 24)[0] + d)
    struct.pack_into("<I", out, 20, zlib.crc32(bytes(out[HDR:])))
    return bytes(out)


def pack(folder, out=None, wav=None, check=True):
    folder = Path(folder).resolve()
    src = folder / f"{folder.name}.c"
    if not src.exists():
        raise SystemExit(f"plugin: {src}: not there (the source is named as its folder)")
    if check:
        try_it(src, wav)
    out = Path(out) if out else ROOT / "app" / "build" / f"{folder.name}.lplug"
    out.parent.mkdir(parents=True, exist_ok=True)
    presets = b"" if is_effect(src) else plugin_presets.blob(folder)   # (an effect has none)
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        obj = tmp / "p.o"
        tool("clang", "-target", "pi32v2", f"-mcpu={build.CPU}", "-Os", "-ffp-contract=off", "-fno-builtin",
             "-fno-common", "-ffunction-sections", "-fdata-sections", "-Wall", "-Wno-unused-function",
             f"-I{ROOT / 'app' / 'dsp'}", f"-I{ROOT / 'base' / 'include'}", "-c", src, "-o", obj)
        blob, engine, pid, name, relocs, about = link(obj, tmp, AREA_LO, presets)
        # its relocations checked: moved to other places, it is what the linker makes there, byte for byte
        for at in (AREA_LO + 0x1040, AREA_HI - ALIGN * ((len(blob) + ALIGN - 1) // ALIGN), AREA_LO + 0x12345 // ALIGN * ALIGN):
            there = link(obj, tmp, at, presets)[0]
            if relocate(blob, relocs, AREA_LO, at) != there:
                raise SystemExit(f"plugin: moved to {at:#x} it differs from its link there (an address the "
                                 "relocations miss: a kind of reference tools/plugin_pack.py does not know)")
    size, fx = len(blob), engine == FX
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("index.txt", f"lplug 1\nabi {ABI}\nkind {'effect' if fx else 'engine'}\nengine {0 if fx else engine}\n"
                                f"id {pid}\nname {name}\nsize {size}\nbase {AREA_LO}\npresets {presets[0] if presets else 0}\n"
                                + (f"about {about}\n" if about else ""))
        z.writestr("image.bin", blob)
        z.writestr("relocs.bin", struct.pack(f"<{len(relocs)}I", *relocs))
    what = "an effect" if fx else f"engine {engine or 'any'}"
    print(f"plugin   {out}  {name}: id {pid:07X}, {what}, {size} B of flash ({len(relocs)} relocations), "
          f"{presets[0] if presets else 0} presets")
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder", type=Path, nargs="?")
    ap.add_argument("-o", "--out", type=Path)
    ap.add_argument("--wav", type=Path)
    ap.add_argument("--no-check", action="store_true")
    ap.add_argument("--id", metavar="NAME", help="print the id a plugin of that name has (to keep it when renaming: "
                    "its lp_desc_t .id)")
    a = ap.parse_args()
    if a.id:
        print(f"{id_of(a.id):#09x}")
    elif a.folder:
        pack(a.folder, a.out, a.wav, not a.no_check)
    else:
        ap.error("a plugin's folder, or --id NAME")


if __name__ == "__main__":
    main()
