/* SPDX-License-Identifier: MPL-2.0 */
/* Engine and effect plugins. Each engine's (or group of effects') code and constants are placed in a section of their own, which the
 * plugin build (tools/plugins.py) links into a flash area outside the firmware. RAM (.data, .bss)
 * stays in the firmware. Without LOOM_PLUGINS (host, emulator, card build) these expand to nothing. */
#pragma once
#include <stdint.h>

/* the plugins, in the order of tools/plugin_build.py's NAMES (saved in each plugin's header) */
enum { PL_KNIT, PL_RAYON, PL_JACQUARD, PL_BELLOWS, PL_BRAIDS, PL_SAMPLE, PL_TULLE, PL_LACE, PL_TARTAN,
       PL_ACID, PL_KIT, PL_DIRT, PL_MOTION, PL_DELAY, PL_REVERB, NPLUG };   /* (the effects since 2027-01: dsp/efx.h
                                                                            * efx_plug) */
/* bit k: plugin k is installed (synth.c; all set unless plugins.c's scan of the flash says otherwise) */
extern volatile uint32_t synth_plugins;
static inline int plug_has(int k) { return (int)(synth_plugins >> k & 1u); }

#if defined(LOOM_PLUGINS) && LOOM_PLUGINS && !defined(PLAT_HOST)
#define PLUG_PRAGMA(x) _Pragma(#x)
#define PLUG_KNIT     PLUG_PRAGMA(clang section text=".plug.knit.text" rodata=".plug.knit.rodata")
#define PLUG_RAYON    PLUG_PRAGMA(clang section text=".plug.rayon.text" rodata=".plug.rayon.rodata")
#define PLUG_JACQUARD PLUG_PRAGMA(clang section text=".plug.jacquard.text" rodata=".plug.jacquard.rodata")
#define PLUG_BELLOWS  PLUG_PRAGMA(clang section text=".plug.bellows.text" rodata=".plug.bellows.rodata")
#define PLUG_BRAIDS   PLUG_PRAGMA(clang section text=".plug.braids.text" rodata=".plug.braids.rodata")
#define PLUG_SAMPLE   PLUG_PRAGMA(clang section text=".plug.sample.text" rodata=".plug.sample.rodata")
#define PLUG_TULLE    PLUG_PRAGMA(clang section text=".plug.tulle.text" rodata=".plug.tulle.rodata")
#define PLUG_LACE     PLUG_PRAGMA(clang section text=".plug.lace.text" rodata=".plug.lace.rodata")
#define PLUG_TARTAN   PLUG_PRAGMA(clang section text=".plug.tartan.text" rodata=".plug.tartan.rodata")
#define PLUG_ACID     PLUG_PRAGMA(clang section text=".plug.acid.text" rodata=".plug.acid.rodata")
#define PLUG_KIT      PLUG_PRAGMA(clang section text=".plug.kit.text" rodata=".plug.kit.rodata")
#define PLUG_DIRT     PLUG_PRAGMA(clang section text=".plug.dirt.text" rodata=".plug.dirt.rodata")
#define PLUG_MOTION   PLUG_PRAGMA(clang section text=".plug.motion.text" rodata=".plug.motion.rodata")
#define PLUG_DELAY    PLUG_PRAGMA(clang section text=".plug.delay.text" rodata=".plug.delay.rodata")
#define PLUG_REVERB   PLUG_PRAGMA(clang section text=".plug.reverb.text" rodata=".plug.reverb.rodata")
#define PLUG_END      PLUG_PRAGMA(clang section text="" rodata="")
#else
#define PLUG_KNIT
#define PLUG_RAYON
#define PLUG_JACQUARD
#define PLUG_BELLOWS
#define PLUG_BRAIDS
#define PLUG_SAMPLE
#define PLUG_TULLE
#define PLUG_LACE
#define PLUG_TARTAN
#define PLUG_ACID
#define PLUG_KIT
#define PLUG_DIRT
#define PLUG_MOTION
#define PLUG_DELAY
#define PLUG_REVERB
#define PLUG_END
#endif
