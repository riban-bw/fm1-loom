/* SPDX-License-Identifier: MPL-2.0 */
/* an effect plugin tried on the computer (tools/plugin_pack.py compiles this with the plugin's source): a second of
 * sound through it (a chord's short bursts, then silence) with every knob at its default, then at its ends, as a
 * track's slot and as a send (mono in). Writes the default run's wet output, then the same mixed half with the dry
 * (stereo float), to argv[1]; exits 1 on a number that is not one, a level far over full scale, silence at the
 * defaults, or a tail that never ends */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include PLUGIN_SOURCE

#define SECS 4                                   /* each run: 1 s of sound, then silence */
#define TAIL_SECS 30                             /* a tail should be over by then */

static float input(uint32_t i, int side)         /* a chord's bursts (the right a little apart), 1 s, then nothing */
{
    static const float HZ[3] = {220.0f, 277.18f, 329.63f};
    const float t = (float)i / LP_SR, burst = fmodf(t, 0.25f);
    float v = 0.0f;
    if (t >= 1.0f)
        return 0.0f;
    for (int k = 0; k < 3; k++)
        v += sinf(6.2831853f * HZ[k] * (side ? 1.003f : 1.0f) * t);
    return 0.15f * v * expf(-burst * 12.0f);
}

/* a knob's highest value (loomplug.h: names 0..n-1, the rest 0..127; an effect has no switch or semitones) */
static float top(const lp_knob_t *k) { return k->kind == LP_NAMES ? (float)(lp_names_count(k->name) - 1) : 127.0f; }

int main(int argc, char **argv)
{
    const lp_fx_desc_t *d = &LP_SYMBOL;
    FILE *out = argc > 1 ? fopen(argv[1], "wb") : 0;
    float peak = 0.0f;
    int bad = 0;
    if (d->kind != LP_FX) {
        printf("its .kind is not LP_FX\n");
        return 1;
    }
    for (int k = 0; k < 3; k++)
        if (d->knob[k].name && (d->knob[k].kind > LP_NAMES || d->knob[k].kind == LP_SWITCH ||
                                (float)d->knob[k].def > top(&d->knob[k]) ||
                                (d->knob[k].kind == LP_NAMES && lp_names_count(d->knob[k].name) < 1))) {
            printf("knob %d (%s): its kind or default is wrong (an effect's: plain, percent, bipolar or names, its "
                   "default in range)\n", k + 1, d->knob[k].name);
            return 1;
        }
    if (d->mem > LP_FX_MEM_MAX) {
        printf(".mem %u: at most %u bytes\n", (unsigned)d->mem, (unsigned)LP_FX_MEM_MAX);
        return 1;
    }
    for (int set = 0; set < 3; set++)
        for (int send = 0; send < 2; send++) {
            float *mem = calloc(1, d->mem + sizeof(float));
            lp_fx_t f = {{0}, 120.0f, mem};
            double energy = 0.0;
            uint32_t i = 0, quiet = 0;
            int rings = 0;
            for (int k = 0; k < 3; k++)
                f.knob[k] = (set == 0 ? (float)d->knob[k].def : set == 1 ? 0.0f : top(&d->knob[k])) / 127.0f;
            for (; i < (uint32_t)(LP_SR * (SECS + TAIL_SECS)); i += LP_FX_SUB) {
                float l[LP_FX_SUB], r[LP_FX_SUB];
                for (int j = 0; j < LP_FX_SUB; j++) {
                    l[j] = input(i + (uint32_t)j, 0);
                    r[j] = send ? l[j] : input(i + (uint32_t)j, 1);
                }
                rings = d->run(&f, l, r, LP_FX_SUB);
                for (int j = 0; j < LP_FX_SUB; j++) {
                    if (!isfinite(l[j]) || !isfinite(r[j])) {
                        printf("%s, knobs %s: not a number\n", send ? "a send" : "a track", set ? set == 1 ? "at 0" : "full" : "as they come");
                        return 1;
                    }
                    peak = fmaxf(peak, fmaxf(fabsf(l[j]), fabsf(r[j])));
                    energy += (double)(l[j] * l[j] + r[j] * r[j]);
                    quiet = fabsf(l[j]) + fabsf(r[j]) > 1e-5f ? 0 : quiet + 1;
                    if (out && !set && !send && i < (uint32_t)(LP_SR * SECS)) {
                        const float s[2] = {l[j], r[j]};
                        fwrite(s, sizeof s, 1, out);
                    }
                }
                if (i >= (uint32_t)LP_SR * SECS && (!d->tail || !rings) && quiet > (uint32_t)LP_SR / 10)
                    break;                       /* (past the sound, and it says it is done) */
            }
            if (d->tail && rings) {
                printf("%s: its tail still rings after %d s of silence (run() should return 0 once it is quiet)\n",
                       send ? "a send" : "a track", TAIL_SECS);
                bad = 1;
            }
            if (!set && energy <= 1e-6) {
                printf("%s, knobs as they come: silent\n", send ? "a send" : "a track");
                bad = 1;
            }
            free(mem);
        }
    if (out) {                                   /* (then the same, half dry: how a slot at 50 % sounds) */
        float *mem = calloc(1, d->mem + sizeof(float));
        lp_fx_t f = {{(float)d->knob[0].def / 127.0f, (float)d->knob[1].def / 127.0f, (float)d->knob[2].def / 127.0f},
                     120.0f, mem};
        for (uint32_t i = 0; i < (uint32_t)(LP_SR * SECS); i += LP_FX_SUB) {
            float l[LP_FX_SUB], r[LP_FX_SUB];
            for (int j = 0; j < LP_FX_SUB; j++)
                l[j] = input(i + (uint32_t)j, 0), r[j] = input(i + (uint32_t)j, 1);
            d->run(&f, l, r, LP_FX_SUB);
            for (int j = 0; j < LP_FX_SUB; j++) {
                const float s[2] = {0.5f * (l[j] + input(i + (uint32_t)j, 0)), 0.5f * (r[j] + input(i + (uint32_t)j, 1))};
                fwrite(s, sizeof s, 1, out);
            }
        }
        free(mem);
        fclose(out);
    }
    printf("tried    peak %.2f (the input's about 0.45)\n", (double)peak);
    if (peak > 2.0f) {
        printf("far over full scale (about 1)\n");
        bad = 1;
    }
    return bad;
}
