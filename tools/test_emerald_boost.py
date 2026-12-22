"""PC check of the Chaos Emerald options (25-ring boost, 60-ring start, Limit Break and its parts).

    python tools/test_emerald_boost.py [--exe build/host-mingw/sonicriders.exe] [--iso <disc image>] [--only <case>]

Each case is one minimized offline race on the generated online save (everything unlocked; no save of yours is
touched): the script picks the character and the Chaos Emerald at Player Entry, rides forward and taps B. Player 1
is driven by the script, not by the game's AI (the usual rule for offline test races): a racer with the CPU flag
never pays rings on the Chaos Emerald, so there would be nothing to measure. A case passes when the log's
"[levels] racer 0: a boost costs N rings" line, every ring drop of a boost and the rings at the start match what its
settings should give.
The last case races a board (no Chaos Emerald) with the option on and off: both recordings must be equal.
It stops only the games it started. A run folder is deleted when its case passes (kept on a failure)."""
import argparse
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RINGS = 0x81A0D740 + 0xB98   # racer 0's ring count
GEAR_WORD = 0x81A0D740 + 0xB8  # bytes +0xB8..+0xBB: the low byte is the gear id
FUEL = 0x81A0D740 + 0x984    # racer 0's air / fuel (Chaos Emerald: 1100 a ring)
CHAOS_EMERALD = 18
GEAR_STEPS = {"sonic": 17, "shadow": 19}  # stick presses right on the gear list to reach the Chaos Emerald


def press(t, button):
    return [f"{t}:{button}", f"{t + 10}:-{button}"]


def route(who, emerald, frames):
    """SR_INPUT for SR_ONLINE_SAVE=1 SR_ONLINE_RULES=1 (opens at Track Select): Metal City, the character, the gear
    list moved right `emerald` times, then START. Returns the script and the step the first START is pressed at."""
    s = []
    for t in range(1600, 2000, 120):
        s += press(t, "A")
    t = 2080
    if who == "shadow":  # DOWN, RIGHT, RIGHT from Sonic on the full roster
        s += press(t, "DOWN") + press(t + 16, "RIGHT") + press(t + 32, "RIGHT")
        t += 60
    s += press(t, "A")
    t += 30
    for _ in range(emerald):
        s += [f"{t}:SX=127", f"{t + 10}:SX=0"]
        t += 30
    s += press(t + 10, "A")
    for k in range(1, 5):
        s += press(t + 50 + 120 * k, "A")
    start = t + 650
    for k in range(6):
        s += press(start + 120 * k, "START")
    go = start + 1150            # about where the countdown ends
    s.append(f"{go - 100}:SY=100")
    for tt in range(go, frames, 120):         # forward, weaving a little
        s += [f"{tt}:SX=-60", f"{tt + 50}:SX=60", f"{tt + 100}:SX=0"]
    for tt in range(go + 250, frames, 300):   # B: a boost every five seconds
        s += [f"{tt}:B", f"{tt + 6}:-B"]
    s.sort(key=lambda e: int(e.split(":")[0]))
    return ",".join(s), go


