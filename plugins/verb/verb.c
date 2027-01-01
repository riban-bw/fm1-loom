/* SPDX-License-Identifier: MPL-2.0 */
/* verb: a simple reverb, as an effect plugin (PLUGINS.md, Effect plugins). The classic shape of Schroeder and Moorer:
 * four feedback combs in parallel, each with a low-pass in its loop (the damping), then two allpasses in series a
 * side; the right side reads the combs with alternate signs and has allpasses of its own lengths, so the two sides
 * differ and the tail is wide. Its lines are floats, in the slot's memory (about 33 KB), so the tail fades smoothly
 * to nothing. size: how long it rings (about 0.5 to 10 s); damp: how soon the highs die away; width: mono to wide */
#include "loomplug.h"

#define NC 4                                     /* the combs */
#define NA 4                                     /* the allpasses: two a side */
/* the lines' lengths, samples at 44.1 kHz: the combs 32 to 47 ms, primes apart so their echoes do not meet; the
 * allpasses short (3 to 13 ms), the right's a little longer than the left's */
static const uint16_t COMB[NC] = {1433, 1601, 1867, 2053};
static const uint16_t ALLP[NA] = {541, 149, 563, 173};   /* (left: 0, 1; right: 2, 3) */
#define LINES (1433 + 1601 + 1867 + 2053 + 541 + 149 + 563 + 173)

typedef struct {
    uint16_t at[NC + NA];                        /* each line's place */
    float lp[NC];                                /* the combs' damping */
    uint32_t quiet;                              /* samples since it last heard or made a sound */
    float line[LINES];                           /* the combs', then the allpasses' */
} verb_t;

static int run(const lp_fx_t *f, float *l, float *r, int n)
{
    verb_t *s = (verb_t *)f->mem;
    const float fb = 0.70f + 0.28f * f->knob[0];             /* size: the combs' feedback */
    const float damp = 0.05f + 0.55f * f->knob[1], keep = 1.0f - damp;
    const float w = f->knob[2], same = 0.5f + 0.5f * w, other = 0.5f - 0.5f * w;
    float *ln[NC + NA];
    float *p = s->line;
    for (int k = 0; k < NC; k++)
        ln[k] = p, p += COMB[k];
    for (int k = 0; k < NA; k++)
        ln[NC + k] = p, p += ALLP[k];
    for (int i = 0; i < n; i++) {
        const float x = 0.06f * (l[i] + r[i]);   /* (mono in, scaled: the combs ring up to 1 / (1 - fb) of it) */
        float a = 0.0f, b = 0.0f;
        for (int k = 0; k < NC; k++) {
            const unsigned at = s->at[k];
            const float y = ln[k][at];
            s->lp[k] = fm_flush(y * keep + s->lp[k] * damp);
            ln[k][at] = fm_flush(x + s->lp[k] * fb);
            s->at[k] = (uint16_t)(at + 1u < COMB[k] ? at + 1u : 0u);
            a += y;
            b += k & 1 ? -y : y;                 /* (the right: alternate signs) */
        }
        for (int k = 0; k < NA; k++) {           /* (two on the left, then two on the right) */
            const unsigned at = s->at[NC + k];
            float *v = k < 2 ? &a : &b;
            const float d = ln[NC + k][at], y = d - 0.5f * *v;
            ln[NC + k][at] = fm_flush(*v + 0.5f * y);
            s->at[NC + k] = (uint16_t)(at + 1u < ALLP[k] ? at + 1u : 0u);
            *v = y;
        }
        l[i] = 1.6f * (same * a + other * b);
        r[i] = 1.6f * (same * b + other * a);
        s->quiet = fm_fabsf(x) + fm_fabsf(a) + fm_fabsf(b) > 1e-6f ? 0u : s->quiet + 1u;
    }
    return s->quiet < 4410u;                     /* (rings while anything came in or out in the last 0.1 s) */
}

const lp_fx_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .kind = LP_FX,
    .name = "verb",
    .knob = {{"size", 80, LP_PERCENT}, {"damp", 50, LP_PERCENT}, {"width", 110, LP_PERCENT}},
    .group = LP_SPACE,
    .mix = 40,
    .tail = 1,
    .mem = sizeof(verb_t),
    .run = run,
    .about = "a simple, light reverb",
};
