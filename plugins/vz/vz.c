/* SPDX-License-Identifier: GPL-3.0-only */
/* vz, interactive phase distortion (the Casio VZ-1's iPD), as a LOOM-8 plugin (PLUGINS.md): tools/plugin_pack.py
 * plugins/vz. After vz-riban (riban; GPL-3.0-only, https://github.com/riban-bw/vz-riban): its eight waves (a sine,
 * five saws made by bending a sine's phase at a knee, two noises), its lines of two modules joined by mix, ring or
 * phase, the phase input's reach (two cycles at full level), and its levels in steps of 0.75 dB. So this file is
 * GPL-3.0-only too. A VZ voice has four lines of two modules, each with an envelope of eight steps; this is two
 * lines (the second a copy of the first, detuned, for width) and one envelope, the modulator's fall, so that it fits
 * eight knobs: the track's own envelopes, filter and mod envelopes do the rest.
 *
 * Engine page: wave (the carriers': sine, saw 1..5, noise 1, noise 2), mode (mix, ring, phase), depth (the
 * modulator's level), ratio (its pitch, 0..36 semitones over the note); the Env page: decay (the modulator's fall: 0
 * holds it), detune (line B's, up to 50 cents), line B (its level: 0 off), vel (how much velocity takes off the
 * modulator) */
#include "loomplug.h"

#define VZ_GAIN 0.36f
#define VZ_TURN 2.0f                       /* the phase input's reach: cycles at full level */
static const float VZ_KNEE[6] = {0.5f, 0.30f, 0.20f, 0.12f, 0.07f, 0.035f};   /* sine, saw 1..5 */
enum { VZ_MIX, VZ_RING, VZ_PHASE };

typedef struct {
    float ph[4];                           /* M1 M2 (line A), M3 M4 (line B): 0..1 */
    float nlp[2];                          /* noise 2's low-passed noise, a line each */
    float fall;                            /* the modulator's envelope so far, in 0.75 dB steps */
} vz_t;
_Static_assert(sizeof(vz_t) <= LP_STATE_BYTES, "its state in a voice's");

LP_INLINE float vz_wrap(float p) { return p - (float)(int)p + (p < 0.0f ? 1.0f : 0.0f); }
LP_INLINE float vz_amp(float att) { return att >= 127.0f ? 0.0f : fm_exp2f(-att * 0.125f); }   /* 0.75 dB a step */
LP_INLINE float vz_noise(const lp_voice_t *v) { return (float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f); }

/* a wave's knee d, as vz_pd uses it: 0.5 / d, 0.5 / (1 - d), its mean */
typedef struct { float d, lo, hi, dc; } vz_knee_t;
static void vz_knee(vz_knee_t *k, int w)
{
    const float d = VZ_KNEE[w < 6 ? w : 0];
    k->d = d;
    k->lo = 0.5f / d;
    k->hi = 0.5f / (1.0f - d);
    k->dc = 0.63662f * (2.0f * d - 1.0f);
}
/* the phase bent at the knee: half a cycle by d, the other half over the rest; its mean taken out */
LP_INLINE float vz_pd(float x, const vz_knee_t *k)
{
    return fm_sin_turns(x < k->d ? x * k->lo : 0.5f + (x - k->d) * k->hi) - k->dc;
}
/* a carrier's sample at phase x (wave w), its phase input pm (cycles), its line's noise state */
LP_INLINE float vz_wave(const lp_voice_t *v, int w, const vz_knee_t *k, float x, float pm, const float *nlp)
{
    if (w == 6)
        return vz_noise(v);
    if (w == 7)
        return fm_sin_turns(x + pm + *nlp);
    return vz_pd(vz_wrap(x + pm), k);
}

