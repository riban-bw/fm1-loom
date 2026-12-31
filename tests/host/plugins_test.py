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
#define SLOT 0x3000u
static uint8_t flash[NPLUG * SLOT];
#define PLAT_XDATA0_LO 0u
#define PLUG_SLOT_OFF(k) ((uint32_t)(k) * SLOT)
#define PLUG_SLOT_SIZE(k) SLOT
volatile uint32_t synth_plugins;
#define PLUG_CODE_END (flash + sizeof flash)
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
SLOT = 0x3000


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


def main():
    names = "knit rayon jacquard bellows braids sample tulle lace grand tartan acid kit".split()
    plugs = [(k, n, image(k, 100 + 977 * k), n) for k, n in enumerate(names)]
    pack = (BUILD, plugs)
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.c", Path(d) / "t"
        c.write_text(HARNESS.replace('#include "plugins.c"', '#include "plugins.c"\n'
                                     f"static void plug_expect_set(void) {{ *(uint32_t *)&plug_expect[2] = {BUILD}u; }}"))
        src = (ROOT / "app" / "plugins.c").read_text().replace("const volatile uint32_t plug_expect", "volatile uint32_t plug_expect")
        (Path(d) / "plugins.c").write_text(src)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O1", "-Wall", "-fsanitize=address,undefined",
                        f"-I{d}", f"-I{ROOT / 'app' / 'dsp'}", "-o", str(exe), str(c)], check=True)
        link = Fake(str(exe))

        def state():
            return lp.info(link)[2:]

        assert state() == (0, 0), "an empty flash has no plugins"
        lp.run(link, "install", ["grand", "cane"], pack)
        assert state() == (0, 1 << 8 | 1 << 4), "stored, not running before a restart"
        link.req(0, [])
        assert state() == (0x110, 0x110)
        lp.run(link, "install", ["all"], pack)
        link.req(0, [])
        assert state() == (0xFFF, 0xFFF)
        assert link.req(lp.WRITE, [0, 0, 0, 0] + lp.pack7(b"x"))[-1] == 4, "no write over a running plugin"
        lp.run(link, "uninstall", ["grand"], pack)
        assert state() == (0xEFF, 0xEFF), "gone at once, the others stay"
        assert link.req(lp.WRITE, [8, 0, 0x60, 0] + lp.pack7(bytes(256)))[-1] == 1, "no write past a slot"
        assert link.req(lp.WRITE, [12, 0, 0, 0] + lp.pack7(b"x"))[-1] == 1, "no such plugin"
        assert link.req(lp.ERASE, [12])[-1] == 1
        link.req(lp.WRITE, [8, 0, 2, 0] + lp.pack7(plugs[8][2][256:512]))
        link.req(0, [])
        assert state() == (0xEFF, 0xEFF)
        lp.install(link, 8, "grand", plugs[8][2])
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
        link.p.stdin.close()
        assert link.p.wait() == 0, "the harness ran clean"
        if shutil.which("node"):
            z = Path(d) / "t.plugins"
            with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as out:
                for _, name, blob, _ in plugs:
                    out.writestr(f"{name}.bin", blob)
                out.writestr("index.txt", "\n".join([f"build {BUILD:08X}"] + [f"{k} {n} {len(b)} {SLOT} {e}"
                                                    for k, n, b, e in plugs]) + "\n")
            subprocess.run(["node", str(ROOT / "tests" / "host" / "plugins_web.mjs"), str(exe), str(z)], check=True)
        else:
            print("plugins-web: skipped (no node)")
    print("plugins: ok")


if __name__ == "__main__":
    main()
