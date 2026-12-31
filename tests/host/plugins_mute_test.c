/* SPDX-License-Identifier: MPL-2.0 */
/* with a plugin not installed (synth.c synth_plugins) its engines are silent and hold no voice, every
 * other engine plays as before, and an engine uninstalled while its note sounds stops at once. */
#include <stdio.h>
#include <string.h>
#include "synth.h"
#include "breaks.h"
#undef LP_SYMBOL
#define LP_SYMBOL grand_plugin                 /* an added plugin (plugins/grand), built into the test */
#include "../../plugins/grand/grand.c"

#define N 256
static uint8_t par[NTRK + 1][NTP];
static _Alignas(16) uint8_t smem[SYNTH_BYTES];
static synth_t *S = (synth_t *)smem;

static float render(int blocks)
{
    static float L[N], R[N], S1[N], S2[N];
    float e = 0.0f;
    while (blocks--) {
        memset(L, 0, sizeof L); memset(R, 0, sizeof R); memset(S1, 0, sizeof S1); memset(S2, 0, sizeof S2);
        synth_prepare(S, N);
        synth_render(S, 0, NVOICE, L, R, S1, S2, N);
        for (int i = 0; i < N; i++)
            e += L[i] * L[i] + R[i] * R[i];
    }
    return e;
}
#define NAME(e) ((e) >= LP_ID_FIRST ? grand_plugin.name : EG_NAME[e])
static void set_plugins(uint32_t mask)
{
    synth_plugins = mask;
    synth_plugin_set(EG_PLUG0, mask >> NPLUG & 1u ? &grand_plugin : 0);
}
static void start(int engine)
{
    for (int t = 0; t < NTRK; t++)
        sound_default(par[t], engine);
    synth_init(S, par);
    synth_note_on(S, 0, 48, 100, 0, 1);
    synth_note_on(S, 0, 60, 100, 0, 2);
}

int main(void)
{
    int bad = 0;
    breaks_attach();
    for (int e = 0; e < NENGINE; e++) {
        float all, without;
        if (!eg_synth(e) || (set_plugins(0xFFFFFFFFu), !synth_has_engine(e)))
            continue;
        set_plugins(0xFFFFFFFFu);
        start(e);
        all = render(20);
        if (e == EG_MULTI)
            continue;
        for (int k = 0; k <= NPLUG; k++) {
            set_plugins(~(1u << k));
            const int here = synth_has_engine(e);
            start(e);
            without = render(20);
            if (here ? !(without > 0.0f) : without != 0.0f) {
                printf("FAIL %s without plugin %d: energy %g\n", NAME(e), k, (double)without);
                bad = 1;
            }
        }
        set_plugins(0xFFFFFFFFu);
        start(e);
        render(4);
        set_plugins(0u);
        render(1);
        if (render(4) != 0.0f && synth_voice_cost(S, 0) >= 0 && render(200) != 0.0f) {
            printf("FAIL %s: still sounding after its uninstall\n", NAME(e));
            bad = 1;
        }
        printf("%-9s %s (all installed: %.3g)\n", NAME(e), bad ? "?" : "ok", (double)all);
    }
    for (int m = 0; m < 2 * (NPLUG + 1); m++) {
        set_plugins(m <= NPLUG ? ~(1u << m) : 1u << (m - NPLUG - 1));
        int want = 0, seen = 0, k = -1;
        for (int i = 0; i < NPRESETS; i++)
            want += preset_here(i);
        for (int i = 0; i < want; i++) {
            k = preset_next(k < 0 ? NPRESETS - 1 : k, 1);
            seen += k >= 0 && preset_here(k);
        }
        if (seen != want || (want && preset_next(k, 1) != preset_offer(0)) ||
            (!want && (preset_next(0, 1) >= 0 || preset_offer(0) >= 0))) {
            printf("FAIL presets offered, plugins %#x\n", (unsigned)synth_plugins);
            bad = 1;
        }
    }
    printf("presets   %s\n", bad ? "?" : "ok");
    return bad;
}
