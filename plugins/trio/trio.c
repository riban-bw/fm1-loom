/* SPDX-License-Identifier: MPL-2.0 */
/* trio, three oscillators and a mixer in the style of the Minimoog Model D, as a LOOM-8 plugin (PLUGINS.md):
 * tools/plugin_pack.py plugins/trio. The Model D's sound starts in its oscillator bank and its mixer: three
 * oscillators of one wave (triangle, the triangle-saw it calls sharktooth, saw, square, wide and narrow pulse), the
 * second a little sharp, the third at an interval, each drifting slowly as analog ones do, and noise; all driven into
 * the mixer's soft overload, as players drove it (the Model D's output patched back into its external input). The
 * filter and its contour are the track's: the presets choose the ladder filter, a four-pole transistor ladder like
 * the Model D's, and set its envelope.
 * Engine page: each oscillator's wave (wave 1, 2, 3) and drive; the Mixer page: osc 1, osc 2, osc 3 and noise's
 * levels; the Tune page: detune (osc 2 up, osc 3 down, by up to 25 cents), pitch 2 and pitch 3 (osc 2's and osc 3's
 * interval, -24 .. +24 semitones: 64 none) and drift (how far they wander); options: sync (osc 2 restarts with
 * osc 1, the Model D's lead sound on later Moogs) and pink noise (the Model D's other noise) */
#include "loomplug.h"

typedef struct {
    float ph[3];                           /* the oscillators' phases, 0..1 */
    float drift[3];                        /* their slow wander, about +-1 */
    float nz;                              /* the noise, a little darker than white */
    float pk[3];                           /* pink noise's three filters (Paul Kellet's economy pink) */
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

static int trio_run(const lp_voice_t *v, float *l, float *r, int n)
{
    trio_t *s = (trio_t *)(void *)v->state;
    int w[3];
    const float det = v->yknob[0] * (0.25f / 12.0f / 127.0f), f0 = fm_clampf(v->freq, 8.0f, 12000.0f) / LP_SR;
    const float lev[3] = {v->xknob[0] * (1.0f / 127.0f), v->xknob[1] * (1.0f / 127.0f), v->xknob[2] * (1.0f / 127.0f)};
    const float noise = v->xknob[3] * (0.7f / 127.0f), g = 0.4f + 3.6f * v->knob[3] * v->knob[3];
    const float wander = v->yknob[3] * (0.03f / 40.0f);   /* (40, the default: 3 cents, as before) */
    const int sync = v->opt[0] > 0.5f, pink = v->opt[1] > 0.5f;
    float dt[3];
    for (int k = 0; k < 3; k++)
        w[k] = lp_index(v->knob[k]) > 5 ? 5 : lp_index(v->knob[k]);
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
    dt[0] = f0 * fm_exp2f(s->drift[0] * wander * (1.0f / 12.0f));
    dt[1] = f0 * fm_exp2f(((v->yknob[1] - 64.0f) + det * 12.0f + s->drift[1] * wander) * (1.0f / 12.0f));
    dt[2] = f0 * fm_exp2f(((v->yknob[2] - 64.0f) - 0.6f * det * 12.0f + s->drift[2] * wander) * (1.0f / 12.0f));
    for (int k = 0; k < 3; k++)
        dt[k] = fm_minf(dt[k], 0.45f);
    for (int i = 0; i < n; i++) {
        float sum = 0.0f;
        for (int k = 0; k < 3; k++) {
            float p = s->ph[k] + dt[k];
            if (p >= 1.0f) {
                p -= 1.0f;
                if (k == 0 && sync)        /* osc 2 starts again with osc 1, as far into its cycle as osc 1 is */
                    s->ph[1] = p * dt[1] / dt[0] - dt[1];
            }
            s->ph[k] = p;
            if (lev[k] > 0.0f)
                sum += lev[k] * trio_wave(w[k], p, dt[k]);
        }
        if (noise > 0.0f) {
            const float wn = (float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f);
            if (pink) {                    /* -3 dB an octave: three poles spread over the band */
                s->pk[0] = 0.99765f * s->pk[0] + wn * 0.0990460f;
                s->pk[1] = 0.96300f * s->pk[1] + wn * 0.2965164f;
                s->pk[2] = 0.57000f * s->pk[2] + wn * 1.0526913f;
                s->nz = 0.55f * (s->pk[0] + s->pk[1] + s->pk[2] + wn * 0.1848f);
            } else {
                s->nz += 0.5f * (wn - s->nz);
            }
            sum += noise * s->nz;
        }
        /* the mixer's overload: clean when it is low, rounder and louder as it is driven */
        l[i] = 0.42f * fm_tanhf(g * 0.4f * sum) / (0.4f * g);
    }
    return 1;
}

/* the three oscillators as three lanes, each two cycles of its own wave at its pitch and as tall as its level, the
 * noise a fourth of dots; the engine page and the Tune page light the waves (their shapes, their pitches), the Mixer
 * page the levels at the left */
static void trio_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const int lane = (p->height - 8) / 4;
    const float det = (float)p->yknob[0] * (0.25f / 127.0f);
    const float cyc[3] = {2.0f, 2.0f * fm_exp2f(((float)(p->yknob[1] - 64) + det) * (1.0f / 12.0f)),
                          2.0f * fm_exp2f(((float)(p->yknob[2] - 64) - 0.6f * det) * (1.0f / 12.0f))};
    const uint8_t lv[4] = {p->xknob[0], p->xknob[1], p->xknob[2], p->xknob[3]};
    const int wc = p->page != 1 ? LP_NOW : LP_DIM, mc = p->page == 1 ? LP_NOW : LP_DIM;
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
            const int w = p->knob[k] > 5 ? 5 : p->knob[k];
            const float amp = 0.5f * (float)(lane - 8) * (0.25f + 0.75f * (float)lv[k] / 127.0f), mid = (float)y0 +
                              0.5f * (float)(lane - 2);
            for (int j = 0; j <= 64; j++) {
                const float u = (float)j / 64.0f, ph = trio_frac(u * fm_minf(cyc[k], 8.0f) + 0.001f);
                g->curve(34.0f + 190.0f * u, mid - amp * 0.9f * trio_wave(w, ph, 0.0f), wc, j == 0);
            }
        }
    }
}

#define TRIO_WAVES "\0triangle\0shark\0saw\0square\0wide\0narrow\0"
const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 0,
    .name = "trio",
    .page = "Mixer",
    .knob = {{"wave 1" TRIO_WAVES, 2, LP_NAMES}, {"wave 2" TRIO_WAVES, 2, LP_NAMES}, {"wave 3" TRIO_WAVES, 2, LP_NAMES},
             {"drive", 40, LP_PERCENT}},
    .xknob = {{"osc 1", 127, LP_PERCENT}, {"osc 2", 110, LP_PERCENT}, {"osc 3", 0, LP_PERCENT}, {"noise", 0, LP_PERCENT}},
    .page3 = "Tune",
    .yknob = {{"detune", 30, LP_PERCENT}, {"pitch 2", 64, LP_SEMITONES}, {"pitch 3", 64, LP_SEMITONES},
              {"drift", 40, LP_PERCENT}},
    .opt = {{"sync", 0, LP_SWITCH}, {"pink noise", 0, LP_SWITCH}},
    .about = "3 oscillators VA, like MiniMoog",
    .stereo = 0,
    .glide = 0x8,
    .cost = 6,
    .run = trio_run,
    .picture = trio_picture,
};
