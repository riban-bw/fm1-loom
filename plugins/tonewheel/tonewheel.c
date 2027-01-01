/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tonewheel, a tonewheel organ with nine drawbars, as a LOOM-8 plugin (PLUGINS.md): tools/plugin_pack.py
 * plugins/tonewheel. After setBfree (Fredrik Kilander, Robin Gareus, Will Panther, Ken Restivo; GPL-2.0-or-later,
 * https://github.com/pantherb/setBfree): its 91 tonewheels and their 60 Hz gears, the busses' footages, the key to
 * wheel wiring with the 91FB12 foldback, the percussion (the 4' or 2 2/3' wheel, 1 s or 4 s, the 1' drawbar taken and
 * the others a little quieter while it is on) and the key click's burst. So this file is GPL-2.0-or-later too.
 *
 * Each drawbar is its wheel's sine (a phasor turned a sample at a time, as grand's modes). The wheels never stop
 * on an organ, so a note starts each at a phase of its own. Vibrato and the rotary speaker are left to the track's
 * effects (univibe, chorus, tremolo): they are one for all the notes, and a plugin plays one voice.
 *
 * Engine page: the 16', 5 1/3', 8' and 4' drawbars; the Upper page the 2 2/3', 2', 1 3/5' and 1 1/3'; the Top page
 * the 1' and the key click's level. Each drawbar in its nine steps (0..8). The percussion is the SEL list's, the
 * organ's four tabs: on, soft (and the drawbars as loud as without it), slow (4 s, not 1 s), third (the 2 2/3'
 * wheel, not the 4') */
#include "loomplug.h"

#define TW_BUSES 9
#define TW_GAIN 0.16f
#define TW_PERC_LEVEL 1.0f
#define TW_PERC_DRAW 0.60512f              /* the drawbars' level while the percussion is on (setBfree's normal) */
#define TW_PERC_SOFT 0.5012f               /* (setBfree's soft percussion, -6 dB) */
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

LP_INLINE float tw_bar(float k) { return (float)(int)(k * 8.0f + 0.5f) * 0.125f; }   /* a drawbar's nine steps */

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
    const int perc = v->opt[0] > 0.5f, soft = v->opt[1] > 0.5f, ph = v->opt[3] > 0.5f ? 4 : 3;   /* (its wheel: the
                                           * 2 2/3' or the 4') */
    (void)r;
    if (t->key == 0.0f)                    /* a fresh voice: the wheels, at phases of their own */
        for (int b = 0; b < TW_BUSES; b++) {
            const float p = (float)(lp_rand(v->rng) >> 8) * (1.0f / 16777216.0f);
            t->re[b] = fm_sin_turns(p + 0.25f);
            t->im[b] = fm_sin_turns(p);
        }
    if (t->key != v->freq)
        tw_tune(v, t);
    if (v->scratch[0] > 0.5f) {            /* a key down: the percussion struck again, the click */
        v->scratch[0] = 0.0f;
        t->perc = perc ? (soft ? TW_PERC_SOFT : TW_PERC_LEVEL) : 0.0f;
        t->pk = fm_expf(-6.9078f / ((v->opt[2] > 0.5f ? 4.0f : 1.0f) * LP_SR));   /* (-60 dB in 1 s or 4 s) */
        t->click = TW_CLICK * v->yknob[1] * (1.0f / 127.0f);
    }
    for (int b = 0; b < 4; b++)
        lev[b] = tw_bar(v->knob[b]);
    for (int b = 0; b < 4; b++)
        lev[4 + b] = tw_bar(v->xknob[b] * (1.0f / 127.0f));
    lev[8] = tw_bar(v->yknob[0] * (1.0f / 127.0f));
    if (perc) {                            /* the percussion takes the 1' drawbar's contact; at its normal level the
                                            * drawbars are quieter */
        lev[8] = 0.0f;
        for (int b = 0; !soft && b < TW_BUSES; b++)
            lev[b] *= TW_PERC_DRAW;
    }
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

/* the drawbars: brown ones for the subs, white for the octaves, black for the fifths and the third */
static void tw_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    static const uint8_t KIND[TW_BUSES] = {1, 1, 0, 0, 2, 0, 2, 2, 0};
    const int h = p->height - 16, x0 = 30;
    for (int b = 0; b < TW_BUSES; b++) {
        const int k = b < 4 ? p->knob[b] : b < 8 ? p->xknob[b - 4] : p->yknob[0];
        const int step = (k * 8 + 63) / 127, len = 8 + (h - 24) * step / 8, x = x0 + b * 21;
        g->rect(x, 8, 14, len, 3, KIND[b] == 0 ? LP_NOW : LP_DIM);
        if (KIND[b] == 2)
            g->rect(x + 4, 10, 6, len - 4, 2, LP_NOW);
    }
    if (p->opt[0])                         /* the percussion lit */
        g->dot(226.0f, 14.0f, 4.0f + 3.0f * p->level, LP_NOW);
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 16,
    .name = "tonewheel",
    .page = "Upper",
    .knob = {{"16'", 127, LP_PLAIN}, {"5 1/3'", 127, LP_PLAIN}, {"8'", 127, LP_PLAIN}, {"4'", 0, LP_PLAIN}},
    .xknob = {{"2 2/3'", 0, LP_PLAIN}, {"2'", 0, LP_PLAIN}, {"1 3/5'", 0, LP_PLAIN}, {"1 1/3'", 0, LP_PLAIN}},
    .stereo = 0,
    .cost = 5,
    .run = tw_run,
    .picture = tw_picture,
    .page3 = "Top",
    .yknob = {{"1'", 0, LP_PLAIN}, {"click", 64, LP_PERCENT}},
    .opt = {{"perc", 0, LP_SWITCH}, {"perc soft", 0, LP_SWITCH}, {"perc slow", 0, LP_SWITCH}, {"perc 3rd", 0, LP_SWITCH}},
};
