#!/usr/bin/env python3
"""gradius4 in MAME under tools/mame/iface.lua: attract and play in parallel, from the .mra's M48T58 image."""
import json, os, shutil, subprocess, sys, time, zipfile
from pathlib import Path
REPO = Path(__file__).resolve().parent.parent
HORNET = Path(os.environ.get("HORNET", "E:/MiSTer-Cores/Arcade-KonamiHornet_MiSTer"))
MAME = Path(os.environ.get("MAME", "C:/Emulation/Emulators/MAME/mame.exe"))
ROMS = Path(os.environ.get("MAME_ROMPATH", "F:/Emulation/roms/MAME ROMs"))
RUNS = {"attract": (700, 4300, "0", "800,3000,4200"), "play": (1500, 6500, "1", "2000,4000,6000"),
        "hboot": (1, 700, "0", ""), "hattract": (1800, 2600, "0", ""), "hplay": (1500, 3300, "1", "")}

def start(name):
    a, b, play, dumps = RUNS[name]
    out = REPO / "work" / f"iface-{name}"
    if out.exists(): shutil.rmtree(out)
    nv = out / "nvram" / "gradius4"; nv.mkdir(parents=True); (out / "cfg").mkdir()
    z = zipfile.ZipFile(ROMS / "gradius4.zip")
    img = bytearray(z.read(next(n for n in z.namelist() if "m48t58" in n.lower() and "/" not in n)))
    s = json.loads((HORNET / "scripts/m48t58_setup.json").read_text())
    p = bytes.fromhex(s["sets"]["gradius4"]); at = int(s["at"], 16); img[at:at+len(p)] = p
    (nv / "m48t58").write_bytes(img)
    env = dict(os.environ, CORE_OUT=out.as_posix(), CORE_SCRIPT=str(REPO / "tools/mame" / ("handoff.lua" if name[0] == "h" else "iface.lua")),
               CORE_START=str(a), CORE_END=str(b), CORE_PLAY=play, CORE_DUMPS=dumps)
    log = open(out / "log.txt", "w")
    return name, out, time.time(), subprocess.Popen([str(MAME), "gradius4", "-nodebug", "-window", "-video", "none", "-sound", "none",
        "-skip_gameinfo", "-nothrottle", "-autoboot_delay", "0", "-autoboot_script", str(HORNET / "scripts/mame/run.lua"),
        "-rompath", str(ROMS), "-snapshot_directory", str(out / "snap"), "-nvram_directory", str(out / "nvram"),
        "-cfg_directory", str(out / "cfg"), "-seconds_to_run", "200"], cwd=MAME.parent, env=env, stdout=log, stderr=log)
for name, out, t, p in [start(n) for n in (sys.argv[1:] or ("attract", "play"))]:
    try: p.wait(100)
    except subprocess.TimeoutExpired: p.kill(); print(name, "killed at 100 s")
    print(name, f"{time.time()-t:.0f}s", (out / "log.txt").read_text()[-300:], (out/"lua_error.txt").read_text() if (out/"lua_error.txt").exists() else "")
