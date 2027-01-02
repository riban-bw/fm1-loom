/* SPDX-License-Identifier: MPL-2.0 */
/* grand, a modal concert grand, as a LOOM-8 plugin (PLUGINS.md): tools/plugin_pack.py plugins/grand. It is
 * not built into any firmware; the host tests compile it in (tests/host/synth_test.c, plugins_mute_test.c).
 * Reduced from Open Grand's "Lune Physical" model (MIT; calibration from the bitKlavier Grand, CC BY 4.0): GP_MODES
 * decaying sines a note (grand_tables.h, made by tools/gen_grand.py). */
#include "loomplug.h"
#include "grand_tables.h"
#define GP_INV_SR (1.0f / LP_SR)
/* grand (engine 15: synth.h EG_PLUG0). Each mode is a rotating phasor shrinking by r a sample: (re, im) turned by
 * (c, s) = r (cos w, sin w), its output im. (Not lace's two-pole recursion: in float that mistunes the piano's
 * bass by tens of cents.) A strike adds each mode's level to its phasor, so the strings keep ringing under a repeated note. the state is the voice's.
 * scratch[0] a strike due, [1] samples since a strike from silence, [2] the modes sounding */
typedef struct {
    float re[GP_MODES], im[GP_MODES], c[GP_MODES], s[GP_MODES];
    float key[4];
} gp_slot_t;
_Static_assert(sizeof(gp_slot_t) <= LP_STATE_BYTES, "grand's state in a voice's");
/* The note's modes, interpolated between the table's two nearest keys, so that the timbre
 * changes a little with every semitone rather than in a jump every third one */
