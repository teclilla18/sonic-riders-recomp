# Riders Online: accounts, competitive racing and community (roadmap)

Status: **plan only**. Nothing here is built or deployed. Branch `claude/online-accounts-plan` (from main
57b9c8d, 2026-12-04). Written after reading the relay (`server/relay/`), the Race Room Worker
(`server/race-room/`), the game's online code (`runtime/src/netplay.c`, `relay.c`, `lan_lobby.c`, `net_compat.h`),
the PC launcher (`launcher/`), the website (`gh-pages`: `src/pages/`, `assets/js/race-room.js`, `site.css`),
`docs/notes/online-relay.md` and `docs/notes/architecture-roadmap.md` (tracks C, D, F).

Evidence words: **[confirmed]** read in the code today, **[rec]** a recommendation, **[check]** a vendor fact to
re-check on the vendor's page on the day it is used (free tiers change).

---

## Start here: version 1 (user, 2026-12-04)

The user chose a small first version. Everything else in this file waits until it is played and liked.

**In version 1:**

1. **Accounts:** sign in on the website (one method to start), pick a username, link a game with a QR code.
2. **Best-times leaderboard:** best race time per track, from **online races only**. Every player's game must
   agree on the time (lockstep already compares them), so no extra checker is needed yet.
3. **Friends:** add by username, accept or decline, remove, block.
4. **Direct messages:** between friends only, on the website.
5. **Race requests:** "Race me" from the website or in the game sends your friend your room code.

**Not in version 1:** ratings and ranked, seasons, forum threads, solo time-attack uploads, the replay checker,
launcher messages, achievements.

**Safety stays in, because messages are in:** block, report, friends-only messages, 13+ accounts, preset avatars.

**Build order:** (a) accounts + game linking → (b) best times → (c) friends → (d) race requests → (e) messages.
Each step is tested on PC, then shown to the user before the next.

---

## 0. One-page summary

**What we build.** An optional **Riders ID** (one account for the website, PC launcher, Windows, Linux, Switch,
Switch 2 and Android), profiles, race history, ratings, leaderboards, friends, invites, messages, forum threads
and moderation. Guests keep playing exactly as today, forever.

**Main decisions (made here, reasons in §2):**

1. **Backend: stay on Cloudflare** (Workers + D1 database + Durable Objects + R2 file storage), the platform the
   Race Room already runs on. Supabase was evaluated and is kept only as a fallback sign-in provider.
2. **Sign-in: Better Auth** (open-source, MIT), running inside our Worker. **No passwords at launch**: email
   one-time codes, Discord, Google and passkeys. Its *device authorization* plugin (RFC 8628) is the standard
   "enter this code / scan this QR" flow for consoles.
3. **Consoles never handle a password or a secret on the wire.** Each device makes its own Ed25519 key pair;
   linking registers the public key with the account. The game proves who it is by signing the relay's
   challenge. Games keep talking only UDP to the relay; the relay talks HTTPS to the API.
4. **Race results come from the relay and consensus, never from one client.** Lockstep already makes every
   machine simulate the whole race and compare a RAM checksum every frame [confirmed]. A rated result needs all
   human players to report the same result and the relay to have witnessed the full input stream. Personal bests
   and top-of-board entries are re-simulated by a **replay verifier** (the game itself, `SR_REPLAY` +
   `SR_HEADLESS`, run by the project owner with their own disc).
5. **One player pool.** Every public Quick race on a standard ruleset is *rated* for signed-in players; guests
   race in the same rooms unrated. No separate ranked queue at launch.
6. **Two competitive rulesets:** `rebuilt` (default) and `original`. Rulesets are data, so custom gears,
   characters and imported editions add rows, not code paths.
7. **Child safety first:** accounts 13+ only (guests any age), preset avatars only, messages between mutual
   friends only, stricter defaults for 13–17, everything reportable and blockable.

**Cost:** $0 a month on free tiers for the expected size (hundreds of daily players). Optional: a domain name
(~$10–15 a year). First paid step if the project grows: Workers Paid, $5 a month.

**Decisions only you can make (§14):** buy a domain (yes/no), the age policy and the privacy/terms text, where
the replay verifier runs with your disc, and creating the Discord/Google/email-sender developer accounts.

---

## 1. What exists today, and what we reuse

| System | Today [confirmed] | Reuse in Riders Online |
| --- | --- | --- |
| **Relay** `server/relay/` (Go, Oracle Always Free VM, UDP 7790) | Lobby + room relay, Quick race, public/private rooms, 10-digit codes, room chat, party return, address-proof cookies, per-session tokens, rate limits, counts on `/status`. Player id = 16 random bytes kept on the device. Nothing written to disk. | **Becomes the trusted race witness.** Gains: signed sign-in in HELLO, rated-race bookkeeping, result reports, input-log capture, friend invites and presence push. Same port, same fallbacks. |
| **Lockstep** `runtime/src/netplay.c` | Every machine runs the full simulation. Per-frame checksum of 1 MB of guest RAM (all of RAM every 28 frames), exchanged; mismatch ends the session ("desync"). `NET_COMPAT` 20 refuses other versions. Room rules (ring cap, Hold to boost, Super classic, flight...) are host-chosen and become game state. | **The core of anti-cheat.** A modified game state on one machine already ends the race. We add: read the result from RAM at the finish and report it. |
| **Recordings** `SR_RECORD` / `SR_REPLAY` | Header with rules flags, build, camera aspect; per frame: game step, checksum, inputs. A replay checks itself every frame. | **The replay verifier.** A headless PC build replays uploaded or relay-captured races and reads the finish times. |
| **Race Room** `server/race-room/` (Cloudflare Worker + one Durable Object) | Public chat (14 days), lobbies, names, GIFs, Looking for a race, live counts, Game Dev key (`DEV_KEY` secret), mute by user/IP hash, rate limits, link filter (`filter.js`), tests. Whole state stored as one value. | **Keep it running unchanged** while we build. Then: signed-in riders post under their username; `filter.js`, rate-limit and mute ideas move into the shared moderation module; `DEV_KEY` is replaced by the admin role. |
| **Website** `gh-pages` (static, `tools/build_site.py`, partials, `site.css` tokens `--cyan --pink --gold --violet...`) | Home, download, online, community, race-room, FAQ, guides; GA analytics with a consent choice. | **Same design, same build.** New pages are static HTML + one `assets/js/riders-online.js` calling the API. |
| **PC launcher** `launcher/` (ImGui, Win32) | Lobby page (`lobby.cpp`), update check, settings. Opens web pages with `ShellExecute`. | Signs in with the same device key; gets a Messages / Friends page over HTTPS (WinHTTP). |
| **Game menus** `runtime/src/menu.cpp` Online tab | Counts, Quick race, Create room, Private room, Join by code, Open rooms; number pad for codes. | Add: "Riders ID" row (Link this device / signed in as X), friends list with Invite, rated badge, end-of-race rating change. |
| **Compatibility track D** (architecture roadmap) | Planned content fingerprint of the effective game files. | **Ruleset and edition identity** for leaderboards (§6.2). |

