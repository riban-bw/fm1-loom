/* SPDX-License-Identifier: MPL-2.0 */
/* trio, three oscillators and a mixer in the style of the Minimoog Model D, as a LOOM-8 plugin (PLUGINS.md):
 * tools/plugin_pack.py plugins/trio. The Model D's sound starts in its oscillator bank and its mixer: three
 * oscillators of one wave (triangle, the triangle-saw it calls sharktooth, saw, square, wide and narrow pulse), the
 * second a little sharp, the third at an interval, each drifting slowly as analog ones do, and noise; all driven into
 * the mixer's soft overload, as players drove it (the Model D's output patched back into its external input). The
 * filter and its contour are the track's: the presets choose the ladder filter, a four-pole transistor ladder like
 * the Model D's, and set its envelope.
 * Engine page: wave, detune (osc 2 up, osc 3 down, by up to 25 cents), interval (osc 3's, -24 .. +24 semitones:
 * 64 none), drive; the Mixer page: osc 1, osc 2, osc 3 and noise's levels */
#include "loomplug.h"

typedef struct {
    float ph[3];                           /* the oscillators' phases, 0..1 */
    float drift[3];                        /* their slow wander, about +-1 */
    float nz;                              /* the noise, a little darker than white */
} trio_t;
_Static_assert(sizeof(trio_t) <= LP_STATE_BYTES, "its state in a voice's");

LP_INLINE float trio_blep(float p, float dt)   /* a step's corner rounded off (PolyBLEP) */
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
LP_INLINE float trio_frac(float p) { return p - (float)(int)p; }
/* wave w (0 triangle, 1 sharktooth, 2 saw, 3 square, 4 wide pulse, 5 narrow pulse) at phase p, a step dt a sample */
LP_INLINE float trio_wave(int w, float p, float dt)
{
    const float tri = 1.0f - 4.0f * fm_fabsf(p - 0.5f), saw = 2.0f * p - 1.0f - trio_blep(p, dt);
    float pw;
    if (w == 0)
        return tri;
    if (w == 1)
        return 0.5f * (tri + saw);
    if (w == 2)
        return saw;
    pw = w == 3 ? 0.5f : w == 4 ? 0.3f : 0.12f;
    return (p < pw ? 1.0f : -1.0f) + trio_blep(p, dt) - trio_blep(trio_frac(p + 1.0f - pw), dt);
}
LP_INLINE int trio_semis(float k)          /* the interval knob (0..1) to semitones: 64 none */
{
    const float b = (k * 127.0f - 64.0f) * (24.0f / 63.0f);
    return (int)(b < 0.0f ? b - 0.5f : b + 0.5f);
}

static int trio_run(const lp_voice_t *v, float *l, float *r, int n)
{
    trio_t *s = (trio_t *)(void *)v->state;
    const int w = (int)(v->knob[0] * 5.99f);
    const float det = v->knob[1] * (0.25f / 12.0f), f0 = fm_clampf(v->freq, 8.0f, 12000.0f) / LP_SR;
    const float lev[3] = {v->xknob[0] * (1.0f / 127.0f), v->xknob[1] * (1.0f / 127.0f), v->xknob[2] * (1.0f / 127.0f)};
    const float noise = v->xknob[3] * (0.7f / 127.0f), g = 0.4f + 3.6f * v->knob[3] * v->knob[3];
    float dt[3];
    (void)r;
    if (v->scratch[0] > 0.5f) {            /* a key down: the oscillators run on (they never stop on the Model D) */
        v->scratch[0] = 0.0f;
        if (s->ph[0] == 0.0f)              /* (a fresh voice: each at a phase of its own) */
            for (int k = 0; k < 3; k++)
                s->ph[k] = (float)(lp_rand(v->rng) >> 8) * (1.0f / 16777216.0f);
    }
    for (int k = 0; k < 3; k++) {          /* the drift: a slow random walk, pulled back to the middle */
        s->drift[k] += 0.02f * ((float)(lp_rand(v->rng) >> 8) * (1.0f / 8388608.0f) - 1.0f) - 0.002f * s->drift[k];
        s->drift[k] = fm_clampf(s->drift[k], -1.5f, 1.5f);
    }
    dt[0] = f0 * fm_exp2f(s->drift[0] * (0.03f / 12.0f));
    dt[1] = f0 * fm_exp2f(det + s->drift[1] * (0.03f / 12.0f));
    dt[2] = f0 * fm_exp2f(((float)trio_semis(v->knob[2]) - 0.6f * det * 12.0f + s->drift[2] * 0.03f) * (1.0f / 12.0f));
    for (int k = 0; k < 3; k++)
        dt[k] = fm_minf(dt[k], 0.45f);
    for (int i = 0; i < n; i++) {
        float sum = 0.0f;
        for (int k = 0; k < 3; k++) {
            float p = s->ph[k] + dt[k];
            if (p >= 1.0f)
                p -= 1.0f;
            s->ph[k] = p;
            if (lev[k] > 0.0f)
                sum += lev[k] * trio_wave(w, p, dt[k]);
        }
        if (noise > 0.0f) {
            const float wn = (float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f);
            s->nz += 0.5f * (wn - s->nz);
            sum += noise * s->nz;
        }
        /* the mixer's overload: clean when it is low, rounder and louder as it is driven */
        l[i] = 0.42f * fm_tanhf(g * 0.4f * sum) / (0.4f * g);
    }
    return 1;
}