static void gp_modes(int note, gp_mode_t *out)
{
    int k = note - 21, i, j, n;
    float t;
    k = k < 0 ? 0 : k > 87 ? 87 : k;
    i = k / 3;
    j = i < GP_KEYS - 1 ? i + 1 : i;
    t = (float)(k - 3 * i) * (1.0f / 3.0f);
    for (n = 0; n < GP_MODES; n++) {
        const gp_mode_t *a = &GP_TABLE[i][n], *b = &GP_TABLE[j][n];
        out[n].ratio = a->ratio + (b->ratio - a->ratio) * t;
        out[n].decay = (uint16_t)((float)a->decay + (float)(b->decay - a->decay) * t);
        out[n].amp = (int16_t)((float)a->amp + (float)(b->amp - a->amp) * t);
    }
}
#define GP_LEVEL 1.8f
#define GP_THUD 0.03f           /* The thud's level against the strings', at the bottom */
#define GP_THUD_UP 0.30f        /* And how much more at the top */
#define GP_THUD_FALL 0.9962f    /* Its fall a sample (about 6 ms) */
#define GP_GROWL 0.85f           /* The low strings' added harmonics (gp_growl) */
static void gp_coeffs(const lp_voice_t *v, gp_slot_t *sl, float f)
{
    gp_mode_t md[GP_MODES];
    float damp = v->knob[1], stretch = (v->xknob[1] - 64.0f) * (1.0f / 64.0f), det = v->xknob[0] * (1.0f / 127.0f), dk;
    int k;
    if (sl->key[0] == -f && sl->key[1] == damp && sl->key[2] == stretch && sl->key[3] == det)
        return;
    sl->key[0] = -f;
    sl->key[1] = damp;
    sl->key[2] = stretch;
    sl->key[3] = det;
    gp_modes(v->note, md);
    dk = fm_exp2f((damp - 0.504f) * 4.0f);
    for (k = 0; k < GP_MODES; k++) {
        float r = md[k].ratio, fk, rr;
        r *= 1.0f + stretch * 0.0005f * fm_minf(r * r, 100.0f);
        if (GP_AFTER & (1u << k))
            r *= 1.0f + det * 0.012f;
        fk = f * r;
        if (fk > 0.45f * LP_SR) {
            sl->c[k] = sl->s[k] = sl->re[k] = sl->im[k] = 0.0f;
            continue;
        }
        rr = fm_expf(-(float)md[k].decay * 0.01f * dk * GP_INV_SR);
        sl->c[k] = rr * fm_cosf(FM_TWO_PI * fk * GP_INV_SR);
        sl->s[k] = rr * fm_sin_turns(fk * GP_INV_SR);
    }
}
static void gp_strike(const lp_voice_t *v, gp_slot_t *sl)
{
    gp_mode_t md[GP_MODES];
    float hard = v->knob[2], body = v->xknob[2] * (1.0f / 127.0f), vb = v->xknob[3] * (1.0f / 127.0f);
    float tilt = (v->knob[0] - 0.504f) * 1.2f + (hard - 0.63f) * 0.6f + (v->vel - 0.7f) * vb * 1.5f;
    float fund = fm_exp2f((body - 0.504f) * 2.5f), amp[GP_MODES], p0 = 0.0f, p1 = 0.0f, nrm, sum = 0.0f;
    int k;
    gp_modes(v->note, md);
    for (k = 0; k < GP_MODES; k++) {
        float r = md[k].ratio, a = (float)md[k].amp * (1.0f / 32767.0f);
        amp[k] = 0.0f;
        if (sl->c[k] == 0.0f && sl->s[k] == 0.0f)
            continue;
        p0 += a * a;
        a *= fm_exp2f(tilt * fm_clampf(fm_log2f(fm_maxf(r, 0.5f)), 0.0f, 3.0f));
        if (r < 1.5f)
            a *= fund;
        p1 += a * a;
        amp[k] = a;
    }
    nrm = p1 > 0.0f ? fm_sqrtf(p0) * fm_rsqrtf(p1) * fm_exp2f((body - 0.504f) * 0.5f) : 0.0f;
    for (k = 0; k < GP_MODES; k++) {
        sl->re[k] += amp[k] * nrm;
        sum += amp[k] * nrm;
    }
    {   /* The hammer's thud: a few ms of noise, low-passed so it is felt rather than a click, more of
         * it up the keyboard, and more with a hard hammer or a hard touch */
        float x = fm_clampf((float)(v->note - 21) * (1.0f / 87.0f), 0.0f, 1.0f);
        float fc = (350.0f + 1400.0f * x) * fm_exp2f((hard - 0.63f) * 2.0f);
        float lp = 1.0f - fm_expf(-FM_TWO_PI * fc * GP_INV_SR);
        v->scratch[6] = lp;
        v->scratch[3] = sum * (GP_THUD + GP_THUD_UP * x) * fm_rsqrtf(lp * 0.083f) *   /* (the filter's loss made up) */
                  fm_exp2f((hard - 0.63f) * 1.5f + (v->vel - 0.79f) * vb * 2.0f);
    }
}
static void gp_thud(const lp_voice_t *v, float *ev, float *od, int m)
{
    float lv = v->scratch[3], a = v->scratch[4], b = v->scratch[5];
    const float lp = v->scratch[6];
    int i;
    for (i = 0; i < m && lv > 1e-4f; i++) {
        a += lp * ((float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f) * lv - a);
        b += lp * (a - b);
        ev[i] += 0.5f * b;
        od[i] += 0.5f * b;
        lv *= GP_THUD_FALL;
    }
    v->scratch[3] = lv > 1e-4f ? lv : 0.0f;
    v->scratch[4] = fm_flush(a);
    v->scratch[5] = fm_flush(b);
}
static void gp_growl(const lp_voice_t *v, float *ev, float *od, int m)
{
    const float g = fm_clampf((float)(60 - v->note) * (1.0f / 24.0f), 0.0f, 1.0f) * GP_GROWL;
    float dc = v->scratch[7];
    int i;
    if (g <= 0.0f)
        return;
    for (i = 0; i < m; i++) {
        const float x = ev[i] + od[i], y = g * x * x;
        dc += 0.004f * (y - dc);
        ev[i] += 0.5f * (y - dc);
        od[i] += 0.5f * (y - dc);
    }
    v->scratch[7] = fm_flush(dc);
}
LP_INLINE void gp_two(gp_slot_t *sl, int a, int b, float *acc, int m)
{
    float xr = sl->re[a], xi = sl->im[a], yr = sl->re[b], yi = sl->im[b];
    const float ac = sl->c[a], as = sl->s[a], bc = sl->c[b], bs = sl->s[b];
    int j;
    for (j = 0; j < m; j++) {
        const float x = ac * xr - as * xi, y = bc * yr - bs * yi;
        acc[j] += xi + yi;
        xi = as * xr + ac * xi;
        xr = x;
        yi = bs * yr + bc * yi;
        yr = y;
    }
    sl->re[a] = fm_flush(xr);
    sl->im[a] = fm_flush(xi);
    sl->re[b] = fm_flush(yr);
    sl->im[b] = fm_flush(yi);
}
static int gp_run(const lp_voice_t *v, float *xl, float *xr, int m)
{
    gp_slot_t *sl = (gp_slot_t *)(void *)v->state;
    int fresh = sl->key[0] == 0.0f;
    float ev[LP_SUB], od[LP_SUB], f = fm_clampf(v->freq, 16.0f, 12000.0f), sp = 1.0f - v->knob[3], n = v->scratch[1];
    int i, k, on = 0;
    for (i = 0; i < m; i++)
        ev[i] = od[i] = 0.0f;
    if (v->scratch[0] > 0.5f && !fresh && sl->key[0] != -f) {
        for (k = 0; k < GP_MODES; k++)
            sl->re[k] = sl->im[k] = 0.0f;
        fresh = 1;
    }
    gp_coeffs(v, sl, f);
    if (v->scratch[0] > 0.5f) {
        gp_strike(v, sl);
        v->scratch[0] = 0.0f;
        n = fresh ? 0.0f : 1e6f;
    }
    for (k = 0; k < GP_MODES; k += 4) {
        for (i = 0; i < 2; i++) {
            int a = k + i, b = a + 2;
            int la = fm_fabsf(sl->re[a]) + fm_fabsf(sl->im[a]) > 3e-5f;
            int lb = fm_fabsf(sl->re[b]) + fm_fabsf(sl->im[b]) > 3e-5f;
            if (!la && !lb) {
                sl->re[a] = sl->im[a] = sl->re[b] = sl->im[b] = 0.0f;
                continue;
            }
            on += 2;
            gp_two(sl, a, b, i ? od : ev, m);
        }
    }
    gp_growl(v, ev, od, m);
    gp_thud(v, ev, od, m);
    v->scratch[2] = (float)on;
    {
        float len = 24.0f + (1.0f - v->knob[2]) * (1.0f - v->knob[2]) * 900.0f, il = 1.0f / len;
        for (i = 0; i < m; i++) {
            float g = fm_minf((n + (float)i) * il, 1.0f) * GP_LEVEL;
            xl[i] = (ev[i] + sp * od[i]) * g;
            xr[i] = (od[i] + sp * ev[i]) * g;
        }
    }
    v->scratch[1] = fm_minf(n + (float)m, 1e6f);
    return on != 0;
}

