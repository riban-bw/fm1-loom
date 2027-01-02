/* SPDX-License-Identifier: MPL-2.0 */
/* a plugin tried on the computer (tools/plugin_pack.py compiles this with the plugin's source): notes from
 * low to high with every knob at its default, then at its ends. Writes the default notes' samples (stereo
 * float) to argv[1]; exits 1 on silence, a number that is not one, or a level far over full scale */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include PLUGIN_SOURCE

/* a knob's lowest and highest values, as the FM-1 gives them (loomplug.h: a switch 0..1, names 0..n-1, semitones 64 +-
 * LP_SEMI_RANGE, the rest 0..127) */
static float lo_of(const lp_knob_t *k) { return k->kind == LP_SEMITONES ? 64.0f - LP_SEMI_RANGE : 0.0f; }
static float hi_of(const lp_knob_t *k)
{
    return k->kind == LP_SWITCH ? 1.0f : k->kind == LP_SEMITONES ? 64.0f + LP_SEMI_RANGE
         : k->kind == LP_NAMES ? (float)(lp_names_count(k->name) - 1) : 127.0f;
}
/* its value in set 0 (its default), 1 (its lowest), 2 (its highest) */
static float at(const lp_knob_t *k, int set) { return set == 0 ? (float)k->def : set == 1 ? lo_of(k) : hi_of(k); }
/* each knob's kind one of loomplug.h's, a names knob with names, a default in its range */
static int knobs_ok(const lp_knob_t *row, int n, const char *page)
{
    int ok = 1;
    for (int k = 0; k < n; k++) {
        const lp_knob_t *a = &row[k];
        if (!a->name)
            continue;
        if (a->kind > LP_SEMITONES || (a->kind == LP_NAMES && lp_names_count(a->name) < 1) ||
            (float)a->def < lo_of(a) || (float)a->def > hi_of(a)) {
            printf("%s knob %d (%s): its kind or default is wrong (a names knob needs names; its default a name's "
                   "index, a semitones one's 64 +- %d)\n", page, k + 1, a->name, LP_SEMI_RANGE);
            ok = 0;
        }
    }
    return ok;
}

int main(int argc, char **argv)
{
    static const int NOTE[] = {24, 36, 48, 60, 72, 84, 96};
    static float state[LP_STATE_MAX / 4 + 1], scratch[16];
    FILE *out = argc > 1 ? fopen(argv[1], "wb") : 0;
    const lp_desc_t *d = &LP_SYMBOL;
    float peak = 0.0f;
    int bad = !knobs_ok(d->knob, 4, "engine page") | !knobs_ok(d->xknob, 4, "second page") |
              !knobs_ok(d->yknob, 4, "third page") | !knobs_ok(d->opt, 4, "option");
    for (int set = 0; set < 3; set++)
        for (unsigned n = 0; n < sizeof NOTE / sizeof NOTE[0]; n++) {
            uint32_t rng = 1u + n;
            float l[LP_SUB], r[LP_SUB], energy = 0.0f;
            lp_voice_t v = {440.0f * powf(2.0f, (float)(NOTE[n] - 69) / 12.0f), 0.8f, {0}, {0}, {0}, {0}, state, scratch,
                            &rng, NOTE[n]};
            memset(state, 0, sizeof state);
            memset(scratch, 0, sizeof scratch);
            scratch[0] = 1.0f;
            for (int k = 0; k < 4; k++) {
                v.knob[k] = at(&d->knob[k], set) / 127.0f;
                v.xknob[k] = at(&d->xknob[k], set);
                v.yknob[k] = at(&d->yknob[k], set);
                v.opt[k] = at(&d->opt[k], set);
            }
            for (int b = 0; b < (int)LP_SR / LP_SUB; b++) {
                int alive;
                memset(l, 0, sizeof l);
                memset(r, 0, sizeof r);
                alive = d->run(&v, l, r, LP_SUB);
                for (int i = 0; i < LP_SUB; i++) {
                    float s[2] = {l[i], d->stereo ? r[i] : l[i]};
                    if (!isfinite(s[0]) || !isfinite(s[1])) {
                        printf("note %d: not a number\n", NOTE[n]);
                        return 1;
                    }
                    peak = fmaxf(peak, fmaxf(fabsf(s[0]), fabsf(s[1])));
                    energy += s[0] * s[0] + s[1] * s[1];
                    if (out && !set)
                        fwrite(s, sizeof s, 1, out);
                }
                if (!alive)
                    break;
            }
            if (!set && energy <= 0.0f) {
                printf("note %d: silent\n", NOTE[n]);
                bad = 1;
            }
        }
    if (out)
        fclose(out);
    printf("tried    peak %.2f\n", (double)peak);
    if (peak > 2.0f) {
        printf("far over full scale (about 1)\n");
        bad = 1;
    }
    return bad;
}
