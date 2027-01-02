#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""an added plugin's presets: the recipes in its folder's presets.py (P(), as tools/presets/lib.py says, the engine
by the plugin's name) into the bytes its file carries after the code (app/dsp/loomplug.h says how they are laid out).
The plugin's knobs are read from its source (.knob and .xknob), so a recipe names them as the FM-1 shows them.

  tools/plugin_presets.py plugins/NAME OUT.h     the bytes as a C array, NAME_PRESETS (the host tests build it in)"""
import re
import runpy
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "presets"))
sys.path.insert(0, str(HERE))
import gen_presets  # noqa: E402
import lib  # noqa: E402

LP_PRESETS = 8    # loomplug.h


def knobs(src):
    """-> (name, its four knobs' names, its second page's four defaults) from the plugin's lp_desc_t"""
    text = re.sub(r"/\*.*?\*/", "", src.read_text(), flags=re.S)
    name = re.search(r'\.name\s*=\s*"([^"]*)"', text)

    def row(field):
        m = re.search(r"\." + field + r"\s*=\s*\{((?:\s*\{[^{}]*\}\s*,?)*)\s*\}", text)
        if not m:
            return []
        # each {"name", default, ..}: a names knob's string goes on with its names ("wave\0saw\0..", more strings or
        # a macro before the comma): the name is what comes before its first \0
        return [(k.group(1).split("\\0")[0], int(k.group(2)))
                for k in re.finditer(r'\{\s*"([^"]*)"[^,{}]*,\s*(\d+)', m.group(1))]
    if not name:
        raise SystemExit(f"plugin presets: {src}: no .name")
    kn, xk, yk, op = row("knob"), row("xknob"), row("yknob"), row("opt")
    if len(kn) != 4:
        raise SystemExit(f"plugin presets: {src}: four named knobs in .knob, to name in a recipe")
    pad = lambda r: tuple([d for _, d in r] + [0] * (4 - len(r)))   # noqa: E731
    return name.group(1), [k for k, _ in kn], pad(xk), pad(yk), pad(op)


def recipes(folder):
    """-> the plugin's name and its presets (lib.P's dicts), in its presets.py's order; none without one"""
    folder = Path(folder)
    f = folder / "presets.py"
    if not f.exists():
        return None, []
    name, kn, xdef, ydef, odef = knobs(folder / f"{folder.name}.c")
    if name in lib.KNOBS and name not in getattr(lib, "PLUGIN_ENGINES", ()):
        raise SystemExit(f"plugin presets: {name} is a firmware engine's name")
    lib.PLUGIN_ENGINES = getattr(lib, "PLUGIN_ENGINES", set()) | {name}
    lib.KNOBS[name], lib.X_DEF[name], lib.Y_DEF[name], lib.OPT_DEF[name] = kn, xdef, ydef, odef
    was = len(lib.PRESETS)
    runpy.run_path(str(f), run_name="presets." + name)
    ps = lib.PRESETS[was:]
    del lib.PRESETS[was:]
    for p in ps:
        if p["engine"] != name:
            raise SystemExit(f"plugin presets: {p['name']}: its engine is {p['engine']}, the plugin is {name}")
    if len(ps) > LP_PRESETS:
        raise SystemExit(f"plugin presets: {len(ps)} of them, {LP_PRESETS} at most")
    return name, ps


def blob(folder):
    """-> the presets' bytes (loomplug.h), b"" for none"""
    _, ps = recipes(folder)
    if not ps:
        return b""
    env = gen_presets.parse_enums()
    out = bytearray([len(ps)])
    for p in ps:
        vals = {}
        for k, v in gen_presets.fields(p).items():
            if k == "ENGINE":                         # (the plugin's own number: the firmware sets it)
                continue
            m = re.fullmatch(r"ME(\d+)", k)
            at = env["TP_ME0"] + int(m.group(1)) if m else env["TP_" + k]
            x = int(v) if v.lstrip("-").isdigit() else env[v]
            assert 0 <= x <= 255, (p["name"], k, x)
            vals[at] = x
        runs = []
        for i in sorted(vals):
            if runs and i == runs[-1][0] + len(runs[-1][1]) and len(runs[-1][1]) < 255:
                runs[-1][1].append(vals[i])
            else:
                runs.append((i, [vals[i]]))
        assert len(runs) < 256 and {i + k: x for i, v in runs for k, x in enumerate(v)} == vals
        name = p["name"].encode()
        out += bytes([env["RL_" + p["role"].upper()]]) + name + b"\0" + bytes([len(runs)])
        for i, v in runs:
            out += bytes([i & 0xFF, i >> 8, len(v)]) + bytes(v)
    return bytes(out)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    folder = Path(sys.argv[1])
    b = blob(folder)
    sym = re.sub(r"\W", "_", folder.resolve().name).upper() + "_PRESETS"
    body = ",".join(str(x) for x in b) or "0"
    Path(sys.argv[2]).write_text(f"/* made by tools/plugin_presets.py from {folder.name}/presets.py: do not edit */\n"
                                 f"static const unsigned char {sym}[] = {{{body}}};\n"
                                 f"#define {sym}_LEN {len(b)}u\n")


if __name__ == "__main__":
    main()
