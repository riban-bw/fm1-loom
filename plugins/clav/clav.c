/* SPDX-License-Identifier: MPL-2.0 */
/* clav, a struck string under two pickups in the style of the Hohner Clavinet, as a LOOM-8 plugin (PLUGINS.md):
 * tools/plugin_pack.py plugins/clav. A key presses a tangent onto a string near its end; the string rings in its
 * modes, each of them shaped by where it was struck (sin(pi k xs)) and by where a pickup hears it (sin(pi k xp)): the
 * neck pickup, further along, round and full, the bridge pickup, near the end, thin and bright; mixed, or the bridge
 * one turned over (the Clavinet's out-of-phase setting: hollow and nasal). The strings are slightly stiff, so their
 * overtones are a little sharp, and the higher ones die sooner; the mute slider's yarn shortens them all, the highs
 * most. Sixteen modes, each a phasor turned a sample at a time.
 * Engine page: pickup (neck .. bridge), bright (the strike's hardness), mute, decay; the String page: strike (where
 * the tangent meets the string, 2 % .. 15 % along: nearer the end, thinner), stiff (the string's stiffness: its
 * overtones sharper, a metallic edge), drive (the amp's) and thump (the tangent's knock on the string). Its option:
 * phase (the bridge pickup out of phase with the neck) */
#include "loomplug.h"

#define CL_P 16
typedef struct {
    float re[CL_P], im[CL_P], c[CL_P], s[CL_P], a[CL_P], k[CL_P];
    float key, dc;
    float b;                               /* the stiffness the turns are for */
    float thump, tz;                       /* the tangent's knock: its level, its noise's pole */
} cl_t;
_Static_assert(sizeof(cl_t) <= 448, "its state (.state)");

/* what each pickup hears of mode k (sin(pi k xp): the neck at 0.22 of the string, the bridge at 0.07) */
static const float CL_NECK[CL_P] = {0.6374f, 0.9823f, 0.8763f, 0.3681f, -0.3090f, -0.8443f, -0.9921f, -0.6845f, -0.0628f, 0.5878f, 0.9686f, 0.9048f, 0.4258f, -0.2487f, -0.8090f, -0.9980f};
static const float CL_BRIDGE[CL_P] = {0.2181f, 0.4258f, 0.6129f, 0.7705f, 0.8910f, 0.9686f, 0.9995f, 0.9823f, 0.9178f, 0.8090f, 0.6613f, 0.4818f, 0.2790f, 0.0628f, -0.1564f, -0.3681f};
#define CL_B_MAX 0.0005f                   /* the string's stiffness at its most: mode k at k f sqrt(1 + B k^2) */

static void cl_tune(const lp_voice_t *v, cl_t *t, float b)
{
    const float f = fm_clampf(v->freq, 16.0f, 12000.0f);
    t->b = b;
    for (int j = 0; j < CL_P; j++) {
        const float kk = (float)(j + 1), w = f * kk * fm_sqrtf(1.0f + b * kk * kk) / LP_SR;
        t->c[j] = w < 0.45f ? fm_sin_turns(w + 0.25f) : 1.0f;
        t->s[j] = w < 0.45f ? fm_sin_turns(w) : 0.0f;
    }
    t->key = v->freq;
}

static int cl_run(const lp_voice_t *v, float *l, float *r, int n)
{
    cl_t *t = (cl_t *)(void *)v->state;
    const float pu = v->knob[0], ph = v->opt[0] > 0.5f ? -1.0f : 1.0f, b = v->xknob[1] * (CL_B_MAX / 127.0f);
    const float drive = 0.5f + 3.0f * v->xknob[2] * (1.0f / 127.0f), gain = 0.6f * fm_sqrtf(1.2f / drive);
    float out[LP_SUB], live = 0.0f;
    int modes = 0;
    (void)r;
    if (t->key != v->freq || t->b != b)
        cl_tune(v, t, b);
    if (v->scratch[0] > 0.5f) {            /* the tangent: each mode as the strike point and its hardness shape it */
        const float f = fm_clampf(v->freq, 16.0f, 12000.0f), vel = fm_clampf(v->vel, 0.0f, 1.0f);
        const float bright = v->knob[1] * (0.5f + 0.5f * vel), mute = v->knob[2];
        const float t60 = (0.6f + 5.0f * v->knob[3]) * (1.0f - 0.85f * mute) * fm_clampf(fm_powf(262.0f / f, 0.5f),
                                                                                           0.25f, 3.0f);
        const float roll = 1.6f - 1.3f * bright;   /* (the modes fall as 1 / k^roll: a soft tangent dulls them) */
        const float at = 0.02f + 0.13f * v->xknob[0] * (1.0f / 127.0f);   /* (where it is struck: 29, 0.05) */
        v->scratch[0] = 0.0f;
        t->thump = v->xknob[3] * (0.3f / 127.0f) * vel;
        for (int j = 0; j < CL_P; j++) {
            const float kk = (float)(j + 1), xs = fm_sin_turns(0.5f * kk * at);
            const float d = 1.0f + (0.02f + 0.25f * mute) * kk * kk * (0.3f + mute);
            t->a[j] = t->s[j] == 0.0f ? 0.0f : 0.9f * (0.3f + 0.7f * vel) * xs * fm_powf(kk, -roll) * 3.0f;   /* (none
                                                                                                  * past Nyquist) */
            t->k[j] = fm_expf(-6.9078f * d / (t60 * LP_SR));
            if (t->re[j] == 0.0f && t->im[j] == 0.0f)
                t->re[j] = 1.0f;
        }
    }
    for (int i = 0; i < n; i++)
        out[i] = 0.0f;
    for (int j = 0; j < CL_P; j++) {
        float re = t->re[j], im = t->im[j], a = t->a[j], gg;
        const float c = t->c[j], s = t->s[j], k = t->k[j];
        const float hear = (1.0f - pu) * CL_NECK[j] + pu * ph * CL_BRIDGE[j] * 1.8f;   /* (the bridge's is weaker) */
        if (a < 1e-5f) {
            t->a[j] = 0.0f;
            continue;
        }
        for (int i = 0; i < n; i++) {
            const float x = re * c - im * s;
            im = re * s + im * c;
            re = x;
            out[i] += a * hear * im;
            a *= k;
        }
        gg = 1.5f - 0.5f * (re * re + im * im);
        t->re[j] = re * gg;
        t->im[j] = im * gg;
        t->a[j] = a;
        live += a;
        modes++;
    }
    v->scratch[1] = (float)modes;          /* (for cl_cost) */
    for (int i = 0; i < n; i++) {
        float x = out[i];
        if (t->thump > 1e-4f) {            /* the tangent's knock: short and bright */
            const float w = (float)(int32_t)lp_rand(v->rng) * (1.0f / 2147483648.0f);
            t->tz += 0.3f * (w - t->tz);
            x += t->thump * t->tz;
            t->thump *= 0.985f;
        }
        t->dc += 0.002f * (x - t->dc);
        l[i] = fm_tanhf(drive * (x - t->dc)) * gain;   /* (the pickups' and the amp's soft edge) */
    }
    t->dc = fm_flush(t->dc);
    t->tz = fm_flush(t->tz);
    return live > 1e-4f || t->thump > 1e-4f;
}