Built from scratch: account service (API Worker + D1 schema), device linking, ratings, leaderboards, friends,
messages, forum threads, moderation queue, replay verifier service, website account pages, game/launcher UI.

---

## 2. Backend decision

### 2.1 Options compared

| | **Cloudflare (Workers + D1 + DO + R2)** | **Supabase (Postgres + Auth + Realtime)** | Our Oracle VM (self-host Postgres etc.) |
| --- | --- | --- | --- |
| Already in use | Yes (Race Room, wrangler logged in on this PC) | No | Yes (relay only) |
| Free database | D1: 5 GB total, 500 MB per database, 5 M rows read and 100 k rows written per day; queries **fail** over the daily limit since 2026-09-01 [check] | 500 MB [check] | Disk is ours, but we run it |
| Pausing | Never | **Free projects pause after a week of low activity** [check] | Oracle may reclaim an idle Always Free VM (already a known relay risk) |
| Backups | D1 Time Travel: any minute of the last **7 days** on Free (30 on Paid) [check] + our own nightly export | **None on Free**; daily backups need Pro ($25/mo) [check] | Ours to build |
| Sign-in | No built-in user auth: use a library (Better Auth) | Built in (email, OAuth, MFA), 50 k+ MAU free [check] | Ours to build (no) |
| Realtime | Durable Objects with hibernating WebSockets | Realtime channels | Ours to build |
| Authorization | In our Worker code (one place, tested) | Row-level security policies in SQL | Ours |
| Vendors to watch | 1 (plus Oracle for UDP) | 2 (plus Oracle) | 1 but most maintenance |

### 2.2 Decision [rec]

**Cloudflare for everything web-facing; Oracle stays for the UDP relay.**

- One vendor we already operate, no pause, free point-in-time restore, global edge for the website's calls.
- Supabase's strongest feature (row-level security) is worth less here, because every write must pass game rules
  (rate limits, filters, rating math) that live in server code anyway. Its pausing and missing free backups are
  real operational risks for a hands-off project.
- **Exit plan:** our `users` table is ours (our own UUIDs). If Better Auth ever disappoints, Supabase Auth (or any
  OpenID Connect provider) can become the sign-in provider by mapping its subject id to the same user row.
- The relay is not moved: Workers cannot serve raw UDP, and the relay already works on hardware.

### 2.3 Components

```
                 Website (GitHub Pages)          PC launcher            Game (PC/Switch/S2/Android/Linux)
                  static pages + JS              WinHTTP / HTTPS         UDP only
                        |                             |                         |
                        v HTTPS                       v HTTPS                   v UDP 7790
        +-------------------------------------------------+          +--------------------------+
        |  riders-online Worker (API, /v1)                |<-------->|  Relay (Go, Oracle VM)   |
        |  - Better Auth (sign-in, sessions, device codes)| HTTPS +  |  - rooms, Quick race     |
        |  - accounts, friends, ratings, boards, forum    | signed   |  - device-key sign-in    |
        |  - moderation, reports, audit log               | requests |  - race witness + results|
        +---------+------------------+--------------------+          +--------------------------+
                  |                  |                 |                         |
                  v                  v                 v                         | input logs (rated races)
             D1 (SQL)        Durable Objects        R2 (files) <-----------------+
             system of        - Presence hub        - race input logs, replays
             record           - Inbox per user      - nightly encrypted backups
                              - Race Room (exists)
                                                     ^
                                                     | pulls jobs, posts verdicts
                                       Replay verifier (headless game build, owner's PC
                                       or owner-approved server, owner's own disc)
```

- **One API Worker** `riders-online` (new, `server/online/`). The Race Room Worker keeps its own deployment and
  later calls the API to look up signed-in names.
- **D1** holds accounts, social graph, results, ratings, forum, moderation. Small, relational, SQL migrations.
- **Durable Objects**: `PresenceHub` (who is online, fan-out to friends; sharded by user id), `Inbox` (one per
  user: DM threads and notifications over a hibernating WebSocket, so an open page costs almost no requests).
- **R2**: rated-race input logs (≈ 30–80 KB compressed per race), uploaded replays, encrypted backups. R2 has a
  free monthly allowance (10 GB storage) [check].
- **Email**: one-time sign-in codes and account notices through a transactional sender with a free tier
  (Resend: 3,000 a month [check]) or Cloudflare's own email sending if available on the account [check].

---

## 3. Identity and authentication

### 3.1 Account model

- **Guest**: today's random 16-byte player id on the device. Never needs an account. Unchanged.
- **Riders ID**: a user row with a unique **username** (3–16 chars, letters/digits/`_`, case-insensitive unique,
  filtered, changeable once per 30 days, old name reserved 30 days), display name = username at launch.
- **Sign-in methods** (any number per account; at least one always kept):
  email one-time code (6 digits, 10 minutes, 5 tries), **Discord**, **Google**, **passkey** (WebAuthn).
  GitHub optional for contributors. Apple sign-in later (needs a paid Apple developer account).
- **No passwords at launch** [rec]: nothing to leak, no reset flow, no credential stuffing. If players ask for
  passwords later, Better Auth's email+password (library hashing) can be switched on without redesign.
- **Age**: date of birth asked once at sign-up, stored only as an *age band* (`13-15`, `16-17`, `18+`) plus the
  date the band changes; under 13 cannot create an account (guest play stays). See §9.

### 3.2 Website sign-in (Better Auth)

- Better Auth runs inside the API Worker, created per request (D1 bindings exist only inside a request), with the
  Kysely/Drizzle D1 adapter [check: no first-party D1 adapter]. Version pinned; upgrades go through the test suite.
- Plugins used: `emailOTP`, social providers, `passkey`, `username`, `deviceAuthorization`, `admin` (roles, bans),
  built-in rate limiting (stored in D1, not memory).
- **Sessions**: HttpOnly, Secure, SameSite=Lax cookie, 30-day rolling, revocable from the Devices page.
  This needs the website and API on **one registrable domain** (`ridersrebuilt.<tld>` and `api.ridersrebuilt.<tld>`):
  browsers block third-party cookies between `github.io` and `workers.dev`. **Decision D1 (§14)**.
  Fallback without a domain: Better Auth bearer-token plugin, short-lived token in `sessionStorage`, strict
  Content-Security-Policy (no inline scripts, user text always inserted as text) [rec only if no domain].
