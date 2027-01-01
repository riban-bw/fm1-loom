/* SPDX-License-Identifier: MPL-2.0 */
/* a LOOM-8 engine plugin to start from: copy this folder, rename it and the file (PLUGINS.md).
 * Two detuned saws, mixed with a sine an octave down. */
#include "loomplug.h"

/* what a voice keeps between calls (at most LP_STATE_BYTES, all zero when it starts) */
typedef struct {
    float phase[3];                   /* two saws and the sine, 0..1 */
} state_t;
_Static_assert(sizeof(state_t) <= LP_STATE_BYTES, "the state fits a voice's");

LP_INLINE float wrap(float p) { return p >= 1.0f ? p - 1.0f : p; }
/* rounds off the step of a saw, which would otherwise alias (PolyBLEP) */
LP_INLINE float blep(float p, float dt)
{
    if (p < dt) {
        p /= dt;
        return p + p - p * p - 1.0f;
    }
    if (p > 1.0f - dt) {
        p = (p - 1.0f) / dt;
        return p * p + p + p + 1.0f;
    }
    return 0.0f;
}

/* n samples of one voice */
static int run(const lp_voice_t *v, float *l, float *r, int n)
{
    state_t *s = (state_t *)(void *)v->state;
    const float detune = v->knob[0] * 0.02f, sub = v->knob[1], width = v->knob[2];
    const float base = fm_clampf(v->freq, 16.0f, 12000.0f) / LP_SR;
    const float dt[3] = {base * (1.0f - detune), base * (1.0f + detune), base * 0.5f};
    for (int i = 0; i < n; i++) {
        float a, b, low;
        for (int k = 0; k < 3; k++)
            s->phase[k] = wrap(s->phase[k] + dt[k]);
        a = 2.0f * s->phase[0] - 1.0f - blep(s->phase[0], dt[0]);
        b = 2.0f * s->phase[1] - 1.0f - blep(s->phase[1], dt[1]);
        low = fm_sin_turns(s->phase[2]) * sub;
        l[i] = 0.4f * (a + (1.0f - width) * b + low);
        r[i] = 0.4f * (b + (1.0f - width) * a + low);
    }
    return 1;                         /* it sounds as long as its envelope lasts */
}

/* the engine's picture: a saw that moves as it plays */
static void picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const float mid = (float)p->height * 0.6f, high = 10.0f + 14.0f * p->level;
    for (int i = 0; i <= 90; i++) {
        float x = (float)i / 30.0f + (float)(p->frame % 30u) / 30.0f;
        x -= (float)(int)x;
        g->curve(30.0f + 2.0f * (float)i, mid - high * (2.0f * x - 1.0f), LP_NOW, i == 0);
    }
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 0,                      /* the engine number it would like (15..18), or 0: any (it is found by its id) */
    .name = "twin",                   /* what the FM-1 calls the engine; its id too (keep it, or give .id) */
    .knob = {{"detune", 30, LP_PLAIN}, {"sub", 40, LP_PERCENT}, {"width", 90, LP_PERCENT}},
    .stereo = 1,
    .glide = 0x7,
    .cost = 4,
    .run = run,
    .picture = picture,
};
