/* SPDX-License-Identifier: MPL-2.0 */
/* reeds, an electric piano of struck steel reeds in the style of the Wurlitzer 200A, as a LOOM-8 plugin (PLUGINS.md):
 * tools/plugin_pack.py plugins/reeds. A hammer strikes a reed; the reed swings between the plates of an electrostatic
 * pickup, a capacitor whose charge goes as 1 / (gap - swing): gentle when played softly, and when played hard the
 * reed comes close to the plate on one side and the sound turns nasal and biting, the Wurlitzer's bark. The reed
 * itself is nearly pure, with a little of its own second and third harmonic, and it dies sooner than a tine,
 * brighter notes sooner still. Its tremolo is the track's (the tremolo effect).
 * Engine page: bite (how near the plate a hard note comes), decay, tone, dynamics (how much the velocity changes the
 * bite as well as the level); the Reed page: harmonic (the reed's own second and third), hammer (its felt's knock),
 * width (low notes to the left, high to the right) and age (each note a little out of tune, its own way, as on a
 * worn instrument whose reeds were filed and soldered) */
#include "loomplug.h"

#define RD_P 3                             /* the reed's first three harmonics */
typedef struct {
    float re[RD_P], im[RD_P], c[RD_P], s[RD_P], a[RD_P], k[RD_P];
    float key, dc, lp, lp2, near;          /* the pitch the turns are for; the DC and the tone; how near the plate */
    float det;                             /* this note's mistuning (a ratio) */
    float thump, tz;                       /* the hammer's knock: its level, its noise's pole */
} rd_t;
_Static_assert(sizeof(rd_t) <= LP_STATE_BYTES, "its state in a voice's");

static void rd_tune(const lp_voice_t *v, rd_t *t)
{
    const float f = fm_clampf(v->freq * (t->det > 0.0f ? t->det : 1.0f), 16.0f, 12000.0f);
    for (int j = 0; j < RD_P; j++) {
        const float w = f * (float)(j + 1) / LP_SR;
        t->c[j] = w < 0.45f ? fm_sin_turns(w + 0.25f) : 1.0f;
        t->s[j] = w < 0.45f ? fm_sin_turns(w) : 0.0f;
    }
    t->key = v->freq;
}

