# Eight human racers online: audit, experiments and phased plan (2026-12-11)

Track C of [architecture-roadmap.md](architecture-roadmap.md) (sections 5 and 6). Goal (CLAUDE.md "Objective:
native 1-8 human racers online"): up to 8 humans in one online race, every racer visible, interactive and in
sync; no needless hard 8 so a higher cap later needs no overhaul; lockstep stays unless measurements say
otherwise. Original audit built on `claude/release-0142` fe51118 (NET_COMPAT 24).

Legend: [confirmed] verified directly; [likely] strong evidence; [uncertain] guess. Addresses are GXEE8P rev 0
run-time addresses (REL code = dtk offset + 0x818000BC, REL bss base 0x819FF380).

## Released as a beta in v0.15.0 (2026-12-18)

Online version 49 ships as **eight players online (BETA)** on PC, Linux, Android and Mac (iOS never had online); online is off on
Switch and Switch 2 (Switch 1 cannot hold eight racers at full speed, Switch 2 not tested on hardware).
Last fixes before release: room paced to its slowest player, start charge for 8 seats, 2 s boost lock (47);
effect pointer out of the checksum, the live desync (48); the "games no longer match" check compares only what the
race consists of: each racer's position, speed, lap, air, level and state (49). Native sessions use
`seats_sim_hash` for every room size (netplay.c ~2509); `tools/test_online_room.py --mode direct` (SR_NET)
compares all of memory, so vote-sound differences there are not a player-facing desync and not a release gate.
User test, 2026-12-18: fifth live 8-player round (PC host + S23 + six self-driving fill-ins, live relay): no desync,
host hand-over worked, both devices returned to the menu [confirmed]. Not tested: real players on eight separate
devices and networks.

## Status and next steps (2026-12-15)

Online standard races now admit 2–8 players on the feature branch, NET_COMPAT 35. The host picks
a limit in the existing menu (default four, current session). The invite screen uses the same limit.
Offline and split-screen counts are unchanged. The relay supports eight seats.

A direct eight-seat run at dfe490d used `--finish --frames 30000 --press-a-from 24500`.
All peers agreed on the order (1, 8, 3, 4, 5, 7, 6, 2). The last racer finished at
24,211 and Retry reached race phase E at 25,028 on every peer. Seat eight's replay
matched all 30,000 checksums.

### Native Track Select vote (user design, 2026-12-16)

Online Free Race Track Select shows all 16 courses at once, built only from the game's own
Track Select pieces of the same frame: the 8 track pictures (one resident 256x256 sheet, 3 x 3
cells) as a 4 x 2 grid, and under each picture the drop-down's two course plates named from the
resident name sheet (512x256, row k = track k; u 0-0.312 the course, 0.312-0.625 its pair).
Each player's tag (the plate tinted in their Player Entry colour, with "nP" in the menu font) sits
on the picture: top half for the course, bottom half for its pair. The game's cyan marker and a
brighter plate show this player's cursor. When the host draws one pick at random (each pick one
ticket), every machine runs the same roulette over the picks in seat order and lands on the
drawn course; the host waits for it before its generated Track Select presses. Render only
(gx_render.c vote_layout_frame, netplay.c vote_publish, XF tag 0x78); the old overlay panel is
off. Left / Right move along the grid, Up / Down through the four plate rows.

Tested on PC: 2, 4 and 8-seat rooms (`test_online_room.py --vote-spread`: seats pick
different courses) with captures of the grid, the tags and the roulette. Not tested: a hand-held
controller, other screen modes, consoles, phones. No countdown is shown yet.

### Room tests race the Running Shoes (user, 2026-12-16)

`tools/test_online_room.py --shoes --extras <release-extras folder>`: seats cycle Sonic's Shoes
(Riders), Shadow's Shoes and Sonic's Shoes with X (Soap); `--extras` copies `running-shoes/` into
every seat folder (the Soap model is a local file). Player Entry takes input from about frame 2030; in
rooms of 2-4 a guest joins with A, in rooms of 5-8 every seat is in already. Sonic's Shoes = stick left
once on the gear list, Shadow = DOWN, RIGHT, RIGHT, then stick right three times; X works on the OK card.
Checked by captures for 3, 4, 6 and 8 seats.

Found with it [confirmed, PC]: the Soap switch only works for seats 1-4 (shoes_gear.c appearance_input,
rs_soap_selected and the confirm/preview code stop at seat 4; seat 6 shows the X prompt but X does
nothing). In rooms of 5-8 the Player Entry cards are the compact 2D portraits by design
(seats.c seats_compact_entry): the 3D previews are skipped there.

### Seamless sessions: disc timing and save data (2026-12-16, PC, uncommitted WIP)

Two players who reach Online through different menus have the game's music stream at a
different point. With disc commands finishing only at frame end or when the CPU idles, the
stream and the voice clips took turns with the Player Entry preview-model reads in a different
order, so the model landed a frame apart and the ready countdown at 803E295C started a frame
apart (desync at frame 771-858) [confirmed by SR_DETTRACE/SR_DVDLOG traces]. In a seamless
session a disc command now finishes at the first point the game turns interrupts back on after
starting it, and the DVD interrupt drains queued commands (di.c, sched.c, os_irq.c). Offline play,
rooms started from boot and old recordings keep the old timing.

Each player also brought their own save data. The host's save data (0x6F0 bytes at 81AAD000) now
travels in two M_SAVE pieces after WELCOME; every machine races on it and puts its own back when
the session ends; the offline card is not written meanwhile. NET_COMPAT 36.

Tested on PC (two copies over a loopback relay): three runs past Player Entry into the race with
3,596-3,600 equal checksums, including input delay 5 with the guest pressing 35 frames later; a
guest with different save data got the host's and its own back after the session; the card file's
SHA-256 stayed the same from the first offline save to the end. Not tested: real different save
files, devices.

### Race timer after four finishes

[confirmed] In the old eight-seat recording, the clock at 81A16E40 stopped
at 4:19.85 when the fourth racer finished at step 19,534. P2 was still
racing with a lap clock at racer +FF8 stuck at 0:00.85. Delaying the
finish count of four until 19,590 in a diagnostic replay moved the freeze
to 4:20.76 and 0:01.76. Restoring race task state 7 and submode 703 in
a separate replay resumed both clocks with seven finishers.

The race task (81838714) reads the finished count at 81839E54. At
81839E58 the original comparison uses the number of cameras. Equality
advances state 7 to 8. The following update calls 81810030 to process
the racer clocks, and sets submode 704. Online version 35 uses the
number of players in that comparison in rooms with five to eight humans.
The separate comparison at 81834D5C and the actual view count stay
unchanged. Recording bit 0x80000 selects the new timing behavior.

