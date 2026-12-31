# Online play

[Join the public Race Room chat](https://teclilla18.github.io/sonic-riders-recomp/race-room.html#race-public-title) to meet players. The [multiplayer guide](MULTIPLAYER.md) covers Quick race, open and private rooms, and LAN play in v0.15.0.

Online is started in the game from **Mode Select → Online**, on Windows PC, Linux / Steam Deck, Android, Mac, iPhone, iPad
and the original Switch (rooms of up to four there). Rooms hold up to eight players (a **beta** above four). Everyone
needs **v0.16.8 or v0.16.9** (online version 86). Switch 2 cannot play online for now.

**Since v0.16.0 a room's races run on state sync:** every machine plays its own race at its own full speed, its
player's presses reach the game in the same frame, and it tells the others where its racer is many times a second.
A slow device or line no longer slows the room, and nobody waits for anyone's presses. The menus between races still
run in lockstep (same frames from the same controllers, compared by checksum). How it works, its numbers and what is
still open: [notes/state-sync.md](notes/state-sync.md). A host with `SR_SS=0` gets the old lockstep races for its room
(a fallback for tests; no menu shows it).

## Development history of the four-player prototype

*Older steps, kept for history: the launcher Online page and the separate Switch Online app no longer exist.*

The `codex/online-four` candidate supports two to four players, one per device, on a home network or by
internet invite code. Tests so far used PC copies on localhost.

1. Choose **Online > Open Online** in the Windows launcher or the game's settings.
   Opening Online restarts the game before any race begins. On Switch, start the separate Sonic Riders Online
   application instead (sonicriders-online.nro; the in-game restart is not possible there).
2. Choose your own name once. It is saved; the game never uses the device or account name.
3. For LAN, one player chooses **Host a race** and each guest chooses **Join** in the list. For internet,
   choose **Internet**, share the host's invite code privately, and let each guest into the room.
4. The host chooses **Start race** when everyone is in. The host chooses menus and everyone chooses
   their character. Each device shows its own racer at the local screen shape and presentation rate.

No address, command or settings-file edit is needed. **Back to offline** leaves the lobby and starts normal
offline play. Offline saves are preserved; online uses its generated, fully unlocked save.

Everyone needs the same online compatibility version. Platform build strings may differ.
Music packs are unavailable in this candidate (the music loader has not merged); a later merge must keep
replacements disabled online. First use of a texture pack can still stutter. The 2P character model can sit
outside its panel with Fit to screen (#35). The 3–4 player own view still uses split-screen racing art.

After a problem, attach **sonicriders.log from each device** using the **Online Beta problem** issue form.
The form explains where each platform saves its log. Keep the desync frame shown on screen, if any.
Never attach a disc image, build, save, extracted game files or keys.

Implementation and precise test limits: [Online Beta notes](notes/online-beta.md).

## Rules

- **One player per machine.** Online races are joined from single-player: each machine brings exactly
  one local racer (its first controller); other local controllers are ignored while online. Up to eight
  human racers share one race; the host can fill free seats with CPU racers.
- **Cross-play.** PC, Linux / Steam Deck, Android and Mac players can race each other (not Switch, Switch 2,
  iPhone or iPad in v0.15.0). Every machine runs a compatible online version
  and must compute exactly the same race.

## How it works

Every machine runs the whole race (all racers, including COM). Only button presses travel over the
network:

1. Each machine sends its player's buttons for frame N + D (D = input delay, a few frames).
2. A machine steps frame N only when it has every player's buttons for frame N; all machines feed the
   same controller inputs into the game, so they compute the same race.
3. Machines exchange a checksum of the game state now and then; a mismatch ends the race with a clear
   "desync" message instead of two different races.

Since v0.14.2 (PROTO 7, online version 23) inputs travel per player: the host sends its own buttons as soon as
they are decided and passes each guest's on the moment they arrive. A 2-player input crosses the network once
(one leg), a 3-4 player guest-to-guest input twice (via the host). The automatic delay (lan_lobby.c
`update_delay`) is that path plus jitter, in frames, plus one, capped at 20. Until v0.14.1 the host sent a frame
only once all inputs for it were in, so every guest waited a full round trip. PC relay tests (netem, 3,000 frames
each, all checksums equal): 2P at 214 ms ping 8 frames (was 14) at 60 fps; 2P at 412 ms 14 frames, 59.9 fps;
3P at 216 ms 16 frames; 4P without added delay. Plan and next steps (direct guest-to-guest inputs, host choice,
smoothing, rollback research): see the roadmap notes.

This is delay-based lockstep, as in RingOut (SoulCalibur II recomp) and Dolphin's netplay; racing
games tolerate a few frames of delay well. Rollback (Slippi, Voldorium) can come later: the game's
29 MB of memory is too much to copy every frame on the Switch, so it needs "only what matters"
snapshots.

Each machine shows only its own racer's view, full screen (the game itself runs a split-screen race).

## Phases

| Phase | What | Status |
|---|---|---|
| 1 | **Determinism**: two runs with the same inputs give byte-identical game state every frame, on PC and on Switch, and PC = Switch | Done (`SR_DETCLOCK`): PC, Switch, and PC = Switch |
| 2 | Input recording and replay (also gives replays and ghosts); two copies in lockstep on one PC | Done (`SR_RECORD`, `SR_REPLAY`, `SR_NET`): PC; a PC recording replays identically on the Switch; lockstep on one PC |
| 3 | Online races PC-PC and Switch-Switch, direct connection, one player per machine, own view full screen | |
| 4 | Cross-play PC-Switch | |
| 5 | Lobby server with NAT hole punching and a relay fallback (no port forwarding), self-hostable |Researched: [notes/online-research.md](notes/online-research.md) |
| 6 | Optional: rollback | |

## Determinism (phase 1)

**Status (2026-10-30) [measured]:** with `SR_DETCLOCK=1`, a scripted route to a 1P race (with steering
during the race) gives identical checksums of all 28 MB of game memory on every frame, from boot through
about 2,500 race frames: two PC runs, two Switch runs, and PC against Switch, all identical. Six more
PC runs, two of them with the GPU thread slowed 4x (`SR_GPSLOW=4`), were identical at the race start.
Floating point needed no work: x86 and ARM gave the same results.

**Save data must match.** The game reads its memory card at boot (settings, unlocks, records), so two
machines with different saves compute different games. The tests point both at the same card image
(`SR_CARD=<file>`); online play uses a generated save, the same on every machine (see "Save data for
online races" below).

`SR_DETCLOCK=1` is off by default; normal play is unchanged. What it does:

- **Game time follows game frames.** The clock the game reads (`mftb`, OSGetTime) advances 1/60 s per
  frame end; within a frame, each game thread counts its own reads. The RTC date is fixed. The audio
  sample counter and the video beam position follow game time too.
- **Outside events arrive at quiet points, in a fixed order.** A retrace, an audio interrupt, a finished
  disc read or the GPU's draw-done/token result is handed to the game only when no interrupt handler is
  running and either no game thread runs (the OS idles) or the running one sits in a known wait loop
  (code patches mark the frame end's retrace-count loop and the stage loader's disc-data loops). First
  the GPU finishes the work already queued (as if it were infinitely fast), then one kind at a time:
  GPU results, disc, audio, retrace. While the CPU idles, only the game thread hands things over. So
  where these land in the game's work does not depend on how fast the PC or Switch is.
- **Idle ticks.** When every game thread is blocked and nothing is under way that could wake one,
  1/60 s of game time passes there (boot, loading screens that wait on timers or audio).
- **No frame pacing.** The port's frame skipping and "30 when busy" switch follow the host's timing and
  change the game's step; in this mode the game's own frame end runs (including its own 30 fps mode
  while loading). A machine that cannot keep up runs the game slower instead.
- **Input** is latched once per frame; the connected controller ports are fixed for the run
  (`SR_PADS`, default port 1 only), not live hot-plugging.
- **Backstops** (host-clock fallbacks for anything not covered) log `[det] backstop` / `[det] alarm
  backstop`; in the measured runs none fired.

How it was found: `SR_RAMHASH=<frames>` logs a checksum of each 1 MB block of game memory per frame
(`SR_RAMHASH_BLOCKS` limits it), `SR_RAMHASH_KEY=8021BB64` adds the frame number within the current
scene, `SR_RAMDUMPAT` / `SR_RAMDUMPKEY` write all of game memory at chosen frames; two runs (or a PC and
a Switch run) are compared line by line. HISTORY.md (2026-10-29/30) lists every source found and its fix:
the host clock, disc timing, retraces landing mid-frame, frame pacing, background loading progress,
GPU interrupts and registers, audio interrupt timing, controller hot-plugging.

Earlier assessment (2026-10-29): whole-run determinism looked like a long road, so the plan was to
synchronize at the race start and make only the race deterministic. Measuring the race state showed
the race only differed because loading and menus did, and the remaining sources turned out to be few;
whole-run determinism makes the race-start barrier simple (every machine reaches it in the same state).

PC against Switch: `SR_RAMHASH_REF=<the PC's hash log>` on the Switch compares every frame as it runs
and dumps memory where they first disagree; `SR_DETTRACE=1` logs every interrupt and disc command with
the frame and where the game was, so two machines' traces show the first event that lands differently.
On the Switch these go in `env.txt`, and `SR_INPUT` works there too.

## Recording, replay and lockstep (phase 2)

`runtime/src/netplay.c`. All of it turns `SR_DETCLOCK` on by itself. At each game frame end the controllers for
the next frame are decided once (si.c `si_det_latch`), and come from one of:

- **Live** (`SR_RECORD=<file>` also writes them to a file): the machine's controllers and `SR_INPUT`.
- **Replay** (`SR_REPLAY=<file>`): read back from a recording. The run is the recorded run again, frame for
  frame. The number of controller ports comes from the recording.
- **Lockstep** (`SR_NET=host:<port>` on one machine, `SR_NET=join:<address>:<port>` on the other; `host:<address>:<port>`
  listens on one address only, e.g. `127.0.0.1` for two copies on one PC). Two players: the host is player 1,
  the one who joins player 2, each with its own first controller. Each frame a machine sends its player's buttons
  for frame N + D (`SR_NET_DELAY` on the host, default 4 frames) over UDP (resent until acknowledged) and steps frame
  N once it has both players' buttons for N. The first D frames are neutral for both. `SR_NET_TIMEOUT` (default
  10 s) without anything from the other machine ends the session.

Frames are counted in frame ends, from 1. (Game time, `ppc_detclock_steps()`, also moves on in idle ticks
without a frame end, so it is not a frame counter; a recording keeps it per frame as a check.)

**Recording file:** a 64-byte header (`SRINPUT1`, version 1, number of ports, flags (1 = an online session),
the build version), then per frame: the game step, the state checksum, and 8 bytes per port (buttons, main
stick, C stick, L/R). Little-endian. About 1 KB per second for one port.

**State checksum:** each frame end, the checksum of one 1 MB block of game memory, block (frame mod 28); 28
frames cover all of it at 1/28 of the cost (~0.1 ms a frame on PC). A recording stores it, so a replay checks
itself every frame (`[replay] frame N DIFFERS ...`, and a line at the end). Lockstep machines send each other
their last 8 checksums with every packet; a mismatch ends the session on both machines with a message on screen
("Desync: the two games no longer match (frame N). The online session has ended.") and in the log (the frame,
the memory block, both checksums). A desync is found within 28 frames of the memory changing. The checked
block is the frame number modulo 28 (1 MiB blocks from 0x80000000), so even a log that only says "found by the
other machine" names it. Since v0.13.8 each machine also keeps a hash of every 4 KiB page of the checked block:
on a desync it logs its 256 page hashes, and the desync message carries their low 16 bits (524 bytes; older builds
read only the first 12), so the machine told about it logs which pages differ from the sender ("N of 256 pages
differ ... 80xxx000"). `py -3 tools/compare_desync_logs.py <log A> <log B>` lists the differing pages from any
two players' logs. After a session
ends (desync, the other player left, connection lost) the game goes on alone with the other player's controller
neutral.

**Joining:** the host checks the joiner's protocol version and game build, and refuses with the reason on both
machines when they differ. Every machine plays on the generated online save (below), so there is no save to compare;
no card file is read or written during a session.

Testing: `SR_NET_TEST_DESYNC=<frame>` changes one byte of that machine's game memory at that frame (in the DOL's
code, which only the recompiled copy runs, so the game itself is unaffected), to see the desync check work. `tools/test_online_room.py --desync-at <frame> --desync-seat <n>` does it in a room
(3 players, seat 2 at frame 3000: both page tables differ only at 80010000-80010FFF; the third machine, told by
the host, logged "0 of 256 pages differ"). `--track <1-16>` votes for a track, `--user-rules` turns on hold to
boost, ring replenish and auto spin.

**Status (2026-10-30) [measured, PC]:**

- Record then replay, the determinism route (menus, 1P Metal City race with steering), 7,700 frames: every
  frame's full 28 MB checksum (`SR_RAMHASH`) equal between the recorded run and two replays (one with the GPU
  thread slowed 4x), and the replays' own checks all equal.
- Lockstep, two copies on one PC (host drives the menus as player 1, the joiner steers as player 2 during the
  race), delay 4: identical full-memory checksums on both for all 7,700 frames; both wrote byte-identical
  recordings; an offline replay of that recording matches the session frame for frame. Waiting for the other
  copy: ~0.01-0.6 ms a frame on average.
- Desync test (`SR_NET_TEST_DESYNC=3000` on the joiner): found at frame 3024 on the joiner, reported on both, the
  message shown on screen. Connection lost (joiner killed): the host waits, ends the session after the timeout,
  and goes on. A joiner with a different save: refused, with the reason on both (before the generated save; now
  there is no save check).
- PC recording replayed on the Switch (overclocked, `SR_REPLAY` in env.txt): all 7,700 frames' full-memory
  checksums equal to the PC's, the replay's own check equal on all 7,920 frames, no backstops. So PC = Switch still
  holds after the fix below, and a recording made on one machine plays on the other. Lockstep on the Switch
  (sockets) has not run yet.
- Found on the way, fixed: two runs could differ in game memory block 26 (thread stacks; nothing else) for 4-8
  frames during loading. Hand-overs at the marked wait loops (frame end, REL loader) were made by the retrace
  thread when the marks were set, but a mark stays set while its thread is switched out, so a hand-over could
  land just as the thread came back and left the loop; and at a loop the GPU's results were only handed over if
  the GPU thread had already finished, so where a token landed depended on the GPU thread's speed. Now the loop
  heads hand over themselves, on the game thread (patches.txt -> vi.c `vi_det_loop_point`), after waiting for the
  GPU to finish its queued work. The rolling checksum would otherwise have reported false desyncs there.

The earlier two-player protocol ended here. The four-player candidate uses host input bundles. See
[the four-player notes](notes/online-beta.md#four-player-pc-candidate).

## Phase 3 (in progress)

**Own view.** In a two-player race the game draws a split screen (player 1 on top, player 2 below, each a
640x240 view). Every machine must keep computing exactly the same game, so the game still draws both views; only
what is shown changes: gx_render.c notes when a frame drew 3D into both halves (a full-width, half-height viewport
with a perspective projection) and marks the frame's XFB copy, and the backends (render_gl.c, render_deko.c) show
only this machine's player's half, scaled the same both ways (a wide picture with bars above and below; on a 16:9
screen with the widescreen setting, a 32:9 picture). Menus and other screens are shown whole. `SR_VIEW=<1|2>` forces
one player's view, also offline. Limits: the track map, drawn across the split line, is cut in half; the picture
has the split view's resolution; the other player's view still costs its drawing time.

**Own view, full screen (2026-11-14, replaces the half picture; user picked "more above/below").** gx_render.c
`ownview_frame` re-lays each finished split-screen frame before it is drawn (never game memory, so no desync risk):
this player's half viewports become the whole screen and the 3D sees twice as much height (projection y halved:
more sky and track above and below, same width); the other player's 3D and HUD draw nothing (empty scissor); the HUD
pieces of this player's half keep their size and move whole to the top or bottom of the screen (inner part of the
half to the other edge; a tall gauge and its column move together), the map (draws across the middle and the marks
on it) stays, player 1's timer is shown to both; the speed blur (one copy of the whole EFB, each player's overlay
showing its half) covers the screen with its picture coordinates stretched (texture matrix copy); copies of one half
take the whole screen. Works with both screen options (4:3, Fit to screen: the edge HUD moves sideways on top).
`SR_OWNVIEW=0` old half picture, `2` zoomed with the sides cut (not used), `SR_OVLOG=<frame>` logs the 2D draws'
moves. Checked [confirmed, PC frames, offline `SR_VIEW`]: Metal City 2P route frames 6500-8000, both players, 4:3
and Fit 16:9. Not checked: other tracks, 3-4P, Switch/phones, a played session; far objects at the new top and
bottom edges may be missing (the game culls to its own view; none seen).

