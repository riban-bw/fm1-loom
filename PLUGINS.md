# Writing an engine plugin

An engine plugin is one `.lplug` file holding a sound engine: its name, knobs, screen picture and code. It is built on
its own, without rebuilding the firmware, and it runs on any LOOM-8 firmware with the same plugin interface
(`LP_ABI`, now 1). `plugins/grand` (a modal piano) is a full example; `plugins/template` is the one to copy.

This is for added plugins. The engines listed in `app/plugins.list` are also installable, but they are linked with the
firmware and only run on the build they came from (BUILDING.md, Engine plugins).

## Quick start

You need the open toolchain that `./build.sh` uses, a C compiler on your computer, and the `base` submodule.

```
cp -r plugins/template plugins/mysynth
mv plugins/mysynth/template.c plugins/mysynth/mysynth.c
# edit mysynth.c: at least .name and .engine
python3 tools/plugin_pack.py plugins/mysynth --wav mysynth.wav
python3 tools/loom_plugins.py install app/build/mysynth.lplug
```

`plugin_pack.py` first compiles the plugin for your computer and plays notes from low to high, with the knobs at their
defaults, all at 0 and all at full. It stops on silence, a value that is not a number or a level far over full scale.
`--wav` saves the default notes so you can listen. Then it builds `app/build/mysynth.lplug`.

To install, use the command above, or the plugins page (`app/build/plugins.html`, or `plugins/` on the site) under
Added plugins: a plugin folder in `plugins/` gets an Install button there of its own; any other `.lplug` can be chosen as a file. Then switch the FM-1 off and on. To remove it: `loom_plugins.py uninstall mysynth`, or Remove on the
page. It stops at once.

## The source

The folder and its `.c` file share a name. The file includes `loomplug.h` (`app/dsp/loomplug.h`, the whole interface)
and defines one `lp_desc_t` called `LP_SYMBOL`.

| Field | What it is |
| --- | --- |
| `abi` | `LP_ABI` |
| `engine` | The engine's number, 15 to 18. Projects and presets save it, so never change it once people use your plugin. 15 is grand's |
| `name` | Up to 11 characters, shown as the engine's name |
| `knob[4]` | The engine page's knobs: name, default (0 to 127) and how it is shown (`LP_PLAIN`, `LP_PERCENT`, `LP_BIPOLAR`). No name, no knob |
| `page`, `xknob[4]` | A second page: its name and knobs. Leave out for none |
| `stereo` | 1 if `run` writes the right channel too |
| `glide` | Bit per engine knob: it moves smoothly rather than in steps |
| `cost`, `cost_of` | A voice's CPU share, against 4 for a plain engine. The firmware uses it to limit voices |
| `run` | Makes the sound |
| `picture` | Optional: draws the engine's screen |

### run

`int run(const lp_voice_t *v, float *l, float *r, int n)` writes `n` samples (at most 16) of one voice, about -1 to 1,
at 44.1 kHz. The firmware applies the envelopes, filter, level and effects afterwards. Return 0 when the voice has died
away (a struck sound), or 1 to go on until the envelope ends.

`v` holds the pitch in Hz (with glide, bend and vibrato), the velocity, the note number, the knobs, and:

- `state`: 272 bytes of the voice's own, zeroed when the voice takes your engine up. Keep phases and filters here.
- `scratch`: 16 floats, zeroed likewise. `scratch[0]` is set to 1 at every note on, so a struck engine can strike
  again and then set it back to 0.
- `rng`: for `lp_rand(v->rng)`, noise.

At most five voices of added plugins and lace together sound at once: they share the state slots.

### picture

`void picture(const lp_gfx_t *g, const lp_picture_t *p)` draws with `g->line`, `g->dot`, `g->rect` and `g->curve`, in
two colours (`LP_NOW`, `LP_DIM`), on an area 240 wide and `p->height` high. `p` has the knobs, the level and a frame
count for movement.

## Presets

A plugin can bring up to 8 presets. Put them in `presets.py` beside the source, written as the factory presets are
(`tools/presets/lib.py` says how), the engine by the plugin's name and its knobs by the names in `.knob`:

```
from lib import P
P("grand hall", "pad", "grand", knobs=dict(bright=58, damp=40, hardness=60, width=100), volume=104,
  amp=(0, 64, 127, 90), sends=(0, 30), x=(6, 64, 64, 40))
```

`plugin_pack.py` packs them into the file after the code (`tools/plugin_presets.py`; the layout is in `loomplug.h`). Once
the plugin is installed they come after the factory presets, by role as theirs do, and the first is the engine's
sound when it is chosen. Each preset is a whole sound (about 100 bytes): count them in the plugin's size.

## Rules

- **No RAM of your own.** No writable `static` or global variables: use `state` and `scratch`. `const` tables are fine.
  The build refuses the plugin otherwise.
- **No calls into the firmware or a C library.** The maths in `fastmath.h` (`fm_sin_turns`, `fm_expf`, `fm_sqrtf` and
  so on) is inline and fine. `sinf`, `memcpy` or `memset` will not link. The compiler can turn a large loop into a
  `memset`; if the link reports it missing, make the loop's work less uniform or keep arrays small.
- **Keep `run` fast, and its stack small** (no array over 128 bytes). It runs in the audio path, from flash.
- **Keep it small.** A plugin takes whole 4 KB sectors, in one piece.

## Space

Added plugins go into free sectors between the firmware and the sample bank; the sample bank keeps its 200 KB. With
all the firmware's own plugins installed there are 12 KB free: enough for grand (12 KB with its presets), or three
small plugins (4 KB each).
Uninstalling a firmware plugin frees more: kit is 36 KB. A firmware plugin cannot be installed again while an added one
is in its space.

The installers fill free space from the top, so added plugins normally survive a firmware update. An update that needs
their sectors overwrites them; add them again.

## Safety

A plugin is native code with the run of the FM-1. Only install ones you trust. One that crashes when you play it can
still be removed with the plugins page or `loom_plugins.py uninstall`.

## Changing the interface

Anything a built plugin depends on is part of the interface: the structs and constants in `loomplug.h`, what the
firmware does with them, the flash header and the presets' layout (the parameters' numbers in it are synth.h's `TP_*`,
which projects save by number too, so they never move). Change one and raise `LP_ABI` (and `ABI` in `tools/plugin_pack.py`);
every plugin must then be built again.
