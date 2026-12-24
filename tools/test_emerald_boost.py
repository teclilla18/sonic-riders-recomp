"""PC check of the Chaos Emerald options (25-ring boost, 60-ring start, Limit Break and its parts).

    python tools/test_emerald_boost.py [--exe build/host-mingw/sonicriders.exe] [--iso <disc image>] [--only <case>]
    python tools/test_emerald_boost.py --online [--relay-exe build/riders-relay.exe] [--only <case>]

Each case is one minimized offline race on the generated online save (everything unlocked; no save of yours is
touched): the script picks the character and the Chaos Emerald at Player Entry, rides forward and taps B. Player 1
is driven by the script, not by the game's AI (the usual rule for offline test races): a racer with the CPU flag
never pays rings on the Chaos Emerald, so there would be nothing to measure. A case passes when the log's
"[levels] racer 0: a boost costs N rings" line, every ring drop of a boost and the rings at the start match what its
settings should give.
The last case races a board (no Chaos Emerald) with the option on and off: both recordings must be equal.

--online: two copies go through the in-game Online menu by themselves (SR_AUTO_ONLINE, a private relay on this PC,
built with `go build -o ../../build/riders-relay.exe .` in server/relay): the host races Super Sonic, the guest
Super Shadow, both drive and boost like a player (SR_AUTO_DRIVE). Host and guest have different settings of their
own; a case passes when both machines race the host's options, name the same boost cost, start with the same rings,
show the same ring history for both racers and report no desync.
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


def online(args, name, host_lines, guest_lines, opts, named, drop, start):
    """One room: host = Super Sonic, guest = Super Shadow. Returns the list of problems (empty = pass)."""
    out = (args.out / name).resolve()
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    port = args.relay_port
    relay_log = (out / "relay.log").open("wb")
    relay = subprocess.Popen([str(args.relay_exe), "-udp", f"127.0.0.1:{port}", "-status", f"127.0.0.1:{port + 1}", "-debug"],
                             stdout=relay_log, stderr=relay_log, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    games, logs = [], []
    words = [0x81A0D740 + i * 0x1080 + 0xB98 for i in range(2)]
    try:
        time.sleep(1)
        for i, (role, pick, lines) in enumerate((("host", "0,17", host_lines), ("join", "10,19", guest_lines))):
            d = out / f"p{i + 1}"
            (d / "saves").mkdir(parents=True)
            (d / "build").mkdir()
            (d / "saves/settings.ini").write_text(
                f"pc_scale=1\nupdate_check=0\nonline_name=Test{role}\nring_cap_999=1\nring_replenish=1\n"
                + "".join(f"{s}\n" for s in lines))
            (d / "sample.txt").write_text("".join(f"{w:08X}\n" for w in words))
            env = {k: v for k, v in os.environ.items() if not k.startswith("SR_")}
            env.update(SR_WINDOW="640x480", SR_MINIMIZED="1", SR_NOGAMEPADS="1", SR_NOAUDIO="1", SR_NOTIP="1", SR_LOGSYNC="1",
                       SR_MENULOG="1", SR_AUTO_ONLINE=role, SR_AUTO_DRIVE="1", SR_AUTO_PICK=pick,
                       SR_RELAY=f"127.0.0.1:{port}", SR_AUTO_SHOT="2400,4200",
                       SR_RAMHASH="200000", SR_RAMHASH_BLOCKS="none", SR_RAMSAMPLE=str(d / "sample.txt"))
            logs.append(d / "log.txt")
            f = logs[-1].open("wb")
            games.append((subprocess.Popen([str(args.exe), str(args.iso)], cwd=d, env=env, stdout=f, stderr=f), f))
            print(f"  {name}: {role} pid {games[-1][0].pid}", flush=True)
            time.sleep(4)
        deadline = time.monotonic() + args.timeout
        seen_at = 0
        while time.monotonic() < deadline and all(g.poll() is None for g, _ in games):
            texts = [p.read_text(errors="replace") for p in logs]
            if any("DESYNC" in t for t in texts):
                break
            boosted = all(any(int(a, 16) - int(b, 16) >= 10 for a, b in re.findall(r"\[ramsample\] step \d+ %08X (\w+) (\w+)" % w, t)
                              if int(a, 16)) for t in texts for w in words)
            if boosted and not seen_at:
                seen_at = time.monotonic()
            if seen_at and time.monotonic() - seen_at > 25:  # both racers boosted on both machines; race on a little
                break
            time.sleep(3)
    finally:
        for g, f in games:
            if g.poll() is None:
                g.kill()          # only the games this script started
                g.wait(timeout=20)
            f.close()
        relay.kill()
        relay.wait(timeout=20)
        relay_log.close()
    problems, history = [], []
    for path in logs:
        t = path.read_text(errors="replace")
        if "DESYNC" in t:
            problems.append(f"{path.parent.name}: DESYNC")
        got = re.findall(r"\[room-rules\] P\d+ .* emerald-opts=([0-9A-F]{2})", t)
        if not got or got[-1] != f"{opts:02X}":
            problems.append(f"{path.parent.name}: room options {got}, expected {opts:02X}")
        per = []
        for racer, w in enumerate(words):
            cost = [int(r) for r, fuel in re.findall(r"\[levels\] racer %d: a boost costs (\d+) rings \((\d+) fuel" % racer, t) if int(fuel)]
            rings = [(int(a, 16), int(b, 16)) for a, b in re.findall(r"\[ramsample\] step \d+ %08X (\w+) (\w+)" % w, t)]
            first = next((new for old, new in rings if old == 0 and new), -1)
            drops = [old - new for old, new in rings if old and old - new >= 10]
            if cost != [named] * len(cost) or bool(cost) != bool(named):
                problems.append(f"{path.parent.name}: racer {racer} log names {cost}, expected {named}")
            if first != start:
                problems.append(f"{path.parent.name}: racer {racer} started with {first} rings, expected {start}")
            if drop not in drops and drop + 1 not in drops:  # (a hit or a fall also takes rings in a free race)
                problems.append(f"{path.parent.name}: racer {racer} lost {drops} rings at a time, never the {drop} of a boost")
            per.append((first, drops, rings))
        history.append(per)
    if len(history) == 2:
        for racer in range(2):
            a, b = history[0][racer][2], history[1][racer][2]
            n = min(len(a), len(b))
            if n < 20 or a[:n] != b[:n]:
                problems.append(f"racer {racer}: the two machines' ring histories differ ({len(a)} / {len(b)} changes)")
        print(f"{'PASS' if not problems else 'FAIL'}: {name}: options {opts:02X} on both machines; Super Sonic started with "
              f"{history[0][0][0]} rings, ring losses {history[0][0][1]}; Super Shadow started with {history[0][1][0]}, ring "
              f"losses {history[0][1][1]}; same ring history on both machines ({min(len(history[0][0][2]), len(history[1][0][2]))} + "
              f"{min(len(history[0][1][2]), len(history[1][1][2]))} changes), no desync" + (f" -- {problems}" if problems else ""), flush=True)
    if not problems and not args.keep:
        shutil.rmtree(out)
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--exe", type=Path, default=ROOT / "build/host-mingw/sonicriders.exe")
    ap.add_argument("--iso", type=Path, default=None)
    ap.add_argument("--out", type=Path, default=ROOT / "build/emerald-boost-test")
    ap.add_argument("--only", default="")
    ap.add_argument("--keep", action="store_true", help="keep the run folders of passing cases too")
    ap.add_argument("--timeout", type=int, default=900)
    ap.add_argument("--online", action="store_true", help="run the two-machine room cases instead of the offline ones")
    ap.add_argument("--relay-exe", type=Path, default=ROOT / "build/riders-relay.exe")
    ap.add_argument("--relay-port", type=int, default=31590)
    args = ap.parse_args()
    args.exe = args.exe.resolve()
    if args.iso is None:
        images = sorted((ROOT / "baserom").glob("*.iso"))
        assert images, "no disc image in baserom/: pass --iso"
        args.iso = images[0]
    args.iso = args.iso.resolve()

    if args.online:
        args.relay_exe = args.relay_exe.resolve()
        # name, the host's own settings, the guest's own settings, then what BOTH machines must race:
        # the options byte (settings.h SUPER_OPT_*), the named cost, the ring drop of a boost, the rings at the start
        rooms = [
            ("room-defaults", [], [], 0x3F, 25, 25, 60),
            # Original rules (achievements.c) is for offline play: a room keeps its own rules
            ("room-host-original-rules", ["original_rules=1"], [], 0x3F, 25, 25, 60),
            ("room-guest-original-rules", [], ["original_rules=1"], 0x3F, 25, 25, 60),
            ("room-guest-has-options-off", [], ["emerald_boost_25=0", "emerald_start_60=0", "super_classic=1"], 0x3F, 25, 25, 60),
            ("room-host-has-25-ring-boost-off", ["emerald_boost_25=0"], [], 0x3E, 40, 40, 60),
            # (with a 30-ring start a 40-ring boost is rarely affordable: the start option is switched off here instead)
            ("room-host-limit-break-no-speed-30-start", ["super_classic=1", "lb_speed=0", "emerald_start_60=0"], ["lb_cost=0"], 0x1D, 0, 18, 30),
        ]
        failed = [name for name, *rest in rooms if (not args.only or args.only in name) and online(args, name, *rest)]
        if not args.keep and args.out.exists() and not any(args.out.iterdir()):
            args.out.rmdir()
        print("ALL PASS" if not failed else f"FAILED: {failed}")
        return 1 if failed else 0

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