[confirmed] PC direct eight-seat test, 30,000 frames. The fourth racer
finished at 23,280. P7's timer showed 5:42.56 and later 5:59.23 before
finishing last at 25,871. The standings agreed with all eight finishes
and every peer entered Retry at 26,108. The standings appeared over P7
at 25,500 before the last crossing. That presentation issue remains.

Auto Spin used four controller slots. With Auto Spin enabled, forward input
remained constant on seats 5–8 through the refill paths. Size the per-seat state
by LAN_MAX_PLAYERS. Keep the four stick directions and physical ports unchanged.
Rooms 2–7 passed 5,400 matching frames each. Eight seats matched 13,600 frames,
but seat six hit a wall before the first refill path. A second run with the finish
route showed all eight seats enter a spin section and record rotating stick axes.
Still verify the local animation on hardware.

The panorama temporarily sets the human count to one. In an eight-seat Metal City race
the first camera's zone word at 81A16EC8 went from 44434200 to 41414141 at step 3128.
Racers 5–8 were writing beyond a four-byte table into that word. Guard the three camera
tables at 818129EC using the room size as well as the current view count. The eight
racer zones still update. PC direct 2–8 passed individually for 5,400 frames each.
At the same intro step (3526) all eight racers now stand on the course. Invite tests
also admitted exactly the configured number and rejected the next guest at limits 2–8.
Version 33 introduced this change. REC_INTRO_ZONES preserves the prior behavior on older recordings.

Version 34 changes the finish check at 818109D8 to count online seats instead of camera views.
REC_FINISH_RANKS selects this behavior on playback. All eight places matched crossing order,
Retry reached the next countdown and replay matched for 26,000 frames. In a private relay
race both Android and Switch OLED matched the PC host for 7,260 frames. Both showed the
track in the opening sweep. A second run driving seat 8 on OLED matched for 6,840 frames.
No bottom glow or large mid-race rectangle was seen in these samples. Continue checking
the personal HUD and the camera when the host disconnects.

Player Entry in two- to four-seat rooms still uses native 3D previews. The online
camera and screen can have different widths. The vertex shader scales the projection
offset as well as the model, so pe_models_frame must divide its target by the same
room-to-screen ratio. Replay the same confirmed picks at 1067, 1422 and 1910 by 800.
At step 2670 the right preview previously left its card on both wide screens. Both
now align and the 4:3 capture is byte-identical. Compact cards use a separate path.

The results rows end at x+586. The draw at 8192CF80 adds a black 640 by 2 strip beyond
each row even in a solo race. Skip that draw only for the standings caller at 81929CC8.
The online view also suppressed the character portraits because they share a texture sheet
with the split-screen racer labels. Keep that sheet inside the shared standings pass.
Check the row ends and portraits with Fit to screen solo and an eight-seat replay from
seat 8 around step 20550. The game's Restart menu still covers some rows while open.

Host input frame and local playback frame can be hundreds of ticks apart. Read the
host's advertised clock before proposing pad input. Retire old proposals even if a
confirmation is ahead of the guest. In a private eight-seat test with six PCs, OLED
and Android, all eight recordings matched for 8,400 frames. Both devices delivered
forward input on every frame from 4600 to 8400. Check the pads as well as the hashes.

The host draws one random submitted vote per round. In a three-seat test two picked
Metal City, one picked Night Chase, and all three loaded Night Chase and matched for
4,000 frames. Check every vote count from two to eight, including duplicate courses,
empty and departed seats. The temporary voting panel now lists all eight seats.
The planned native interface is in [the online roadmap](online-roadmap.md).

After the handshake the host now budgets a single 60 Hz tick for guests in menus,
loading and two-seat rooms too. Missing menu samples are neutral. During racing, hold
the previous pad for at most six frames. The host confirms each sample once, and a
recovering guest sends proposals up to the host's current horizon. A departed seat
uses confirmed A taps in Player Entry so the remaining humans can start the race.
Three PCs with the last guest killed at frame 1650 saw its departure at 1931 and
reached race phase E at 3131. With guest packets blocked for 650 ms in the menu,
the three-player host advanced 39 frames instead of six. This still depends on
the host running its own simulation and on the initial handshake.

A slow guest could receive more than 256 frames ahead of playback and overwrite unread
inputs. Limit the receive window relative to playback as well as receipt, and let a guest
with a confirmed backlog catch up at up to 80 retraces/sec without skipping simulation.
These network tests used protocol 8 and NET_COMPAT 32. A private eight-seat relay test matched the
host on Android and OLED for 7,256 frames. Direct rooms 2–7 passed. All eight PCs and
a replay matched for 26,000 frames through Retry, but the finish-order assertion failed
for the last two places. The finish check above resolved this in version 34.

PC direct tests passed at every size with 5,400 matching records per peer. LAN passed at five and eight.
Private relay passed at eight locally and on the deployed server. All eight PCs matched at character,
gear and ready checkpoints at 1080p. Each seat retained its choices across grid shuffle. Seats 5–8
show their own full racer and personal HUD on Metal City. A private race with seven PCs and an
Android phone matched for 5,400 frames. Check finish/retry, the interactive host selector and
the placement of the local trick text before release.

Trick grades already had a seat tag. Names (8192FCB0), rotation angles (8181C6A8) and the gauge
effect (81817BD0) have separate draw paths. Tag each with the racer pointer it computed, then
clear the tag. To reproduce, leave 8P at the start while peers jump in Metal City. Capture steps
4850–5050 with SR_HUDTASK=1. The stationary player should see no trick text, and active racers
should see only their own. Those three callbacks should no longer log untagged full-screen draws.

The personal HUD also runs gameplay logic. At 81833208 it checks for a level change and can
grant air. Replacing port 1 with the local extra seat caused a level mismatch on frame 12140 of
the Metal City finish route. Register all three HUD task families per port in the same order
everywhere and filter only their pictures. Direct 8P passed 26,000 records, all eight places and
Retry (next countdown at step 25600). Run tools/test_online_room.py --players 8 --finish
--frames 26000 --press-a-from 23000 --timeout 1800.

Protocol 8 sends confirmed inputs back to the submitting guest too. During a race with at least
three players the host can continue past a missing input. It reuses the last pad for at most six
frames, then uses neutral. A guest that falls beyond the resend window leaves the race. Recordings
contain confirmed inputs. This still depends on the host running the game on time. Selection
and loading can still block. A 700 ms interruption to the eighth guest’s uploads on localhost
dropped 44 packets. The host advanced during the gap and all eight recordings matched 6,100 steps.

Implementation updates to the audit below

- E6a. Standard race uses work+0x48 mode 0. Keep +0x49 and +0x4A capped at four. The +0x4B
  join table is for mode 7. Extend the allocation referenced by work+0x34 to 0x130 bytes.
  The second bank starts at +0x100, preview pointers at +0x110 and star values at +0x120.
  Route pad and racer by port through the selection loop (0x8193E554–0x8193EE9C).
