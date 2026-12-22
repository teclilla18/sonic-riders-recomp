"""Run a minimized PC Online Beta race and compare the peers' full recordings."""
import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import re
import struct
import subprocess
import threading
import time

from net_route_2p import p1_online, p2_online, press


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
    if args.emerald is not None:
        # every machine races the host's Chaos Emerald options, and every Chaos Emerald racer pays the same boost cost
        for path in logs:
            report = path.read_text(errors="replace")
            opts = re.findall(r"\[room-rules\] P\d+ .* emerald-opts=([0-9A-F]{2})", report)
            assert opts and opts[-1] == f"{args.emerald_opts:02X}", f"Room options {opts} in {path}, expected {args.emerald_opts:02X}"
            for racer in range(min(args.players, 2)):
                named = [int(r) for r, fuel in re.findall(r"\[levels\] racer %d: a boost costs (\d+) rings \((\d+) fuel" % racer, report) if int(fuel)]
                assert named == [args.emerald] * len(named) and bool(named) == bool(args.emerald), (path, racer, named)
                word = 0x81A0D740 + racer * 0x1080 + 0xB98
                rings = [(int(a), int(b, 16), int(c, 16)) for a, b, c in
                         re.findall(r"\[ramsample\] step (\d+) %08X (\w+) (\w+)" % word, report)]
                drops = [old - new for step, old, new in rings if step > 4400 and old - new >= 10]
                want = args.emerald or 18  # 0 = the gear's own cost (Limit Break): about 18 rings
                assert drops and all(d in (want, want + 1) for d in drops), (path, racer, drops)
                first = next((new for step, old, new in rings if old == 0 and new), -1)
                assert first == args.emerald_start, f"{path}: racer {racer} started with {first} rings, expected {args.emerald_start}"
        print(f"PASS: every peer raced options {args.emerald_opts:02X}; Super Sonic and Super Shadow started with "
              f"{args.emerald_start} rings and paid {args.emerald or 'the gear cost (18)'} rings per boost on every machine")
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
    if args.relay_in_wsl:  # the Linux relay inside WSL: Windows reaches WSL (NAT), the other way may be firewalled
        return subprocess.Popen(["wsl.exe", "-d", args_distro(), "--", wsl_path(args.relay_in_wsl), "-udp",
                                 f"0.0.0.0:{args.relay_port}", "-status", f"127.0.0.1:{args.relay_port + 1}", "-debug"],
                                stdout=log, stderr=log)
    bind = "0.0.0.0" if args.linux_seats or args.mac_seats else "127.0.0.1"  # WSL guests reach it through the Windows host's address
    return subprocess.Popen([str(args.relay_exe.resolve()), "-udp", f"{bind}:{args.relay_port}",
                             "-status", f"127.0.0.1:{args.relay_port + 1}", "-debug"], stdout=log, stderr=log,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))


def wsl_path(path):
    """A Windows path as WSL sees it (drive C: becomes /mnt/c)."""
    text = str(Path(path).resolve()).replace("\\", "/")
    return "/mnt/" + text[0].lower() + text[2:]


def wsl_host_address():
    """The Windows host as WSL (NAT mode) reaches it: WSL's default route."""
    out = subprocess.run(["wsl.exe", "-d", args_distro(), "--", "ip", "route", "show", "default"],
                         capture_output=True, text=True).stdout
    return re.search(r"via (\d+\.\d+\.\d+\.\d+)", out)[1]


def wsl_own_address():
    out = subprocess.run(["wsl.exe", "-d", args_distro(), "--", "hostname", "-I"], capture_output=True, text=True).stdout
    return out.split()[0]


def relay_ip(args, linux, host_ip):
    if args.relay_in_wsl:
        return "127.0.0.1" if linux else wsl_own_address()
    return host_ip if linux else "127.0.0.1"


