# Online relay server (Milestone 2, design and state)

Branch `claude/online-relay`. Our own design and code; nothing taken from other projects. Not deployed anywhere.

## Why a relay

Today an internet race needs the host's public IP inside the invite code, often both players' codes, and fails
behind carrier NAT. With a relay every device sends to one server and the server forwards, so: no addresses are
shown to other players, no codes are swapped, nothing to set up on routers, and four players cost each device one
connection instead of a mesh.

## Shape

- **Server:** `server/relay/`, Go (memory-safe for an internet-facing program, one static file, cross-compiles to
  Linux x86-64 / ARM64 from Windows, standard library only). One UDP port (default 7790) for lobby + relay; one
  HTTP port on 127.0.0.1 for counts (`GET /status`). Settings by flags or environment; no secrets in the repo.
- **Client:** the game keeps its lobby (`lan_lobby.c`) and lockstep (`netplay.c`). Relay mode adds a transport:
  netplay's peers become virtual addresses (one per seat), and its send / receive calls wrap and unwrap relay
  DATA packets. Inputs, delay, checksums, recordings and NET_COMPAT rules stay exactly as they are.
- **Fallbacks:** LAN rooms and direct codes stay. If the server does not answer within 3 s, the game says so and
  offers LAN and direct play.

## Protocol RRLY v1 (UDP, little-endian)

Every packet: `'R' 'R' 1 type`. After the session starts, bytes 4-11 are the session token.

| Type | Direction | Body |
| --- | --- | --- |
| 1 HELLO | client | NET_COMPAT u64, build (40), player id (16 random bytes kept on the device), name (21), platform u8, cookie (16, zero the first time), capabilities u8 (join notices and room chat); padded to 128 bytes |
| 2 COOKIE | server | cookie (16): proves the client owns its address before any state is kept; never larger than HELLO |
| 3 WELCOME | server | token u64, keepalive seconds, counts |
| 4 KEEPALIVE / 5 COUNTS | both | counts: players online, public rooms open, players racing, races today |
| 10 CREATE | client | public/private, seats 2-4, rules flags u32, room name |
| 11 ROOM | server | room id u32, private code (10 chars, empty when public), my seat, state, members (name, ready) |
| 12 LIST / 13 ROOMS | both | page / up to 8 rooms: id, host name, players, seats, open/racing, same version or not |
| 14 JOIN | client | room id u32, or a 10-character private code |
| 15 ERROR | server | code u16 + a plain sentence for the player |
| 16 LEAVE, 17 READY, 18 START, 19 QUICK | client | leave, ready flag, host starts, find a race |
| 20 JOIN_REQUEST, 21 JOIN_NOTICE | both | request by public room ID, relay acknowledgement, notice to compatible room members with the sender's name |
| 22 CHAT_SEND, 23 CHAT_LINE, 24 CHAT_ERROR | both | room ID and a single UTF-8 line, relay-stamped sender name, or a sender-only error |
| 25 RETURN_ROOM | both | room ID u32. Host requests a party return, then the relay tells each racer to rejoin the same room. |
| 30 DATA | client | seat mask u8 + payload (up to 1,024 bytes): forwarded only to those seats of the same room |
| 31 FROM | server | sender's seat u8 + payload |

The relay accepts one join request per player every 90 seconds. A request holds no seat. The notice points racers to the party return button when everyone supports it. Older clients keep the new-room instructions.

Room chat uses bit 1 in the HELLO capability byte. The relay confirms support with bit 0 in a byte after the ROOM member list. It sends at most one message per second per player to chat-capable room members only. Clients keep a local 24-line history until they leave the room. Chat packets share the relay socket and stay outside the deterministic race input stream.

### Returning to the lobby together

With an updated relay and clients, **Return to lobby together** ends the current race session and reserves each seat for 90 seconds. The client saves the old session token and relay address in a short-lived local ticket. It sends the token with a fresh cookie handshake on relaunch. The relay checks the token, player ID and compatibility before moving the seat to the new session. Once everyone returns or their seats expire, the room opens under the original ID and private code. If the host misses the window, the room closes. HELLO bit 2 and ROOM bit 1 advertise support.

