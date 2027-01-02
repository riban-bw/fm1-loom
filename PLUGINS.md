# Writing an engine or effect plugin

An engine plugin is one `.lplug` file holding a sound engine: its name, knobs, screen picture and code. An effect
plugin is the same for an audio effect (see Effect plugins below). Either is built on its own, without rebuilding the
firmware, and runs on any LOOM-8 firmware with the same plugin interface (`LP_ABI`, now 1). `plugins/grand` (a modal
piano) is a full example; `plugins/template` is the one to copy. `plugins/verb` is an effect; `plugins/echo`, `comp`,
`dist`, `eq`, `flanger` and `filter` are more, and `trio`, `duo`, `tines`, `reeds` and `clav` more engines.

This is for added plugins. The engines and effects listed in `app/plugins.list` (the plugins page's "built in" ones)
are also installable, but they are not plugins of this kind: they are the firmware's own engine code, moved out of
the firmware into their own slots of flash so they can be removed. They call into the firmware directly (its shared
oscillators, filters, tables and sample code) and keep their RAM in it, at addresses fixed when the firmware is linked,
so they only run on the build they came from (BUILDING.md, Engine plugins). An added plugin calls nothing in the
firmware: everything it uses is in `loomplug.h`, so it runs on any firmware with the same interface. Making the
built-in engines plugins of that kind would mean giving each its own copy of what it now shares (more flash for
each) and an interface wide enough for kits, samples and grains.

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

To install, use the command above, or the site's plugins page (`plugins/`) under
Added plugins: a plugin folder in `plugins/` gets an Install button there of its own; any other `.lplug` can be
chosen as a file. Then restart the FM-1: Restart the FM-1 on the page, `loom_plugins.py restart` (or `install
--restart`), or switch it off and on. A restart is refused while the FM-1 plays or has changes not saved. To remove
it: `loom_plugins.py uninstall mysynth`, or Remove on the page. It stops at once.

## The source

The folder and its `.c` file share a name. The file includes `loomplug.h` (`app/dsp/loomplug.h`, the whole interface)
and defines one `lp_desc_t` called `LP_SYMBOL`.

| Field | What it is |
| --- | --- |
| `abi` | `LP_ABI` |
| `engine` | The engine number it would like, 15 to 30, or 0 for any. Only a preference: see Plugin ids |
| `id` | Optional. 0 (the default) makes the id from the name. Projects and presets find the plugin by it |
| `name` | Up to 11 characters, shown as the engine's name |
| `knob[4]` | The engine page's knobs: name, default and how it is shown (see Knobs below). No name, no knob |
| `page`, `xknob[4]` | A second page: its name and knobs. Leave out for none |
| `page3`, `yknob[4]` | A third page, after the second: its name and knobs. Leave out for none (and give a second page first) |
| `opt[4]` | Options in the SEL list of the sound's pages, under "more knobs": a switch (`LP_SWITCH`, 0 off or 1 on, its default too) or an amount like a knob |
| `stereo` | 1 if `run` writes the right channel too |
| `glide` | Bit per engine knob: it moves smoothly rather than in steps |
| `cost`, `cost_of` | A voice's CPU share, against 4 for a plain engine. The firmware uses it to limit voices |
| `state` | Bytes of state a voice needs, up to 3072 (`LP_STATE_MAX`). 0 means 272 |
| `run` | Makes the sound |
| `picture` | Optional: draws the engine's screen |
| `about` | Optional: what it is, up to 31 characters ("a modal concert grand piano"), shown on the plugins page |

### Knobs

Each knob is `{name, default, kind}`. The kind says what the knob holds and how the FM-1 shows it:

| Kind | Holds | Shown as |
| --- | --- | --- |
| `LP_PLAIN` | 0 to 127 | the number |
| `LP_PERCENT` | 0 to 127 | 0 to 100 % |
| `LP_BIPOLAR` | 0 to 127, 64 the middle | -64 to +63 |
| `LP_SWITCH` | 0 or 1 (for an option) | off, on |
| `LP_NAMES` | a name's index, 0 to n - 1 (up to 32 names) | the name: one click of the knob a name |
| `LP_SEMITONES` | 40 to 88, 64 the middle | -24 st to +24 st |

A names knob's names follow its own name in the same string, each ended by `\0`; the compiler ends the last:

```c
.knob = {{"wave\0triangle\0saw\0square\0", 1, LP_NAMES}, ...}          /* three names; default saw */
.knob = {{"16'" "\0" "0\0" "1\0" "2\0", 0, LP_NAMES}, ...}               /* digits: a string each */
```

Keep each name short enough to show under a knob (about 8 letters). A name that starts with a digit must start a
string of its own (`"\0" "1/8\0"`, not `"\01/8\0"`): C reads `\0` and the digits after it as one octal
character. `tools/plugin_pack.py` checks that every kind is one of these, that a names knob has names and that each
default is in its knob's range.

In `run`, `knob[k]` is the value divided by 127 for every kind, and `xknob`, `yknob` and `opt` are the value itself.
`lp_index(v->knob[k])` gives a names knob's index back and `lp_semitones(v->knob[k])` a semitones knob's interval; on
the other pages, round the value. The track's LFO can still move an engine page knob between its names or past a
semitones knob's ends, so keep the index in range. In `picture`, `p->knob[k]` is the
value itself on every page.

### run

`int run(const lp_voice_t *v, float *l, float *r, int n)` writes `n` samples (at most 16) of one voice, about -1 to 1,
at 44.1 kHz. The firmware applies the envelopes, filter, level and effects afterwards. Return 0 when the voice has died
away (a struck sound), or 1 to go on until the envelope ends.

`v` holds the pitch in Hz (with glide, bend and vibrato), the velocity, the note number, the knobs (`knob` 0 to 1,
after LFOs and locks; `xknob`, `yknob` and `opt` 0 to 127, a switch 0 or 1), and:

- `state`: the voice's own bytes (272, or what `.state` asks for), zeroed when the voice takes your engine up. Keep
  phases, filters and delay lines here.
- `scratch`: 16 floats, zeroed likewise. `scratch[0]` is set at every note on, so a struck engine can strike
  again and then set it back to 0: to 2 when no other key of the track is held (the first note of a chord or a
  phrase, for something single-triggered such as tonewheel's percussion), else to 1.
- `rng`: for `lp_rand(v->rng)`, noise.

### How many voices

The engines that keep a voice's state outside the voice (cane, tulle, lace, acid and every added plugin) share one
block of RAM, divided when the FM-1 starts among the ones installed (`sl_plan` in `app/dsp/synth.c`). Each gets slots
for five voices of its own when there is room, then more, a slot each in turn, up to 16. If there is not room for that,
a plugin with 272 bytes or less shares lace's slots and a bigger one shares cane's, five voices between them.

- With every engine installed there is no room to spare: an added plugin shares lace's five voices (or cane's).
- Uninstall braids (cane and voile) and lace and each plugin get their own 16.
- Tulle and acid keep theirs as they are (40 grains, two 303s), and leave their RAM to the others when uninstalled.

The track's own limit (6 voices) and the CPU limit still apply.

### picture

`void picture(const lp_gfx_t *g, const lp_picture_t *p)` draws with `g->line`, `g->dot`, `g->rect` and `g->curve`, in
two colours (`LP_NOW`, `LP_DIM`), on an area 240 wide and `p->height` high under the engine's name, (0, 0) at its top
left. Keep clear of its top right corner, where the track's name goes. `p` has the knobs (all three pages' and the
options), the level, a frame count for movement, and `page`, the page shown (0 the engine page, 1 the second, 2 the
third): light what that page's knobs move, as tonewheel and pipes do. All three pages show it.

