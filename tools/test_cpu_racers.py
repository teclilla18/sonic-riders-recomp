#!/usr/bin/env python3
"""Races of computer racers, measured (docs/notes/cpu-racers.md).

Plays scripted Free Races on the PC build, faster than real time, with the game's AI driving player 1 too, and prints
what every racer did (the [cpulog] lines of runtime/src/cpu_racers.c). At most --jobs games at once; only games started here are closed.

usage: python tools/test_cpu_racers.py --iso <image.iso> --card <memory card with Free Race open> --tracks 1,2,4
           [--levels 0,1,2] [--laps 3] [--jobs 2] [--out build/runs/cpu] [--env K=V ...]
"""
import argparse, concurrent.futures as cf, glob, os, re, shutil, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser()
ap.add_argument("--exe", default=os.path.join(ROOT, "build/host-mingw/sonicriders.exe"))
ap.add_argument("--iso", required=True)
ap.add_argument("--card", required=True)
ap.add_argument("--tracks", default="1,2,4")
ap.add_argument("--levels", default="0")
ap.add_argument("--char", default="00")
ap.add_argument("--seed", type=int, default=0, help="press START this many steps later (another roll of the dice)")
ap.add_argument("--cast", type=int, default=0, help="confirm the character this many steps later (other computer racers)")
ap.add_argument("--rand", default="", help="8 hex digits: the game's random number before the computer racers are picked")
ap.add_argument("--speed", default="12")
ap.add_argument("--minutes", type=float, default=6)
ap.add_argument("--jobs", type=int, default=2)
ap.add_argument("--log", default="1")
ap.add_argument("--shots", default="")
ap.add_argument("--human", action="store_true", help="player 1 is left to the script (stands still), not the AI")
ap.add_argument("--out", default=os.path.join(ROOT, "build/runs/cpu"))
ap.add_argument("--extras", default="", help="a content folder (gear/, characters/, running-shoes/, voices/, loose files) copied beside each game")
ap.add_argument("--env", action="append", default=[])
ap.add_argument("--poke", action="append", default=[], help="<step>:<address>:<hex byte>, added to the run's own pokes (another gear, say)")
a = ap.parse_args()


def route():
    ev = []
    for f in (300, 600, 900, 1200):
        ev += [(f, "START"), (f + 10, "-START")]
    for f in range(1500, 3751, 250):
        ev += [(f, "A"), (f + 10, "-A")]
    s = a.seed
    ev += [(4160 + a.cast, "A"), (4170 + a.cast, "-A"), (4270 + s, "START"), (4280 + s, "-START")] + ([] if a.human else [(5460, "SY=90")])
    return ",".join("%d:%s" % e for e in ev)


def run(track, level):
    d = os.path.join(a.out, "t%02d-l%d-s%d" % (track, level, a.seed + 1000 * a.cast + (int(a.rand or "0", 16) & 0xFFFF) * 10000))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "saves"))
    os.makedirs(os.path.join(d, "build"))
    if a.extras:
        shutil.copytree(a.extras, d, dirs_exist_ok=True)
    shutil.copy(a.card, os.path.join(d, "card.raw"))
    open(os.path.join(d, "saves/settings.ini"), "w").write("show_fps=0\nvol_master=0\ncpu_level=%d\n" % level)
    env = dict(os.environ, SR_INPUT=route(), SR_MINIMIZED="1", SR_DETCLOCK="1", SR_CARD="card.raw", SR_PADS="1", SR_UPDATECHECK="0",
               SR_NOGAMEPADS="1", SR_NOAUDIO="1", SR_TESTSPEED=a.speed, SR_NOVSYNC="1", **({} if a.shots else {"SR_HEADLESS": "1", "SR_WINDOW": "320x240"}), SR_CPULOG=a.log, SR_CPU_RUNON="1" if a.log != "0" else "")
    poke = ["3520:803E2994:" + a.char, "3520:81A0D7FA:" + a.char]
    poke += ["%d:81A16CAB:%02X" % (f, track) for f in range(4180, 4401, 20)]
    if a.rand:
        poke += ["%d:8021BA78:%s" % (f, a.rand) for f in (4240,)]
    if not a.human:
        poke += ["%d:81A0D7FC:01" % f for f in range(5470, 6400, 60)]
    env["SR_POKEAT"] = ",".join(poke + a.poke)
    if a.shots:
        env["SR_SHOTSTEP"] = a.shots
    env.update(kv.split("=", 1) for kv in a.env)
    log = os.path.join(d, "log.txt")
    with open(log, "w") as f, open(os.path.join(d, "out.txt"), "w") as o:
        si = subprocess.STARTUPINFO()
        si.dwFlags, si.wShowWindow = 1, 0
        p = subprocess.Popen([os.path.abspath(a.exe), os.path.abspath(a.iso)], cwd=d, env=env, stdout=o, stderr=f, startupinfo=si)
        end, why = time.time() + 60 * a.minutes, "time is up"
        while time.time() < end:
            time.sleep(1)
            t = open(log, errors="replace").read() + open(os.path.join(d, "out.txt"), errors="replace").read()
            if p.poll() is not None:
                why = "the game ended by itself (%s)" % p.returncode
                break
            fin = re.findall(r"\[cpulog\] finish racer (\d)", t)
            if len(set(fin)) >= 8 or "[cpulog] race over" in t:
                why = "finished"
                break
        if p.poll() is None:
            p.kill()
            p.wait()
    os.remove(os.path.join(d, "card.raw"))
    lines = [l for l in t.splitlines() if "[cpulog]" in l]
    return track, level, why, lines




