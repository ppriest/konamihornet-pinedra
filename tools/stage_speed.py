#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The board's frame rate stage by stage (the port's -l file) next to MAME's: python tools/stage_speed.py <frames.txt> [work/stages]
A frame is one of the core's vblanks; a stage begins at the scene that begins it in MAME, as the game stands still in a frame without one. Scene: the game handed one over in it. Swap: the Voodoo was asked for one"""
import sys
import numpy as np
D = sys.argv[2] if len(sys.argv) > 2 else "work/stages"
g = np.fromfile(D + "/stage.bin", "u1").astype(int)            # the game's stage in each of MAME's frames
cut = [1560] + [int(i) for i in np.flatnonzero(np.diff(g)) + 1 if i > 1560] + [len(g)]
STAGES = [(f"Stage {g[lo]}", lo, hi) for lo, hi in zip(cut, cut[1:]) if hi - lo > 600]
a = np.loadtxt(sys.argv[1]); f = np.fromfile(D + "/frames.bin", "<u4").reshape(-1, 4).astype(int)
n = min(len(a), len(f)) - 1; run, sharc = a[1:n + 1, 0] / 1e6, a[1:n + 1, 1] / 1e6
missed, scene, swap = a[1:n + 1, 3].astype(int), np.diff(a[:n + 1, 4]).astype(int), np.diff(a[:n + 1, 5]).astype(int) % 65536
def row(name, lo, hi):
    s = slice(lo, min(hi, n)); v = len(scene[s]) + missed[s].sum()
    if s.stop - lo < 100: return
    p = lambda x, q: np.percentile(x[s], q)
    print(f"{name:18s} {v:6d} vblanks, {100 * scene[s].sum() / v:6.2f}% with a scene, {100 * swap[s].sum() / v:6.2f}% swaps, {missed[s].sum():3d} missed; "
          f"PPC p50 {p(run, 50):5.2f} p95 {p(run, 95):5.2f} p99 {p(run, 99):5.2f} max {run[s].max():5.1f} ms; waiting p50 {p(sharc, 50):5.2f} p95 {p(sharc, 95):5.2f} ms")
at = lambda x: int(np.searchsorted(a[:n + 1, 4], f[x, 1] + a[1560, 4] - f[1560, 1]))        # MAME's frame as the board's; the boot's scenes differ
if __name__ == "__main__":
    print("a stage's first frame, MAME and board:", [(x[1], at(x[1])) for x in STAGES])
    for name, lo, hi in STAGES: row(name, at(lo), at(hi))
print()
for i in range(1500, n, 500):
    s = slice(i, min(i + 500, n)); rate = scene[s].sum() / (s.stop - i + missed[s].sum())
    if rate < 0.99: row(f"  {i}-{s.stop}", i, s.stop)