- The callback at 0x818F9444 draws the second set of native panels. GX_XR_ENTRY_CARD keeps
  proportions uniform. Compact cards use portraits. The extra black, purple, silver and orange
  tints retain source alpha. Label grids match the original cursor and panel sizes.
- C4a. Keep four camera views. Resolve the local port after shuffle for full models and HUD.

Earlier research and plans below describe the baseline unless superseded here.

## 1. Short answer

- **Inputs are not the wall.** The game already owns **8 controller structs** (`801AF9F0`, bss object 0x180 =
  8 x 0x30) and Player Entry binds racer *i* to struct *i* for all 8 racers. A racer is driven by its struct
  once its CPU flag (+0xBC) is 0: E1 drove racer 5 from struct 4 on PC (stick left / right steer it).
- **Cameras are the wall.** The game has 4 player views (+1): camera blocks `81A05D74` (0x118 = 5 x 0x38) and
  view matrices `81A0583C` (5 x 0x30). Today's 3-4 player online rooms run the game's own 4-way split on every
  device and each device shows only its own view. Racers 5-8 have no view at all. Eight players therefore
  need a per-device camera that is **not** part of the shared deterministic state, or a proof that a camera
  can differ per device without changing the race. E3 (section 5): moving a camera changed no racer over 1,600 steps.
- Everything else (seats, packets, lobby, relay, HUD, results, character choice) is our own code and scales by
  design work, not by a constant.

## 2. Layer (a): the original game [confirmed unless marked]

| Item | Where | Limit | Notes |
|---|---|---|---|
| Racers | `81A0D740` + i x 0x1080 (`GAME_PLAYERS`) | 8 | always 8 slots; racer count `8021B8C0` = 8 (1-2 humans) or 4 (3-4 humans) from Player Entry `8193F6DC`; online with CPU racers forces 8 (patches.txt) |
| Controller structs | `801AF9F0` + i x 0x30 | **8** (bss size 0x180) | +0x0/+0x4 counters, +0x8 held buttons, +0xC newly pressed, +0x10 released [likely], +0x14 idle counter [likely], +0x18 stick X (s8), +0x19 stick Y (s8) (PC samples, run A) |
| Racer -> controller | racer +0x0 | struct i for racer i | Player Entry loop `8193D5F8`-`8193D65C`: for all 8 racers +0xBC = 1, +0xBB = 0, +0x0 = `801AF9F0` + i x 0x30; then each human's racer is re-bound and +0xBC cleared |
| CPU flag | racer +0xBC | per racer | 1 = CPU drives; set to 1 again at a racer's own finish (online finish logic uses it) |
| Human count | `8021B8C8` (`GAME_HUMAN_COUNT`) | 1-4 | the race initializer loads it at `8183BBFC` and chooses solo vs multiplayer tasks at `8183C644` |
| Game menus reading pads | loops `cmplwi rX, 4` at `819141EC`, `819236B8`, `81939290`, `81939708`, `81939ABC`, `8193B7E4` | 4 ports | menus scan only the 4 physical ports: humans 5-8 cannot use Player Entry / pause menus natively |
| Controller update | `fn_80006778` (per frame; PAD read `fn_80019170`) | 4 | loop over ports 0-3 ends at `80006CAC`; structs 4-7 are never written by the game (E1) |
| Cameras / views | cameras `81A05D74` + vp x 0x38 (bss 0x118), view matrices `81A0583C` + vp x 0x30 (bss 0x104) | 4 player views + 1 | built at `818B5900` / race scene `81802434`; ~300 REL functions read the view matrices, including object code (e.g. `81888D3C` collisions, `81880088` capsules) [likely: some simulation reads camera data] |
| Split screen | `8180ED78` multiplayer scene, `8180F738` solo scene | 1, 2 or 4 views | local split screen allows 4 humans max |
| HUD | personal `8183172C`, lap/rank `81826000`, gauge `818293C0`, scheduler `800E2724` | one instance per human (<= 4) | our solo-HUD patch registers one per seat for 3-4 humans |
| Finish / results | finish controller `818201C8`, results parent `81931174`, lap table `8192DE54` | per racer | results list all 8 racers already (CPU or human) [likely] |

## 3. Layer (b): recompiler / runtime [confirmed]

| Item | Where | Limit | Needs to scale? |
|---|---|---|---|
| SI channels | `si.c` `g_det_latch[4]`, `g_out[4]`, `g_inl_latched[4]`, `ch & 3` | 4 | **No**: physical ports stay 4 (hardware). Racers 5-8 get a logical input layer above SI (section 6) |
| Host pads | `input_sdl.c` `PORTS 4` (+ rumble, trigger arrays); `input_script.c` `g_script_stick[PORTS]` | 4 local controllers | No for online (one player per device); scripts need logical racers 5-8 for tests (`SR_INPUT` prefix `5.`-`8.`) |
| Netplay latch | `netplay.c` `netplay_latch(GcPad* pads)` writes `MAXP` pads into `g_det_latch[4]` | 4 | **Yes**: today it writes pad *p* = seat *p*; with 8 seats it must write seats 0-3 to SI and 4-7 to the logical layer |
| Recordings | `SR_RECORD` record `8 + MAXP x 8` bytes per frame (`netplay.c` 193, 1637) | 4 | **Yes**: a format version with a seat count |
| Game-mode helper | `game_addrs.h` `GAME_MODE()` maps racer count 2 -> race, 3 -> multiplayer | - | **Yes**: read the human count / scene choice, not the racer count (roadmap 5.1) |
| Human-racer tests | `boost_hold.c human()`, `game_levels.c` (pad in `801AF9F0` + 4 x 0x30 and +0xBC == 0) | 4 | **Yes**: the range check must become 8 structs (racers 5-8 would be skipped by Hold-to-boost, levels, FOV) |

## 4. Layer (c): our online code [confirmed]

