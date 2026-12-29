#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""bench/profile.c's samples by function: python tools/profile_report.py <file> <gradius4_prof> [first frame] [last frame] [frames.txt]
With the port's -l file also the times of the same frames. nm and objdump for ARM come from WSL."""
import collections, bisect, subprocess, sys
import numpy as np
raw = open(sys.argv[1], "rb").read(); h = np.frombuffer(raw, "<u4", 8); n, words, nb, size, base = (int(x) for x in h[1:6]); at = 32
s = np.frombuffer(raw, "<u4", n * words, at).reshape(n, words); at += n * words * 4
blocks = np.frombuffer(raw, "<u4", nb * 3, at).reshape(nb, 3); starts = [int(x) for x in blocks[:, 1]]
lo, hi = int(sys.argv[3]) if len(sys.argv) > 3 else 0, int(sys.argv[4]) if len(sys.argv) > 4 else 1 << 30
s = s[(s[:, 0] >= lo) & (s[:, 0] < hi)]; frames = len(np.unique(s[:, 0]))
elf = sys.argv[2].replace("\\", "/"); elf = f"/mnt/{elf[0].lower()}{elf[2:]}" if elf[1] == ":" else elf
syms = []
for l in subprocess.run(["wsl", "arm-linux-gnueabihf-nm", "-n", elf], capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3 and p[1] in "tTwW" and not p[2].startswith("$"): syms.append((int(p[0], 16) & ~1, p[2]))
keys = [x[0] for x in syms]
def name(a):
    if base <= a < base + size:
        i = bisect.bisect_right(starts, a) - 1
        return ("block", int(blocks[i, 0])) if i >= 0 else ("glue", 0)
    if a >= keys[0] and a < 0x1000000: return ("C", syms[bisect.bisect_right(keys, a) - 1][1])
    return ("kernel or vdso", a >> 12)
MS = 0.25
def table(title, c, k=30):
    print(f"\n{title}"); [print(f"  {v * MS / frames:6.3f} ms  {v / len(s) * 100:5.1f}%  {a}") for a, v in c.most_common(k)]
where = [name(int(a)) for a in s[:, 1]]
print(f"{len(s)} samples in {frames} frames, {len(s) * MS / frames:.2f} ms a frame")
table("kinds", collections.Counter(w[0] for w in where))
table("C functions", collections.Counter(w[1] for w in where if w[0] != "block"))
# the first of our own functions on the stack, for samples in the C library: a guess, as old return addresses stay on it
ours = {x for _, x in syms if x.split("_")[0] in ("cg", "link", "ppc", "machine", "port", "dyn", "board", "sound", "look", "input", "next", "until")} | {"look", "send", "copy", "flush", "command", "translate", "prof_sample", "on_cg_write"}
def caller(r):
    for a in r[[2, *range(4, words)]]:
        w = name(int(a))
        if w[0] == "C" and w[1] in ours: return w[1]
        if w[0] == "block": return f"PPC {w[1]:08x}"
    return "?"
table("callers of the rest", collections.Counter((w[1] if w[0] == "C" else w[0], caller(r)) for w, r in zip(where, s) if w[0] != "block" and w[1] not in ours), 40)
table("PPC blocks", collections.Counter(f"{w[1]:08x}" for w in where if w[0] == "block"), 40)
if len(sys.argv) > 5:
    a = np.loadtxt(sys.argv[5]); a = a[lo:hi]; print("\nframes.txt: running p50 %.2f, mean %.2f; waiting mean %.2f; for the vblank mean %.2f ms" % (np.median(a[:, 0]) / 1e6, *(a[:, :3].mean(0) / 1e6)))
