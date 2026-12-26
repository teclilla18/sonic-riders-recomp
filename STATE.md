# State (2026-12-25, v0.15.7 · Story Together is the release; v0.16.0 is being prepared)

**v0.15.7 is RELEASED (2026-12-23, tag at 8c2abaa9):** Story Mode for 2-4 players, Local Network addresses with letters, its
delay for far-away rooms, the host's address in the room, PowerVR first-start graphics (#45). NET_COMPAT stays 50: v0.15.6
and v0.15.7 race together. All platforms built from the tag; cold Sandbox PASS (PC, Android). Run from it: PC and S23
(PC-assisted app); the Mac game from the build before. Not run: Switch, Switch 2, PS5, iPhone / iPad, No-PC apps.
**v0.15.6 is RELEASED (2026-12-23, tag at 82da9aab).** Everything below marked "in v0.15.6" is public now.

## v0.16.0 is BUILT and cold-tested, NOT published (2026-12-26): waits for the maintainer's yes

Ten zips from 3a6a5369 (branch `claude/release-0160`; No-PC line `claude/nopc-release-0160` 424d077c), online number 78.
What was run where: docs/HISTORY.md 2026-12-26 (morning). Next: merge into main, tag 3a6a5369 as v0.16.0, release, guides,
website, v0.15.7's "newer version" line. Known open: the tied-finish menu fault (host stays on the end-of-race box).

## v0.16.0 release candidate (2026-12-25, branch `claude/state-sync` = main 6a162d56 + the new online mode; NOT released)

