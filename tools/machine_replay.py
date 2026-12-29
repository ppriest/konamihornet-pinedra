#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What bench/play_machine needs of a recording (tools/machine_log.py):  python tools/machine_replay.py work/machine-<name>
Writes inputs.bin beside it, a word a frame (the port's -i), and replay.bin: the frames with their inputs, the SHARC's answers, and sums over the PPC's device writes."""
import struct
import sys
import numpy as np

STEPS = [4096] + [16] * 6                               # a sum for every so many writes
R = np.dtype([("ka", "<u4"), ("m", "<u4"), ("d", "<u4"), ("srr0", "<u4"), ("t", "<i8")])
r = np.memmap(sys.argv[1] + "/machine.bin", R, "r")
k, a = r["ka"] & 255, r["ka"] >> 8

# The order of writes has to stay at each receiver. The interrupts' come between the program's at any place, so they are
# apart: 0 graphics, 1 sound, 2 clock and NVRAM, serial port and the rest, 3 the tilemap's scroll, 4 watchdog, 5 interrupts taken, 6 LEDs
w = np.flatnonzero((k >= 1) & (k <= 4)); wk, wa, wm = k[w], a[w], r["m"][w]
stream = np.full(len(w), 2, np.uint8)
stream[(wk <= 2) & ~((wk == 1) & (wa >= 0x80000))] = 0              # not Teraburst's gun board
stream[(wk == 3) & ((wa >> 16 == 3) | ((wa == 0x10004) & (wm >> 24 != 0)))] = 1
stream[(wk == 1) & (wa == 0x10)] = 3
stream[(wk == 3) & (wa == 0x10004) & (wm == 0xFF00)] = 4
stream[(wk == 3) & (wa == 0x10004) & (wm == 0xFF)] = 5
stream[(wk == 3) & (wa == 0x10000)] = 6
top = np.array([0, 0x74000000, 0x78000000, 0x7D000000, 0x40000000], np.uint64)
def sums(s):
    i = w[stream == s]; n = np.arange(1, len(i) + 1, dtype=np.uint64)
    m = r["m"][i].astype(np.uint64); x = (top[k[i]] | a[i]) << np.uint64(32) | (r["d"][i] & m)
    h = (x ^ m * np.uint64(0x9E3779B97F4A7C15)) * (np.uint64(2) * n + np.uint64(1)); h ^= h >> np.uint64(29)
    return len(i), np.cumsum(h * np.uint64(0xBF58476D1CE4E5B9), dtype=np.uint64)[STEPS[s] - 1::STEPS[s]]
checks = [sums(s) for s in range(7)]

# events: how many graphics writes came before, the time in 16 clocks, address, data; bit 31 of the address: a poll's new value,
# bit 30: a 16-bit write to the shared RAM, bit 16 the bank. Shared RAM only as far as the PPC reads any back.
last = np.flatnonzero(k == 6)[-1]; before = np.zeros(len(r), np.uint32); before[w[stream == 0]] = 1; before = np.cumsum(before, dtype=np.uint32)
flips = np.flatnonzero((k == 2) & (a == 0x0C0000) & (r["m"] >> 24 != 0)); bank = np.concatenate([[1], ~r["d"][flips] >> 24 & 1])
e = np.flatnonzero((k == 9) | ((k == 10) & (np.arange(len(r)) < last)))
word = np.where(k[e] == 9, 0x80000000, 0x40000000 | (a[e] & 0x7FFF) | bank[np.searchsorted(flips, e)].astype(np.uint32) << 16)
ev = np.stack([before[e], (r["t"][e] >> 4).astype(np.uint32), word.astype(np.uint32), r["d"][e]], 1).astype("<u4")
f = np.flatnonzero(k == 14); frames = np.zeros(len(f), [("t", "<i8"), ("in", "<u4"), ("z", "<u4")]); frames["t"] = r["t"][f]; frames["in"] = r["d"][f]
length = np.diff(r["t"][f]); frames["z"][np.flatnonzero(length != length[0])[0]:] = 1      # vblanks: from when the Voodoo has its timing
analog = np.stack([r["m"][f], r["srr0"][f]], 1).astype("<u4")

# the clock MAME started with, from the first time the game looks
bcd, ticks = {}, 0
for i in np.flatnonzero((k == 7) & (a >= 0x21FF8) & (a < 0x22000)):
    for b in range(4):
        q = int(a[i]) - 0x21FF9 + b
        if q >= 0 and int(r["m"][i]) >> (24 - 8 * b) & 255 and q not in bcd:
            bcd[q] = int(r["d"][i]) >> (24 - 8 * b) & 255
            if q == 0: ticks = int(r["t"][i]) // 32000000
    if len(bcd) == 7: break
for q in range(7): bcd.setdefault(q, 0)              # a game that never looks
b2 = lambda x: (x >> 4) * 10 + (x & 15); d2 = lambda x: x // 10 << 4 | x % 10
s = (b2(bcd[2]) * 3600 + b2(bcd[1]) * 60 + b2(bcd[0]) - ticks) % 86400
bcd[0], bcd[1], bcd[2] = d2(s % 60), d2(s // 60 % 60), d2(s // 3600)
with open(sys.argv[1] + "/replay.bin", "wb") as o:
    o.write(struct.pack("<18I8B", 0x34475250, len(ev), len(f), int(analog.any()), *[c[0] for c in checks], *STEPS, *[bcd[i] for i in range(7)], 0))
    o.write(frames.tobytes()); o.write(ev.tobytes())
    for c in checks: o.write(c[1].astype("<u8").tobytes())
    if analog.any(): o.write(analog.tobytes())
print(len(ev), "events,", len(f), "frames, writes", [c[0] for c in checks])
frames["in"].astype("<u4").tofile(sys.argv[1] + "/inputs.bin")