static int vz_run(const lp_voice_t *v, float *l, float *r, int n)
{
    vz_t *s = (vz_t *)(void *)v->state;
    const int wave = lp_index(v->knob[0]) & 7, mode = lp_index(v->knob[1]) > 2 ? 2 : lp_index(v->knob[1]);
    const float f = fm_clampf(v->freq, 8.0f, 12000.0f) * (1.0f / LP_SR);
    const float fm = f * fm_exp2f((float)(int)(v->knob[3] * 36.0f + 0.5f) * (1.0f / 12.0f));
    const float fb = f * fm_exp2f(v->xknob[1] * (50.0f / 127.0f / 1200.0f)), fmb = fm * (fb / f);
    const float rate = v->xknob[0], lb = v->xknob[2] > 0.0f ? vz_amp(127.0f - v->xknob[2]) : 0.0f;
    const float vel = (1.0f - v->vel) * v->xknob[3] * (62.0f / 127.0f);
    float ma, step;
    vz_knee_t kn;
    vz_knee(&kn, wave);
    if (v->scratch[0] > 0.5f) {            /* a key down: the modulator's envelope from the top */
        v->scratch[0] = 0.0f;
        s->fall = 0.0f;
    }
    ma = vz_amp((1.0f - v->knob[2]) * 127.0f + s->fall + vel);
    /* its fall: 127 steps in 40 x 2^(-rate / 8.64) s (the VZ's rates) */
    step = rate > 0.0f ? 127.0f / (40.0f * fm_exp2f(-rate * (1.0f / 8.64f)) * LP_SR) : 0.0f;
    s->fall = fm_minf(s->fall + step * (float)n, 127.0f);
    {
        const float me = vz_amp((1.0f - v->knob[2]) * 127.0f + s->fall + vel), dm = (me - ma) / (float)n;
        for (int i = 0; i < n; i++) {
            float y = 0.0f;
            for (int line = 0; line < 2; line++) {
                const float g = line ? lb : 1.0f;
                float *p = &s->ph[line * 2], a, b;
                if (g <= 0.0f)
                    continue;
                p[0] = vz_wrap(p[0] + (line ? fmb : fm));
                p[1] = vz_wrap(p[1] + (line ? fb : f));
                if (wave == 7)
                    s->nlp[line] += (vz_noise(v) - s->nlp[line]) * (1.0f / 32.0f);
                a = fm_sin_turns(p[0]) * ma;
                if (mode == VZ_PHASE) {
                    b = vz_wave(v, wave, &kn, p[1], VZ_TURN * a, &s->nlp[line]);
                } else {
                    b = vz_wave(v, wave, &kn, p[1], 0.0f, &s->nlp[line]);
                    b = mode == VZ_RING ? b + a * b : a + b;
                }
                y += g * b;
            }
            l[i] = y * VZ_GAIN / (1.0f + lb);
            ma += dm;
        }
    }
    (void)r;
    return 1;
}

/* the carrier's wave, one cycle, bent by the modulator as it plays */
static void vz_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const int wave = p->knob[0] & 7, mode = p->knob[1] > 2 ? 2 : p->knob[1];
    const float mid = (float)p->height * 0.5f, high = (float)p->height * 0.32f;
    const float a = (float)p->knob[2] / 127.0f * (0.4f + 0.6f * p->level);
    uint32_t rng = 0x9E3779B9u;
    for (int i = 0; i <= 96; i++) {
        const float x = (float)i / 96.0f, m = fm_sin_turns(x * (1.0f + (float)(p->knob[3] * 36 / 127) / 6.0f) +
                                                          (float)(p->frame % 64u) / 64.0f) * a;
        float y;
        if (wave >= 6) {
            y = wave == 6 ? (float)(int32_t)lp_rand(&rng) * (0.6f / 2147483648.0f) : fm_sin_turns(x);
        } else {
            vz_knee_t k;
            vz_knee(&k, wave);
            y = vz_pd(mode == VZ_PHASE ? vz_wrap(x + VZ_TURN * 0.25f * m) : x, &k) + k.dc;
            if (mode == VZ_RING)
                y += y * m;
            else if (mode == VZ_MIX)
                y = 0.7f * (y + m);
        }
        g->curve(24.0f + 2.0f * (float)i, mid - high * y, LP_NOW, i == 0);
    }
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 18,
    .name = "vz",
    .about = "interactive phase distortion, like Casio VZ",
    .page = "Env",
    .knob = {{"wave\0sine\0saw 1\0saw 2\0saw 3\0saw 4\0saw 5\0noise 1\0noise 2\0", 1, LP_NAMES},
             {"mode\0mix\0ring\0phase\0", 2, LP_NAMES}, {"depth", 90, LP_PLAIN}, {"ratio", 42, LP_PLAIN}},
    .xknob = {{"decay", 50, LP_PLAIN}, {"detune", 20, LP_PLAIN}, {"line B", 100, LP_PLAIN}, {"vel", 64, LP_PLAIN}},
    .stereo = 0,
    .glide = 0x4,
    .cost = 10,
    .run = vz_run,
    .picture = vz_picture,
};
