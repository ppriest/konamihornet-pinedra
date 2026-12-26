#!/usr/bin/env python3
"""Adds the disassembly to check_dyn fuzz's failure lines (stdin)."""
import sys, re
from capstone import *
md = Cs(CS_ARCH_PPC, CS_MODE_32 | CS_MODE_BIG_ENDIAN)
for l in sys.stdin:
    m = re.match(r"  ([0-9A-F]{8}) ([0-9A-F]{8})$", l.rstrip())
    if m:
        d = next(md.disasm(bytes.fromhex(m[2]), int(m[1], 16)), None)
        l = l.rstrip() + ("  " + d.mnemonic + " " + d.op_str if d else "  ?") + "\n"
    print(l, end="")
