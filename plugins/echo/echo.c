/* SPDX-License-Identifier: MPL-2.0 */
/* echo, a stereo ping-pong delay, as a LOOM-8 effect plugin (PLUGINS.md): tools/plugin_pack.py plugins/echo.
 * The echoes go left, right, left .., each a little darker than the last, at a time locked to the tempo: 1/32, 1/16,
 * 1/16 dotted, 1/8, 1/8 dotted, 1/4, 1/4 dotted or 1/2, as far as its lines reach (0.72 s). The lines keep half the
 * sample rate in 16 bits, as an early digital delay did, so a long echo fits the 64 KB an effect may have, and the
 * echoes soften as they go. Turning the time while it plays bends the echoes, as a tape's would.
 * Knobs: time (the eight lengths), feedback (how many echoes), tone (the echoes' darkness) */
#include "loomplug.h"

#define ECHO_LEN 16000                     /* each line, in samples at LP_SR / 2: 0.725 s */
#define ECHO_ONE 8192.0f                   /* a line's 16 bits: +-4 */
typedef struct {
    uint32_t w, half;                      /* where the lines are written next; 1 on a pair's second sample */
    float d;                               /* the delay now, in the lines' samples (gliding to the knob's) */
    float in[2];                           /* a pair's first sample, each line's */
    float lp[2], hp[2];                    /* the echoes' tone, each line's */
    uint32_t quiet;                        /* samples in and out with nothing in them */
    int16_t line[2][ECHO_LEN];
} echo_t;

/* line k at position p (in its samples, before the one written next), between its samples */
LP_INLINE float echo_at(const echo_t *s, int k, float p)
{
    const float fl = fm_floorf(p);
    const int i = (int)fl;
    const float f = p - fl;
    const int a = i < 0 ? i + ECHO_LEN : i, b = a + 1 == ECHO_LEN ? 0 : a + 1;   /* (p is within a line behind) */
    return ((float)s->line[k][a] + f * (float)(s->line[k][b] - s->line[k][a])) * (1.0f / ECHO_ONE);
}
LP_INLINE int16_t echo_q(float x)
{
    const float y = fm_clampf(x * ECHO_ONE, -32767.0f, 32767.0f);
    return (int16_t)(y < 0.0f ? y - 0.5f : y + 0.5f);
}

static int echo_run(const lp_fx_t *f, float *l, float *r, int n)
{
    static const float BEATS[8] = {0.125f, 0.25f, 0.375f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
    echo_t *s = (echo_t *)f->mem;
    const float bpm = f->bpm > 20.0f ? f->bpm : 120.0f;
    const int div = lp_index(f->knob[0]) > 7 ? 7 : lp_index(f->knob[0]);
    const float want = fm_clampf(BEATS[div] * 60.0f / bpm * (0.5f * LP_SR), 4.0f,
                                 (float)(ECHO_LEN - 4));
    const float fb = 0.8f * f->knob[1];
    const float fc = 1200.0f * fm_exp2f(3.3f * f->knob[2]), alp = 1.0f - fm_expf(-6.2832f * fc / LP_SR);
    const float ahp = 0.017f;              /* (120 Hz: the echoes kept from muddying) */
    float loud = 0.0f;
    if (s->d == 0.0f)                      /* (a slot just taken: the time as the knob says, no bend) */
        s->d = want;
    for (int i = 0; i < n; i++) {
        const float x = 0.5f * (l[i] + r[i]);
        float tap[2], wr[2];
        s->d += 0.0004f * (want - s->d);
        for (int k = 0; k < 2; k++) {
            float y = echo_at(s, k, (float)s->w - 1.0f + 0.5f * (float)s->half - s->d);
            s->lp[k] += alp * (y - s->lp[k]);
            s->hp[k] += ahp * (s->lp[k] - s->hp[k]);
            tap[k] = y;
        }
        /* the left line takes the input and the right's echo, the right line the left's: they take turns */
        wr[0] = fm_tanhf(x + fb * (s->lp[1] - s->hp[1]));
        wr[1] = fm_tanhf(fb * (s->lp[0] - s->hp[0]));
        if (!s->half) {
            s->in[0] = wr[0];
            s->in[1] = wr[1];
            s->half = 1;
        } else {
            s->line[0][s->w] = echo_q(0.5f * (s->in[0] + wr[0]));
            s->line[1][s->w] = echo_q(0.5f * (s->in[1] + wr[1]));
            s->w = s->w + 1 == ECHO_LEN ? 0 : s->w + 1;
            s->half = 0;
        }
        loud = fm_maxf(loud, fm_fabsf(x) + fm_fabsf(tap[0]) + fm_fabsf(tap[1]));
        l[i] = tap[0];
        r[i] = tap[1];
    }
    for (int k = 0; k < 2; k++) {
        s->lp[k] = fm_flush(s->lp[k]);
        s->hp[k] = fm_flush(s->hp[k]);
    }
    s->quiet = loud > 1e-3f ? 0u : s->quiet + (uint32_t)n;
    return s->quiet < (uint32_t)LP_SR;     /* (a second with nothing: longer than the longest echo) */
}

const lp_fx_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .kind = LP_FX,
    .name = "echo",
    .knob = {{"time\0" "1/32\0" "1/16\0" "1/16D\0" "1/8\0" "1/8D\0" "1/4\0" "1/4D\0" "1/2\0", 3, LP_NAMES}, {"feedback", 60, LP_PERCENT}, {"tone", 70, LP_PERCENT}},
    .group = LP_SPACE,
    .mix = 40,
    .tail = 1,
    .mem = sizeof(echo_t),
    .run = echo_run,
    .about = "a ping-pong delay on the beat",
};
