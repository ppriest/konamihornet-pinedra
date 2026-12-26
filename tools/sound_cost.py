#!/usr/bin/env python3
"""Fills in the 68000 cycle counts of src/sound/*.c.in:  sound_cost.py <cycles.txt> <in> <out>
{a-b c-d 10} becomes the sum of the program's cycles from address a up to b, c up to d, and 10 (a taken branch).
cycles.txt, from sound_cycles.c (bench/build_sound.sh x86 builds it): "address cumulative-cycles" for the program in address order, a conditional branch counted as not taken."""
import re, sys
t = {int(a, 16): int(b) for a, b in (l.split() for l in open(sys.argv[1]))}
def f(m):
    n = 0
    for w in m[1].split():
        if '-' in w: a, b = (int(x, 16) for x in w.split('-')); n += t[b] - t[a]
        else: n += int(w)
    return str(n)
s = open(sys.argv[2], encoding='utf-8').read()
open(sys.argv[3], 'w', encoding='utf-8', newline='\n').write('// Made by tools/sound_cost.py from ' + sys.argv[2].replace('\\', '/').split('/')[-1] + ': change that file.\n' + re.sub(r'\{((?:[0-9a-f]+-[0-9a-f]+|\d+)(?: (?:[0-9a-f]+-[0-9a-f]+|\d+))*)\}', f, s))
