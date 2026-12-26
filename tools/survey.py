#!/usr/bin/env python3
"""PPC load over long invincible runs, at 24 and 15 kHz in parallel: python tools/survey.py [frames]   -> work/survey-<mode>/load.csv, snap/"""
import os, shutil, subprocess, sys, time
import ppc_window as w
N = sys.argv[1] if len(sys.argv) > 1 else "60000"
ps = []
for name, dips in (("24k", ""), ("15k", "Monitor Type=15KHz")):
    out = w.REPO / "work" / f"survey-{name}"
    if out.exists(): shutil.rmtree(out)
    w.nvram(out)
    env = dict(os.environ, CORE_OUT=out.as_posix(), CORE_FRAME=N, CORE_PLAY="1", CORE_SAFE="1", CORE_DIPS=dips,
               CORE_SCRIPT=str(w.REPO / "tools/mame/play_window.lua"), CORE_PPCWIN=str(w.REPO / "tools/mame/survey.lua"))
    ps.append((name, out, time.time(), subprocess.Popen([str(w.MAME), "gradius4", "-nodebug", "-window", "-video", "none", "-sound", "none", "-skip_gameinfo", "-nothrottle",
        "-autoboot_delay", "0", "-autoboot_script", str(w.HORNET / "scripts/mame/run.lua"), "-rompath", str(w.ROMS), "-snapshot_directory", str(out / "snap"),
        "-nvram_directory", str(out / "nvram"), "-cfg_directory", str(out / "cfg")], cwd=w.MAME.parent, env=env, stdout=open(out / "log.txt", "w"), stderr=subprocess.STDOUT)))
for name, out, t, p in ps: p.wait(); print(name, f"{time.time() - t:.0f} s", (out / "log.txt").read_text()[-200:], (out / "lua_error.txt").read_text() if (out / "lua_error.txt").exists() else "")
