/* SPDX-License-Identifier: MPL-2.0 */
/* filter, a resonant filter, as a LOOM-8 effect plugin (PLUGINS.md): tools/plugin_pack.py plugins/filter. A
 * state-variable filter (Zavalishin's topology-preserving form: it stays in tune and stable as it is swept) whose
 * output turns from its low-pass through its band-pass to its high-pass. The resonance goes nearly to self-oscillation;
 * a soft limit on the way out bends only what passes full scale. Sweep it with the track's LFO or a mod envelope for a
 * filter sweep, or lock it to a step.
 * Knobs: cutoff (20 Hz .. 18 kHz), resonance, mode (low-pass .. band-pass .. high-pass) */
#include "loomplug.h"

typedef struct {
    float ic[2][2];                        /* each side's two integrators */
    float g;                               /* the cutoff's, gliding (no steps as it is swept) */
} filt_t;

static int filt_run(const lp_fx_t *f, float *l, float *r, int n)
{
    filt_t *s = (filt_t *)f->mem;
    const float fc = fm_minf(20.0f * fm_exp2f(9.8f * f->knob[0]), 0.45f * LP_SR);
    const float want = fm_tanf(3.14159265f * fc / LP_SR), k = 2.0f - 1.94f * f->knob[1], m = f->knob[2];
    /* what of each output: low, band, high (band scaled by k: as loud as the others at its peak) */
    const float wl = m < 0.5f ? 1.0f - 2.0f * m : 0.0f, wb = (m < 0.5f ? 2.0f * m : 2.0f - 2.0f * m) * k;
    const float wh = m < 0.5f ? 0.0f : 2.0f * m - 1.0f;
    float *ch[2] = {l, r}, g0 = s->g > 0.0f ? s->g : want;
    const float dg = (want - g0) / (float)n;
    for (int c = 0; c < 2; c++) {
        float *x = ch[c], ic1 = s->ic[c][0], ic2 = s->ic[c][1], g = g0;
        for (int i = 0; i < n; i++) {
            const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
            const float v3 = x[i] - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
            const float y = wl * v2 + wb * v1 + wh * (x[i] - k * v1 - v2);
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            {                              /* (only what goes past full scale is bent, smoothly, to 1.5 at most) */
                const float ay = fm_fabsf(y), o = ay < 1.0f ? ay : 1.0f + 0.5f * fm_tanhf((ay - 1.0f) * 2.0f);
                x[i] = y < 0.0f ? -o : o;
            }
            g += dg;
        }
        s->ic[c][0] = fm_flush(ic1);
        s->ic[c][1] = fm_flush(ic2);
    }
    s->g = want;
    return 0;
}

const lp_fx_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .kind = LP_FX,
    .name = "filter",
    .knob = {{"cutoff", 90, LP_PERCENT}, {"resonance", 40, LP_PERCENT}, {"mode", 0, LP_PLAIN}},
    .group = LP_COLOR,
    .mix = 127,
    .tail = 0,
    .mem = sizeof(filt_t),
    .run = filt_run,
    .about = "a resonant low/band/high-pass",
};
