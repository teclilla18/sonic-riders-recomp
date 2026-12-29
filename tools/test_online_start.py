"""Loop the start of an online room: N self-driving copies on this PC through a private relay, again and again.

Each copy opens Online by itself (SR_AUTO_ONLINE), the host starts the room, and a start is good when every copy
logs a menu screen after "main menu reached" (the session's first frames went by). A start that does not get there
in --timeout seconds is kept in --out: every copy's log, the last lines, and with --lldb a native stack of every
copy, twice. Good starts are deleted. The script also counts the copies that entered their session with the game's
30 fps mode on (frame_pacing.c pacing_hand_over): before 2026-12-23 each of those froze the room.

  python tools/test_online_start.py --exe build/host-mingw/sonicriders.exe --iso <image.iso>
      --relay-exe build/riders-relay.exe --out build/online-start --players 4 --runs 25

The freeze on demand (must fail), and the same room with the fix (must pass, through a race):
  ... --players 2 --runs 1 --seat-env 2:SR_FRAMERATE=2 --env SR_TEST_NOPACEFIX=1 --timeout 90
  ... --players 2 --runs 1 --seat-env 2:SR_FRAMERATE=2 --env SR_AUTO_LASTLAP=2 --after 300 --until "race phase A"
A slow machine on the default frame rate: --seat-env 3:SR_TEST_GAME_LOAD_MS=20. Lines with delay: --seat-ms 20,35,50,80.
Only the games and the relay this script started are closed. Exit code 1 when a start was bad.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import netem_proxy  # noqa: E402

OK = re.compile(r"main menu reached[\s\S]*?\[menu\] frame \d+ t=[\d.]+ s: screen")
HANDED = "[pace] game time takes over with the game's 30 fps mode on"


def stacks(lldb, pid, out):
    try:
        r = subprocess.run([str(lldb), "--batch", "-p", str(pid), "-o", "thread backtrace all", "-o", "detach"],
                           capture_output=True, text=True, timeout=120, errors="replace")
        out.write_text(r.stdout + "\n--- stderr ---\n" + r.stderr)
    except Exception as e:  # noqa: BLE001
        out.write_text(f"lldb failed: {e}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--iso", required=True, type=Path)
    ap.add_argument("--seat-exe", action="append", default=[],
                    help="<seat>:<exe>: that copy runs another build (rooms of an old and a new version)")
    ap.add_argument("--relay-exe", required=True, type=Path)
    ap.add_argument("--lldb", type=Path, default=None)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--players", type=int, default=4)
    ap.add_argument("--runs", type=int, default=10)
    ap.add_argument("--port", type=int, default=17950)
    ap.add_argument("--stagger", type=float, default=1.0, help="seconds between starting two copies")
    ap.add_argument("--timeout", type=float, default=150)
    ap.add_argument("--after", type=float, default=0, help="seconds to keep a good room running after its start")
    ap.add_argument("--env", action="append", default=[])
    ap.add_argument("--keep-good", action="store_true")
    ap.add_argument("--until", default="", help="with --after: a regex every log must reach (then the run ends, good)")
    ap.add_argument("--seat-ms", default="", help="one-way delay of each copy's line to the relay, e.g. 20,35,50,80")
    ap.add_argument("--jitter-ms", type=float, default=0.0)
    ap.add_argument("--seat-env", action="append", default=[], help="<seat>:KEY=VALUE for one copy")
    ap.add_argument("--seat-setting", action="append", default=[], help="<seat>:key=value added to one copy's settings.ini")
    ap.add_argument("--extras", type=Path, default=None,
                    help="a play folder: its running-shoes/ and loose custom files (*.rrfx, *.rrsnd, *.rrpose, *.rrjetfx, "
                         "*.glb) are copied into every copy's folder, so Running Gear races look as they do for players")
    ap.add_argument("--seat-folder", action="append", default=[],
                    help="<seat>:<folder> copied into one copy's game folder (.../gear/<Name>, .../characters/<Name>): rooms "
                         "whose machines do not have the same added content")
    args = ap.parse_args()
    root = args.out.resolve()
    root.mkdir(parents=True, exist_ok=True)
    good = bad = handed = 0
    for run in range(1, args.runs + 1):
        d = root / f"r{run:03d}"
        if d.exists():
            shutil.rmtree(d)
        d.mkdir()
        relay_log = (d / "relay.log").open("wb")
        relay = subprocess.Popen([str(args.relay_exe.resolve()), "-udp", f"127.0.0.1:{args.port}",
                                  "-status", f"127.0.0.1:{args.port + 1}", "-debug"], stdout=relay_log, stderr=relay_log,
                                 creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        games, logs, files, proxies = [], [], [], []
        delays = [float(x) for x in args.seat_ms.split(",")] if args.seat_ms else []
        t0 = time.monotonic()
        ok = False
        try:
            for i in range(len(delays)):  # a line with delay per copy (tools/netem_proxy.py)
                px = netem_proxy.Proxy(("127.0.0.1", args.port + 2 + i), ("127.0.0.1", args.port), delays[i],
                                       args.jitter_ms, 0.0, seed=run * 16 + i)
                threading.Thread(target=px.run, daemon=True).start()
                proxies.append(px)
            time.sleep(0.5)
            for i in range(args.players):
                out = d / f"p{i + 1}"
                (out / "saves").mkdir(parents=True)
                (out / "build").mkdir()
                extra = "".join(s.split(":", 1)[1] + "\n" for s in args.seat_setting if int(s.split(":", 1)[0]) == i + 1)
                (out / "saves/settings.ini").write_text(f"online_name=Test{i + 1}\npc_scale=1\nupdate_check=0\n{extra}")
                if args.extras:
                    if (args.extras / "running-shoes").is_dir():
                        shutil.copytree(args.extras / "running-shoes", out / "running-shoes")
                    for pattern in ("*.rrfx", "*.rrsnd", "*.rrpose", "*.rrjetfx", "*.glb"):
                        for src in args.extras.glob(pattern):
                            shutil.copy2(src, out / src.name)
                for item in args.seat_folder:
                    seat, src = item.split(":", 1)
                    if int(seat) == i + 1:
                        shutil.copytree(src, out / Path(src).parent.name / Path(src).name)
                env = {k: v for k, v in os.environ.items() if not k.startswith("SR_")}
                env.update(SR_WINDOW="640x480", SR_MINIMIZED="1", SR_LOGSYNC="1", SR_NOAUDIO="1", SR_NOGAMEPADS="1",
                           SR_SCREEN="3", SR_UPDATECHECK="0", SR_NOTIP="1",
                           SR_AUTO_ONLINE="host" if i == 0 else "join", SR_AUTO_PLAYERS=str(args.players),
                           SR_AUTO_DRIVE="1", SR_RELAY=f"127.0.0.1:{args.port}")
                if i < len(delays):
                    env["SR_RELAY"] = f"127.0.0.1:{args.port + 2 + i}"
                for kv in args.env:
                    k, v = kv.split("=", 1)
                    env[k] = v
                for item in args.seat_env:
                    seat, kv = item.split(":", 1)
                    if int(seat) == i + 1:
                        k, v = kv.split("=", 1)
                        env[k] = v
                log = out / "sonicriders.log"
                logs.append(log)
                f = log.open("wb")
                files.append(f)
                games.append(subprocess.Popen([str(Path(dict(x.split(":", 1) for x in args.seat_exe).get(str(i + 1), args.exe)).resolve()), str(args.iso.resolve())], cwd=out, env=env,
                                              stdout=f, stderr=subprocess.STDOUT))
                time.sleep(args.stagger if i else max(args.stagger, 3))
            deadline = t0 + args.timeout
            why = "timeout"
            while time.monotonic() < deadline:
                time.sleep(1)
                texts = [p.read_text(errors="replace") for p in logs]
                if all(OK.search(t) for t in texts):
                    ok = True
                    break
                dead = [i + 1 for i, g in enumerate(games) if g.poll() is not None]
                if dead:
                    why = f"copy {dead} exited"
                    break
            took = time.monotonic() - t0
            handed += sum(HANDED in p.read_text(errors="replace") for p in logs)
            if ok and args.after:  # race on: any trouble word in a log, or a copy gone, makes the run bad
                end = time.monotonic() + args.after
                while time.monotonic() < end:
                    time.sleep(2)
                    texts = [p.read_text(errors="replace") for p in logs]
                    hit = [f"p{i + 1}: {m.group(0)}" for i, t in enumerate(texts)
                           for m in [re.search(r".*(DESYNC|no longer match|onnection lost|session ended).*", t)] if m]
                    gone = [i + 1 for i, g in enumerate(games) if g.poll() is not None]
                    if hit or gone:  # before --until: a room can part ways and still reach the wanted line
                        ok = False
                        why = "; ".join(hit)[:400] or f"copy {gone} exited"
                        break
                    if args.until and all(re.search(args.until, t) for t in texts):
                        break
                else:
                    if args.until:
                        ok = False
                        why = f"no '{args.until}' on every copy within {args.after:.0f} s of the start"
                took = time.monotonic() - t0
            if ok:
                good += 1
                print(f"run {run}: ok in {took:.0f} s   (good {good}, bad {bad})", flush=True)
            else:
                bad += 1
                texts = [p.read_text(errors="replace") for p in logs]
                state = []
                for i, t in enumerate(texts):
                    lines = t.splitlines()
                    last = [x for x in lines if not x.startswith("[det] retraces")][-1:] or [""]
                    state.append(f"p{i + 1}: {'ok' if OK.search(t) else 'NOT STARTED'}, {len(lines)} lines, last: {last[0][:150]}")
                print(f"run {run}: BAD ({why}) after {took:.0f} s   (good {good}, bad {bad})\n  " + "\n  ".join(state), flush=True)
                (d / "result.txt").write_text(f"{why}\n" + "\n".join(state) + "\npids " + " ".join(str(g.pid) for g in games))
                if args.lldb:
                    for i, g in enumerate(games):
                        if g.poll() is None:
                            stacks(args.lldb, g.pid, d / f"stack_p{i + 1}.txt")
                    time.sleep(3)  # a second sample of the copies that did not start: is the game thread moving?
                    for i, g in enumerate(games):
                        if g.poll() is None and not OK.search(texts[i]):
                            stacks(args.lldb, g.pid, d / f"stack_p{i + 1}_b.txt")
        finally:
            for g in games:
                if g.poll() is None:
                    g.terminate()
            for g in games:
                try:
                    g.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    g.kill()
                    g.wait(timeout=15)
            for f in files:
                f.close()
            for px in proxies:
                px.stop()
            time.sleep(0.3)  # their threads have left the sockets: free the ports for the next start
            for px in proxies:
                for s in [px.front] + list(px.owner):
                    try:
                        s.close()
                    except OSError:
                        pass
            relay.terminate()
            relay.wait(timeout=15)
            relay_log.close()
        if ok and not args.keep_good:
            shutil.rmtree(d, ignore_errors=True)
    print(f"DONE: {good} good, {bad} bad of {good + bad} starts ({args.players} players, stagger {args.stagger} s); "
          f"{handed} copies entered their session with the game's 30 fps mode on", flush=True)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
