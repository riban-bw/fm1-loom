# SPDX-License-Identifier: MPL-2.0
# reeds' presets (tools/plugin_presets.py packs them into reeds.lplug; recipes as tools/presets/lib.py says). knobs:
# bite, decay, tone, dynamics. The amp envelope is a key's: full sustain, a short release.
from lib import P

# The first: its sound when the engine is chosen
P("reeds", "keys", "reeds", knobs=dict(bite=60, decay=50, tone=64, dynamics=80), volume=106, amp=(0, 64, 127, 36),
  sends=(0, 20), genres=("soul", "lofi"))
P("reed trem", "keys", "reeds", knobs=dict(bite=64, decay=50, tone=64, dynamics=80), volume=106,
  amp=(0, 64, 127, 36), fx1=("tremolo", 76, 60, 0, 127), sends=(0, 20), genres=("soul",))
P("biting", "keys", "reeds", knobs=dict(bite=110, decay=44, tone=90, dynamics=100), volume=100,
  amp=(0, 64, 127, 30), fx1=("drive", 40, 70, 127), sends=(0, 15), genres=("funk",))
P("soft reeds", "keys", "reeds", knobs=dict(bite=24, decay=64, tone=44, dynamics=60), volume=110,
  amp=(0, 64, 127, 44), fx1=("chorus", 40, 50, 0, 64), sends=(0, 35), genres=("lofi",))
P("reed stab", "stab", "reeds", knobs=dict(bite=90, decay=20, tone=80, dynamics=90), volume=104,
  amp=(0, 70, 60, 30), sends=(10, 20), genres=("house",))
