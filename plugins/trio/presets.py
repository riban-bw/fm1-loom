# SPDX-License-Identifier: MPL-2.0
# trio's presets (tools/plugin_presets.py packs them into trio.lplug; recipes as tools/presets/lib.py says). knobs:
# wave 1, wave 2, wave 3 (each a name: TRI .. NARROW below), drive; x = (osc 1, osc 2, osc 3, noise)'s levels;
# y = the Tune page's (detune, pitch 2, pitch 3 (in semitones: semis()), drift); opt = (sync, pink noise). Its sound
# is the track's ladder filter's and its envelope's.
from lib import P


def semis(s):
    return 64 + s


TRI, SHARK, SAW, SQUARE, WIDE, NARROW = range(6)


def waves(a, b, c, drive):
    return {"wave 1": a, "wave 2": b, "wave 3": c, "drive": drive}


def tune(detune, p2=0, p3=0, drift=40):
    return (detune, semis(p2), semis(p3), drift)


# The first: its sound when the engine is chosen
P("trio bass", "bass", "trio", knobs=waves(SAW, SAW, SQUARE, 60), y=tune(25, 0, -12), volume=104,
  mode="legato", amp=(0, 70, 120, 30), fenv=(0, 74, 30, 50), filter=("ladder", 52, 40, 92, 40),
  x=(127, 110, 90, 0), genres=("funk", "synthpop"))
P("fat lead", "lead", "trio", knobs=waves(SAW, SAW, SHARK, 80), y=tune(40, 0, 12, 50), volume=96,
  mode="legato", glide=24, amp=(0, 70, 127, 40), fenv=(0, 80, 60, 60), filter=("ladder", 70, 50, 80, 64),
  sends=(20, 25), x=(127, 120, 100, 0), lfo=("wobble", 92, 74, 64, 60, 0), genres=("synthpop",))
P("thump", "bass", "trio", knobs=waves(SQUARE, SQUARE, TRI, 50), y=tune(10, 0, -12), volume=108,
  mode="mono", amp=(0, 76, 0, 60), fenv=(0, 66, 0, 50), filter=("ladder", 44, 30, 100, 40),
  x=(127, 0, 100, 0), genres=("house", "funk"))
P("sub", "bass", "trio", knobs=waves(TRI, TRI, TRI, 30), y=tune(0, drift=20), volume=112,
  mode="legato", amp=(0, 70, 127, 30), filter=("ladder", 60, 0, 64, 40), x=(127, 0, 0, 0), genres=("dnb", "house"))
P("trio brass", "brass", "trio", knobs=waves(SHARK, SAW, WIDE, 70), y=tune(35, 0, 0, 60), volume=100,
  mode="mono", amp=(40, 70, 110, 50), fenv=(60, 84, 70, 60), filter=("ladder", 56, 20, 96, 64),
  sends=(0, 30), x=(127, 120, 110, 0))
P("whistle", "lead", "trio", knobs=waves(TRI, TRI, TRI, 20), y=tune(0), volume=100,
  mode="legato", glide=30, amp=(40, 70, 127, 60), filter=("ladder", 76, 30, 64, 64), sends=(30, 40),
  x=(127, 0, 0, 24), opt=(0, 1, 0, 0), lfo=("wobble", 88, 76, 64, 80, 0))
P("resonator", "fx", "trio", knobs=waves(NARROW, NARROW, WIDE, 90), y=tune(60, 0, 7, 80), volume=92,
  mode="mono", amp=(0, 80, 90, 60), fenv=(0, 96, 0, 80), filter=("ladder", 40, 110, 110, 64),
  sends=(40, 30), x=(110, 110, 110, 30))
P("sync lead", "lead", "trio", knobs=waves(SAW, SAW, SQUARE, 70), y=tune(0, 7, -12), volume=94,
  mode="legato", glide=16, amp=(0, 70, 120, 40), fenv=(0, 80, 50, 60), filter=("ladder", 74, 40, 80, 64),
  sends=(20, 20), x=(90, 127, 50, 0), opt=(1, 0, 0, 0), lfo=("wobble", 90, 70, 64, 40, 0), genres=("synthpop",))
