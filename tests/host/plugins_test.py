#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""install and uninstall end to end: tools/loom_plugins.py against app/plugins.c built for the host over a
flash of its own (NOR: an erase sets a sector's bits, a write only clears them)."""
import os
import random
import shutil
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

samples = (ROOT / "app" / "samples.c").read_text()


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
#define SLOT 0x2000u
#define AREA (NPLUG * SLOT + 6u * 0x1000u)        /* the build's slots and six sectors over */
static uint8_t flash[AREA];
#define PLAT_XDATA0_LO 0u
#define PLAT_XDATA0_HI AREA
/* the test's plugins say their descriptor's address as if linked at 0x1000000 */
#define LP_DESC_OFF(p, off, desc) ((desc) - (0x1000000u + (off)))
static const lp_desc_t *eng[LP_ENGINES];
static void synth_plugin_set(int e, const lp_desc_t *d) { eng[e - LP_ID_FIRST] = d; }
static const lp_desc_t *synth_plugin(int e) { return eng[e - LP_ID_FIRST]; }
static const uint8_t *eng_ps[LP_ENGINES];
static int synth_plugin_presets_set(int e, const uint8_t *ps, uint32_t len) { (void)len; eng_ps[e - LP_ID_FIRST] = ps; return 1; }
#define PLUG_SLOT_OFF(k) ((uint32_t)(k) * SLOT)
#define PLUG_SLOT_SIZE(k) SLOT
volatile uint32_t synth_plugins;
static const void *code_window;
static void plat_code_window(const void *end) { code_window = end; }
static const uint8_t *plat_data(uint32_t off) { return flash + off; }
static int plat_data_erase(uint32_t off) { memset(flash + off, 0xFF, 0x1000); return 0; }
static uint32_t plat_lock(void) { return 0; }
static void plat_unlock(uint32_t f) { (void)f; }
static int sb_data_write(uint32_t off, const uint8_t *p, uint32_t n)
{
    while (n--)
        flash[off++] &= *p++;
    return 0;
}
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
        if (f[0] == 0)
            plug_boot();
        else
            plug_frame(f[0], f + 1, n - 1);
        fwrite(&rp.n, 4, 1, stdout);
        fwrite(rp.b, 1, rp.n, stdout);
        fflush(stdout);
    }
}
"""

BUILD = 0x1234ABCD
SLOT = 0x2000
SECTOR = 0x1000
AREA = 11 * SLOT + 6 * SECTOR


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


def image(k, n, build=BUILD):
    body = bytes(random.Random(k).randrange(256) for _ in range(n))
    return struct.pack("<5I", 0x31504C4C, k, build, len(body), zlib.crc32(body)).ljust(32, b"\0") + body


def lplug(path, name, engine, body_len, abi=1):
    """a .lplug as tools/plugin_pack.py writes it, its code made up"""
    body = bytes(random.Random(name + str(body_len)).randrange(256) for _ in range(body_len))
    size = 48 + body_len
    n = (size + SECTOR - 1) // SECTOR
    images = []
    for s in range(AREA // SECTOR - n + 1):
        head = struct.pack("<8I16s", 0x31584C4C, abi, engine, s, body_len, zlib.crc32(body),
                           0x1000000 + s * SECTOR + 48, 0, name.encode())
        images.append(head + body)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("index.txt", f"lplug 1\nabi {abi}\nengine {engine}\nname {name}\nsize {size}\n"
                                f"sectors 0 {len(images)}\n")
        z.writestr("images.bin", b"".join(images))
    return str(path)


def refused(f, what):
    try:
        f()
    except SystemExit:
        return
    raise AssertionError(what)


def added_tests(link, d, pack):
    def extra():
        return {p["name"]: p for p in lp.added(link)[3]}

    def free():
        return lp.added(link)[2].count(0)

    n = AREA // SECTOR
    lp.run(link, "uninstall", ["all"], pack)
    assert free() == n and not extra()
    grand = lplug(d / "grand.lplug", "grand", 15, 6000)
    lp.run(link, "install", [grand], None)
    assert extra()["grand"] == {"engine": 15, "sector": n - 2, "sectors": 2, "running": False, "name": "grand"}
    link.req(0, [])
    assert extra()["grand"]["running"], "an added plugin plays after a restart"
    lp.run(link, "install", [lplug(d / "twin.lplug", "twin", 18, 500)], None)
    assert extra()["twin"]["sector"] == n - 3, "from the top down"
    refused(lambda: lp.run(link, "install", [lplug(d / "other.lplug", "other", 15, 500)], None),
            "two plugins with one engine number")
    refused(lambda: lp.run(link, "install", [lplug(d / "new.lplug", "new", 16, 500, abi=2)], None),
            "another interface's plugin")
    lp.run(link, "install", [lplug(d / "grand2.lplug", "grand", 15, 6100)], None)
    assert extra()["grand"]["sector"] == n - 2 and not extra()["grand"]["running"] and len(extra()) == 2, "replaced"
    used = extra()["grand"]["sector"]
    assert link.req(lp.XWRITE, [used, 0, 0, 0] + lp.pack7(b"x"))[-1] == 4, "no write over an added plugin"
    assert link.req(lp.XERASE, [used, 1])[-1] == 4
    assert link.req(lp.XERASE, [n, 1])[-1] == 1 and link.req(lp.XERASE, [0, 0])[-1] == 1
    assert link.req(lp.XWRITE, [n - 1, 0, 0x20, 0] + lp.pack7(bytes(8)))[-1] == 1, "no write past the area"
    lp.run(link, "install", ["all"], pack)
    link.req(0, [])
    assert lp.info(link)[2:] == (0x7FF, 0x7FF) and len(extra()) == 2, "the build's plugins beside the added ones"
    assert link.req(lp.XERASE, [0, 1])[-1] == 4, "no erasing a plugin of the build's"
    refused(lambda: lp.run(link, "install", [lplug(d / "big.lplug", "big", 16, 20000)], None), "no room")
    lp.run(link, "list", [], pack)
    lp.run(link, "uninstall", ["all"], pack)
    assert len(extra()) == 2, "all is the pack's"
    lp.run(link, "install", [lplug(d / "big.lplug", "big", 16, 20000)], None)
    assert extra()["big"]["sector"] < 22, "it took room a plugin of the build's left"
    refused(lambda: lp.run(link, "install", ["all"], pack), "a plugin of the build's over an added one")
    link.req(0, [])
    assert all(p["running"] for p in extra().values())
    lp.run(link, "uninstall", ["big", "grand", "twin"], None)
    assert not extra(), "gone at once"
    lp.run(link, "uninstall", ["all"], pack)
    assert free() == n


def main():
    names = "knit rayon jacquard bellows braids sample tulle lace tartan acid kit".split()
    plugs = [(k, n, image(k, 100 + 600 * k), n) for k, n in enumerate(names)]
    pack = (BUILD, plugs)
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.c", Path(d) / "t"
        c.write_text(HARNESS.replace('#include "plugins.c"', '#include "plugins.c"\n'
                                     f"static void plug_expect_set(void) {{ *(uint32_t *)&plug_expect[2] = {BUILD}u; }}"))
        src = (ROOT / "app" / "plugins.c").read_text().replace("const volatile uint32_t plug_expect", "volatile uint32_t plug_expect")
        (Path(d) / "plugins.c").write_text(src)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O1", "-Wall", "-fsanitize=address,undefined",
                        f"-I{d}", f"-I{ROOT / 'app' / 'dsp'}", f"-I{ROOT / 'base' / 'include'}", "-o", str(exe), str(c)], check=True)
        link = Fake(str(exe))

        def state():
            return lp.info(link)[2:]

        assert state() == (0, 0), "an empty flash has no plugins"
        lp.run(link, "install", ["lace", "cane"], pack)
        assert state() == (0, 1 << 7 | 1 << 4), "stored, not running before a restart"
        link.req(0, [])
        assert state() == (0x90, 0x90)
        lp.run(link, "install", ["all"], pack)
        link.req(0, [])
        assert state() == (0x7FF, 0x7FF)
        assert link.req(lp.WRITE, [0, 0, 0, 0] + lp.pack7(b"x"))[-1] == 4, "no write over a running plugin"
        lp.run(link, "uninstall", ["lace"], pack)
        assert state() == (0x77F, 0x77F), "gone at once, the others stay"
        assert link.req(lp.WRITE, [7, 0, 0x40, 0] + lp.pack7(bytes(256)))[-1] == 1, "no write past a slot"
        assert link.req(lp.WRITE, [11, 0, 0, 0] + lp.pack7(b"x"))[-1] == 1, "no such plugin"
        assert link.req(lp.ERASE, [11])[-1] == 1
        link.req(lp.WRITE, [7, 0, 2, 0] + lp.pack7(plugs[7][2][256:512]))
        link.req(0, [])
        assert state() == (0x77F, 0x77F)
        lp.install(link, 7, "lace", plugs[7][2])
        link.req(lp.ERASE, [1])
        try:
            lp.install(link, 1, "rayon", image(1, 500, BUILD + 1))
        except SystemExit:
            pass
        else:
            raise AssertionError("another build's plugin was taken")
        try:
            lp.run(link, "list", [], (BUILD + 1, plugs))
        except SystemExit:
            pass
        else:
            raise AssertionError("another build's pack was taken")
        lp.run(link, "list", [], pack)
        added_tests(link, Path(d), pack)
        link.p.stdin.close()
        assert link.p.wait() == 0, "the harness ran clean"
        if shutil.which("node"):
            z = Path(d) / "t.plugins"
            with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as out:
                for _, name, blob, _ in plugs:
                    out.writestr(f"{name}.bin", blob)
                out.writestr("index.txt", "\n".join([f"build {BUILD:08X}"] + [f"{k} {n} {len(b)} {SLOT} {e}"
                                                    for k, n, b, e in plugs]) + "\n")
            web = lplug(Path(d) / "web.lplug", "grand", 15, 5000)
            subprocess.run(["node", str(ROOT / "tests" / "host" / "plugins_web.mjs"), str(exe), str(z), web], check=True)
            import base64
            import plugins_page
            html = plugins_page.page(z, [web])     # the page offers the added plugins it holds, an Install button each
            assert "/*PLUGS*/" not in html and f'const PLUGS = ["{base64.b64encode(Path(web).read_bytes()).decode()}"];' in html
            assert "const PLUGS = [];" in plugins_page.page(z), "none to offer"
        else:
            print("plugins-web: skipped (no node)")
    print("plugins: ok")


if __name__ == "__main__":
    main()
