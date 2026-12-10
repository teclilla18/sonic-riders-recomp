# Time Attack leaderboards

Status (2026-12-10): server deployed (Worker), page live. **Game side implemented in v0.13.7 for Windows and Linux**
(`runtime/src/time_trial.c`, `runtime/src/run_upload.c`, F1 > Leaderboards); tested on a Windows PC against
`dev_server.mjs` (see "Game side" below). Phones and consoles cannot upload yet (no HTTPS piece there).

## What exists

- Server: `server/race-room/boards.js` (Durable Object `Boards`, routes `/lb/*`), rules in `run_rules.js`,
  tests `node test_boards.mjs`. The Worker (`worker.js`) passes a signed-in rider along as `X-LB-Account`;
  `/lb/internal/*` is only reachable from the `Accounts` object.
- Accounts: two opt-ins on the user, both off at the start: `lbPublic` (show me on the leaderboards) and
  `lbDiscord` (post my personal bests in Discord; needs the first one). Changed through `/acct/settings`.
  Deleting the account also deletes all leaderboard data.
- Website (gh-pages, live): `leaderboards.html` + `assets/js/leaderboards.js`. Version v0.13.7 is approved on the
  live server; no real player upload or Discord post has been seen yet.
- Local test server: `node server/race-room/dev_server.mjs 8787 --seed` runs the whole Worker in Node, in
  memory, with the test sign-in on and three example riders. Open a locally served page with
  `?api=http://127.0.0.1:8787`.

## Boards

- A board is one track (the game's stage number 1-16, without 15) with one ruleset: `vanilla` (original rules)
  or `rebuilt` (any Riders Rebuilt gameplay option on). Only the game's Time Attack mode, three laps.
- A rider's place is their fastest counted run on the board. The character and gear-type filters (board /
  skate / bike) use the same personal-best rows (one row per rider, track, ruleset, character, gear type).
- Times are counted in game steps at 60 per second (`time_frames`); the shown time cuts the hundredths off (never rounds up), like the game's own clock.
  Equal times share a place.
- Only riders who switched on "Show me on the leaderboards" appear to others. A private rider still sees their
  own times and the place they would have.

## Run record (schema 1)

What the game will send to `POST /lb/runs` with `Authorization: Bearer <device token>`:

```json
{
  "schema": 1,
  "run_id": "a random UUID made by the game (a retry with the same id is stored once)",
  "build": {"version": "v0.14.0", "commit": "abc1234", "net_compat": 21, "platform": "windows"},
  "mode": "time_attack",
  "ruleset": "vanilla",
  "track": 1, "character": 0, "gear": 0, "gear_type": "board",
  "laps": 3, "time_frames": 5423, "time_ms": 90383, "laps_frames": [1830, 1801, 1792],
  "finished_at": "2026-12-20T18:04:11Z",
  "flags": {"mods": false, "cheats": false, "speed_changed": false, "savestate": false, "deterministic": true},
  "options": {"ring_cap_999": false, "auto_spin": false, "boost_hold": false, "ring_replenish": false,
              "super_classic": false, "super_flight": false},
  "input": {"format": "SRINPUT1", "encoding": "deflate+base64", "frames": 6100, "sha256": "...", "data": "..."}
}
```

`input` is optional (at most 256 KB after decoding). The answer says `status`, `reason`, `pb`, `record`, `rank`.
Platforms: windows, linux, android, switch, switch2, ios, macos.

## What happens to a run

- Broken record (wrong shape, laps that do not add up, unknown track, future date, ruleset that does not match
  the options...): refused with 422, nothing stored.
- `rejected` (stored with the reason the player sees): gameplay mods, cheats, changed speed, save state, not
  played in the deterministic mode, faster than the board's minimum, or a refused game version.
- `pending_review`: the game version is not on the approved list yet. It counts once the version is approved.
- `auto_accepted`: counts. `verified` is reserved for runs checked by replay later.
- Tier 1 is trust-based: the flags come from the game, and the game is open source. The stored input logs
  (kept for each personal best and for waiting runs) are what a later phase can replay.

## Linking a game to an account

1. Game: `POST /lb/link/start {name, platform}` -> `{code, secret}`. The code is six characters and lasts ten minutes.
2. Player: types the code on `leaderboards.html` while signed in (`POST /lb/link/confirm`).
3. Game: `POST /lb/link/poll {secret}` every few seconds -> `{pending: true}`, then once `{token, username}`.
   The game keeps the token; the server keeps only its hash. A rider can link 8 games and remove any of them.

## Game Dev tools (header `X-Dev-Key`)

