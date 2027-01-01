# Computer racers: how they drive, and the levels Hard / Expert

Measured and written 2026-12-30 (PC, `tools/test_cpu_racers.py`). Code: `runtime/src/cpu_racers.c`, the last block of
`config/GXEE8P/patches.txt`. Legend: **[confirmed]** = measured in races or read and measured; **[likely]** = read in the
game's code only; **[uncertain]** = a guess.

## The original driver

- **Entry.** The racer step fn 81815C2C calls through a table of two (819E8430) by the CPU flag +0xBC: 0 = fn 818A673C, the pad;
  1 = fn 8189F498, the driver. +0xBD = 1: a computer racer since the start (+0xBC also turns 1 for a player over the line). [confirmed]
- **The driver** writes what a pad would: button bits +0xA28, stick +0xA38 (x) / +0xA39 (y), brake +0xA3A. One routine per
  racer state (+0x1034), table 819C7684: riding fn 818A40B8, jump 818A3CCC, trick 818A2A84 / 818A2948, spin section 818A382C,
  rail 818A33F8, flight 818A2B94, start line 818A54E4, off the line 818A58A0, on foot 818A1240.
- **The way** is a graph in the track's own data: object +0x820, points at +0x08 (x, y, z), nodes at +0x0C (0x30 bytes each):
  +0x02 point, +0x04 who may use it (0 all, n = bit n-1 of the racer's ability word +0xBD0: 1 grind, 2 fly, 3 power; 4 = a bit no
  racer had in our races), +0x06 flags (0x1 bend, 0x2 / 0x4 drift hints, 0x10 trick ramp, 0x80 snap to the line, 0x800 / 0x1000 flight,
  0x100 jump, 0x200 tornado mark), +0x0C a speed limit in km/h, +0x14 / +0x18 which trick, +0x2C priority (the **lowest** number wins),
  +0x2D weight for a roll of the dice between equals. The racer's place in it: +0x836 now, +0x838 before, +0x83A.. the next four.
  Metal City 102 nodes, Splash Canyon 128, track 4 224; tornado marks (0x200) on none of the three. [confirmed]
- **Shortcuts:** nothing prefers one. A type's node usually has the same priority as the common way, so it is a roll by weight. [confirmed]
- **Boosts.** Two rules set the boost bits 0x2400:
  1. *Straight* (fn 818A1DD0): after 3 s, no bend next, the next points within 6 degrees and more than 20 units away, slower than
     110 km/h, at most once (count +0x849; meant per lap, but its reset at the line compares the new lap with itself [likely]). **It never fires:** the angle is taken with heights that were never filled in (stack
     left-overs), 0 of 73,000 checks passed. [confirmed on the port; likely on the console, the same instructions]
  2. *Attack* (fn 818A1978): after 30 s, once a second, a racer close in front: a 10 % chance.
- **Tornadoes: never.** Button bit 0x8000 (L + R; fn 8186E3A0, price level block +0x2C) is set only by a roll at a path point with flag 0x200, and that chance
  (row +0x14) is 0 % in every row but Battle Stage's (10 %). [confirmed] (An earlier version of this note called these "boost marks": wrong.)
- **Air: free.** The driver ends by filling the tank, every step (8189F8F0). Every racer's air was 100 % in every race. [confirmed]
- **Speed help by the gap** (fn 818A4B98, +0x7F8 added to the top speed, 1.5 km/h a step): more than 1 s behind its target gap
  to the player +40 to +70 km/h, more than 1 s ahead **-30 to -70 km/h**. A leading computer racer rode with a top speed of 112
  instead of 162 km/h. [confirmed]
- **13 rows of skill** (819D1CCC, 0x28 bytes; missions, Tag Mode and Survival have their own): row = 5 + order (+0x84B, a random
  order of the computer racers) - level (+0x847). Lower = better: how far a jump is charged (chances for grades 0-3, the rest
  4 = full), the pause between stick spins (10 to 50 steps), the pace of the start. Free Race runs level 0 = rows 5-12, so rows 0-4
  are never seen there. [confirmed for Free Race; other modes not logged]
