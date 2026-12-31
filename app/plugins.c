/* SPDX-License-Identifier: MPL-2.0 */
/* LOOM-8's engine plugins (tools/plugin_build.py builds them, tools/loom_plugins.py installs them).
 * Each plugin has a fixed slot of whole 4 KiB sectors between the app's end and 0x97000, linked for that
 * address with the firmware and executed in place. A slot holds a 32-byte header, then code and constants.
 * A plugin runs only with this very build: the header carries the build's plugin id.
 * At the start the slots are checked and synth_plugins says which are there. Installing and uninstalling
 * write the flash; an installed plugin plays from the next start on, an uninstalled one stops at once. */
#define PLUG_HDR 32u
#define PLUG_MAGIC 0x31504C4Cu
#define PLUG_SECTOR 0x1000u
typedef struct { uint32_t magic, index, build, len, crc, rsvd[3]; } plug_hdr_t;

/* the build's plugin id, written into the image after the link (found by the two words before it) */
const volatile uint32_t plug_expect[3] = {0x4D4F4F4Cu, 0x44495550u, 0u};

#ifndef PLUG_SLOT_OFF
/* the slots, from the plugin link script */
#define PLUG_LIST(X) X(knit) X(rayon) X(jacquard) X(bellows) X(braids) X(sample) X(tulle) X(lace) X(grand) \
    X(tartan) X(acid) X(kit)
#define PLUG_SYM(n) extern const uint8_t __plug_##n##_lo[], __plug_##n##_hi[];
PLUG_LIST(PLUG_SYM)
#define PLUG_ROW(n) {__plug_##n##_lo, __plug_##n##_hi},
static const uint8_t *const PLUG_SLOT[NPLUG][2] = {PLUG_LIST(PLUG_ROW)};
/* (where a slot is read in the flash: its distance from the start of the data window it lies in) */
#define PLUG_SLOT_OFF(k) (PLAT_XDATA0_LO + (uint32_t)((uintptr_t)PLUG_SLOT[k][0] - (uintptr_t)plat_data(PLAT_XDATA0_LO)))
#define PLUG_SLOT_SIZE(k) ((uint32_t)(PLUG_SLOT[k][1] - PLUG_SLOT[k][0]))
#define PLUG_CODE_END (PLUG_SLOT[NPLUG - 1][1])
#endif

static uint32_t plug_crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++)
            c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}
static int plug_valid(int k)
{
    const uint8_t *p = plat_data(PLUG_SLOT_OFF(k));
    plug_hdr_t h;
    if (!p)
        return 0;
    memcpy(&h, p, sizeof h);
    return h.magic == PLUG_MAGIC && h.index == (uint32_t)k && h.build == plug_expect[2] &&
           h.len <= PLUG_SLOT_SIZE(k) - PLUG_HDR && plug_crc32(p + PLUG_HDR, h.len) == h.crc;
}
static uint32_t plug_scan(void)
{
    uint32_t m = 0;
    for (int k = 0; k < NPLUG; k++)
        m |= (uint32_t)plug_valid(k) << k;
    return m;
}
static void plug_boot(void)
{
    plat_code_window(PLUG_CODE_END);
    synth_plugins = plug_scan();
}
/* uninstall: the engine stops first, then its slot is erased. 0 ok, 1 no such plugin, 2 erase failed */
static int plug_erase(int k)
{
    uint32_t f, off;
    if (k < 0 || k >= NPLUG)
        return 1;
    f = plat_lock();
    synth_plugins &= ~(1u << k);
    plat_unlock(f);
    for (off = 0; off < PLUG_SLOT_SIZE(k); off += PLUG_SECTOR)
        if (plat_data_erase(PLUG_SLOT_OFF(k) + off))
            return 2;
    return 0;
}
/* n bytes of plugin k's image at off, into an erased slot. 0 ok, 1 range, 3 write failed, 4 the plugin
 * is in use (erase it first) */
static int plug_write(int k, uint32_t off, const uint8_t *p, uint32_t n)
{
    if (k < 0 || k >= NPLUG || off > PLUG_SLOT_SIZE(k) || n > PLUG_SLOT_SIZE(k) - off)
        return 1;
    if (plug_has(k))
        return 4;
    return sb_data_write(PLUG_SLOT_OFF(k) + off, p, n) ? 3 : 0;
}
/* the engine plugins' commands (tools/loom_plugins.py), plugins.c:
 *   PL_INFO  48                    -> NPLUG, build (5), running mask (2), mask in the flash (2)
 *   PL_ERASE 49 k                  -> k, rc          uninstall
 *   PL_WRITE 50 k off3 data        -> k, off3, rc    up to 256 bytes (packed) at off of the slot
 *   PL_END   51 k                  -> k, rc          rc 6: the slot does not check out
 * (numbers in groups of seven bits, the lowest first, as the others here) */
enum { PL_INFO = 48, PL_ERASE, PL_WRITE, PL_END };
static void plug_frame(uint32_t cmd, const uint8_t *a, uint32_t na)
{
    uint32_t k = na ? a[0] : NPLUG;
    if (cmd == PL_INFO) {
        rp_byte(NPLUG);
        rp_num(plug_expect[2], 5);
        rp_num(synth_plugins & ((1u << NPLUG) - 1u), 2);
        rp_num(plug_scan(), 2);
        return;
    }
    rp_byte(k);
    if (cmd == PL_ERASE) {
        rp_byte((uint32_t)plug_erase((int)k));
    } else if (cmd == PL_WRITE) {
        uint8_t *buf = sb_buf;               /* (the bank upload's page: never both at once) */
        uint32_t off = na >= 4u ? rp_arg(a + 1, 3) : 0u;
        uint32_t got = na > 4u ? rp_unpack(a + 4, na - 4u, buf, 256u) : 0u;
        rp_num(off, 3);
        rp_byte(got ? (uint32_t)plug_write((int)k, off, buf, got) : 1u);
    } else {
        rp_byte(k < NPLUG && plug_valid((int)k) ? 0u : 6u);
    }
}
