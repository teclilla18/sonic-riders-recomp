# Zero Gravity courses as Riders stages

`tools/zg_build_track.py` (with `tools/zg_scenery.py`) turns a course of the player's own Zero Gravity disc into a stage mod
for Riders. Everything written comes from the player's discs and stays local: only the converter is in git. State:
2026-12-27, Megalo Station races on PC and on an OLED Switch; the computer racers get round all of the other 15 on PC.

    python tools/zg_build_track.py <DATA folder> <Riders.iso> <mods/Name> --track 1 --slot 1 --name "Megalo Station"
    ... --check          only the report (places without ground, rides, counts)

## Gravity moves measured against the original (2026-12-31; the pause of 12-28 is over)

The user: both moves exactly as the original, every map as it is coded there, course 1 first. Still only on `claude/zg-track`.

- **How it is checked now.** The original runs in an emulator from the maintainer's own disc; a script holds its buttons and reads the racer every
  frame (kept local, `.local/zg-ref`, README there). `SR_GRAVSCEN="z=-221.654,kmh=120.917,x=-48|0:Z|120:Z,100,0|300:-"` plays the same case here: when
  player 1 passes that z on his board he gets that x and speed, looks along +z, and the list is his controller (steps after that; Z dive, X turn,
  - nothing; then the stick, -100 to 100, up = forward). Every step is logged as `[gs] ...`. 21 cases were recorded on Megalo Station's first straight.
- **Gravity control** [confirmed against the recordings, within a step or two]: 5 points; evenly down to **75** km/h within 90 steps (the table says 80;
  Sonic on the Blue Star measures 75), rising 0.0556 a step for 51 steps; look: 1.5 degrees a step x stick x (steps of stick / 60) cubed; under 10 steps
  nothing; else a dash of 75 + 87 x min(1, steps / 90) km/h for 30 x that part steps. The "stronger" numbers of 12-28 are gone.
- **Gravity Dive** [confirmed for the straight flight, the steering and the releases]: 92 steps gathering (evenly to 50 km/h, rising 0.0648 a step,
  the stick does nothing), then + 5 km/h a step to 200, + 1.667 to 250. **The stage's group 0x456 is the dive's own line**: points about 17 above the
  road, pieces with a width (`dive_line` in the converter, `diveline.txt`, mod.ini `diveline`). He does not ride it: his way turns 3.75 % a step toward
  the direction of the piece he is beside, and his place goes on freely, so he keeps his height and side and cuts corners. The piece is the one he is
  nearest to, measured in its width (a lower branch takes over that way after the first ramp). Stick: 0.4 degrees a step up to 14 off his way, up /
  down 0.2 a step (forward = down, to the road at most). A wall: 30 % of the speed gone, thrown 30 degrees off it. Let go while gathering: it ends with
  nothing, he drops from a standstill. `SR_OLDDIVE=1`: the dive along the course's ride, as before (also what a stage without the file gets).
- **The view** [measured the same way: the original's camera is at 815A1BBC in a Time Attack: angle, eye, target, up]: on the road 4.1 behind and 1.4
  above at 120 km/h, 68.5 degrees. A turn: 3.5 behind, 1.1 above, turning with his look, 75 degrees after a second; the dash: 119 degrees within 12
  steps, then 0.6 a step back. A dive: 4.9 behind while he gathers himself with 60 degrees; the dash: 116 degrees within 25 steps, 5.3 behind, then a
  third of a degree a step down to 90 and 3.5 behind / 1.9 above for the rest. Built: `gravity_fov` (gravity.c, into gx_render.c's angle, one view
  only), the dive and turn blocks of `gravity_camera`. Ours is within about 0.3 of those distances; stills of both look alike.
- The turn's up / down is right as it was (1 degree a step, full after 50 steps: the flight after 60 / 90 steps of stick climbs 21 / 51 degrees there
  and here; the 35 degrees read before were only how far the figure leans).
