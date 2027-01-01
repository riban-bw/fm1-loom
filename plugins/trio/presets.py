# SPDX-License-Identifier: MPL-2.0
# trio's presets (tools/plugin_presets.py packs them into trio.lplug; recipes as tools/presets/lib.py says). knobs:
# wave (0 triangle, 22 sharktooth, 44 saw, 64 square, 85 wide pulse, 107 narrow pulse), detune, interval (osc 3's:
# semis()), drive; x = (osc 1, osc 2, osc 3, noise)'s levels. Its sound is the track's ladder filter's and its envelope's.
from lib import P


def semis(s):
    return round(64 + s * 63 / 24)


TRI, SHARK, SAW, SQUARE, WIDE, NARROW = 0, 22, 44, 64, 85, 107

# The first: its sound when the engine is chosen
P("trio bass", "bass", "trio", knobs=dict(wave=SAW, detune=25, interval=semis(-12), drive=60), volume=104,
  mode="legato", amp=(0, 70, 120, 30), fenv=(0, 74, 30, 50), filter=("ladder", 52, 40, 92, 40),
  x=(127, 110, 90, 0), genres=("funk", "synthpop"))
P("fat lead", "lead", "trio", knobs=dict(wave=SAW, detune=40, interval=semis(12), drive=80), volume=96,
  mode="legato", glide=24, amp=(0, 70, 127, 40), fenv=(0, 80, 60, 60), filter=("ladder", 70, 50, 80, 64),
  sends=(20, 25), x=(127, 120, 100, 0), lfo=("wobble", 92, 74, 64, 60, 0), genres=("synthpop",))
P("thump", "bass", "trio", knobs=dict(wave=SQUARE, detune=10, interval=semis(-12), drive=50), volume=108,
  mode="mono", amp=(0, 76, 0, 60), fenv=(0, 66, 0, 50), filter=("ladder", 44, 30, 100, 40),
  x=(127, 0, 100, 0), genres=("house", "funk"))
P("sub", "bass", "trio", knobs=dict(wave=TRI, detune=0, interval=semis(0), drive=30), volume=112,
  mode="legato", amp=(0, 70, 127, 30), filter=("ladder", 60, 0, 64, 40), x=(127, 0, 0, 0), genres=("dnb", "house"))
P("trio brass", "brass", "trio", knobs=dict(wave=SHARK, detune=35, interval=semis(0), drive=70), volume=100,
  mode="mono", amp=(40, 70, 110, 50), fenv=(60, 84, 70, 60), filter=("ladder", 56, 20, 96, 64),
  sends=(0, 30), x=(127, 120, 110, 0))
P("whistle", "lead", "trio", knobs=dict(wave=TRI, detune=0, interval=semis(0), drive=20), volume=100,
  mode="legato", glide=30, amp=(40, 70, 127, 60), filter=("ladder", 76, 30, 64, 64), sends=(30, 40),
  x=(127, 0, 0, 24), lfo=("wobble", 88, 76, 64, 80, 0))
P("resonator", "fx", "trio", knobs=dict(wave=NARROW, detune=60, interval=semis(7), drive=90), volume=92,
  mode="mono", amp=(0, 80, 90, 60), fenv=(0, 96, 0, 80), filter=("ladder", 40, 110, 110, 64),
  sends=(40, 30), x=(110, 110, 110, 30))
