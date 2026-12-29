#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A whole game in MAME with play_window.lua's play and the invincibility, as bench/port_on_board.sh repeats them:
python tools/stages.py [frames] [folder]   -> work/<stages>/: frames.bin, stage.bin (tools/mame/stages.lua), inputs.bin (the port's -i), pictures"""
import os, shutil, subprocess, sys, time
import numpy as np
import ppc_window as w
N = sys.argv[1] if len(sys.argv) > 1 else "47000"
out = w.REPO / "work" / (sys.argv[2] if len(sys.argv) > 2 else "stages")
if out.exists(): shutil.rmtree(out)
w.nvram(out); t = time.time()
env = dict(os.environ, CORE_OUT=out.as_posix(), CORE_FRAME=N, CORE_PLAY="1", CORE_SAFE="1", CORE_DIPS="", CORE_SCRIPT=str(w.REPO / "tools/mame/play_window.lua"), CORE_PPCWIN=str(w.REPO / "tools/mame/stages.lua"))
r = subprocess.run([str(w.MAME), "gradius4", "-nodebug", "-window", "-video", "none", "-sound", "none", "-skip_gameinfo", "-nothrottle", "-autoboot_delay", "0",
    "-autoboot_script", str(w.HORNET / "scripts/mame/run.lua"), "-rompath", str(w.ROMS), "-snapshot_directory", str(out / "snap"),
    "-nvram_directory", str(out / "nvram"), "-cfg_directory", str(out / "cfg")], cwd=w.MAME.parent, env=env, capture_output=True, text=True)
print(f"{time.time() - t:.0f} s", "ok" if "STAGES_OK" in r.stdout else r.stdout[-300:] + r.stderr[-300:], *(p.read_text() for p in out.glob("lua_error.txt")))
f = np.fromfile(out / "frames.bin", "<u4").reshape(-1, 4); f[:, 0].tofile(out / "inputs.bin")
for i in range(0, len(f) - 2000, 2000): print(i, "scenes, swaps in 2,000 frames:", *(f[i + 2000, 1:3].astype(int) - f[i, 1:3].astype(int)))