def summary(lines):
    """one line per racer: time, laps, boosts a lap, air, speed, tricks a lap and their mean air reward"""
    val = [20, 30, 40, 45, 50, 60, 100]
    r = {}
    for l in lines:
        m = re.search(r"(lap|finish) racer (\d) cpu (\d) char (\d+) gear (\d+) lap (\d+) time ([\d.]+) lap ([\d.]+) boosts (\d+) air ([\d.]+) speed ([\d.]+) "
                      r"help (-?[\d.]+) tricks (\d+) ranks C(\d+) B(\d+) A(\d+) AA(\d+) S(\d+) SS(\d+) X(\d+) rails (\d+) flies (\d+) foot (\d+) falls (\d+)", l)
        if not m:
            continue
        g = m.groups()
        e = r.setdefault(int(g[1]), {"cpu": g[2], "char": g[3], "gear": g[4], "laps": [], "t": None})
        if g[0] == "finish":
            e["t"] = float(g[6])
        else:
            e["laps"].append([float(x) for x in g[7:]])
    out, times = [], []
    for n, e in sorted(r.items(), key=lambda x: x[1]["t"] or 1e9):
        L = e["laps"]
        if not L:
            continue
        k = len(L)
        ranks = [sum(x[6 + i] for x in L) for i in range(7)]
        tr = sum(ranks) or 1
        out.append("  %s racer %d char %2s gear %2s  time %s  laps %s  boosts/lap %.1f  air %3.0f%%  km/h %3.0f  help %+4.0f  tricks/lap %.1f (air %2.0fk)  rails %d flies %d foot %d falls %d" % (
            "CPU" if e["cpu"] == "1" else "P1 ", n, e["char"], e["gear"], "%6.1f" % e["t"] if e["t"] else "   -  ", " ".join("%.1f" % x[0] for x in L),
            sum(x[1] for x in L) / k, 100 * sum(x[2] for x in L) / k, sum(x[3] for x in L) / k, sum(x[4] for x in L) / k, sum(x[5] for x in L) / k,
            sum(a * b for a, b in zip(val, ranks)) / tr, sum(x[13] for x in L), sum(x[14] for x in L), sum(x[15] for x in L), sum(x[16] for x in L)))
        if e["cpu"] == "1" and e["t"]:
            times.append((e["t"], sum(x[1] for x in L) / k, sum(x[4] for x in L) / k))
    p1 = r.get(0, {}).get("t")
    if times:
        t = sorted(x[0] for x in times)
        out.append("  -- CPU best %.1f  mean %.1f  last %.1f  | P1 %s | boosts/lap %.1f  help %+.0f km/h  falls %d  finished %d/7" % (
            t[0], sum(t) / len(t), t[-1], p1, sum(x[1] for x in times) / len(times), sum(x[2] for x in times) / len(times), sum(x[16] for e in r.values() if e["cpu"] == "1" for x in e["laps"]), len(t)))
    return out


jobs = [(int(t), int(l)) for t in a.tracks.split(",") for l in a.levels.split(",")]
with cf.ThreadPoolExecutor(a.jobs) as ex:
    for track, level, why, lines in ex.map(lambda j: run(*j), jobs):
        print("== track %d level %d: %s" % (track, level, why))
        print("\n".join(summary(lines)))
        sys.stdout.flush()
