/* SPDX-License-Identifier: MPL-2.0 */
/* duo, a two-oscillator polysynth voice in the style of the Oberheim OB-X (and OB-Xd, discoDSP's open emulation of
 * it), as a LOOM-8 plugin (PLUGINS.md): tools/plugin_pack.py plugins/duo. Two oscillators, each a saw turning into a
 * pulse, the pulse's width moved by a slow LFO, the second detuned and at an interval and, switched on, hard-synced to
 * the first (the OB-X's sync lead); the voice's slop, which made the OB-X's chords wide and alive: each voice a
 * little out of tune and of level, its own way, drifting; and the two oscillators spread apart across the stereo
 * field. The filter and its envelope are the track's: the presets choose its 12 dB state-variable low-pass, as the
 * OB-X's (after the SEM) was.
 * Engine page: wave (saw .. pulse), width (the pulse's, 50 % .. 5 %), detune (osc 2, up to 30 cents), interval
 * (osc 2's, -24 .. +24 semitones: 64 none); the Voice page: slop, spread, pwm (how far the LFO moves the width), noise;
 * the Mod page: osc 2 (its level), rate (the pulse width LFO's, 0.1 .. 8 Hz), sub (a square an octave under osc 1)
 * and xmod (osc 2 bending osc 1's pitch, the OB-X's cross mod: clangorous). Its option: sync */
#include "loomplug.h"

typedef struct {
    float ph[2];                           /* the oscillators, 0..1 */
    float lfo;                             /* the pulse width's LFO, 0..1 */
    float off[2], lev;                     /* the voice's slop: each oscillator's tuning (cents), its level */
    float wander;                          /* the slop's slow drift */
    float nz;
    float sub;                             /* the sub's sign: turns over each osc 1 cycle */
    float last;                            /* osc 2's last sample, for the cross mod */
} duo_t;
_Static_assert(sizeof(duo_t) <= LP_STATE_BYTES, "its state in a voice's");

LP_INLINE float duo_blep(float p, float dt)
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
LP_INLINE float duo_frac(float p) { return p - (float)(int)p; }
LP_INLINE float duo_rand(uint32_t *rng) { return (float)(lp_rand(rng) >> 8) * (1.0f / 8388608.0f) - 1.0f; }   /* -1..1 */
/* the oscillator at phase p: m of the way from its saw to its pulse of width pw */
LP_INLINE float duo_osc(float p, float dt, float m, float pw)
{
    const float saw = 2.0f * p - 1.0f - duo_blep(p, dt);
    const float pulse = (p < pw ? 1.0f : -1.0f) + duo_blep(p, dt) - duo_blep(duo_frac(p + 1.0f - pw), dt);
    return saw + m * (pulse - saw);
}

static int duo_run(const lp_voice_t *v, float *l, float *r, int n)
{
    duo_t *s = (duo_t *)(void *)v->state;
    const float m = v->knob[0], slop = v->xknob[0] * (1.0f / 127.0f), spread = v->xknob[1] * (1.0f / 127.0f);
    const float pwm = v->xknob[2] * (0.4f / 127.0f), noise = v->xknob[3] * (0.5f / 127.0f);
    const int sync = v->opt[0] > 0.5f;
    const float lev2 = v->yknob[0] * (1.0f / 127.0f), rate = 0.1f * fm_exp2f(v->yknob[1] * (6.32f / 127.0f));
    const float subl = v->yknob[2] * (0.8f / 127.0f), xmod = v->yknob[3] * (0.9f / 127.0f);
    const float f0 = fm_clampf(v->freq, 8.0f, 12000.0f) / LP_SR;
    float dt[2], pw, gl, gr;
    if (v->scratch[0] > 0.5f) {            /* a key down: this voice's slop for the note */
        v->scratch[0] = 0.0f;
        s->off[0] = 6.0f * duo_rand(v->rng);
        s->off[1] = 6.0f * duo_rand(v->rng);
        s->lev = 0.12f * duo_rand(v->rng);
        if (s->ph[0] == 0.0f) {
            s->ph[0] = 0.5f + 0.5f * duo_rand(v->rng);
            s->ph[1] = 0.5f + 0.5f * duo_rand(v->rng);
            s->lfo = 0.5f + 0.5f * duo_rand(v->rng);
        }
    }
    s->wander = fm_clampf(s->wander + 0.03f * duo_rand(v->rng) - 0.003f * s->wander, -2.0f, 2.0f);
    dt[0] = f0 * fm_exp2f(slop * (s->off[0] + s->wander) * (1.0f / 1200.0f));
    dt[1] = f0 * fm_exp2f(((float)lp_semitones(v->knob[3]) + v->knob[2] * 0.3f) * (1.0f / 12.0f) +
                          slop * (s->off[1] - s->wander) * (1.0f / 1200.0f));
    dt[0] = fm_minf(dt[0], 0.45f);
    dt[1] = fm_minf(dt[1], 0.45f);
    if (s->sub == 0.0f)
        s->sub = 1.0f;
    s->lfo = duo_frac(s->lfo + (float)n * rate * (1.0f / LP_SR));
    pw = fm_clampf(0.5f - 0.45f * v->knob[1] + pwm * fm_sin_turns(s->lfo), 0.03f, 0.97f);
    gl = 0.3f * (1.0f + slop * s->lev);
    gr = gl;
    for (int i = 0; i < n; i++) {
        float a, b, nz = 0.0f;
        float p0 = s->ph[0] + dt[0] * (1.0f + xmod * s->last), p1 = s->ph[1] + dt[1];
        if (p0 < 0.0f)
            p0 += 1.0f;
        if (p0 >= 1.0f) {
            p0 -= (float)(int)p0;
            s->sub = -s->sub;
            if (sync)                      /* (osc 2 starts again with osc 1's cycle) */
                p1 = p0 * (dt[1] / dt[0]);
        }
        if (p1 >= 1.0f)
            p1 -= (float)(int)p1;
        s->ph[0] = p0;
        s->ph[1] = p1;
        a = duo_osc(p0, dt[0], m, pw) + subl * s->sub;
        b = duo_osc(p1, dt[1], m, pw);
        s->last = b;
        b *= lev2;
        if (noise > 0.0f) {
            s->nz += 0.5f * ((float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f) - s->nz);
            nz = noise * s->nz;
        }
        /* spread 0: both in the middle; 1: osc 1 on the left, osc 2 on the right */
        l[i] = gl * (a + (1.0f - spread) * b + nz);
        r[i] = gr * (b + (1.0f - spread) * a + nz);
    }
    return 1;
}

