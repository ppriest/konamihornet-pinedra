#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The game (GAME in the environment: gradius4, nbapbp, thrilldgeu, terabrst) in MAME from power-on, every device access recorded: python tools/machine_log.py [frames] [name: play, attract, 15k, stage<n>]
-> work/machine-<name>/machine.bin (tools/mame/machine.lua) and the NVRAM it started from"""
import os, re, shutil, subprocess, sys, time
import ppc_window as w
frames, name = sys.argv[1] if len(sys.argv) > 1 else "5500", sys.argv[2] if len(sys.argv) > 2 else "play"
out = w.REPO / f"work/machine-{name if w.GAME == 'gradius4' else w.GAME + '-' + name}"; stage = re.fullmatch(r"stage(\d)", name)       # a game that starts in that stage, invincible
if out.exists(): shutil.rmtree(out)
w.nvram(out); shutil.copy(out / "nvram" / w.GAME / "m48t58", out / "m48t58.bin")
env = dict(os.environ, CORE_OUT=out.as_posix(), CORE_FRAMES=frames, CORE_PLAY="0" if name == "attract" else "1", CORE_SAFE="1" if stage else "0", CORE_POKES=f"1200:80004936:{stage[1]}" if stage else "", CORE_DIPS="Monitor Type=15KHz" if "15k" in name else "",
           CORE_SCRIPT=str(w.REPO / "tools/mame/play_window.lua"), CORE_PPCWIN=str(w.REPO / "tools/mame/machine.lua"))
t = time.time()
r = subprocess.run([str(w.MAME), w.GAME, "-nodebug", "-window", "-video", "none", "-sound", "none", "-skip_gameinfo", "-nothrottle", "-autoboot_delay", "0",
    "-autoboot_script", str(w.HORNET / "scripts/mame/run.lua"), "-rompath", str(w.ROMS), "-nvram_directory", str(out / "nvram"), "-cfg_directory", str(out / "cfg")],
    cwd=w.MAME.parent, env=env, capture_output=True, text=True)
print(f"{time.time() - t:.0f} s", r.stdout[-300:], r.stderr[-300:], *(p.read_text() for p in out.glob("lua_error.txt")))
print((out / "machine.bin").stat().st_size, "bytes", [p.name for p in (out / "nvram").rglob("*") if p.is_file()])