static int rd_run(const lp_voice_t *v, float *l, float *r, int n)
{
    rd_t *t = (rd_t *)(void *)v->state;
    const float alp = 1.0f - fm_expf(-6.2832f * (700.0f * fm_exp2f(4.0f * v->knob[2])) / LP_SR);
    float out[LP_SUB], live = 0.0f;
    if (v->scratch[0] > 0.5f) {            /* (this note's mistuning first: the turns are tuned with it) */
        t->det = fm_exp2f(v->yknob[3] * (0.12f / 12.0f / 127.0f) *
                          ((float)(lp_rand(v->rng) >> 8) * (1.0f / 8388608.0f) - 1.0f));
        t->key = 0.0f;
    }
    if (t->key != v->freq)
        rd_tune(v, t);
    if (v->scratch[0] > 0.5f) {
        const float f = fm_clampf(v->freq, 16.0f, 12000.0f), dyn = v->knob[3], vel = fm_clampf(v->vel, 0.0f, 1.0f);
        const float t60 = (0.8f + 6.0f * v->knob[1]) * fm_clampf(fm_powf(262.0f / f, 0.55f), 0.2f, 3.0f);
        const float hm = v->xknob[0] * (1.0f / 38.0f);   /* (38, the default: as before) */
        const float lvl[RD_P] = {1.0f, 0.1f * hm, 0.04f * hm};
        v->scratch[0] = 0.0f;
        for (int j = 0; j < RD_P; j++) {
            t->a[j] = lvl[j] * (0.3f + 0.7f * vel);
            t->k[j] = fm_expf(-6.9078f * (float)(j + 1) / (t60 * LP_SR));   /* (the harmonics die sooner) */
            if (t->re[j] == 0.0f && t->im[j] == 0.0f)
                t->re[j] = 1.0f;
        }
        t->near = v->knob[0] * (0.15f + 0.8f * (1.0f - dyn + dyn * vel * vel));
        t->thump = v->xknob[1] * (0.2f / 127.0f) * vel;
    }
    for (int i = 0; i < n; i++)
        out[i] = 0.0f;
    for (int j = 0; j < RD_P; j++) {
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
    {   /* the pickup: x (1 - c) / (1 - c x), c how near the plate: as the note dies the reed swings less and the
         * sound clears */
        const float c = fm_clampf(t->near * fm_minf(1.0f, 0.4f + live), 0.0f, 0.85f);
        for (int i = 0; i < n; i++) {
            const float x = fm_clampf(out[i] * 0.8f, -1.0f, 1.0f), y = x * (1.0f - c) / (1.0f - c * x);
            t->dc += 0.0015f * (y - t->dc);
            t->lp += alp * (y - t->dc - t->lp);
            t->lp2 += alp * (t->lp - t->lp2);
            l[i] = 1.4f * t->lp2;
            if (t->thump > 1e-4f) {        /* the felt: a soft, dark knock */
                const float w = (float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f);
                t->tz += 0.06f * (w - t->tz);
                l[i] += t->thump * t->tz;
                t->thump *= 0.995f;
            }
        }
    }
    {   /* its place: low notes to the left, high to the right */
        const float pan = fm_clampf((float)(v->note - 60) * (1.0f / 36.0f), -1.0f, 1.0f) * v->xknob[2] * (1.0f / 127.0f);
        const float gl = 1.0f - fm_maxf(pan, 0.0f), gr = 1.0f + fm_minf(pan, 0.0f);
        for (int i = 0; i < n; i++) {
            r[i] = l[i] * gr;
            l[i] *= gl;
        }
    }
    t->tz = fm_flush(t->tz);
    t->dc = fm_flush(t->dc);
    t->lp = fm_flush(t->lp);
    t->lp2 = fm_flush(t->lp2);
    return live > 1e-4f || t->thump > 1e-4f;
}

/* the reed, fixed at the left, its tip swinging between the pickup's two plates as it sounds; the upper plate nearer
 * the tip as the bite grows (lit: it is the one that bites), the lower one where it is */
static void rd_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const float h = (float)p->height, cy = h * 0.42f, lv = p->level, len = 130.0f, x0 = 44.0f;
    const float sw = lv * 12.0f * fm_sin_turns((float)p->frame * 0.27f);
    const int gap = 24 - (int)(16.0f * (float)p->knob[0] / 127.0f), px = (int)(x0 + len * 0.72f);
    g->rect((int)x0 - 20, (int)cy - 18, 20, 36, 3, LP_DIM);   /* the reed's block */
    for (int j = 0; j <= 30; j++) {
        const float u = (float)j / 30.0f;
        g->curve(x0 + len * u, cy + sw * u * u, lv > 0.02f ? LP_NOW : LP_DIM, j == 0);
    }
    g->rect(px, (int)cy - gap - 4, 64, 4, 1, LP_NOW);   /* the plates, the tip between them */
    g->rect(px, (int)cy + 24, 64, 4, 1, LP_DIM);
    {
        const int rc = p->page == 1 ? LP_NOW : LP_DIM;
        const float wd = (float)p->xknob[2] / 127.0f;
        g->rect((int)(120.0f - 90.0f * wd), (int)h - 6, 6, 4, 1, rc);   /* the width: low and high notes' places */
        g->rect((int)(114.0f + 90.0f * wd), (int)h - 6, 6, 4, 1, rc);
        g->rect((int)x0 - 20, (int)h - 14, 4 + (int)(36.0f * (float)p->xknob[0] / 127.0f), 3, 1, rc);   /* harmonic */
    }
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 0,
    .name = "reeds",
    .knob = {{"bite", 60, LP_PERCENT}, {"decay", 50, LP_PERCENT}, {"tone", 64, LP_PERCENT}, {"dynamics", 80, LP_PERCENT}},
    .page = "Reed",
    .xknob = {{"harmonic", 38, LP_PERCENT}, {"hammer", 30, LP_PERCENT}, {"width", 40, LP_PERCENT}, {"age", 20, LP_PERCENT}},
    .about = "reed electric piano, like Wurli",
    .stereo = 1,
    .cost = 5,
    .run = rd_run,
    .picture = rd_picture,
};
