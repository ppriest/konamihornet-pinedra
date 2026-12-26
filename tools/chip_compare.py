#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The sound chip's writes against MAME's, a register at a time: python tools/chip_compare.py <machine.bin> <CHIP file of check_machine>
MAME's 68000 takes slightly longer for a round of the program's loop than Musashi, so the order between voices shifts."""
import sys
import numpy as np
R = np.dtype([("ka", "<u4"), ("m", "<u4"), ("d", "<u4"), ("srr0", "<u4"), ("t", "<i8")])
r = np.memmap(sys.argv[1], R, "r"); r = r[(r["ka"] & 255) == 13]; r = r[r["t"] < r["t"][-1] - 6400000]      # the last 0.2 s have no partner for certain
mr, mv, mt = (r["ka"] >> 9) & 0x7FF, r["d"] & 0xFFFF, r["t"] / 32e6
o = np.fromfile(sys.argv[2], "<i8").reshape(-1, 2); hr, hv, ht = o[:, 1] >> 17, o[:, 1] & 0xFFFF, o[:, 0] / 16e6
keep = ht < mt[-1]; print(len(mr), "writes in MAME,", keep.sum(), "here")
def changes(v, t, all_):
    k = np.ones(len(v), bool)
    if not all_: k[1:] = v[1:] != v[:-1]
    return v[k], t[k]
good = bad = n = 0; off = []; wrong = {}
for reg in range(0x800):
    a, ta = changes(mv[mr == reg], mt[mr == reg], reg == 0); b, tb = changes(hv[hr == reg], ht[hr == reg], reg == 0)
    k = min(len(a), len(b)); n += k
    if not k: continue
    same = np.array_equal(a[:k], b[:k]) and abs(len(a) - len(b)) <= 2
    if same: good += 1; off.append(np.abs(ta[:k] - tb[:k]))
    else: bad += 1; f = (reg - 0x400) % 32 if reg >= 0x400 else reg; wrong[f] = wrong.get(f, 0) + 1
off = np.concatenate(off)
print(f"registers with the same values in the same order: {good} of {good + bad} ({n} changes); their times differ by {np.median(off)*1e3:.2f} ms p50, {off.max()*1e3:.1f} ms at most")
print("not the same, by register of the voice (or chip register):", {hex(2 * k): v for k, v in sorted(wrong.items())})

# A note, whichever voice plays it: the sample's start, end and loop, as they are when the last of them is written
def notes(reg, v, t):
    now, got = {}, []
    for q, x, u in zip(reg.tolist(), v.tolist(), t.tolist()):
        if q < 0x400: continue
        c, f = q >> 5, q & 31; now[c, f] = x
        if f == 0: got.append([u, c])
        elif f == 5 and got:                            # all six are there: take them
            for g in reversed(got[-8:]):
                if g[1] == c and len(g) == 2: g.append(tuple(now.get((c, i), 0) for i in (0, 1, 3, 4, 5))); break
    return [g for g in got if len(g) == 3]
keep = ht < mt[-1] + 0.05; a, b = notes(mr, mv, mt), notes(hr[keep], hv[keep], ht[keep])
from collections import defaultdict
at = defaultdict(list)
for t, c, x in b: at[x].append((t, c))
d, voice, lost = [], 0, 0
for t, c, x in a:
    w = min(at[x], key=lambda q: abs(q[0] - t), default=None)
    if w is None or abs(w[0] - t) > 0.05: lost += 1; continue
    at[x].remove(w); d.append(abs(w[0] - t)); voice += w[1] == c
d = np.array(d)
print(f"notes: {len(a)} in MAME, {len(b)} here; {len(d)} the same within 50 ms ({np.median(d)*1e3:.2f} ms p50, {np.percentile(d, 99)*1e3:.1f} ms p99, {d.max()*1e3:.1f} ms at most), {voice} of them on the same voice; {lost} without a partner")