- **Tricks:** the turn is random; a fuller charge gives S / SS more often (grade 4 up to SS, grade 1 mostly A).
- **Numbers:** a racer whose CPU flag is set gets one fixed set (fn 818F2008): top speed 162 km/h at every level, boost 230, air 100 / 150 /
  200 thousand, 25,000 a boost at level 1, whatever its character and gear. Gear still counts for its route abilities (gear record +0x20) and its
  use and gain of air. [confirmed]
- **Gear:** always the first in the list, the character's own. Player Entry calls the picker fn 81941560 with "next" (8193F558). [confirmed]

## The option "Computer racers" (the game's own CPU Difficulty button, not in F1 since the evening of 2026-12-30: the user's wish; settings.ini `cpu_level` 0 / 1 / 2 / 3; Original by default)

Free Race, World Grand Prix and Story races. Tag Mode, Survival and missions keep their own drivers. Everything is read from the loaded
game (path, gear list, levels); no track or gear is named, except that the Chaos Emerald is never handed out.

| | Hard | Expert |
|---|---|---|
| Straight boosts (angle computed properly) | within ~10 degrees, 60 km/h below boost speed, keeps 25 % air | ~14 degrees, 30 km/h, keeps 15 % |
| Air | real: paid and earned like a player's, and it can run out: on foot, like a player | same |
| Speed by level | a player's formula: character, gear and rings (`cpu_racer_levels`, fn 818F2008) | same |
| Air pits | below 8 % of the tank, or on foot | below 14 % |
| Tornadoes | for a player, the next in the order or two rivals at once | same |
| Skill rows (charge, spins, start) | 3-6 | 0 for all |
| Forks | a node of the racer's type first | same |
| Ahead of the player | no slowing down | same |
| Behind | 80 % of the game's speed help | the game's, no more |
| Gear (not in Story) | the game's random pick among the save's gears; a character that may ride added gear (Running Gear, gear/<Name>/) gets one for half of the rolls | same |

- **In the game's menus** (user, 2026-12-30; cpu_menu.c, gx_cpu_menu.h): "CPU Difficulty" under Rule Settings on Track Select (task fn 81938DC4: state 3 Free Race,
  state 8 World Grand Prix) and as a third row of the Story menu (screen 0x11). A or Right goes on, Left goes back; saved like the option. Built from the
  screen's own pieces, so nothing is drawn while those are not there. Not in a room, a recording, Time Attack, Tag Mode or Survival. `SR_CPUMENUDUMP=1` logs the pieces.