| Item | Where | Hardcoded |
|---|---|---|
| Max players | `lan_lobby.h` `LAN_MAX_PLAYERS = 4`, `LAN_ROOM_LIMIT = 4`; `netplay.c` `#define MAXP LAN_MAX_PLAYERS` | 4 |
| Lobby state | `LanLobby.names[LAN_MAX_PLAYERS]`, `lan_lobby.c` `peers[LAN_MAX_PLAYERS]`, handoff `count > LAN_MAX_PLAYERS` | 4 |
| Relay client | `relay.h` `RELAY_SEATS = 4` (names, used, ready, direct links) | 4 |
| Relay server | `server/relay/proto.go` `maxSeats = 4`, `maxPayload = 1024`; DATA seat mask is one byte (`server.go data()`) | 4; the u8 mask caps at **8** |
| Input packet | `net_budget.h` `NET_INPUT_HEADER_V7 = 8 + 4 x 4` (four acknowledgement words on the wire); per-player sections; batch from the transport budget | 4 acks in the wire format |
| Votes | `M_VOTES` `uint8_t m[12]`, `m[8 + p]`; `netplay_vote(... int votes[4] ...)`; `menu.cpp` vote panel `votes[4]`, `p < 4` | 4 (overflows above 4) |
| HUD seats | `netplay.c` `hud_tasks[HUD_GROUPS][4]`, `register_hud_group` `i < 4`, `online_hud_begin` `i < 4`, `online_result_begin` `index >= 4` | 4 |
| HUD / seat tagging | `racer_tag`, `online_trail_quad`: pad inside `801AF9F0` + 4 x 0x30, else "no seat" (8) | 4 |
| Own view | `netplay_view_player` (view index `< 4`), `gx_render.c` own-view crop (`p < 2` halves, `p < 4` quarters, `g_quad_seen`) | 2 / 4 views |
| Solo-count rule | `netplay_solo_count(n)`: `n == 3 || n == 4` | 3-4 |
| Lobby UI | `menu.cpp` room list `RELAY_SEATS`, `players < LAN_MAX_PLAYERS`, vote panel | 4 |
| Leaver handling | `g_gone[MAXP]`, CPU takeover via +0xBC | scales with MAXP |
| Receive buffer | `netplay.c` `uint8_t m[1500]` | fine for 8 with budgeted batches |

Packet size at 8 players (PROTO 7, budget-aware since 2026-12-01): header 8 + 8 x 4 acks = 40 bytes, 7 sections x
6 bytes, 64 bytes of checksums; at the relay's 1,024 bytes a section carries (1024 - 40 - 64 - 42) / 56 = 15 frames,
under the safe UDP 1,200 bytes 19 frames. Enough while the round trip stays under ~15 frames of backlog; a slow guest
makes the host's packets carry fewer frames each, not oversized ones [likely, arithmetic].

## 5. Experiments

Setup: a copy of the v0.14.2 work build (`claude/release-0142`, PC, MinGW) in a scratch folder; scripted routes
with `SR_ONLINE_SAVE=1 SR_ONLINE_RULES=1 SR_ONLINE_CPUS=1` (opens at Track Select, deterministic clock),
`tools/net_route_2p.py online-both`, `SR_PADS=2`, `SR_NOGAMEPADS=1 SR_MINIMIZED=1`, `SR_RAMSAMPLE` /
`SR_RAMHASH` / `SR_POKEAT`. Metal City, 2 humans + 6 CPU racers.

### E1: can racers 5-8 be driven by inputs instead of the CPU? **Yes** [confirmed, PC, 2026-12-11]

- Static: the controller object at `801AF9F0` is 0x180 bytes (dtk bss listing) = 8 structs. Player Entry's loop at
  `8193D5F8` sets racer i +0x0 = `801AF9F0` + i x 0x30 for i = 0..7 and +0xBC = 1; humans are re-bound and
  get +0xBC = 0 afterwards. RAM samples agree: racers 7 and 8 point at `801AFB10` / `801AFB40`.
- Run A2 (2 humans, 6 CPU, `SR_RAMSAMPLE` on the structs): structs 2-7 never change during the race. **The CPU
  does not write its racer's controller struct**; the AI drives the racer directly. Structs 4-7 are free for us.
- Run B = A2 + `SR_POKEAT` at step 4400: racer 5 +0xBC = 0 and struct 4 stick = (-100, +100). The game never set
  +0xBC back and never rewrote the struct. Racer 5 left the CPU's line at once (A2 vs B, x / z / speed):
  step 4500 A2 (-49.2, 192.4) 158 km/h vs B (-39.3, 169.8) 116 km/h; step 5800 A2 147 km/h vs B 85 km/h. Racers
  1-2 (humans) stayed identical to the end (step 6400); racer 6 (CPU) changed from step ~5200 on, through contact
  with racer 5 [likely].