- `POST /lb/admin/build {version, allowed}`: approve or refuse a game version (waiting runs follow).
  Released versions approve themselves (since 2026-12-10): on the first upload of a version `vX.Y.Z` that is not on
  the list, the server asks GitHub's release API for that tag; a published (not draft) release adds it as allowed
  and accepts its waiting runs. Unknown or test versions (`v0.13.6-2-g5f2a0f18`) wait; GitHub is asked again
  after ten minutes; a version the Game Dev refused stays refused. `LB_AUTO_APPROVE=0` turns it off.
- `POST /lb/admin/min-time {track, ruleset, min_frames}`, `POST /lb/admin/run {id, status, reason}`,
  `GET /lb/admin/pending`, `GET /lb/admin/input?run=<id>`.

## Discord posts

Secret `DISCORD_PB_WEBHOOK_URL` (the webhook of the #personal-bests channel; set it with
`npx wrangler@4 secret put DISCORD_PB_WEBHOOK_URL`, never write it in a file). A new personal best on a board
by a rider with both opt-ins on is queued; the object's alarm sends at most three posts every 20 seconds, a
bigger one for a new track record. Posts never mention anyone. Without the secret nothing is posted.

## Limits

60 uploads per rider per hour (kept in storage), 6 link codes per address per ten minutes, 400 runs kept per
rider (personal bests are never dropped).

## Game side (v0.13.7)

- **Option:** F1 > Leaderboards > "Upload my Time Attack runs" (`upload_runs`, off by default). Read at start-up:
  when on, the game starts in the fixed-timing mode online races use (`ppc_detclock_force`, so frame-rate options
  above 60 stay off and the cheat is off) and the record says `deterministic: true`.
- **Link:** "Link this game" asks `/lb/link/start` and shows the six-character code; the player types it on the
  website's Leaderboards page; the game polls and keeps the token in `<saves>/lb_token.txt` (line 1 token, line 2
  username). "Unlink this game" deletes the file (the website can remove the game from the account too).
- **What is read from the game** (PC RAM dumps 2026-12-10, USA rev 0):
  - Time Attack: the racer count word `GAME_TOP_MODE` (0x8021B8C0) is 1 (8 in a 1-2 player Free Race) [confirmed];
    one human player (`GAME_HUMAN_COUNT`).
  - Track: byte 0x81A16CAB = the game's stage number (1 Metal City, 2 Splash Canyon, 3 Egg Factory seen)
    [confirmed for those; the rest assumed the same order]. Byte 0x8021BC15 is the 0-based Track Select index.
  - Clock: 0x81A16E40 hundredths, +1 seconds, +2 minutes = the whole race (the HUD's TIME) [confirmed]; racer
    +0xFF8 is the same for the current lap. Hundredths are steps x 100 / 60 rounded down, so
    steps = min x 3600 + s x 60 + ceil(hundredths x 3 / 5). The clock starts at GO.
  - Laps done: racer +0x102B (+0x102A is the current lap, 1 at the start line). **The total clock keeps running
    after the line** and the race phase turns 0xA three steps later, so each lap end (and the run's time) is the
    total clock at the step laps done goes up. Metal City test: lap ends 4360 / 8723 / 12313 steps (3'25"21).
  - Character racer +0xBA, gear +0xBB, gear type byte +0x04 of the gear's record (0 board, 1 skates, 2 bike).
- **Record:** `<saves>/runs/queue/<run id>.json` (schema 1, no input log yet). The ruleset is `rebuilt` when any
  Riders Rebuilt option is in effect (ring cap 999 is on by default). `flags.mods` = an enabled mod with a
  `files/` folder or [memory] / [gecko] / gear changes (texture packs do not count).
- **Upload:** a background thread posts the queue (WinHTTP on Windows, the system's `curl` on Linux, headers and
  body from files so the token is not on a command line); network errors retry with back-off; any final answer
  moves the run to `runs/sent/` with the answer in `<id>.answer.txt`. The menu shows the last answer.
- **Test:** `py -3 tools/test_time_trial.py --exe build/host-mingw/sonicriders.exe --iso <disc> --server
  <dir of dev_server.mjs>`: new save, Time Attack Metal City by stick-forward (~5 min), links a test rider, checks
  the upload and the board. Hooks: `SR_LB_URL=http://127.0.0.1:8787`, `SR_LB_LINK=1` (link at start-up, code in
  the log), `SR_LBLOG=1` (lap lines even with uploads off).
- **Release versions approve themselves** (the version is the first word of the game's build string, e.g. `v0.13.7`,
  matched against the GitHub release tag); `POST /lb/admin/build` with the Game Dev key is for anything else.

## Not done yet

- HTTPS on Android (Java), Switch / Switch 2 (libcurl or the system's ssl service), iOS / macOS.
- The input log in the record (for replay checks later); Story / mission modes are not told apart from Time
  Attack beyond "one racer, three laps" [uncertain].
- Gear names on the page (only the gear type is shown), the roadmap's replay check.