- **Unfair** (user, 2026-12-30: about 1:50 to 1:55 on Metal City against Expert's best 2:05) is Expert plus cheats: 48 km/h more top speed and 60 more boost than a player
  would have at the same level (until the evening of 2026-12-30 a flat 210 / 290 from the first second; the air is paid since then), any one rival is worth a tornado, the game's speed help (+70 km/h) at every gap, ahead too, 25 % a second for an attack. The table below has its times; the ones here are with a full tank at every step. A higher own top speed alone made them slower
  in bends (260 slower than 240): with its help on, the game also steers them better (+0x7FC..0x808). Mean / best of seven, no other help: track 1 108.5 / 102.8 s,
  2 127.5 / 117.3, 4 146.1 / 134.5 (10 falls), 5 154.1 / 138.9.
- **Back on the road** (`cpu_racer_back_on_road`, 8189F640, not in Original): a racer who falls out of a flight is put back on the road, but still aims for the
  flight's points and rides off the edge for good (Sand Ruins, point 89: 125 falls). He now takes the nearest point of the common road ahead. Original's
  driver has the same code: perhaps the players' "CPU racers stuck, Sand Ruins" [likely].
- **Every log** has `[race]` lines: the level, and laps, time and place of each racer at the line.
- **No boost** when a flight starts within the next points: at 228 km/h a fly racer shot past its path, fell, came back in front of the
  ramp and did it again (21 times, 100 s). Original's speed help could do the same (perhaps the reported stuck racers) [uncertain].
- **Levels like a player's** (user, 2026-12-30: "they boost at max speed right out the gate"): the fixed set of fn 818F2008 gave 162 / 230 km/h from the first second on any gear.
  Hard, Expert and Unfair go through the player's branch of the same function: on the default gear a boost of 200, 230 from 30 rings, 250 from 60; tank, price and gear traits as a player's.
- **Tornadoes** (`tornado_worth`, user: logical, not random, and paid for): the whirl stands where the racer is, so one is left only for a rival 10 to 60 units back
  whose way passes within 3 units of that spot, who gets there in 0.4 to 1.8 s and is not slower. Not in the first 10 s, not without the air for it **and** a boost, 10 s
  between two. A racer who is caught is in state 23 (about 1.3 s, 200 -> 50 km/h). Caught the rival they were meant for: Expert 19 of 32, Hard 9 of 22,
  Unfair 3 of 11; at any other moment the same rivals are caught in 3 % of cases. [confirmed, PC]
- **Air pits** (`pit_ahead`): tasks of kind 0x82A in the list at 8021C30C, work +0x00 place, +0x38 who is in it. The driver steers for the point at racer +0x7D8; for a racer
  low on air the pit's place goes there. The game lets him in by itself (fn 8188CEE4) and its driver pumps; its tapping of the button is held back until the tank is 90 % full.
  Gears that may not use pits (gear record +0x60 bit 0x4000, racer +0x9D4) get no detour, and if they earn no air from tricks either, they are not handed out: such a
  racer would run on foot to the end. Racers on a gear without air from tricks look for a pit 25 points of the tank earlier.
- **Off a wall** (`turn_back`): with real air a racer sometimes came to a ramp from its side and pushed against it for up to 36 s. Below 45 km/h his next point
  becomes a common one farther back (20 units or more), so he takes the ramp from the front. Worst case after that: 12 s.
- **After a fall** the racer drives as in Original until the next line (mark and lap in +0x849), so our rules cannot repeat a fall.
- **No state outside the game's memory**, no maths library.

- **Added gear** (user, 2026-12-30; `cpu_racer_gear_roll`, 81941618): the same rider check as for players, so a room where not everybody has a gear leaves it
  out. Models, own run, boost effect and the Running Gear's attack that passes through work for a computer racer [confirmed, PC: Sonic on gear 41, Shadow on
  Black Shot]. Not for them: holding a boost, the boost's own sounds and view (players only). `SR_CPU_ADDEDGEAR=1` (tests): always an added one.

## Unfair, the second look (2026-12-31, after v0.16.8 / v0.16.9)

A player won all 16 tracks on Unfair (fly type, default gear), by 0.3 to 33 s, and named what he saw. Raced on all 16 tracks here for the first time (`--tracks 1,...,16 --jobs 15`):

- **One stage's driver holds the "pay for a boost" button all race long** (bit 0x2000 of +0xA28 without the boost button 0x400; the price is booked every step it is set, fn 8186E3A0). With paid air
  the tank was empty after two steps and every racer ran the race on foot (Babylon Guardian). Now paid once and only with a boost (`cpu_racer_air`; +0xA2C = the buttons of the step before). [confirmed]
- **A flight entered too slowly ends in a fall, and the racer is put down 1.6 s before the same flight:** 75 falls by one racer in one race (track 11; he came on foot). A fallen racer now boosts for that run-up. [confirmed]
- **Bends:** the path has no speeds for them (track 9: none at all) and the game's racers never rode above 232 km/h; ours left U-turns at 280 to 300. `bend()`: a turn of more than 60 degrees
  within about a second, down to 240 km/h, 1.5 % a step. Falls on track 9: 10 -> 1.
- **A fall leaves a mark in the track's own path** (`slower_here`): the point's speed field +0x0C gets 170.5 km/h, 20 less for each further fall, down to 90.5; `bend()` brakes for it. The half says it is ours:
  near such a point (`fell_here`) these racers also use the game's own driver row (jump charge) and do not boost. A fully charged jump on track 3 landed them on a ledge the path does not
  know, 6 of 7 racers, every lap. Falls of Unfair on 15 tracks: 133 -> 82 (Original: 30).
