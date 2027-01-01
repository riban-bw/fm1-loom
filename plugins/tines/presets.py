# SPDX-License-Identifier: MPL-2.0
# tines' presets (tools/plugin_presets.py packs them into tines.lplug; recipes as tools/presets/lib.py says). knobs:
# bell, bark, decay, tone; x = (dynamics, beat, width, thump). The amp envelope is a key's: no attack, full sustain,
# a short release (the damper); the tines' own decay does the rest.
from lib import P

# The first: its sound when the engine is chosen
P("tines", "keys", "tines", knobs=dict(bell=60, bark=50, decay=64, tone=70), volume=104, amp=(0, 64, 127, 40),
  sends=(0, 25), x=(80, 30, 60, 50), genres=("soul", "lofi"))
P("suitcase", "keys", "tines", knobs=dict(bell=70, bark=60, decay=70, tone=76), volume=104, amp=(0, 64, 127, 40),
  fx1=("tremolo", 70, 70, 127, 127), sends=(0, 25), x=(80, 30, 100, 50), genres=("soul",))
P("bark", "keys", "tines", knobs=dict(bell=80, bark=120, decay=60, tone=96), volume=98, amp=(0, 64, 127, 36),
  fx1=("drive", 30, 70, 127), sends=(0, 20), x=(110, 20, 50, 60), genres=("funk",))
P("mellow", "keys", "tines", knobs=dict(bell=30, bark=10, decay=80, tone=40), volume=108, amp=(0, 64, 127, 50),
  fx1=("chorus", 40, 60, 0, 64), sends=(0, 35), x=(50, 40, 70, 30), genres=("lofi",))
P("phase keys", "keys", "tines", knobs=dict(bell=60, bark=50, decay=70, tone=70), volume=102,
  amp=(0, 64, 127, 44), fx1=("phaser", 50, 80, 30, 127), sends=(0, 30), x=(80, 30, 60, 50), genres=("soul",))
P("tine bell", "bell", "tines", knobs=dict(bell=127, bark=20, decay=100, tone=100), volume=100,
  amp=(0, 90, 0, 90), sends=(10, 50), x=(60, 60, 40, 10))
