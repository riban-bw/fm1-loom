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
#define PLUG_LIST(X) X(knit) X(rayon) X(jacquard) X(bellows) X(braids) X(sample) X(tulle) X(lace) \
    X(tartan) X(acid) X(kit)
#define PLUG_SYM(n) extern const uint8_t __plug_##n##_lo[], __plug_##n##_hi[];
PLUG_LIST(PLUG_SYM)
#define PLUG_ROW(n) {__plug_##n##_lo, __plug_##n##_hi},
static const uint8_t *const PLUG_SLOT[NPLUG][2] = {PLUG_LIST(PLUG_ROW)};
/* (where a slot is read in the flash: its distance from the start of the data window it lies in) */
#define PLUG_SLOT_OFF(k) (PLAT_XDATA0_LO + (uint32_t)((uintptr_t)PLUG_SLOT[k][0] - (uintptr_t)plat_data(PLAT_XDATA0_LO)))
#define PLUG_SLOT_SIZE(k) ((uint32_t)(PLUG_SLOT[k][1] - PLUG_SLOT[k][0]))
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
#define LP_LO PLAT_XDATA0_LO
#define LP_NSEC ((PLAT_XDATA0_HI - PLAT_XDATA0_LO) / LP_SECTOR)
#ifndef LP_DESC_OFF
#define LP_DESC_OFF(p, off, desc) ((desc) - (uint32_t)(uintptr_t)(p))
#endif
#ifdef PLAT_HOST
#define LP_SPARE
#else
#define LP_SPARE __attribute__((section(".spare")))
#endif
static uint32_t lp_built LP_SPARE, lp_used LP_SPARE;
static int8_t lp_at[LP_ENGINES] LP_SPARE;

static uint32_t lp_bits(uint32_t s, uint32_t n) { return (n >= 32u ? 0xFFFFFFFFu : (1u << n) - 1u) << s; }
static uint32_t plug_bits(int k)
{
    return lp_bits((PLUG_SLOT_OFF(k) - LP_LO) / LP_SECTOR, PLUG_SLOT_SIZE(k) / LP_SECTOR);
}
static uint32_t lp_check(uint32_t s, lp_hdr_t *h)
{
    const uint32_t off = LP_LO + s * LP_SECTOR;
    const uint8_t *p = plat_data(off);
    uint32_t d;
    if (!p)
        return 0;
    memcpy(h, p, sizeof *h);
    if (h->magic != LP_MAGIC || h->abi != LP_ABI || h->engine < LP_ID_FIRST ||
        h->engine >= LP_ID_FIRST + LP_ENGINES || h->sector != off / LP_SECTOR ||
        h->len > (LP_NSEC - s) * LP_SECTOR - LP_HDR)
        return 0;
    d = LP_DESC_OFF(p, off, h->desc);
    if (d < LP_HDR || d >= LP_HDR + h->len || plug_crc32(p + LP_HDR, h->len) != h->crc)
        return 0;
    return (LP_HDR + h->len + LP_SECTOR - 1u) / LP_SECTOR;
}
static void lp_map(void)
{
    lp_hdr_t h;
    lp_built = lp_used = 0;
    for (int k = 0; k < NPLUG; k++)
        if (plug_valid(k))
            lp_built |= plug_bits(k);
    for (int i = 0; i < LP_ENGINES; i++)
        lp_at[i] = -1;
    for (uint32_t s = 0; s < LP_NSEC; s++) {
        const uint32_t n = lp_built >> s & 1u ? 0u : lp_check(s, &h);
        if (!n || lp_bits(s, n) & lp_built)
            continue;
        lp_used |= lp_bits(s, n);
        if (lp_at[h.engine - LP_ID_FIRST] < 0)
            lp_at[h.engine - LP_ID_FIRST] = (int8_t)s;
        s += n - 1u;
    }
}
static void plug_boot(void)
{
    lp_hdr_t h;
    _Static_assert(LP_NSEC <= 32u, "a bit a sector");
    plat_code_window((const uint8_t *)plat_data(LP_LO) + LP_NSEC * LP_SECTOR);
    synth_plugins = plug_scan();
    lp_map();
    for (int i = 0; i < LP_ENGINES; i++)
        if (lp_at[i] >= 0 && lp_check((uint32_t)lp_at[i], &h)) {
            const uint8_t *p = plat_data(LP_LO + (uint32_t)lp_at[i] * LP_SECTOR);
            synth_plugin_set(LP_ID_FIRST + i, (const lp_desc_t *)(uintptr_t)h.desc);
            if (h.presets >= LP_HDR && h.presets < LP_HDR + h.len)   /* (its presets, after its code: loomplug.h) */
                synth_plugin_presets_set(LP_ID_FIRST + i, p + h.presets, LP_HDR + h.len - h.presets);
            else
                synth_plugin_presets_set(LP_ID_FIRST + i, 0, 0);
        } else {
            synth_plugin_set(LP_ID_FIRST + i, 0);
            synth_plugin_presets_set(LP_ID_FIRST + i, 0, 0);
        }
}
static int lp_erase_sectors(uint32_t s, uint32_t n)
{
    for (uint32_t i = s; i < s + n; i++)
        if (plat_data_erase(LP_LO + i * LP_SECTOR))
            return 2;
    return 0;
}
static int lp_erase(uint32_t s, uint32_t n)
{
    lp_hdr_t h;
    int rc;
    if (s >= LP_NSEC || n > LP_NSEC - s)
        return 1;
    if (!n) {
        n = lp_built >> s & 1u ? 0u : lp_check(s, &h);
        if (!n)
            return 1;
        if (lp_at[h.engine - LP_ID_FIRST] == (int)s) {
            const uint32_t f = plat_lock();
            synth_plugin_set((int)h.engine, 0);
            synth_plugin_presets_set((int)h.engine, 0, 0);
            plat_unlock(f);
        }
    } else if (lp_bits(s, n) & (lp_built | lp_used)) {
        return 4;
    }
    rc = lp_erase_sectors(s, n);
    lp_map();
    return rc;
}
static int lp_write(uint32_t s, uint32_t off, const uint8_t *p, uint32_t len)
{
    const uint32_t size = LP_NSEC * LP_SECTOR, at = s * LP_SECTOR + off;
    if (s >= LP_NSEC || off > size || at > size || len > size - at)
        return 1;
    if (lp_bits(at / LP_SECTOR, (at + len - 1u) / LP_SECTOR - at / LP_SECTOR + 1u) & (lp_built | lp_used))
        return 4;
    return sb_data_write(LP_LO + at, p, len) ? 3 : 0;
}
/* uninstall: the engine stops first, then its slot is erased. 0 ok, 1 no such plugin, 2 erase failed */
static int plug_erase(int k)
{
    uint32_t f, off;
    if (k < 0 || k >= NPLUG)
        return 1;
    if (plug_bits(k) & lp_used)
        return 5;
    f = plat_lock();
    synth_plugins &= ~(1u << k);
    plat_unlock(f);
    for (off = 0; off < PLUG_SLOT_SIZE(k); off += PLUG_SECTOR)
        if (plat_data_erase(PLUG_SLOT_OFF(k) + off))
            return 2;
    lp_map();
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
    if (plug_bits(k) & lp_used)
        return 5;
    return sb_data_write(PLUG_SLOT_OFF(k) + off, p, n) ? 3 : 0;
}
/* the engine plugins' commands (tools/loom_plugins.py), plugins.c:
 *   PL_INFO  48                    -> NPLUG, build (5), running mask (2), mask in the flash (2)
 *   PL_ERASE 49 k                  -> k, rc          uninstall
 *   PL_WRITE 50 k off3 data        -> k, off3, rc    up to 256 bytes (packed) at off of the slot
 *   PL_END   51 k                  -> k, rc          rc 6: the slot does not check out
 *                                     and the added plugins' (s: a sector of the area, from its start)
 *   PL_XINFO  52               -> LP_ABI, sectors n, the area's first flash sector (2), n x (0 free, 1 the
 *                                  build's plugin, 2 added), count, count x (engine, s, sectors, running, name (11))
 *   PL_XERASE 53 s n           -> s, rc   n = 0: remove the plugin at s; else erase n free sectors
 *   PL_XWRITE 54 s off3 data   -> s, off3, rc
 *   PL_XEND   55 s             -> s, rc   rc 6: no whole plugin there (or its engine number is taken)
 * rc: 1 range, 2 erase, 3 write, 4 in use, 5 an added plugin is in that slot
 * (numbers in groups of seven bits, the lowest first, as the others here) */
