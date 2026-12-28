# Running Gear Shadow: Chaos Control (runtime/src/chaos_shadow.c)

The user's idea (2026-12-05), built 2026-12-28. Implemented and tested by script on PC; not played by hand, not accepted.
Offline only: what a racer has is kept outside game memory, as with Sonic's abilities (gear_ability.c). Needs `SR_EMERALDS=1`.

- Taken on the gear card: A on Shadow's Shoes, RIGHT = "Chaos Abilities" with his green emerald (user, 2026-12-28), A. One entry for all of them.
- The Chaos bar is empty at GO. Time fills it (25 seconds alone), and every landed trick adds 10 to 34 % by its rank (racer +0x9FF, 0 to 6).
  Hits and drifting give nothing (user, 2026-12-28).
- Shown above the boost bar (gx_chaos_bar.h): his emerald, "CHAOS CONTROL", a thin green line over a red bar, the percentage.
- Full bar and Z on the road: about two seconds of riding ahead (90 to 160 units, nearer where the road asks for it) along the course.
  Rivals within 7 units of the way are knocked down (the boost's pass-through hit) and lose at least 10 rings.
- The camera (cam_presets.c cam_chaos) holds its view for 9 steps, then flies along the course in 30 and turns into the game's own view.
  The game's camera alone follows in about ten steps, in a straight line, also through the ground.
- Price: 5 % less top speed and boost. Every number is in `k_cc`.
- Never over the start line (no lap can be missed), and only to a place where the road goes on for 36 units without a sharp bend: with none the bar is kept.

## Game facts [confirmed on PC, 2026-12-28]

- **Course line**: 81A173B4 -> +0x08 points (3 floats), +0x0C links (0x30 bytes: u16 from, u16 to, +0x20 length, +0x28 line << 16 |
  place), +0x20 count. Racer +0x5E6 = his link. Point 0 = the start line.
- **Stage collision**: 81A16FE4 -> 0x0101, u16 count at +4, then 0x30 bytes a mesh from +8 (centre, radius squared, lists, type << 16, 0,
  points, normals, number of lists). A list is u16 kind, u16 triangles: **bit 0 of the kind = a strip** (two points more than
  triangles; both 1 and 0x101 occur), else three points a triangle. One normal a triangle. Checked against riding racers: 0.000 off.
  `under()` in gravity_wall.c (branch claude/zg-track) reads separate triangles only: right for converted stages, wrong for the game's own.
- **Racer +0x674** (s16) = the path he is beside (tracker at +0x638), -1 = none, look again (81816700). Whoever moves a racer
  must set it to -1: kept, 818644F8 followed the path from the new place and read outside memory (crash on track 4).

## Tests

`SR_CHAOS=1` (player 1 has it, also with the AI driving), `SR_CHAOS_EVERY=<steps>`, `SR_CHAOS_FILL=1`, `SR_CHAOS_TRACE=1` (the road ahead,
a sign every 3 units: `#` road, `v` / `^` far below / above, `.` none).
2026-12-28, PC, the AI driving: all 16 tracks, 151 jumps before the sharp-bend rule (3 falls within 4 seconds, one of them right after landing in
a hairpin on track 6: the reason for the rule), then tracks 2, 4, 6, 8, 11, 12, 14 with it: 41 jumps, 1 fall 195 steps later. No crash
after the +0x674 fix. Rivals hit go to state 22 and lose 10 rings. With the longer jump (same day, later): all 16 tracks, 105 jumps of
48 to 138 units, no fall, no crash; the bar alone full after 1,500 steps; four sounds load (not heard by an agent). By scripted buttons: taken on the card, bar, Z, flash, camera (Metal City).

## Not done

Shadow's own move and effect (a flash for now), online, a hand on the controller, split screen, other platforms, the Zero Gravity stages
(their Z is the dive). Content folder `chaos/`, listed in tools/extra_files.py and setup.ps1: ability-card.png (`ability_card.py ... green`),
name.png and digits.png (`chaos_name.py`), voice / warp / arrive / ready.wav (sources in its CREDITS.txt). Chaos Spear is the next ability.
