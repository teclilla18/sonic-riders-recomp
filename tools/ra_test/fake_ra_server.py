#!/usr/bin/env python3
"""A pretend RetroAchievements server on this PC, for testing runtime/src/achievements.c without an account.

    fake_ra_server.py <port> <log file>      then run the game with SR_RA_HOST=http://127.0.0.1:<port> SR_RA_LOGIN=Player

User "wrong" is refused. The small made-up set reads well-known addresses (docs/notes/game-addresses.md) the way a real
one does: plain memory, the race module at the console's addresses, and through a pointer at 80002F00 (poked by the test)."""
import http.server
import json
import sys
import urllib.parse

RACER = 0x81A0D740 - (0x81800000 - 0x803FBD00) - 0x80000000   # the first racer, where a GameCube has it
MEM = [("In a race", "Start any race", 5, "0xG21b8c0=8"),
       ("Shadow", "Race as Shadow", 10, "0xH%06x=10_0xG21b8c0=8" % (RACER + 0xBA)),
       ("Pointer", "Follow a stored address", 10, "I:0xG002f00&33554431_0xH0000ba=10"),
       ("Rings", "Hold 100 rings", 10, "0xG%06x=100" % (RACER + 0xB98)),
       ("Too many", "Must not happen: more than 100 rings", 25, "0xG%06x>100_0xG21b8c0=8" % (RACER + 0xB98)),
       ("Never", "Cannot happen", 25, "0xG21b8c0=77")]
SET = {"Success": True, "GameId": 1234, "Title": "Test Game", "ConsoleId": 16, "ImageIconUrl": "", "RichPresenceGameId": 1234,
       "RichPresencePatch": "", "Sets": [{"AchievementSetId": 1, "GameId": 1234, "Title": None, "Type": "core", "ImageIconUrl": "",
       "Achievements": [{"ID": 5501 + i, "Title": t, "Description": d, "Flags": 3, "Points": p, "MemAddr": m, "Author": "A",
                         "BadgeName": "00234", "Created": 1367266583, "Modified": 1376929305} for i, (t, d, p, m) in enumerate(MEM)],
       "Leaderboards": []}]}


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
            body = {"Success": True, "User": "Player", "Token": "TOK123", "Score": 0, "SoftcoreScore": 0, "Messages": 0}
        elif r == "achievementsets":
            body = SET
        elif r == "startsession":
            body = {"Success": True, "Unlocks": [], "HardcoreUnlocks": []}
        elif r == "awardachievement":
            body = {"Success": True, "Score": 0, "SoftcoreScore": 5, "AchievementID": int(q["a"]), "AchievementsRemaining": 5}
        else:
            body = {"Success": True}
        out = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)

    do_GET = do_POST

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler).serve_forever()