### How many knobs

A track keeps a fixed set of bytes for its sound, saved in projects and presets by their place. An engine has the
engine page's four and the second page's four of its own; an added plugin also gets eight that only other engines'
own pages use (knit's Mod page and rayon's Ops page): its third page and its four options. So a plugin has at most
twelve knobs on three pages and four options. More would need more bytes in every track and a new project format.

### Plugin ids

Every plugin has a 28-bit id. By default `plugin_pack.py` makes it from the name (a CRC), so two plugins with
different names never clash; `.id` sets one. Keep the id once people use your plugin: a project or preset made with
it finds it by that id. So keep the name too, or to rename a plugin, set `.id` to the old name's
(`python3 tools/plugin_pack.py --id oldname` prints it). A plugin with the same id is the same plugin: installing it
replaces the one that is there.

The FM-1 has sixteen engine numbers for added plugins, 15 to 30, so up to sixteen added engines can be installed at
once; in practice the flash runs out first (see Space). It gives them out each time it starts: each
plugin gets the number it asks for in `.engine` if no other has it, else the first free one. When two ask for the
same number, the lower id gets it. So which number a plugin has does not matter, and it can change when you install
or remove others.

A track keeps its plugin's id in its sound, with the knobs: in four bytes only knit uses (osc 2's fine, wave and
shape, and analog), which a plugin never has. It goes into projects, user presets and copies with the sound. When a
project or preset is opened, each track goes to whatever number its plugin has now. If the plugin is not installed,
the track goes to a free number and stays silent with its settings kept, so it plays again once you install the
plugin. If all sixteen numbers are taken by other plugins, it stays silent on its old number and its knobs show `-`.
A track on an added engine's number with no id (one saved before plugins had ids) plays nothing.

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

