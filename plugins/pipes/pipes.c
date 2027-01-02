/* SPDX-License-Identifier: GPL-3.0-or-later */
/* pipes, a pipe organ of six stops, as a LOOM-8 plugin (PLUGINS.md): tools/plugin_pack.py plugins/pipes. After
 * Aeolus (Fons Adriaensen, SimulPiscator's fork; GPL-3.0-or-later, https://github.com/SimulPiscator/aeolus): a pipe
 * is additive, its harmonics each with a level and an attack of its own (the higher ones speak sooner), its pitch
 * rising into tune as it speaks, and a slow random wander of the pitch (the wind's instability). So this file is
 * GPL-3.0-or-later too. The stops' spectra are this plugin's own (Aeolus' are binary stop files): a principal,
 * a stopped flute (odd harmonics), an octave, a mixture (2', 1 1/3', 1', breaking back an octave from C5 up), a
 * stopped 16' and a trumpet.
 *
 * All the stops sound harmonics of half the note (the 16'), PP_H of them, so a voice is PP_H sines whatever is
 * drawn: each a phasor turned a sample at a time, its level gliding to what the stops ask for. The tremulant and the
 * room are the track's (its LFO, the reverb).
 * Engine page: principal 8', flute 8', octave 4', mixture; the Stops page: bourdon 16', trumpet 8', attack (how
 * slowly the pipes speak), wind (the pitch's wander and a breath of noise) */
#include "loomplug.h"

#define PP_H 24                            /* harmonics of the 16' */
#define PP_GAIN 0.22f
typedef struct {
    float re[PP_H], im[PP_H], c[PP_H], s[PP_H], a[PP_H];
    float t;                               /* samples since the key went down */
    float z;                               /* the wind's wander (cents) */
    float lp, hp;                          /* the breath's noise, filtered */
    float on;                              /* 1 once the phasors are set going */
} pp_t;
_Static_assert(sizeof(pp_t) <= 512, "its state (.state)");

/* each stop's harmonics (of its own pitch), as levels: from the dB the voicing asks for */
static const float PP_PRINCIPAL[8] = {1.0f, 0.562f, 0.282f, 0.2f, 0.112f, 0.079f, 0.045f, 0.032f};   /* 0 -5 -11 -14 -19 .. */
static const float PP_FLUTE[7] = {1.0f, 0.04f, 0.2f, 0.01f, 0.05f, 0.0032f, 0.016f};    /* stopped: the odd ones */
static const float PP_TRUMPET[10] = {1.0f, 0.891f, 0.708f, 0.631f, 0.501f, 0.447f, 0.355f, 0.282f, 0.224f, 0.178f};
static const float PP_BOURDON[5] = {1.0f, 0.032f, 0.158f, 0.0056f, 0.032f};
static const float PP_RANK[2] = {1.0f, 0.398f};                      /* a mixture rank: bright, short */

/* adds a stop of level g, its pitch harmonic `at` of the 16', its harmonics' levels h[n] */
static void pp_stop(float *tgt, float g, int at, const float *h, int n)
{
    for (int k = 0; k < n && at * (k + 1) <= PP_H; k++)
        tgt[at * (k + 1) - 1] += g * h[k];
}

