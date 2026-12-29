#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What a set asks of the core, from MAME, with the core's own censuses: python tools/census.py <set> <name> <frames> [events] [census ...]
Censuses (parallel): voodoo_census, sharc_pm_versions, sharc_dm_census, k037122_census; none: pictures alone. Events: frame:port:mask:frames,...
-> work/census/<set>-<name>-<census>/. NVRAM=<folder> to start from in place of the set's image.
PLAY=1: coins, Start and random play from frame 1400 on, wheel, pedals and guns too, as in the recordings (play_window.lua), in place of the events"""
import os, shutil, subprocess, sys, time
import ppc_window as w
game, name, to = sys.argv[1:4]; events = sys.argv[4] if len(sys.argv) > 4 else ""
jobs, t = [], time.time()
for c in sys.argv[5:] or [""]:
    out = w.REPO / "work/census" / f"{game}-{name}-{c or 'plain'}"
    if out.exists(): shutil.rmtree(out)
    (out / "cfg").mkdir(parents=True)
    if os.environ.get("NVRAM"): shutil.copytree(os.environ["NVRAM"], out / "nvram")
    core = w.HORNET.parent / "hornet-pinedra/scripts/mame"
    env = dict(os.environ, CORE_OUT=out.as_posix(), CORE_TO=to, CORE_EVENTS=events, CORE_INNER=(core / f"{c}.lua" if (core / f"{c}.lua").exists() else w.REPO / f"tools/mame/{c}.lua").as_posix() if c else "", CORE_SCRIPT=(w.REPO / "tools/mame/census.lua").as_posix())
    if os.environ.get("PLAY") and c: env.update(CORE_PLAY="1", CORE_PPCWIN=env["CORE_INNER"], CORE_INNER=(w.REPO / "tools/mame/play_window.lua").as_posix())
    p = subprocess.Popen([str(w.MAME), game, "-nodebug", "-window", "-video", "none", "-sound", "none", "-skip_gameinfo", "-nothrottle", "-autoboot_delay", "0", *(["-nodrc"] if c else []),
        "-autoboot_script", str(w.HORNET / "scripts/mame/run.lua"), "-rompath", str(w.ROMS), "-snapshot_directory", str(out / "snap"),
        "-nvram_directory", str(out / "nvram"), "-cfg_directory", str(out / "cfg")], cwd=w.MAME.parent, env=env, stdout=open(out / "log.txt", "w"), stderr=subprocess.STDOUT)
    jobs.append((out, p))
for out, p in jobs:
    p.wait(); log = (out / "log.txt").read_text()
    print(out.name, f"{time.time() - t:.0f} s", "ok" if "_DONE" in log else log[-400:], *(e.read_text() for e in out.glob("lua_error.txt")))
