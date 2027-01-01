/* SPDX-License-Identifier: MPL-2.0 */
/* dist, a distortion from a warm overdrive to a fuzz, as a LOOM-8 effect plugin (PLUGINS.md): tools/plugin_pack.py
 * plugins/dist. The lows thinned first (a pedal's input, so the bass does not turn to mud), then a soft clipper a
 * little off centre (its even harmonics: a valve's warmth), run at twice the sample rate (each sample and the one
 * halfway to it, averaged) to keep the aliasing down, then a tone control of two poles and the level.
 * Knobs: drive (x1 .. x128), tone (dark .. bright), level */
#include "loomplug.h"

#define DIST_BIAS 0.25f                    /* (off centre: tanh(x + b) - tanh(b)) */
typedef struct {
    float last[2];                         /* the last input after the low cut: the halfway sample */
    float hp[2], dc[2], t1[2], t2[2];      /* the low cut, the DC the bias leaves, the tone's two poles */
} dist_t;

static int dist_run(const lp_fx_t *f, float *l, float *r, int n)
{
    dist_t *s = (dist_t *)f->mem;
    const float g = fm_exp2f(7.0f * f->knob[0]), tb = fm_tanhf(DIST_BIAS);
    const float fc = 600.0f * fm_exp2f(4.5f * f->knob[1]), at = 1.0f - fm_expf(-6.2832f * fc / LP_SR);
    const float lev = 1.2f * f->knob[2], ahp = 0.025f, adc = 0.0029f;   /* (the low cut 180 Hz, the DC's 20 Hz) */
    float *ch[2] = {l, r};
    for (int k = 0; k < 2; k++) {
        float *x = ch[k];
        for (int i = 0; i < n; i++) {
            float in, y;
            s->hp[k] += ahp * (x[i] - s->hp[k]);
            in = (x[i] - s->hp[k]) * g;
            y = 0.5f * (fm_tanhf(0.5f * (in + s->last[k]) + DIST_BIAS) + fm_tanhf(in + DIST_BIAS)) - tb;
            s->last[k] = in;
            s->dc[k] += adc * (y - s->dc[k]);
            y -= s->dc[k];
            s->t1[k] += at * (y - s->t1[k]);
            s->t2[k] += at * (s->t1[k] - s->t2[k]);
            x[i] = s->t2[k] * lev;
        }
        s->hp[k] = fm_flush(s->hp[k]);
        s->dc[k] = fm_flush(s->dc[k]);
        s->t1[k] = fm_flush(s->t1[k]);
        s->t2[k] = fm_flush(s->t2[k]);
    }
    return 0;
}

const lp_fx_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .kind = LP_FX,
    .name = "dist",
    .knob = {{"drive", 60, LP_PERCENT}, {"tone", 64, LP_PERCENT}, {"level", 80, LP_PERCENT}},
    .group = LP_DIRT,
    .mix = 127,
    .tail = 0,
    .mem = sizeof(dist_t),
    .run = dist_run,
    .about = "overdrive to fuzz, with tone",
};
