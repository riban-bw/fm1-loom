#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""install and uninstall end to end: tools/loom_plugins.py against app/plugins.c built for the host over a
flash of its own (NOR: an erase sets a sector's bits, a write only clears them)."""
import os
import random
import shutil
import re
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import loom_plugins as lp  # noqa: E402
from plugin_pack import id_of  # noqa: E402

samples = (ROOT / "app" / "samples.c").read_text()
# the added effects' first place (app/dsp/efx.h: the catalog's EF_* up to it)
_efx = (ROOT / "app" / "dsp" / "efx.h").read_text()
EF_PLUG0 = _efx[_efx.index("enum { EF_OFF"):_efx.index("EF_PLUG0")].count(",")


def cut(start, end):
    i = samples.index(start)
    return samples[i:samples.index(end, i)]


HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plug.h"
#include "loomplug.h"
#define AREA 0x1D000u                             /* the plugins' area, as the firmware's (116 KB) */
static uint8_t flash[AREA];
static uint32_t erases;
#define PLAT_XDATA0_LO 0u
#define PLAT_XDATA0_HI AREA
/* the test's plugins say their descriptor's address as if the flash were read at 0x1000000 */
#define LP_DESC_OFF(p, off, desc) ((desc) - (0x1000000u + (off)))
static const lp_desc_t *eng[LP_ENGINES];
static void synth_plugin_set(int e, const lp_desc_t *d) { eng[e - LP_ID_FIRST] = d; }
static uint32_t eng_id[LP_ENGINES];
static void synth_plugin_id_set(int e, uint32_t id) { eng_id[e - LP_ID_FIRST] = id; }
static const uint8_t *eng_ps[LP_ENGINES];
static int synth_plugin_presets_set(int e, const uint8_t *ps, uint32_t len) { (void)len; eng_ps[e - LP_ID_FIRST] = ps; return 1; }
enum { EF_PLUG0 = /*EF_PLUG0*/ };                 /* (dsp/efx.h's: the added effects' places) */
static const lp_fx_desc_t *fxd[LP_EFFECTS];
static uint32_t fx_id[LP_EFFECTS];
static void efx_lp_set(int p, const lp_fx_desc_t *d, uint32_t id) { fxd[p] = d; fx_id[p] = d ? id : 0u; }
static const uint32_t SLOT_OFF[NPLUG] = {/*OFFS*/}, SLOT_SIZE[NPLUG] = {/*SIZES*/};
#define PLUG_SLOT_OFF(k) SLOT_OFF[k]
#define PLUG_SLOT_SIZE(k) SLOT_SIZE[k]
volatile uint32_t synth_plugins;
static const void *code_window;
static void plat_code_window(const void *end) { code_window = end; }
static const uint8_t *plat_data(uint32_t off) { return flash + off; }
static int plat_data_erase(uint32_t off) { memset(flash + off, 0xFF, 0x1000); erases++; return off % 0x1000u; }
static uint32_t plat_lock(void) { return 0; }
static void plat_unlock(uint32_t f) { (void)f; }
static int sb_data_write(uint32_t off, const uint8_t *p, uint32_t n)
{
    while (n--)
        flash[off++] &= *p++;
    return 0;
}
static uint32_t st_crc32(const void *p, uint32_t n)   /* (fm1-base's storage.c has the firmware's) */
{
    const uint8_t *b = p;
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *b++;
        for (int i = 0; i < 8; i++)
            c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}
static struct { int playing; } seq;              /* (PL_XRESTART's: busy while playing or not saved) */
static int dirty;
static int ui_dirty(void) { return dirty; }
static uint32_t plat_ms(void) { return 0; }
static uint32_t plat_sysex_queued(void) { return 0; }
static void plat_yield(void) {}
static int restarts;
static void plat_restart(void) { restarts++; }
static struct { uint8_t b[400]; uint32_t n; } rp;
static uint8_t io[4096];
#define sb_buf io
""" + cut("static void rp_byte(", "static void rp_text(") + cut("static uint32_t rp_unpack(", "static int sb_flash(") + r"""
#include "plugins.c"
int main(void)
{
    static uint8_t f[2048];
    memset(flash, 0xFF, sizeof flash);
    plug_expect_set();
    plug_boot();
    if (code_window != flash + sizeof flash) {
        fputs("plug_boot left the plugins outside the guard's code window\n", stderr);
        return 1;
    }
    for (;;) {
        uint32_t n;
        if (fread(&n, 4, 1, stdin) != 1 || fread(f, 1, n, stdin) != n)
            return 0;
        rp.n = 0;
        if (f[0] == 0) {                          /* (the test's own: a restart, the erases so far, the flash) */
            plug_boot();
        } else if (f[0] == 1) {
            rp.b[0] = (uint8_t)(erases & 0x7F);
            rp.b[1] = (uint8_t)(erases >> 7 & 0x7F);
            rp.n = 2;
        } else if (f[0] == 4) {                   /* (the test's: playing or not, changes saved or not; restarts so far) */
            seq.playing = f[1];
            dirty = f[2];
            rp.b[0] = (uint8_t)restarts;
            rp.n = 1;
        } else if (f[0] == 3) {                   /* (a firmware update's loader: raw bytes, a sector erased first) */
            uint32_t off;
            memcpy(&off, f + 1, 4);
            if (off % 0x1000u == 0u)
                memset(flash + off, 0xFF, 0x1000);
            memcpy(flash + off, f + 5, n - 5);
        } else if (f[0] == 2) {
            n = AREA;
            fwrite(&n, 4, 1, stdout);
            fwrite(flash, 1, AREA, stdout);
            fflush(stdout);
            continue;
        } else {
            plug_frame(f[0], f + 1, n - 1);
            if (plug_restart_due) {               /* (as app.c's app_sysex: the reply, then the restart) */
                plug_restart_due = 0;
                plug_restart();
                plug_boot();
            }
        }
        fwrite(&rp.n, 4, 1, stdout);
        fwrite(rp.b, 1, rp.n, stdout);
        fflush(stdout);
    }
}
"""

BUILD = 0x1234ABCD
SECTOR = 0x1000
ALIGN = 64
AREA = 0x1D000
NAMES = "knit rayon jacquard bellows braids sample tulle lace tartan acid kit dirt motion delay reverb".split()
ALL = (1 << len(NAMES)) - 1               # (every one of the build's there)
SIZES = [(32 + 100 + 900 * k + ALIGN - 1) // ALIGN * ALIGN for k in range(len(NAMES))]   # (packed, as the build does)
OFFS = [sum(SIZES[:k]) for k in range(len(NAMES))]
XIP = 0x1000000


class Fake:
    def __init__(self, exe):
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def req(self, cmd, args, timeout=0):
        frame = bytes([cmd]) + bytes(args)
        assert all(x < 128 for x in args)
        self.p.stdin.write(struct.pack("<I", len(frame)) + frame)
        self.p.stdin.flush()
        n = struct.unpack("<I", self.p.stdout.read(4))[0]
        return list(self.p.stdout.read(n))

    def erases(self):
        return lp.num(self.req(1, []))

    def update(self, plugs):
        """a firmware update: its package's plugins written where they go, as the loader writes the extra region
        (whole sectors, from the area's start)"""
        end = (OFFS[-1] + SIZES[-1] + SECTOR - 1) // SECTOR * SECTOR
        region = bytearray(b"\xFF" * end)
        for k, _, blob, _ in plugs:
            region[OFFS[k]:OFFS[k] + len(blob)] = blob
        for s in range(0, end, 1024):
            frame = bytes([3]) + struct.pack("<I", s) + bytes(region[s:s + 1024])
            self.p.stdin.write(struct.pack("<I", len(frame)) + frame)
            self.p.stdin.flush()
            assert struct.unpack("<I", self.p.stdout.read(4))[0] == 0

    def flash(self):
        return bytes(self.req(2, []))


def image(k, n, build=BUILD):
    body = bytes(random.Random(k).randrange(256) for _ in range(n))
    return struct.pack("<6I", 0x32504C4C, k, build, len(body), zlib.crc32(body), 0xFFFFFFFF).ljust(32, b"\0") + body


BASE = 0x2000                                     # (where the test's added plugins are linked)
RELOCS = (48 + 16, 48 + 101)                      # two words of each that hold an address of its own


ABI = int(re.search(r"#define LP_ABI (\d+)u", (ROOT / "app" / "dsp" / "loomplug.h").read_text()).group(1))


FX = int(re.search(r"#define LP_FX (0x[0-9A-Fa-f]+)u", (ROOT / "app" / "dsp" / "loomplug.h").read_text()).group(1), 16)


def lplug(path, name, engine, body_len, abi=ABI):
    """a .lplug as tools/plugin_pack.py writes it, its code made up: two words in it hold its own addresses; its
    descriptor at its start, the engine it would like there (0 any; FX: an effect), its id its name's"""
    body = bytearray(random.Random(name + str(body_len)).randrange(256) for _ in range(body_len))
    struct.pack_into("<2I", body, 0, abi, engine)
    for i, r in enumerate(RELOCS):
        struct.pack_into("<I", body, r - 48, XIP + BASE + 48 + 8 * i)
    pid = id_of(name)
    head = struct.pack("<9I12s", 0x32584C4C, abi, pid, BASE, body_len, zlib.crc32(body), XIP + BASE + 48, 0,
                       0xFFFFFFFF, name.encode())
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        kind = "effect" if engine == FX else "engine"
        z.writestr("index.txt", f"lplug 1\nabi {abi}\nkind {kind}\nengine {0 if engine == FX else engine}\nid {pid}\n"
                                f"name {name}\nsize {48 + body_len}\nbase {BASE}\npresets 0\n")
        z.writestr("image.bin", head + bytes(body))
        z.writestr("relocs.bin", struct.pack("<2I", *RELOCS))
    return str(path)


def refused(f, what):
    try:
        f()
    except SystemExit:
        return
    raise AssertionError(what)


def added_tests(link, d, pack):
    def extra():
        return {p["name"]: p for p in lp.added(link)}

    lp.run(link, "uninstall", ["all"], pack)
    assert not extra()
    a = lp.area(link)
    assert a["units"] == AREA // ALIGN - 1 and a["end"] == OFFS[-1] + SIZES[-1], "all but the record's unit"
    rec = AREA - ALIGN
    assert link.req(lp.XWRITE, [rec & 0x7F, rec >> 7 & 0x7F, rec >> 14] + lp.pack7(bytes(16)))[-1] == 1, \
        "no write over the record"
    grand = lplug(d / "grand.lplug", "grand", 15, 6000)
    lp.run(link, "install", [grand], None)
    g = extra()["grand"]
    assert g["at"] == (AREA - ALIGN - 6048) // ALIGN * ALIGN and not g["running"], "at the top, below the record"
    fl = link.flash()
    for i, r in enumerate(RELOCS):
        assert struct.unpack_from("<I", fl, g["at"] + r)[0] == XIP + g["at"] + 48 + 8 * i, "moved to where it is"
    link.req(0, [])
    assert extra()["grand"]["running"], "an added plugin plays after a restart"
    e0 = link.erases()
    lp.run(link, "install", [lplug(d / "twin.lplug", "twin", 18, 500)], None)
    t = extra()["twin"]
    assert g["at"] - ALIGN < t["at"] + t["size"] <= g["at"], "right below it, in its sector"
    assert link.erases() == e0, "into erased flash: no erase"
    lp.run(link, "install", [lplug(d / "other.lplug", "other", 15, 500)], None)
    lp.run(link, "install", [lplug(d / "anyone.lplug", "anyone", 0, 300)], None)
    more = [f"more{k}" for k in range(lp.ENGINES - 4)]   # (the places' worth)
    for n in more:
        lp.run(link, "install", [lplug(d / f"{n}.lplug", n, 0, 150)], None)
    refused(lambda: lp.run(link, "install", [lplug(d / "extra.lplug", "extra", 16, 200)], None),
            f"{lp.ENGINES} added engines at most")
    lp.run(link, "uninstall", more, None)
    fxs = [lplug(d / f"fx{k}.lplug", f"fx{k}", FX, 200 + 40 * k) for k in range(lp.EFFECTS + 1)]
    for f in fxs[:-1]:                            # (the effects counted apart from the engines)
        lp.run(link, "install", [f], None)
    refused(lambda: lp.run(link, "install", [fxs[-1]], None), f"{lp.EFFECTS} added effects at most")
    assert all(p["kind"] == "effect" and not p["engine"] for n, p in extra().items() if n.startswith("fx"))
    link.req(0, [])
    places = sorted((p["id"], p["engine"]) for n, p in extra().items() if p["kind"] == "effect")
    assert [e for _, e in places] == list(range(EF_PLUG0, EF_PLUG0 + lp.EFFECTS)), \
        f"the effects' places, lowest id first {places}"
    lp.run(link, "uninstall", [f"fx{k}" for k in range(lp.EFFECTS)], None)
    assert all(p["kind"] == "engine" for p in extra().values())
    ran = {n: p["engine"] for n, p in extra().items()}
    first, second = sorted(["grand", "other"], key=id_of)
    assert ran[first] == 15 and ran["twin"] == 18, f"two would like 15: the lower id has it {ran}"
    assert sorted([ran[second], ran["anyone"]]) == [16, 17], f"the others the first free, lowest id first {ran}"
    assert (ran[second] < ran["anyone"]) == (id_of(second) < id_of("anyone"))
    lp.run(link, "uninstall", ["other", "anyone"], None)
    assert {n: p["engine"] for n, p in extra().items()} == {"grand": ran["grand"], "twin": 18}, \
        "the engines stay till a restart"
    refused(lambda: lp.run(link, "install", [lplug(d / "new.lplug", "new", 16, 500, abi=ABI + 1)], None),
            "another interface's plugin")
    lp.run(link, "install", [lplug(d / "grand2.lplug", "grand", 15, 6100)], None)
    assert not extra()["grand"]["running"] and len(extra()) == 2, "replaced"
    used = extra()["grand"]["at"]
    assert link.req(lp.XWRITE, [used & 0x7F, used >> 7 & 0x7F, used >> 14] + lp.pack7(b"x"))[-1] == 4, \
        "no write over an added plugin"
    assert link.req(lp.XERASE, [used // SECTOR, 1])[-1] == 4
    assert link.req(lp.XERASE, [AREA // SECTOR, 1])[-1] == 1 and link.req(lp.XERASE, [0, 0])[-1] == 1
    top = AREA - 8
    assert link.req(lp.XWRITE, [top & 0x7F, top >> 7 & 0x7F, top >> 14] + lp.pack7(bytes(16)))[-1] == 1, \
        "no write past the area"
    e0 = link.erases()
    lp.run(link, "install", ["all"], pack)
    assert link.erases() == e0, "the build's plugins came back where they were: no erase"
    link.req(0, [])
    assert lp.info(link)[2:] == (ALL, ALL, 0) and len(extra()) == 2, "the build's plugins beside the added ones"
    assert link.req(lp.XERASE, [0, 1])[-1] == 4, "no erasing a plugin of the build's"
    refused(lambda: lp.run(link, "install", [lplug(d / "big.lplug", "big", 16, 90000)], None), "no room")
    lp.run(link, "list", [], pack)
    lp.run(link, "uninstall", ["all"], pack)
    assert len(extra()) == 2, "all is the pack's"
    lp.run(link, "install", [lplug(d / "big.lplug", "big", 16, 60000)], None)
    assert extra()["big"]["at"] < OFFS[-1] + SIZES[-1], "it took room the build's plugins left"
    refused(lambda: lp.run(link, "install", ["all"], pack), "a plugin of the build's over an added one")
    link.req(0, [])
    assert all(p["running"] for p in extra().values())
    lp.run(link, "uninstall", ["big", "grand", "twin"], None)
    assert not extra(), "gone at once"
    lp.run(link, "install", ["all"], pack)
    link.req(0, [])
    assert lp.info(link)[2:] == (ALL, ALL, 0), "their sectors erased, those beside them written again"
    fl = link.flash()
    for k in range(len(NAMES)):
        assert fl[OFFS[k] + 32:OFFS[k] + SIZES[k]][:len(image(k, 100 + 900 * k)) - 32] == image(k, 100 + 900 * k)[32:]
    lp.run(link, "uninstall", ["all"], pack)
    assert lp.marked(b"..AT..", 0xF04) and not lp.marked(b"..AT..", 0xF05) and lp.marked(b"AT", 0x1F06)


def restart_tests(link, pack, state):
    """PL_XRESTART: refused while playing or not saved; else it restarts and what was installed plays"""
    lp.run(link, "uninstall", ["lace"], pack)
    lp.run(link, "install", ["lace"], pack)
    assert state()[0] & 1 << 7 == 0, "installed, not running before a restart"
    for playing, dirty in ((1, 0), (0, 1)):
        link.req(4, [playing, dirty])
        assert link.req(lp.XRESTART, [])[-1] == 8, "busy: no restart"
    n = link.req(4, [0, 0])[0]
    assert link.req(lp.XRESTART, [])[-1] == 0 and link.req(4, [0, 0])[0] == n + 1, "restarted"
    assert state() == (ALL, ALL, 0), "what was installed plays"


def record_tests(link, pack, plugs, state):
    """what the user took away stays away past a firmware update, which puts the others back (app/plugins.c LP_REC)"""
    lace, acid = 1 << 7, 1 << 9
    lp.run(link, "uninstall", ["lace", "acid"], pack)
    link.update(plugs)
    link.req(0, [])
    assert state() == (ALL ^ lace ^ acid, ALL ^ lace ^ acid, lace | acid), "an update keeps what the user took away"
    lp.run(link, "install", ["lace"], pack)
    link.update(plugs)
    link.req(0, [])
    assert state() == (ALL ^ acid, ALL ^ acid, acid), "installed again: an update keeps it"
    e0 = link.erases()
    lp.run(link, "install", ["acid"], pack)
    link.update(plugs)
    link.req(0, [])
    assert state() == (ALL, ALL, 0) and link.erases() == e0, "all there again"
    fl = link.flash()
    assert struct.unpack_from("<I", fl, AREA - ALIGN)[0] == 0x564D524C, "the record, in the area's last unit"


def main():
    plugs = [(k, n, image(k, 100 + 900 * k), n) for k, n in enumerate(NAMES)]
    pack = (BUILD, plugs)
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.c", Path(d) / "t"
        c.write_text(HARNESS.replace('#include "plugins.c"', '#include "plugins.c"\n'
                                     f"static void plug_expect_set(void) {{ *(uint32_t *)&plug_expect[2] = {BUILD}u; }}")
                     .replace("/*OFFS*/", ", ".join(map(str, OFFS))).replace("/*EF_PLUG0*/", str(EF_PLUG0)).replace("/*SIZES*/", ", ".join(map(str, SIZES))))
        src = (ROOT / "app" / "plugins.c").read_text().replace("const volatile uint32_t plug_expect", "volatile uint32_t plug_expect")
        (Path(d) / "plugins.c").write_text(src)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O1", "-Wall", "-fsanitize=address,undefined",
                        f"-I{d}", f"-I{ROOT / 'app' / 'dsp'}", f"-I{ROOT / 'base' / 'include'}", "-o", str(exe), str(c)], check=True)
        link = Fake(str(exe))

        def state():
            return lp.info(link)[2:]

        assert state() == (0, 0, 0), "an empty flash has no plugins"
        lp.run(link, "install", ["lace", "cane"], pack)
        assert state() == (0, 1 << 7 | 1 << 4, 0), "stored, not running before a restart"
        link.req(0, [])
        assert state() == (0x90, 0x90, 0)
        lp.run(link, "install", ["all"], pack)
        link.req(0, [])
        assert state() == (ALL, ALL, 0)
        o = OFFS[0]
        assert link.req(lp.XWRITE, [o & 0x7F, o >> 7 & 0x7F, o >> 14] + lp.pack7(b"x"))[-1] == 4, \
            "no write over a plugin that is there"
        e0 = link.erases()
        lp.run(link, "uninstall", ["lace"], pack)
        assert state() == (ALL ^ 0x80, ALL ^ 0x80, 0x80), "gone at once, the others stay, its bytes kept"
        assert link.erases() == e0, "no erase to uninstall"
        assert link.req(lp.XREMOVE, lp.units(OFFS[7] + ALIGN))[-1] == 1, "no plugin starts there"
        assert link.req(lp.XREMOVE, lp.units(OFFS[7]))[-1] == 0 and state() == (ALL ^ 0x80, ALL, 0), \
            "taken back by its state alone: no write"
        assert link.req(lp.XREMOVE, lp.units(OFFS[7]))[-1] == 0 and state() == (ALL ^ 0x80, ALL ^ 0x80, 0x80), "and away again"
        lp.install(link, 7, "lace", plugs[7][2])
        assert state() == (ALL ^ 0x80, ALL, 0) and link.erases() == e0, "back at once, no erase"
        link.req(0, [])
        assert state() == (ALL, ALL, 0)
        link.req(lp.XREMOVE, lp.units(OFFS[1]))
        refused(lambda: lp.install(link, 1, "rayon", image(1, 500, BUILD + 1)), "another build's plugin was taken")
        refused(lambda: lp.run(link, "list", [], (BUILD + 1, plugs)), "another build's pack was taken")
        lp.install(link, 1, "rayon", plugs[1][2], {k: p[2] for k, p in enumerate(plugs)})
        link.req(0, [])
        assert state() == (ALL, ALL, 0), "rewritten over what the other build's left: its sector erased"
        lp.run(link, "list", [], pack)
        restart_tests(link, pack, state)
        record_tests(link, pack, plugs, state)
        added_tests(link, Path(d), pack)
        link.p.stdin.close()
        assert link.p.wait() == 0, "the harness ran clean"
        if shutil.which("node"):
            z = Path(d) / "t.plugins"
            with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as out:
                for _, name, blob, _ in plugs:
                    out.writestr(f"{name}.bin", blob)
                out.writestr("index.txt", "\n".join([f"build {BUILD:08X}"] + [f"{k} {n} {len(b)} {SIZES[k]} {e}"
                                                    for k, n, b, e in plugs]) + "\n")
            web = lplug(Path(d) / "web.lplug", "grand", 15, 5000)
            subprocess.run(["node", str(ROOT / "tests" / "host" / "plugins_web.mjs"), str(exe), str(z), web], check=True)
            import base64
            import plugins_page
            html = plugins_page.page(z, [web])     # the page offers the added plugins it holds, an Install button each
            assert "/*PLUGS*/" not in html and f'const PLUGS = ["{base64.b64encode(Path(web).read_bytes()).decode()}"];' in html
            assert "const PLUGS = [];" in plugins_page.page(z), "none to offer"
            for k, m in enumerate(re.findall(r'<script type="module">(.*?)</script>', html, re.S)):   # its code, inlined,
                js = Path(d) / f"page{k}.mjs"                                                # parses as one module
                js.write_text(m)
                got = subprocess.run(["node", "--check", str(js)], capture_output=True, text=True)
                assert got.returncode == 0, f"the plugins page's code: {got.stderr.strip()[:400]}"
        else:
            print("plugins-web: skipped (no node)")
    print("plugins: ok")


if __name__ == "__main__":
    main()
