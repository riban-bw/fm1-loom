# SPDX-License-Identifier: GPL-2.0-or-later
# tonewheel's presets (tools/plugin_presets.py packs them into tonewheel.lplug; recipes as tools/presets/lib.py says).
# Registrations as organists write them, the nine drawbars 16' 5 1/3' 8' 4' 2 2/3' 2' 1 3/5' 1 1/3' 1' (0..8): the
# first four on the engine page, the next four on Upper (x), the 1' and the click on Top (y). The percussion is the SEL
# list's switches (opt): on, soft, slow, third. The vibrato and the rotary speaker are the track's effects (univibe,
# chorus).
from lib import P

PERC = {"off": (0, 0, 0, 0), "2nd": (1, 0, 0, 0), "3rd": (1, 0, 0, 1), "3rd slow": (1, 0, 1, 1),
        "3rd soft": (1, 1, 0, 1), "2nd soft": (1, 1, 0, 0)}


def organ(name, role, s, perc="off", click=64, **kw):
    """a registration written as nine digits (the drawbars' steps, 0..8)"""
    b = [round(int(c) * 127 / 8) for c in s]
    P(name, role, "tonewheel", knobs=dict(zip(("16'", "5 1/3'", "8'", "4'"), b[:4])), x=tuple(b[4:8]),
      y=(b[8], click, 0, 0), opt=PERC[perc], **kw)


# The first: its sound when the engine is chosen
organ("gospel 888", "keys", "888000000", "3rd", volume=100, amp=(0, 64, 127, 8), fx1=("univibe", 64, 80, 100),
      genres=("house",))
organ("jazz 838", "keys", "838000000", "3rd soft", volume=104, amp=(0, 64, 127, 6), sends=(0, 15), genres=("lofi",))
organ("full organ", "keys", "888888888", click=90, volume=88, amp=(0, 64, 127, 10), fx1=("chorus", 70, 60, 90),
      sends=(0, 25))
organ("ballad 008", "pad", "008800000", click=20, volume=110, amp=(8, 64, 127, 30), fx1=("univibe", 40, 60, 80),
      sends=(0, 40), genres=("lofi",))
organ("rock 886", "keys", "886000000", click=100, volume=96, amp=(0, 64, 127, 8), fx1=("drive", 60, 70, 90),
      genres=("synthpop",))
organ("flute 008", "lead", "008000000", volume=114, amp=(4, 64, 127, 14), sends=(0, 30))
organ("wheel stab", "stab", "808000008", "2nd", volume=100, amp=(0, 64, 127, 6), sends=(0, 20), genres=("house", "garage"))
organ("bass pedal", "bass", "880000000", "3rd slow", volume=112, amp=(0, 64, 127, 10), genres=("house",))