Windows, Linux and Android use their existing Online restart path. The original Switch can request a system restart when launched through the installed Online forwarder. Switch Homebrew Menu and current Switch 2 launcher users see a prompt to reopen **Sonic Riders Online** to reclaim the saved seat.

## Rules the server enforces

- **Address proof:** a stateless cookie (HMAC of address and minute, key rotates) before any session exists, so
  forged source addresses get nothing stored and replies are never larger than the request (no amplification).
- **Tokens:** a random 64-bit token per session, bound to the address; a packet whose token and address do not
  match is dropped. A known player id from a new address (phone switching networks) gets a fresh session.
- **Limits:** per address 30 packets/s before a session; per session 240 packets/s and 64 KB/s; 16 sessions per
  IP (homes behind carrier NAT share one); totals capped (sessions, rooms). Over the limit: dropped silently.
- **Validation:** exact lengths per type, names cleaned to printable characters, seat masks only inside the room,
  DATA only while in a room.
- **Cleanup:** a session silent for 20 s is removed; an empty room is removed; when the host leaves, the room
  closes and members get "The host closed the room."
- **Compatibility:** each room carries NET_COMPAT and the build; a different one is listed as "another version"
  and refused on JOIN with a plain reason.
- **Privacy:** other players see only names. The server keeps sessions in memory only, never writes player ids or
  addresses to disk or logs (logs hold counts and a daily-salted hash for abuse). Counts are the only public data.

## Direct links (2026-12-10)

Why: every Online room went through the one server in Ashburn, so two players in Europe paid EU -> US -> EU
(~170 ms) instead of ~20-40 ms. A second server in Europe is not free (Oracle Always Free runs only in the home
region); direct links are (plan: `.local/plans/2026-12-10-eu-relay-plan.md`, user chose this option).

- HELLO capability bit 8. Type 26 PEERS: the client sends an empty request about once a second while in a room;
  the server answers only members with the capability: room key u64 (random per room), own seat u8, count u8, and
  per other capable member seat u8 + IPv4 (network order) + port u16 (little-endian), the address the server sees.
- The games send PUNCH (`'R' 'R' 1 40`, key u64, from seat u8, answer u8, time u64; 22 bytes) straight to each
  other from the same socket: 10 a second for 3 s, then 2 a second; 4 a second once up. A seat is **up** while
  answers keep coming (one within 1 s); then lobby pings and race packets for it go straight there, unwrapped. A
  packet from an address counts only after a PUNCH with the room key and that seat came from it, and only game
  packets (`'S' 'R'`). Down = back to the server at once; the server session never closes.
- The lobby measures ping on whatever path is up, so the automatic input delay follows the direct link.
- Mixed builds: an old client never announces bit 8, so it is never listed and never punched; it races through the
  server as before. No NET_COMPAT change.
- **Same house (2026-12-21):** two devices behind one router share the public address, and most routers do not loop
  it back (no hairpin), so their PUNCHes never arrived and the room ran through the server (user test: 67 ms ping,
  10 frames of input delay). Now each game in a room broadcasts LANSEAT on the home network (lan_lobby.c, UDP 7779,
  type 14: tag u64 = hash of the room key, own seat u8, own online-socket port u16) once a second while a seat is
  not up. A game that hears it for a seat of its own room also PUNCHes that home address; a PUNCH with the key from
  there switches the seat's path to it (relay.c `relay_lan_hint`, Direct.lan; Direct.pub keeps the server's address
  so PEERS updates do not reset it). Old games ignore type 14 and keep the server path; no server change.
  Test hooks: `SR_TEST_NO_PUBLIC_PUNCH=1` (the public path is dead, as behind such a router), `SR_DIRECT_NOLAN=1`
  (old behaviour). PC test: no link without LANSEAT, link "up on this home network" with it, 4,200 frames equal.
- `SR_DIRECT=0` turns direct links off; `SR_DIRECT_DROP_AFTER=<s>` (test hook) makes a game ignore direct packets
  that long after its first link came up. Log lines: `[direct] seat N: ...` (never the address).

## Status endpoint

`GET /status` → `{"up":true,"version":"…","players_online":n,"public_rooms":n,"players_racing":n,
"races_today":n,"started":"…"}`. Counts only, `Access-Control-Allow-Origin: *`. HTTPS for the website and the
launcher: decided at deployment (a free DNS name + Caddy, or the existing Cloudflare Worker receiving pushed
counts). "Unavailable" is shown when no fresh answer arrives: never a fake zero.