- CSRF: SameSite cookies + Origin check on every state-changing request (allow-list like today's `ORIGINS`).

### 3.3 Device linking (consoles, phones, PC game)

The game cannot type passwords comfortably and must not carry secrets in plain UDP. Flow:

1. First time the player opens **Online > Riders ID > Link this device**, the game creates an **Ed25519 key
   pair** (Monocypher, BSD-2/CC0, ~2 files; already portable to every target) and stores the private key in the
   game's save folder next to the existing player id file. It never leaves the device.
2. Game → relay `LINK_START(pubkey, platform, device name)`. Relay → API `POST /v1/device/code` (server-to-server,
   §3.5). API (Better Auth device plugin) returns `user_code` (8 chars, `BCDF-GHJK` alphabet, no vowels or
   look-alikes), `expires_in` 600 s, `interval` 5 s.
3. Game shows the code **and a QR** of `https://<site>/link?code=BCDF-GHJK` (nayuki QR Code generator, MIT)
   plus the short URL to type.
4. Player opens the link on a phone/PC, signs in (or creates an account), sees "Link **Switch** named
   *Living room*?" and approves.
5. Game polls `LINK_POLL` through the relay every 5 s; on approval the API stores the **public key** against the
   account (`devices` row) and returns the username. Code is single-use; 10 wrong codes per IP per 10 min.
6. **Every later session**: the relay's COOKIE already carries a fresh value; the game adds
   `device_id + Ed25519 signature(relay nonce ‖ session token ‖ NET_COMPAT)` to HELLO. The relay verifies with the
   public key (cached from the API, 10 min) and marks the session as that account. Replays of a stolen packet fail
   (nonce is per session and minute-bound).
7. Unlink from the website (Devices page) or the game. A revoked key is refused at the next HELLO; the relay
   refreshes its key cache on a revoke push.

The **PC launcher** uses the same key file: it signs an API challenge (`POST /v1/device/token`) and gets a
15-minute access token for HTTPS calls (messages, friends). Same for any future in-game HTTPS client.

### 3.4 Recovery, deletion, privacy controls

- **Recovery**: any linked sign-in method works; players are nudged to add a second one (email + Discord, or a
  passkey). Lost everything: support email; staff can attach a new email only after proof of a linked device
  (sign a code from a still-linked console) or of the old email. No security questions.
- **Deletion** (Settings > Delete account): immediate sign-out of every device, 14-day grace (cancel by signing
  in), then a job removes PII (email, sign-in links, DOB band, messages they sent → "deleted", avatar, presence,
  friends, device keys). Race results stay as **"Deleted rider"** with no link, so other players' histories and
  boards stay correct. Moderation records keep only a hashed user id for 1 year (abuse repeat detection).
- **Export**: Settings > Download my data → JSON (profile, results, friends, messages they sent/received, reports
  they filed), produced by a queued job, link valid 24 h.
- **Privacy settings**: profile visible to everyone / friends / only me; show online status (on/off); who can send
  friend requests (everyone / friends of friends / nobody); messages (friends / nobody); appear on global boards
  (on/off: off shows "Hidden rider").

### 3.5 Service-to-service trust

- Relay → API: each request carries `X-Relay-Id`, timestamp and an HMAC-SHA256 over method, path, timestamp and
  body hash with `RELAY_API_SECRET` (Worker secret + a root-only `EnvironmentFile` on the VM, never in the repo).
  ±60 s window, nonce cache in a DO to stop replays.
- API → relay pushes (revocations, invites): relay polls `GET /v1/relay/events?since=` every 2 s with the same
  signing (no inbound HTTP port on the VM). Simple, firewall-friendly.
- Verifier → API: its own secret `VERIFIER_SECRET`, can only fetch jobs and post verdicts.

---

## 4. Database schema (D1 / SQLite)

Migrations live in `server/online/migrations/NNNN_name.sql`, applied with `wrangler d1 migrations apply`
(local, then remote). Every migration is additive or comes with a tested backfill; never edit an applied one.
Better Auth's own tables (`user`, `session`, `account`, `verification`, `passkey`, `deviceCode`) are generated by
its CLI into migration `0001`; our tables reference `user.id`.

```sql
-- 0002_core.sql  (ids are text UUIDv7 unless noted; times are integer ms since epoch)
CREATE TABLE profile (
  user_id TEXT PRIMARY KEY REFERENCES user(id) ON DELETE CASCADE,
  username TEXT NOT NULL, username_lc TEXT NOT NULL UNIQUE,
  avatar_id TEXT NOT NULL DEFAULT 'emblem-01',      -- preset gallery only at launch
  age_band TEXT NOT NULL CHECK (age_band IN ('13-15','16-17','18+')),
  age_band_changes_at INTEGER,                       -- recompute band, no birth date kept
  role TEXT NOT NULL DEFAULT 'rider' CHECK (role IN ('rider','trusted','moderator','admin')),
  status TEXT NOT NULL DEFAULT 'active' CHECK (status IN ('active','suspended','banned','deleting')),
  delete_after INTEGER, created_at INTEGER NOT NULL, renamed_at INTEGER
);
CREATE TABLE username_hold (username_lc TEXT PRIMARY KEY, until INTEGER NOT NULL);
CREATE TABLE privacy (
  user_id TEXT PRIMARY KEY REFERENCES user(id) ON DELETE CASCADE,
  profile_vis TEXT NOT NULL DEFAULT 'everyone', show_online INTEGER NOT NULL DEFAULT 1,
  friend_req TEXT NOT NULL DEFAULT 'everyone', dms TEXT NOT NULL DEFAULT 'friends',
  on_boards INTEGER NOT NULL DEFAULT 1
);  -- defaults for 13-17 set by the sign-up code: friend_req='friends_of_friends', show_online=0
CREATE TABLE device (
  id TEXT PRIMARY KEY, user_id TEXT NOT NULL REFERENCES user(id) ON DELETE CASCADE,
  pubkey BLOB NOT NULL UNIQUE, platform TEXT NOT NULL, name TEXT NOT NULL,
  guest_player_id BLOB,                              -- the device's old 16-byte id, to merge guest stats once
  created_at INTEGER NOT NULL, last_seen INTEGER, revoked_at INTEGER
);

-- 0003_rules_and_races.sql
CREATE TABLE ruleset (
  id TEXT PRIMARY KEY,                -- 'rebuilt-1', 'original-1'
  family TEXT NOT NULL,               -- 'rebuilt' | 'original' | later 'edition:<content key>'
  net_compat_min INTEGER NOT NULL, net_compat_max INTEGER,
  rules_flags INTEGER NOT NULL,       -- exact room rules bits the relay must see (ring cap, hold boost, super...)
  content_fp TEXT,                    -- track D fingerprint; NULL = retail disc content
  rated INTEGER NOT NULL DEFAULT 1, active INTEGER NOT NULL DEFAULT 1, notes TEXT
);
CREATE TABLE track (id INTEGER PRIMARY KEY, slug TEXT UNIQUE NOT NULL, name TEXT NOT NULL);
CREATE TABLE racer_kind (id TEXT PRIMARY KEY, kind TEXT NOT NULL CHECK (kind IN ('character','gear')),
  name TEXT NOT NULL, source TEXT NOT NULL DEFAULT 'retail');  -- 'retail' | 'rebuilt' | 'edition:<key>' | 'mod:<key>'
CREATE TABLE race (
  id TEXT PRIMARY KEY, ruleset_id TEXT NOT NULL REFERENCES ruleset(id), track_id INTEGER NOT NULL,
  mode TEXT NOT NULL,                 -- 'quick' | 'room' | 'time_attack' | 'tournament'
  rated INTEGER NOT NULL, season_id TEXT, build TEXT NOT NULL, net_compat INTEGER NOT NULL,
  started_at INTEGER NOT NULL, ended_at INTEGER, frames INTEGER,
  verify_state TEXT NOT NULL DEFAULT 'consensus'
    CHECK (verify_state IN ('consensus','pending_replay','replay_ok','replay_failed','void')),
  input_log_key TEXT,                 -- R2 object, rated races only
  void_reason TEXT
);
CREATE TABLE race_entry (
  race_id TEXT NOT NULL REFERENCES race(id), seat INTEGER NOT NULL,
  user_id TEXT REFERENCES user(id) ON DELETE SET NULL,   -- NULL = guest or deleted
  character_id TEXT NOT NULL, gear_id TEXT NOT NULL,
  place INTEGER, finish_frames INTEGER, best_lap_frames INTEGER, dnf INTEGER NOT NULL DEFAULT 0,
  rating_before REAL, rating_after REAL,
  PRIMARY KEY (race_id, seat)
);
CREATE INDEX race_entry_user ON race_entry(user_id, race_id);

-- 0004_ratings_boards.sql
CREATE TABLE season (id TEXT PRIMARY KEY, name TEXT NOT NULL, starts_at INTEGER NOT NULL, ends_at INTEGER);
CREATE TABLE rating (
  user_id TEXT NOT NULL REFERENCES user(id) ON DELETE CASCADE, ruleset_family TEXT NOT NULL,
  season_id TEXT NOT NULL, mu REAL NOT NULL, sigma REAL NOT NULL, races INTEGER NOT NULL DEFAULT 0,
  wins INTEGER NOT NULL DEFAULT 0, podiums INTEGER NOT NULL DEFAULT 0, updated_at INTEGER NOT NULL,
  PRIMARY KEY (user_id, ruleset_family, season_id)
);
CREATE TABLE personal_best (
  user_id TEXT NOT NULL REFERENCES user(id) ON DELETE CASCADE, ruleset_id TEXT NOT NULL,
  track_id INTEGER NOT NULL, category TEXT NOT NULL,     -- 'race' | 'lap'
  frames INTEGER NOT NULL, race_id TEXT NOT NULL, verified INTEGER NOT NULL DEFAULT 0, set_at INTEGER NOT NULL,
  PRIMARY KEY (user_id, ruleset_id, track_id, category)
);
CREATE INDEX pb_board ON personal_best(ruleset_id, track_id, category, verified, frames);
CREATE TABLE board_cache (key TEXT PRIMARY KEY, json TEXT NOT NULL, built_at INTEGER NOT NULL);

-- 0005_social.sql
CREATE TABLE friendship (a TEXT NOT NULL, b TEXT NOT NULL, since INTEGER NOT NULL,
  PRIMARY KEY (a, b), CHECK (a < b));                    -- one row per pair
CREATE TABLE friend_request (from_id TEXT NOT NULL, to_id TEXT NOT NULL, created_at INTEGER NOT NULL,
  PRIMARY KEY (from_id, to_id));
CREATE TABLE block (blocker TEXT NOT NULL, blocked TEXT NOT NULL, created_at INTEGER NOT NULL,
  PRIMARY KEY (blocker, blocked));
CREATE TABLE mute (muter TEXT NOT NULL, muted TEXT NOT NULL, PRIMARY KEY (muter, muted));
CREATE TABLE dm_thread (id TEXT PRIMARY KEY, a TEXT NOT NULL, b TEXT NOT NULL, created_at INTEGER NOT NULL,
  UNIQUE (a, b), CHECK (a < b));
CREATE TABLE dm_message (id TEXT PRIMARY KEY, thread_id TEXT NOT NULL REFERENCES dm_thread(id),
  sender TEXT, body TEXT NOT NULL, created_at INTEGER NOT NULL, deleted INTEGER NOT NULL DEFAULT 0);
CREATE INDEX dm_by_thread ON dm_message(thread_id, created_at);
CREATE TABLE invite (id TEXT PRIMARY KEY, from_id TEXT NOT NULL, to_id TEXT NOT NULL,
  room_code TEXT NOT NULL, ruleset_id TEXT, created_at INTEGER NOT NULL, expires_at INTEGER NOT NULL);

-- 0006_forum.sql
CREATE TABLE forum_category (id TEXT PRIMARY KEY, name TEXT NOT NULL, sort INTEGER NOT NULL,
  min_role TEXT NOT NULL DEFAULT 'rider', locked INTEGER NOT NULL DEFAULT 0);
CREATE TABLE forum_thread (id TEXT PRIMARY KEY, category_id TEXT NOT NULL, author TEXT, title TEXT NOT NULL,
  created_at INTEGER NOT NULL, last_post_at INTEGER NOT NULL, posts INTEGER NOT NULL DEFAULT 1,
  pinned INTEGER NOT NULL DEFAULT 0, locked INTEGER NOT NULL DEFAULT 0, hidden INTEGER NOT NULL DEFAULT 0);
CREATE INDEX thread_list ON forum_thread(category_id, hidden, pinned DESC, last_post_at DESC);
CREATE TABLE forum_post (id TEXT PRIMARY KEY, thread_id TEXT NOT NULL, author TEXT, body TEXT NOT NULL,
  created_at INTEGER NOT NULL, edited_at INTEGER, hidden INTEGER NOT NULL DEFAULT 0);
CREATE INDEX post_list ON forum_post(thread_id, created_at);

-- 0007_moderation.sql
CREATE TABLE report (id TEXT PRIMARY KEY, reporter TEXT, target_user TEXT,
  target_kind TEXT NOT NULL,            -- 'profile'|'dm'|'post'|'thread'|'chat'|'race'|'username'
  target_id TEXT NOT NULL, reason TEXT NOT NULL, note TEXT, snapshot TEXT NOT NULL,  -- copy of the content
  state TEXT NOT NULL DEFAULT 'open', created_at INTEGER NOT NULL, handled_by TEXT, handled_at INTEGER);
CREATE INDEX report_queue ON report(state, created_at);
CREATE TABLE sanction (id TEXT PRIMARY KEY, user_id TEXT NOT NULL, kind TEXT NOT NULL,  -- warn|chat_mute|suspend|ban|rated_ban
  reason TEXT NOT NULL, starts_at INTEGER NOT NULL, ends_at INTEGER, by_user TEXT NOT NULL, report_id TEXT);
CREATE TABLE audit_log (id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, actor TEXT NOT NULL,
  action TEXT NOT NULL, target TEXT, detail TEXT);       -- append-only: no UPDATE/DELETE route exists
CREATE TABLE verify_job (race_id TEXT PRIMARY KEY, reason TEXT NOT NULL, state TEXT NOT NULL DEFAULT 'queued',
  claimed_at INTEGER, verdict TEXT, detail TEXT);

-- Later (reserved names, not created yet): achievement, user_achievement, challenge, challenge_entry,
-- tournament, tournament_entry, reward, user_reward, guest_merge.
```

Write budget check: a 4-player rated race ≈ 1 race + 4 entries + 4 ratings + ≤ 8 PBs + indexes ≈ 40 rows; the
free 100 k rows/day allows ~2,000 rated races a day before any other writes. Board pages read `board_cache`
(rebuilt at most once a minute per board), not raw tables.

---

## 5. API design (`/v1`, JSON, one Worker)

Rules for every route: authenticate, then **authorize in code against the D1 row** (owner, friend, role), then
validate the body with a schema (zod), then rate-limit (per user and per IP hash, in a DO). Errors are plain
sentences like the Race Room's. Pagination by cursor. No route returns another user's email, DOB band, device
list or IP hash.

| Area | Routes (method path → who) |
| --- | --- |
| Auth (Better Auth) | `/v1/auth/*` (sign-in, OTP, OAuth callbacks, passkeys, sessions, sign-out) |
| Device | `POST /device/code` (relay), `POST /device/poll` (relay), `POST /device/approve` (signed-in user), `GET /me/devices`, `DELETE /me/devices/:id`, `POST /device/token` (launcher: signed challenge → 15-min token) |
| Me | `GET /me`, `PATCH /me` (username, avatar), `GET/PATCH /me/privacy`, `POST /me/export`, `POST /me/delete`, `POST /me/delete/cancel` |
| Profiles | `GET /users/:username` (privacy-filtered), `GET /users/:username/races?cursor=` |
| Boards | `GET /boards/rating?ruleset=rebuilt&season=&scope=global|friends`, `GET /boards/time?ruleset=&track=&category=race|lap&scope=` |
| Races | `GET /races/:id` (entries, verify state, replay link if public) |
| Friends | `GET /friends`, `POST /friends/requests` {username}, `POST /friends/requests/:from/accept|decline`, `DELETE /friends/:username` |
| Safety | `POST /blocks` / `DELETE /blocks/:username`, `POST /mutes` …, `POST /reports` {kind, id, reason, note} |
| Messages | `GET /dm`, `GET /dm/:thread?cursor=`, `POST /dm/:username` {body}, `DELETE /dm/messages/:id` (own), `GET /ws` (WebSocket: Inbox DO → new messages, friend requests, invites, presence) |
| Invites | `POST /invites` {username, room_code} (sender must be in that room: relay confirms), `GET /invites` |
| Forum | `GET /forum`, `GET /forum/:cat?cursor=`, `POST /forum/:cat` {title, body}, `GET /threads/:id`, `POST /threads/:id/posts`, `PATCH/DELETE /posts/:id` (own, 15-min edit window for new accounts) |
| Moderation (moderator+) | `GET /mod/reports`, `POST /mod/reports/:id/resolve` {action}, `POST /mod/sanctions`, `DELETE /mod/sanctions/:id`, `POST /mod/posts/:id/hide`, `POST /mod/races/:id/void`, `GET /mod/audit` (admin) |
| Relay only (HMAC) | `GET /relay/keys/:device_id`, `POST /relay/presence` (batch), `POST /relay/race/begin`, `POST /relay/race/result`, `POST /relay/race/log` (R2 upload URL), `GET /relay/events?since=` |
| Verifier only | `POST /verifier/claim`, `GET /verifier/job/:race` (signed R2 URL), `POST /verifier/verdict` |
| Public status | `GET /status` (counts; replaces the sslip.io fetch in the Race Room) |

---

## 6. Competitive racing

### 6.1 Rated and casual, one pool

- **Quick race** (public matchmaking) on an active rated ruleset = **rated** for every signed-in racer whose
  account is in good standing. Guests in the same room race normally and are not rated. A signed-in player can
  switch on "Casual only" in Online settings (their races are recorded in history but do not change rating).
- **Private and public custom rooms** = casual by default (stops friends trading wins). Results go to history
  and personal bests only after replay verification.
- **Time attack** (solo): personal bests by uploaded replay (§7.4).
- Matchmaking prefers similar rating once more than ~20 rated players are waiting; until then it fills rooms
  first (an empty queue is worse than an uneven race). Pool split only by ruleset family and NET_COMPAT.
- If the `original` pool has nobody for 30 s, the game offers "Race Rebuilt rules instead?" (one tap).

### 6.2 Rulesets and future content

- A ruleset row = `family` + exact `rules_flags` the relay must see in CREATE/QUICK + `NET_COMPAT` range +
  optional `content_fp` (architecture track D fingerprint of the effective game files).
- `rebuilt-1`: today's default online rules (balanced Super Sonic, online rules flag, generated online save,
  announcer default). `original-1`: retail gameplay values with the online rules (no CPU racers, host menus):
  needs one new host rule bit "original gameplay" that turns off every Rebuilt gameplay change [build item].
