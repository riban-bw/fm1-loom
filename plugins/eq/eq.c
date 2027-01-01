/* SPDX-License-Identifier: MPL-2.0 */
/* eq, a three-band equaliser, as a LOOM-8 effect plugin (PLUGINS.md): tools/plugin_pack.py plugins/eq. A low shelf at
 * 100 Hz, a bell at 1 kHz (an octave and a half wide) and a high shelf at 8 kHz, each +-12 dB (the centre: flat),
 * as RBJ's cookbook biquads in the transposed direct form; their coefficients worked out again only when a knob moves.
 * Knobs: low, mid, high */
#include "loomplug.h"

typedef struct {
    float b0, b1, b2, a1, a2;
} eq_bq_t;
typedef struct {
    float k[3];                            /* the knobs the coefficients are for (-1: none yet) */
    eq_bq_t bq[3];
    float z[3][2][2];                      /* each band's state, each side's */
} eq_t;

/* band j (0 low shelf, 1 bell, 2 high shelf) at gain db */
static void eq_design(eq_bq_t *q, int j, float db)
{
    static const float HZ[3] = {100.0f, 1000.0f, 8000.0f};
    const float w = HZ[j] / LP_SR, cs = fm_sin_turns(w + 0.25f), sn = fm_sin_turns(w);
    const float A = fm_exp2f(db * (3.3219f / 40.0f)), sa = fm_exp2f(db * (3.3219f / 80.0f));
    float b0, b1, b2, a0, a1, a2;
    if (j == 1) {
        const float al = sn * 0.53f;       /* (sin w / 2Q, Q 0.94) */
        b0 = 1.0f + al * A;
        b1 = -2.0f * cs;
        b2 = 1.0f - al * A;
        a0 = 1.0f + al / A;
        a1 = -2.0f * cs;
        a2 = 1.0f - al / A;
    } else {
        const float al2 = 2.0f * sa * sn * 0.7071f, s = j == 0 ? 1.0f : -1.0f;   /* (2 sqrt(A) alpha, S 1) */
        b0 = A * ((A + 1.0f) - s * (A - 1.0f) * cs + al2);
        b1 = s * 2.0f * A * ((A - 1.0f) - s * (A + 1.0f) * cs);
        b2 = A * ((A + 1.0f) - s * (A - 1.0f) * cs - al2);
        a0 = (A + 1.0f) + s * (A - 1.0f) * cs + al2;
        a1 = -s * 2.0f * ((A - 1.0f) + s * (A + 1.0f) * cs);
        a2 = (A + 1.0f) + s * (A - 1.0f) * cs - al2;
    }
    q->b0 = b0 / a0;
    q->b1 = b1 / a0;
    q->b2 = b2 / a0;
    q->a1 = a1 / a0;
    q->a2 = a2 / a0;
}

static int eq_run(const lp_fx_t *f, float *l, float *r, int n)
{
    eq_t *s = (eq_t *)f->mem;
    float *ch[2] = {l, r};
    for (int j = 0; j < 3; j++)
        if (f->knob[j] != s->k[j] || (s->bq[j].b0 == 0.0f)) {
            s->k[j] = f->knob[j];
            eq_design(&s->bq[j], j, 24.0f * (f->knob[j] - 0.5f));
        }
    for (int j = 0; j < 3; j++) {
        const eq_bq_t q = s->bq[j];
        if (f->knob[j] > 0.496f && f->knob[j] < 0.504f)
            continue;                      /* (flat: passed as it is) */
        for (int k = 0; k < 2; k++) {
            float *x = ch[k], z1 = s->z[j][k][0], z2 = s->z[j][k][1];
            for (int i = 0; i < n; i++) {
                const float in = x[i], y = q.b0 * in + z1;
                z1 = q.b1 * in - q.a1 * y + z2;
                z2 = q.b2 * in - q.a2 * y;
                x[i] = y;
            }
            s->z[j][k][0] = fm_flush(z1);
            s->z[j][k][1] = fm_flush(z2);
        }
    }
    return 0;
}

const lp_fx_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .kind = LP_FX,
    .name = "eq",
    .knob = {{"low", 64, LP_BIPOLAR}, {"mid", 64, LP_BIPOLAR}, {"high", 64, LP_BIPOLAR}},
    .group = LP_COLOR,
    .mix = 127,
    .tail = 0,
    .mem = sizeof(eq_t),
    .run = eq_run,
    .about = "three bands: low, mid and high",
};