- **Not matched yet**: after a turned dash the original rides up the side wall and comes back at 100 km/h and more; here the wall stops him, so for a
  second he keeps at least 100 (a stand-in, he does not climb it); the way he moves drifts a little during a turn there (0.08 degrees a step);
  both moves begin 2 steps after the button there; what he hits in a dive (roofs, pylons) differs; the flight pose is not compared yet;
  where the dive ends he is set beside the ride that carried him (about 1.6 off); computer racers, split screen, online untouched.
- **Next**: the pose; riding up walls after a dash; the same checks on the other courses (their dive lines are written, flights not compared).

## What the two games share [confirmed]

- Units, axes and the Ninja model format (GNO/GMO/GMA) are the same. A course is `NN_1V.P` in Image1.cvm.
- Archive `pack`: u16 groups at +4, file counts from +8, a flag byte per group, **padding to 4**, u16 first indices, u16
  ids, padding to 4, u32 offsets.
- Group 0x64: 0 collision, 2 area boxes, 3 pictures, 4-15 scenery drawn everywhere (model, motion, material motion), from
  16 one such triple per area letter in the boxes' order. Lower-case letters = the lower storey at the same place.
- 0x3E8 objects (52 bytes, Riders 48), 0x442 object boxes, 0x44C / 0x44F-0x452 paths, 0x44D traffic routes, 0x44E grind rails,
  0x456 / 0x457 lines (0x40-byte segments, Riders 0x30), 0xC8 sky. `G2SnnE.P`: map and name pictures.
- Object types: 0 start slot, 7D0 ring, 7DA item box, 7E4 dash panel, 7F8 dash ring, 7EE spring (par 1 = the next one of its
  chain), 802 start line, 816 signs, 820 / 821 Power doors, 82D lamps, 8B6 / 8B7 lights at a rail's start / end. In Megalo Station
  2AF8 cars (par: route, speed), 2BC0 convoys of trucks (see "Convoys"), 2BD4 trucks to ride on and 2B20 trains (variant = route, par 0 = speed).

## Traps

- Collision types are the low byte; types from 10 up are mostly invisible zones (closed boxes), not surfaces.
- Materials with flag 0x20 alone are drawn black by Riders: they need 0x100 too; a sky also needs its light values at 1.
- Points in 16 bits: format f = value / 4^(f-2). Small objects use finer ones than the map.
- The stage code needs a sky (group 0x82) even indoors: one with all points in one place.
- A branch that comes back past the start line hides the lap from the counter: left out of the line.
- The computer racers circle under a line point far overhead: their line runs half way between two storeys.
- Riders' jumps rise higher than Zero Gravity's: undersides close above a ramp are left out.
- At most about 500 objects (the game's pool holds 599): rings are thinned out evenly.

- **The game puts back whoever is below a height it has per track** (floats at 819C75F4, index = track; Metal City -120), also in the
  middle of a dive: mod.ini `fall_height` = the course's lowest road - 40.
- **A jump ramp throws along its normal's slope**, not along the course (since 2026-12-28 the stage's own way up the ramp, `ramp_ways`): flat or banked ramps threw racers sideways, ramps that slope down
  backwards. `ramp_normal` leans the stored normal along the course, `downhill` ramps become plain road.
- Types 0xB (road with turned gravity) and 0xF (inside of a tube) are open sheets, real floors, in every course; 0xB is needed under
  Mobius Strip's start grid. A ramp at the beginning of a ride is plain road, or it throws the racers aside before the ride has them.
- Slopes above about 37 degrees and 100 units (`steep_climbs`) bring a racer of Riders to a stop: rides.
- Two dives with a ledge between them are one ride (`find_rides`). Where the line runs high above the road, a ride begins at the road.
- Door models can have the older strips (pprim type 0: lengths, then point / normal / picture place in u16).

- Their line keeps off holes on the inside of a bend (`keep_off_holes`). Steep "you fell" faces that the course
  line goes through (edges a jump lands on) are left out (`in_the_line`).
- **At most 26 map models** (area chunks + those drawn everywhere): with 27 the game crashes while loading. `zg_motion.join` puts
  motions of different length into one model.