static int cl_cost(const float *scratch) { return 4 + ((int)scratch[1] + 1) / 2; }   /* (as grand's: a mode a half) */

/* the string across, the tangent under its left end, swinging as it sounds; the two pickups under it apart, the neck
 * one left and the bridge one right, each lit as it is heard (the bridge one hollow when it is turned over), the blend
 * a mark between them; the mute's pad on the string at the right, deeper as the mute comes in */
static void cl_picture(const lp_gfx_t *g, const lp_picture_t *p)
{
    const float h = (float)p->height, cy = h * 0.3f, x0 = 14.0f, len = 212.0f, lv = p->level;
    const float sw = lv * 10.0f * fm_sin_turns((float)p->frame * 0.41f), pu = (float)p->knob[0] / 127.0f;
    const int mute = (int)((float)p->knob[2] * 12.0f / 127.0f), py = (int)cy + 18, nx = 70, bx = 146, pw = 40;
    for (int j = 0; j <= 48; j++) {
        const float u = (float)j / 48.0f;
        g->curve(x0 + len * u, cy + sw * fm_sin_turns(0.5f * u), LP_NOW, j == 0);
    }
    g->rect((int)x0 - 4, (int)cy - 10, 4, 20, 1, LP_DIM);   /* the ends */
    g->rect((int)(x0 + len), (int)cy - 10, 4, 20, 1, LP_DIM);
    g->rect((int)x0 + 4 + (int)(64.0f * (0.02f + 0.13f * (float)p->xknob[0] / 127.0f)), (int)cy + 4, 6, 12, 1,
            p->page == 1 ? LP_NOW : LP_DIM);   /* the tangent, where it strikes */
    g->rect(nx, py, pw, 14, 3, pu < 0.5f ? LP_NOW : LP_DIM);   /* the neck pickup */
    if (p->opt[0]) {                       /* the bridge one turned over: an outline */
        const int c = pu >= 0.5f ? LP_NOW : LP_DIM;
        g->rect(bx, py, pw, 2, 0, c);
        g->rect(bx, py + 12, pw, 2, 0, c);
        g->rect(bx, py, 2, 14, 0, c);
        g->rect(bx + pw - 2, py, 2, 14, 0, c);
    } else
        g->rect(bx, py, pw, 14, 3, pu >= 0.5f ? LP_NOW : LP_DIM);
    g->rect(nx + pw / 2, py + 24, bx - nx, 2, 0, LP_DIM);   /* the blend: neck .. bridge */
    g->rect(nx + pw / 2 + (int)((float)(bx - nx) * pu) - 3, py + 20, 6, 10, 2, LP_NOW);
    if (mute > 0)                          /* the mute's pad, pressing on the string */
        g->rect((int)(x0 + len) - 34, (int)cy - 4 - mute, 18, mute + 4, 2, LP_DIM);
}

const lp_desc_t LP_SYMBOL = {
    .abi = LP_ABI,
    .engine = 0,
    .name = "clav",
    .knob = {{"pickup", 50, LP_PERCENT}, {"bright", 80, LP_PERCENT}, {"mute", 20, LP_PERCENT}, {"decay", 50, LP_PERCENT}},
    .page = "String",
    .xknob = {{"strike", 29, LP_PERCENT}, {"stiff", 30, LP_PERCENT}, {"drive", 30, LP_PERCENT}, {"thump", 20, LP_PERCENT}},
    .opt = {{"phase", 0, LP_SWITCH}},
    .about = "clavichord, like Clavinet",
    .stereo = 0,
    .cost = 12,
    .run = cl_run,
    .cost_of = cl_cost,
    .picture = cl_picture,
    .state = sizeof(cl_t),
};
