/* SPDX-License-Identifier: MPL-2.0 */
/* LOOM-8's engine plugins (tools/plugin_build.py builds the firmware's, tools/plugin_pack.py an added one;
 * tools/loom_plugins.py and the plugins page install them). They live in the plugins' area, from the app's end to
 * 0x97000, and run in place from the flash.
 *
 * The firmware's plugins are linked with it, one after another on LP_ALIGN boundaries (so they share sectors), each
 * with a 32-byte header, then code and constants; each runs only with this very build (the header carries the build's
 * plugin id). An added plugin (loomplug.h) goes at any LP_ALIGN boundary of the area that is free, moved there by
 * whoever installs it (its relocations), and shares sectors too.
 *
 * Nothing is erased to remove a plugin: its header's state word has a bit cleared (lp_live: an even count of cleared
 * bits is there), so the engine stops at once, and the firmware's own comes back the same way, with no write, while
 * its bytes are still there. Its bytes are freed for good by an erase of their sectors, which is refused while a
 * plugin that is there (live) has bytes in them; a write is refused over a live plugin, and where the flash is not
 * erased under it (a byte that would need a bit set: LP_NEED_ERASE). So the installers decide where things go and
 * which sectors to erase (and keep out an update record's mark, "AT" at 0xF06 of a sector, plat.h); this keeps every
 * plugin that is there whole. At the start the flash is read and synth_plugins and the added engines set; an
 * installed plugin plays from the next start on, a removed one stops at once. */
#define PLUG_HDR 32u
#define PLUG_MAGIC 0x32504C4Cu             /* (2: since 2027-01, packed, its state word) */
#define PLUG_STATE 20u                      /* the state word's place in the header */
typedef struct { uint32_t magic, index, build, len, crc, state, rsvd[2]; } plug_hdr_t;
#define LP_STATE_AT 32u                     /* lp_hdr_t.state's place */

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

#define LP_LO PLAT_XDATA0_LO
#define LP_SIZE (PLAT_XDATA0_HI - PLAT_XDATA0_LO)
#define LP_NSEC (LP_SIZE / LP_SECTOR)
#define LP_NU (LP_SIZE / LP_ALIGN)          /* the area's units */
#define LP_LIST LP_ENGINES                  /* the added plugins that are there, listed at most (one an engine: the
                                             * installers remove an engine's old one first) */
#define LP_NEED_ERASE 7
#ifndef LP_DESC_OFF
#define LP_DESC_OFF(p, off, desc) ((desc) - (uint32_t)(uintptr_t)(p))
#endif
#ifdef PLAT_HOST
#define LP_SPARE
#else
#define LP_SPARE __attribute__((section(".spare")))
#endif
static struct { uint32_t len; uint16_t u; uint8_t engine; } lp_list[LP_LIST];   /* the live added plugins (lp_map) */
static int16_t lp_at[LP_ENGINES] LP_SPARE;             /* each added engine's plugin (its area unit; -1 none) */
static uint16_t lp_valid LP_SPARE;                     /* bit k: the build's plugin k is whole there */
static uint8_t lp_nlist LP_SPARE;
_Static_assert(NPLUG <= 16 && LP_NU < 0x8000u, "lp_valid, lp_at");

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
/* a state word: there (an even count of bits cleared), and the next one (a bit more cleared; 0: no more) */
static int lp_live(uint32_t st)
{
    uint32_t c = 0;
    for (uint32_t x = ~st; x; x &= x - 1u)
        c++;
    return st && !(c & 1u);
}
static uint32_t rd32(uint32_t off)          /* (an area offset) */
{
    uint32_t v;
    memcpy(&v, plat_data(LP_LO + off), 4);
    return v;
}
static int lp_flip(uint32_t off)            /* the state word at area offset off, a bit cleared. 0 ok */
{
    const uint32_t st = rd32(off), nx = st & (st - 1u);
    return st && sb_data_write(LP_LO + off, (const uint8_t *)&nx, 4) ? 3 : st ? 0 : 6;
}
static uint32_t plug_lo(int k) { return PLUG_SLOT_OFF(k) - LP_LO; }   /* its slot's area offsets */
static uint32_t plug_hi(int k) { return plug_lo(k) + PLUG_SLOT_SIZE(k); }
/* the build's plugin k: whole in the flash (its header and its bytes), and there (whole and its state says so) */
static int plug_whole(int k)
{
    const uint8_t *p = plat_data(PLUG_SLOT_OFF(k));
    plug_hdr_t h;
    if (!p)
        return 0;
    memcpy(&h, p, sizeof h);
    return h.magic == PLUG_MAGIC && h.index == (uint32_t)k && h.build == plug_expect[2] &&
           h.len <= PLUG_SLOT_SIZE(k) - PLUG_HDR && plug_crc32(p + PLUG_HDR, h.len) == h.crc;
}
static uint32_t plug_state(int k) { return rd32(plug_lo(k) + PLUG_STATE); }
static int plug_valid(int k) { return plug_whole(k) && lp_live(plug_state(k)); }
static uint32_t plug_scan(void)
{
    uint32_t m = 0;
    for (int k = 0; k < NPLUG; k++)
        m |= (uint32_t)plug_valid(k) << k;
    return m;
}
/* an added plugin's header at area offset off: its length with the header (0: none whole there) */
static uint32_t lp_check(uint32_t off, lp_hdr_t *h)
{
    const uint8_t *p = plat_data(LP_LO + off);
    uint32_t d;
    if (!p || off % LP_ALIGN || off + LP_HDR > LP_SIZE)
        return 0;
    memcpy(h, p, sizeof *h);
    if (h->magic != LP_MAGIC || h->abi != LP_ABI || h->engine < LP_ID_FIRST ||
        h->engine >= LP_ID_FIRST + LP_ENGINES || h->at != LP_LO + off || h->len > LP_SIZE - off - LP_HDR)
        return 0;
    d = LP_DESC_OFF(p, LP_LO + off, h->desc);
    if (d < LP_HDR || d >= LP_HDR + h->len || plug_crc32(p + LP_HDR, h->len) != h->crc)
        return 0;
    return LP_HDR + h->len;
}
#define LP_AT(i) ((uint32_t)lp_list[i].u * LP_ALIGN)
static uint32_t lp_units(uint32_t n) { return (n + LP_ALIGN - 1u) / LP_ALIGN; }
/* what is in the area: the build's plugins whole there (lp_valid), the added ones that are there (lp_list), each
 * engine's (lp_at: the first found) */