enum { PL_INFO = 48, PL_ERASE, PL_WRITE, PL_END, PL_XINFO, PL_XERASE, PL_XWRITE, PL_XEND };
static void lp_info(void)
{
    lp_hdr_t h;
    uint32_t count = 0, s;
    lp_map();
    rp_byte(LP_ABI);
    rp_byte(LP_NSEC);
    rp_num(LP_LO / LP_SECTOR, 2);
    for (s = 0; s < LP_NSEC; s++)
        rp_byte(lp_built >> s & 1u ? 1u : lp_used >> s & 1u ? 2u : 0u);
    for (int i = 0; i < LP_ENGINES; i++)
        count += lp_at[i] >= 0;
    rp_byte(count);
    for (int i = 0; i < LP_ENGINES; i++) {
        uint32_t n;
        if (lp_at[i] < 0 || !(n = lp_check((uint32_t)lp_at[i], &h)))
            continue;
        rp_byte(h.engine);
        rp_byte((uint32_t)lp_at[i]);
        rp_byte(n);
        rp_byte((uint32_t)(synth_plugin((int)h.engine) != 0));
        for (int c = 0; c < LP_NAME_LEN - 1; c++)
            rp_byte((uint8_t)h.name[c]);
    }
}
static void lp_frame(uint32_t cmd, const uint8_t *a, uint32_t na)
{
    const uint32_t s = na ? a[0] : 127u;
    if (cmd == PL_XINFO) {
        lp_info();
        return;
    }
    rp_byte(s);
    if (cmd == PL_XERASE) {
        rp_byte(na >= 2u ? (uint32_t)lp_erase(s, a[1]) : 1u);
    } else if (cmd == PL_XWRITE) {
        uint8_t *buf = sb_buf;
        uint32_t off = na >= 4u ? rp_arg(a + 1, 3) : 0u;
        uint32_t got = na > 4u ? rp_unpack(a + 4, na - 4u, buf, 256u) : 0u;
        rp_num(off, 3);
        rp_byte(got ? (uint32_t)lp_write(s, off, buf, got) : 1u);
    } else {
        uint32_t ok = 0;
        lp_map();
        for (int i = 0; i < LP_ENGINES; i++)
            ok |= lp_at[i] >= 0 && (uint32_t)lp_at[i] == s;
        rp_byte(ok ? 0u : 6u);
    }
}
static void plug_frame(uint32_t cmd, const uint8_t *a, uint32_t na)
{
    uint32_t k = na ? a[0] : NPLUG;
    if (cmd >= PL_XINFO) {
        lp_frame(cmd, a, na);
        return;
    }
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
        lp_map();
        rp_byte(k < NPLUG && plug_valid((int)k) ? 0u : 6u);
    }
}
