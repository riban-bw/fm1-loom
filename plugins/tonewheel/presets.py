# SPDX-License-Identifier: GPL-2.0-or-later
# tonewheel's presets (tools/plugin_presets.py packs them into tonewheel.lplug; recipes as tools/presets/lib.py says).
# Registrations as organists write them, the nine drawbars 16' 5 1/3' 8' 4' 2 2/3' 2' 1 3/5' 1 1/3' 1' (0..8): here the
# first four on the engine page, then x = (2 2/3', 2', the top three, perc: 0 off, 30 the 2nd fast, 60 the 3rd fast,
# 100 the 3rd slow). The vibrato and the rotary speaker are the track's effects (univibe, chorus).
from lib import P


def bars(*steps):
    """drawbar steps (0..8) as knob values"""
    return [round(s * 127 / 8) for s in steps]


def reg(s):
    """a registration written as nine digits: the engine page's knobs and x's first three"""
    d = [int(c) for c in s]
    b = bars(*d)
    return dict(zip(("16'", "5 1/3'", "8'", "4'"), b[:4])), tuple(b[4:6]) + (bars(round(sum(d[6:]) / 3))[0],)


def organ(name, role, s, perc, **kw):
    knobs, x = reg(s)
    P(name, role, "tonewheel", knobs=knobs, x=x + (perc,), **kw)


# The first: its sound when the engine is chosen
organ("gospel 888", "keys", "888000000", 60, volume=100, amp=(0, 64, 127, 8), fx1=("univibe", 64, 80, 100),
      genres=("house",))
organ("jazz 838", "keys", "838000000", 60, volume=104, amp=(0, 64, 127, 6), sends=(0, 15), genres=("lofi",))
organ("full organ", "keys", "888888888", 0, volume=88, amp=(0, 64, 127, 10), fx1=("chorus", 70, 60, 90),
      sends=(0, 25))
organ("ballad 008", "pad", "008800000", 0, volume=110, amp=(8, 64, 127, 30), fx1=("univibe", 40, 60, 80),
      sends=(0, 40), genres=("lofi",))
organ("rock 886", "keys", "886000000", 0, volume=96, amp=(0, 64, 127, 8), fx1=("drive", 60, 70, 90),
      genres=("synthpop",))
organ("flute 008", "lead", "008000000", 0, volume=114, amp=(4, 64, 127, 14), sends=(0, 30))
organ("wheel stab", "stab", "808000008", 30, volume=100, amp=(0, 64, 127, 6), sends=(0, 20), genres=("house", "garage"))
organ("bass pedal", "bass", "880000000", 0, volume=112, amp=(0, 64, 127, 10), genres=("house",))