- A new release that changes gameplay bumps `NET_COMPAT` (already the rule) and adds `rebuilt-2` in the **same
  family**: ratings continue, time boards split by ruleset id (old times stay visible under "previous rules").
- **Custom gears, characters, editions**: `racer_kind.source` and `ruleset.family = 'edition:<content key>'`.
  Any imported edition or gameplay mod automatically gets its own boards, keyed by its content fingerprint, with
  no names, per-mod flags or allow/block lists anywhere (project rule "Bring your own Riders"). Such boards are
  casual-rated (consensus only) because the verifier can only replay content it has; a fingerprint becomes rated
  automatically once enough distinct players race it (e.g. 50 in 30 days), using the same rules as every other.
- Seat counts are never hard-coded: the result packets, `race_entry` and the rating model take N racers, so the
  planned eight-player rooms (and beyond) need no schema or protocol change.

### 6.3 Rating

- **OpenSkill (Plackett–Luce model)**, MIT library, designed for free-for-all races of 2–8 players (fits the
  future 8-player rooms). Per ruleset family per season.
- Shown as a **Rider Level** (Bronze/Silver/Gold/Platinum/Chaos Emerald tiers) computed from μ − 2σ, plus the
  number. First 10 races are placement races (bigger σ, shown as "Placing 3/10").