- A joint's flags say what it does not do (1 no place, 2 / 0x40 no angles, 4 no size, 8 no first matrix) and the game trusts them.
- `7EE` with variant 1 is only the end of a spring chain; its next-number means nothing (sending racers on made endless loops).

## Moving parts (`tools/zg_motion.py`)

- An object's group: model, pictures, joint motion (NGMO), material motion (NGMA), then the next variant. `together` puts many objects into
  one map model: shapes once, joints per place, motions as they are. `lighter` drops keys that change nothing (Astral Babylon's
  aurora: 2.3 MB less of the game's memory).
- **Waiting for racers** (`WAITING`, table 'MOVE' behind the 'LINE' path, `waiting_things` in extra_stages.c): 429A doors of course 7
  (open for anyone within 130, close behind him); 870 = flight ramp that rises for a Fly type (course 3; keys 40-50); 83E = comes once for
  whoever is within par 0 (course 9 the launch track folds up, 400; course 12 a rock falls and is the ramp, 70). Ramp meshes of kind 4
  beside them are plain road until the ramp stands.
- On routes: 2AF8 / 5244 / 42B8 / 466E / 4678 (par 0 = route; par 1 = speed, course 8's cars have none: 100 is a guess), 4664 (route 6 +
  variant, a guess), 6590 = one helicopter, a copy for each place it flies by. 2BCA = the air of a turbulence, not drawn.
- To look at any object: pose its model with its motion; final matrix = first matrix x joint (row vectors, X then Y then Z angles).

## In the game (`runtime/src/extra_stages.c`)

- **Rides** (tubes, dives, launches) and springs: paths in the stage's group 0xC9 marked 'RIDE' at +0x20 (+0x24 = how close; 0 =
  26 units, only past the beginning). A racer there is given to the game's own ride routine (818E328C).
