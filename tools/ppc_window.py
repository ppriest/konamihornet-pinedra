#!/usr/bin/env python3
"""PPC reference traces from MAME: python tools/ppc_window.py [reset attract play ...]   (parallel)

work/win-<name>/: state.txt, workram.bin, trace.tr (R0-R31 CR LR CTR XER MSR, then "PC: insn", state before
each instruction) and io.txt (every device access), from the core's scripts/mame/ppcwin.lua. "reset" has the trace alone.
"""
import json, os, shutil, subprocess, sys, time, zipfile
from pathlib import Path
REPO = Path(__file__).resolve().parent.parent
HORNET = Path(os.environ.get("HORNET", "E:/MiSTer-Cores/Arcade-KonamiHornet_MiSTer"))
MAME = Path(os.environ.get("MAME", "C:/Emulation/Emulators/MAME/mame.exe"))
ROMS = Path(os.environ.get("MAME_ROMPATH", "F:/Emulation/roms/MAME ROMs"))
COIN = "1400:IN2:80:5,1420:IN0:80:5,1480:IN0:80:5"
# frame, instructions, events
RUNS = {"reset": (0, 1_000_000, ""), "attract": (3000, 743_505, ""), "play": (4000, 2_000_000, COIN),
        "load": (1512, 2_000_000, COIN),
        # the busiest stretches of iface_run.py's attract and play, with its inputs
        "attract-busy": (3941, 2_150_000, ""), "play-busy": (4794, 2_150_000, "play"), "stage-load": (1520, 2_150_000, "play"), "stage-copy": (1531, 1_600_000, "play"),
        # the busiest stretches of survey.py's long invincible runs
        "late-busy": (38750, 2_150_000, "play safe"), "late-busy2": (40800, 2_150_000, "play safe"),
        "late-15k": (38748, 2_150_000, "play safe 15k"), "play-15k": (4794, 2_150_000, "play safe 15k")}
LINE = 360                                      # bytes a trace line, a little under

GAME = os.environ.get("GAME", "gradius4")       # or nbapbp, thrilldgeu, terabrst
# What gets a set past its first boot: Test at its clock screen, and Thrill Drive's cabinet settings
SETUP = {"nbapbp": ("2400", "800:IN2:10:10"), "terabrst": ("2400", "1200:IN2:10:10"),
         "thrilldgeu": ("2400", "800:IN2:10:10,1400:IN0:20:6,1440:IN0:20:6,1480:IN0:20:6,1540:IN0:80:6")}

def nvram_image():
    """The set's NVRAM with the settings its first boot writes: without them the game stops at an RTC checksum error"""
    if GAME != "gradius4":
        made = REPO / "work/census" / f"nvram-{GAME}" / GAME / "m48t58"       # a first boot's
        if not made.exists():
            subprocess.run([sys.executable, str(REPO / "tools/census.py"), GAME, "setup", *SETUP[GAME]], check=True, env=dict(os.environ, NVRAM=""))
            shutil.copytree(REPO / f"work/census/{GAME}-setup-plain/nvram", made.parent.parent)
        return made.read_bytes()
    img = bytearray(zipfile.ZipFile(ROMS / "gradius4.zip").read("m48t58y-70pc1_jac"))
    s = json.loads((HORNET / "scripts/m48t58_setup.json").read_text())
    p, at = bytes.fromhex(s["sets"]["gradius4"]), int(s["at"], 16)
    img[at:at + len(p)] = p; return bytes(img)

def nvram(out):
    nv = out / "nvram" / GAME; nv.mkdir(parents=True); (out / "cfg").mkdir()
    (nv / "m48t58").write_bytes(nvram_image())

def start(name):
    frame, n, events = RUNS[name]
    out = REPO / "work" / f"win-{name}"
    if out.exists(): shutil.rmtree(out)
    nvram(out)
    if frame:
        lua = HORNET / "scripts/mame/run.lua"
    else:
        regs = [f"R{i}" for i in range(32)] + ["CR", "LR", "CTR", "XER", "MSR"]
        lua = out / "arm.lua"
        lua.write_text("local d = manager.machine.debugger\nd.visible_cpu = manager.machine.devices[':maincpu']\n"
            f"d:command('trace {out.as_posix()}/trace.tr,maincpu,noloop,{{tracelog \"{' '.join(['%08X'] * 37)} \",{','.join(regs)}}}')\n"
            "d:command('go')\n")
    play = events.startswith("play")
    env = dict(os.environ, CORE_PLAY="1" if play else "0", CORE_SAFE="1" if "safe" in events else "0", CORE_DIPS="Monitor Type=15KHz" if "15k" in events else "", CORE_PPCWIN=str(HORNET / "scripts/mame/ppcwin.lua"), CORE_OUT=out.as_posix(), CORE_FRAME=str(frame), CORE_EVENTS="" if play else events,
               CORE_SCRIPT=str(REPO / "tools/mame/play_window.lua"))
    p = subprocess.Popen([str(MAME), GAME, "-debug", "-debugger", "none", "-nowindow", "-video", "none", "-sound", "none",
        "-skip_gameinfo", "-nothrottle", "-autoboot_delay", "0", "-autoboot_script", str(lua), "-rompath", str(ROMS),
        "-nvram_directory", str(out / "nvram"), "-cfg_directory", str(out / "cfg")], cwd=MAME.parent, env=env,
        stdout=open(out / "log.txt", "w"), stderr=subprocess.STDOUT)
    return name, out, n, p

if __name__ == "__main__":
    jobs, t0 = [start(n) for n in (sys.argv[1:] or RUNS)], time.time()
    while jobs and time.time() - t0 < 900:
        time.sleep(1)
        for j in list(jobs):
            name, out, n, p = j
            tr = out / "trace.tr"
            if p.poll() is not None or (tr.exists() and tr.stat().st_size > n * LINE * 1.12):
                if p.poll() is None: p.kill(); p.wait()
                print(f"{name}: {time.time() - t0:.0f} s, {tr.stat().st_size >> 20 if tr.exists() else 0} MB", flush=True); jobs.remove(j)
    for name, out, n, p in jobs: p.kill(); print(name, "timed out")
