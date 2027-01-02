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
    X(tartan) X(acid) X(kit) X(dirt) X(motion) X(delay) X(reverb)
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
#define LP_PLACES (LP_ENGINES + LP_EFFECTS)   /* the added plugins' places: the engines' (15..30), the effects' (dsp/efx.h
                                             * EF_PLUG0..) */
#define LP_LIST LP_PLACES                   /* the added plugins that are there, listed at most (one an id, each given
                                             * a place: the installers remove its old one first, and refuse more) */
#define LP_NEED_ERASE 7
#ifndef LP_DESC_OFF
#define LP_DESC_OFF(p, off, desc) ((desc) - (uint32_t)(uintptr_t)(p))
#endif
#ifdef PLAT_HOST
#define LP_SPARE
#else
#define LP_SPARE __attribute__((section(".spare")))
#endif
static uint16_t lp_list[LP_LIST] LP_SPARE;            /* the live added plugins' units (lp_map; their lengths:
                                                        * their headers', lp_len) */
static int16_t lp_at[LP_PLACES] LP_SPARE;              /* each place's plugin (an added engine's, then an added
                                                        * effect's), since the start (its area unit; -1 none) */
static uint16_t lp_valid LP_SPARE;                     /* bit k: the build's plugin k is whole there */
static uint8_t lp_nlist LP_SPARE;
_Static_assert(NPLUG <= 16 && LP_NU < 0x8000u, "lp_valid, lp_at");

#define plug_crc32 st_crc32                 /* (fm1-base's storage.c: zlib's CRC-32) */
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
/* The user's removals of the build's plugins, kept where a firmware update never writes: the area's last unit (the
 * package's plugins end a sector or more below it, tools/plugin_build.py), so a firmware installed after puts back
 * only what the user did not take away (plug_boot takes those away again). Its magic, then a word for each of the
 * build's plugins by its number (dsp/plug.h PL_*, the same in every build): removed while an odd count of its bits are
 * cleared, a bit more cleared at each change (no erase: 32 changes, then it stays as it is). The installers are told
 * of the units before it only (LP_UNITS), and an erase of its sector writes it back */
#define LP_REC (LP_SIZE - LP_ALIGN)
#define LP_REC_MAGIC 0x564D524Cu                /* "LRMV" */
#define LP_UNITS (LP_NU - 1u)                   /* the units for plugins: all but the record's */
_Static_assert(NPLUG <= LP_ALIGN / 4u - 1u, "a word of the record for each of the build's plugins");
static int lp_odd(uint32_t w)
{
    uint32_t c = 0;
    for (uint32_t x = ~w; x; x &= x - 1u)
        c++;
    return (int)(c & 1u);
}
static int lp_rec_gone(int k)               /* the user took the build's plugin k away */
{
    return rd32(LP_REC) == LP_REC_MAGIC && lp_odd(rd32(LP_REC + 4u + 4u * (uint32_t)k));
}
static int lp_flip(uint32_t off);
static void lp_rec_set(int k, int gone)
{
    if (rd32(LP_REC) != LP_REC_MAGIC) {
        const uint32_t m = LP_REC_MAGIC;
        const uint8_t *p = plat_data(LP_LO + LP_REC);
        for (uint32_t i = 0; gone && i < LP_ALIGN; i++)
            if (p[i] != 0xFFu)
                return;                          /* (not erased there: an added plugin of before 2027-01's, kept) */
        if (!gone || sb_data_write(LP_LO + LP_REC, (const uint8_t *)&m, 4))
            return;
    }
    if (lp_odd(rd32(LP_REC + 4u + 4u * (uint32_t)k)) != gone)
        (void)lp_flip(LP_REC + 4u + 4u * (uint32_t)k);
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
    if (h->magic != LP_MAGIC || h->abi != LP_ABI || !LP_ID_OK(h->id) || h->at != LP_LO + off ||
        h->len > LP_SIZE - off - LP_HDR)
        return 0;
    d = LP_DESC_OFF(p, LP_LO + off, h->desc);
    if (d < LP_HDR || d >= LP_HDR + h->len || plug_crc32(p + LP_HDR, h->len) != h->crc)
        return 0;
    return LP_HDR + h->len;
}
#define LP_AT(i) ((uint32_t)lp_list[i] * LP_ALIGN)
static uint32_t lp_len(uint32_t i) { return LP_HDR + rd32(LP_AT(i) + __builtin_offsetof(lp_hdr_t, len)); }   /* (with its
                                                  * header; checked whole by lp_map) */