- mod.ini `jumps` (each ramp's own numbers), `map_frame` (course map, table 819C2904).
- A stage of a mod counts as track 0 for the picture options: no custom sky, no colour lift (gx_render.c).
- A path marked 'LINE' holds places on the main road every 12 units: a computer racer who gets nowhere for 240 steps, or falls three times
  within 900, is put on a little further along it (`free_stuck`; never a player). Needed in course 11, whose jump lands everyone on
  a high road they cannot steer along. Whoever falls off a ride half way is taken up again there (`ride_again`, players too).
- Tests: `SR_RACELOG=<steps>` (every racer's place), `SR_FULLJUMP=1` (every ramp jump is the strongest).

- **Short-cut doors** (820 / 821, par 0-2 = size) become Riders' own breaking object 0x824: the group holds the whole model and
  one in pieces (every node thrown about by the game), each with its pictures and an NGTL list of their names. Its ball comes from the
  model's head (table 819EF800, a row per track: Metal City's place is radius x 0.4, 5.5 lower). Hits at a slant went through, so
  `extra_stages_door` makes the whole door a wall for whoever cannot break it (Power type above 50 km/h, Sonic's Running Gear in a boost).
- **Walls to ride on**: path group 0x450 = the way along each wall (up vectors = its normals), 0x451 = short climbs and jumps;
  a type 5 mesh's flags are kind (top byte: 3 = kerb up to a wall, 5 = jump off its end, 0 / 1 / 4 = ordinary ramps) and the number of
  its 0x451 path. A climb no mesh names starts at the road itself. Each kerb gives a ride every 10 units (`wall_rides`), tail 0x10007 =
  within 7 units and driving that way; the speed is the racer's own, 160-220 km/h (818E3820: the speedometer shows a quarter of
  +0xAAC in a ride). Computer racers only: a player drives there himself, see Turned gravity.
- Computer racers cut sharp corners and wedged at the inside post: their line goes wide there and has more points
  (`wide_corners`, `finer_corners`). [tested: Megalo Station, no stop in two races; before, minutes at (-66, -742)]
- Test aid: `SR_PLACE=<race step>,<x>,<y>,<z>,<degrees>[,<racer>]` puts a racer somewhere.

## Carriers, things to knock over, music, gravity (2026-12-27)

- **Carriers** (`CARRIERS`: taxi 2B48, canoe 36B0, cart 3EA8, hook 330E, plant 4E48; path group 0x44D): a ride whose tail is 0x20000 | reach |
  speed << 20 and the thing's number in the next word; the thing goes with the racer and is back at its start 2 s later. It is put 6 steps
  ahead of his place (`SR_CARRYLEAD`): the picture shows him there.
- **Knocked over** (`KNOCKED`: 834, 835, 836, 838, 5A14, 65A4): whoever drives into one above 30 km/h sends it flying; it stands again 25 s
  later when nobody is near. Table 'ACTR' behind the 'LINE' path (its tail +0x28). They do not slow anyone down (ours).
- A stage has 26 map models at most, moving things included; 323 joints in one model went well.
- A ride's place on its path is +0x5EC + 0x40, a part of the whole (0-1); its step copies +0x610 into +0x1E4 (818E3828), the racer's own step
  does so again (81810DE0) before the camera looks. +0x624 = 3 ends a ride.
- **Music**: mod.ini `song` = the stage's own song (courses n and n + 8 share B0nM.ADX), before the player's list. `--menu-music <folder>` makes a
  music pack of Zero Gravity's three menu songs.
- **Gravity moves** (`runtime/src/gravity.c`; players only, converted stages only, off online), rebuilt again 2026-12-28 with the numbers of Zero Gravity's
  program (USA `_MAIN.REL`). There: racer states 0x15 (dive) and 0x17-0x19 (control: road, air, wall) run through the object at racer +0x840; its +0x20 is the
  phase the music follows (1 held, 3 let go, 0 / 2 / 4 over); +0x86C = the gravity points (100 at most). Speeds x 216 = km/h, as in Riders.
  Control (table at section 4 + 0x228A0): evenly down to 80 km/h within 90 steps while he goes on the old way; the stick turns where he looks by 1.5 degrees a
  step x (time held / 60 steps) cubed; 180 steps at most (100 without points); 0.083 points a step; the dash 80 to 162 km/h by the time held (all after 90
  steps), up to 30 steps, **the way he looks, up and down too** (his own up is set to it; 1 degree a step, 80 at most, the stick back = up); under 10 steps nothing. Allowed without points, then no dash. In mid-air he hangs. Catching a wall: + 30 points.
  Dive: 5 points, 90 steps evenly down to 50 km/h rising 0.065 a step, then + 5 km/h a step to 200, + 1.67 to 250, 0.267 points a step; the stick 0.4 degrees a
  step off the way, 14 at most, back by itself; up and down 0.2 a step. A burst: 300 km/h for 10 steps.
  Ours are stronger than these since the user's play (gravity.c, top comment). Flight pose: rr_anim.c `dive_pose` (its animation 17). View: the last block of `gravity_camera`.
  **Things around** (stage_float, floats, stage_throw, stage_burst in extra_stages.c): each belongs to the racer whose move holds it, within 42.4 units (30 x 1.414). Turn: up
  6-16 within 60 steps, along at half his speed; let go: thrown the way he looks, 200 km/h x the time held, for 60-90 steps. Dive: drawn within 40 steps to 50 in front of
  him, then ahead at 60 km/h. Numbers: section 4 + 0x34D8 there (a second set for the course's other version behind it).
  **Convoys** (object 0x2BC0; table 'CONV' behind 'ACTR'): variant = route of 0x44D; the three "angles" = how many trucks, the box's angle, how far before it a racer starts them (negative
  = before); par = the box's width, height, length. 26 apart, 350 km/h, 1 % slower a step to 80 from 35 % of the way, fast again from 90 %; a move inside the box takes it apart.
  **Roofs** (object 0x2BD4, `gets_on` / `truck_touch`): its "angles" = groups, trucks in each, steps at 25 km/h before 300; par = the starting place's width and depth, the speed. Path mark 'LIFT'
  in the ride file (+0x28: how far along there is road below for the last time). `SR_LIFTAI=1` (tests): computer racers start them too.
  **Hits** (`bumped`): the push is fn 8188D8DC with the numbers of the bump between racers (819C7018 + 0x1BC / 0x1C0), animation 0x10.
  **Clinging** (handler 0x1663B0 there): along the truck's side; its half length grows by 0.926 t squared a step, t + 0.05 a step; 1 / 1.5 / 2 points a unit.
  The game's own view and drawing never know where a turning racer looks (gravity_step sets his direction back): gravity_draw_tilt and gravity_camera turn both.
  Points: a trick 20, 25, 30, 35, 40, 50, 60 by rank; rail 0.10 / 0.12 / 0.15 and rides 0.07 / 0.15 / 0.25 a unit moved, by how many follow each other. None at the
  start, for rings or by waiting (the first version had made those up).
- **Dive paths**: group 0x452 is the Gravity Dive's own (each piece's last number = how far off it still counts). A dive takes one when he is inside it and looks
  along it, else the nearest road, side ways included (`dive_ways`, mark 'DIVE' in the ride file, `dive_way` in extra_stages.c), and goes over to one on the way.
