/* SPDX-License-Identifier: MPL-2.0 */
/* comp, a compressor, as a LOOM-8 effect plugin (PLUGINS.md): tools/plugin_pack.py plugins/comp. Feed-forward, the
 * two sides linked (one gain for both, so the picture stays where it is), a peak detector with its own attack and
 * release, a soft knee 6 dB wide, and make-up gain that brings back half of what a full-scale sound loses, so turning
 * it up sounds denser rather than quieter.
 * Knobs: threshold (0 dB .. -40 dB), ratio (1:1 .. 20:1), speed (slow: 30 ms attack, 640 ms release; fast: 0.3 ms,
 * 40 ms) */
#include "loomplug.h"

typedef struct {
    float env;                             /* the detector's level, linear */
} comp_t;

static int comp_run(const lp_fx_t *f, float *l, float *r, int n)
{
    comp_t *s = (comp_t *)f->mem;
    const float thr = -40.0f * f->knob[0], ratio = 1.0f + 19.0f * f->knob[1] * f->knob[1], slope = 1.0f / ratio - 1.0f;
    const float att = 0.3f + 30.0f * (1.0f - f->knob[2]), rel = 40.0f + 600.0f * (1.0f - f->knob[2]);   /* ms */
    const float ka = 1.0f - fm_expf(-1000.0f / (att * LP_SR)), kr = 1.0f - fm_expf(-1000.0f / (rel * LP_SR));
    const float makeup = -0.5f * thr * (1.0f - 1.0f / ratio), knee = 6.0f;
    float env = s->env;
    for (int i = 0; i < n; i++) {
        const float pk = fm_maxf(fm_fabsf(l[i]), fm_fabsf(r[i]));
        float db, over, gr;
        env += (pk > env ? ka : kr) * (pk - env);
        db = 6.0206f * fm_log2f(env + 1e-9f);
        over = db - thr;
        if (2.0f * over < -knee)
            gr = 0.0f;
        else if (2.0f * over > knee)
            gr = slope * over;
        else                               /* (the knee: the slope eased in) */
            gr = slope * (over + 0.5f * knee) * (over + 0.5f * knee) / (2.0f * knee);
        {
            const float g = fm_exp2f((gr + makeup) * (1.0f / 6.0206f));
            l[i] *= g;
            r[i] *= g;
        }
    }
    s->env = fm_flush(env);
    return 0;
}

const lp_fx_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .kind = LP_FX,
    .name = "comp",
    .knob = {{"threshold", 50, LP_PERCENT}, {"ratio", 64, LP_PLAIN}, {"speed", 64, LP_PERCENT}},
    .group = LP_COLOR,
    .mix = 127,
    .tail = 0,
    .mem = sizeof(comp_t),
    .run = comp_run,
    .about = "a compressor: denser, more even",
};