- Control runs (same route, poke at 4400): B2 = +0xBC cleared, stick neutral; B3 = stick (+100, +100). Racer 5 at
  step 4500: CPU (A2) x -49.2 z 192.4; neutral x -49.2 z 192.4 (still on the CPU's line, diverging from ~4800);
  stick left x -39.3 z 169.8; stick right x -59.1 z 169.8, a mirror image about the same line at equal speed
  (116 km/h). **The stick written into struct 4 steers racer 5** [confirmed].
- E1b (static) [likely]: the game's per-frame controller update is `fn_80006778` (main.dol, 0x558 bytes): it
  calls the PAD read `fn_80019170`, then loops ports 0-3 (`cmplwi r31, 4` at `80006CAC`, struct pointer r29) and
  writes +0x8 held, +0xC newly pressed and the rest. Nothing writes structs 4-7. Seats 5-8 therefore need our
  own fill of structs 4-7 right after `fn_80006778`, computing the same fields (or a second pass of its loop body
  with r29 pointing at struct 4-7 and our pads as input).
- Not covered yet: buttons on structs 4-7 (jump, boost and tricks need +0xC newly pressed, which the game
  derives in `fn_80006778`), menus and pause for seats 5-8 (the game's menus scan 4 ports), racers 5-8 in
  1-2 player races vs 3-4 player races (the racer count is 4 there: see E6).


### E3: can the camera differ per device without changing the race? **The race: yes so far; memory: no** [PC, 2026-12-11]

- Test hook `SR_CAMFOLLOW=<racer>[,<from step>]` (cam_presets.c `cam_follow_view`, test only): right after the
  game builds viewport 0's view (patches.txt `81802904` / `818B5A40`, before culling and drawing) the view is
  shifted so it is centred on another racer. The step must be the runtime's (`ppc_detclock_steps`): `8021BB64`
  is the scene's own counter and restarts with each scene (a first run never switched on because of that).
- D0 vs D1: the same 2-player script (`net_route_2p.py online-both`, 2 humans + 6 CPU, Metal City); D1 moves
  player 1's view onto racer 5 (a CPU racer far ahead) from step 4400. All 28 RAM blocks hashed every step to
  6,100, full dumps at 4390 / 4600 / 5200 / 6000.
- Result: **all 8 racer records (0x1080 bytes each) byte-identical at 4600, 5200 and 6000**, 1,600 steps after
  the camera moved. What differed (step 6000): the view matrices `81A05848`-`81A05ABC` (the camera itself),
  `819E6B40`-`819E6B90` (a copy of the view [likely]), ~512 KB of heap `8035xxxx`-`803Dxxxx` (draw buffers
  [likely]), SDK / GX memory in main.dol (`80125E00`, `801AFD50`-`801D7xxx`), and 5 unknown REL bss words
  (`81A17284`, `81A1732C`, `81A86F3C`, `81A86F5C`, `81A86F64`) [uncertain]. The first differing step was 4398 in
  blocks `801`-`803`, `810`, `81A` (the camera frame itself).
- E3a (look-around as the perturbation, 1 human): the look never engaged in the online-rules route, so it proved
  nothing; camera block layout from that run: `81A05D74` + vp x 0x38 = +0x4 FOV, +0x8 aspect, +0xC near, +0x10
  far, +0x14 eye, +0x20 target, +0x2C up; no racer pointer (a director writes eye / target each frame).
- Meaning: moving one device's camera did not change any racer over 1,600 steps, so a per-device camera (design
  6.3 A, one full screen for everyone) is the likely path. It is not yet proof for a whole race, other tracks,
  items and objects, or the 5 unknown words. And the full-memory checksum **does** change, so the camera and
  draw data must be moved out of the shared checksum by design (a defined simulation set, or presentation state
  kept in device-local memory), never by hiding ranges.
- **Full races (2026-12-11, PC, headless at 60 steps/s):** three pairs of whole 3-lap races to the results
  (30,500 steps), each pair = the same script with and without `SR_CAMFOLLOW` from step 4400, following racer 5,
  racer 8 and racer 2 (the second human). All three were on Metal City (the Track Select presses did not move the
  cursor: stage word `81A16CA8` = 1 in all runs), with different routes and finish times. Dumps at 12000 / 18000
  / 24000 / 30000.
  - **Finish steps, race phase and every racer's position (+0x1E4) and speed (+0xAAC) identical** in all three
    pairs (finishes 23,847 / 25,897; 22,911 / 23,791; 22,968 / ...).
  - But the camera **does** change a fixed set of racer fields (union over the three pairs, at most ~35 words of
    a racer at once): +0x37C-+0x390 (floats, e.g. -0.75 / -1 vs 0), +0x8B4 (float 13.5 vs 9.5), +0x8D4 (flags),
    +0xDC4-+0xE70 (a block of floats), +0xFD8 (float 1.5 vs 0), the byte at +0x1036 (0xFF vs 0) and +0x105C. They
    come and go (a racer differs at one dump and matches at the next) [confirmed]. Likely what the game computes
    only for racers near or in view: animation blending, effects, sound [uncertain until each is named].
  - Outside the racers: view matrices, `819E6B40`-`819E6B90`, `819FAA58`, some words at `81A0D2xx`-`81A0D3xx`
    and in racer-adjacent bss, ~140,000 words of heap (draw buffers [likely]) and ~4,000 words of main.dol
    bss / SDK memory.
- **Who reads those fields (load tracer, 2026-12-11):** a `--trace-loads` build, `SR_TRACE_LOADS=81A0D740,8400,1080`,
  same route with `SR_CAMFOLLOW=5,4400`, to step 12,000. Every load that touches a differing byte, by owner:
  - +0xDC4-+0xE73, +0xFD8, +0x1036 = **per-racer lighting**: `fn_1_A20C` (`8180A2C8`, racer, viewport) blends the
    0x58-byte light block at +0xDC4 toward the zone light (+0x1036 = target zone, -1 when settled; +0xFD8 = blend
    time) and loads it into GX lights. Called by the multiplayer renderer `8180ED78`, the Player Entry preview
    (`fn_1_95748`) and the respawn (`fn_1_171A8`, which resets it); copies in `fn_1_9F3DC`, `fn_1_A6680`,
    `fn_1_71C50`, `fn_1_16B9C` (setup / reset). It writes only these fields and GX state.
  - +0x37C-+0x393, +0x105E = **model animation**: `fn_1_DAE0C` and its caller `fn_1_D8400` (all reads, including
    the SDK vector helpers), reached only from `fn_1_B6334`, which the renderers call (`8180F148` multiplayer,
    `8180FA1C` solo, `8183CB68`). The respawn also resets them.
  - +0x8B4, +0x8D4 = effects drawn by `fn_1_94104` / `fn_1_94250` / `fn_1_95190`, called from the renderers
    (`8180F500`, `8180F658`, `8180FD90`, `8180FEE8`) and a draw callback (`fn_1_F2C24`).
  - Racer movement, collisions, items and AI read none of them in this run [likely: one route, Metal City,
    12,000 steps; loads only].
- Pictures (SR_CAMFOLLOW, steps 4300-5700): the moved view shows flat, low-detail city ground and blocky buildings
  where the track should be. The game picks which track pieces / detail level to draw from **the view's own racer**
  (player 1), not from where the camera is, so near racer 5 only the far-away backdrop is drawn [likely, not
  traced]. A real per-device camera must also move that per-view track selection (and the HUD markers) to the
  followed racer; the test hook does not.
- Conclusion: the camera-dependent racer fields are **presentation state kept inside the racer record** (lighting,
  animation pose, effects), written while a racer is drawn. A per-device camera (6.3 A) is safe for the race if
  these fields are left out of the online checksum (or saved and restored around the private draw). Before
  building: the same trace on another track and through an item / attack hit, and a short list of these offsets
  in the checksum code.

### E6a: Player Entry for 8 seats (static study + one 2-player capture, 2026-12-11)

- Screen (2P online-rules route, step 2300): one 640x480 picture, character grid (2 x 8 tiles) on top and **4
  panels in a 2 x 2 grid**; joined panels show the pick, gear and "1P OK!" / "2P"; the others show "COM" and
  "Press A". The 4-panel layout is used even with 2 players [confirmed, capture].
- Main function `fn_1_13D2F0` (`8193D3AC`, 0x239C bytes); helpers `fn_1_13F7F8`, `fn_1_13F960`, `fn_1_14008C`,
  `fn_1_1406B4`, `fn_1_1409E0`, `fn_1_140F64` (panel preview draw, X from a position table at `81941218`),
  `fn_1_1414A4`, cursor `fn_1_141720` (notes/roster.md). Work block = task +0x10 (heap; at `803E2958` in the
  roster study's route).
- Work block layout [likely, from the code]: +0x20 one "taken" byte per character id; +0x34 pointer;
  **four per-entry arrays of 4 bytes: +0x38, +0x3C (cursor highlight), +0x40, +0x44**; +0x48 joined count,
  +0x49, +0x4A layout (1, 2 or 4, set at `8193D5C4`-`8193D5E4`), **+0x4B..+0x4E the port of each entry**. All
  per-player data is 4 wide and packed, so 8 entries cannot fit without moving fields.
- 33 loops in the main function stop at 4 (`8193D804`, `8193D934`, ... `8193F420`); ~285 instructions in Player
  Entry touch work +0x38..+0x4E (rough count). Joining: a port joins when its controller struct +0xC bit 0 is
  newly pressed and it is not yet in +0x4B.. (`8193D7D4`-`8193D808`, ports 0-3 only).
- **Port number is the key everywhere**: the racer is `81A0D740` + port x 0x1080 and the controller struct
  `801AF9F0` + port x 0x30 (`8193D67C`-`8193D694`, `8193DC04`-`8193DC0C`). Ports 4-7 would therefore select
  racers 5-8 and structs 4-7 with no further change.
- Picks go straight into the racer records while choosing (+0xBA character, +0xBB gear, notes/roster.md). The
  end stage (`8193F4F0`-`8193F6DC`) already loops all 8 racers: CPU racers (+0xBC = 1) get a character nobody
  took; the human count `8021B8C8` is written at `8193F5BC` (must stay the number of **views**, at most 4); a
  shuffle swaps whole racer setups (pad pointer, +0xBC, +0xBB, +0xBA: the starting grid [likely]); the racer count
  is stored at `8193F6DC` (our online patch).
- Files read on that screen: `TSGME`, `TSTS`, `MEXPE` (menu archives; the "1P"-"4P", "OK!", "COM", "Press A"
  art is in one of them [uncertain]: find it with `SR_DUMPTEX`), and the highlighted character's `PS00`.

**Options for the game's own Player Entry with 8 seats** (both keep the game's screen, code and art style):

- **Logic (both pictures need it): widen Player Entry to 8 entries.** Move the per-entry arrays (+0x38..+0x47,
  +0x4B..) to 8-wide copies in a bigger work block, and make the 33 loops and the join loop cover the room's
  seats. Online, seat i joins as port i automatically (no "Press A to join"). Seats 5-8 are human because their
  +0xBC is cleared at the end stage; the human count stays the number of views. (Rejected alternative: a second
  Player Entry instance for seats 5-8: two end stages, shared taken bytes, double timing.)
- **Picture A, eight panels (CHOSEN by the user, 2026-12-11):** the same screen re-laid out as 2 rows x 4 smaller panels under the
  character grid (positions from the panel position table, scale on the panel draws), "5P"-"8P" labels and seat
  colours as new textures in the game's style. Every device shows the same screen, as in the game today; your own
  panel is the one your controller moves (optionally highlighted). One picture, no per-device cropping.
- **Picture B, own panel big:** every device draws all 8 entries but shows only its own panel, enlarged to fill the
  area under the grid (like the race picture), plus small markers for the others' ready state. Bigger art for
  you, but the panels' 2D art is quarter-screen size, so it is enlarged about x2 (soft unless HD textures).
- Research still open before building: the exact meaning of +0x38 / +0x40 / +0x44, the work block size and where
  it is allocated, the panel position table (base `r28` / offsets `r29 + r27` at `819411E8`-`81941210`), which
  archive holds the labels, and whether the grid shuffle touches anything seat-specific.

### Right-stick look online (2026-12-11, implemented, tested on PC only)

- `cam_presets.c`: each viewport v (< human count, < 4) turns by its own player's right stick, read with
  `si_camera_pad` (si.c: the latched pad under the deterministic clock, so online and in recordings every
  machine sees the same stick). The look is part of the simulation: every machine computes every player's view
  the same way, so the full-RAM checksum stays equal. Bit-identical math: only + - * / and `sqrtf`, no libm
  angles, fused multiply-add switched off in that file by pragma. The racer is the one whose record holds port
  v's controller struct. Online, `SR_CAMERA=off` is ignored (it would differ between machines).
- New feel (user request): flat orbit around the racer, no tilt (the old "up lifts the view" is gone); a target
  more than 90 degrees away is reached through the stick's side, so circling the stick circles the camera.
- Test [confirmed, PC]: two games over localhost (`online-p1` / `online-p2local` + right-stick scripts: player 1
  circles, player 2 holds down then left), 6,300 frames, "6000 checksums compared, all equal" on both; both logs
  show the same look directions per step. Not tested: PC against Switch / Android (cross-platform float
  equality is designed for, not proven), the user's hands-on feel.
- Scenery: turned views can show flat, low-detail city ground. Hunt (2026-12-11): the camera blocks, the view
  build, the projection copies (`801D2D40` = the current projection, copied from `81A05C00` + v x 0x40 by
  `fn_80052BBC`) and the per-racer course counters do not pick stage pieces (racer +0xF74 is a speed-driven
  animation counter read by `fn_1_DBB84`, +0xFF8/+0xFF9 lap and checkpoint for the HUD). The look-behind frames
  show the track behind in full detail, which a forward-only draw list would have dropped. So the flat ground is
  most likely the stage's own far backdrop (the city below the raised course, never seen up close by the game's
  camera), seen when the view points off the course [likely]. Same for the `SR_CAMFOLLOW` pictures, whose
  camera kept player 1's direction and often pointed off the course. No fix needed unless hands-on play shows
  missing track pieces.