- Leavers: a player whose session ends before the finish counts as last (DNF) if they left voluntarily or lost
  connection with no reconnect inside 20 s. Repeated quits → 10-minute rated cooldown.
- Anti-farming: rating change against the same opponent set is reduced after 3 races in 24 h; accounts that
  share a device key or IP hash with an opponent do not gain rating from each other.
- **Seasons** (later, M8): 8–12 weeks, soft reset (σ raised), season rewards (profile badges/frames only, never
  gameplay advantages).

### 6.4 Leaderboards

- Global and friends-only for: rating (per family, per season, all-time peak), race time per track, lap time per
  track, wins and podiums.
- "Friends" boards are computed per request from the friend list (≤ 200 friends) joined with `rating` /
  `personal_best`, cached 60 s per user.
- Only `verify_state IN ('consensus','replay_ok')` for rating boards and **only `verified = 1`** for time boards'
  top 100. Unverified PBs show on the player's own profile as "awaiting check".

---

## 7. Race validation and anti-cheat

### 7.1 What we can and cannot stop (honest scope)

Open source means anyone can build a modified game. No kernel anti-cheat (excluded by design). What protects us:

| Threat | Defence | Strength |
| --- | --- | --- |
| Faked race time / place sent to a server | Server never accepts a client number alone; result needs consensus + relay witness | Strong |
| Memory hacks / modified physics in a multiplayer race | Lockstep RAM checksums every frame: the honest machine desyncs and the race is void [confirmed mechanism] | Strong (needs ≥1 honest peer) |
| Cheat settings (999 rings, Limit Break, flight) in rated play | Rules flags are fixed per ruleset; the relay refuses other flags in rated rooms; the flags are game state, so a liar desyncs | Strong |
| Fake solo time-attack runs | Replay verification by the real game; reproducing the time proves the inputs are legal | Strong for physics, **not** against tool-assisted input |
| Tool-assisted / macro input | Statistics (frame-perfect streaks, impossible reaction times), top-board human review, reports | Weak to medium: accepted limitation |
| Collusion (all players cheat together, alt accounts) | Rated only in random Quick races, same-device/IP links, diminishing returns, review | Medium |
| Lag switching / leaving to dodge losses | Leaver = DNF + cooldown; relay knows who stopped sending | Strong |
| Forged relay packets / stolen sign-in | Address cookies + per-session token (exists) + device-key signatures | Strong |