static int pp_run(const lp_voice_t *v, float *l, float *r, int n)
{
    pp_t *p = (pp_t *)(void *)v->state;
    float tgt[PP_H], out[LP_SUB];
    const float f = fm_clampf(v->freq, 16.0f, 12000.0f) * 0.5f, slow = 0.3f + 2.7f * v->xknob[2] * (1.0f / 127.0f);
    const float wind = v->xknob[3] * (1.0f / 127.0f), inv = 1.0f / (float)n;
    const int brk = v->note >= 72;        /* (the mixture breaks back) */
    float rise, cents;
    (void)r;
    if (v->scratch[0] > 0.5f) {            /* a key down: the pipe speaks again */
        v->scratch[0] = 0.0f;
        p->t = 0.0f;
    }
    if (p->on == 0.0f) {
        for (int j = 0; j < PP_H; j++) {
            const float ph = (float)(lp_rand(v->rng) >> 8) * (1.0f / 16777216.0f);
            p->re[j] = fm_sin_turns(ph + 0.25f);
            p->im[j] = fm_sin_turns(ph);
        }
        p->on = 1.0f;
    }
    for (int j = 0; j < PP_H; j++)
        tgt[j] = 0.0f;
    pp_stop(tgt, v->knob[0], 2, PP_PRINCIPAL, 8);
    pp_stop(tgt, v->knob[1] * 1.2f, 2, PP_FLUTE, 7);
    pp_stop(tgt, v->knob[2] * 0.8f, 4, PP_PRINCIPAL, 6);
    pp_stop(tgt, v->knob[3] * 0.45f, brk ? 4 : 8, PP_RANK, 2);
    pp_stop(tgt, v->knob[3] * 0.35f, brk ? 6 : 12, PP_RANK, 2);
    pp_stop(tgt, v->knob[3] * 0.3f, brk ? 8 : 16, PP_RANK, 2);
    pp_stop(tgt, v->xknob[0] * (1.0f / 127.0f), 1, PP_BOURDON, 5);
    pp_stop(tgt, v->xknob[1] * (0.7f / 127.0f), 2, PP_TRUMPET, 10);
    /* the pitch: rising into tune as the pipe speaks (20 cents under at first), and the wind's slow wander */
    rise = fm_expf(-p->t / (0.02f * slow * LP_SR));
    p->z += 0.02f * (wind * 12.0f * ((float)(lp_rand(v->rng) >> 8) * (1.0f / 16777216.0f) - 0.5f) - p->z);
    cents = -20.0f * rise + p->z * 4.0f;
    {   /* each harmonic's turn a sample, the fundamental's multiplied up; its attack, the higher ones sooner
         * (about 60 ms for the 16's first, times attack): e^-x (e^-0.12x)^j */
        const float fr = f * fm_exp2f(cents * (1.0f / 1200.0f)) * (1.0f / LP_SR), x = (float)n / (0.06f * slow * LP_SR);
        const float c1 = fm_sin_turns(fr + 0.25f), s1 = fm_sin_turns(fr), e12 = fm_expf(-0.12f * x);
        float cj = c1, sj = s1, ej = fm_expf(-x);
        for (int j = 0; j < PP_H; j++) {
            const float w = fr * (float)(j + 1), aim = w < 0.45f ? tgt[j] / (1.0f + w * (LP_SR / 5000.0f)) : 0.0f;
            const float cn = cj * c1 - sj * s1;   /* (the treble a little softer, nothing over 0.45 fs) */
            p->c[j] = cj;
            p->s[j] = sj;
            sj = sj * c1 + cj * s1;
            cj = cn;
            tgt[j] = p->a[j] + (aim - p->a[j]) * (1.0f - ej);   /* (where it will be at the block's end) */
            ej *= e12;
        }
    }
    for (int i = 0; i < n; i++)
        out[i] = 0.0f;
    for (int j = 0; j < PP_H; j++) {
        float re = p->re[j], im = p->im[j], a = p->a[j], g;
        const float c = p->c[j], s = p->s[j], da = (tgt[j] - a) * inv;
        if (a < 1e-5f && tgt[j] < 1e-5f) {   /* (silent: left where it is) */
            p->a[j] = 0.0f;
            continue;
        } else {
            for (int i = 0; i < n; i++) {
                const float x = re * c - im * s;
                im = re * s + im * c;
                re = x;
                a += da;
                out[i] += a * im;
            }
        }
        g = 1.5f - 0.5f * (re * re + im * im);
        p->re[j] = re * g;
        p->im[j] = im * g;
        p->a[j] = fm_flush(tgt[j]);
    }
    if (wind > 0.0f) {                     /* the wind in the pipes: band-limited noise, loudest as it speaks */
        const float br = wind * (0.006f + 0.05f * rise);
        for (int i = 0; i < n; i++) {
            const float w = (float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f);
            p->lp += 0.2f * (w - p->lp);
            p->hp += 0.02f * (p->lp - p->hp);
            out[i] += br * (p->lp - p->hp);
        }
    }
    for (int i = 0; i < n; i++)
        l[i] = out[i] * PP_GAIN;
    p->t += (float)n;
    return 1;
}