The separate local split-HUD pass (2026-11-18) runs only when no own-view player is selected. It reuses bounding
boxes but does not apply own-view cropping/hiding/camera expansion. Original 4:3 also bypasses it. See
[local HUD validation](notes/riders-plus-local-hud.md); offline `SR_VIEW=1/2` checks are distinct from a live peer test.

**Two-player race route** (test scripts, not in the repository): from boot on the online save, both players pick
characters at Player Entry (player 2 presses A on its box), START, and both steer (main stick held forward, left and
right, A) through Metal City. In lockstep each copy gets its own player's part of the script.

**Status (2026-10-30) [measured]:**
- Generated save: two copies in lockstep on one PC, no card shared, 7,700 frames identical (full SR_RAMHASH), and
  the 2P race route 8,400 frames identical (about 2,400 race frames with both players steering), byte-identical
  recordings; an offline replay of the session identical. The Switch replaying the PC's menus-only session
  recording: all 7,700 frames identical to the PC.
- **PC against Switch, 2P race: not identical (a cross-play blocker, phase 4).** Replaying the PC's 2P race
  recording on the Switch, 13 of the 8,400 frames differ (frames 6918-7103, memory blocks 3 and 26; equal again
  afterwards). The only difference is the **sign of a NaN** the game stores (at 8036DEA0, 8036DEB8 and in a REL
  structure at 81A1780C/81A17824): when a float operation creates a NaN (0/0, inf-inf), x86 gives 0xFFC00000 /
  0xFFF8000000000000 and ARM (like the GameCube's CPU) the positive 0x7FC00000 / 0x7FF8000000000000. PC-PC and
  Switch-Switch are unaffected. Fixing it at the float stores does not work: the game also keeps real
  0xFFF8000000000000 doubles as data (138 words at that frame, the same on both machines), which a store-side fix
  changed. The fix has to be where a NaN is made: on x86, after an arithmetic operation whose result is a NaN while
  no input was, use the positive NaN (inside fnmadd/fnmsub before their negation; ppc_fres/ppc_frsqrte inside their
  helpers), through a macro that is empty on ARM so the Switch pays nothing, and without breaking the recompiler's
  passes that pattern-match these expressions (singleflow, single-precision floats).
- **First session between two machines** (Switch hosting on the LAN, the PC joining as player 2, the 2P race route,
  delay 4): the Switch's socket code works; all 28 MB of game memory identical on both machines on every frame up to
  6917 (menus, loading, ~1,000 race frames with both players steering); at frame 6919 the Switch found the NaN-sign
  difference above, both machines ended the session with the desync message and went on alone. The Switch showed
  only player 1's view. The PC waited up to ~21 ms a frame for the Switch (full-memory hashing slows the Switch to
  ~29 fps in this test).