### C2: logical controllers 5-8 (2026-12-11, implemented, tested on PC)

- `runtime/src/seats.c` + `hle.txt` (`80006778` pad_update, `80019170` pad_read = PADRead, `80019470` pad_motor
  = PADControlMotor): after the game's controller update, the same game function runs a second pass with structs
  4-7 in the place of 0-3 and PADRead answering from the extra seats' pads; structs 0-3, the PAD buffers and the
  menus' "any port" words (`8021BB40`-`8021BB5F`) are put back, rumble of that pass is dropped. So structs 4-7
  get the game's own format (held, pressed, released, repeat, sticks) and the menus still see ports 1-4.
- Pads of seats 5-8 are latched with the others (`si_det_latch`); for now they come only from the input script
  (`SR_INPUT` ports `5.`-`8.`; script limits raised to 8 ports / 8192 steps). Test switch `SR_SEATS=<5-8>`:
  seats on, and during races the racers of those seats get +0xBC = 0. Off (default) nothing changes.
- Tests [confirmed, PC, 2P online-rules route with CPU racers, 6,100 steps]: without `SR_SEATS` all of guest RAM
  at step 6000 is byte-identical to the build before this change; with `SR_SEATS=8` struct 5-8 words show held
  and one-step "pressed" pulses, racers 5-8 all drive (different lines from different sticks) and two runs are
  byte-identical at 4700 / 5300 / 6000. A seat racer needs forward stick at the start like any human.
- Not done: seats from the session / protocol (C3), recordings with more than 4 pads, pause and menus for seats
  5-8, races with 3-4 views (racer count 4 there), Switch / Android builds of this change.

### C3a: lockstep core for up to 8 seats (2026-12-11, implemented, tested on PC over localhost)