## Effect plugins

An effect plugin defines one `lp_fx_desc_t` called `LP_SYMBOL` instead (`plugin_pack.py` tells them apart by that):

| Field | What it is |
| --- | --- |
| `abi`, `kind` | `LP_ABI` and `LP_FX` |
| `id`, `name` | As an engine's (the name up to 11 characters, shown in the effect list) |
| `knob[3]` | The slot's three knobs: name, default and how it is shown (`LP_PLAIN`, `LP_PERCENT`, `LP_BIPOLAR` or `LP_NAMES`, as an engine's). The fourth is the slot's mix. `f->knob[k]` is the value divided by 127: `lp_index()` gives a names knob's index |
| `group` | Where it is listed: `LP_DIRT` (distortion), `LP_COLOR` (tone: filters, EQ, dynamics), `LP_MOVEMENT` (modulation) or `LP_SPACE` (delays, reverbs) |
| `mix` | The mix it starts with on a track's slot, 0 to 127 (on a send it is always all wet) |
| `tail` | 1 if it keeps sounding after its input stops (a reverb, a delay) |
| `mem` | Bytes of memory it needs, up to 64 KB (`LP_FX_MEM_MAX`); it comes from the effects' pool, in 2 KB blocks |
| `run` | Makes the sound |
| `about` | Optional: what it does, up to 31 characters ("a simple, light reverb"), shown under its name on the effect's page and on the plugins page. Left out: "an added effect" |

`int run(const lp_fx_t *f, float *l, float *r, int n)` works in place on `n` samples (at most 32) of both channels.
`f` holds the knobs (0 to 1), the tempo and `mem`, zeroed when the effect is chosen. Return 1 while it still sounds
with no input (its tail), 0 once it is quiet: the firmware stops running a silent track's slot once it returns 0.
The firmware mixes the dry sound back on a track's slot; on a send the return is the effect alone.

`plugin_pack.py` runs it on a chord and then silence, at the default knobs, all at 0 and all at full, on a track and on
a send. It stops on a value that is not a number, a level over twice full scale, silence at the defaults or a tail that
never ends. `--wav` saves it. An effect brings no presets and has no picture.

Installed, it appears in every slot's effect list in its group, after the firmware's own, and is saved in projects by
its id in the slot's four extra bytes (which the firmware's own effects use for their modes; an added effect has no
extras). Up to sixteen added effects can be installed at once, apart from the engines. A slot whose effect is not
installed keeps its settings and lets the sound through; on a send it is silent.

The firmware's own effects are plugins too: dirt (drive, rat, fold, crush, ring, tilt, tape, sampler, lofi), motion
(tremolo, gate, phaser, univibe, chorus, juno, autowah), delay, and reverb (reverb, rumble). Uninstall one and its
effects leave the lists, and slots that use them play dry.

## Rules

