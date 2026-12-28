# Running Gear Shadow: Chaos Control (runtime/src/chaos_shadow.c)

The user's idea (2026-12-05), built 2026-12-28. Implemented and tested by script on PC; not played by hand, not accepted.
Offline only: what a racer has is kept outside game memory, as with Sonic's abilities (gear_ability.c). Needs `SR_EMERALDS=1`.

- Taken on the gear card: A on Shadow's Shoes, RIGHT = "Chaos Abilities" with his green emerald (user, 2026-12-28), A. One entry for all of them.
- The Chaos bar (red, above the boost bar, his emerald at its end) is empty at GO. A rival knocked down 1/4, a landed trick 1/5, drifting 1/10 a second.
- Full bar and Z on the road: about a second of riding ahead (40 to 75 units) along the course. Rivals within 7 units of the way
  are knocked down (the boost's pass-through hit) and lose at least 10 rings. The camera stays 8 steps, then follows in 22.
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
after the +0x674 fix. Rivals hit go to state 22 and lose 10 rings. By scripted buttons: taken on the card, bar, Z, flash, camera (Metal City).

## Not done

Shadow's own move and effect (a flash for now), voice, online, a hand on the controller, split screen, other platforms, the
Zero Gravity stages (their Z is the dive). Content folder `chaos/` (warp.wav computed; ability-card.png = the green
emerald of FearlessKaii's package, `ability_card.py ... green`; CREDITS.txt), listed in tools/extra_files.py and setup.ps1. Chaos Spear is the next ability.