- Open: in that session one PC frame stalled 585 ms in the game thread (not in the network wait) and the
  host-clock alarm backstop fired; it changed nothing that time, but in a session a host-clock fallback should
  never decide anything (consider turning those backstops off in sessions: a stall then only slows the game).
- Open (2026-11-06): the **camera aspect is part of the game state**: 4:3 vs 16:9, and even 16:9 vs a 0.1%
  different aspect, give different RAM from the race start on (docs/notes/ultrawide-fov.md "Determinism"). Every
  machine in a session must use the same camera aspect (e.g. the session fixes it and each side shows it with
  bars, or the wide EFB at that aspect). FOV and HUD stretch are render-only (RAM identical).
- Next: PC-PC on two PCs and Switch-Switch (the user has a laptop and two more Switches), then the NaN fix for
  cross-play (phase 4).

**2026-11-06 (implemented, released in v0.5.0, not yet tested between machines):**
- Camera aspect: the host's k goes in the welcome message (protocol 3) and recordings (header bytes 20-23);
  the joiner and replays use it (`settings_fix_wide_k`); the menu says the shape is fixed for the session.
- Backstops: during a session (`netplay_in_session`) the sched.c alarm backstop and the vi.c retrace backstop
  never act on the host clock; they log `[det] ... backstop skipped (online session)` instead.
