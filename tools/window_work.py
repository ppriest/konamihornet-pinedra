#!/usr/bin/env python3
"""Share of a window's instructions that are work rather than the frame wait and its polling (iface.lua's ranges)."""
import sys
R = [(0x802024D4,0x8020253F),(0x80205F74,0x80205F97),(0x80209414,0x80209417),(0x80213340,0x80213457),(0x80213734,0x802137DF),(0x802136BC,0x802136FF),(0x8021303C,0x8021304F),(0x8020964C,0x802096C7)]
wait = lambda pc: any(a <= pc <= b for a, b in R)

if __name__ == "__main__":
    memo, F = {}, 32_000_000 // 60
    for w in sys.argv[1:]:
        n = work = 0; per = []
        with open(f"{w}/trace.tr", "rb") as f:
            for l in f:
                p = l[333:341]
                if l[341:342] != b":": continue
                if p not in memo: memo[p] = not wait(int(p, 16))
                work += memo[p]; n += 1
                if n % F == 0: per.append(work); work = 0
        print(w, n, "work in each frame of", F, ":", " ".join(f"{100*x/F:.0f}%" for x in per))