/* grand: three strings (separated to indicate detune) between bridges with a felt hammer under them */
static void gp_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const float lv = p->level, x0 = 30.0f, len = 180.0f, cy = (float)p->height * 0.38f;
    const float sh = lv * fm_sin_turns((float)p->frame * 0.37f), det = (float)p->xknob[0] / 127.0f;
    const float hr = 6.0f + 6.0f * (1.0f - (float)p->knob[2] / 127.0f), hx = x0 + len * 0.14f;
    const float hy = cy + 14.0f + hr + (1.0f - lv) * 16.0f;
    g->rect((int)x0 - 6, (int)cy - 14, 6, 28, 2, LP_DIM);
    g->rect((int)(x0 + len), (int)cy - 14, 6, 28, 2, LP_DIM);
    for (int s = 0; s < 3; s++) {
        const float y = cy + (float)(s - 1) * (7.0f + 4.0f * det), ph = det * (float)s * 0.3f;
        for (int k = 0; k <= 24; k++) {
            float u = (float)k / 24.0f;
            g->curve(x0 + u * len, y + 6.0f * sh * fm_sin_turns(ph + 0.25f) * fm_sin_turns(0.5f * u), LP_NOW, k == 0);
        }
    }
    g->line(hx + 34.0f, hy + 14.0f, hx, hy, LP_DIM, 3.0f);
    g->dot(hx, hy, hr, LP_NOW);
}
static int gp_cost(const float *scratch) { return 3 + ((int)scratch[2] + 1) / 2; }   /* (an estimate) */

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 15,
    .name = "grand",
    .about = "modal concert grand piano",
    .page = "Strings",
    .knob = {{"bright", 64, LP_PLAIN}, {"damp", 64, LP_PLAIN}, {"hardness", 80, LP_PLAIN}, {"width", 64, LP_PLAIN}},
    .xknob = {{"detune", 0, LP_PLAIN}, {"stretch", 64, LP_BIPOLAR}, {"body", 64, LP_PERCENT}, {"vel", 64, LP_PERCENT}},
    .stereo = 1,
    .glide = 0xA,
    .cost = 6,
    .run = gp_run,
    .cost_of = gp_cost,
    .picture = gp_picture,
};
