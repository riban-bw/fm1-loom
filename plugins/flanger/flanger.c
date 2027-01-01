/* SPDX-License-Identifier: MPL-2.0 */
/* flanger, as a LOOM-8 effect plugin (PLUGINS.md): tools/plugin_pack.py plugins/flanger. A short delay (0.2 to 6 ms)
 * swept by a triangle, its output fed back into it, the left and right sweeps a quarter apart. Mixed with the dry
 * sound (a track's slot starts at half) the delay's notches comb through it: the jet. Feedback below the middle
 * feeds it back upside down (a hollower sound), above it the right way up (a ringing one).
 * Knobs: rate (0.05 .. 5 Hz), depth, feedback (-90 % .. +90 %) */
#include "loomplug.h"

#define FL_LEN 512                         /* each line: 11.6 ms */
typedef struct {
    uint32_t w, quiet;
    float ph;                              /* the sweep, 0..1 */
    float line[2][FL_LEN];
} fl_t;

static int fl_run(const lp_fx_t *f, float *l, float *r, int n)
{
    fl_t *s = (fl_t *)f->mem;
    const float hz = 0.05f * fm_exp2f(6.64f * f->knob[0]), inc = hz / LP_SR;
    const float lo = 0.0002f * LP_SR, span = 0.0058f * LP_SR * f->knob[1], fb = 1.8f * (f->knob[2] - 0.5f);
    float *ch[2] = {l, r}, loud = 0.0f;
    for (int i = 0; i < n; i++) {
        s->ph += inc;
        if (s->ph >= 1.0f)
            s->ph -= 1.0f;
        for (int k = 0; k < 2; k++) {
            float p = s->ph + 0.25f * (float)k, tri, d, y;
            int a;
            if (p >= 1.0f)
                p -= 1.0f;
            tri = p < 0.5f ? 2.0f * p : 2.0f - 2.0f * p;
            d = (float)s->w - lo - span * tri;
            a = (int)(d + (float)FL_LEN) % FL_LEN;
            {
                const float fr = d - fm_floorf(d), y0 = s->line[k][a], y1 = s->line[k][(a + 1) % FL_LEN];
                y = y0 + fr * (y1 - y0);
            }
            loud = fm_maxf(loud, fm_fabsf(ch[k][i]) + fm_fabsf(y));
            s->line[k][s->w] = fm_flush(ch[k][i] + fb * y);
            ch[k][i] = y;
        }
        s->w = (s->w + 1) % FL_LEN;
    }
    s->quiet = loud > 1e-4f ? 0u : s->quiet + (uint32_t)n;
    return s->quiet < (uint32_t)(LP_SR / 4);
}

const lp_fx_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .kind = LP_FX,
    .name = "flanger",
    .knob = {{"rate", 40, LP_PERCENT}, {"depth", 80, LP_PERCENT}, {"feedback", 90, LP_BIPOLAR}},
    .group = LP_MOVEMENT,
    .mix = 64,
    .tail = 1,
    .mem = sizeof(fl_t),
    .run = fl_run,
    .about = "a jet's sweeping comb",
};
