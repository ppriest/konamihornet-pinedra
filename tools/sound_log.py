#!/usr/bin/env python3
"""The PPC's sound commands over a stretch of play, from power-on: python tools/sound_log.py [frames]  -> work/sound/sndlog.txt, audiocpu.bin, rfsnd.bin"""
import os, shutil, subprocess, sys, zipfile
import ppc_window as w
out = w.REPO / "work/sound"
if out.exists(): shutil.rmtree(out)
w.nvram(out)
z = zipfile.ZipFile(w.ROMS / "gradius4.zip")
(out / "audiocpu.bin").write_bytes(z.read("837a08.7s")); (out / "rfsnd.bin").write_bytes(z.read("837a09.16p") + z.read("837a10.14p"))
env = dict(os.environ, CORE_OUT=out.as_posix(), CORE_FRAME="0", CORE_FRAMES=sys.argv[1] if len(sys.argv) > 1 else "5500", CORE_EVENTS="", CORE_PLAY="1", CORE_SAFE="1",
           CORE_SCRIPT=str(w.REPO / "tools/mame/play_window.lua"), CORE_PPCWIN=str(w.HORNET / "scripts/mame/sndlog.lua"))
r = subprocess.run([str(w.MAME), "gradius4", "-nodebug", "-window", "-video", "none", "-sound", "none", "-skip_gameinfo", "-nothrottle", "-autoboot_delay", "0",
    "-autoboot_script", str(w.HORNET / "scripts/mame/run.lua"), "-rompath", str(w.ROMS), "-nvram_directory", str(out / "nvram"), "-cfg_directory", str(out / "cfg")],
    cwd=w.MAME.parent, env=env, capture_output=True, text=True)
print(r.stdout[-300:], (out / "sndlog.txt").stat().st_size)
