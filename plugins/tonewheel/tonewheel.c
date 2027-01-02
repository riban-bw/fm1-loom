/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tonewheel, a tonewheel organ with nine drawbars, as a LOOM-8 plugin (PLUGINS.md): tools/plugin_pack.py
 * plugins/tonewheel. After setBfree (Fredrik Kilander, Robin Gareus, Will Panther, Ken Restivo; GPL-2.0-or-later,
 * https://github.com/pantherb/setBfree): its 91 tonewheels and their 60 Hz gears, the busses' footages, the key to
 * wheel wiring with the 91FB12 foldback, the percussion's wheel (the 2 2/3') and fall (1 s) and the key click's burst.
 * So this file is GPL-2.0-or-later too.
 *
 * Each drawbar is its wheel's sine (a phasor turned a sample at a time, as grand's modes). The wheels never stop
 * on an organ, so a note starts each at a phase of its own. Vibrato and the rotary speaker are left to the track's
 * effects (univibe, chorus, tremolo): they are one for all the notes, and a plugin plays one voice.
 *
 * Engine page: the 16', 5 1/3', 8' and 4' drawbars; the Upper page the 2 2/3', 2', 1 3/5' and 1 1/3'; the Top page
 * the 1' and the key click's level. Each drawbar in its nine steps (0..8). The percussion is the SEL list's switch:
 * the 2 2/3' wheel struck and falling away on the first key of a chord or a phrase (single-triggered, as the organ's:
 * loomplug.h scratch[0] 2), the drawbars' sound left as it is */
#include "loomplug.h"

#define TW_BUSES 9
#define TW_GAIN 0.16f
#define TW_PERC_LEVEL 1.0f                 /* the percussion's strike, as a drawbar full out */
#define TW_PERC_BUS 4                      /* its wheel: the 2 2/3' */
#define TW_CLICK 0.7f                      /* the click's level at full (its knob's) */

/* the gears, C to B: a wheel's teeth go round (gear a / gear b) x 20 times a second (the motor's 1200 rpm, 60 Hz) */
static const uint8_t TW_GEAR[12][2] = {{85, 104}, {71, 82}, {67, 73}, {35, 36}, {69, 67}, {12, 11},
                                       {37, 32}, {49, 40}, {48, 37}, {11, 8}, {67, 46}, {54, 35}};
/* the busses, 16' 5 1/3' 8' 4' 2 2/3' 2' 1 3/5' 1 1/3' 1': their offsets from the 8' wheel, in wheels (semitones) */
static const int8_t TW_BUS[TW_BUSES] = {-12, 7, 0, 12, 19, 24, 28, 31, 36};

/* wheel w (1..91) in Hz: 2, 4 .. 128 teeth an octave; the top seven have 192 on the gears a fourth up */
static float tw_wheel(int w)
{
    const int o = (w - 1) / 12, c = (w - 1) % 12;
    if (w > 84) {
        const uint8_t *g = TW_GEAR[(c + 5) % 12];
        return 20.0f * 192.0f * (float)g[0] / (float)g[1];
    }
    return 20.0f * (float)(2 << o) * (float)TW_GEAR[c][0] / (float)TW_GEAR[c][1];
}

typedef struct {
    float re[TW_BUSES], im[TW_BUSES], c[TW_BUSES], s[TW_BUSES];
    float key;                             /* the pitch the turns were made for (0: a voice just begun) */
    float perc, pk;                        /* the percussion's level and its fall a sample */
    float click, lp;                       /* the click's level, its noise's low-pass */
} tw_t;
_Static_assert(sizeof(tw_t) <= LP_STATE_BYTES, "its state in a voice's");

LP_INLINE float tw_bar(int step) { return (float)(step > 8 ? 8 : step) * 0.125f; }   /* a drawbar's nine steps */
#define TW_STEPS "\0" "0\0" "1\0" "2\0" "3\0" "4\0" "5\0" "6\0" "7\0" "8\0"   /* (its names: separate strings, so no
                                                                                 * "\0" and digit make an octal) */

/* the busses' wheels for the note, turned for its pitch now (bend and glide in v->freq) */
static void tw_tune(const lp_voice_t *v, tw_t *t)
{
    int n = v->note, shift = 0;
    float ratio;
    while (n < 36) {                       /* (the manual's 61 keys, C2 .. C7: the rest an octave away) */
        n += 12;
        shift--;
    }
    while (n > 96) {
        n -= 12;
        shift++;
    }
    ratio = v->freq / (440.0f * fm_exp2f((float)(v->note - 69) * (1.0f / 12.0f))) * fm_exp2f((float)shift);
    for (int b = 0; b < TW_BUSES; b++) {
        int w = n - 23 + TW_BUS[b];
        float f;
        while (w < 13)                     /* the foldback (91FB12) */
            w += 12;
        while (w > 91)
            w -= 12;
        f = tw_wheel(w) * ratio * (1.0f / LP_SR);
        if (f >= 0.45f) {
            t->c[b] = 1.0f;
            t->s[b] = 0.0f;
            continue;
        }
        t->c[b] = fm_sin_turns(f + 0.25f);
        t->s[b] = fm_sin_turns(f);
    }
    t->key = v->freq;
}

