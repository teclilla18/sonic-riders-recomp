# Eight human racers online: audit, experiments and phased plan (2026-12-11)

Track C of [architecture-roadmap.md](architecture-roadmap.md) (sections 5 and 6). Goal (CLAUDE.md "Objective:
native 1-8 human racers online"): up to 8 humans in one online race, every racer visible, interactive and in
sync; no needless hard 8 so a higher cap later needs no overhaul; lockstep stays unless measurements say
otherwise. **Research only so far: no code changed.** Built on `claude/release-0142` fe51118 (NET_COMPAT 24).

Legend: [confirmed] verified directly; [likely] strong evidence; [uncertain] guess. Addresses are GXEE8P rev 0
run-time addresses (REL code = dtk offset + 0x818000BC, REL bss base 0x819FF380).

## 1. Short answer

- **Inputs are not the wall.** The game already owns **8 controller structs** (`801AF9F0`, bss object 0x180 =
  8 x 0x30) and Player Entry binds racer *i* to struct *i* for all 8 racers. A racer is driven by its struct
  once its CPU flag (+0xBC) is 0: E1 drove racer 5 from struct 4 on PC (stick left / right steer it).
- **Cameras are the wall.** The game has 4 player views (+1): camera blocks `81A05D74` (0x118 = 5 x 0x38) and
  view matrices `81A0583C` (5 x 0x30). Today's 3-4 player online rooms run the game's own 4-way split on every
  device and each device shows only its own view. Racers 5-8 have no view at all. Eight players therefore
  need a per-device camera that is **not** part of the shared deterministic state, or a proof that a camera
  can differ per device without changing the race. E3 is not answered yet (section 5).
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


### E3: can the camera differ per device without changing the race? **Not answered yet** [uncertain]

- E3a, look-around as the perturbation (C0 vs C1: 1 human, Metal City, same script; C1 adds the right stick held
  down from field 4600 to turn the view behind the racer through `cam_look_view`): all 28 RAM blocks hashed every
  step to 6,400 and three full dumps (4590, 5200, 6000) were **identical**, and so were the captures: the look
  never turned on in this route (`race_look_allowed`, cam_presets.c, did not pass with the online save /
  online rules [likely]). So E3a proves nothing either way.
- Camera layout found (dump at step 5200): block `81A05D74` + vp x 0x38 = +0x4 FOV (s16 angle, 0x3D43 in 1P,
  0x2AAA unused), +0x8 aspect 1.333, +0xC near 0.5, +0x10 far 10000, +0x14 eye (3 floats), +0x20 target, +0x2C up.
  No racer pointer: a camera director elsewhere writes eye / target each frame from the racer. Viewports 1-4 hold
  defaults in a 1P race. So retargeting needs a hook where the director runs (find its writer of +0x14 / +0x20).
- Static warning: the view matrices `81A0583C` are read by ~300 REL functions, including object code (collision
  `81888D3C`, capsules `81880088`). Some of these may be culling only, some may gate simulation work. Until
  measured, assume a per-device camera **can** change the race (design 6.3 B is the safe default).
- Next E3 step (needs the user's OK: a test-only hook, no gameplay change): `SR_CAMFOLLOW=<racer>` in
  cam_presets.c that, after the view is built, rebuilds viewport 0's eye / target behind another racer; then
  two runs of the same script (follow racer 1 vs racer 5) with `SR_RAMHASH` all blocks + `SR_RAMDUMPAT`, classify
  every differing range, and check racer positions / RNG / object states over a full race.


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
- Character and gear choice for seats 5-8: the game's Player Entry has 4 cursors, so all seats pick in our own
  lobby screen and the host writes the picks into racers 0-7 (character +0xBA, gear +0xBB, plus whatever
  Player Entry derives) before the race starts, identically on every machine (E6).


## 7. Phased plan with tests and acceptance

Every phase keeps today's 2-4 player rooms working and is tested against the golden replays (Track F) before
the next starts. Nothing ships until the user plays it.

| Phase | What | Test (reproducible) | Accept when |
|---|---|---|---|
| C0 audit | this note | - | user agrees with the plan |
| C1a E1b | confirm `fn_80006778` is the only writer of structs 0-3 and write down its field rules (held / pressed / released / repeat / stick) | `SR_RAMSAMPLE` on struct 0 while a script presses each button | a C function that fills a struct identically, checked byte for byte against the game's for struct 0 over a whole race |
| C1b E3 full | camera retarget (follow another racer) in a 1P and a 4P race; classify every differing RAM range | two `SR_RAMHASH` runs + `SR_RAMDUMPAT` diffs, full race | every differing range named presentation or simulation |
| C1c E4/E6 | HUD source per seat; Player Entry, results and Retry with 8 humans (pokes) | PC route + captures | written answers with addresses |
| C2 logical inputs | `racer_input.c`: seats 5-8 -> structs 4-7, `SR_INPUT 5.-8.`, recording format with seat count, human tests (`boost_hold`, `game_levels`) over 8 structs | offline scripted race: 8 input streams, each racer's input-driven state logged until its own finish; two runs equal RAMHASH | C2 of roadmap 5.4 |
| C3 seats | `NET_MAX_SEATS`, PROTO 8 (acks/masks/votes by seat count), lobby + relay client arrays from seats, relay server room size; still capped at 4 in release builds | `tools/test_online_protocol.py` + `tests/net_budget_test.c` at 4 and 8 seats; malformed / truncated packets | 2-4 player rooms unchanged (golden replays); 8-seat protocol tests pass |
| C4 picture | per-device own view for any seat (6.3 A or B), HUD and results by seat map | 8 copies on one PC (`tools/test_online_room.py --players 8`), each capture shows its own racer | C3 of roadmap 5.4: full race, all checksums equal |
| C5 devices | mixed PC / Switch / Android 8-seat room over the relay | fps per device with mode and clocks | C4 of roadmap 5.4; then the user plays it |

Files owned by other work right now (claude/release-0142): `input_sdl.c`, `menu.cpp`, `patches.txt`,
`settings.c/h`, `music.c`, `shoes_gear.c`, `prize_rings.c`. C2 needs `patches.txt` (Player Entry / CPU flag hooks)
and C3 needs `menu.cpp` (lobby and vote panel): start those only after v0.14.2 is merged.