static uint32_t lp_units(uint32_t n) { return (n + LP_ALIGN - 1u) / LP_ALIGN; }
/* what is in the area: the build's plugins whole there (lp_valid), the added ones that are there (lp_list) */
static void lp_map(void)
{
    lp_hdr_t h;
    lp_valid = 0;
    lp_nlist = 0;
    for (int k = 0; k < NPLUG; k++)
        lp_valid |= (uint16_t)(plug_whole(k) << k);
    for (uint32_t u = 0; u < LP_NU;) {
        const uint32_t off = u * LP_ALIGN;
        uint32_t n = 0;
        for (int k = 0; k < NPLUG && !n; k++)   /* (a whole plugin of the build's: nothing else in its bytes) */
            if (lp_valid >> k & 1u && off >= plug_lo(k) && off < plug_hi(k))
                n = lp_units(plug_hi(k) - off);
        if (!n && rd32(off) == LP_MAGIC && (n = lp_units(lp_check(off, &h))) && lp_live(h.state)) {
            if (lp_nlist < LP_LIST) {
                lp_list[lp_nlist++] = (uint16_t)u;
            }
        }
        u += n ? n : 1u;
    }
}
/* a plugin that is there has bytes in [lo, hi) of the area */
static int lp_taken(uint32_t lo, uint32_t hi)
{
    for (int k = 0; k < NPLUG; k++)
        if (lp_valid >> k & 1u && lp_live(plug_state(k)) && plug_lo(k) < hi && plug_hi(k) > lo)
            return 1;
    for (uint32_t i = 0; i < lp_nlist; i++)
        if (LP_AT(i) < hi && LP_AT(i) + lp_len(i) > lo)
            return 1;
    return 0;
}
/* the place (0.. LP_PLACES - 1) of listed plugin i; -1 none */
static int lp_place_of(uint32_t i)
{
    for (int e = 0; e < LP_PLACES; e++)
        if (lp_at[e] == (int16_t)lp_list[i])
            return e;
    return -1;
}
/* what it answers to there: an engine's number (15..30), an effect's (dsp/efx.h EF_PLUG0..); 0 none */
static uint32_t lp_as(int e)
{
    return e < 0 ? 0u : e < LP_ENGINES ? (uint32_t)(LP_ID_FIRST + e) : (uint32_t)(EF_PLUG0 + e - LP_ENGINES);
}
/* listed plugin i's description's second word (an engine's number it would like, or LP_FX: an effect), read where the
 * flash is; 0 not whole */
static uint32_t lp_want(uint32_t i, uint32_t *id)
{
    lp_hdr_t h;
    uint32_t w = 0;
    const uint8_t *p = plat_data(LP_LO + LP_AT(i));
    *id = lp_check(LP_AT(i), &h) ? h.id : 0u;
    if (*id)
        memcpy(&w, p + LP_DESC_OFF(p, LP_LO + LP_AT(i), h.desc) + 4u, 4);
    return w;
}
/* each added plugin its place: an engine the engine it would like (its lp_desc_t.engine) when free, else the first
 * free; an effect the first free of the effects'; the lowest id first (so which gets a place two would like depends on
 * what is installed, not where it is), one id once */
