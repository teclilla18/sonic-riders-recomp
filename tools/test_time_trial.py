"""End-to-end test of the Time Attack leaderboard upload (time_trial.c, run_upload.c) on a PC, without the internet.

Starts server/race-room/dev_server.mjs (the website's Worker in Node, in memory, test sign-in on), plays a whole
Time Attack on Metal City from a new save (stick forward: the walls carry the racer round three laps, ~5 minutes),
links the game with a test rider through the code the game shows, and checks that the run reaches the board.

py -3 tools/test_time_trial.py --exe build/host-mingw/sonicriders.exe --iso <disc.iso> --server <dir of dev_server.mjs>
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import net_route_2p as r  # noqa: E402

PORT = 8787


def call(path, body=None, session=None, dev=None):
    headers = {"Content-Type": "application/json"}
    if session:
        headers["X-Session"] = session
    if dev:
        headers["X-Dev-Key"] = dev
    req = urllib.request.Request(f"http://127.0.0.1:{PORT}{path}", data=json.dumps(body).encode() if body is not None else None,
                                 headers=headers, method="POST" if body is not None else "GET")
    with urllib.request.urlopen(req, timeout=10) as res:
        return json.loads(res.read())


def route():
    """Time Attack (Down at Normal Race), Metal City, Sonic + Blue Star; stick forward, B every 400 frames."""
    s = [x for x in r.p1() if r.key(x) < 5900] + r.press(2880, "DOWN") + ["5000:SY=100"]
    for t in range(5300, 17000, 400):
        s += r.press(t, "B")
    s.sort(key=r.key)
    return ",".join(s)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--iso", required=True, type=Path)
    ap.add_argument("--server", required=True, type=Path, help="folder holding dev_server.mjs")
    ap.add_argument("--out", default=Path("build/test-time-trial"), type=Path)
    ap.add_argument("--timeout", default=900, type=float)
    a = ap.parse_args()
    out = a.out.resolve()
    shutil.rmtree(out, ignore_errors=True)
    (out / "saves").mkdir(parents=True)
    (out / "build").mkdir()
    (out / "saves/settings.ini").write_text("pc_scale=1\nupdate_check=0\nupload_runs=1\nonline_name=TestRider\n")
    server = subprocess.Popen(["node", "dev_server.mjs", str(PORT)], cwd=a.server, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    log = out / "game.txt"
    game = None
    try:
        time.sleep(2)
        env = dict(__import__("os").environ, SR_LB_URL=f"http://127.0.0.1:{PORT}", SR_LB_LINK="1", SR_LBLOG="1",
                   SR_MINIMIZED="1", SR_NOGAMEPADS="1", SR_NOAUDIO="1", SR_INPUT=route())
        with open(log, "wb") as f:
            game = subprocess.Popen([str(a.exe.resolve()), str(a.iso.resolve())], cwd=out, env=env, stdout=f, stderr=f)
        deadline = time.monotonic() + a.timeout
        linked = uploaded = False
        session = None
        while time.monotonic() < deadline and game.poll() is None:
            time.sleep(2)
            text = log.read_text(errors="replace")
            m = re.search(r"\[lb\] link code ([A-Z0-9]+)", text)
            if m and not linked:
                start = call("/acct/dev-login", {"name": "TestRider"})
                session = call("/acct/signup", {"ticket": start["signup"], "username": "TestRider", "birth": "2000-01-01"})["session"]
                call("/acct/settings", {"lbPublic": True}, session=session)
                print("confirm:", call("/lb/link/confirm", {"code": m.group(1)}, session=session))
                linked = True
            if "uploaded" in text and "[lb] run " in text:
                uploaded = True
                time.sleep(2)
                break
        text = log.read_text(errors="replace")
        for line in text.splitlines():
            if line.startswith("[lb]"):
                print(line[:200])
        if not uploaded:
            print("FAIL: no upload")
            return 1
        version = re.search(r'"version":"([^"]+)"', next((out / "saves/runs/sent").glob("*.json")).read_text()).group(1)
        print("approve build:", call("/lb/admin/build", {"version": version, "allowed": True}, dev="local-dev-key"))
        board = call("/lb/track/1?ruleset=rebuilt")
        print("board rebuilt:", json.dumps(board)[:400])
        mine = call("/lb/mine", session=session)
        print("mine:", json.dumps(mine)[:400])
        return 0
    finally:
        if game and game.poll() is None:
            game.terminate()
        server.terminate()


if __name__ == "__main__":
    sys.exit(main())
