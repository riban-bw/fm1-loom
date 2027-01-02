/* SPDX-License-Identifier: MPL-2.0 */
/* tines, an electric piano of struck tines in the style of the Fender Rhodes, as a LOOM-8 plugin (PLUGINS.md):
 * tools/plugin_pack.py plugins/tines. A hammer strikes a tine, a thin rod clamped at one end; its tonebar rings with it
 * at the note, a hair away in pitch (the slow beat in a held chord). A clamped rod's overtones are far from harmonic:
 * its second mode is 6.27 times the first and its third 17.55 times, and they die in a moment: the bell in the
 * attack. The tine swings in front of a magnetic pickup, which is not linear: the harder the note, the more second and
 * third harmonic it adds (the bark of a hard-played Rhodes). A soft thump of the hammer's felt starts it. The
 * tremolo of the Suitcase is the track's (the tremolo effect, or an LFO on its pan).
 * Engine page: bell (the overtones' level), bark (the pickup's growl), decay, tone (the pickup's brightness); the
 * Action page: dynamics (how much the velocity changes the sound as well as its level), beat (the tonebar's detune),
 * width (low notes to the left, high to the right), thump; the Tine page: tonebar (its level beside the tine's),
 * align (the pickup's place against the tine: 64 centred, the even harmonics' bark; either way more of the odd, a
 * hollower tone), hammer (the tip's hardness: a harder one rings the bell longer and knocks brighter) */
#include "loomplug.h"

#define TI_P 4                             /* the tine, the tonebar, the tine's second and third modes */
typedef struct {
    float re[TI_P], im[TI_P], c[TI_P], s[TI_P], a[TI_P], k[TI_P];   /* each a phasor, its level and its fall */
    float key;                             /* the pitch the turns are for */
    float dc, lp;                          /* the pickup's DC, the tone's pole */
    float thump, tz;                       /* the hammer's felt: its level, its noise's pole */
    float vf;                              /* how hard, after dynamics */
    float tk;                              /* the knock's pole */
} ti_t;
_Static_assert(sizeof(ti_t) <= LP_STATE_BYTES, "its state in a voice's");

static const float TI_RATIO[TI_P] = {1.0f, 1.0f, 6.267f, 17.55f};

static void ti_tune(const lp_voice_t *v, ti_t *t)
{
    const float f = fm_clampf(v->freq, 16.0f, 12000.0f), beat = v->xknob[1] * (0.004f / 127.0f);
    for (int j = 0; j < TI_P; j++) {
        const float w = f * TI_RATIO[j] * (j == 1 ? 1.0f + beat : 1.0f) / LP_SR;
        t->c[j] = w < 0.45f ? fm_sin_turns(w + 0.25f) : 1.0f;
        t->s[j] = w < 0.45f ? fm_sin_turns(w) : 0.0f;
    }
    t->key = v->freq;
}

static int ti_run(const lp_voice_t *v, float *l, float *r, int n)
{
    ti_t *t = (ti_t *)(void *)v->state;
    const float bark = v->knob[1], tone = v->knob[3];
    const float alp = 1.0f - fm_expf(-6.2832f * (900.0f * fm_exp2f(3.8f * tone)) / LP_SR);
    float out[LP_SUB], live = 0.0f, a2, a3;
    if (t->key != v->freq)
        ti_tune(v, t);
    if (v->scratch[0] > 0.5f) {            /* the hammer: each mode struck as hard as the key, its fall set */
        const float f = fm_clampf(v->freq, 16.0f, 12000.0f), dyn = v->xknob[0] * (1.0f / 127.0f);
        const float vel = fm_clampf(v->vel, 0.0f, 1.0f), hard = 1.0f - dyn + dyn * vel;
        const float t60 = (1.5f + 10.0f * v->knob[2]) * fm_clampf(fm_powf(262.0f / f, 0.45f), 0.25f, 3.0f);
        const float bar = v->yknob[0] * (0.3f / 48.0f), ham = 0.4f + 1.2f * v->yknob[2] * (1.0f / 127.0f);
        const float lvl[TI_P] = {0.8f, bar, 0.5f * v->knob[0] * hard, 0.2f * v->knob[0] * hard * hard};
        const float t60s[TI_P] = {t60, t60 * 0.6f, (0.06f + 0.25f * (262.0f / f < 1.0f ? 262.0f / f : 1.0f)) * ham,
                                  0.03f * ham};
        v->scratch[0] = 0.0f;
        for (int j = 0; j < TI_P; j++) {
            t->a[j] = lvl[j] * (0.35f + 0.65f * vel);
            t->k[j] = fm_expf(-6.9078f / (t60s[j] * LP_SR));
            if (t->re[j] == 0.0f && t->im[j] == 0.0f)
                t->re[j] = 1.0f;           /* (a fresh voice: from rest, at the top of its swing) */
        }
        t->vf = hard;
        t->thump = v->xknob[3] * (0.25f / 127.0f) * vel;
        t->tk = 0.03f + 0.1f * v->yknob[2] * (1.0f / 127.0f);   /* (the knock's brightness) */
    }
    {   /* the pickup: its curve's second and third order terms; off centre the second gives way to the third */
        const float off = fm_fabsf(v->yknob[1] - 64.0f) * (1.0f / 64.0f), b = bark * (0.2f + 0.8f * t->vf);
        a2 = b * 0.7f * (1.0f - 0.8f * off);
        a3 = -b * (0.25f + 0.5f * off);
    }
    for (int i = 0; i < n; i++)
        out[i] = 0.0f;
    for (int j = 0; j < TI_P; j++) {
        float re = t->re[j], im = t->im[j], a = t->a[j], g;
        const float c = t->c[j], s = t->s[j], k = t->k[j];
        if (a < 1e-5f) {
            t->a[j] = 0.0f;
            continue;
        }
        for (int i = 0; i < n; i++) {
            const float x = re * c - im * s;
            im = re * s + im * c;
            re = x;
            out[i] += a * im;
            a *= k;
        }
        g = 1.5f - 0.5f * (re * re + im * im);
        t->re[j] = re * g;
        t->im[j] = im * g;
        t->a[j] = a;
        live += a;
    }
    for (int i = 0; i < n; i++) {
        float x = out[i], y = x + a2 * x * x + a3 * x * x * x;
        if (t->thump > 1e-4f) {            /* the felt: a soft, dark knock */
            const float w = (float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f);
            t->tz += t->tk * (w - t->tz);
            y += t->thump * t->tz;
            t->thump *= 0.996f;
        }
        t->dc += 0.0015f * (y - t->dc);    /* (the pickup's even harmonics leave a DC) */
        t->lp += alp * (y - t->dc - t->lp);
        out[i] = 0.5f * t->lp;
    }
    t->dc = fm_flush(t->dc);
    t->lp = fm_flush(t->lp);
    {   /* its place: low notes to the left, high to the right */
        const float pan = fm_clampf((float)(v->note - 60) * (1.0f / 36.0f), -1.0f, 1.0f) * v->xknob[2] * (1.0f / 127.0f);
        const float gl = 1.0f - fm_maxf(pan, 0.0f), gr = 1.0f + fm_minf(pan, 0.0f);
        for (int i = 0; i < n; i++) {
            l[i] = out[i] * gl;
            r[i] = out[i] * gr;
        }
    }
    return live > 1e-4f || t->thump > 1e-4f;
}