static void lp_places(void)
{
    uint32_t id[LP_LIST], want[LP_LIST];
    for (int e = 0; e < LP_PLACES; e++)
        lp_at[e] = -1;
    for (uint32_t i = 0; i < lp_nlist; i++) {
        const uint32_t w = lp_want(i, &id[i]);
        want[i] = w == LP_FX ? LP_PLACES : w - LP_ID_FIRST < LP_ENGINES ? w - LP_ID_FIRST : LP_ENGINES;   /* (an
                                                 * effect's: LP_PLACES; an engine's: its place, or none) */
        for (uint32_t j = 0; j < i; j++)
            if (id[j] == id[i])
                id[i] = 0;                           /* (the same plugin twice: the first) */
    }
    for (uint32_t placed = 0, pass = 0; pass < 2; pass++)   /* (each place: 0 the lowest id wanting it, 1 the lowest left) */
        for (uint32_t e = 0; e < LP_PLACES; e++) {
            int b = -1;
            for (uint32_t i = 0; lp_at[e] < 0 && i < lp_nlist; i++)
                if (!(placed >> i & 1u) && id[i] && (want[i] == LP_PLACES) == (e >= LP_ENGINES) &&
                    (pass || want[i] == e) && (b < 0 || id[i] < id[b]))
                    b = (int)i;
            if (b >= 0) {
                placed |= 1u << b;
                lp_at[e] = (int16_t)lp_list[b];
            }
        }
}
/* place e's header in the flash (e: an engine's place 0.., then the effects'), and a word of it; 0 none there (synth.c
 * and efx.c read an added plugin's id and presets here, RAM being short: loomplug.h LP_ENGINES) */
const uint8_t *plug_place(int e)
{
    return (unsigned)e < LP_PLACES && lp_at[e] >= 0 ? plat_data(LP_LO + (uint32_t)lp_at[e] * LP_ALIGN) : 0;
}
uint32_t plug_place_word(int e, uint32_t at)
{
    return (unsigned)e < LP_PLACES && lp_at[e] >= 0 ? rd32((uint32_t)lp_at[e] * LP_ALIGN + at) : 0u;
}
static void plug_boot(void)
{
    lp_hdr_t h;
    plat_code_window((const uint8_t *)plat_data(LP_LO) + LP_SIZE);
    for (int k = 0; k < NPLUG; k++)              /* (put back by a firmware update, taken away by the user: away) */
        if (lp_rec_gone(k) && plug_valid(k))
            (void)lp_flip(plug_lo(k) + PLUG_STATE);
    synth_plugins = plug_scan();
    lp_map();
    lp_places();
    for (int i = 0; i < LP_EFFECTS; i++) {       /* (the effects' places) */
        const int16_t u = lp_at[LP_ENGINES + i];
        if (u >= 0 && lp_check((uint32_t)u * LP_ALIGN, &h))
            efx_lp_set(i, (const lp_fx_desc_t *)(uintptr_t)h.desc, h.id);
        else
            efx_lp_set(i, 0, 0);
    }
    for (int i = 0; i < LP_ENGINES; i++)
        if (lp_at[i] >= 0 && lp_check((uint32_t)lp_at[i] * LP_ALIGN, &h)) {
            const uint8_t *p = plat_data(LP_LO + (uint32_t)lp_at[i] * LP_ALIGN);
            synth_plugin_set(LP_ID_FIRST + i, (const lp_desc_t *)(uintptr_t)h.desc);
            synth_plugin_id_set(LP_ID_FIRST + i, h.id);
            if (h.presets >= LP_HDR && h.presets < LP_HDR + h.len)   /* (its presets, after its code: loomplug.h) */
                synth_plugin_presets_set(LP_ID_FIRST + i, p + h.presets, LP_HDR + h.len - h.presets);
            else
                synth_plugin_presets_set(LP_ID_FIRST + i, 0, 0);
        } else {
            synth_plugin_set(LP_ID_FIRST + i, 0);
            synth_plugin_id_set(LP_ID_FIRST + i, 0);
            synth_plugin_presets_set(LP_ID_FIRST + i, 0, 0);
        }
}
/* n bytes at area offset off, where they may go: 0 ok, 1 range, 3 the write failed, 4 a plugin is there,
 * 7 the flash is not erased under them. In a slot of the build's plugins its state word is skipped, whatever is under
 * it (the plugin written again over its own bytes keeps its state, and is taken back with PL_XREMOVE). (An update
 * record's mark the installers keep out: they choose where a plugin goes, tools/loom_plugins.py marked) */