- `netplay.c`: `MAXP` 8 (was the lobby's 4), `SI_PORTS` 4. Rooms of up to 4 keep the PROTO 7 packet byte for
  byte (4 acknowledgement slots); rooms of 5-8 use 8 slots (`ACK_SLOTS`, `INPUT_HEADER`), no other wire change,
  `NET_COMPAT` unchanged. `SR_NET_PLAYERS` accepts 2-8 (direct test host). `si.c` latches 8 pads; 5-8 go to
  seats.c (`netplay_extra_seats`). A room of 5-8 always races with 8 racers (`netplay_online_cpus`): seats 1-4
  through the game's Player Entry as today, seats 5-8 take the racers the game filled as CPU, made human when
  the race begins (`seats_frame`, once, at race phase 0xE), the rest stay CPU. Menus hear ports 1-4 only.
- Interim, until the 8-panel Player Entry and the per-seat picture exist: seats 5-8 cannot pick a character or
  gear, and their device shows player 1's view without a HUD.
- Tests [confirmed, PC, localhost, delay 4, Metal City]: 5 games to frame 8,800 and **8 games to frame 8,800**
  (race from 5,213, racers 5-8 "driven by seat 5-8"), every machine "checksums compared, all equal" (host
  58,791 comparisons); 2 games (regression) 6,000 equal. Host waited 0.7-0.8 ms per frame for inputs with 8.
- Not done: lobbies / relay / launcher for rooms above 4 (`LAN_MAX_PLAYERS`, `RELAY_SEATS`, server), recordings
  of 5-8 seat sessions replayed, leaving and finishing for seats 5-8 (code paths are generic, untested), real
  networks, Switch / Android.

### C4a: a device's own camera for seats 5-8 (2026-12-11, partly working, PC)

- **Camera target found:** camera work `81A06028` + viewport x 0x25C, byte +0x249 = index of the racer that
  viewport's chase camera follows (`81802434` reads it; the game sets it at race setup `81839318` and changes it
  itself at `818021A0` / `81838FA8`). Writing it makes the game's own camera follow any racer, with the full
  track drawn (2 views and 1 view, pictures) [confirmed]. `SR_CAMTARGET=<racer>` (test), `seats_camera_frame`.
- **Followed racer drawn as a marker, the planned fix (patches.txt, after v0.14.2):** the multiplayer scene
  `8180ED78` loops viewports in r22 and racers in r23 and treats "r22 == r23" as the viewport's own racer (full
  model, no distance cut) at `8180EFB0` and `8180F490` (`cmplw r22, r23`). Plan: an `after` hook on both that sets
  `c->cr[2]` (cr0.eq) to "racer r23 is the racer viewport r22's camera follows" (camera work +0x249), so the
  followed racer is drawn like one's own; the viewport index itself stays as it is.
- **Race unchanged:** a whole Metal City race with viewport 1 following racer 5: finish steps, positions and
  speeds identical; only the known presentation fields of the racers differ, plus the per-view "drawn" bytes
  +0x1000..+0x1003 [confirmed, PC, one track].
- **Simulation checksum for rooms of 5-8** (`seats_sim_hash`, netplay_frame_start): the 8 racer records without
  those fields + race phase + counts, instead of the 1 MB block rotation. 5 games over localhost with seat 5's
  device following its own racer: 8,400 checksums equal [confirmed]. Weaker than the full-memory check by
  design (a difference outside the racers shows only once it reaches a racer); rooms of up to 4 keep the full one.
- **Not right yet (needs game patches, patches.txt):** the followed racer is drawn as the small far-racer marker,
  because the renderer decides model or marker by the distance from the viewport's own racer (`8180EFB0`-
  `8180F0E8`, own racer = racer index == viewport index); the HUD still shows player 1's numbers.
- **Bug found on the way, fixed for v0.14.2 (branch `claude/fix-4view-track-0142`, ce7fce7):** with **4 views and
  8 racers** (3-4 humans + the online CPU-racer rule) viewport 1 drew only the far city backdrop. Cause: the racer
  update (`81812A00`-`81812AC0`, racer r30, index +0x1029) writes three per-view zone tables of 4 entries
  (`17B48` u32, `17B44` u8, `17B24` u32; REL bss offsets) by racer index; racers 5-8 wrote past them and
  `17B48[4]` is `17B58[0]`, viewport 1's zone, which the object draw (`fn_1_48A88`) compares with each object's
  zone. Fix: skip those writes for racer index >= 4 when there are 3-4 views. Found by tracing readers of view
  matrix 1 with and without CPU racers (`fn_1_48A88` / `fn_1_48DA4` read it far less / not at all). Tested: player
  1's view draws the track, 4 games online with CPU racers in sync. Needs NET_COMPAT bump (memory differs).
  Released in v0.14.2; this branch has it since the merge of main (495b69d).

### C3b: recordings, lobby and relay for rooms of 5-8 (2026-12-11, implemented, tested on PC)

- Recordings: a session of 5-8 records all its pads (the header's port count is the seat count); a replay of it
  turns the extra seats, the CPU-racer rule and the simulation checksum on by itself (`big_room()` in netplay.c:
  more than 4 ports and a session or a replay). Test [confirmed, PC]: the host's recording of an 8-game session
  replayed offline, "all 8940 checksums matched", racers 5-8 driven by seats 5-8.
- Lobby / relay capacities: `LAN_MAX_PLAYERS` 8, `RELAY_SEATS` 8, server `maxSeats` 8 (+ `TestEightSeats`: a room
  of 8 fills, a 9th is refused, data reaches seat 7, no room of 9; `go test` passes). Rooms are still made for
  **4** (`lan_room_limit()`, `LAN_ROOM_DEFAULT`) until seats 5-8 have character select and their own picture;
  `SR_ROOM_SEATS=<2-8>` makes bigger rooms for tests. The server needs a redeploy before real 8-seat rooms
  (backward compatible: older games create rooms of 2-4).
- `tools/test_online_room.py --players 2-8` (5-8 set `SR_ROOM_SEATS`). Tests [confirmed, PC]: 8 players over the
  LAN lobby and 8 over a local relay, "5400 matching input/checksum records per peer"; 4 over the relay
  (regression) passes.
- Leaving [confirmed, PC]: 8 over the relay with seat 8 killed at frame 4,700 (no goodbye): the 7 others saw it
  leave at frame 4,766, its racer went to the CPU, 6,000 matching records on each.
- To do in menu.cpp (blocked until v0.14.2 merges): the direct-invite screen hides the code when
  `players < LAN_MAX_PLAYERS` is false; with capacity 8 a full room of 4 still shows its code (a 5th player is
  then told "This race is full"); use `lan_room_limit()` there. Room size choice for players: later.

## 6. Design (proposed, not built)

### 6.1 Limits, each with one owner (roadmap 5.2, refined by the audit)

| Concept | Name | Value now -> target | Owner |
|---|---|---|---|
| Physical controller ports | `SI_PORTS` | 4 -> 4 (hardware) | si.c, input_sdl.c |
| Game racer slots | `GAME_RACERS` | 8 (a fact of the game: racers and controller structs) | game_addrs.h |
| Logical racer inputs | `RACER_INPUTS` | 4 -> `GAME_RACERS` | new `racer_input.c` above SI |
| Network seats | `NET_MAX_SEATS` | 4 -> 8, negotiated in HELLO/WELCOME and the relay room, never compiled into a peer's packet layout | netplay, lan_lobby, relay client + server |
| Seats in one room | room rule | 2..`NET_MAX_SEATS` | lobby (host setting) |
| Views per device | 1 own view (+ local split modes offline) | presentation | gx_render, new per-device camera |
| Game mode | from the scene / human count, not the racer count | `GAME_MODE()` rewrite | game_addrs.h |

More than 8 humans would need more racer slots inside the game (new 0x1080 racer records, AI tables, results
lists): a game-engine change for Track R, not a constant. Our code must therefore size every seat array from
`NET_MAX_SEATS` and carry seat counts on the wire, so that change only touches the game layer.

### 6.2 Inputs for racers 5-8 (from E1)

- Seats 1-4 keep today's path (SI -> the game's own controller structs 0-3), so the pause menu and the game's
  menus keep working for them.