/* the two oscillators' waves, osc 2 at its interval and detune under osc 1, the pulse's width as the waves'
 * shape; the engine page lights them. The Voice page lights the spread (two dots apart, left and right) and the slop
 * (the second wave's wobble) */
static void duo_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const float m = (float)p->knob[0] / 127.0f, pw = 0.5f - 0.45f * (float)p->knob[1] / 127.0f;
    const float ratio = fm_exp2f(((float)(p->knob[3] - 64) +
                                  0.3f * (float)p->knob[2] / 127.0f) * (1.0f / 12.0f));
    const float sp = (float)p->xknob[1] / 127.0f, sl = (float)p->xknob[0] / 127.0f, h = (float)p->height;
    const int wc = p->page != 1 ? LP_NOW : LP_DIM, vc = p->page == 1 ? LP_NOW : LP_DIM;
    for (int k = 0; k < 2; k++) {
        const float mid = h * (k ? 0.66f : 0.3f), cyc = k ? 2.0f * fm_minf(ratio, 4.0f) : 2.0f;
        const float amp = h * 0.13f * (k ? 0.25f + 0.75f * (float)p->yknob[0] / 127.0f : 1.0f);
        for (int j = 0; j <= 80; j++) {
            const float u = (float)j / 80.0f, wob = k ? sl * 3.0f * fm_sin_turns(u * 1.3f + (float)p->frame * 0.02f) : 0.0f;
            g->curve(40.0f + 180.0f * u, mid + wob - amp * duo_osc(duo_frac(u * cyc + 0.0001f), 0.0f, m, pw), wc, j == 0);
        }
    }
    g->dot(20.0f - 10.0f * sp, h * 0.48f, 3.0f + 2.0f * p->level, vc);   /* the two oscillators' places */
    g->dot(20.0f + 10.0f * sp, h * 0.48f, 3.0f + 2.0f * p->level, vc);
    if (p->opt[0])                         /* sync: osc 2's cycles start with osc 1's */
        for (int c = 0; c <= 2; c++)
            g->rect(40 + c * 90, (int)(h * 0.3f), 2, (int)(h * 0.36f), 0, LP_DIM);
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 0,
    .name = "duo",
    .page = "Voice",
    .knob = {{"wave", 0, LP_PERCENT}, {"width", 40, LP_PERCENT}, {"detune", 40, LP_PERCENT},
             {"interval", 64, LP_SEMITONES}},
    .xknob = {{"slop", 50, LP_PERCENT}, {"spread", 60, LP_PERCENT}, {"pwm", 30, LP_PERCENT}, {"noise", 0, LP_PERCENT}},
    .page3 = "Mod",
    .yknob = {{"osc 2", 127, LP_PERCENT}, {"rate", 53, LP_PERCENT}, {"sub", 0, LP_PERCENT}, {"xmod", 0, LP_PERCENT}},
    .opt = {{"sync", 0, LP_SWITCH}},
    .about = "2 oscillator VA, like OB-X",
    .stereo = 1,
    .glide = 0x7,
    .cost = 5,
    .run = duo_run,
    .picture = duo_picture,
};