## Hosting (Oracle Cloud Always Free, checked 2026-11-28 on docs.oracle.com)

- Two AMD VM.Standard.E2.1.Micro (1/8 OCPU, 1 GB, **50 Mbps** internet) or Ampere A1 up to **2 OCPUs / 12 GB** in
  total (1,500 OCPU-hours, 9,000 GB-hours a month); 10 TB outbound a month; 200 GB block storage.
- Always Free compute only in the **home region** picked at sign-up (US East = Ashburn).
- **Idle reclamation:** Oracle may reclaim an Always Free instance when, over 7 days, CPU (95th percentile),
  network and (A1) memory all stay under 20 %. A quiet relay can look idle: the deploy must be one script, so a
  reclaimed server comes back in minutes, and the game falls back to LAN / direct.
- After the 30-day trial, Always Free resources keep running; "your credit card will not be charged unless you
  upgrade your account". Never upgrade without the user's OK.

## Capacity (measured 2026-11-28, local load test: server and bots on one Windows PC)

`build/relay-loadtest.exe` (server/relay/cmd/loadtest) runs rooms of 4 in lockstep's star at 60 Hz with 46-byte inputs.

| Players | Packets/s in | Lost | Server CPU | Peak memory |
| --- | --- | --- | --- | --- |
| 100 (25 x 4) | 8,700 | 0 % | 2.9 s per 20 s (~15 % of one core) | 14 MB |
| 400 (100 x 4) | 34,000 | 0 % | 12.6 s per 20 s (~60 % of one core) | 15 MB |

About 19 µs of server CPU per packet in on this PC, and ~6.7 KB/s out per racing player (≈ 24 MB per racing hour).
Estimates for Oracle (not measured there): the E2.1.Micro's 50 Mbps carries ~900 racing players, but its 1/8 OCPU
baseline (bursting allowed) suggests a few dozen at once sustained; an Ampere A1 with 2 OCPUs should carry several
hundred. 10 TB a month is ~400,000 racing player-hours. Measure again on the real VM before any announcement.

## Limits and packet budget (2026-12-01)

- Input packets are sized per packet (runtime/src/net_budget.h): relay DATA payload <= 1,024 bytes (RELAY_MAX_PAYLOAD,
  relay.h = maxPayload, proto.go), other paths <= 1,200. Keep both constants equal.
- Per-session limits derive from maxSeats: (maxSeats - 1) x 130 packets/s and x 130 x (maxPayload + 64) bytes/s, so a
  full room's host is never refused. Tested with tools/netem_proxy.py through tools/test_online_room.py --netem-*.

## State

- 2026-11-28: **server implemented** (`server/relay/`: proto.go, server.go, main.go) and **unit-tested**
  (`go test`, Go 1.27.4: handshake + cookie, no amplification, private code joins typed loosely, private rooms not
  joinable by id, relay only inside the room and only to named seats, version / full / racing refusals, host
  leaving closes the room, counts and races-today reset, token bound to its address, rate limit, timeouts, a
  player moving to a new address, quick race pairing and room filling, list paging, malformed packets dropped).
  Since: numeric room codes (10 digits, the number pad consoles already use) with a wrong-code limit (5 a minute
  per player, 20 per address), `-debug` refusal log, load test (above).
- 2026-11-28: **game client implemented** (`runtime/src/relay.c`; inet.c plain socket + wrap / unwrap; netplay.c
  `net_sendto` / `net_recvfrom`; lan_lobby.c relay mode with auto-accept; menu.cpp Online tab: counts, Quick race,
  Create a room, Private room, Join with a room code, Open rooms). **Tested on PC** (two copies, local server,
  `tools/test_online_room.py --mode relay`): private code, quick race and browse each raced 5,400 frames with
  every checksum equal and no server refusals. Fixed on the way: a player let in automatically during a poll was
  stamped newer than that poll's clock, so the unsigned age wrapped and the lobby dropped them at once.
  Not yet: Switch / Android builds, hardware, NAT matrix, the website status page, deployment. Build:
  `go build -o build/riders-relay.exe ./server/relay` (Linux: `GOOS=linux GOARCH=arm64`).