**Decided by the user (2026-12-25):** v0.16.0 "Silver, Blaze and the New Online" ships the state-sync mode as the way
every room races (lockstep stays for the menus and as a host fallback, `SR_SS=0`), and the original Switch has its
Online row again (rooms of up to four; Switch 2 stays offline). `claude/zg-first-ask` is merged into main.
**Online number 78 (One-tap grind: the rail just left comes last; 77: its option byte; before it 76: 2026-12-26 early: the World Grand Prix, Tag Mode and Survival race on state sync too (Survival's hits and knock-outs untested); Story Mode is lockstep again (a lost story race broke the hand-back); Shadow's two boards merged; OPEN before release: the host of a room can stay on the end-of-race menu when two of its racers finish on the same frame (HISTORY 2026-12-26 night); the PC program carries its content; HISTORY "2026-12-26 (early)").** Before that, 75 (Tag Mode's screen in a room) and 74 (evening): How the mode works and what is open: docs/notes/state-sync.md.
**Testers' round on test3 (HISTORY 2026-12-25 evening): eight faults fixed and tested on PC:** state sync never started
on half the tracks; "DESYNC at frame 1" against a machine with leftover racer counts; the test install on a folder
name with `[ ]`; Silver / Blaze gear lists by their own type; the shine texture of gears on them; a track's own
turbulence without Y; Story rooms (lockstep races, host-only START); a custom figure's light. Rooms of 5-8 send
racers less often. **Open, from the same reports:** a six-player room that lost every player at once (cause unproven,
needs a guest's log); the fifth player falling off the map / camera / crash (not reproduced, needs more than three test
games); CPU racers in rooms of 5+ with the option off (by design of the eight-seat rooms); the room page's five rows.

**Implemented and tested on PC** (docs/HISTORY.md 2026-12-25 "v0.16.0 release candidate"):
- Rooms of 2 and 3 copies on shaky lines, with Silver: places the same in every race; a host that leaves: the rest
  go on; `SR_SS=0`: lockstep races, 10,792 checksums equal.
- **A room where not every machine has the same added characters races without them** (handshake compares them; it
  ended with "the games no longer matched" before). docs/notes/custom-characters.md.
- Skates, bike hands, new saves, gear list, the launcher's one-time Silver and Blaze question (see HISTORY).
- CHANGELOG is one v0.16.0 entry; nine pictures in docs/images/v0.16.0; README, guides and player docs say v0.16.0.
- Clean install in Windows Sandbox from the PC test zip: PASS. No-PC app (code 43) updates over v0.15.5 on the S23.
**Lockstep device rooms the night before** (main's code, online number 70): PC + S23 + Mac + OLED 8 races, 96,989
checksums equal. **The new mode on devices:** OLED and S23 ran it before the last merges (state-sync.md); the
candidate's device room is the next test.
**Open:** play by hand (the user and their testers have test builds); other racers move unevenly on a shaky line
(no smoothing yet); nothing checks what a machine says about its own racer; a mixed room cannot use added
characters (no stand-in yet); Switch docked, Switch 2, PS5, iPhone, Linux, eight copies on the candidate untested.
**Later the same day (HISTORY "Release candidate on the devices"):** online number **73**. A player whose links
were all direct was dropped after a race longer than 20 s: fixed and tested (PC + Mac + OLED 6 races with Silver
and Blaze, PC + S23 No-PC app 5 races, places the same). **The No-PC Android app builds Silver and Blaze on the
phone** (branch `claude/nopc-zg-phone`, merged into the No-PC line `claude/nopc-release-0160`; S23: one minute,
same files as the PC; PC as Silver against the phone as Blaze, 3 races). The phone's game build was missing
`char_slots.txt` (fixed). Test builds for the maintainer's testers: Desktop folder, PC test3 + No-PC test5.
**Not accepted** yet. Release steps left: device rooms, the zips of every platform, the cold tests, tag and notes
(draft: build/notes-v0.16.0.md, local), guides republished, website.

## Two added boards for Shadow (2026-12-25, branch `claude/strange-wilson-b95f3c`; accepted, to be merged into the v0.16.0 candidate; not released)

- **Implemented and PC tested (scripted, Metal City):** Black Shot (CrossTheWorlds' board, Blue Star's statistics) and
  Black Shot II (the maintainer's own board, everything as Blue Star II, boost effect / shock ring / sound of
  Shadow's Running Gear) are the first two gears of Shadow's list; names in the game's lettering, card pictures at
  the game's angle with its shadow. Details and what is unproven: docs/HISTORY.md 2026-12-25 (late),
  docs/notes/custom-characters.md "Added boards for one of the game's own characters".
- **Accepted** by the maintainer on the test builds (2026-12-25: "they look fantastic", "it goes in. All of it"). The
  branch holds `claude/state-sync` 63419b0b and fast-forwards onto it. The two gear packages are local content,
  staged outside git; they go into the shipping content folder together with this branch's code.
- **Not tested:** online, other platforms, computer racers, Silver's and Blaze's cards with the new card angle.

## Silver, Blaze and the Running Gear boost work (merged to main 2026-12-24, not released)

**Implemented and tested on PC (scripted races, pictures), not accepted yet, nothing by hand, online and other platforms untested:**
added characters Silver and Blaze (second Player Entry page; docs/notes/custom-characters.md), their boards from the maintainer's
OBJ files (tools/obj2glb.py), hold to boost and the boost bar for Running Gear (runtime/src/gx_boost_gauge.h,
docs/notes/running-shoes.md), Shadow's wing rim at 6 copies. Online version 66. Their content (characters/, gear/, voices/)
is local and outside git; what may ship is listed in docs/notes/release-readiness.md.
Open: Silver's Player Entry card once seen empty (not reproduced); the wings' frame rate on a large screen is unconfirmed;
Blaze's hurt line in automatic sections (state 17 left out, an inference); Silver's level 1 attack not reached in a test.

## One-tap grind (2026-12-26, merged into the v0.16.0 candidate `claude/state-sync`; not released)

**Implemented:** option `one_tap_grind`, off by default: the jump alone gets a player on a rail, as in Zero Gravity
(one_tap_grind.c, docs/notes/one-tap-grind.md). Online each player's own choice. **NET_COMPAT 77**. **Tested** on Windows only,
scripted (docs/HISTORY.md 2026-12-26). **Not tested:** hands-on play, other platforms (not compiled). **Not accepted** yet.

## Turbulence with Y (2026-12-24, on main, not released)

**Implemented:** option `turb_button`, on by default: a player enters another racer's turbulence with Y; a Y button shows
right of the middle (moved up 2026-12-24), while the game would have pulled them in (turb_button.c, docs/notes/turbulence.md). Computer racers and
Heavy Bike as before; online the host's choice. **NET_COMPAT 65**. **Tested** on Windows
only, scripted (docs/HISTORY.md 2026-12-24): off = the old game checksum for checksum, on with / without Y, two-player split,
an online room of two. **Accepted** (user played it on PC, 2026-12-24). **Not tested:** other platforms (not compiled).

## Online: rear-view face icons on the ruler (2026-12-25, merged to main 2026-12-25, not released)

**Implemented:** in an online race the faces of the racers close behind sit on the ruler at the bottom middle again
(2 players: they floated mid-screen; 3-8 players: they were missing), and in a wide screen mode, offline too, an
icon past the ruler's end no longer jumps to the screen's edge. Drawing only, no NET_COMPAT change.
**Tested** on PC: 2 and 3 copies, every seat, boards and Running Gear, pictures; checksums equal; offline demos in 16:9
(1 player: only the icon's place changes; split screen: identical). **Not tested:** 4 and 8 copies, other platforms.
**Not accepted** yet. Notes: docs/notes/online-roadmap.md "Rear-view icons".

## RecompLauncher support (2026-12-23, merged to main, not released)

**Implemented:** Play starts the game, setup with progress, updates without the disc, settings page, Linux and Mac zips.
**Tested** with a script in RecompLauncher's place on Windows and Linux (WSL). **Not tested:** RecompLauncher itself, a Mac.

## Running Gear stats (2026-12-24, merged to main 2026-12-24, not released)

**Implemented:** every Running Gear has 10 % more of each stat and uses 20 % more air (docs/notes/running-shoes.md). **NET_COMPAT 51:** cannot race online
with v0.15.7. **Tested** on Windows only, scripted (docs/HISTORY.md). **Not tested:** hands-on feel, phones and consoles. **Not accepted** yet.

## Our own achievements (2026-12-24, merged to main 2026-12-24, not released)

**Implemented:** 59 achievements (a 60th, for Blaze's Running Gear, is listed only once she is in the game), offline, on every platform, one list per game save (own_ach.c; docs/notes/achievements-list.md), shown on
Mode Select, F1 > Achievements, beside the race's pause menu (right) and as pop-ups. **Tested** on Windows only, scripted: docs/HISTORY.md 2026-12-24. The changed files compile for
Switch, Switch 2 and Android. **Not tested:** hands-on play, phones and consoles, online rooms, split screen, a real mission or repair, Survival.
**Not accepted** yet.
**Pictures** (merged to main 2026-12-24, not released): each shows its picture from the `achievements` folder beside the game, or a
numbered coin while it has none; all setups copy the folder. The user supplies them. **Tested** on Windows only with made-up pictures.
RetroAchievements (sign-in, their list) was removed 2026-12-24, never released: their set is for the European disc.
**Look** (2026-12-24, merged to main 2026-12-24, not released): the game's own menu style; the Original Rules switch is removed. **Tested** on Windows only, scripted.

## Story Mode picker: up to four players in split screen (2026-12-23, in v0.15.7)

**Implemented**, merged to main 2026-12-23, in v0.15.7: with "Choose story character" on, players 2-4 who join on Player Entry race
too (before: dropped at the race start). Any player's finish counts and the race waits for all of them. **Tested** on PC
only, scripted, Heroes race 1 with 1-4 players (docs/HISTORY.md 2026-12-23). **Not tested:** later chapters, Babylon,
real "beat the opponent" chapters, Switch / Android builds and speed, hands-on play. **Not accepted** yet.

## Local Network: addresses with letters and ports (2026-12-23, in v0.15.7)

**Implemented:** the address field takes a name and an optional `:port` (lan_address.h, lan_lobby.c; looked up on a helper
thread). The host's room shows its own address (native_lobby.inc; not a VPN's). NET_COMPAT unchanged. **Tested** on PC only: `tests/lan_address_test.c`; a self-driving three-player room, one
guest by name through a one-port UDP forwarder, one by number: 7,800 frames equal, about 6,400 of them racing; a wrong
name gives its message. S23: typed on its keyboard, joined a PC. **Not tested:** a real server or tunnel. **Not accepted** yet.
**Input delay** (on `claude/release-0157`): 4 frames as always, unless 30 answers from a guest were all slower than 70 ms; then
the online rooms' rule (`local_delay`). Guests on v0.15.6 or older do not answer the pings: 4 frames. **Tested:** PC + S23 on one
Wi-Fi, joined by an internet name: 4 frames, checksums equal; PC copies: 0 / 20 ms on an overloaded PC 4 frames, 70 ms 9
frames, 200 ms 16 frames (2,400 frames in the time the old fixed delay needed for 600).

## v0.15.6 · Online Fixes: what it holds

NET_COMPAT **50** (v0.15.5 was 49): old and new versions cannot meet online, so every platform is released together.

- **Custom music and online:** a player with own songs made each room fail at its start (session one step behind the
  others: race-phase word not reset); custom music is off during online rooms on every machine. **Tested** on its
  own branch (PC, 2026-12-21).
- **Same-house direct link:** devices behind one router find each other on the home network and link directly.
  **Tested** 2026-12-22: PC + Galaxy S23 on one router, 26 ms against 32 / 49 ms through the server, two races equal
  (main 11768f1d + the online fixes; before the last picture merge).
- **Save notice after player 1 leaves mid-race:** the next seat answers it; the room goes on. **Tested** with three PC
  copies over a private server.
- **Freeze when a room starts:** a game that was a moment behind, or set to 30 fps, when its first room started carried the
  game's own 30 fps mode into the session and stood still for good (since v0.15.0). frame_pacing.c `pacing_hand_over`.
  **Tested** on PC only (`tools/test_online_start.py`): 94 room starts, none froze (before: 2 of 56, and every start with a
  30 fps copy), one room race. That it is what the players hit is [likely]. Not tested: other devices, real players.
- Chaos Emerald and Limit Break options, PC picture work, Running Gear look-back: sections below.
- **Windows borderless fullscreen (#106):** true borderless window, no mode switch; exclusive is its own choice.
  **Tested** once on
  a 3440x1440 screen (the user saw no black flash). Alt+Tab, scaled displays and multi-monitor not tested.
- **PS5 alpha** ships with each release (section below).
- Not in it: the state-sync online mode (`claude/state-sync`). (Silver and Blaze came to main later, see above.)
- **PowerVR phones** (user: in, 2026-12-23): touch icons in rows (start crash) and the EFB image made to measure (#45).

## Release build and test

- **Builds:** Windows, Linux, Android 64 / 32, No-PC runtime 64 / 32, Switch, Switch 2 and PS5 compile from 05fdc9e7
  (main 50ac948e + the freeze fix, the Mac fix, the PowerVR fixes and the Mode Select fix, 2026-12-23, docs/HISTORY.md). S23 (Android 64): perf test race 60 fps in normal and
  PowerVR mode, touch buttons right. PC + S23 room through the real server: 15,840 checksums equal,
  direct home link. Mode Select's empty row in rooms fixed after it (tested PC + PC, PC + S23 both ways). The other builds were not run. Run from main 50ac948e: PC only, a room of three
  self-driving copies, one race and back to the menus, 13,197 checksums equal (reported by the merging session). Mac: crashed at start with picture
  effects on, fixed in render_gl.c, two AI races OK at 60 fps (M1 Pro). After the Mode Select fix the Mac game opened its
  menu only. iPhone / iPad: compiles, not run.
- **Cold Windows Sandbox, PC and Android:** PASS from the final zips (2026-12-23), also in a folder with spaces.
- Zips: `make_release.py --version v0.15.6 --flavor <pc|android|switch|switch2|linux|ps5>`. The extras folder must
  leave out `characters/`, `gear/` and `voices/` (Silver and Blaze are future work).
- NOT tested with this version: iPhone / iPad, Switch, Switch 2, PS5 hardware; 32-bit No-PC on a device.

## Chaos Emerald: 25-ring boost, 60-ring start and Limit Break options (in v0.15.6)

**Implemented:** every racer on the Chaos Emerald pays 25 rings
per boost (option `emerald_boost_25`, on by default; off: 40) and starts a race with 60 rings (`emerald_start_60`,
on by default; off: 50 offline, 30 online), and Limit Break has four switches under it
(`lb_speed`, `lb_hold`, `lb_rings`, `lb_cost`, all on = Limit Break as before). F1 > Game rules and the PC
launcher's Game page; a room uses the host's values (WELCOME byte 7; recordings keep theirs). NET_COMPAT 50; online
every Chaos Emerald rider now uses the Super tuning (before: Super Sonic only). **Tested** on PC only: see
docs/HISTORY.md 2026-12-22. **Not tested:** Switch, Android, iOS, Mac, Linux builds and menus; the launcher page by
hand. **Not accepted** yet (the user has not played it).

## PC picture audit, Picture page and Running Gear look-back (in v0.15.6)

**Implemented** and **tested** on PC only (RTX 3060, 1920x1080; frozen-frame audits on Metal City and the night
track, a unit test, menu pictures). **Accepted** by the user on the Desktop test build (2026-12-23: "Looks good"),
merged to main the same day.

- Every PC picture option was compared on the same held race frame (`SR_AUDIT`, tools/picture_audit). Fixed: racers
  shaded by sun shadows / ambient occlusion / ray-traced shade (racer mask, also sent to the graphics module in the
  scene copy's alpha), Modern racer light too bright, bounce light and bloom / sun rays lifting whole scenes, High and
  Ultra too dark, occlusion levels out of order, "Effects" renamed Speed lines. Notes: docs/notes/picture-presets.md.
- Picture page: "On day tracks too" under Reflections, Dynamic resolution inside Upscaling, presets keep depth of
  field / lens / rain / the day switch, Volumetric light Ultra and Shadows High move together.
- Running Gear: Sonic no longer looks back at speed (it dropped him into the skating pose).
- The start-charge hint checks the menu font each time (broken letters seen on the night track).
- The optional Windows graphics module (`rr_graphics.dll`) changed (tools/build_pc_graphics.ps1): hand out the new
  build with the picture extras. Old and new modules work with old and new games (no ABI change); with an old
  module ray-traced shade still falls on the racers.
- NOT tested: other graphics cards, macOS (the mask shares a texture unit there), split screen, hands-on play.

## PlayStation 5 alpha (2026-12-21)

**Released** with every version since v0.15.5 (`SonicRiders-PS5-Setup-<version>.zip`): a community port by magatsu_
(Discord), now in the tree (`ps5/`, `setup.ps1 -Target ps5`, `make_release.py --flavor ps5`; guide
docs/install-ps5.md). Since 2026-12-24 (on main) the setup also sends the Running Shoes, effects
and achievement pictures (tools/extra_files.py; before: none of them). The v0.15.7 Switch, Switch 2, Android and PS5 zips were replaced
2026-12-24 with that setup fix (without the pictures; from 2a150177, branch claude/v0157-setup-fix). **Tested** by us: the Windows build from the tree and from the release zip (signed title
folder made). **Not tested** by us: any PS5 (none here; the contributor ran their own build, online with PC
included). Each release: build the PS5 zip too and say it was not run on hardware by the maintainer.

## Known problems

- **Rare hang while booting** (2 of 200 starts with 8-11 copies running on one PC, main 11768f1d): log stops after
  ~59 lines; all guest threads wait in `handoff()` (sched.c) after a timer interrupt switched threads. Separate from
  the room-start freeze; not fixed. [confirmed]
- Humans 5-8 show as COM tags; ~1 s ping apart = late presses (lockstep limit). The user chose a new zero-delay online
  mode (state sync) as the way forward; no more work on this mode's input delay.
- Switch 2: online off (the original Switch has it again from v0.16.0). Eight-player online is still a beta.
- `tools/test_online_room.py` cannot reach a session on main; use `SR_AUTO_ONLINE` rooms (tools/test_emerald_boost.py
  `--online`).
- PowerVR phones: both fixes are in v0.15.6 (start crash; slow races, #45), but this build has not run on a real
  PowerVR phone, and the S23 in PowerVR mode showed no speed difference.

## Next tests and open work

- Added characters (branch `claude/blaze-character`, not released): character slots with real ids 17+ are
  implemented and PC tested (Blaze, a community mod, races in id 17 on Amy's animations and board, silent, reachable
  on Player Entry's second page: R / L slides the grid, added characters fill it in `order`, "?" tiles the rest). Her
  card shows her own picture (`card.png`, user-supplied fan art) and name plate (PC tested). Added gears (gear.ini)
  work too. Open: her stats, online, 2+ local players on the page,
  attack-motion check of the head fix, Silver on slots. docs/notes/custom-characters.md "Character slots" / "Blaze".

- No-PC Android apps for v0.15.0: merge `claude/release-8p` into the No-PC line (`claude/nopc-thor-drift`, clean
  merge), version code 34+, release signing needs the user's OK, then an S23 run.
- Eight players: more live rounds with real players on separate networks; results artwork and pacing with 8
  racers; docs/notes/eight-players.md.
- Switch 2 online needs a hardware run before it can be switched on again; Switch 1 cannot hold 8 racers at speed.
- #45: race graphics prepared at the first start: **implemented**, **tested** on the S23 only (acting as a Redmi),
  merged to main 2026-12-23, released in v0.15.7 (docs/HISTORY.md 2026-12-23). Still needs a race on a PowerVR phone; #42 one-setting-at-a-time tests on Mali.
- #6 rare post-race "Now Loading" hang: the new `[stuck]` log report should catch it (docs/notes/loading-hang.md).
- Test a real Steam Deck against another device; Super Sonic overhaul is plan only.
- v1.0 scope: #37 volume sliders, achievements, music packs; roadmap in docs/notes/architecture-roadmap.md.
- Feature notes: Running Shoes (docs/notes/running-shoes.md, sonics-shoes-roadmap.md), macOS (docs/notes/ios.md).