static int lp_put(uint32_t off, const uint8_t *p, uint32_t n)
{
    const uint8_t *f;
    uint32_t skip = LP_SIZE;
    if (off > LP_REC || !n || n > LP_REC - off)  /* (not the record's unit) */
        return 1;
    if (lp_taken(off, off + n))
        return 4;
    for (int k = 0; k < NPLUG; k++) {
        if (off >= plug_lo(k) && off < plug_hi(k))
            skip = plug_lo(k) + PLUG_STATE;
        if (off <= plug_lo(k) && off + n > plug_lo(k))
            lp_rec_set(k, 0);                    /* (its header written: installed, so no longer taken away) */
    }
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
    uint32_t rec[LP_ALIGN / 4u];
    const int keep = LP_REC / LP_SECTOR >= s && LP_REC / LP_SECTOR < s + n && rd32(LP_REC) == LP_REC_MAGIC;
    lp_map();
    if (lp_taken(s * LP_SECTOR, (s + n) * LP_SECTOR))
        return 4;
    if (keep)                                    /* (the record's sector: the record written back) */
        memcpy(rec, plat_data(LP_LO + LP_REC), LP_ALIGN);
    for (uint32_t i = s; i < s + n && !rc; i++)
        if (plat_data_erase(LP_LO + i * LP_SECTOR))
            rc = 2;
    if (keep && sb_data_write(LP_LO + LP_REC, (const uint8_t *)rec, LP_ALIGN))
        rc = 2;
    lp_map();
    return rc;
}
/* the plugin at area offset off: an added one removed (it stops at once); the build's taken away (it stops at once,
 * its bytes kept) or, whole but removed, taken back (it plays from the next start). 0 ok, 1 none there, 3 the write */
static int lp_remove(uint32_t off)
{
    int rc = 1;
    lp_map();
    for (int k = 0; k < NPLUG; k++)
        if (off == plug_lo(k) && lp_valid >> k & 1u) {
            const uint32_t f = plat_lock();
            synth_plugins &= ~(1u << k);             /* (taken back: it waits for a start, as one written) */
            plat_unlock(f);
            rc = lp_flip(off + PLUG_STATE);
            lp_rec_set(k, !lp_live(plug_state(k)));  /* (kept past a firmware update) */
        }
    for (uint32_t i = 0; i < lp_nlist; i++)
        if (LP_AT(i) == off) {
            const int e = lp_place_of(i);
            if (e >= 0) {
                const uint32_t f = plat_lock();
                if (e < LP_ENGINES) {
                    synth_plugin_set(LP_ID_FIRST + e, 0);
                    synth_plugin_presets_set(LP_ID_FIRST + e, 0, 0);
                } else
                    efx_lp_set(e - LP_ENGINES, 0, 0);   /* (its slots dry at once: efx_here) */
                lp_at[e] = -1;                       /* (its place free till the start: the next one goes there) */
                plat_unlock(f);
            }
            rc = lp_flip(off + LP_STATE_AT);
        }
    lp_map();
    return rc;
}
/* the engine plugins' commands (tools/loom_plugins.py, app/web/plugins/plugins.js), plugins.c:
 *   (48..51 were the build's plugins' own: the commands below do both kinds since 2027-01)
 *   the area, the build's plugins and the added ones (u: an area offset / LP_ALIGN, two groups):
 *   PL_XINFO  52 [from]          -> LP_ABI, LP_ALIGN / 16, units (2), the area's flash offset / LP_SECTOR (2), the
 *                                   build's plugin id (5), count, then the entries from from (0 without) that fit in a
 *                                   reply (asked again from the next for the rest), each (kind: 1 the build's, 2 an
 *                                   added engine, 3 an
 *                                   added effect; its index, or what it runs as (an engine's number, an effect's:
 *                                   dsp/efx.h EF_PLUG0..; 0 none yet); u, bytes (3), flags: 1 there, 2 running, 4
 *                                   whole; added: its id (4), name (11))
 *   PL_XERASE 53 s n             -> rc             erase n sectors from the area's sector s
 *   PL_XWRITE 54 off3 data       -> rc             up to 256 bytes at area offset off (lp_put)
 *   (55 was PL_XEND: PL_XINFO lists an added plugin once it is whole and checked)
 *   PL_XMAP   56                 -> units, a bit each (7 a byte, the first unit lowest): 1 its bytes all erased
 *   PL_XREMOVE 57 u              -> rc             the plugin at u removed; the build's whole there but removed:
 *                                                  taken back (lp_remove)
 *   PL_XRESTART 58               -> rc             restart the FM-1 now (after this reply), so what was installed
 *                                                  plays: 8 not now (playing, or changes not saved yet)
 * rc: 1 range, 2 erase, 3 write, 4 a plugin is there, 7 not erased there (erase first), 8 busy
 * (numbers in groups of seven bits, the lowest first, as the others here) */
