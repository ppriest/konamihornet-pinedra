#!/usr/bin/env python3
"""work/roms/{prgrom,datarom,cgrom,nvram,audiocpu,rfsnd}.bin from the user's gradius4.zip: what the port loads."""
import os, zipfile
import ppc_window
from pathlib import Path
out = Path(__file__).resolve().parent.parent / "work/roms"; out.mkdir(parents=True, exist_ok=True)
z = zipfile.ZipFile(Path(os.environ.get("MAME_ROMPATH", "F:/Emulation/roms/MAME ROMs")) / "gradius4.zip")
def swap16(b):
    o = bytearray(len(b)); o[0::2] = b[1::2]; o[1::2] = b[0::2]; return o
def words32(hi, lo):
    hi, lo = swap16(z.read(hi)), swap16(z.read(lo)); d = bytearray(len(hi) * 2)
    d[0::4], d[1::4], d[2::4], d[3::4] = hi[0::2], hi[1::2], lo[0::2], lo[1::2]; return d
def put(name, b, size):
    assert len(b) == size, (name, len(b)); (out / name).write_bytes(b)
put("prgrom.bin", swap16(z.read("837c01.27p")), 0x200000)
put("datarom.bin", words32("837a04.16t", "837a05.14t").ljust(0x800000, b"\0"), 0x800000)
put("cgrom.bin", words32("837a13.24u", "837a14.32u") + words32("837a15.24v", "837a16.32v"), 0x1000000)
put("nvram.bin", ppc_window.nvram_image(), 0x2000)
put("audiocpu.bin", z.read("837a08.7s"), 0x80000)
put("rfsnd.bin", z.read("837a09.16p") + z.read("837a10.14p"), 0x800000)
