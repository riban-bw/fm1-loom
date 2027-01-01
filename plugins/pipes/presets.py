# SPDX-License-Identifier: GPL-3.0-or-later
# pipes' presets (tools/plugin_presets.py packs them into pipes.lplug; recipes as tools/presets/lib.py says). knobs: the
# stops principal 8', flute 8', octave 4', mixture; x = (bourdon 16', trumpet 8', attack, wind). A pipe organ's
# release is short, its room long: the reverb's send does the room.
from lib import P

# The first: its sound when the engine is chosen
P("principal", "keys", "pipes", knobs=dict(principal=110, flute=0, octave=80, mixture=0), volume=100,
  amp=(0, 64, 127, 20), sends=(0, 60), x=(0, 0, 40, 30))
P("plenum", "chord", "pipes", knobs=dict(principal=120, flute=0, octave=100, mixture=90), volume=90,
  amp=(0, 64, 127, 24), sends=(0, 70), x=(70, 0, 40, 30))
P("flute 8", "lead", "pipes", knobs=dict(principal=0, flute=120, octave=0, mixture=0), volume=112,
  amp=(2, 64, 127, 18), sends=(0, 55), x=(0, 0, 70, 50))
P("flutes 8 4", "pad", "pipes", knobs=dict(principal=0, flute=110, octave=50, mixture=0), volume=108,
  amp=(4, 64, 127, 24), sends=(0, 60), x=(40, 0, 60, 40))
P("trumpet", "brass", "pipes", knobs=dict(principal=40, flute=0, octave=30, mixture=0), volume=96,
  amp=(0, 64, 127, 18), sends=(0, 55), x=(0, 120, 20, 20))
P("pleno", "chord", "pipes", knobs=dict(principal=127, flute=60, octave=110, mixture=110), volume=82,
  amp=(0, 64, 127, 26), sends=(0, 75), x=(110, 110, 30, 30))
P("bourdon", "bass", "pipes", knobs=dict(principal=30, flute=70, octave=0, mixture=0), volume=114,
  amp=(2, 64, 127, 20), sends=(0, 45), x=(127, 0, 60, 30))
P("soft stops", "pad", "pipes", knobs=dict(principal=50, flute=60, octave=20, mixture=0), volume=110,
  amp=(10, 64, 127, 40), sends=(0, 70), x=(30, 0, 90, 70))