enum { PL_XINFO = 52, PL_XERASE, PL_XWRITE, PL_XMAP = 56, PL_XREMOVE, PL_XRESTART };
static uint8_t plug_restart_due;             /* (PL_XRESTART: after its reply is out, app_sysex) */
static void plug_restart(void)
{
    const uint32_t t0 = plat_ms();
    while (plat_sysex_queued() && plat_ms() - t0 < 200u)   /* (the reply out first: the page waits for it) */
        plat_yield();
    plat_restart();
}
static void lp_info(uint32_t from)          /* the entries from from, as many as a reply holds (the rest: asked again) */
{
    lp_map();
    rp_byte(LP_ABI);
    rp_byte(LP_ALIGN / 16u);
    rp_num(LP_UNITS, 2);
    rp_num(LP_LO / LP_SECTOR, 2);
    rp_num(plug_expect[2], 5);
    rp_byte(NPLUG + lp_nlist);
    for (uint32_t k = from; k < NPLUG; k++) {
        const int whole = lp_valid >> k & 1u;
        if (rp.n + 9u > sizeof rp.b)
            return;
        rp_byte(1);
        rp_byte(k);
        rp_num(plug_lo((int)k) / LP_ALIGN, 2);
        rp_num(PLUG_SLOT_SIZE(k), 3);
        rp_byte((uint32_t)(whole && lp_live(plug_state((int)k))) | (uint32_t)plug_has((int)k) << 1 | (uint32_t)whole << 2);
    }
    for (uint32_t i = from > NPLUG ? from - NPLUG : 0u; i < lp_nlist; i++) {
        const int e = lp_place_of(i);
        if (rp.n + 24u > sizeof rp.b)
            return;
        const lp_hdr_t *h = (const lp_hdr_t *)(const void *)plat_data(LP_LO + LP_AT(i));   /* (on LP_ALIGN) */
        uint32_t id;
        rp_byte(lp_want(i, &id) == LP_FX ? 3u : 2u);
        rp_byte(lp_as(e));
        rp_num(lp_list[i], 2);
        rp_num(lp_len(i), 3);
        rp_byte(1u | (uint32_t)(e >= 0) << 1 | 4u);
        rp_num(h->id, 4);
        for (int c = 0; c < LP_NAME_LEN - 1; c++)
            rp_byte((uint8_t)h->name[c]);
    }
}
static void lp_xmap(void)
{
    uint32_t acc = 0, nb = 0;
    rp_num(LP_UNITS, 2);
    for (uint32_t u = 0; u < LP_UNITS; u++) {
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
static void plug_frame(uint32_t cmd, const uint8_t *a, uint32_t na)
{
    if (cmd == PL_XINFO) {
        lp_info(na >= 1u ? a[0] : 0u);
    } else if (cmd == PL_XMAP) {
        lp_xmap();
    } else if (cmd == PL_XERASE) {
        rp_byte(na >= 2u ? (uint32_t)lp_erase(a[0], a[1]) : 1u);
    } else if (cmd == PL_XWRITE) {
        uint8_t *buf = sb_buf;
        const uint32_t off = na >= 3u ? rp_arg(a, 3) : 0u;
        const uint32_t got = na > 3u ? rp_unpack(a + 3, na - 3u, buf, 256u) : 0u;
        lp_map();
        rp_byte(got ? (uint32_t)lp_put(off, buf, got) : 1u);
    } else if (cmd == PL_XRESTART) {
        const int busy = seq.playing || ui_dirty();
        rp_byte(busy ? 8u : 0u);
        plug_restart_due = (uint8_t)!busy;
    } else {                                 /* PL_XREMOVE */
        const uint32_t u = na >= 2u ? rp_arg(a, 2) : LP_UNITS;
        rp_byte(u < LP_UNITS ? (uint32_t)lp_remove(u * LP_ALIGN) : 1u);
    }
}
