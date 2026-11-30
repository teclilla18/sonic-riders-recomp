"""Run a minimized PC Online Beta race and compare the peers' full recordings."""
import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import re
import struct
import subprocess
import time

from net_route_2p import p1_online, p2_online


def verify_race_results(args, logs):
    if args.riders_plus:
        assigned = set()
        for path in logs:
            report = path.read_bytes()
            rules = re.search(rb"\[room-rules\] P(\d+) cap=999 hold=1 replenish=1 flight=1 super-classic=1", report)
            assert rules, f"Incorrect effective room settings in {path}"
            seat = int(rules[1])
            assigned.add(seat)
            for racer in range(args.players):
                for level in (4, 5):
                    assert f"[levels] racer {racer}: Lv. {level} ".encode() in report, (seat, racer, level)
        assert assigned == set(range(1, args.players + 1)), assigned
        print("PASS: room rules and both extended levels on every racer and peer")
    if args.finish:
        finishes = []
        for path in logs:
            pairs = re.findall(rb"\[net\] frame (\d+): player (\d+) crossed the finish line", path.read_bytes())
            finishes.append({int(player): int(frame) for frame, player in pairs if 4300 < int(frame) <= args.frames})
        # a player who left is a CPU racer from that frame (no finish line logged for them): only the others finish
        humans = args.players - (1 if args.leave_at else 0)
        assert len(finishes[0]) == humans and all(f == finishes[0] for f in finishes), finishes
        order = sorted(finishes[0], key=finishes[0].get)
        ranks = []
        for path in logs:
            rows = re.findall(rb"\[standings\] frame=\d+ seat=(\d+) rank=(\d+)", path.read_bytes())
            ranks.append({int(seat): int(rank) for seat, rank in rows})
        assert all(table == ranks[0] for table in ranks), ranks
        assert sorted(ranks[0].values()) == list(range(1, args.players + 1)), ranks
        for earlier, later in zip(order, order[1:]):
            if finishes[0][earlier] < finishes[0][later]:
                assert ranks[0][earlier] < ranks[0][later], ranks
        print(f"PASS: finish frames {finishes[0]}, places {ranks[0]}")


DAMM = ("0317598642", "7092154863", "4206871359", "1750983426", "6123045978",
        "3674209581", "5869720134", "8945362017", "9438617205", "2581436790")


def invite_code(ip, code_format):
    """The code a host at ip:7777 shows (inet.c): old = 10 digits, new = 10 digits + a Damm check digit."""
    a, b, c, d = (int(x) for x in ip.split("."))
    digits = f"{(a << 24) | (b << 16) | (c << 8) | d:010d}"
    if code_format == "old":
        return digits
    check = 0
    for ch in digits:
        check = int(DAMM[check][int(ch)])
    return digits + str(check)


