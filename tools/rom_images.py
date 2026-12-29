#!/usr/bin/env python3
"""What the port loads, from the user's ROM set, into work/roms: python tools/rom_images.py. GAME=<nbapbp, thrilldgeu, terabrst> in the environment: into work/roms-<game>."""
import os, zipfile
import ppc_window
from pathlib import Path
out = Path(__file__).resolve().parent.parent / ("work/roms" if ppc_window.GAME == "gradius4" else f"work/roms-{ppc_window.GAME}"); out.mkdir(parents=True, exist_ok=True)
# the zip, the parts' number, the program, sample ROMs, pairs of CG ROMs
SETS = {"gradius4": ("gradius4", "837", ["837c01.27p"], 2, 2), "nbapbp": ("nbapbp", "778", ["778b01.27p"], 4, 2),
        "thrilldgeu": ("thrilld", "713", ["thrilldgej/713ab01.27p"], 2, 1), "terabrst": ("terabrst", "715", ["715l02.25p", "715l03.22p"], 2, 1)}
ZIP, P, PRG, SAMPLES, PAIRS = SETS[ppc_window.GAME]
z = zipfile.ZipFile(Path(os.environ.get("MAME_ROMPATH", "F:/Emulation/roms/MAME ROMs")) / f"{ZIP}.zip")
def swap16(b):
    o = bytearray(len(b)); o[0::2] = b[1::2]; o[1::2] = b[0::2]; return o
def words32(hi, lo):
    hi, lo = swap16(z.read(hi)), swap16(z.read(lo)); d = bytearray(len(hi) * 2)
    d[0::4], d[1::4], d[2::4], d[3::4] = hi[0::2], hi[1::2], lo[0::2], lo[1::2]; return d
def put(name, b, size):
    assert len(b) == size, (name, len(b)); (out / name).write_bytes(b)
put("prgrom.bin", words32(*PRG) if len(PRG) == 2 else swap16(z.read(PRG[0])), 0x200000 * len(PRG))
put("datarom.bin", words32(f"{P}a04.16t", f"{P}a05.14t").ljust(0x800000, b"\0"), 0x800000)
CG = ("a13.8x", "a14.16x") if ZIP == "thrilld" else ("a13.24u", "a14.32u")            # the same chips on the two-board version
put("cgrom.bin", (words32(P + CG[0], P + CG[1]) + (words32(f"{P}a15.24v", f"{P}a16.32v") if PAIRS == 2 else b"")).ljust(0x1000000, b"\0"), 0x1000000)
put("nvram.bin", ppc_window.nvram_image(), 0x2000)
put("audiocpu.bin", z.read(f"{P}a08.7s"), 0x80000)
put("rfsnd.bin", b"".join(z.read(P + n) for n in ("a09.16p", "a10.14p", "a11.12p", "a12.9p")[:SAMPLES]), SAMPLES * 0x400000)
if ppc_window.GAME == "nbapbp": put("security.bin", z.read("security_eeprom_uab"), 548)
