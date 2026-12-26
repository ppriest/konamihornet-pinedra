#!/usr/bin/env python3
"""Per-frame min/median/p95/max of work/iface-*/iface.csv, and the comm handshake's shape."""
import csv, re, sys
from collections import Counter
from pathlib import Path
W = Path(__file__).resolve().parent.parent / "work"
def q(v, p): v = sorted(v); return v[min(len(v)-1, int(p*len(v)))]
for run in ("attract", "play"):
    rows = [{k: int(v) for k, v in r.items()} for r in csv.DictReader(open(W/f"iface-{run}/iface.csv"))][1:]
    print(f"== {run}, {len(rows)} frames: median / p95 / p99 / max")
    busy = [100*r["work"]/max(1, r["work"]+r["idle"]) for r in rows]
    print("  busy %", *(f"{q(busy,p):.0f}" for p in (.5,.95,.99,1)), f"mean {sum(busy)/len(busy):.1f}")
    for k in rows[0]:
        v = [r[k] for r in rows]
        if k not in ("frame","idle","work") and max(v): print(f"  {k:12}", *(q(v,p) for p in (.5,.95,.99,1)), f"mean {sum(v)/len(v):.0f}")
    ev = [l.split(" ", 3) for l in open(W/f"iface-{run}/events.txt")]
    print("  ppc_comm", Counter(e[3].split(" after")[0] for e in ev if e[2]=="ppc_comm").most_common(12))
    print("  dsp_comm", Counter(e[3].strip() for e in ev if e[2]=="dsp_comm").most_common(12))
    print("  ppc_sees", Counter(e[3].strip() for e in ev if e[2]=="ppc_sees").most_common(8))
    print("  handoff bytes", *(q([int(e[3].split("after ")[1]) for e in ev if e[2]=="ppc_comm" and "after 0" not in e[3]] or [0], p) for p in (.5,.95,.99,1)))