static int tw_run(const lp_voice_t *v, float *l, float *r, int n)
{
    tw_t *t = (tw_t *)(void *)v->state;
    float lev[TW_BUSES], out[LP_SUB];
    const int perc = v->opt[0] > 0.5f, ph = TW_PERC_BUS;
    (void)r;
    if (t->key == 0.0f)                    /* a fresh voice: the wheels, at phases of their own */
        for (int b = 0; b < TW_BUSES; b++) {
            const float p = (float)(lp_rand(v->rng) >> 8) * (1.0f / 16777216.0f);
            t->re[b] = fm_sin_turns(p + 0.25f);
            t->im[b] = fm_sin_turns(p);
        }
    if (t->key != v->freq)
        tw_tune(v, t);
    if (v->scratch[0] > 0.5f) {            /* a key down: the click; the first of a chord: the percussion */
        t->perc = perc && v->scratch[0] > 1.5f ? TW_PERC_LEVEL : 0.0f;
        v->scratch[0] = 0.0f;
        t->pk = fm_expf(-6.9078f / LP_SR);  /* (-60 dB in 1 s) */
        t->click = TW_CLICK * v->yknob[1] * (1.0f / 127.0f);
    }
    for (int b = 0; b < 4; b++)
        lev[b] = tw_bar(lp_index(v->knob[b]));
    for (int b = 0; b < 4; b++)
        lev[4 + b] = tw_bar((int)(v->xknob[b] + 0.5f));
    lev[8] = tw_bar((int)(v->yknob[0] + 0.5f));
    for (int i = 0; i < n; i++)
        out[i] = 0.0f;
    for (int b = 0; b < TW_BUSES; b++) {
        float re = t->re[b], im = t->im[b], g;
        const float c = t->c[b], s = t->s[b], a = lev[b] + (b == ph ? t->perc : 0.0f);
        float pc = t->perc;
        for (int i = 0; i < n; i++) {
            const float x = re * c - im * s;
            im = re * s + im * c;
            re = x;
            if (b == ph) {
                out[i] += im * (lev[b] + pc);
                pc *= t->pk;
            } else {
                out[i] += im * a;
            }
        }
        g = 1.5f - 0.5f * (re * re + im * im);   /* (kept on the circle) */
        t->re[b] = re * g;
        t->im[b] = im * g;
    }
    for (int i = 0; i < n; i++)
        t->perc *= t->pk;
    t->perc = fm_flush(t->perc);
    if (t->click > 1e-4f) {                /* the contacts: a short burst of noise, darker than white */
        for (int i = 0; i < n; i++) {
            const float w = (float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f);
            t->lp += 0.35f * (w - t->lp);
            out[i] += t->click * (w - t->lp);
            t->click *= 0.93f;
        }
    }
    for (int i = 0; i < n; i++)
        l[i] = out[i] * TW_GAIN;
    return 1;
}

/* the nine drawbars, evenly across, each pulled down as far as its step; those the page's knobs turn lit (the engine
 * page's four, Upper's four, Top's 1'), the others dim. The fifths and the third (the organ's black drawbars) hollow,
 * the subs and the octaves solid. The percussion, when on, a dot at the right, bright while the track sounds */
LP_INLINE void tw_frame(const lp_gfx_t *g, int x, int y, int w, int h, int c)
{
    g->rect(x, y, w, 2, 0, c);
    g->rect(x, y + h - 2, w, 2, 0, c);
    g->rect(x, y, 2, h, 0, c);
    g->rect(x + w - 2, y, 2, h, 0, c);
}
static void tw_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    static const uint8_t BLACK[TW_BUSES] = {0, 1, 0, 0, 1, 0, 1, 1, 0};
    const int top = 4, h = p->height - 12, w = 16, gap = 24, x0 = (240 - 8 * gap - w) / 2 - 8;
    for (int b = 0; b < TW_BUSES; b++) {
        const int k = b < 4 ? p->knob[b] : b < 8 ? p->xknob[b - 4] : p->yknob[0];
        const int step = k > 8 ? 8 : k, len = 6 + (h - 6) * step / 8, x = x0 + b * gap;
        const int lit = b < 4 ? p->page == 0 : b < 8 ? p->page == 1 : p->page == 2;
        if (BLACK[b] && len > 6)
            tw_frame(g, x, top, w, len, lit ? LP_NOW : LP_DIM);
        else
            g->rect(x, top, w, len, 2, lit ? LP_NOW : LP_DIM);
        g->rect(x + 2, top + len, w - 4, 3, 1, lit ? LP_NOW : LP_DIM);   /* its handle */
    }
    if (p->opt[0])
        g->dot(228.0f, (float)(top + h / 2), 3.0f + 2.0f * p->level, p->level > 0.05f ? LP_NOW : LP_DIM);   /* (clear
                                           * of the track's name, top right) */
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 16,
    .name = "tonewheel",
    .about = "tonewheel organ with 9 drawbars, like B3",
    .page = "Upper",
    .knob = {{"16'" TW_STEPS, 8, LP_NAMES}, {"5 1/3'" TW_STEPS, 8, LP_NAMES}, {"8'" TW_STEPS, 8, LP_NAMES},
             {"4'" TW_STEPS, 0, LP_NAMES}},
    .xknob = {{"2 2/3'" TW_STEPS, 0, LP_NAMES}, {"2'" TW_STEPS, 0, LP_NAMES}, {"1 3/5'" TW_STEPS, 0, LP_NAMES},
              {"1 1/3'" TW_STEPS, 0, LP_NAMES}},
    .stereo = 0,
    .cost = 5,
    .run = tw_run,
    .picture = tw_picture,
    .page3 = "Top",
    .yknob = {{"1'" TW_STEPS, 0, LP_NAMES}, {"click", 64, LP_PERCENT}},
    .opt = {{"percussion", 0, LP_SWITCH}},
};
