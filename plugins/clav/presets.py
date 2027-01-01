# SPDX-License-Identifier: MPL-2.0
# clav's presets (tools/plugin_presets.py packs them into clav.lplug; recipes as tools/presets/lib.py says). knobs:
# pickup (0 neck .. 127 bridge), bright, mute, decay; opt = (phase,). The amp envelope is a key's: full sustain, a
# very short release (the key lifted, the yarn stops the string).
from lib import P

# The first: its sound when the engine is chosen
P("clav", "keys", "clav", knobs=dict(pickup=80, bright=90, mute=20, decay=50), volume=100, amp=(0, 64, 127, 24),
  genres=("funk",))
P("wah clav", "keys", "clav", knobs=dict(pickup=90, bright=100, mute=30, decay=44), volume=96,
  amp=(0, 64, 127, 24), fx1=("autowah", 90, 90, 50, 127), genres=("funk",))
P("muted clav", "pluck", "clav", knobs=dict(pickup=64, bright=80, mute=100, decay=40), volume=106,
  amp=(0, 64, 127, 20), genres=("funk", "house"))
P("phase clav", "keys", "clav", knobs=dict(pickup=64, bright=90, mute=20, decay=50), volume=100,
  amp=(0, 64, 127, 24), opt=(1, 0, 0, 0), fx1=("phaser", 50, 80, 30, 127), genres=("funk",))
P("neck clav", "keys", "clav", knobs=dict(pickup=0, bright=60, mute=10, decay=60), volume=104,
  amp=(0, 64, 127, 30), sends=(0, 20))
P("dirty clav", "keys", "clav", knobs=dict(pickup=110, bright=110, mute=30, decay=50), volume=94,
  amp=(0, 64, 127, 24), fx1=("rat", 60, 70, 90, 127), genres=("funk", "rock"))
