# OpenSmash online study, and what changes in our next online release

Kind: Research + plan. Study 2026-11-28 (Claude Doc "What OpenSmash teaches us about online",
https://claude.ai/artifact/LooJDMhNwQjLLib9HfgUxr), written up as a file and checked against our code on
2026-12-01. The work lives on branch `claude/online-relay` (a84e312). Details: docs/notes/online-relay.md and
docs/notes/online-roadmap.md on that branch. Ideas only: OpenSmash-Ultimate is GPL-3.0 (repo checked
2026-12-01: active, 334 stars); no code was taken.

Status words: **implemented** (code in), **tested** (by us, how), **accepted** (user played it), **released**.

## 1. In one paragraph

OpenSmash feels easy online because nobody types an address or swaps codes. The game joins a free relay server
by itself, shows rooms in its own menus, and the website shows who is online. Riders Rebuilt v0.10.2 still puts the
host's public IP inside the invite code, often needs both players to swap codes, and fails between two players in
the same house on an internet room or behind carrier NAT. The next release changes our online play to the same
model: our own small lobby + relay server. The deterministic lockstep and checksums we already have stay. On top
come four players, an in-race connection box, automatic input delay and plain refusal messages.

## 2. How OpenSmash does online (from the 2026-11-28 study)

| Piece | What players see | How it is built |
|---|---|---|
| Lobby servers | EU, NA East, South America; "Auto" pings all and keeps the fastest, saved for next start | one small Python script (standard library) on Oracle Cloud Always Free VMs, one setup script |
| Relay | every match goes through the lobby: nobody sees another player's IP | same server; direct connections only on community lobbies |
| Room list | everyone's rooms in the game's own list, open rooms first | lobby lists rooms per game build |
| Friends-only word | a typed group word hides your rooms from others | one text setting, no account |
| Private room code | `5ZQ9P-RK1Y8`, typos forgiven (O = 0, I/L = 1, case and dashes ignored) | encodes IP + port; only for self-hosting |
| Same house | the host announces itself every second; LAN joiners find it | UDP multicast + broadcast |
| Matchmaking | "Find a match" pairs two searching players with the same version and mods | lobby feature, "being tried out" |
| Version check | a room you can't join says why (version, build, which mods differ) | build id = version + mod hash |
| Ping in the fight | four bars + ms (green to 60, yellow to 120, red above) + delay frames | median of the last 5 quarter-second samples |
| Delay rule | input delay picked from the measured round trip, as a table | plus rollback for 1v1 fights |
| Desync | a box says so; a report file to send with the log | fight hash compared every few frames |
| Live counts | website + launcher: players online, rooms, matches, per region | `GET /status`, counts only, Caddy for HTTPS |
| Accounts, Discord | sign-in, mastery points, leaderboard; Rich Presence with Join | Supabase; Discord Social SDK |

Their player guide opens with a "Choose how to play" table and ends with a "What you see / What to check" table,
and each feature says what was tested.

## 3. Where we were already ahead (keep)

- **Crossplay on more devices:** PC, Switch, Switch 2 (branch), Android and Linux (branch) race each other.
  OpenSmash is PC first.
- **Every machine runs the same race:** lockstep with a rolling checksum over all 28 MB of guest RAM, so a desync
  is found within 28 frames and ends the race with a message, never two different races.
- **Plain guides, pictures, the Race Room chat on the website, same-house play with no setup, clear version
  messages.**

## 4. Our online format: v0.10.2 vs the next release

| Part | v0.10.2 (released) | Next release (`claude/online-relay`) | Status |
|---|---|---|---|
| Finding each other | invite code with the host's IP; often both swap codes | lobby on our relay server: Quick race, Open rooms, Create a room, Private room with a 10-digit code (number pad on consoles) | implemented; PC-tested, two copies + local server, 5,400 frames per mode, checksums equal |
| Who sees your IP | the other player (it's in the code) | nobody: everything goes through the relay | implemented (relay mode) |
| Router / NAT | UPnP or hole punching; carrier NAT fails | one outgoing UDP flow to the server: solves most NAT cases, but not networks that block outbound UDP or the port (some school / work firewalls, captive portals) | implemented; NAT matrix **not tested** |
| Same house, internet room | failed (no hairpin NAT) | LAN probe finds the host (CODEFIND / CODEHERE) | implemented; PC-tested |
| Players per race | 2 | 2-4, one picture per device, leavers become CPU racers, ready ticks, stage voting | implemented; hardware race 5 (OLED + S23 + PC bot, LAN): ~299,000 checksums equal [confirmed] |
| Code typing | 10 or 15 digits | 10 digits with a check digit (Damm), loose typing | implemented; unit test tests/inet_code_test.c |
| Ping in the race | F1 lobby page only | connection box: bars + ms + delay frames, colour held 1 s so one late packet doesn't flash red | implemented; PC-tested |
| Input delay | 4 frames on LAN; internet from the lobby ping | LAN 4; internet/relay automatic: two longest one-way legs (median + 2 x jitter) + 1 frame, 2-15, manual override; fixed at Start | implemented; PC-tested |
| Version check | NET_COMPAT + build, plain message | same | implemented |
| Live counts | none | server `GET /status`: players online, public rooms, racing, races today (counts only) | implemented; website / launcher display **not built** |
| Linux / Switch 2 online | no | branches `claude/linux-online`, `claude/switch2-online` | tested (PC + WSL; S2 hosts, PC joins, 17,813 frames equal); merge pending |

## 5. Efficiency: what we measured and what we change

### 5.1 Today's input packet (netplay.c, PROTO 6)

- One packet per frame per peer: 14-byte header, the unacknowledged frames (up to 32) x 8 bytes per seat, and the
  sender's last 8 checksums. A lost packet costs nothing: the next one carries the same frames again.
- Topology: a star around the host. Each guest sends its input to the host; the host sends every guest the
  complete set of all seats' inputs.
- Relay mode keeps this exactly (netplay's peers become virtual addresses), so inputs, delay, checksums and
  recordings behave the same on LAN, direct and relay.

### 5.2 Relay server cost (measured 2026-11-28, server + bots on one Windows PC)

| Players | Packets/s in | Lost | Server CPU | Memory |
|---|---|---|---|---|
| 100 (25 rooms of 4) | 8,700 | 0 % | ~15 % of one core | 14 MB |
| 400 (100 rooms of 4) | 34,000 | 0 % | ~60 % of one core | 15 MB |

About 19 µs of server CPU per packet and ~6.7 KB/s out per racing player (~24 MB per racing hour). Oracle Always
Free estimates (not measured there yet): a few dozen racing players sustained on the E2.1.Micro, several hundred
on an Ampere A1. Bandwidth is not the limit: 10 TB a month is ~400,000 racing player-hours.

### 5.3 Changes for the release, in order

0. **Release blocker found 2026-12-01: packet budget.** The host's input packet holds up to 32 unacknowledged
   frames x 8 bytes x 4 seats + header + checksums = **1,102 bytes**, but the relay server drops DATA payloads
   above **1,024 bytes** (server/relay/server.go). Once ~30 frames go unacknowledged (a loss burst or a half-second
   stall), every resend is too big and is dropped, so a four-player relay room can stall until the timeout
   [strong reading of the code; to be reproduced by the test]. Fix: compute each packet's frame batch from the
   active seats, the transport budget (sent by the server) and the real overhead, and drop truncated datagrams.
   *Accept:* a delayed-ack test fills the window over the relay and the race continues; no packet exceeds the budget.
   **Status 2026-12-01: implemented and PC-tested** on `claude/online-relay` 80cd191. Reproduced first (4P relay,
   40-frame delay, 150 ms each way: stall at frame 102). The relay's per-session rate limit (240 packets/s, 64 KB/s)
   was a second cause and now scales with the seats. After: that case passes, and 75 ms + 20 ms jitter + 2 % loss
   gives 3,000 frames equal with 0 refusals. Not tried on hardware.
1. **Deploy the relay** (Oracle Always Free, US East, as the user decided 2026-11-28): one install script
   (server/relay/deploy), status behind HTTPS. Then **measure on the real VM** (load test, CPU, loss) before any
   announcement. Watch Oracle's idle reclamation (CPU, network and memory all under 20 % for 7 days).
   *Accept:* a 4-player room from three homes / networks over the deployed relay, a full race, checksums equal,
   server CPU and loss logged.
2. **Shorter path for guest-to-guest inputs over the relay** (proposal, not built; measured against today's star
   at 2 / 4 / 8 seats per architecture-roadmap.md section 7; the host keeps session authority). Today a guest's input goes
   guest -> relay -> host -> relay -> other guest: four legs. That's why the delay formula adds the two longest
   legs. On the relay a guest could send once with the seat mask "everyone" (the relay already fans out to named
   seats), so other guests get it in two legs. Lockstep only needs every machine to have every seat's input; the
   host isn't required as a hub. Expected: about one frame less input delay in 3-4 player relay rooms [uncertain
   until measured]. Cost: a protocol change (NET_COMPAT bump) and the checksum exchange made per pair or kept via
   the host. *Accept:* the F4 harness (architecture-roadmap.md) at 50/150 ms shows lower automatic delay and no
   more stalls, and checksums stay equal over full races. If the gain is under one frame, drop it.
3. **Re-measure the delay at every race start, not only in the lobby** (small). The delay stays fixed during a
   race (changing it mid-race needs both sides to switch on the same frame, kept for later). *Accept:* a log line per
   race with ping, jitter and the chosen delay; the delay follows a changed connection by the next race.
4. **Name the slow seat** (small). The connection box already measures how often we wait (`wait_pct`). Show the
   seat that is late ("waiting for <name>"), so a hot phone or a GPU-bound PC is visible. *Accept:* the
   SR_TEST_GAME_LOAD_MS slow-seat test shows the right name.
5. **Bring the packet-loss / latency harness in before the release** (architecture-roadmap.md F4: a UDP
   impairment proxy, 0/50/150/300 ms, 1/5 % loss, 20 ms jitter). The redundant input packets should already ride
   out loss. *Accept:* a table of stalls per minute and the chosen delay per scenario, all checksums equal.
6. **Desync report file** (small): on a checksum mismatch, write the frame, block and both checksums plus the log
   tail into one file the bug form asks for. *Accept:* SR_NET_TEST_DESYNC produces the file on both machines.

Not changed: the lockstep model, the 8-byte inputs (bandwidth is tiny), LAN and direct codes as fallbacks.

### 5.4 Growing to eight (corrected 2026-12-01)

The 8-byte input per seat can stay, but the transport around it can't (the first version of this section said
it could; that was wrong). At 8 seats a full 32-frame window is 2,126 bytes: above the relay's 1,024-byte payload
and the 1,500-byte receive buffers. `M_VOTES` is a fixed 12-byte message that would overflow; si.c's
deterministic latch has 4 entries (`ch & 3`); the server has `maxSeats = 4`. So: batches sized per packet (5.3
item 0), separate limits for ports, logical inputs, seats and views, and tests at the seat limit. Details and
order: docs/notes/architecture-roadmap.md sections 5-7 and 11.

## 6. Release checklist (online part)

Scope decided by the user 2026-12-01: see docs/notes/architecture-roadmap.md section 11 (music packs not in this
release; relay on; four players; Linux and Switch 2 online; first compatibility check).

- Merge `claude/linux-online` and `claude/switch2-online` into `claude/online-relay` (user's OK given in the plan).
- Fix the open HUD items: air tank gauge half-full at a full level 2 tank (S23, family play 2026-12-01), the 4th
  seat's HUD in 4-player PC rooms.
- Items 5.3.0 (packet budget), 5.3.1 (deploy + measure) and 5.3.5 (harness) are required; 5.3.3, 5.3.4, 5.3.6 are small and planned;
  5.3.2 only if the harness shows the gain.
- Online pass bar (STATE.md): full race to the finish, 3 races back to back, one over the deployed relay, 4 players
  on mixed devices (OLED + S23 + PC, plus Switch 2 / Linux), checksums equal, mode and clocks stated.
- Player guide docs/MULTIPLAYER.md (on the branch) with pictures after the user's OK; website Online page "Online
  now" box once the server runs.
- Music packs stay off online until the song choice is shared (the 2026-11-20 desync); the join check names
  differing mod files later (architecture-roadmap.md Track D).

## 7. What we don't copy

- **Their code** (GPL-3.0): ideas only, our own code.
- **Accounts and sign-in:** an anonymous player id kept on the device is enough.
- **Rollback now:** it only covers their 1v1 fights; for a race, input delay matters less. Fix "the slow device
  slows everyone" first. A snapshot-cost measurement stays on the research list.
- **Long technical player docs:** ours stay short; the technical part lives in docs/notes.
- **Three regions on day one:** one server first; a second only if logs show high ping.

## 8. Sources

- [OpenSmash-Ultimate on GitHub](https://github.com/OpenSmash-Ultimate/OpenSmash-Ultimate): README,
  docs/MULTIPLAYER.md, online_server.txt, runtime/room_code.h, runtime/net_region.c, OpenSmash.Core/OnlineCount.cs,
  Mastery.cs, ssbu-recomp/tools/net/ssbu_lobby.py, deploy_lobby.sh (read 2026-11-28).
- [OpenSmash website](https://denkishi.github.io/opensmash-site/).
- Ours: runtime/src/netplay.c (conn_update, net_send_input_to, PROTO 6), lan_lobby.c (update_delay), relay.c,
  server/relay/, docs/notes/online-relay.md and online-roadmap.md on `claude/online-relay`; docs/ONLINE.md on main.