def run(args, name, who, emerald, settings, frames=None):
    out = (args.out / name).resolve()
    if out.exists():
        shutil.rmtree(out)
    (out / "saves").mkdir(parents=True)
    (out / "build").mkdir()
    (out / "saves/settings.ini").write_text(
        "pc_scale=1\nupdate_check=0\nring_cap_999=1\nring_replenish=1\nboost_hold=0\n" + "".join(f"{s}\n" for s in settings))
    (out / "sample.txt").write_text(f"{RINGS:08X}\n{GEAR_WORD:08X}\n")
    frames = frames or 0
    script, go = route(who, emerald, frames or 9000)
    frames = frames or go + 1100
    env = {k: v for k, v in os.environ.items() if not k.startswith("SR_")}
    env.update(SR_WINDOW="640x480", SR_MINIMIZED="1", SR_NOGAMEPADS="1", SR_NOAUDIO="1", SR_LOGSYNC="1",
               SR_FRAMERATE="0", SR_FPS="0", SR_ONLINE_SAVE="1", SR_ONLINE_RULES="1", SR_RECORD=str(out / "race.srr"),
               SR_RAMHASH=str(frames + 100), SR_RAMHASH_BLOCKS="none", SR_RAMSAMPLE=str(out / "sample.txt"),
               SR_INPUT=script, SR_SHOTSTEP=f"{go + 400}")
    if emerald:  # 100 rings just after the start, so several boosts can be paid
        env["SR_POKEAT"] = f"{go + 200}:{FUEL:08X}:{110000:08X}"
    log_path = out / "log.txt"
    with log_path.open("wb") as log:
        game = subprocess.Popen([str(args.exe), str(args.iso)], cwd=out, env=env, stdout=log, stderr=log)
        print(f"  {name}: game pid {game.pid}, to frame {frames}", flush=True)
        deadline = time.monotonic() + args.timeout
        done = 0
        try:
            while time.monotonic() < deadline and game.poll() is None:
                rec = out / "race.srr"
                done = (rec.stat().st_size - 64) // 16 if rec.exists() else 0
                if done >= frames:
                    break
                time.sleep(1)
        finally:
            if game.poll() is None:
                game.kill()          # only the game this script started
                game.wait(timeout=20)
    assert done >= frames, f"{name}: stopped at frame {done} of {frames} (see {out})"
    text = log_path.read_text(errors="replace")
    gear = [int(m[1], 16) & 0xFF for m in re.finditer(r"\[ramsample\] step \d+ %08X \w+ (\w+)" % GEAR_WORD, text)]
    rings = [(int(m[1]), int(m[2], 16), int(m[3], 16))
             for m in re.finditer(r"\[ramsample\] step (\d+) %08X (\w+) (\w+)" % RINGS, text)]
    drops = [old - new for step, old, new in rings if step > go and old - new >= 10]
    first = next((new for step, old, new in rings if old == 0 and new), -1)  # the rings the race loads with
    cost = re.findall(r"\[levels\] racer 0: a boost costs (\d+) rings \((\d+) fuel", text)
    cost = [int(r) for r, fuel in cost if int(fuel)]
    return {"out": out, "gear": gear[-1] if gear else -1, "drops": drops, "cost": cost, "start": first,
            "frames": (out / "race.srr").read_bytes()[64:64 + 16 * frames]}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--exe", type=Path, default=ROOT / "build/host-mingw/sonicriders.exe")
    ap.add_argument("--iso", type=Path, default=None)
    ap.add_argument("--out", type=Path, default=ROOT / "build/emerald-boost-test")
    ap.add_argument("--only", default="")
    ap.add_argument("--keep", action="store_true", help="keep the run folders of passing cases too")
    ap.add_argument("--timeout", type=int, default=900)
    args = ap.parse_args()
    args.exe = args.exe.resolve()
    if args.iso is None:
        images = sorted((ROOT / "baserom").glob("*.iso"))
        assert images, "no disc image in baserom/: pass --iso"
        args.iso = images[0]
    args.iso = args.iso.resolve()

    # name, character, settings, the ring cost the log names (0 = the gear's own cost), the ring drop of a boost,
    # the rings at the start (these races run with the online rules: 30 without the 60-ring start)
    cases = [
        ("sonic-default", "sonic", [], 25, 25, 60),
        ("sonic-options-off", "sonic", ["emerald_boost_25=0", "emerald_start_60=0"], 40, 40, 30),
        ("sonic-limit-break", "sonic", ["super_classic=1"], 0, 18, 60),
        ("sonic-limit-break-no-cheaper-boost", "sonic", ["super_classic=1", "lb_cost=0"], 25, 25, 60),
        ("sonic-limit-break-off-parts-ignored", "sonic", ["lb_cost=0", "lb_speed=0"], 25, 25, 60),
        ("shadow-default", "shadow", [], 25, 25, 60),
        ("shadow-options-off", "shadow", ["emerald_boost_25=0", "emerald_start_60=0"], 40, 40, 30),
        ("shadow-limit-break", "shadow", ["super_classic=1"], 0, 18, 60),
    ]
    failed = []
    for name, who, settings, named, drop, start in cases:
        if args.only and args.only not in name:
            continue
        r = run(args, name, who, GEAR_STEPS[who], settings)
        ok = (r["gear"] == CHAOS_EMERALD and r["start"] == start and r["drops"] and all(d in (drop, drop + 1) for d in r["drops"])
              and (r["cost"] == [named] * len(r["cost"]) and bool(r["cost"]) == bool(named)))
        print(f"{'PASS' if ok else 'FAIL'}: {name}: gear {r['gear']}, starts with {r['start']} rings (expected {start}), "
              f"log names {r['cost'] or 'the gear cost'}, boosts took {r['drops']} rings (expected {drop})", flush=True)
        if ok and not args.keep:
            shutil.rmtree(r["out"])
        if not ok:
            failed.append(name)
    if not args.only or "board" in args.only:
        a = run(args, "board-option-on", "sonic", 0, [], frames=5600)
        b = run(args, "board-option-off", "sonic", 0, ["emerald_boost_25=0", "emerald_start_60=0", "super_classic=1", "lb_cost=0"], frames=5600)
        ok = a["gear"] != CHAOS_EMERALD and a["frames"] == b["frames"] and len(set(a["frames"][i + 4:i + 8] for i in range(0, len(a["frames"]), 16))) > 1000
        print(f"{'PASS' if ok else 'FAIL'}: board: a racer on another gear plays the same with the options on and off "
              f"({len(a['frames']) // 16} equal frame records)", flush=True)
        if ok and not args.keep:
            shutil.rmtree(a["out"]); shutil.rmtree(b["out"])
        if not ok:
            failed.append("board")
    if not args.keep and args.out.exists() and not any(args.out.iterdir()):
        args.out.rmdir()
    print("ALL PASS" if not failed else f"FAILED: {failed}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