### 7.2 Rated multiplayer pipeline

1. Room fills on the relay; ruleset known from the rules flags. Relay: `race/begin` → API creates `race` row
   (rated or not), returns `race_id`.
2. At race start each client sends `RACE_BEGIN` (track, each seat's character and gear, NET_COMPAT, build,
   rules flags). These are read from game RAM, which is covered by the checksum, so all honest clients agree.
   The relay requires all reports to be identical.
3. During the race the relay **stores every DATA payload** (seat, sequence) for rated races in memory, compressed
   on the fly; it already sees them because it forwards them. ≈ 2.7 KB/s per racer before compression.
4. At the finish each client sends `RESULT` (per seat: place, finish frame, best lap, DNF) read from RAM, plus the
   final checksum. Relay accepts when every still-connected human client sent the **same** report and the
   session never desynced. Mismatch → `void` + automatic replay job (someone's game is lying or broken).
5. Relay → API `race/result` (+ input log to R2 via a pre-signed URL). API applies ratings in one D1 batch.
6. **Sampling**: 5 % of rated races, every race that moves anyone into the top 100, and every disputed race get a
   replay job. A failed replay voids the race and flags the involved accounts for review (not an automatic ban).

### 7.3 Replay verifier

- The PC game in `SR_HEADLESS=1` + `SR_REPLAY=<file>` mode [both exist], plus a new `SR_VERIFY_OUT=<json>` that
  writes the finish data read from RAM and the checksum verdict. A tool converts the relay's input log into a
  recording file (both carry the same inputs).
- Runs as a small daemon that polls `/verifier/claim`, downloads the log, runs the matching build (the verifier
  keeps one build per released NET_COMPAT), posts the verdict. One headless replay of a 3-minute race takes about
  the race length or less (no vsync).
- **It needs the game**, so it must run on hardware with the owner's own disc. Recommended start: the owner's PC,
  in the background, minimized. Option: the Oracle A1 VM with the owner's copy. **Decision D3 (§14).** Until the
  verifier runs, time boards show "awaiting check" and only consensus-rated races count.
- Prerequisite build item: confirm RAM addresses for per-racer finish time, place and lap times
  (`docs/notes/game-addresses.md` has timers but not this yet).

### 7.4 Time attack (solo personal bests)

- The game records the run (`SR_RECORD` internals) and, if the time beats the player's PB, uploads it through the
  relay in chunks (`REPLAY_PUT`, ≤ 1 KB packets, resumable) or through the launcher over HTTPS on PC.
- PB = `verified = 0` until the verifier replays it to the same finish frame with every checksum equal.
- Top-10 entries per track also get a human glance at the input statistics panel before being featured.

### 7.5 Server-side checks that cost nothing

Finish frames within track minimum (fastest verified time × 0.9), wall-clock race duration ≥ frames/60 − 2 s
(the relay measures it), NET_COMPAT and build in the allow-list of released builds (a mismatch is unrated, not
refused: dev builds still race casually).

---

## 8. Social features

- **Friends**: request by username (or from a race's player list / profile), accept/decline, remove. Max 200.
  Requests honour privacy (`friend_req`), blocks, and teen defaults.
- **Presence**: relay batches "online / in lobby / racing (track) / idle" every 30 s to `PresenceHub`; website
  and launcher get it over the Inbox WebSocket; only friends see it, and only if `show_online`.
- **Invites**: in a room, the game shows the friends who are online; Invite → relay → API → the friend's game
  (relay event) and website/launcher (Inbox). Accepting joins by the room's code. Expires with the room.
- **Direct messages**: website and launcher (full keyboard) at launch; in-game shows a notification and the
  unread count, and offers quick replies (preset phrases) in a later milestone. Synchronised because there is one
  store (D1) and one live channel (Inbox DO) for every client.
  - Only between **mutual friends**, never with blocked users, 1,000 characters, links refused for accounts under
    7 days or under 18 (reuses `filter.js` `hasLink`), 20 messages a minute, 300 a day.
  - Kept 180 days, then deleted. Staff read a conversation **only** through a report's snapshot (documented in the
    privacy notice).
- **Forum threads** (Community > Threads): categories *Announcements* (staff), *General*, *Racing tips*,
  *Looking for races*, *Mods and editions*, *Help*. Plain text + auto-linked URLs for trusted users only, quotes,
  reactions later. Live chat (Race Room) stays as the fast lane; threads are the slow, searchable lane. GitHub
  Discussions remain for bug reports and development talk.

---

## 9. Safety, moderation and child protection

### 9.1 Legal and policy assessment (not legal advice; the owner decides, §14 D2)

- **US COPPA**: collecting personal information (an email, persistent ids tied to a person) from under-13s needs
  verifiable parental consent. Simplest compliant design: **no accounts under 13**; neutral age screen (date of
  birth, not "are you 13?"); if under 13, explain guest play and do not store the date. Guest play keeps only a
  random device id and is not used to identify a child.
- **EU/UK GDPR**: consent age for online services varies (13–16). We rely on contract/legitimate interest for the
  account itself and do not use consent-based tracking for account holders; analytics stays the existing opt-in.
- **UK Online Safety Act** applies to user-to-user services with UK users, including small ones (the Race Room
  chat already is one). Duties include an illegal-content risk assessment, a children's risk assessment if children
  can use it, working report and complaint routes, and acting on reports. **This plan includes writing those
  assessments** (`docs/online/risk-assessment.md`) before public messages or forums launch.
- **Privacy notice + terms** must exist before registration opens: what we store, why, how long, who sees it, how
  to delete. Drafted in M1, approved by the owner.

### 9.2 Protections built in

- Accounts 13+; **13–17 defaults**: online status hidden, friend requests from friends of friends only, DMs from
  friends only (cannot be widened to "everyone" because "everyone" does not exist for DMs), not shown on public
  friend lists, links blocked in DMs and posts.
- **Preset avatars only** at launch (original emblems drawn for the project; no uploads, so no image moderation).
- **New-account limits** (first 24 h or until 3 races): no DMs, no links, 1 thread an hour, slow mode in chat.
- Text filter (`filter.js`, extended: slurs list, contact-detail patterns like phone numbers and "add me on…"),
  applied to usernames, posts, DMs, room names. Filter hits on DMs to/from minors raise a report automatically.
- **Block** hides each other everywhere (profiles, boards' friends scope, invites, DMs, chat, rooms: the relay
  will not put two blocked players in the same Quick race). **Mute** hides only the other's text.
- **Report** from every surface (profile, post, DM, chat line, in-game player list after a race); the report keeps a
  snapshot of the content so deleting it does not erase evidence.

### 9.3 Moderation tools

- Roles: rider → trusted (granted manually or after 30 days + 50 races with no sanctions) → moderator → admin.
  The current Game Dev key becomes the **admin role** on the owner's account (passkey required for admin).
- Moderator page on the website (`mod.html`, hidden link): report queue sorted by severity (minor involved,
  threats, sexual content first), one-click actions (hide, warn, chat-mute 1 h/24 h/7 d, suspend, ban, rated ban,
  void race), notes, links to the user's recent history.
- Every action writes `audit_log` (append-only). Sanctions show the player a plain reason and an appeal address.
- **Escalation duty**: content suggesting child sexual exploitation is never just deleted: preserve, restrict the
  account, and report to NCMEC CyberTipline (US) as required for providers; the procedure is written in the
  moderation handbook (M1).
- **Rate limits** live in a Durable Object (shared across Worker instances, unlike today's per-instance memory),
  keyed by user and IP hash, with the same plain messages.

---

## 10. Platform integration

| Platform | Sign-in | Online features | Work |
| --- | --- | --- | --- |
| Website | Email code, Discord, Google, passkey | Everything; moderation | New pages + `riders-online.js` |
| PC launcher (Windows; Linux build of it) | Device key (shared with the game) | Profile card, friends + presence, messages, invites, link button | WinHTTP client, ImGui pages |
| PC game (Windows/Linux) | Device key via relay | Rated badge, friends list in lobby, invites, results, PBs | menu.cpp + relay.c |
| Switch / Switch 2 | Device key via relay; QR + code | Same as PC game; messages: notification + quick replies later | Same code; QR drawn in the overlay |
| Android (PC-assisted and No-PC) | Device key via relay; "Open link" button opens the phone browser directly | Same as PC game | Same code + Android intent |
| iOS (offline v0.9.0) | Later | Later | — |

- **No game ever needs HTTPS** for accounts: works on every console build that has the relay today.
- **Guest stats merge**: when a device is linked for the first time, the API offers to attach that device's
  existing guest race history (relay knows the guest player id per race from the moment M3 ships; older races are
  not recorded, nothing to merge before that).
- **NET_COMPAT is unaffected** by accounts (accounts are relay-level, not game state). Only the "original
  gameplay" host rule (§6.2) needs a NET_COMPAT bump.

---

## 11. Website structure

Same header, footer, background, `site.css` tokens and partials. New pages (static HTML from `src/pages`):

| Page | Content |
| --- | --- |
| `account.html` | Sign in / create account; profile settings, privacy, sign-in methods, Devices, export, delete |
| `link.html` | Device approval (`?code=`), works on a phone after scanning the QR |
| `rider.html?u=<name>` | Profile: avatar, level per ruleset, wins/podiums, recent races, PBs, friend button (static host → query param) |
| `leaderboards.html` | Tabs: Rating / Times; ruleset switch; Global / Friends; season picker |
| `race.html?id=` | One race: entries, times, verify state |
| `friends.html` | Friends, requests, blocked, presence, invites |
| `messages.html` | DM threads (live over WebSocket) |
| `threads.html` (+ `?t=`) | Forum categories, threads, posts |
| `mod.html` | Moderator tools (role-checked by the API; the page itself has no secrets) |
| `race-room.html` | Unchanged; shows the username and level badge for signed-in riders |

Header gains a small **Sign in** / avatar button. All user text is inserted with `textContent`. A strict CSP is
added site-wide. Analytics consent stays as is and is never tied to accounts.

---

## 12. Operations

### 12.1 Costs

| Item | Free allowance [check] | Expected (≈ 300 daily players) | Paid trigger |
| --- | --- | --- | --- |
| Workers requests | 100 k/day (shared with Race Room) | 30–60 k/day if pages use WebSockets, not polling | Workers Paid $5/mo (10 M/mo) |
| D1 | 5 M reads, 100 k writes/day, 5 GB | < 30 k writes/day | Same $5 plan raises limits |
| Durable Objects | Free plan, SQLite-backed | Presence + inboxes | Same $5 plan |
| R2 | 10 GB, 1 M writes/mo | Rated logs ≈ 50 KB × 2 k/day ≈ 3 GB/mo → keep 90 days | $0.015/GB-month |
| Email | Resend 3 k/mo (100/day) | Sign-in codes; passkeys/Discord reduce it | $20/mo tier or switch sender |
| Oracle relay VM | Always Free | Unchanged | — |
| Domain | — | ~$10–15/yr (optional, D1) | — |

Before the free row-write limit becomes a risk, the API sends an alert (cron Worker counts rows written per day
and emails the owner at 70 %). The game keeps working if D1 refuses writes: races become unrated (below).

### 12.2 Outages: gameplay never depends on the API

- Offline, LAN and direct play: no change, no network calls.
- **API down**: the relay keeps matchmaking and racing. Signed-in sessions continue as guests with a banner
  "Riders ID is offline: races won't count". Results of the last 60 minutes are spooled on the relay's disk and
  submitted later (consensus data is kept; ratings applied in order on recovery).
- **Relay down**: exactly today's behaviour (game offers LAN/direct). Website shows "Online racing unavailable".
- Verifier off: PBs wait as "awaiting check".

### 12.3 Backups and migrations

- D1 Time Travel (7 days on Free) for "undo the last hour".
- Nightly GitHub Action: `wrangler d1 export` → encrypted with **age** to a public key in the repo → uploaded to a
  private R2 bucket (30 dailies + 12 monthlies). Private key only with the owner (offline, password manager).
  Monthly restore test into a scratch D1 database (automated, reports row counts).
- Migrations: `migrations/*.sql`, applied by CI to a preview database on every PR, to production only by the
  owner-approved deploy workflow. Each migration has a test that runs on a copy of the previous schema.

### 12.4 Secrets (never in the repo or in any client)

| Secret | Lives in |
| --- | --- |
| `BETTER_AUTH_SECRET`, OAuth client secrets (Discord, Google), email API key | Worker secrets (`wrangler secret put`) |
| `RELAY_API_SECRET` | Worker secret + root-only env file on the relay VM |
| `VERIFIER_SECRET` | Worker secret + the verifier machine's local config |
| Cloudflare API token for backups/deploys | GitHub Actions secret (environment with required approval) |
| Backup private key | Owner only, offline |
| Device private keys | Each device's save folder; never uploaded |

The guard (`tools/check_no_game_data.py`) gets a secrets pattern check for `server/online/` (tokens, `.dev.vars`).

---

## 13. Milestones and acceptance tests

Each milestone: its own branch from main, tests green, PC route tested, device tests where it touches the game,
user OK before any deploy that real players see. Nothing ships in a release without the release skill.

| # | Milestone | Content | Acceptance (all automated unless marked) |
| --- | --- | --- | --- |
| **M0** | Foundations | `server/online/` skeleton, wrangler config, D1 migrations 0001–0002, Better Auth (email code + Discord), vitest with the Workers pool (Miniflare), CI job, staging Worker on `*.workers.dev` | Sign-up/sign-in/sign-out against local D1; session cookie flags; unknown origin refused; migrations apply from empty and from previous |
| **M1** | Policies | Privacy notice, terms, risk assessments, moderation handbook (drafts for the owner) | Owner approves the texts **[user]** |
| **M2** | Device linking | Monocypher + QR in the runtime; relay LINK_START/POLL + signed HELLO (capability bit, old clients unaffected); `devices` page | PC: link, relaunch, signed in; revoke → refused next HELLO; replayed HELLO refused; old client joins as guest; 10 wrong codes → limited. Device: Switch + Android link via QR **[hardware]** |
| **M3** | Profiles + history | Profile, username rules, avatars, race recording via relay (begin/result consensus), `rider.html` | 4-client relay test (`tools/test_online_room.py`) produces one race row with 4 identical entries; one client lying about its place → race void; desync → void |
| **M4** | Ratings + boards | OpenSkill, rated Quick race, leaver DNF, boards + friends scope, cache | Rating math golden tests; 200 simulated races keep D1 writes under budget; guest+account mixed room rates only accounts; private room unrated |
| **M5** | Verifier | `SR_VERIFY_OUT`, log→recording converter, daemon, R2 logs, sampling, time-attack upload | A recorded race replays to identical finish frames; a log with one altered input → `replay_failed`; tampered finish frame → void |
| **M6** | Friends, presence, invites | Friends, requests, blocks, presence hub, invites to game + web | Block prevents request/invite/DM/same Quick race; presence hidden when off; invite reaches a PC game and a web page |
| **M7** | Messages + forum | Inbox DO, DMs web + launcher, forum, reports, mod page, filters, new-account limits | Abuse suite (below) green; launcher and web show the same thread live |
| **M8** | Seasons + challenges | Seasons, weekly challenges (ruleset + track + goal, verified), profile rewards | Season rollover test; challenge completion only from verified races |
| **M9** | Later | Achievements (planned v1.0 item, same account), tournaments (bracket of private rated rooms with admin seeding), 8-player rooms in the rating model | Per their own plans |

### 13.1 Security and abuse test suite (runs in CI)

- **Authorization matrix**: every route × {anonymous, guest token, rider, other rider, blocked rider, teen,
  suspended, moderator, admin, relay HMAC, verifier HMAC} → expected status. Generated from the route table so a
  new route without an entry fails the build.
- IDOR: read/edit/delete another user's DM, profile private fields, devices, reports → 403/404.
- Teen protections: adult cannot DM a teen non-friend; teen privacy cannot be widened past caps; filter hit on a
  teen DM opens a report.
- Rate limits: bursts on sign-in codes, device codes, friend requests, DMs, posts, reports → 429 with plain text.
- Input: oversize bodies, invalid UTF-8, zero-width/bidi characters in usernames, homoglyph usernames, HTML/JS in
  every text field rendered back as text.
- Relay HMAC: wrong secret, old timestamp, replayed nonce, body changed after signing → refused.
- Race integrity: mismatched RESULT, missing RESULT, result for a race the relay never began, ruleset flags not
  matching, NET_COMPAT not in allow-list → unrated/void as specified.
- Relay (Go tests + fuzz): signed HELLO parsing, LINK packets, oversize/short packets, key-cache revocation.
- Deletion: after grace, no PII row remains (scripted scan of every table); results show "Deleted rider".
- Backup restore drill (monthly job).

---

## 14. Decisions for the owner (everything else is decided above)

| # | Decision | Recommendation | Why it needs you |
| --- | --- | --- | --- |
| D1 | Buy a domain (~$10–15/yr) for site + API | **Yes**, e.g. via Cloudflare Registrar (at cost); GitHub Pages keeps hosting the site | Money + your account. Without it sign-in still works, with weaker token storage |
| D2 | Age policy and the privacy/terms/risk texts | 13+ accounts, teen defaults as §9.2; I draft, you approve | Legal and product responsibility is yours |
| D3 | Where the replay verifier runs with your disc | Your PC in the background first; Oracle A1 later if wanted | It runs the game from your own copy |
| D4 | Create developer apps: Discord, Google OAuth, email sender (Resend), and later Apple | Discord + Google + Resend at M0 | Needs your logins; you paste the secrets with `wrangler secret put` |
| D5 | Workers Paid ($5/mo) if traffic passes 70 % of free limits | Approve only when the alert fires | Money |
| D6 | Moderators beyond you | Start with you only; add 1–2 trusted community members before forums open | People and trust |

## 15. Open questions to settle during the build (no decision needed now)

- Exact RAM addresses for per-racer finish time, place, lap times (M3/M5 prerequisite).
- Whether netplay's DATA payload alone reconstructs a full recording, or the relay log needs a small client
  header (M5 spike).
- Better Auth device-authorization plugin status on the version we pin (beta docs vs stable) [check at M2]; if it
  is unsuitable, the same RFC 8628 flow is ~150 lines on top of Better Auth sessions.
- Durable Object free-plan request counting for hibernating WebSockets [check at M6].
- Race Room migration: keep anonymous chat open, or require a Riders ID to post once accounts exist (owner
  preference later; default keeps guests).