/* the stops' pipes in the knobs' order (the engine page's principal, flute, octave and mixture, then the Stops
 * page's bourdon 16' and trumpet), each as long as its stop's foot (the bourdon tallest, the mixture's three short
 * ranks), an outline filled from its foot as far as its stop is drawn, so the picture follows the knob all the way.
 * The page's stops bright, the other page's dim. A stopped pipe (flute, bourdon) has its cap, the trumpet its flared
 * bell. While it plays the fill moves with the sound */
LP_INLINE void pp_frame(const lp_gfx_t *g, int x, int y, int w, int h, int c)
{
    g->rect(x, y, w, 2, 0, c);
    g->rect(x, y + h - 2, w, 2, 0, c);
    g->rect(x, y, 2, h, 0, c);
    g->rect(x + w - 2, y, 2, h, 0, c);
}
LP_INLINE void pp_pipe(const lp_gfx_t *g, int x, int w, int top, int base, float amt, int kind, int c)
{
    const int h = base - top, f = (int)((float)h * amt + 0.5f);
    if (kind == 2) {                       /* the trumpet: its resonator widening up to its bell, three pieces */
        for (int k = 0; k < 3; k++) {
            const int y = top + k * h / 3, hh = h / 3 + 1, ww = w - 2 * k - 2 * (k == 2), xx = x + (w - ww) / 2;
            const int fill = f - (base - (y + hh));
            pp_frame(g, xx, y, ww, hh, c);
            if (fill > 0)
                g->rect(xx, y + hh - (fill < hh ? fill : hh), ww, fill < hh ? fill : hh, 0, c);
        }
        return;
    }
    pp_frame(g, x, top, w, h, c);
    if (f > 0)
        g->rect(x, base - f, w, f, 0, c);
    if (kind == 1)                         /* a stopped pipe's cap */
        g->rect(x - 2, top - 3, w + 4, 3, 1, c);
    if (f > h / 5 && c == LP_NOW)          /* its mouth, across the fill */
        g->rect(x + 2, base - h / 5, w - 4, 2, 1, LP_DIM);
}
static void pp_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    /* principal 8', flute 8', octave 4', the mixture (its own), bourdon 16', trumpet 8' */
    static const uint8_t LEN[6] = {8, 8, 4, 0, 16, 8}, WIDE[6] = {14, 16, 11, 27, 18, 16}, KIND[6] = {0, 1, 0, 0, 1, 2};
    const uint8_t amt[6] = {p->knob[0], p->knob[1], p->knob[2], p->knob[3], p->xknob[0], p->xknob[1]};
    const int base = p->height - 10, tall = base - 18, gap = 14, split = 26;
    const float sway = 0.04f * p->level * fm_sin_turns((float)p->frame * 0.11f);
    int x = (240 - (14 + 16 + 11 + 27 + 18 + 16) - 4 * gap - split) / 2;
    for (int s = 0; s < 6; s++) {
        const float a = (float)amt[s] * (1.0f / 127.0f), shown = a > 0.0f ? fm_clampf(a + a * sway, 0.0f, 1.0f) : 0.0f;
        const int c = (s < 4 ? p->page == 0 : p->page == 1) ? LP_NOW : LP_DIM;
        if (s != 3) {
            pp_pipe(g, x, WIDE[s], base - tall * LEN[s] / 16, base, shown, KIND[s], c);
        } else {                           /* the mixture: three ranks, each shorter */
            for (int r = 0; r < 3; r++)
                pp_pipe(g, x + r * 10, 7, base - tall * (3 - r) / 14, base, shown, 0, c);
        }
        x += WIDE[s] + (s == 3 ? split : gap);
    }
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 17,
    .name = "pipes",
    .about = "pipe organ with 6 stops",
    .page = "Stops",
    .knob = {{"principal", 100, LP_PERCENT}, {"flute", 0, LP_PERCENT}, {"octave", 70, LP_PERCENT},
             {"mixture", 0, LP_PERCENT}},
    .xknob = {{"bourdon", 0, LP_PERCENT}, {"trumpet", 0, LP_PERCENT}, {"attack", 40, LP_PLAIN}, {"wind", 30, LP_PLAIN}},
    .stereo = 0,
    .glide = 0xF,
    .cost = 10,
    .run = pp_run,
    .picture = pp_picture,
    .state = sizeof(pp_t),
};
