#!/usr/bin/env python3
"""work.bin of a window: for every 2000 instructions, how many are work rather than the frame wait and its polling."""
import array, sys
from window_work import wait
STEP = 2000
for w in sys.argv[1:]:
    memo, out, n, work = {}, array.array("H"), 0, 0
    with open(f"{w}/trace.tr", "rb") as f:
        for l in f:
            p = l[333:341]
            if l[341:342] != b":": continue
            if p not in memo: memo[p] = not wait(int(p, 16))
            work += memo[p]; n += 1
            if n % STEP == 0: out.append(work); work = 0
    out.append(work)
    open(f"{w}/work.bin", "wb").write(out.tobytes()); print(w, n, f"{100 * sum(out) / n:.1f}% work")