- Seats 5-8 write controller structs 4-7 directly, once per game frame, at the point where the game updates
  structs 0-3 (to be found: E1b), with the same fields the game produces (held, newly pressed, released,
  counters, stick bytes). Best: call the game's own update for those structs with our pad data, so the format
  is the game's by construction.
- Their racers are bound at Player Entry (racer i -> struct i already) and their CPU flag (+0xBC) cleared for
  every human seat, the same way on every machine.
- Recordings (`SR_RECORD`) store a seat count and up to `NET_MAX_SEATS` pads per frame; `SR_INPUT` accepts
  ports `5.`-`8.` as logical racers (tests).

### 6.3 One picture per device (from E3)

Today (3-4 humans) every device runs the game's 4-way split and keeps only its own view's draws. Eight views do
not exist in the game. Two ways, decided by E3:

- **A. Device camera inside the game** (only if E3 proves the camera never changes the race): the game runs a
  single view, and each device points that view's camera at its own racer. Cheapest and fastest (one view drawn
  instead of four).
- **B. Shared camera, private picture** (if E3 finds simulation reading camera data): the shared step keeps a
  deterministic camera (the same on every machine); each device draws its own view in a render-only pass whose
  camera writes are snapshotted and restored, so shared memory never sees them. Needs the presentation /
  simulation split that Track G also needs.

Key separation: the game's **human count** (`8021B8C8`: how many views, HUD sets and camera blocks the game runs,
1-4) is not the **seat count** (how many racers have +0xBC = 0 and a filled controller struct, 1-8). Online
rooms with CPU racers already run 8 racers with a 4-view human count (patches.txt Player Entry `8193F6DC`), so
"8 racers, 4 views" is a proven game state today; eight seats keep that and add humans 5-8 as input-driven racers
without views of their own in the shared game.

Either way the HUD resolves "my racer" from the seat -> racer map (no 4-entry tables), and every racer's
name tag, map marker and results row comes from the seat list.

### 6.4 Wire and lobby

- PROTO 8: acknowledgement words = the room's seat count (not 4); seat masks one byte up to 8, a length-prefixed
  mask beyond; vote messages sized by seats; HELLO/WELCOME carry the seat count; the relay server takes the
  room size from CREATE (2..its own `maxSeats`) and reports its payload budget in WELCOME.
- Input batches already follow the transport budget (net_budget.h); add tests at 8 seats.
- Character and gear choice: **the game's own Player Entry, extended for online** (user, 2026-12-11: no
  selection screens outside the game). The newer [native lobby plan](online-roadmap.md) specifies a lobby inside the game. Plan:
  - Shared state: Player Entry keeps one entry per seat in the shared, deterministic game, fed by controller
    structs 0-7 (seats 5-8 through structs 4-7, E1). Its menu input loops (`cmplwi rX, 4` at `819141EC`,
    `819236B8`, `81939290`, `81939708`, `81939ABC`, `8193B7E4`) and its per-player work arrays must cover 8 seats;
    its racer setup already loops all 8 racers (`8193D634`).
  - Picture: 8 smaller panels (2 rows x 4) on the game's own screen (option A, the user's choice 2026-12-11); new "5P"-"8P" label textures in the game's style (E6a).
  - Ready / start: the race starts when every seat is ready, through the game's own "Are you ready?" step.
  - Findings and the two picture options: E6a in section 5.


## 7. Phased plan with tests and acceptance

Every phase keeps today's 2-4 player rooms working and is tested against the golden replays (Track F) before
the next starts. Nothing ships until the user plays it.

| Phase | What | Test (reproducible) | Accept when |
|---|---|---|---|
| C0 audit | this note | - | user agrees with the plan |
| C1a E1b | confirm `fn_80006778` is the only writer of structs 0-3 and write down its field rules (held / pressed / released / repeat / stick) | `SR_RAMSAMPLE` on struct 0 while a script presses each button | a C function that fills a struct identically, checked byte for byte against the game's for struct 0 over a whole race |
| C1b E3 full | `SR_CAMFOLLOW` (exists) over full races, 2-3 tracks, each racer followed in turn; name the 5 unknown REL words | `SR_RAMHASH` + `SR_RAMDUMPAT` diffs | racers / objects / RNG equal to the finish; every differing range named presentation or simulation |
| C1c E4/E6 | HUD source per seat; Player Entry for 8 seats (work arrays, input loops, panel draw, 1P-4P textures), results and Retry with 8 humans | PC route + captures + RAM samples | written answers with addresses; a mock-up capture of one seat's own panel full screen |
| C2 logical inputs | `racer_input.c`: seats 5-8 -> structs 4-7, `SR_INPUT 5.-8.`, recording format with seat count, human tests (`boost_hold`, `game_levels`) over 8 structs | offline scripted race: 8 input streams, each racer's input-driven state logged until its own finish; two runs equal RAMHASH | C2 of roadmap 5.4 |
| C3 seats | `NET_MAX_SEATS`, PROTO 8 (acks/masks/votes by seat count), lobby + relay client arrays from seats, relay server room size; still capped at 4 in release builds | `tools/test_online_protocol.py` + `tests/net_budget_test.c` at 4 and 8 seats; malformed / truncated packets | 2-4 player rooms unchanged (golden replays); 8-seat protocol tests pass |
| C4 picture | per-device own view for any seat (6.3 A or B), HUD and results by seat map | 8 copies on one PC (`tools/test_online_room.py --players 8`), each capture shows its own racer | C3 of roadmap 5.4: full race, all checksums equal |
| C5 devices | mixed PC / Switch / Android 8-seat room over the relay | fps per device with mode and clocks | C4 of roadmap 5.4; then the user plays it |

## Integration verification, 2026-12-16

Online version 37 combines eight seats and the footwear selector. The in-game
lobby starts from Mode Select. Disc completion in seamless sessions runs at
frame end and retrace handover. The audio DMA phase resets at session handoff.

Use tools/test_online_room.py with --mode direct --players 8 --frames 5400.
The room host and each guest should record the same 5,400 input and checksum
records after their individual file headers. A direct room bypasses discovery.
Separately exercise Mode Select, room creation, voting and race start over the
relay. Repeat with delay and staggered inputs because tracing masked the earlier split.
A full finish, results and rejoin require a longer test.
