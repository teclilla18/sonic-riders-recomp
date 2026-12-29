#!/usr/bin/env python3
"""State sync prototype (SR_SS, runtime/src/statesync.inc): race a room of PC copies and measure it.

    py -3 tools/test_state_sync.py --exe build/host-mingw/sonicriders.exe --iso <image.iso> --out build/ss/run1
        [--players 2-8] [--seat-ms 0,150] [--jitter-ms 10] [--loss 0.02] [--ss 0] [--extrap] [--race-frames 2400]
        [--leave <seat>:<race frame>] (that player closes the game in a race: with a goodbye)
        [--kill <seat>:<race frame>] (the game is killed: no goodbye)  [--dies <seat>] (it stops on its finish line)

Racers: the self-driving flow puts seat 1 on Sonic's Shoes and the others on Shadow's Shoes (--pick changes it); the
Running Gear's own files (--assets, default build/net/assets: running-shoes/ models and animations, effects, sounds)
are linked into every seat's folder so they race with their custom models and animations.

Starts a local online server (build/riders-relay.exe), one delay proxy per seat (tools/netem_proxy.py, --seat-ms =
one-way delay of each seat's line to the server) and the games, which drive themselves through the in-game Online
flow (SR_AUTO_ONLINE, SR_AUTO_DRIVE: every player steers like a person). With --ss 1 (default) the race runs on
state sync; with --ss 0 on lockstep, for comparison. Stops the games it started when the race has run
--race-frames frames, then reads the logs:
  - the [ss] summary lines (packets, bytes, age of the other racers);
  - the [sspos] lines: where every machine had every racer at the same race frame. The owner's machine is the
    truth; the distance on the other machines, and that distance in frames of travel, is what the players see.
Nothing here passes or fails a release: it prints numbers. The games run minimized, without sound or gamepads.
"""
import argparse
import math
import os
import re
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import netem_proxy  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--iso", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--relay-exe", type=Path, default=Path("build/riders-relay.exe"))
    ap.add_argument("--relay-port", type=int, default=17890)
    ap.add_argument("--players", type=int, default=2)
    ap.add_argument("--seat-ms", default="", help="one-way delay of each seat's line to the server, e.g. 0,150")
    ap.add_argument("--jitter-ms", type=float, default=0.0)
    ap.add_argument("--loss", type=float, default=0.0)
    ap.add_argument("--dark", action="append", default=[], help="<seat>:<every s>,<long s>,<from s>: that seat's line drops out "
                    "for a moment, again and again (a player's connection that comes and goes)")
    ap.add_argument("--ss", type=int, default=1, help="1 state sync, 0 classic (lockstep) races, -1 SR_SS not set at all")
    ap.add_argument("--extrap", action="store_true")
    ap.add_argument("--race-frames", type=int, default=2400)
    ap.add_argument("--shots", default="1500,2400,3000", help="race frames to take a picture at (state sync only)")
    ap.add_argument("--timeout", type=float, default=420)
    ap.add_argument("--env", action="append", default=[], help="extra KEY=VALUE for every game")
    ap.add_argument("--assets", type=Path, default=Path("build/net/assets"),
                    help="the Running Gear's own files (running-shoes/ models and animations, effect and sound files): "
                         "hard-linked into every seat's folder, so the Shoes race with their custom models and animations")
    ap.add_argument("--setting", action="append", default=[],
                    help="KEY=VALUE line for every game's settings.ini, e.g. online_cpus=0 (the host's room rules)")
    ap.add_argument("--seat-assets", action="append", default=[],
                    help="<seat>:<folder>: that seat's game folder gets this folder's files instead of --assets "
                         "(a room where not every player has the same added characters)")
    ap.add_argument("--pick", action="append", default=[],
                    help="<seat>:<SR_AUTO_PICK value>, e.g. 1:0,-1,soap (Sonic's Soap Shoes) or 2:10,19 (Super Shadow); "
                         "default: seat 1 Sonic's Shoes, the others Shadow's Shoes")
    ap.add_argument("--seat-env", action="append", default=[], help="extra <seat>:KEY=VALUE for one game, e.g. 1:SR_CAMTARGET=2")
    ap.add_argument("--real-server", action="store_true",
                    help="no local server and no delay proxies: the games use the online server built into them "
                         "(this branch's builds have their own online version number, so only they can meet)")
    ap.add_argument("--cpu-seat", action="append", default=[], type=int,
                    help="<seat>: the game's own CPU drives that seat's racer (SR_AUTO_CPU instead of SR_AUTO_DRIVE): "
                         "it laps like a real racer, for full-length races")
    ap.add_argument("--direct", action="store_true",
                    help="let the games link up directly (they are on one network, so they would, and the delay "
                         "proxies would be passed by); default: SR_DIRECT=0, everything through the proxies")
    ap.add_argument("--leave", action="append", default=[],
                    help="<seat>:<race frame>: that seat's window is asked to close once it has logged that race frame "
                         "(a player who closes the game: it says goodbye to the room first); the run goes on")
    ap.add_argument("--dies", action="append", default=[], type=int,
                    help="<seat>: that seat's game stops by itself the moment its player passes the finish line, "
                         "before anyone is told (SR_SS_TEST_DIE); the run goes on with the others")
    ap.add_argument("--kill", action="append", default=[],
                    help="<seat>:<race frame>: close that seat's game without a goodbye once it has logged that race "
                         "frame (a player who leaves in the middle of a race); the run goes on with the others")
    args = ap.parse_args()

    root = args.out.resolve()
    if root.exists():
        raise SystemExit(f"Use a new folder: {root} exists")
    root.mkdir(parents=True)
    delays = [float(x) for x in args.seat_ms.split(",")] if args.seat_ms else [0.0] * args.players
    delays += [0.0] * (args.players - len(delays))
    relay_log = (root / "relay.log").open("wb")
    relay = None if args.real_server else subprocess.Popen(
        [str(args.relay_exe.resolve()), "-udp", f"127.0.0.1:{args.relay_port}",
         "-status", f"127.0.0.1:{args.relay_port + 1}", "-debug"], stdout=relay_log, stderr=relay_log,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    proxies, games, logs = [], [], []
    killed = set()
    try:
        for i in range(0 if args.real_server else args.players):
            px = netem_proxy.Proxy(("127.0.0.1", args.relay_port + 10 + i), ("127.0.0.1", args.relay_port),
                                   delays[i], args.jitter_ms, args.loss, seed=1 + i)
            for d in args.dark:
                if int(d.split(":")[0]) == i + 1:
                    px.dark = tuple(float(v) for v in d.split(":")[1].split(","))
            threading.Thread(target=px.run, daemon=True).start()
            proxies.append(px)
        for i in range(args.players):
            out = root / f"p{i + 1}"
            (out / "saves").mkdir(parents=True)
            (out / "build").mkdir()
            (out / "saves/settings.ini").write_text(f"online_name=Test{i + 1}\npc_scale=1\nupdate_check=0\n" +
                                                    "".join(s + "\n" for s in args.setting))
            assets = args.assets
            for sa in args.seat_assets:
                if sa.split(":", 1)[0] == str(i + 1):
                    assets = Path(sa.split(":", 1)[1])
            if assets.is_dir():  # the game reads them from its working folder
                for src in assets.rglob("*"):
                    dst = out / src.relative_to(assets)
                    if src.is_dir():
                        dst.mkdir(parents=True, exist_ok=True)
                    else:
                        dst.parent.mkdir(parents=True, exist_ok=True)
                        try:
                            os.link(src, dst)
                        except OSError:
                            import shutil
                            shutil.copy2(src, dst)
            elif i == 0:
                print(f"NOTE: no Running Gear files at {args.assets}: the Shoes race without their custom models and animations", flush=True)
            env = {k: v for k, v in os.environ.items() if not k.startswith("SR_")}
            env.update(SR_WINDOW="1280x720", SR_MINIMIZED="1", SR_LOGSYNC="1", SR_NOAUDIO="1", SR_NOGAMEPADS="1",
                       SR_SCREEN="3", SR_FRAMERATE="0", SR_FPS="0", SR_UPDATECHECK="0",
                       SR_AUTO_ONLINE="host" if i == 0 else "join",
                       SR_AUTO_PLAYERS=str(args.players), SR_AUTO_DRIVE="1", SR_SS=str(args.ss), SR_SS_LOG="300",
                       SR_SS_SHOT=args.shots, SR_SS_EXTRAP="1" if args.extrap else "0")
            if not args.real_server:
                env["SR_RELAY"] = f"127.0.0.1:{args.relay_port + 10 + i}"
                if not args.direct:
                    env["SR_DIRECT"] = "0"
            if i + 1 in args.cpu_seat:
                del env["SR_AUTO_DRIVE"]
                env["SR_AUTO_CPU"] = "1"
            if args.ss < 0:  # as a player has it: no SR_SS at all (state sync unless the host says classic)
                del env["SR_SS"]
            for kv in args.env:
                k, v = kv.split("=", 1)
                env[k] = v
            if i + 1 in args.dies:
                env["SR_SS_TEST_DIE"] = "1"
            for item in args.pick:
                seat, value = item.split(":", 1)
                if int(seat) == i + 1:
                    env["SR_AUTO_PICK"] = value
            for item in args.seat_env:
                seat, kv = item.split(":", 1)
                if int(seat) == i + 1:
                    k, v = kv.split("=", 1)
                    env[k] = v
            log = out / "sonicriders.log"
            logs.append(log)
            games.append(subprocess.Popen([str(args.exe.resolve()), str(args.iso.resolve())], cwd=out, env=env,
                                          stdout=log.open("wb"), stderr=subprocess.STDOUT))
            print(f"seat {i + 1}: pid {games[-1].pid}, line delay {delays[i]:.0f} ms", flush=True)
            time.sleep(3 if i == 0 else 1)
        deadline = time.monotonic() + args.timeout
        said = set()
        kills = {int(k.split(":")[0]): (int(k.split(":")[1]), False) for k in args.kill}
        kills.update({int(k.split(":")[0]): (int(k.split(":")[1]), True) for k in args.leave})
        race_seen = {}
        marks = ("[auto] opening Online", "[auto] starting the room", "[ss] frame", "state sync on", "session ended",
                 "no longer match", "crash", "Exception", "[ssfin]", "crossed the finish line", "[standings]",
                 "end-of-race menu", "DESYNC", "desync", "[ssdiag]")
        while time.monotonic() < deadline:
            time.sleep(2)
            texts = [p.read_text(errors="replace") if p.exists() else "" for p in logs]
            for i, t in enumerate(texts):
                for line in t.splitlines():
                    if any(m in line for m in marks) and (i, line) not in said:
                        said.add((i, line))
                        print(f"p{i + 1}: {line[:230]}", flush=True)
            for seat, (at, politely) in kills.items():
                if args.ss:
                    now_at = max([int(x) for x in re.findall(r"\[sspos\] r=(\d+) ", texts[seat - 1])] or [0])
                else:  # lockstep logs no race frames: count from the moment its log shows the race running
                    if seat not in race_seen and "race phase E" in texts[seat - 1]:
                        race_seen[seat] = time.monotonic()
                    now_at = int((time.monotonic() - race_seen[seat]) * 60) if seat in race_seen else 0
                if seat not in killed and now_at >= at:
                    if politely:  # WM_CLOSE to that one process's window: the game ends its session with a goodbye
                        subprocess.run(["taskkill", "/PID", str(games[seat - 1].pid)], capture_output=True)
                    else:
                        games[seat - 1].terminate()
                    killed.add(seat)
                    print(f"{'CLOSED the window' if politely else 'KILLED the game'} of seat {seat} at its race frame {at} or later "
                          f"({'with' if politely else 'no'} goodbye)", flush=True)
            for seat in args.dies:
                if seat not in killed and games[seat - 1].poll() is not None:
                    killed.add(seat)
                    print(f"the game of seat {seat} stopped by itself at its finish line (as asked)", flush=True)
            dead = [i + 1 for i, g in enumerate(games) if g.poll() is not None and i + 1 not in killed]
            if dead:
                print(f"STOPPED EARLY: game of seat {dead} exited", flush=True)
                break
            if args.ss:
                done = [max([int(x) for x in re.findall(r"\[sspos\] r=(\d+) ", t)] or [0]) for t in texts]
            else:  # lockstep: the session frame since the race phase began is not logged; count [net] frames
                done = [max([int(x) for x in re.findall(r"\[net\] frame (\d+): waited", t)] or [0]) - 3000 for t in texts]
            if min(d for i, d in enumerate(done) if i + 1 not in killed) >= args.race_frames:
                break
        else:
            print("TIMEOUT", flush=True)
    finally:
        for g in games:
            if g.poll() is None:
                g.terminate()
        for g in games:
            try:
                g.wait(timeout=10)
            except subprocess.TimeoutExpired:
                g.kill()
        if relay:
            relay.terminate()
        for px in proxies:
            px.stop()
        print("games still running:", sum(g.poll() is None for g in games), flush=True)
    report(logs, killed)


def report(logs, killed=()):
    texts = [p.read_text(errors="replace") for p in logs]
    for i, t in enumerate(texts):
        ss = [line for line in t.splitlines() if line.startswith("[ss] frame") and "sent" in line]
        for line in ss[-2:]:
            print(f"p{i + 1}: {line}")
        sent = [(float(a), float(b)) for a, b in re.findall(r"sent ([\d.]+) packets, (\d+) bytes a frame", "\n".join(ss))]
        if sent:
            print(f"p{i + 1}: data sent, mean of {len(sent)} summaries: {sum(b for _, b in sent) / len(sent) * 60 / 1000:.1f} KB/s "
                  f"in {sum(a for a, _ in sent) / len(sent) * 60:.0f} packets a second")
        waits = re.findall(r"\[net\] frame \d+: waited ([\d.]+) ms per frame", t)
        if waits:
            print(f"p{i + 1}: lockstep waits per frame (ms), last five: {waits[-5:]}")
        for line in t.splitlines():
            if "holds an address" in line:
                print(f"p{i + 1}: {line[:140]}")
    ends = [re.findall(r"\[ssfin\] race \w+ ended with the places \(racers 1-\d+\):([ \d]+)", t) for t in texts]
    for k in range(max((len(e) for e in ends), default=0)):
        rows = [e[k].strip() if k < len(e) else "(left)" if i + 1 in killed else "(not reached)" for i, e in enumerate(ends)]
        stay = [r for i, r in enumerate(rows) if not (i + 1 in killed and r == "(left)")]
        same = all(r == stay[0] for r in stay)
        there = [r for r in stay if r != "(not reached)"]
        cut = len(there) < len(stay) and all(r == there[0] for r in there)  # the run's time was up in this race
        verdict = "the same on every machine" if same else "the run ended before every machine got there" if cut else "DIFFERENT"
        print(f"race {k + 1}: final places of racers 1-8: {' | '.join(rows)}  -> {verdict}")
    # SR_SS_EVLOG=1: what happened to each racer (item box, ring, caught, knocked) as its owner's machine saw it,
    # against what the other machines saw happen to their copy of it (one race only).
    # Events are compared within one race: the race frame gets the race's number in front (race 2, frame 1040 ->
    # 2001040), so events of different races never pair up (they did, and showed as "missed").
    evs = []
    for t in texts:
        race, ev = 0, []
        for line in t.splitlines():
            if "state sync on" in line:
                race += 1
            m = re.search(r"\[ssev\] r=(\d+) racer=(\d+) own=(\d) kind=(\d+) a=(-?\d+) b=(\d+) x=(\S+) y=(\S+) z=(\S+)", line)
            if m:
                ev.append((int(m[1]) + race * 1000000, int(m[2]), int(m[3]), int(m[4]), (float(m[7]), float(m[8]), float(m[9])), int(m[5]), int(m[6])))
        evs.append(ev)
    names = {2010: "item boxes", 2100: "rings", 2020: "caught by another racer's object", 1: "knocked by a powered-up racer"}
    owned = [{int(x) for x in re.findall(r"\[sspos\] r=\d+ racer=(\d+) own=1", t)} for t in texts]
    # A seat that left: its racer changed owner in the middle of the run and its log stops there. The comparisons
    # below are between machines that stayed, about racers that kept their owner.
    moved = set().union(*[owned[k - 1] for k in killed if k - 1 < len(owned)]) if killed else set()
    owned = [set() if i + 1 in killed else o - moved for i, o in enumerate(owned)]
    if moved:
        print(f"seats {sorted(killed)} left: racers {sorted(moved)} changed owner and are left out of the comparisons below")
    if any(evs):
        # Bumps (kind 3: the game worked out a push here, racer = the pushed one, a = the pusher, b = 1 the pusher is
        # ours; kind 4: a push another machine told us of happened to our racer). What the pusher's machine saw its
        # racers do to another machine's racers, against what really happened to those racers on their own machine.
        for i, ev in enumerate(evs):
            for j, other in enumerate(evs):
                if j == i:
                    continue
                gave = [e for e in ev if e[3] == 3 and e[5] in owned[i] and e[1] in owned[j]]
                got = [e for e in other if e[1] in owned[j] and e[5] in owned[i] and e[3] == 4]
                # what the pushed racer's own machine worked out by itself with its copy of the pusher: not applied
                # there (the pusher's machine decides), so a push the pushed player saw coming and did not get
                alone = [e for e in other if e[1] in owned[j] and e[5] in owned[i] and e[3] == 3]
                used, gaps = set(), []
                for t in gave:
                    best = None
                    for k, e in enumerate(got):
                        if k in used or e[1] != t[1] or e[5] != t[5] or abs(e[0] - t[0]) > 45:
                            continue
                        if best is None or abs(e[0] - t[0]) < abs(got[best][0] - t[0]):
                            best = k
                    if best is not None:
                        used.add(best)
                        gaps.append(got[best][0] - t[0])
                both = sum(1 for e in alone if any(t[1] == e[1] and t[5] == e[5] and abs(t[0] - e[0]) <= 45 for t in gave))
                if gave or got or alone:
                    gap = f" ({sum(gaps) / len(gaps):+.1f} frames apart on average)" if gaps else ""
                    print(f"bumps: p{i + 1}'s racers pushed p{j + 1}'s racers on {len(gave)} frames on p{i + 1}'s screen; {len(used)} of them "
                          f"were applied to the real racer on p{j + 1}{gap}, {len(gave) - len(used)} were not, {len(got) - len(used)} "
                          f"were applied without one; p{j + 1} by itself saw such a push on {len(alone)} frames "
                          f"({both} near one that p{i + 1} told, {len(alone) - both} that p{i + 1} never saw: no push for anyone)")
        for kind in sorted({e[3] for ev in evs for e in ev} - {3, 4}):
            for i, ev in enumerate(evs):
                truth = [e for e in ev if e[1] in owned[i] and e[3] == kind]
                for j, other in enumerate(evs):
                    if j == i or j + 1 in killed:
                        continue
                    seen = [e for e in other if e[1] in owned[i] and e[3] == kind]
                    used, gaps, both = set(), [], 0
                    theirs = [e for e in other if e[1] in owned[j] and e[3] == kind]  # what p(j+1)'s own racers took
                    for t in truth:
                        best = None
                        for k, e in enumerate(seen):
                            if k in used or e[1] != t[1] or abs(e[0] - t[0]) > 45 or math.dist(e[4], t[4]) > 25:
                                continue
                            if best is None or abs(e[0] - t[0]) < abs(seen[best][0] - t[0]):
                                best = k
                        if best is not None:
                            used.add(best)
                            gaps.append(seen[best][0] - t[0])
                        elif any(abs(e[0] - t[0]) <= 90 and math.dist(e[4], t[4]) <= 8 for e in theirs):
                            both += 1  # the same one, taken by a racer of each machine inside the delay: both have it
                    if truth or seen:
                        gap = f" ({sum(gaps) / len(gaps):+.1f} frames apart on average)" if gaps else ""
                        twice = f" ({both} of them a racer of p{j + 1} took at the same place and time: taken twice)" if both else ""
                        print(f"{names.get(kind, kind)}: p{i + 1}'s racers had {len(truth)}; p{j + 1} saw {len(used)} of them happen "
                              f"to its copies{gap}, missed {len(truth) - len(used)}{twice}, and saw {len(seen) - len(used)} that did not happen")
    pos = []  # per machine: {(race frame, racer): (own, lap, x, y, z)}
    for t in texts:
        d = {}
        for m in re.finditer(r"\[sspos\] r=(\d+) racer=(\d+) own=(\d) lap=(\d+) x=(\S+) y=(\S+) z=(\S+)", t):
            d[(int(m[1]), int(m[2]))] = (int(m[3]), int(m[4]), float(m[5]), float(m[6]), float(m[7]))
        pos.append(d)
    # Pictures: the game draws another racer as a full model only near the view's own racer (the multiplayer scene's
    # distance / section cut, docs/notes/eight-players.md), in lockstep too. With SR_CAMTARGET on a far racer the
    # picture shows its marker alone: that is the game's rule, not a missing model.
    for i, t in enumerate(texts):
        for m in re.finditer(r"\[ss\] picture at race frame (\d+)", t):
            f = int(m[1]) - int(m[1]) % 30
            own = [k[1] for k, v in pos[i].items() if k[0] == f and v[0]]
            other = [k[1] for k, v in pos[i].items() if k[0] == f and not v[0]]
            if own and other and (f, 1) in pos[i] and (f, 2) in pos[i]:
                d = math.dist(pos[i][(f, 1)][2:], pos[i][(f, 2)][2:])
                print(f"p{i + 1}: picture at race frame {m[1]}: racers 1 and 2 are {d:.0f} units apart"
                      f"{' (far: expect a marker, not a model, for the other one)' if d > 100 else ''}")
    racers = sorted({k[1] for d in pos for k in d})
    for racer in racers:
        owner = next((i for i, d in enumerate(pos) if any(k[1] == racer and v[0] for k, v in d.items())), None)
        if owner is None:
            continue
        truth = pos[owner]
        frames = sorted(k[0] for k in truth if k[1] == racer)
        speed = []
        for a, b in zip(frames, frames[1:]):
            speed.append(math.dist(truth[(a, racer)][2:], truth[(b, racer)][2:]) / (b - a))
        mean_speed = sum(speed) / len(speed) if speed else 0
        for i, d in enumerate(pos):
            if i == owner:
                continue
            errs, laps = [], 0
            for f in frames:
                if (f, racer) in d:
                    errs.append(math.dist(truth[(f, racer)][2:], d[(f, racer)][2:]))
                    laps += truth[(f, racer)][1] != d[(f, racer)][1]
            if not errs:
                continue
            errs.sort()
            mean = sum(errs) / len(errs)
            print(f"racer {racer} (owner p{owner + 1}) as p{i + 1} has it at the same race frame: {len(errs)} samples, "
                  f"distance mean {mean:.1f}, median {errs[len(errs) // 2]:.1f}, p95 {errs[int(len(errs) * .95)]:.1f}, "
                  f"max {errs[-1]:.1f} units; the racer moves {mean_speed:.2f} units a frame, so mean = "
                  f"{mean / mean_speed if mean_speed else 0:.1f} frames of travel; lap differed in {laps} samples")


if __name__ == "__main__":
    main()