- **A stage's music in versions** (`zg_song.c`): B0nA from the course's intro on; B0nX (short, no loop) while a move is held, always from its beginning; letting go
  starts the next of B, C, D ..., after the last B again; a move that came to nothing fades the same version back in (3.3 dB a step). Read from the song task at
  0x2ECA4C, whose first player's name begins with the letter a and the second's with x: **until 2026-12-28 we had a and x the wrong way round**. With more
  players B0nM. Files `stages/B0n<letter>.adx` in the music mod, mod.ini `song_set = B0n`. The game's own song plays on unheard and is the clock. GL.ADX = goal.
- **While a move is held the picture turns over** (`gx_gravity_look.h`, measured from a video of the original): every colour under the HUD becomes
  0.66 x (1 - c) + 0.36 x c, a dark swirling lens grows out of the racer in the first 12 steps and fades by step 30; when he shoots off the colours are back at
  once and white streaks rush past for 20 steps. In a dive that is its first 90 steps. (The violet field of the first versions was made up.)
- **Things he hits in a dive give points**: 2.5, 5, 7.5, 10, 12.5, then 15 each, as long as the next comes within 60 steps.
- **The start gives points** (`start_bonus`): crossing the line at 101 km/h or more and at most 133 ms after GO = 231 km/h and 100 points; from 56 km/h and
  within 2.5 s a share of 55-100 km/h and 10-55 points by speed (steps of 5 km/h) x 0.8 to 0 by the time (steps of 250 ms). Riders' straight run-up reaches
  104 km/h at the line, Zero Gravity's 111, so the speed is compared x 1.067.
- **The course's intro** (group 0x12C of the stage's _1V file, three cameras each): two flights over the course and one round the player, two seconds each. Riders does
  the same (group 0x12E: 0 and 1 the flights, 4 and 5 round player 1 / 2, 3 for three and more players), so they are written as Riders' kind (a point it
  looks at instead of angles; the angle of view is the picture's height in both). Riders' own fade at the beginning is about a second longer.
- **Start grid**: Zero Gravity's first eight objects of type 0, where they stand 20-90 before the line (else Riders' own, moved). Riders uses its start places
  in the intro only; its race scene lines everybody up 43 before the line, so mod.ini `grid` puts them back (`on_the_grid`, extra_stages.c).
- **What Metal City's stage code draws by itself** is emptied (`BASE_SCENERY`): 0x1392, its light highway, hung over the road after Megalo Station's first
  ramp (and stood somewhere in every course); its traffic.
- A material motion that changes a picture (channel 0x200000) counts in the object's own picture list: `together` renumbers it (the signs were pale).
- **Every ramp has its own jump** (`ramp_jumps`, jumps.txt, `jumps_for` in extra_stages.c): Riders has one table for all (819C58E0: five strengths x speed, its
  change, least speed, change after the top, lift, gravity, gravity after the top, steps), Zero Gravity one per ramp mesh: flags = kind << 24 | way (group 0x451) << 16
  | path << 8 | table. Kinds 0 / 7: section 4 + 0x12948 + 160 x table; 1: 0x13348; 4 (steep): 0x142E8 + 84 x (table - 1), speed / gravity / lift for seven
  strengths. The hook at 818160CC runs **before** a racer's own step: the old `jump_length` was set for the neighbour. The way up the ramp gives the direction.
  Megalo Station's high road needs a full jump from the inside of the third ramp; its arc ends right at the edge, so `edge_help` lifts whoever is up to 5 too low.