/* the three oscillators as three lanes, each two cycles of its wave at its pitch and as tall as its level, the noise
 * a fourth of dots; the engine page lights the waves (their shape and pitch), the Mixer page the levels at the left */
static void trio_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const int w = (int)((float)p->knob[0] * (5.99f / 127.0f)), lane = (p->height - 8) / 4;
    const float cyc[3] = {2.0f, 2.0f * fm_exp2f((float)p->knob[1] * (0.25f / 12.0f / 127.0f)),
                          2.0f * fm_exp2f((float)trio_semis((float)p->knob[2] * (1.0f / 127.0f)) * (1.0f / 12.0f))};
    const uint8_t lv[4] = {p->xknob[0], p->xknob[1], p->xknob[2], p->xknob[3]};
    const int wc = p->page == 0 ? LP_NOW : LP_DIM, mc = p->page == 1 ? LP_NOW : LP_DIM;
    for (int k = 0; k < 4; k++) {
        const int y0 = 4 + k * lane, bh = (lane - 6) * lv[k] / 127;
        g->rect(10, y0 + lane - 4 - bh, 10, bh > 2 ? bh : 2, 1, mc);   /* its level */
        if (k == 3) {                      /* the noise: dots, as many as its level */
            uint32_t z = 12345u;
            for (int j = 0; j < 4 + lv[3] / 4; j++) {
                z = z * 1664525u + 1013904223u;
                g->dot(34.0f + (float)(z >> 24) * (190.0f / 256.0f), (float)y0 + 4.0f + (float)(z >> 8 & 255u) *
                       ((float)(lane - 10) / 256.0f), 1.2f, wc);
            }
            continue;
        }
        {
            const float amp = 0.5f * (float)(lane - 8) * (0.25f + 0.75f * (float)lv[k] / 127.0f), mid = (float)y0 +
                              0.5f * (float)(lane - 2);
            for (int j = 0; j <= 64; j++) {
                const float u = (float)j / 64.0f, ph = trio_frac(u * fm_minf(cyc[k], 8.0f) + 0.001f);
                g->curve(34.0f + 190.0f * u, mid - amp * 0.9f * trio_wave(w, ph, 0.0f), wc, j == 0);
            }
        }
    }
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 0,
    .name = "trio",
    .page = "Mixer",
    .knob = {{"wave", 50, LP_PLAIN}, {"detune", 30, LP_PERCENT}, {"interval", 64, LP_BIPOLAR}, {"drive", 40, LP_PERCENT}},
    .xknob = {{"osc 1", 127, LP_PERCENT}, {"osc 2", 110, LP_PERCENT}, {"osc 3", 0, LP_PERCENT}, {"noise", 0, LP_PERCENT}},
    .stereo = 0,
    .glide = 0xA,
    .cost = 6,
    .run = trio_run,
    .picture = trio_picture,
};