static void lp_map(void)
{
    lp_hdr_t h;
    lp_valid = 0;
    lp_nlist = 0;
    for (int k = 0; k < NPLUG; k++)
        lp_valid |= (uint16_t)(plug_whole(k) << k);
    for (int i = 0; i < LP_ENGINES; i++)
        lp_at[i] = -1;
    for (uint32_t u = 0; u < LP_NU;) {
        const uint32_t off = u * LP_ALIGN;
        uint32_t n = 0;
        for (int k = 0; k < NPLUG && !n; k++)   /* (a whole plugin of the build's: nothing else in its bytes) */
            if (lp_valid >> k & 1u && off >= plug_lo(k) && off < plug_hi(k))
                n = lp_units(plug_hi(k) - off);
        if (!n && rd32(off) == LP_MAGIC && (n = lp_units(lp_check(off, &h))) && lp_live(h.state)) {
            if (lp_nlist < LP_LIST) {
                lp_list[lp_nlist].u = (uint16_t)u;
                lp_list[lp_nlist].len = LP_HDR + h.len;
                lp_list[lp_nlist++].engine = (uint8_t)h.engine;
            }
            if (lp_at[h.engine - LP_ID_FIRST] < 0)
                lp_at[h.engine - LP_ID_FIRST] = (int16_t)u;
        }
        u += n ? n : 1u;
    }
}
/* a plugin that is there has bytes in [lo, hi) of the area (but the build's plugin not_k, or the added one at not_at) */
static int lp_taken(uint32_t lo, uint32_t hi, int not_k, uint32_t not_at)
{
    for (int k = 0; k < NPLUG; k++)
        if (k != not_k && lp_valid >> k & 1u && lp_live(plug_state(k)) && plug_lo(k) < hi &&
            plug_hi(k) > lo)
            return 1;
    for (uint32_t i = 0; i < lp_nlist; i++)
        if (LP_AT(i) != not_at && LP_AT(i) < hi && LP_AT(i) + lp_list[i].len > lo)
            return 1;
    return 0;
}
static void plug_boot(void)
{
    lp_hdr_t h;
    plat_code_window((const uint8_t *)plat_data(LP_LO) + LP_SIZE);
    synth_plugins = plug_scan();
    lp_map();
    for (int i = 0; i < LP_ENGINES; i++)
        if (lp_at[i] >= 0 && lp_check((uint32_t)lp_at[i] * LP_ALIGN, &h)) {
            const uint8_t *p = plat_data(LP_LO + (uint32_t)lp_at[i] * LP_ALIGN);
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
/* n bytes at area offset off, where they may go: 0 ok, 1 range, 3 the write failed, 4 a plugin is there,
 * 7 the flash is not erased under them. skip: the area offset of a state word whatever is under (the build's plugin
 * written again over its own bytes), else beyond the area. (An update record's mark the installers keep out: they
 * choose where a plugin goes, tools/loom_plugins.py marked) */
static int lp_put(uint32_t off, const uint8_t *p, uint32_t n, int not_k, uint32_t skip)
{
    const uint8_t *f;
    if (off > LP_SIZE || !n || n > LP_SIZE - off)
        return 1;
    if (lp_taken(off, off + n, not_k, LP_SIZE))
        return 4;
    f = plat_data(LP_LO + off);
    for (uint32_t i = 0; i < n; i++)
        if ((f[i] & p[i]) != p[i] && !(off + i >= skip && off + i < skip + 4u))
            return LP_NEED_ERASE;
    return sb_data_write(LP_LO + off, p, n) ? 3 : 0;
}
/* erase n sectors from the area's sector s, none a plugin that is there has bytes in. 0 ok, 1 range, 2 the erase
 * failed, 4 a plugin is there */
static int lp_erase(uint32_t s, uint32_t n)
{
    int rc = 0;
    if (s >= LP_NSEC || !n || n > LP_NSEC - s)
        return 1;
    lp_map();
    if (lp_taken(s * LP_SECTOR, (s + n) * LP_SECTOR, -1, LP_SIZE))
        return 4;
    for (uint32_t i = s; i < s + n && !rc; i++)
        if (plat_data_erase(LP_LO + i * LP_SECTOR))
            rc = 2;
    lp_map();
    return rc;
}
/* remove the added plugin at area offset off: it stops at once. 0 ok, 1 none there */
static int lp_remove(uint32_t off)
{
    int rc;
    lp_map();
    for (uint32_t i = 0; i < lp_nlist; i++)
        if (LP_AT(i) == off) {
            const int e = (int)lp_list[i].engine;
            if (lp_at[e - LP_ID_FIRST] == (int16_t)lp_list[i].u) {
                const uint32_t f = plat_lock();
                synth_plugin_set(e, 0);
                synth_plugin_presets_set(e, 0, 0);
                plat_unlock(f);
            }
            rc = lp_flip(off + LP_STATE_AT);
            lp_map();
            return rc;
        }
    return 1;
}
/* uninstall the build's plugin k: it stops at once, its bytes stay (plug_end takes it back). 0 ok, 1 no such plugin */
static int plug_erase(int k)
{
    uint32_t f;
    if (k < 0 || k >= NPLUG)
        return 1;
    f = plat_lock();
    synth_plugins &= ~(1u << k);
    plat_unlock(f);
    lp_map();
    if (!plug_valid(k))
        return 0;
    return lp_flip(plug_lo(k) + PLUG_STATE);
}
/* n bytes of plugin k's image at off of its slot (lp_put's rc; 4 also: it is there: remove it first) */
static int plug_write(int k, uint32_t off, const uint8_t *p, uint32_t n)
{
    if (k < 0 || k >= NPLUG || off > PLUG_SLOT_SIZE(k) || n > PLUG_SLOT_SIZE(k) - off)
        return 1;
    lp_map();
    if (plug_has(k) || plug_valid(k))
        return 4;
    return lp_put(plug_lo(k) + off, p, n, k, plug_lo(k) + PLUG_STATE);
}
/* after the writes: the build's plugin k whole, and there (its state word turned so if it said removed): 0, else 6 */
static int plug_end(int k)
{
    if (k < 0 || k >= NPLUG)
        return 6;
    lp_map();
    if (!plug_whole(k))
        return 6;
    if (!lp_live(plug_state(k)) && lp_flip(plug_lo(k) + PLUG_STATE))
        return 6;
    lp_map();
    return plug_valid(k) ? 0 : 6;
}
/* the engine plugins' commands (tools/loom_plugins.py, app/web/plugins/plugins.js), plugins.c:
 *   PL_INFO  48                  -> NPLUG, build (5), running mask (2), there (2), whole but removed (2)
 *   PL_ERASE 49 k                -> k, rc          uninstall (its bytes kept)
 *   PL_WRITE 50 k off3 data      -> k, off3, rc    up to 256 bytes (packed) at off of its slot
 *   PL_END   51 k                -> k, rc          rc 6: not whole there
 *   the area and the added plugins' (u: an area offset / LP_ALIGN, two groups):
 *   PL_XINFO  52                 -> LP_ABI, LP_ALIGN / 16, units (2), the area's flash offset / LP_SECTOR (2),
 *                                   count, count x (kind: 1 the build's, 2 added; its index or engine,
 *                                   u, bytes (3), flags: 1 there, 2 running, 4 whole; CRC (5); added: name (11))
 *   PL_XERASE 53 s n             -> s, rc          erase n sectors from the area's sector s
 *   PL_XWRITE 54 off3 data       -> off3, rc       up to 256 bytes at area offset off
 *   (55 was PL_XEND: PL_XINFO lists an added plugin once it is whole and checked)
 *   PL_XMAP   56                 -> units, a bit each (7 a byte, the first unit lowest): 1 its bytes all erased
 *   PL_XREMOVE 57 u              -> u, rc          the added plugin at u removed
 * rc: 1 range, 2 erase, 3 write, 4 a plugin is there, 7 not erased there (erase first)
 * (numbers in groups of seven bits, the lowest first, as the others here) */
enum { PL_INFO = 48, PL_ERASE, PL_WRITE, PL_END, PL_XINFO, PL_XERASE, PL_XWRITE, PL_XMAP = 56, PL_XREMOVE };
static void lp_info(void)
{
    lp_map();
    rp_byte(LP_ABI);
    rp_byte(LP_ALIGN / 16u);
    rp_num(LP_NU, 2);
    rp_num(LP_LO / LP_SECTOR, 2);
    rp_byte(NPLUG + lp_nlist);
    for (int k = 0; k < NPLUG; k++) {
        const int whole = lp_valid >> k & 1u;
        plug_hdr_t h;
        memcpy(&h, plat_data(PLUG_SLOT_OFF(k)), sizeof h);
        rp_byte(1);
        rp_byte((uint32_t)k);
        rp_num((plug_lo(k)) / LP_ALIGN, 2);
        rp_num(PLUG_SLOT_SIZE(k), 3);
        rp_byte((uint32_t)(whole && lp_live(h.state)) | (uint32_t)plug_has(k) << 1 | (uint32_t)whole << 2);
        rp_num(whole ? h.crc : 0u, 5);
    }
    for (uint32_t i = 0; i < lp_nlist; i++) {
        lp_hdr_t h;
        const int e = (int)lp_list[i].engine;
        memcpy(&h, plat_data(LP_LO + LP_AT(i)), sizeof h);
        rp_byte(2);
        rp_byte((uint32_t)e);
        rp_num(lp_list[i].u, 2);
        rp_num(lp_list[i].len, 3);
        rp_byte(1u | (uint32_t)(lp_at[e - LP_ID_FIRST] == (int16_t)lp_list[i].u && synth_plugin(e) != 0) << 1 | 4u);
        rp_num(h.crc, 5);
        for (int c = 0; c < LP_NAME_LEN - 1; c++)
            rp_byte((uint8_t)h.name[c]);
    }
}
static void lp_xmap(void)
{
    uint32_t acc = 0, nb = 0;
    rp_num(LP_NU, 2);
    for (uint32_t u = 0; u < LP_NU; u++) {
        const uint8_t *p = plat_data(LP_LO + u * LP_ALIGN);
        uint32_t e = 1;
        for (uint32_t i = 0; i < LP_ALIGN && e; i++)
            e = p[i] == 0xFFu;
        acc |= e << nb;
        if (++nb == 7u) {
            rp_byte(acc);
            acc = nb = 0;
        }
    }
    if (nb)
        rp_byte(acc);
}
static void lp_frame(uint32_t cmd, const uint8_t *a, uint32_t na)
{
    if (cmd == PL_XINFO) {
        lp_info();
    } else if (cmd == PL_XMAP) {
        lp_xmap();
    } else if (cmd == PL_XERASE) {
        rp_byte(na ? a[0] : 127u);
        rp_byte(na >= 2u ? (uint32_t)lp_erase(a[0], a[1]) : 1u);
    } else if (cmd == PL_XWRITE) {
        uint8_t *buf = sb_buf;
        const uint32_t off = na >= 3u ? rp_arg(a, 3) : 0u;
        const uint32_t got = na > 3u ? rp_unpack(a + 3, na - 3u, buf, 256u) : 0u;
        rp_num(off, 3);
        lp_map();
        rp_byte(got ? (uint32_t)lp_put(off, buf, got, -1, LP_SIZE) : 1u);
    } else {                                 /* PL_XREMOVE */
        const uint32_t u = na >= 2u ? rp_arg(a, 2) : LP_NU;
        rp_num(u, 2);
        rp_byte(u < LP_NU ? (uint32_t)lp_remove(u * LP_ALIGN) : 1u);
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
        uint32_t whole;
        lp_map();
        whole = lp_valid;
        rp_byte(NPLUG);
        rp_num(plug_expect[2], 5);
        rp_num(synth_plugins & ((1u << NPLUG) - 1u), 2);
        rp_num(plug_scan(), 2);
        rp_num(whole & ~plug_scan(), 2);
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
        rp_byte((uint32_t)plug_end((int)k));
    }
}
