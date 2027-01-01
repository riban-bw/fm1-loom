# SPDX-License-Identifier: MPL-2.0
# duo's presets (tools/plugin_presets.py packs them into duo.lplug; recipes as tools/presets/lib.py says). knobs:
# wave (0 saw .. 127 pulse), width (the pulse's), detune (osc 2), interval (osc 2's: semis()); x = (slop, spread, pwm,
# noise); opt = (sync,). The filter is the track's 12 dB low-pass.
from lib import P


def semis(s):
    return round(64 + s * 63 / 24)


# The first: its sound when the engine is chosen
P("duo brass", "brass", "duo", knobs=dict(wave=0, width=40, detune=45, interval=semis(0)), volume=96,
  amp=(30, 70, 110, 50), fenv=(40, 80, 60, 60), filter=("lp12", 60, 20, 92, 64), sends=(0, 35),
  x=(60, 70, 0, 0), genres=("synthpop",))
P("poly stab", "stab", "duo", knobs=dict(wave=0, width=40, detune=55, interval=semis(0)), volume=96,
  amp=(0, 74, 80, 44), fenv=(0, 72, 30, 50), filter=("lp12", 70, 24, 88, 64), sends=(10, 30),
  x=(70, 80, 0, 0), genres=("synthpop", "house"))
P("sync lead", "lead", "duo", knobs=dict(wave=0, width=40, detune=0, interval=semis(19)), volume=90,
  mode="mono", glide=20, amp=(0, 70, 127, 40), fenv=(0, 80, 60, 60), filter=("lp12", 90, 20, 70, 64),
  sends=(25, 20), opt=(1, 0, 0, 0), x=(30, 30, 0, 0), genres=("synthpop",))
P("pwm strings", "strings", "duo", knobs=dict(wave=127, width=30, detune=40, interval=semis(0)), volume=98,
  amp=(70, 80, 120, 80), filter=("lp12", 76, 10, 64, 64), sends=(0, 55), x=(60, 100, 100, 0))
P("duo pad", "pad", "duo", knobs=dict(wave=40, width=60, detune=60, interval=semis(12)), volume=94,
  amp=(90, 90, 120, 100), fenv=(90, 90, 80, 90), filter=("lp12", 64, 20, 80, 64), sends=(10, 60),
  x=(90, 110, 50, 10))
P("duo bass", "bass", "duo", knobs=dict(wave=110, width=60, detune=30, interval=semis(-12)), volume=106,
  mode="mono", amp=(0, 70, 110, 30), fenv=(0, 70, 20, 50), filter=("lp12", 46, 30, 92, 40), x=(40, 20, 0, 0),
  genres=("funk", "house"))