- **Speed panels** (7E4): his top speed + par 0 km/h (`gravity_panel`; the object carries 1000 + that). Those on walls are in now.
- **Looks** (`LOOKS`): start gate (802 -> 7D0), panels and dash rings are Zero Gravity's own models. Not the ring: the game crashes when racers pick it up.
- Map pieces without any light flag (platform signs) were black: they get 0x100 (`materials`).

## Turned gravity: walls, ceilings, tubes to drive on (2026-12-28, `runtime/src/gravity_wall.c`)

User: "include zero gravity's actual gravity changes so that it doesn't become an autopath".

- **There** [read from its program]: a racer has an up of his own (racer +0x24C, as a turn +0x460) and a source of gravity (+0x47C: 1 the world, 2 the
  path of group 0x450 he is near, 3 the surface he stands on). He steers on a wall as on the road, a jump falls back to the wall, and the
  camera gets his smoothed up (+0x750), so the view turns with him. All of these walls are real surfaces in the collision: types 7, 0xB, 0xF.
- **Riders has nearly all of it** [confirmed]: racer +0x1B4 = his up as a turn (x y z w; from the normal +0x34C), +0x440 the same smoothed, +0x1F4 = his
  direction within it; the road is looked for along his own up. On a vertical wall or a ceiling marked as road he drives in the normal state 5, with
  steering, boost and jump. Without ground (+0xBA8 bit 0) his up goes back to the world's.
- The converter therefore writes types 7, 0xB, 0xF and the kerbs as road whichever way they look (`TURN`; added after the course's gaps are known, so the rides stay as they
  were), and for each point of a ride a byte: something to drive on or not (`driven_on`, tail +0x2C).
- **Players are carried only over gaps**: from the kerb to a wall that begins above it, between two walls, from a wall's end to the road. `gravity_wall_step` starts
  the ride at the last point with a surface and lets go at the first four in a row behind the gap (`gravity_stand`). Computer racers keep the whole rides.
- A jump ramp on a wall: the stage's own way carries him to the landing, as there. A small hole or the rim, while he drives along the wall: he is pulled on over it;
  whoever steers away leaves the wall.