- **Unfair again has a full tank at every step** (user), **gets a ring every 30 steps** up to 100 (200 with Riders Rebuilt's levels 4 and 5; on some tracks its racers stayed at level 1 all race), and
  60 / 75 km/h on top of a player's top and boost speed. More than that (85 / 105) changed nothing: they are no longer short of speed but of clean laps.
- Tried and dropped: braking earlier and for 45 degrees (no fewer falls, slower); top speed at once after a fall (41 falls on one track); a floor for the speed in a flight (the racer then circles for 40 s:
  two flights, tracks 7 and 14, are lost by the game's own driver, Original too).
- **Best racer against that player's time** (one race each, player far ahead as he was): faster on tracks 1, 2, 6, 7, 9 and 12 (by 2 to 22 s), within 5 s on 4, 5, 10 and 11, behind on 3 (14 s), 8 (7),
  13 (21: sand), 14 (9), 16 (7). Before: behind on all 16. Track 15 never ends in the test (nobody fights the guardian), Original neither; there only "nobody on foot" was checked.
- Hard and Expert in a close race, all tracks: every racer finished; means of Expert 150 to 213 s, of Hard 154 to 216 s, almost the same.
- **State-sync rooms: `bend()`, the marks and the careful driving are off** (`netplay_state_sync_race`). With them a joiner crashed in about half of the rooms near the end of a race: the game's task
  runner fn 800E2A78 came back from a task with r31 overwritten (always 0xBC8898AA). It needed the marks and the careful rule together; guarding the joiner's writes did not cure it and the cause
  was not found [uncertain]. Off: 12 of 12 rooms clean, Expert 3 of 3, the release before 12 of 12.
- **Released together with a new online number:** a room of the old way (in step) between this and v0.16.9 would run apart on Hard, Expert and Unfair.
- Tested: Original equal to v0.16.9 in all memory for 8,200 to 8,500 steps on tracks 1, 2, 4, 5, 15; an in-step room on Unfair 5,400 checksums equal with a mark set on both. PC, scripted only.

## Before a release: every track, every level, against v0.16.9 (2027-01-01)

15 tracks x Hard / Expert / Unfair, seven computer racers each (track 15 never ends in the test). [confirmed, PC, scripted, one race a cell]

| | finished | falls | on foot, all racers | sum of the 15 mean times |
|---|---|---|---|---|
| Hard, v0.16.9 | 104 of 105 | 90 | 478 s | 2778 s |
| Hard, now | 105 | 55 | 407 s | 2760 s |
| Expert, v0.16.9 | 104 | 97 | 647 s | 2701 s |
| Expert, now | 105 | 67 | 731 s | 2741 s |
| Unfair, v0.16.9 | 104 | 81 | 380 s | 2339 s |
| Unfair, now | 105 | 86 | 0 s | 2253 s |

- **A flight that never ends** (`cpu_racer_hung`, patch at 8189F498; v0.16.9 has it): the racer leaves the flight's way, his speed sinks to the game's floor of 40 km/h, he neither flies on nor falls (seen at
  229 / 440 / 724 on track 13, far outside it). A speed of our own (200, then 0) changed nothing, the game's falling state (7) neither. After 900 steps in one flight the hook calls the game's state routine
  fn 818D1AAC with state 3: put back on the road as after a fall. One such rescue in 45 races.
- **The run-up boost after a fall never fired:** it waited for the boost's time left (+0x8AC) to be 0, and that stands still after a fall (109 for the rest of the race). The same test kept most copied
  boosts of the learned laps from starting. Both use the boost button (0x400) alone now.
- **From a review of the whole change by a second reader:** Unfair had lost `turn_back` (it sat behind the pit test); a racer leaving the learned line in a jump kept the line's aim; a lap of 150 s or more
  has no line (it would not close); a fall could put a track's own speed under the floor of 90.5; `bend()` took the level part of the heading for its length (brakes on slopes). All changed.
  It found no way for Original to change and no source of a desync.
- Left: one Expert racer fell four times at Babylon Garden's U-turn (point 56, the game's own racers fall there too) and finished last.
- Original equal to v0.16.9 in all memory, 9,000 steps on tracks 1, 2, 4, 5 and 15, while laps were learned. In-step rooms on Hard, Expert and Unfair: 7,800 checksums equal each. State-sync rooms: 4 of 4
  clean on each level.

## Unfair's racers do not fall (user, 2027-01-01; `cpu_racer_saved`)

A tester's log (19 races on Unfair, all won by 2 to 8 s) showed the computer racers losing most of their time in lap 1; our own logs showed why:
falls, 17 in one Sky Road race, 9 of them in lap 1, about 7 s each, at the same few spots (a ramp before a flight, a side branch, the road after an
air pit). The user's idea: make them immune.

- **How:** the game's state setter fn 818D1AAC is hooked at its entry (patches.txt). Asked for state 3 ("fell, put him back") for an Unfair computer
  racer, it is left out and the racer is set on the next point of the common road ahead (of `R_NODE` and the four after it: not a point only a type
  may use, not a flight's; 1.5 above it), at 170 km/h at most. He lands in 0.1 to 0.3 s; landing leaves him about 50 km/h, so the speed is given
  back once he rides (`g_saved`). At most once in 3 s a racer; with no usable point among the five, or a second fall within 3 s, the game's own
  fall runs, and then he comes back with the rings he had and 120 km/h at most (`keep[]` in `cpu_racer_step`; at 230 they flew off the same bend
  again: Babylon Garden 36 falls for 16).
- Gate: `Skill.rings` (Unfair only), a computer racer, `netplay_racer_is_ours`, lap >= 1. Hard, Expert and Original are untouched.
  `SR_CPU_NOSAVE=1` (tests) leaves the game's falls.
- **Measured** (PC, Unfair, 7 computer racers, one race a track, mean time / falls, without -> with): Sky Road 150.9 -> 130.4 s, 17 -> 5;
  Babylon Garden 183.8 -> 161.5, 16 -> 0; Digital Dimension 155.0 -> 145.0, 7 -> 1; Sand Ruins 154.1 -> 150.3 (156.0 with flights rescued too), 8 -> 1;
  Red Canyon 151.0 -> 144.9, 1 -> 0; Dark Desert 158.8 -> 146.6, 4 -> 2. The best racer's time hardly moves (he rarely fell); the field closes up.
  One race each: differences of a few seconds are noise. [tested: PC, scripted]
- **Checks:** Original equal in all memory for 9,000 steps on Sky Road against the build before; three state-sync rooms on Unfair clean (the host
  saved 2, 3 and 8 racers, same places on both); an in-step room 11,995 checksums equal, but no racer fell in it (Metal City), so a rescue inside
  an in-step room is not proven. It changes what Unfair's racers do in a room: a new online number with the release.
- **Tried first and dropped** (all measured, none helped): the field leaving a type's way alone after falls on it (Sky Road worse, 23 falls; the
  flights there start by the ramp, not by the route choice); fall marks kept from race to race in a file (falls unchanged, lap 1 slower);
  fly types keeping 170 km/h over a mark before a flight (no change); rings three times as fast (inside the noise); `bend=0` (30 falls).
- Not done: played by hand; Hard and Expert (left as they are on purpose); other devices.

## Learned laps (user, 2026-12-31; `learn_record`, `learned_pace`)

**Not in v0.16.10** (user's yes to the release, 2027-01-01): Unfair's `learn` and `line` are 0 and nothing is recorded, until a lap ridden by a player has been tried (one tester has an app with it). Tests: `SR_CPU_TUNE=learn=100,line=1`.

- **Recorded:** player 1's speed (the highest of the lap, km/h x 10) at the path point nearest to him, every step; a lap that beats the one on file replaces it: `saves/learned/track<nn>.txt`
  (text: track, number of points, a key over the points' places so that a changed track starts anew, lap time, one number a point; 0 = never near it). The lap at the line counts too (the game takes
  the racer over there). Free Race, World Grand Prix and Story; a lap needs a quarter of the points.
- **Used:** Unfair (`learn` 100 %): riding on the road between two points the player passed, a racer slower than the lap is brought up to it, 1 % and 1 km/h a step; not where a racer fell (marks), and
  `bend()` still brakes after it. Other levels: not (`SR_CPU_TUNE=learn=<%>` for tests).
- **Only this machine's, only offline** (`netplay_own_save`): not in a room or a recording. Recording writes nothing into the game: Original equal in all memory for 9,000 steps on tracks 1 and 5 while
  two laps were learned. A lap file on the host only: an in-step room 9,600 checksums equal, four state-sync rooms clean. [confirmed, PC]
- **Measured** with a lap of 29.17 s (track 1) and 37.47 s (track 2) taken from a fast computer racer (`SR_CPU_LEARN_FROM=1`): Expert with `learn=100`, mean of seven 159.6 -> 147.9 s and 159.9 -> 131.6 s,
  best 146.3 -> 132.4 and 152.3 -> 125.3; Unfair 107.0 -> 114.7 (four falls, chance) and 130.9 -> 120.2. They come nearer to the lap, not up to it: the pace is held on the road only, not in
  jumps, tricks or after falls. A player-style racer (`SR_CPU_LEARN_FROM=0`): laps of 55.48 and 50.02 s learned in one race.
- **The line, forks and boost points** (user, the same night; `learned_line`, Skill `line`, Unfair): the file (version 2; version 1 files are learned anew) also holds the player's place ten times a
  second, the nearest path point, whether he was riding on the road, and where a boost began (the boost's time left +0x8AC jumps up).
  - *Line:* a racer within 30 units of it steers for the spot the player reached 0.8 s later (the driver's aim +0x7D8), but only where the line does not run over the driver's own next point (15 units, the
    next three seconds): steering for near spots everywhere made them slower (track 1: 107 -> 113 s). So it acts on a cut bend or a way of the player's own. Not through spots in the air, on a rail
    or in a flight, not over points this racer's type may not use, not where a racer fell. The driver's point of the path is moved along when it lies behind him.
  - *Forks:* at a fork of the common road the way the lap passed gets priority 1, after the racer's own type's way (0). Put before it, the racers left their own shortcuts: 4 s slower on tracks 1 and 2.
  - *Boosts:* where the player began one, the racer begins one if he is riding, not boosting and (Hard, Expert) has the air.
  - *Measured,* three seeds, lap of a computer racer on file, Unfair, mean of seven: with all of it 106.9 / 122.5 / 155.8 s (tracks 1 / 2 / 5), pace only 108.9 / 120.7 / 157.8: no difference, as such a lap
    knows nothing the racers do not. A lap whose line was moved 20 units sideways on a straight: steered for 10 % of the road steps instead of 6 %, 117.2 s, 4 falls: they do follow it. Expert
    with `learn=100,line=1`: 74 boosts begun at the lap's places in four races.
  - Original equal in all memory for 9,000 steps on tracks 1 and 5 while lines were recorded; a version 2 file on the host only: in-step room 9,000 checksums equal, three state-sync rooms clean.
- **Not run:** a lap ridden by hand, so no real shortcut of a player has been copied yet; a second player's laps; devices other than the PC.

## Measured (PC, three laps, seven computer racers, mean time in seconds; tracks 1 / 2 / 4)

The game's AI drove player 1; the race ran on until all were over the line. `SR_CPU_TESTGAP` held the gap: player far ahead (help at full), close
(no help), far behind. One race per cell, so a few seconds are chance: characters and gears differ with the level.

**With a player's levels** (the version that counts; paid air, pits and tornadoes; close race, except Unfair: player 30 s ahead, its help is always on):

| | Original | Hard | Expert | Unfair |
|---|---|---|---|---|
| Mean of seven | 156.9 / 171.5 / 184.9 | 160.4 / 158.1 / 178.4 | 151.9 / 158.2 / 178.7 | 128.8 / 132.7 / 158.2 |
| Best | - | 155.8 / 149.6 / 167.3 | 141.8 / 150.3 / 166.5 | 115.9 / 122.9 / 150.8 |
| Falls | 1 / 0 / 8 | 0 / 0 / 7 | 1 / 0 / 8 | 1 / 0 / 4 |

Hard is slower than Original on track 1 now, and ties with Expert on track 4. One race per cell. Tornadoes: Hard 16 of 32 hit, Unfair 6 of 14, Expert 10 of 15.

**With paid air, pits and tornadoes** (speeds still the fixed set; close race, except Unfair: player 30 s ahead, its help is always on):

| | Original | Hard | Expert | Unfair |
|---|---|---|---|---|
| Mean of seven | 156.9 / 171.5 / 184.9 | 155.8 / 160.7 / 179.0 | 153.1 / 155.6 / 179.5 | 128.7 / 130.5 / 161.6 |
| Best | - | 147.8 / 149.5 / 161.3 | 145.7 / 144.6 / 167.3 | 112.4 / 123.1 / 150.2 |
| Falls | 1 / 0 / 8 | 1 / 1 / 9 | 2 / 0 / 8 | 2 / 0 / 13 |

Hard and Expert tie on track 4, and are closer to Original than before: paying for air costs them seconds.

**Before that** (the tank never below a floor, no pits, no tornadoes):

| | Original | Hard | Expert |
|---|---|---|---|
| Close race | 156.9 / 171.5 / 184.9 | 149.1 / 157.8 / 172.2 | 149.6 / 155.2 / 166.6 |
| Close, track 1, second start | 154.9 | 148.5 | 144.6 |
| Player far ahead | 147.8 / 152.9 / 163.9 | 133.6 / 141.2 / **165.7** | 130.6 / 140.0 / 152.4 |
| Player far behind | 178.7 / 191.5 / 196.9 | as close | as close |
| Boosts a lap (close) | 1.0 / 0.9 / 1.3 | 3.4 / 4.2 / 4.5 | 4.0 / 6.1 / 5.6 |
| Mean air (close) | 100 % | 40 / 53 / 69 % | 28 / 43 / 65 % |
| Rails + flights, all three (close) | 13 | 27 | 21 |
| First to last (close) | 13.6 / 8.9 / 18.3 | 15.6 / 21.9 / 10.9 | 17.1 / 23.2 / 13.6 |
| Falls (close) | 1 / 0 / 8 | 0 / 0 / 6 | 1 / 0 / 5 |

- Hard was not faster than Original on track 4 with the player far ahead (five falls), and ties with Expert on track 1 in one of two starts.
- **Tricks:** the charge decides the reward: 4 = 53,000 air on average, 3 and 2 = 50,000, 1 = 40,000, 0 = 20-30,000. Big jumps (states 8, 9) paid
  34-47,000 in Original and 50-51,000 on Expert (default gear); SS on track 2: 7 -> 17. The number of tricks did not change. The
  `ranks` of `[cpulog]` miss gears that scale the reward.
- Expert without any speed help was no better than Original with a leading player (152.6 / 152.4 / 173.7), so it keeps the game's.

## Original is unchanged

The checksums of all game memory at every step equal those of the build before (13a486d0): track 2 for 15,876 steps (almost the whole
race), tracks 1 and 4 for 9,000 (about the first minute). [confirmed, PC] Again after the paid air and tornadoes: 12,000 steps each on tracks 1, 2, 4 and 5 equal to f491c3fe, which had passed the same check. With the levels: the same four again, equal to 8cf463b1.

## Online: no new NET_COMPAT number

The host's level goes out in WELCOME (byte 81, bits 3-4) and into recordings (word 12, bits 17-18). A joiner says in HELLO (byte 80, bit 32) that it
knows the levels; if one does not, the room races on Original. Older hosts and recordings hold 0 there. [confirmed, two copies on one PC, private relay, host on Expert]

- in step (`SR_SS=0`): 6,000 checksums equal, the same gears;
- once more with paid air and tornadoes: Unfair in step (4,800 checksums equal), Expert on state sync (same tornadoes and pit stops on both);
- state sync: the same final places on both, back in the menus in step;
- with a copy of the build before as joiner: fell back to Original, 3,600 checksums equal;
- World Grand Prix (short race): same gears and places. Story race: 6,000 checksums equal, 5-8 boosts a lap.

**Not run:** played by hand, other devices, more than two players, a whole Grand Prix, tracks other than 1 / 2 / 4 / 5, split screen, added characters as
computer racers, a modified game image.