# --mac-seats: seats run on a Mac reached over ssh (host alias --mac-ssh, e.g. an ~/.ssh/config entry). The seat's
# folder is copied to ~/sr-online-test/p<n> there, the game runs with the seat's SR_* variables, its log comes back
# through ssh's output and its recording is fetched every few seconds. The Mac must have the same build (NET_COMPAT).
def mac_ip(alias):
    out = subprocess.run(["ssh", alias, "ipconfig getifaddr en0 || ipconfig getifaddr en1"], capture_output=True,
                         text=True, timeout=30).stdout.split()
    return out[0] if out else ""


def own_lan_ip(towards):
    import socket
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
        u.connect((towards, 9))
        return u.getsockname()[0]


def mac_fetch_loop(alias, remote, local, stop):
    while not stop.is_set():
        subprocess.run(["scp", "-q", f"{alias}:{remote}", str(local)], capture_output=True, timeout=60)
        stop.wait(3)


def args_distro():
    return os.environ.get("SR_WSL_DISTRO", "Ubuntu")


def race(args):
    suffix = ("-mixed" if args.mixed else "") + ("-leave" if args.disconnect else "")
    root = args.out or Path("build/online-room-test") / f"{args.players}p-{args.mode}{suffix}"
    exe, iso = args.exe.resolve(), args.iso.resolve()
    common = {key: value for key, value in os.environ.items() if key not in ("SR_NET", "SR_ONLINE", "SR_LOBBY_TEST")}
    common.update(SR_WINDOW="1910x800", SR_MINIMIZED="1", SR_LOGSYNC="1", SR_NOAUDIO="1",
                  SR_SCREEN="3", SR_SCREENSHOT="3900,4300,4900,5300",
                  SR_FRAMERATE="0", SR_FPS="0", SR_NET_PLAYERS=str(args.players))
    if args.window: common["SR_WINDOW"] = args.window  # e.g. 1280x720, to check layouts on other screen shapes
    if args.screen: common["SR_SCREEN"] = args.screen
    # NAT mode: WSL reaches Windows at its default route (the Windows firewall may still block it), and Windows
    # reaches WSL at WSL's own address; peers on the host's side of the line use 127.0.0.1
    host_ip = wsl_host_address() if args.linux_seats else "127.0.0.1"
    wsl_ip = wsl_own_address() if 1 in args.linux_seats else ""
    mac_addr = mac_ip(args.mac_ssh) if args.mac_seats else ""
    pc_addr = own_lan_ip(mac_addr) if mac_addr else ""
    if args.mac_seats:
        assert mac_addr, f"No address for the Mac ({args.mac_ssh})."
        subprocess.run(["ssh", args.mac_ssh, "pkill -f host-mac/sonicriders; rm -rf ~/sr-online-test; mkdir -p ~/sr-online-test"],
                       capture_output=True, timeout=60)
        print(f"Mac seats {args.mac_seats} on {mac_addr}; this PC is {pc_addr}")
    mac_stop = threading.Event()
    profiles = (("1910x800", "0", "0"), ("1068x600", "2", "0"),
                ("800x600", "0", "120"), ("960x600", "0", "45"))

    with ExitStack() as resources:
        processes, records, logs = [], [], []
        if args.coordinator:
            from online_coordinator import Coordinator
            if (args.mode != "direct" or args.linux_seats or args.frames < 6500 or root.exists()
                    or args.track != 1 or args.leave_at or args.disconnect or args.desync_at):
                raise ValueError("--coordinator requires direct local clients, Metal City, >=6500 frames, a fresh path and no exits or desyncs")
            coordinator = Coordinator(resources, args.port, args.players)
        relay = None
        netem = None
        seat_netem = []  # --netem-seat-ms: one proxy per seat, each with its own one-way delay
        try:
            if args.mode == "relay":
                root.mkdir(parents=True, exist_ok=True)
                relay = start_relay(args, root)
                if args.netem_delay_ms or args.netem_jitter_ms or args.netem_loss:
                    import netem_proxy  # tools/netem_proxy.py: delay / jitter / loss between the games and the relay
                    netem = netem_proxy.Proxy(("127.0.0.1", args.relay_port + 2), ("127.0.0.1", args.relay_port),
                                              args.netem_delay_ms, args.netem_jitter_ms, args.netem_loss, seed=1)
                    threading.Thread(target=netem.run, daemon=True).start()
                if args.netem_seat_ms:
                    import netem_proxy
                    for i, ms in enumerate(float(x) for x in args.netem_seat_ms.split(",")):
                        px = netem_proxy.Proxy(("127.0.0.1", args.relay_port + 10 + i), ("127.0.0.1", args.relay_port),
                                               ms, args.netem_jitter_ms, args.netem_loss, seed=1 + i)
                        threading.Thread(target=px.run, daemon=True).start()
                        seat_netem.append(px)
            for slot in range(args.players):
                out = (root / f"p{slot + 1}").resolve()
                (out / "saves").mkdir(parents=True, exist_ok=True)
                (out / "build").mkdir(exist_ok=True)
                settings = f"online_name=TestPlayer{slot + 1}\npc_scale=1\nupdate_check=0\n"
                if args.riders_plus:
                    host = int(slot == 0)
                    settings += f"ring_cap_999={host}\nboost_hold=1\nring_replenish={host}\nsuper_flight={host}\nsuper_classic={host}\nauto_spin=1\n"
                elif args.user_rules:  # the defaults most players race with: hold to boost, ring replenish, auto spin
                    settings += "ring_cap_999=1\nboost_hold=1\nring_replenish=1\nauto_spin=1\n"
                for extra in args.seat_setting:  # "2:running_shoes=0": one seat's own setting
                    seat, line = extra.split(":", 1)
                    if int(seat) == slot + 1:
                        settings += line + "\n"
                (out / "saves/settings.ini").write_text(settings)
                if args.extras:  # the optional local Shoes files (soap.glb, ...): read from the working folder
                    import shutil
                    src = args.extras / "running-shoes"
                    if src.is_dir() and not (out / "running-shoes").exists():
                        shutil.copytree(src, out / "running-shoes")
                recording = out / "race.srr"
                recording.unlink(missing_ok=True)
                records.append(recording)
                route = p1_online() if slot == 0 else p2_online("")
                # Stagger steering so each guest contributes a distinguishable input stream.
                route = [entry for entry in route if int(entry.split(":")[0]) < 4300]
                if args.shoes:  # user (2026-12-16): race the Running Shoes. Seats cycle Sonic's Shoes (Riders),
                    # Shadow's Shoes, Sonic's Shoes with X (Soap). Player Entry takes input from ~2030; player 1
                    # is in it already, a guest joins with A (2060; rooms of 5-8 seat everyone) and starts on Sonic. Shadow = DOWN, RIGHT,
                    # RIGHT from Sonic. On the gear list Sonic's Shoes = stick left once, Shadow's Shoes = stick
                    # right three times (the D-pad is often lost there); X on the OK card switches to the Soap shoes.
                    route = [e for e in route if not (1990 <= int(e.split(":")[0]) < 2750 and e.split(":")[1] in ("A", "-A"))]
                    pick = slot % 3
                    t = 2080 if slot == 0 else 2090
                    if slot and args.players <= 4:  # 5-8 seat rooms put every seat in Player Entry already
                        route += press(2060, "A")
                    if pick == 1:
                        route += press(t, "DOWN") + press(t + 16, "RIGHT") + press(t + 32, "RIGHT")
                        t += 60
                    route += press(t, "A")
                    t += 30
                    if pick == 1:
                        for k in range(3):
                            route += [f"{t + 30 * k}:SX=127", f"{t + 30 * k + 10}:SX=0"]
                        t += 90
                    else:
                        route += [f"{t}:SX=-127", f"{t + 12}:SX=0"]
                        t += 30
                    route += press(t, "A")  # gear confirmed: the OK card reads X (Riders / Soap shoes)
                    if pick == 2:
                        route += press(t + 50, "X")
                    for k in range(1, 5):
                        route += press(t + 40 + 120 * k, "A")
                    route.sort(key=lambda e: int(e.split(":")[0]))
                if args.emerald is not None:  # seat 1 Super Sonic, seat 2 Super Shadow (others: Sonic's first board)
                    # the Chaos Emerald is 17 stick presses right on Sonic's gear list and 19 on Shadow's (the online save)
                    route = [e for e in route if not (1990 <= int(e.split(":")[0]) < 2900 and e.split(":")[1] in ("A", "-A"))]
                    t = 2080 if slot == 0 else 2090
                    if slot and args.players <= 4:
                        route += press(2060, "A")
                    if slot == 1:
                        route += press(t, "DOWN") + press(t + 16, "RIGHT") + press(t + 32, "RIGHT")
                        t += 60
                    route += press(t, "A")
                    t += 30
                    for k in range(17 if slot == 0 else 19 if slot == 1 else 0):
                        route += [f"{t}:SX=127", f"{t + 10}:SX=0"]
                        t += 30
                    route += press(t + 10, "A")
                    route += press(t + 130, "A")
                    if slot == 0:  # START once every seat has its gear (the default ones come too early)
                        route = [e for e in route if e.split(":")[1] not in ("START", "-START")]
                        for k in range(6):
                            route += press(3050 + 120 * k, "START")
                    for tt in range(5600, args.frames, 300):  # a boost every five seconds
                        route += [f"{tt + 20 * slot}:B", f"{tt + 20 * slot + 6}:-B"]
                    route.sort(key=lambda e: int(e.split(":")[0]))
                if args.vote_spread:  # seat n moves n - 1 cards right on the vote grid, then picks (2 seats per track)
                    route = [e for e in route if not (1730 <= int(e.split(":")[0]) < 2000 and e.split(":")[1] in ("A", "-A"))]
                    for j in range(slot // 2):
                        route += press(1760 + 16 * j, "RIGHT")
                    if slot % 2:
                        route += press(1880, "DOWN")
                    route += press(1920 + 8 * slot, "A")
                    route.sort(key=lambda e: int(e.split(":")[0]))
                if args.track > 1:  # every player votes: move the cursor in panel order (1, 9, 2, 10, ... 8, 16), then A
                    steps = (args.track - 1) * 2 if args.track <= 8 else (args.track - 9) * 2 + 1
                    # voting opens when the host's A at 1720 opens Track Select (on every machine): move, then the next A votes
                    route = [e for e in route if not (1730 <= int(e.split(":")[0]) < 1780 + 16 * steps + 30)]
                    for i in range(steps):
                        route += press(1780 + 16 * i, "RIGHT")
                    route.sort(key=lambda e: int(e.split(":")[0]))
                route += [f"{4300 + 25 * slot}:SY=100", f"{4400 + 25 * slot}:SX={60 - 35 * slot}",
                          f"{4480 + 25 * slot}:SX=0", f"{4600 + 25 * slot}:A", f"{4640 + 25 * slot}:-A"]
                if args.finish:
                    route.extend(entry for entry in p1_online() if int(entry.split(":")[0]) >= 4800)
                if args.press_a_from and slot == 0:  # player 1 owns the end-of-race menu: A on its first choice
                    if args.end_down:  # another choice of that menu: DOWN that many times, then A once
                        for k in range(args.end_down):
                            t = args.press_a_from + 30 * k
                            route += [f"{t}:DOWN", f"{t + 8}:-DOWN"]
                        t = args.press_a_from + 30 * args.end_down + 30
                        route += [f"{t}:A", f"{t + 6}:-A"]
                        for t2 in range(t + 240, t + 1740, 150):  # through "saved successfully" and on
                            route += [f"{t2}:A", f"{t2 + 6}:-A"]
                    else:
                        for t in range(args.press_a_from, args.press_a_from + 2400, 120):
                            route += [f"{t}:A", f"{t + 6}:-A"]
                linux = slot + 1 in args.linux_seats
                mac = slot + 1 in args.mac_seats
                if args.mac_seats:  # a Mac in the room: everyone reaches the host on the LAN
                    peer_ip = (mac_addr if 1 in args.mac_seats else pc_addr) if slot else "127.0.0.1"
                    if mac and slot:
                        peer_ip = mac_addr if 1 in args.mac_seats else pc_addr
                    if not mac and slot and 1 not in args.mac_seats:
                        peer_ip = "127.0.0.1"
                elif 1 in args.linux_seats:
                    peer_ip = "127.0.0.1" if linux else wsl_ip
                else:
                    peer_ip = host_ip if linux else "127.0.0.1"
                env = dict(common, SR_INPUT=",".join(route),
                           SR_RECORD="race.srr" if mac else wsl_path(recording) if linux else str(recording))
                if args.players > 4:
                    env["SR_ROOM_SEATS"] = str(args.players)
                if args.desync_at and slot + 1 == args.desync_seat:  # one machine's memory changed: a forced desync
                    env["SR_NET_TEST_DESYNC"] = str(args.desync_at)
                if args.riders_plus:
                    env["SR_LEVELLOG"] = "1"
                    env["SR_POKEAT"] = ",".join(
                        f"{step}:{0x81A0D740 + i * 0x1080 + 0xB98:08X}:{rings:08X}"
                        for step, rings in ((4400, 100), (4900, 200)) for i in range(args.players))
                if args.emerald is not None:  # 100 rings for the two Chaos Emerald racers on every machine, ring words logged
                    env["SR_POKEAT"] = ",".join(f"5500:{0x81A0D740 + i * 0x1080 + 0x984:08X}:{110000:08X}" for i in range(2))
                    (out / "sample.txt").write_text("".join(f"{0x81A0D740 + i * 0x1080 + 0xB98:08X}\n" for i in range(2)))
                    env.update(SR_RAMHASH=str(args.frames + 100), SR_RAMHASH_BLOCKS="none", SR_RAMSAMPLE=str(out / "sample.txt"))
                if args.mixed:
                    window, framerate, fps = profiles[slot]
                    env.update(SR_SCREEN="3", SR_WINDOW=window, SR_FRAMERATE=framerate, SR_FPS=fps,
                               SR_SCREENSHOT="1900,2300,2900,3750,3900,4300,4900,5300,6300,8000",
                               SR_SHOTSTEP="4200,4850,5300")
                if args.mode == "lan":
                    env.update(SR_ONLINE="1", SR_LOBBY_TEST="host" if slot == 0 else f"join:{peer_ip}")
                elif args.mode == "relay":
                    env.update(SR_ONLINE="1", SR_RELAY=f"{pc_addr if mac else relay_ip(args, linux, host_ip)}:{args.relay_port + (2 if netem else 0)}")
                    if seat_netem and slot < len(seat_netem):  # this seat's own distance to the server
                        env["SR_RELAY"] = f"127.0.0.1:{args.relay_port + 10 + slot}"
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
                    env["SR_NET"] = (f"join:{peer_ip}:{args.port}" if slot else  # a host with peers in WSL listens on every address
                                     f"host:{args.port}" if args.linux_seats or args.mac_seats else f"host:127.0.0.1:{args.port}")
                if args.coordinator:
                    env.update(SR_NET=f"join:127.0.0.1:{args.port + slot}", SR_TEST_COORDINATOR="1")
                if args.finish:
                    env["SR_SHOTSTEP"] = "2500,3700,5200,5300,12000,19400,20000,24500"
                if args.shots:
                    env["SR_SHOTSTEP"] = args.shots
                logs.append(out / "sonicriders.log")
                log = resources.enter_context(logs[-1].open("wb"))
                if mac:  # the Mac build over ssh: the seat's folder goes there, SR_* variables as env arguments
                    import shlex
                    rdir = f"sr-online-test/p{slot + 1}"
                    subprocess.run(["scp", "-q", "-r", str(out), f"{args.mac_ssh}:sr-online-test/"], check=True, timeout=120)
                    sr = " ".join(shlex.quote(f"{k}={v}") for k, v in env.items() if k.startswith("SR_"))
                    cmd = ["ssh", args.mac_ssh, f"cd ~/{rdir} && exec env {sr} {args.mac_exe} {args.mac_iso}"]
                    processes.append(subprocess.Popen(cmd, stdout=log, stderr=log, stdin=subprocess.DEVNULL))
                    threading.Thread(target=mac_fetch_loop, args=(args.mac_ssh, f"{rdir}/race.srr", recording, mac_stop),
                                     daemon=True).start()
                elif linux:  # the Linux build in WSL: only SR_* variables cross over, as KEY=VALUE arguments
                    sr = [f"{k}={v}" for k, v in env.items() if k.startswith("SR_") or k == "GALLIUM_DRIVER"]
                    cmd = ["wsl.exe", "-d", args_distro(), "--cd", wsl_path(out), "--", "env", "GALLIUM_DRIVER=d3d12", "SDL_VIDEODRIVER=offscreen",
                           *sr, args.linux_exe, args.linux_iso]
                    processes.append(subprocess.Popen(cmd, stdout=log, stderr=log))
                else:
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
            if args.coordinator:
                coordinator.verify(data[0], logs, args.frames)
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
            for px in seat_netem:
                px.stop()
            if netem:
                netem.stop()
                print("netem: %(in)d in, %(out)d out, %(dropped)d dropped" % netem.stats)
            if relay:
                relay.terminate()
            mac_stop.set()
            if args.mac_seats:
                subprocess.run(["ssh", args.mac_ssh, "pkill -f host-mac/sonicriders"], capture_output=True, timeout=60)
            for proc in processes:
                if proc.poll() is None:
                    proc.terminate()
            for proc in processes:
                proc.wait(timeout=10)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--iso", required=True, type=Path)
    parser.add_argument("--players", type=int, choices=range(2, 9), default=4)  # 5-8: rooms of SR_ROOM_SEATS seats (seats.c)
    parser.add_argument("--mode", choices=("lan", "inet", "direct", "relay"), default="lan")
    parser.add_argument("--relay-exe", type=Path, default=Path("../build/riders-relay.exe"))
    parser.add_argument("--relay-port", type=int, default=17790)
    parser.add_argument("--netem-delay-ms", type=float, default=0.0, help="relay mode: one-way delay added each way (tools/netem_proxy.py)")
    parser.add_argument("--netem-seat-ms", default="", help="relay mode: one-way delay per seat, e.g. 20,25,300 (seat 1 = host); "
                        "rebuilds a mixed-region room on one PC")
    parser.add_argument("--netem-jitter-ms", type=float, default=0.0, help="relay mode: random extra delay 0..N ms")
    parser.add_argument("--netem-loss", type=float, default=0.0, help="relay mode: chance 0..1 of losing a packet")
    parser.add_argument("--relay-join", choices=("code", "quick", "browse"), default="code",
                        help="relay mode: join a private room by its code, find each other with quick race, or browse")
    parser.add_argument("--port", type=int, default=17888, help="port for direct connection tests")
    parser.add_argument("--inet-ip", default="127.0.0.1",
                        help="inet mode: the public address both copies pretend to have (a TEST-NET address such as "
                             "203.0.113.7 makes the joiner find the host through the same-house probe)")
    parser.add_argument("--code-format", choices=("old", "new"), default="old", help="inet mode: invite code format")
    parser.add_argument("--frames", type=int, default=5400)
    parser.add_argument("--mac-seats", type=int, nargs="*", default=[], help="seats (1 = host) that run on a Mac over ssh")
    parser.add_argument("--mac-ssh", default="srmac", help="ssh host alias of that Mac")
    parser.add_argument("--mac-exe", default="~/sr-mac/build/host-mac/sonicriders", help="the game on the Mac (same build)")
    parser.add_argument("--mac-iso", default="~/sr-mac/run/game.iso", help="the disc image on the Mac")
    parser.add_argument("--seat-setting", action="append", default=[],
                        help="SEAT:key=value, a line added to that seat's settings.ini (seat 1 = host), e.g. 2:running_shoes=0")
    parser.add_argument("--track", type=int, default=1, help="vote for this track (1-16, the vote panel's numbering)")
    parser.add_argument("--desync-at", type=int, default=0, help="change a byte of one seat's game memory at this frame")
    parser.add_argument("--desync-seat", type=int, default=2, help="the seat --desync-at changes")
    parser.add_argument("--user-rules", action="store_true", help="hold to boost, ring replenish and auto spin on for every player")
    parser.add_argument("--riders-plus", action="store_true", help="test host rules and each seat crossing 140 and 200 rings")
    parser.add_argument("--emerald", type=int, default=None, metavar="RINGS",
                        help="seat 1 races Super Sonic and seat 2 Super Shadow (Chaos Emerald) and boost; every peer must "
                             "name this boost cost (0 = the gear's own, Limit Break). Use --seat-setting for the options.")
    parser.add_argument("--emerald-opts", type=lambda t: int(t, 16), default=0x3F,
                        help="with --emerald: the Chaos Emerald options byte every peer must race with (hex, default 3F)")
    parser.add_argument("--emerald-start", type=int, default=60, help="with --emerald: the rings both must start with")
    parser.add_argument("--end-down", type=int, default=0,
                        help="with --press-a-from: press DOWN this many times first (2 = Back to Menu), then A once")
    parser.add_argument("--finish", action="store_true", help="require every racer to finish within --frames")
    parser.add_argument("--mixed", action="store_true", help="different window ratios and picture rates")
    parser.add_argument("--out", type=Path, help="separate output folder for a diagnostic build")
    parser.add_argument("--press-a-from", type=int, default=0,
                        help="player 1 presses A every 2 s for 40 s from this frame (the end-of-race menu's first choice)")
    parser.add_argument("--window", default="", help="window size WxH for every copy (default 1910x800)")
    parser.add_argument("--screen", default="", help="SR_SCREEN screen mode for every copy (default 3)")
    parser.add_argument("--vote-spread", action="store_true", help="seats vote for different courses on the vote grid")
    parser.add_argument("--extras", type=Path, default=None, help="a release-extras folder: its running-shoes/ goes into every seat's folder")
    parser.add_argument("--shoes", action="store_true", help="seats race Sonic's Shoes (Riders), Shadow's Shoes, Sonic's Shoes (Soap) in turn")
    parser.add_argument("--shots", default="", help="SR_SHOTSTEP frames for every copy")
    parser.add_argument("--leave-at", type=int, default=0,
                        help="kill the last guest when its recording reaches this frame; the others must race on in sync")
    parser.add_argument("--disconnect", action="store_true", help="end a guest after the recording check")
    parser.add_argument("--timeout", type=float, default=250)
    parser.add_argument("--linux-seats", type=lambda t: {int(x) for x in t.split(",") if x}, default=set(),
                        help="seats (e.g. 2 or 2,4) that run the Linux build in WSL (NAT: joins the host by its address)")
    parser.add_argument("--linux-exe", default="", help="the Linux build, as a WSL path (~/sr-online/build/host-linux/sonicriders)")
    parser.add_argument("--relay-in-wsl", type=Path, default=None, help="run this Linux relay build inside WSL")
    parser.add_argument("--linux-iso", default="", help="the disc image, as a WSL path")
    parser.add_argument("--coordinator", action="store_true",
                        help="exercise an independent loopback input clock with scripted outages")
    race(parser.parse_args())
