#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""link_times.py <file of link_test time>...: percentiles of a frame's steps.

The ARM cannot see when a vblank really came, only when it read the new count. Both clocks run evenly, so the line under
all the readings (the lower edge of their convex hull) is the vblank as an ARM that never waits would see it.
"""
import sys


def below(points):
    hull = []
    for p in points:
        while len(hull) > 1 and (hull[-1][0] - hull[-2][0]) * (p[1] - hull[-2][1]) <= (hull[-1][1] - hull[-2][1]) * (p[0] - hull[-2][0]):
            hull.pop()
        hull.append(p)
    # the edge above the middle of the run stands for all of it
    mid = (points[0][0] + points[-1][0]) / 2
    for a, b in zip(hull, hull[1:]):
        if a[0] <= mid <= b[0]:
            return a, (b[1] - a[1]) / (b[0] - a[0])


def row(name, v):
    v = sorted(v)
    q = lambda p: v[min(len(v) - 1, int(p * len(v)))] / 1e3
    print(f"  {name:34} p50 {q(.5):8.1f}  p99 {q(.99):8.1f}  p99.9 {q(.999):8.1f}  max {v[-1] / 1e3:8.1f} us")


for path in sys.argv[1:]:
    rows = [tuple(map(int, l.split())) for l in open(path)]
    n, k, prev = [], 0, rows[0][0]
    for r in rows:
        k += (r[0] - prev) & 0xFFFF
        prev = r[0]
        n.append(k)
    a, period = below([(i, r[3]) for i, r in zip(n, rows)])
    real = [a[1] + (i - a[0]) * period for i in n]
    print(f"{path}: {len(rows)} frames, {n[-1] + 1 - len(rows)} vblanks missed, {period / 1e3:.3f} us apart ({1e9 / period:.3f} Hz)")
    row("woken after the time set", [r[2] - r[1] for r in rows])
    row("vblank to seen by the ARM", [r[3] - v for r, v in zip(rows, real)])
    row("... to tail stored", [r[4] - v for r, v in zip(rows, real)])
    total = [r[5] - v for r, v in zip(rows, real)]
    row("... to the core done, seen by ARM", total)
    row("tail stored to core done", [r[5] - r[4] for r in rows])
    row("253 KB written and taken", [r[6] - r[5] for r in rows])
    print(f"  over 1 ms: {sum(t > 1e6 for t in total)} of {len(total)}")