- NaN sign (phase 4): tools/recomp/ppc2c.py wraps the recompiled float arithmetic (add, sub, mul, div, sqrt,
  madd/msub forms, paired singles) in `ppc_nan2`/`ppc_nan3` (ppc.h): on x86 a NaN result from non-NaN inputs
  becomes +NaN (0x7FF8000000000000), before the negation of fnmadd/fnmsub; on ARM they are empty macros.
  fres/frsqrte already return explicit positive NaNs. PC perf test unchanged (game 1.6 ms/step). Unproven:
  a PC recording of the 2P race route replayed on ARM (Eden or Switch) frame-identical through frames 6918-7103.
- The 2P race route script must be rebuilt (old scratchpad lost): online save, `SR_PADS=2`; note SR_SHOTSTEP
  names files `shot_<step+1>.png`.

**2026-11-07 [measured]:**
- Route: `tools/net_route_2p.py` (`p1`; `p2` with the `2.` prefix for offline SR_PADS=2; `p2local` for the joining
  copy; `both`). Offline recording: `SR_DETCLOCK=1 SR_ONLINE_SAVE=1 SR_PADS=2 SR_RECORD=...`. The race is 3 laps
  (choosing 1 lap in Track Select's "Rule Settings" is still to do).
- **x86 vs ARM:** the PC's recording replayed on the Switch: full RAM equal on all 7300 hashed frames, including the
  race frames where the NaN sign differed before (the phase 4 NaN fix works here). After the disc-read backstop fix
  (vi.c, di.c) the replay's checksums match on all 23847 frames (menus, 3-lap race, results).
- **Lockstep, two copies on one PC over localhost:** 35,400 frames, every checksum equal, full RAM equal for 8400.
- Next: PC-PC on two PCs over the LAN (laptop), Switch-Switch, PC-Switch with this build; player docs (how to
  host/join, UDP port 7777, firewall).

**2026-11-14 [measured]: PC-PC over the LAN** (desktop host, wired; gaming laptop joining; build 719394c with Riders
Plus on; the 2P race route `tools/net_route_2p.py` p1 / p2local, delay 4): 20,726 frames (menus, Metal City race,
results), every rolling checksum equal on both (20,725 compared; whole RAM covered every 28 frames), the
recordings byte-identical up to where the host closed, no backstop used, both 59-60 fps. Waiting for the other
machine: host 1.3-1.5 ms a frame (14 ms in the first 600 frames while the laptop booted), laptop ~0.01 ms. Closing
the host first ended the session on the laptop with "the other player left". Next: Switch-Switch, PC-Switch,
phones (notes/online-research.md steps 2-3).


**2026-11-15 [measured]: PC-Switch over the LAN, cross-play** (build 2a522a4 on both; Switch OLED hosting from its
HOME tile with `SR_NET=host:7777` and `tools/net_route_2p.py online-p1` in env.txt, Wi-Fi; this PC joining with
`online-p2local`, wired; delay 4; online rules): 15,000 frames (boot, main menu at 780, Track Select, Player Entry,
Metal City race into lap 2), **every rolling checksum equal on both** (x86 against ARM, so the NaN-sign fix holds in
a live session), no backstop used. PC 59.9-60 fps, waiting 0.03-0.8 ms a frame for the Switch (4.7-4.9 ms around
frames 3600-4800: race loading on the Switch). Switch (its settings: 1.5x resolution, Fit to screen, FOV 115 %;
clocks not in the log): 100 of 127 fps samples at 59-60, 22 at 55-59, 5 below 55 (lowest 52.6); in a session
the whole game slows with the slower machine, the PC waited instead of desyncing. The host refused a joiner one
commit apart ("a different game build"): both sides must be the same build. Closing the PC left the Switch at
"waiting for the other player". Next: Switch-Switch (two consoles), phones (INTERNET permission added 2a522a4).

**2026-11-15 [measured]: Switch-Switch over Wi-Fi** (build 2a522a4 on both; OLED hosting, the second console
(10.0.0.18, switch-remote-2) joining with `online-p2local` in env.txt; both started from their HOME tiles; delay 4):
15,000 frames (menus, Metal City race into lap 2), **every rolling checksum equal on both**; at 2'59" in the race
both screens showed the same race time, each its own racer (own view full screen). Speed: the session runs at the
slower console's pace; the second console's sys-clk profile for this title is handheld CPU 1224 / GPU 460 / MEM
1600 (near stock; mode handheld per its screenshot), the OLED waited 2-5 ms a frame for it: both logs 42-60 fps,
about 45 % of samples at 59-60, 29 % below 55 (lowest 42.4). Wi-Fi itself was not the limit (the joiner waited
under 1 ms). So online: proven PC-PC, PC-Switch, Switch-Switch on today's build. Next: phones, the lobby server,
and a frame-rate answer for slow consoles in a session (e.g. both machines in the game's 30 fps mode).

**2026-11-15 [measured, PC]: the game's 30 fps mode is game state.** Same 2P route, same inputs, offline det mode
(`SR_DETCLOCK=1 SR_ONLINE_SAVE=1 SR_ONLINE_RULES=1 SR_PADS=2`), once drawn every step and once with
`SR_DET_SKIP=1` (the game's own 30 fps mode on every frame, frame_pacing.c; 29.7 fps drawn): RAM dumps at steps
4000/6000/8000/10000 differ in most MB blocks (1-3, 10-15), the two racers' structs (0x81A0D740, 0x1080 each) in
11-215 words, and by step 10000 racer 1's speed (81A0E1EC) differs (0.651 vs 0.721). So draw skipping changes the
race: one machine can not draw at 30 while another draws at 60, and a late joiner's catch-up can not skip drawing.
Caveat: the switch was on from boot (loading screens too); a switch only mid-race was not tested. What stays
possible: a session-wide switch to the game's 30 fps mode at the same agreed frame on every machine (decided by the
host, carried in the lockstep stream), and every picture-only setting per player (resolution, FOV, HUD placement,
bloom, colour, sharpness, PC in-between pictures).

**History of shared screen shape (Online Beta.4, NET_COMPAT 4).** The camera aspect is game state. The joiner offers
its screen shape in HELLO (bytes 4–7), and the host sends the narrower of the two in WELCOME (bytes 8–11).
The room uses that shape for both the game camera and the rendered picture. Each window fits the picture
with bars as needed, including after a resize. Older recordings still use their stored camera aspect and
can show a narrower picture through `GX_XR_ASPECT`. See [Online Beta test notes](notes/online-beta.md#beta4-pc-test).

## Lobby design (agreed with the user 2026-11-15; not implemented)

Research (lobbies of Slippi, Fightcade, RetroArch, Dolphin, sm64coopdx, Mario Kart 8 Deluxe / Wiimmfi, Smash
Ultimate's arenas): room codes are the most helpful single feature, a public room list works only with enough
players (Discord as the meeting place), host-set rules shown before joining beat preference matchmaking, a relay
fallback makes it "just work", no accounts. Agreed design: 6-character room codes, a short public room list, the
host's rules on the room card, hole punching first + relay fallback (notes/online-research.md), no accounts.
- Where: an **Online** tab in the in-game overlay on every platform (Switch / phone system keyboard for codes,
  typed names, never the console or phone account name) and in the PC launcher.
- Joining: no save states are possible (every guest thread is a host thread, sched.c), so a joiner's game restarts
  into the room (Switch: the NRO relaunches itself; Android: the activity; PC: the exe), replays the room's input
  history at full speed with no picture or sound ("catch-up"), then its controller plugs in at an agreed frame
  (deterministic hot-plug through the lockstep stream).
- Join windows: while the host is on stage / character select of a new room (seconds of catch-up); late join into
  an open slot at character select between races (catch-up of the whole session: fine on PC, slow on Switch/phones:
  the room then restarts at the next stage select so the history is short; standings reset, so no late join in
  WGP); no joining during a race (waiting players could watch through the same catch-up).
- Catch-up can not skip drawing (the 30 fps mode is game state, entry above).

## Online rules (2026-11-14, user: "similar rules to Mario Kart")

netplay.c `online_rules`, on the controllers of each next frame, on every machine alike (it reads only game
memory, identical everywhere at that point; recordings carry header flag 8 and replay as recorded):
- menus: only player 1 (the host) is heard, except at Player Entry, where each player picks; a player who has not
  joined there cannot press B (it would take everyone back to Track Select); un-picking with B still works;
- races: START is ignored until the race is finished (no pause).
`SR_ONLINE_RULES=1` applies them offline (tests). Checked [confirmed, PC, offline 2P route]: player 2's A on
Track Select and B at Player Entry ignored, the race starts with both. The no-pause rule is not proven: a scripted
START in a Free Race did not pause even without the rules (user to check by hand).
- start: the session opens at the main menu (Mode Select, screen 0x0F: Normal Race, Story, Tag, Survival, Shop) by
  itself: until it is first reached the game presses for player 1 (START every 20 frames before the menus, then A:
  the online save's NEW GAME screens and the title), the same presses on every machine; frame ~780 (13 s). (First
  version stopped at Track Select; the user asked for the main menu so the other 2-4 player modes are reachable.)
- at Player Entry only player 1's START starts the race; after the race is finished (results, end-of-race menu) only
  player 1 is heard.
- the same character for several players: Player Entry's task (update fn 8193D3AC, work = menu work + 0x80) marks a
  picked character in a byte table at its work + 0x20 + character (store 8193DF8C) and its cursor skips marked ones
  (8193DE9C); online_rules clears the table every frame. Checked [confirmed, PC offline 2P route]: both Sonic on the
  Blue Star, the race runs (same model file for both), 1P/2P labels as usual.
- not yet: the other modes' character selects (Tag, Survival) may be other screens than 0x18, where a joiner is not
  heard yet; each player hearing only their own racer.
- HUD: whenever the session's (host's) camera is wide, every machine puts the race HUD at the screen edges, whatever
  its own screen setting (a joiner set to 4:3 kept it in the middle).
Checked [confirmed, two machines, 2026-11-14]: PC host + laptop joiner (scripted by the laptop's Claude session over
the LAN, `tools/net_route_2p.py online-p1` / `online-p2local`): Track Select at frame 941 on both, the 2P race,
8,966 checksums all equal, the joiner's recording byte-identical to the host's first 214,624 bytes, 60 fps.
Planned (user): each player hears only their own racer in races.

## Lobby in the Windows launcher (2026-11-14)

The launcher's **Online** page (launcher/lobby.cpp, page_online in launcher.cpp): the player types a name (kept in
saves\online.ini; no default, the Windows account name is often a real name); **Host a lobby** shows a join code;
other launchers on the network list the lobby (or type the code) and **Join**; everyone sees the players' names;
the host's **Start race** makes every launcher start the game with `SR_NET` (host:7777 / join:<host>:7777),
`SR_NET_NAME` and `SR_NET_PEER` (the other player's name, shown in the game's waiting banners and logged).

- UDP, a thread: the host's lobby socket 7778, announcements broadcast to 7779 every second (every adapter's
  broadcast address, 255.255.255.255 and 127.0.0.1); JOIN / LIST / REFUSE / PING / LEAVE / START messages (lobby.cpp
  header). Players are dropped after 6 s without a word. Two players (the game's sessions); a third is refused ("The
  lobby is full"), incompatible online versions too (shared NET_COMPAT); names are made unique ("Name (2)").
- Join code: the host's local IPv4 in 7 characters (`ABC-DEFG`, no 0 O 1 I), so it works on the same network; over
  the internet only with UDP 7777-7778 forwarded. The lobby server with real codes (notes/online-research.md) replaces
  this later.
- Tested [confirmed, PC]: a console driver of lobby.cpp, two copies on one PC: found on the network list, joined by
  list and by code, duplicate name "(2)", third player refused, START reaches the player with the host's address.
  Launcher pictures of the page. Not tested yet: two launchers on two PCs starting a race (user's LAN test).

## Save data for online races (decided, 2026-10-30)

The game reads its memory card at boot (settings, unlocks, records), so every machine must start from the same
save or the games differ from the first frames.

Rule: **online sessions use a generated save with everything unlocked, the same on every machine.**

- Everything is unlocked: all characters, all boards and gear, all tracks.
- It is built in memory, never shipped as a file (a save made by the game is game-derived data, which this
  project does not distribute). Each machine starts from a fresh, empty memory card made in code (fixed contents
  under `SR_DETCLOCK`), and once the game has loaded its save data into memory, every unlock flag is set in memory
  at the same frame on all machines.
- Nothing is written to anyone's card. Leaving online play boots normally with the player's own save, untouched.
- Settings stored in the save are the game's defaults online.

Because every machine uses the same generated save, the host no longer compares memory cards when a player joins.

**How it is done** (netplay.c `online_unlock`, exi.c `exi_init(NULL)`): with `SR_NET` (or `SR_ONLINE_SAVE=1`, to
record a run on it offline; a replay of such a recording uses it again), slot A holds a freshly formatted card in
memory and `SR_CARD` / the player's card file is not opened. The game then shows its NEW GAME file screen and asks
whether to create game data; answering Yes creates the save on that in-memory card. At every frame end, before the
state checksum, the unlock flags are set in the game's save data (a struct at `81AAD000`): all 16 tracks, characters
0-16, bit 0 of every gear flag in the game's gear table, and one more course flag. The game reads these flags as
"equal to 1" (or bit 0 for gear), so setting them every frame is harmless, and it also covers the game resetting its
save data on the NEW GAME path. Every machine sets the same bytes at the same frames, so the games stay identical.
The flags and how they were found: HISTORY.md (2026-10-30, unlock flags); addresses in notes/game-addresses.md.

Alternatives considered: the host's card sent to every joiner, in memory only (everyone would race with the host's
unlocks and settings, and it needs a 512 KB transfer); requiring the same save on every machine (impractical outside
tests); shipping an unlocked save file (a file made by the game).
