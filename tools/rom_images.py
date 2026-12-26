#!/usr/bin/env python3
"""work/roms/{prgrom,datarom}.bin from the user's gradius4.zip, laid out as the PPC sees them."""
import os, zipfile
from pathlib import Path
out = Path(__file__).resolve().parent.parent / "work/roms"; out.mkdir(parents=True, exist_ok=True)
z = zipfile.ZipFile(Path(os.environ.get("MAME_ROMPATH", "F:/Emulation/roms/MAME ROMs")) / "gradius4.zip")
def swap16(b):
    o = bytearray(len(b)); o[0::2] = b[1::2]; o[1::2] = b[0::2]; return o
p = swap16(z.read("837c01.27p")); assert len(p) == 0x200000
hi, lo = swap16(z.read("837a04.16t")), swap16(z.read("837a05.14t"))
d = bytearray(len(hi) * 2)
d[0::4], d[1::4], d[2::4], d[3::4] = hi[0::2], hi[1::2], lo[0::2], lo[1::2]
assert len(d) == 0x400000
(out / "prgrom.bin").write_bytes(p); (out / "datarom.bin").write_bytes(d.ljust(0x800000, b"\0"))