- **No RAM of your own.** No writable `static` or global variables: use `state` and `scratch`. `const` tables are fine.
  The build refuses the plugin otherwise.
- **No calls into the firmware or a C library.** The maths in `fastmath.h` (`fm_sin_turns`, `fm_expf`, `fm_sqrtf` and
  so on) is inline and fine. `sinf`, `memcpy` or `memset` will not link. The compiler can turn a large loop into a
  `memset`; if the link reports it missing, make the loop's work less uniform or keep arrays small.
- **Keep `run` fast, and its stack small** (no array over 128 bytes). It runs in the audio path, from flash.
- **Keep it small.** A plugin takes its own size of flash, in one piece, on a 64-byte boundary.

## Space

All plugins live in one area of 140 KB between the firmware and the sample bank; the sample bank keeps its 200 KB.
The firmware's own plugins are packed at its start (110.8 KB with all of them, the effects' 32 KB included). Added plugins go anywhere else, on 64-byte
boundaries, sharing flash sectors with each other and with the firmware's: so a plugin takes its own size, not whole
4 KB sectors. With everything installed there are about 29 KB for added plugins (grand is 8.4 KB with its presets;
tonewheel, pipes, vz, trio, duo, tines, reeds and clav 3 to 4 KB each; the effects 0.7 to 1.6 KB).

What limits how many plugins you can install is what they use, not a count:

- **Flash.** A plugin needs room in the area, in one piece. Uninstall firmware plugins you don't use to make more.
- **Voice RAM.** An engine whose voices keep state plays from the voice slots, one RAM arena shared out each time the
  FM-1 starts by what is installed. The first four such added engines get a pool of their own when it fits; the
  others share lace's or cane's. The more engines share a pool, the fewer voices each can have sounding at once.
- **Effect RAM.** An effect takes its `.mem` from the effects' pool when a slot uses it; a slot that finds no room
  shows "no memory".
- **CPU.** An engine or effect costs time only while it plays, so installing one costs none.

The firmware keeps places for sixteen added engines and sixteen added effects. Each place costs 4 bytes of RAM for the
plugin's description and 4 bytes to find it in the flash; its id and presets are read from its header in the flash.
The texts of the plugins on screen (knob names, a names knob's values) have codes lent to them as they are shown, six
engines' and seven effects' at once; more than that on one screen would show another's names.

Uninstalling clears a bit in the plugin's header instead of erasing it. The engine stops at once, and a firmware
plugin comes back with no erase while its bytes are still there. A firmware update puts back the firmware's plugins
its package lists, except those you uninstalled: the FM-1 keeps a record of them in the area's last 64 bytes, which an
update never writes, and uninstalls them again when it starts. Installing one clears its mark. Its space is reused when another plugin needs it:
the installers erase a sector only when no installed plugin has bytes in it, and write only where the flash is erased.
Uninstall kit (33 KB) and the space is there for added plugins.

The installers put added plugins at the top first, above what a firmware update rewrites, so they normally survive
one. One that had to go lower, in space a firmware plugin left, is overwritten by the next update: add it again. A
firmware plugin cannot be installed again while an added one is in its space; a firmware plugin that shares a sector
with it is written again beside it.

### How the file holds the code

A plugin runs in place from the flash, so its code must be linked for where it goes. The `.lplug` holds one image,
linked for the area's start, and a list of the words in it that hold an address of its own (`relocs.bin`). The installer
adds the distance to each of them, and to the header's `at` and `desc`, and works out the header's CRC again.
`plugin_pack.py` checks the list by linking the plugin at three other places and comparing them byte for byte. A kind of
reference it does not know stops the build.

## Safety

A plugin is native code with the run of the FM-1. Only install ones you trust. One that crashes when you play it can
still be removed with the plugins page or `loom_plugins.py uninstall`.

## Changing the interface

Anything a built plugin depends on is part of the interface: the structs and constants in `loomplug.h`, what the
firmware does with them, the flash header, the file's layout, the relocations and the presets' layout (the parameters' numbers in it are synth.h's `TP_*`,
which projects save by number too, so they never move). Change one and raise `LP_ABI` (and `ABI` in `tools/plugin_pack.py`);
every plugin must then be built again.