- `gravity_moved` (patch 81812CE8, after the racer's step): in the air above a wall he falls back to it. Ours: jump speed 0.6, 0.045 a step.
- Riders slows whoever drives up; on these surfaces he does not lose more than he would on the flat (+0xAB4 = top speed).
- `gravity_camera` (cam_presets.c): behind and above him by his own up, with the distance the game's camera had while he stood upright.
- A half-pipe's kerb takes a player up the wall only while he holds X, as before; X in mid-air takes him to the nearest such surface.
- Off online and for computer racers. Tests: `SR_WALLLOG=1`, `SR_STAND=<step>,<place>,<normal>,<way>[,<km/h>]`, `SR_WALKAI=1` (the game drives player 1 by the players'
  rules, along the walls by the stage's ways: courses 9, 14, 15 without a fall), `SR_TURNGRAV=0` (the old rides). Not looked at: split screen, a Gravity Dive begun on a wall (it goes to the course line).

## Half-pipes (2026-12-27)

- Riders has them itself: surface type **8** (kind 2) and path group **0xCB**, the lip, whose up vectors point into the pipe; whoever drives up goes into
  racer state 11 along the nearest path [confirmed: Riders' tracks 1, 3, 4, 6, 8, 9, 11, 16]. Zero Gravity: ramp type 5 **kind 3** (flags byte 3), flags byte 1 =
  the number of its path in group **0x44F**, same file format and same way round. `half_pipes()` turns one into the other.
- Object 8A2 is not the pipe but a box beside some of them that puts a racer back on the road (its state 0x1D). Not carried over.
- Left out: pipes on walls, in shafts and on ceilings (courses 3, 6, 9, 14: one each), where gravity is turned.
- The jump keeps the direction it had where it began; it does not follow the path. Where the road ends with the lip (courses 3 and 11) a racer fell: the
  converter bends the path in there and carries it on (`pipe_ways`), `extra_stages.c pipe_follow` leads him in with it.
- A wall to ride on often stands above the kerb. A player gets the half-pipe, and the wall while he **holds X** (ride tail bit 0x40000,
  `gravity_holds_wall`); the computer racers take the wall as before.

- Open: on course 12 one computer racer gets his first lap counted at step 2010, the others at 4680 or later (the same without the half-pipes).

## Missing

What opens or turns by gravity control (course 13: 59E2, DoorGC), the claw ride of course 8
(4682, path 0x44C.0), boats (36D8) and bees (2F26) that move, drawbridge and whirlpool of course 12, snowballs and falling statues, robots' attacks, the
courses' own start gates (802, Riders' gate stands there), effect and weather boxes (848, 884, 88E, 898), sounds of the surroundings (80E8+),
collision of cars, gravity moves of computer racers and their own effects, split screen (built, never run), online (both sides need the same mod; not checked).

## Zero Gravity's Course Select behind R in Track Select (2026-12-27)

- `tools/zg_build_menu.py <DATA> <mods>/Zero Gravity Menu` writes menu.zgm (pictures, shapes, clips, the sixteen descriptions as pictures) and menu.wav
  (B10_SELECT). Runtime: `zg_menu.c` (plays the clips, the menu's logic, choosing), `gx_zg_menu.h` (draws them as copies of a flat menu piece).
- **FGB** (MMSE.P group 0xCB43; big endian; tags from 0x3C on): 2 shape (bounds, fills, edges, then ready triangles: a head per part, all points after the
  heads), 36 picture (id = filename_<id> in MMSEA.P group 0xCB3E), 39 clip (each tag starts with its frame: 1 end of frame, 12 script, 26 place, 28 remove, 43
  label), 56 exported name, 71 name. Place: flags 0x10 matrix here (else a file offset), 0x100 colour (multiplied, 8.8), 0x02 a change; a third number =
  mask up to that layer. Scripts: instructions of 4 bytes, length in the low half; only stop / go to a label matter, the rest talks to Zero Gravity.
- Clips `_Trackselect` (map; labels trackselect_0<k>a = place k) and `_Trackselect_free` (0<k>c comes in, d / e first / second course chosen, + 1 frame = the
  flash after A, f goes). Names rep<nn>_<nn> are slots Zero Gravity's program fills (`stand_in`). Course k + 8 is the second of place k.
- Texts: FNTEMN.P group 0xC36E: FONTDATF (letter: before, width, after, character, number), its sheet, FONTSTLB. 144-159 = what the courses are like.
- **A stage changes while the game runs**: `mods_course_use(n)` rewrites offset and size of files 1, 1M, 1V, 1TE, 1TJ in the disc's file table (guest
  0x80000038). mod.ini `zg_course = <1-16>` marks a course; it need not be enabled. Any menu before Track Select puts Metal City back, so does A there.
- Metal City's records (save data 0x81AAD3BA: per track 16 bytes, race and lap in hundredths + who) are held while a course lies over it. The courses
  have no records of their own.
- Tests: `SR_ZGMENU=R20,>90,A210,A300` (steps of Track Select). SR_POKEAT of the usual race script crashes a race that loads later than usual.
- The ground behind it is the title screen's clip `_titlebg` (TSE.P group 0xCB4D, pictures TSEA.P), its numbers + 1000. The arrows are `st_yajirushi` (points
  right), not `st_yajirushi mini`. A key that moves something keeps the matrix, the colour and the mask it had.
- Not done: other modes than Free Race, online, the place's name on the "Now loading" screen, records, the menu's own sounds, an R of the game's (its sheets have
  only A, B, X, Y; R is the CC0 one).
