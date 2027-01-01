/* SPDX-License-Identifier: MPL-2.0 */
/* a plugin tried on the computer (tools/plugin_pack.py compiles this with the plugin's source): notes from
 * low to high with every knob at its default, then at its ends. Writes the default notes' samples (stereo
 * float) to argv[1]; exits 1 on silence, a number that is not one, or a level far over full scale */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include PLUGIN_SOURCE

int main(int argc, char **argv)
{
    static const int NOTE[] = {24, 36, 48, 60, 72, 84, 96};
    static float state[LP_STATE_MAX / 4 + 1], scratch[16];
    FILE *out = argc > 1 ? fopen(argv[1], "wb") : 0;
    const lp_desc_t *d = &LP_SYMBOL;
    float peak = 0.0f;
    int bad = 0;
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
                const float top = d->opt[k].kind == LP_SWITCH ? 1.0f : 127.0f;
                v.knob[k] = set == 0 ? (float)d->knob[k].def / 127.0f : set == 1 ? 0.0f : 1.0f;
                v.xknob[k] = set == 0 ? (float)d->xknob[k].def : set == 1 ? 0.0f : 127.0f;
                v.yknob[k] = set == 0 ? (float)d->yknob[k].def : set == 1 ? 0.0f : 127.0f;
                v.opt[k] = set == 0 ? (float)d->opt[k].def : set == 1 ? 0.0f : top;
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