/* the tine, clamped at the left, swinging as the note sounds, its tonebar above it; the pickup at its tip, nearer
 * as the bark grows; the bell a glint at the tip. The engine page lights the tine and the pickup, the Action page the
 * tonebar (its beat) and the width (the two marks at the foot) */
static void ti_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const float h = (float)p->height, cy = h * 0.5f, len = 150.0f, x0 = 30.0f, lv = p->level;
    const float sw = lv * 10.0f * fm_sin_turns((float)p->frame * 0.31f), gap = 26.0f - 18.0f * (float)p->knob[1] / 127.0f;
    const int ec = p->page != 1 ? LP_NOW : LP_DIM, ac = p->page >= 1 ? LP_NOW : LP_DIM;
    const float beat = (float)p->xknob[1] / 127.0f, wd = (float)p->xknob[2] / 127.0f;
    g->rect((int)x0 - 14, (int)cy - 22, 14, 44, 2, LP_DIM);   /* the clamp */
    for (int j = 0; j <= 30; j++) {        /* the tine: still at the clamp, swinging most at the tip */
        const float u = (float)j / 30.0f;
        g->curve(x0 + len * u, cy + sw * u * u, ec, j == 0);
    }
    for (int j = 0; j <= 30; j++) {        /* the tonebar, above, wobbling with its beat */
        const float u = (float)j / 30.0f;
        g->curve(x0 + len * 0.8f * u, cy - 16.0f - sw * 0.3f * u * u * fm_sin_turns(beat * 3.0f * u + 0.25f), ac, j == 0);
    }
    g->rect((int)(x0 + len + gap), (int)cy - 12 + (p->yknob[1] - 64) / 8, 10, 24, 2, ec);   /* the pickup, its
                                                                                             * alignment */
    if ((float)p->knob[0] * lv > 8.0f)
        g->dot(x0 + len, cy + sw, 2.0f + 3.0f * lv * (float)p->knob[0] / 127.0f, LP_NOW);
    g->rect((int)(120.0f - 90.0f * wd), (int)h - 6, 6, 4, 1, ac);   /* the width: low and high notes' places */
    g->rect((int)(114.0f + 90.0f * wd), (int)h - 6, 6, 4, 1, ac);
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 0,
    .name = "tines",
    .page = "Action",
    .knob = {{"bell", 60, LP_PERCENT}, {"bark", 50, LP_PERCENT}, {"decay", 64, LP_PERCENT}, {"tone", 70, LP_PERCENT}},
    .xknob = {{"dynamics", 80, LP_PERCENT}, {"beat", 30, LP_PERCENT}, {"width", 60, LP_PERCENT}, {"thump", 50, LP_PERCENT}},
    .page3 = "Tine",
    .yknob = {{"tonebar", 48, LP_PERCENT}, {"align", 64, LP_BIPOLAR}, {"hammer", 64, LP_PERCENT}},
    .about = "tine electric piano, like Rhodes",
    .stereo = 1,
    .cost = 5,
    .run = ti_run,
    .picture = ti_picture,
};