def wait_for_code(log, timeout=90):
    """The private room code the host's game logged ("[relay] in a private room N, seat 1 of 2, code 1234567890")."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        found = re.search(rb"\[relay\] in a private room \d+, seat 1 of \d+, code (\d{10})", log.read_bytes() if log.exists() else b"")
        if found:
            return found[1].decode()
        time.sleep(.5)
    raise AssertionError(f"The host never logged a room code. See {log}.")


def start_relay(args, root):
    """The relay server on 127.0.0.1 (server/relay, built with go build -o build/riders-relay.exe ./server/relay)."""
    log = (root / "relay.log").open("wb")
    return subprocess.Popen([str(args.relay_exe.resolve()), "-udp", f"127.0.0.1:{args.relay_port}",
                             "-status", f"127.0.0.1:{args.relay_port + 1}", "-debug"], stdout=log, stderr=log,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))


def race(args):
    suffix = ("-mixed" if args.mixed else "") + ("-leave" if args.disconnect else "")
    root = args.out or Path("build/online-room-test") / f"{args.players}p-{args.mode}{suffix}"
    exe, iso = args.exe.resolve(), args.iso.resolve()
    common = {key: value for key, value in os.environ.items() if key not in ("SR_NET", "SR_ONLINE", "SR_LOBBY_TEST")}
    common.update(SR_WINDOW="1910x800", SR_MINIMIZED="1", SR_LOGSYNC="1",
                  SR_SCREEN="3", SR_SCREENSHOT="3900,4300,4900,5300",
                  SR_FRAMERATE="0", SR_FPS="0", SR_NET_PLAYERS=str(args.players))
    profiles = (("1910x800", "0", "0"), ("1068x600", "2", "0"),
                ("800x600", "0", "120"), ("960x600", "0", "45"))

    with ExitStack() as resources:
        processes, records, logs = [], [], []
        relay = None
        try:
            if args.mode == "relay":
                root.mkdir(parents=True, exist_ok=True)
                relay = start_relay(args, root)
            for slot in range(args.players):
                out = (root / f"p{slot + 1}").resolve()
                (out / "saves").mkdir(parents=True, exist_ok=True)
                (out / "build").mkdir(exist_ok=True)
                settings = f"online_name=TestPlayer{slot + 1}\npc_scale=1\nupdate_check=0\n"
                if args.riders_plus:
                    host = int(slot == 0)
                    settings += f"ring_cap_999={host}\nboost_hold=1\nring_replenish={host}\nsuper_flight={host}\nsuper_classic={host}\nauto_spin=1\n"
                (out / "saves/settings.ini").write_text(settings)
                recording = out / "race.srr"
                recording.unlink(missing_ok=True)
                records.append(recording)
                route = p1_online() if slot == 0 else p2_online("")
                # Stagger steering so each guest contributes a distinguishable input stream.
                route = [entry for entry in route if int(entry.split(":")[0]) < 4300]
                route += [f"{4300 + 25 * slot}:SY=100", f"{4400 + 25 * slot}:SX={60 - 35 * slot}",
                          f"{4480 + 25 * slot}:SX=0", f"{4600 + 25 * slot}:A", f"{4640 + 25 * slot}:-A"]
                if args.finish:
                    route.extend(entry for entry in p1_online() if int(entry.split(":")[0]) >= 4800)
                if args.press_a_from and slot == 0:  # player 1 owns the end-of-race menu: A on its first choice
                    for t in range(args.press_a_from, args.press_a_from + 2400, 120):
                        route += [f"{t}:A", f"{t + 6}:-A"]
                env = dict(common, SR_INPUT=",".join(route), SR_RECORD=str(recording))
                if args.riders_plus:
                    env["SR_LEVELLOG"] = "1"
                    env["SR_POKEAT"] = ",".join(
                        f"{step}:{0x81A0D740 + i * 0x1080 + 0xB98:08X}:{rings:08X}"
                        for step, rings in ((4400, 200), (4900, 300)) for i in range(args.players))
                if args.mixed:
                    window, framerate, fps = profiles[slot]
                    env.update(SR_SCREEN="3", SR_WINDOW=window, SR_FRAMERATE=framerate, SR_FPS=fps,
                               SR_SCREENSHOT="1900,2300,2900,3750,3900,4300,4900,5300,6300,8000",
                               SR_SHOTSTEP="4200,4850,5300")
                if args.mode == "lan":
                    env.update(SR_ONLINE="1", SR_LOBBY_TEST="host" if slot == 0 else "join:127.0.0.1")
                elif args.mode == "relay":
                    env.update(SR_ONLINE="1", SR_RELAY=f"127.0.0.1:{args.relay_port}")
                    if args.relay_join == "quick":
                        env["SR_LOBBY_TEST"] = "relay-quick"
                    elif args.relay_join == "browse":
                        env["SR_LOBBY_TEST"] = "relay-public" if slot == 0 else "relay-browse"
                    elif slot == 0:
                        env["SR_LOBBY_TEST"] = "relay-host"
                    else:
                        env["SR_LOBBY_TEST"] = "relay-join:" + wait_for_code(logs[0])
                elif args.mode == "inet":
                    env.update(SR_ONLINE="1", SR_INET_TEST_IP=args.inet_ip,
                               SR_LOBBY_TEST="inet-host" if slot == 0 else "inet-join:" + invite_code(args.inet_ip, args.code_format))
                else:
                    env["SR_NET"] = f"{'join' if slot else 'host'}:127.0.0.1:{args.port}"
                if args.finish:
                    env["SR_SHOTSTEP"] = "2500,3700,5200,5300,12000,19400,20000,24500"
                if args.shots:
                    env["SR_SHOTSTEP"] = args.shots
                logs.append(out / "sonicriders.log")
                log = resources.enter_context(logs[-1].open("wb"))
                processes.append(subprocess.Popen([str(exe), str(iso)], cwd=out, env=env, stdout=log, stderr=log))
                time.sleep(.45)
            width = 8 + 8 * args.players
            size = 64 + width * args.frames
            deadline = time.monotonic() + args.timeout
            left = False
            while time.monotonic() < deadline:
                if args.leave_at and not left and records[-1].exists() and (records[-1].stat().st_size - 64) // width >= args.leave_at:
                    processes[-1].kill()  # no goodbye: the host must notice the silence (SR_NET_TIMEOUT)
                    processes[-1].wait(timeout=10)
                    left = True
                    processes, records, logs = processes[:-1], records[:-1], logs[:-1]
                codes = [proc.poll() for proc in processes]
                assert all(code is None for code in codes), f"Game exited early with {codes}. See {root}."
                if all(path.exists() and path.stat().st_size >= size for path in records):
                    break
                time.sleep(.5)
            else:
                raise AssertionError(f"Only recorded {[max(0, (p.stat().st_size - 64) // width) if p.exists() else 0 for p in records]} frames. See {root}.")
            data = [path.read_bytes()[:size] for path in records]
            for recording in data:
                assert recording[:8] == b"SRINPUT1"
                assert struct.unpack_from("<I", recording, 12)[0] == args.players
            for i in range(args.frames):
                offset = 64 + i * width
                expected = data[0][offset:offset + width]
                assert all(d[offset:offset + width] == expected for d in data[1:]), f"Recording differs at frame {i + 1}"
            if args.frames >= 4800:
                inputs = [set() for _ in range(args.players)]
                for offset in range(64 + 4300 * width, 64 + 4800 * width, width):
                    for p in range(args.players):
                        inputs[p].add(data[0][offset + 10 + p * 8:offset + 12 + p * 8])
                assert all(len(sticks) > 1 for sticks in inputs), f"A port never steered. See {root}."
                assert len({frozenset(sticks) for sticks in inputs}) == args.players, "Steering streams should be distinct."
            print(f"PASS: {args.players} players over {args.mode}, {args.frames} matching input/checksum records per peer"
                  f"{f' ({len(records)} still racing after player {args.players} left)' if args.leave_at else ''}. {root}")
            if args.leave_at:
                seen = [re.search(rb"\[net\] frame (\d+): player %d left the session" % args.players, path.read_bytes())
                        for path in logs]
                assert all(seen) and len({m[1] for m in seen}) == 1, f"The departure was not seen in the same frame everywhere. See {root}."
                assert not any(b"[net] session ended at frame" in path.read_bytes() for path in logs), f"A session ended. See {root}."
                print(f"PASS: every remaining peer saw player {args.players} leave at frame {int(seen[0][1])} and kept racing.")
            verify_race_results(args, logs)
            if args.disconnect:
                processes[-1].terminate()
                processes[-1].wait(timeout=10)
                deadline = time.monotonic() + 16
                while time.monotonic() < deadline:
                    if all(b"[net] session ended at frame" in path.read_bytes() for path in logs[:-1]):
                        break
                    time.sleep(.5)
                else:
                    raise AssertionError(f"Remaining players did not all leave lockstep. See {root}.")
                print(f"PASS: remaining {args.players - 1} peers ended the session after the last guest disconnected.")
        finally:
            if relay:
                relay.terminate()
            for proc in processes:
                if proc.poll() is None:
                    proc.terminate()
            for proc in processes:
                proc.wait(timeout=10)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--iso", required=True, type=Path)
    parser.add_argument("--players", type=int, choices=(2, 3, 4), default=4)
    parser.add_argument("--mode", choices=("lan", "inet", "direct", "relay"), default="lan")
    parser.add_argument("--relay-exe", type=Path, default=Path("../build/riders-relay.exe"))
    parser.add_argument("--relay-port", type=int, default=17790)
    parser.add_argument("--relay-join", choices=("code", "quick", "browse"), default="code",
                        help="relay mode: join a private room by its code, find each other with quick race, or browse")
    parser.add_argument("--port", type=int, default=17888, help="port for direct connection tests")
    parser.add_argument("--inet-ip", default="127.0.0.1",
                        help="inet mode: the public address both copies pretend to have (a TEST-NET address such as "
                             "203.0.113.7 makes the joiner find the host through the same-house probe)")
    parser.add_argument("--code-format", choices=("old", "new"), default="old", help="inet mode: invite code format")
    parser.add_argument("--frames", type=int, default=5400)
    parser.add_argument("--riders-plus", action="store_true", help="test host rules and each seat crossing 200 and 300 rings")
    parser.add_argument("--finish", action="store_true", help="require every racer to finish within --frames")
    parser.add_argument("--mixed", action="store_true", help="different window ratios and picture rates")
    parser.add_argument("--out", type=Path, help="separate output folder for a diagnostic build")
    parser.add_argument("--press-a-from", type=int, default=0,
                        help="player 1 presses A every 2 s for 40 s from this frame (the end-of-race menu's first choice)")
    parser.add_argument("--shots", default="", help="SR_SHOTSTEP frames for every copy")
    parser.add_argument("--leave-at", type=int, default=0,
                        help="kill the last guest when its recording reaches this frame; the others must race on in sync")
    parser.add_argument("--disconnect", action="store_true", help="end a guest after the recording check")
    parser.add_argument("--timeout", type=float, default=250)
    race(parser.parse_args())
