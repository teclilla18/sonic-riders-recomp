# Time Attack leaderboards

Status (2026-12-10): the **server and the website page are implemented and tested on a PC only** (Node tests and
a local page check). Nothing is deployed, and the game does not record or upload runs yet.

## What exists

- Server: `server/race-room/boards.js` (Durable Object `Boards`, routes `/lb/*`), rules in `run_rules.js`,
  tests `node test_boards.mjs`. The Worker (`worker.js`) passes a signed-in rider along as `X-LB-Account`;
  `/lb/internal/*` is only reachable from the `Accounts` object.
- Accounts: two opt-ins on the user, both off at the start: `lbPublic` (show me on the leaderboards) and
  `lbDiscord` (post my personal bests in Discord; needs the first one). Changed through `/acct/settings`.
  Deleting the account also deletes all leaderboard data.
- Website (branch `claude/leaderboards-site`, not live): `leaderboards.html` + `assets/js/leaderboards.js`.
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
  **Each release that may upload needs its version approved here.**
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

## Not done yet

- Game side: finding the Time Attack mode flag, the race clock and lap times in memory; the run record writer;
  the "Upload my time trial runs" option (off by default); the upload queue; HTTPS on every platform.
- Deploy: `wrangler.json` has the new `BOARDS` binding and migration `v3`. Deploy the Worker before the page
  goes live, then approve the release's game version.
- Gear names on the page (only the gear type is shown), the roadmap's replay check.
