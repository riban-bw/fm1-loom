# SPDX-License-Identifier: GPL-3.0-only
# vz's presets (tools/plugin_presets.py packs them into vz.lplug; recipes as tools/presets/lib.py says). knobs: wave
# (by name: 0 sine, 1 .. 5 saw 1 .. saw 5, 6 noise 1, 7 noise 2), mode (by name: 0 mix, 1 ring, 2 phase), depth, ratio (semitones x 127 / 36: 42 an octave, 67 an octave and a fifth, 85 two octaves);
# x = (decay, detune, line B, vel).
from lib import P


def semis(s):
    return round(s * 127 / 36)


# The first: its sound when the engine is chosen
P("vz piano", "keys", "vz", knobs=dict(wave=0, mode=2, depth=96, ratio=semis(12)), volume=106,
  amp=(0, 80, 60, 50), sends=(0, 25), x=(70, 14, 90, 80), genres=("synthpop",))
P("ipd bass", "bass", "vz", knobs=dict(wave=1, mode=2, depth=104, ratio=semis(0)), volume=110,
  amp=(0, 64, 127, 14), x=(80, 0, 0, 60), genres=("house", "dnb"))
P("vz glass", "bell", "vz", knobs=dict(wave=0, mode=1, depth=110, ratio=semis(31)), volume=100,
  amp=(0, 90, 0, 90), sends=(0, 50), x=(40, 30, 80, 90))
P("saw strings", "strings", "vz", knobs=dict(wave=4, mode=0, depth=30, ratio=semis(12)), volume=100,
  amp=(40, 64, 127, 60), sends=(0, 45), x=(0, 60, 127, 20), genres=("synthpop",))
P("ipd lead", "lead", "vz", knobs=dict(wave=3, mode=2, depth=118, ratio=semis(19)), volume=98,
  amp=(0, 64, 127, 20), sends=(0, 20), x=(30, 24, 70, 50), mode="mono", glide=20)
P("ring pad", "pad", "vz", knobs=dict(wave=2, mode=1, depth=100, ratio=semis(7)), volume=104,
  amp=(60, 64, 127, 80), sends=(0, 60), x=(0, 40, 110, 30))
P("breath", "fx", "vz", knobs=dict(wave=7, mode=2, depth=60, ratio=semis(12)), volume=100,
  amp=(30, 64, 127, 60), sends=(0, 60), x=(20, 50, 80, 30))
P("e.organ", "keys", "vz", knobs=dict(wave=0, mode=0, depth=110, ratio=semis(19)), volume=100,
  amp=(0, 64, 127, 10), sends=(0, 20), x=(0, 10, 100, 0))
