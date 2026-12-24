#!/usr/bin/env python3
"""A pretend RetroAchievements server on this PC, for testing runtime/src/achievements.c without an account.

    fake_ra_server.py <port> <log file>      then run the game with SR_RA_HOST=http://127.0.0.1:<port> SR_RA_LOGIN=Player

User "wrong" is refused; "almost" has all but the first one; "many" has every third of 78; "usa" gets the answer for a disc
version the set does not support. Badges are drawn here and served too, or taken from
the folder RA_TEST_PICTURES (badge.png, badge_lock.png, icon.png) to compare real ones. The small made-up set reads well-known addresses (docs/notes/game-addresses.md) the way a real
one does: plain memory, the race module at the console's addresses, and through a pointer at 80002F00 (poked by the test)."""
import http.server
import json
import os
import struct
import sys
import urllib.parse
import zlib

RACER = 0x81A0D740 - (0x81800000 - 0x803FBD00) - 0x80000000   # the first racer, where a GameCube has it
HOST = "http://127.0.0.1:" + sys.argv[1]
MEM = [("In a race", "Start any race", 5, "0xG21b8c0=8"),
       ("Shadow", "Race as Shadow", 10, "0xH%06x=10_0xG21b8c0=8" % (RACER + 0xBA)),
       ("Pointer", "Follow a stored address", 10, "I:0xG002f00&33554431_0xH0000ba=10"),
       ("Rings", "Hold 100 rings", 10, "0xG%06x=100" % (RACER + 0xB98)),
       ("Too many", "Must not happen: more than 100 rings", 25, "0xG%06x>100_0xG21b8c0=8" % (RACER + 0xB98)),
       ("Never", "Cannot happen", 25, "0xG21b8c0=77")]
SET = {"Success": True, "GameId": 1234, "Title": "Test Game", "ConsoleId": 16, "ImageIconUrl": HOST + "/Badge/icon.png", "RichPresenceGameId": 1234,
       "RichPresencePatch": "", "Sets": [{"AchievementSetId": 1, "GameId": 1234, "Title": None, "Type": "core", "ImageIconUrl": HOST + "/Badge/icon.png",
       "Achievements": [{"ID": 5501 + i, "Title": t, "Description": d, "Flags": 3, "Points": p, "MemAddr": m, "Author": "A",
                         "BadgeName": "%05d" % (i + 1), "BadgeURL": "%s/Badge/%05d.png" % (HOST, i + 1),
                         "BadgeLockedURL": "%s/Badge/%05d_lock.png" % (HOST, i + 1), "Created": 1367266583, "Modified": 1376929305} for i, (t, d, p, m) in enumerate(MEM)],
       "Leaderboards": []}]}

MANY = json.loads(json.dumps(SET))
MANY["Sets"][0]["Achievements"] = [dict(SET["Sets"][0]["Achievements"][5], ID=5501 + i, Title="Achievement %d" % (i + 1), Description="Number %d of a long list" % (i + 1) if i != 2 else
                                        "A long text: " + "win every race of the story without losing a single ring, " * 4,
                                        BadgeName="%05d" % (i + 1), BadgeURL="%s/Badge/%05d.png" % (HOST, i + 1),
                                        BadgeLockedURL="%s/Badge/%05d_lock.png" % (HOST, i + 1)) for i in range(78)]
USA = json.loads(json.dumps(SET))
USA.update(GameId=1000006314, Title="Unsupported Game Version (Sonic Riders)")
USA["Sets"][0]["Achievements"] = []


def badge(path):
    """a 64 x 64 PNG: a coloured disc, another colour per achievement, grey when locked"""
    icon, lock = "icon" in path, "_lock" in path
    if os.environ.get("RA_TEST_PICTURES"):
        with open(os.path.join(os.environ["RA_TEST_PICTURES"], "icon.png" if icon else "badge_lock.png" if lock else "badge.png"), "rb") as f:
            return f.read()
    n = 4 if icon else int(path[7:12])
    col = (130, 130, 130) if lock else ((230, 60, 60), (60, 60, 60), (70, 160, 250), (250, 200, 40), (90, 200, 90), (190, 90, 220))[n % 6]
    rows = b"".join(b"\0" + b"".join(bytes(col if (x - 32) ** 2 + (y - 32) ** 2 < 700 else (245, 245, 245)) for x in range(64))
                    for y in range(64))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 64, 64, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


class Handler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        q = dict(urllib.parse.parse_qsl(self.rfile.read(int(self.headers.get("Content-Length", 0))).decode()))
        with open(sys.argv[2], "a") as f:
            f.write("%s | %s\n" % (self.headers.get("User-Agent"), {k: v for k, v in q.items() if k != "p"}))
        r, status = q.get("r"), 200
        if r == "login2" and q.get("u") == "wrong":
            status, body = 401, {"Success": False, "Error": "Invalid User/Password combination. Please try again",
                                 "Status": 401, "Code": "invalid_credentials"}
        elif r == "login2":
            body = {"Success": True, "User": q.get("u"), "Token": "TOK123", "Score": 0, "SoftcoreScore": 0, "Messages": 0}
        elif r == "achievementsets":
            body = {"many": MANY, "usa": USA}.get(q.get("u"), SET)
        elif r == "startsession":
            body = {"Success": True, "Unlocks": [{"ID": 5501 + i, "When": 1376929305} for i in range(1, len(MEM))]
                    if q.get("u") == "almost" else [{"ID": 5501 + i, "When": 1376929305} for i in range(0, 78, 3)]
                    if q.get("u") == "many" else [], "HardcoreUnlocks": []}
        elif r == "awardachievement":
            body = {"Success": True, "Score": 0, "SoftcoreScore": 5, "AchievementID": int(q["a"]), "AchievementsRemaining": 0 if q.get("u") == "almost" else 5}
        else:
            body = {"Success": True}
        out = badge(self.path) if self.path.startswith("/Badge/") else json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)

    do_GET = do_POST

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler).serve_forever()
