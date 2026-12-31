# Running Gear Shadow: Chaos Control, Chaos Spear and Chaos Blast (runtime/src/chaos_shadow.c)

The user's idea (2026-12-05), built 2026-12-28. Implemented and tested by script on PC; not played by hand, not accepted.
Offline only: what a racer has is kept outside game memory, as with Sonic's abilities (gear_ability.c). Needs `SR_EMERALDS=1`.

- Three abilities, each with its own entry and picture on the gear card (user, 2026-12-28; before, one entry and the D-pad changed between them):
  A on Shadow's Shoes, RIGHT = Chaos Control, Chaos Spear, Chaos Blast, A. Pictures: `tools/super_flight/chaos_icons.py`; the HUD shows the same one.
- **On the Chaos Emerald gear** Shadow has all three at once (user, 2026-12-29): no choice on the card, left / right on the D-pad change between them in the race
  (`chaos_pad`; the game does not get those presses). One bar for the three. His statistics stay as they are (no price). Not in Time Attack.
- The Chaos bar is empty at GO. Time fills it (25 seconds alone), and every landed trick adds 10 to 34 % by its rank (racer +0x9FF, 0 to 6).
  Hits and drifting give nothing (user, 2026-12-28).
- Shown above the boost bar (gx_chaos_bar.h): his emerald, "CHAOS CONTROL", a thin green line over a red bar, the percentage.
- Full bar and Z on the road: about two seconds of riding ahead (90 to 160 units, nearer where the road asks for it) along the course.
  Rivals within 7 units of the way crash (see below) and lose at least 10 rings.
- The camera (cam_presets.c cam_chaos) holds its view for 9 steps, then flies along the course in 30 and turns into the game's own view.
  The game's camera alone follows in about ten steps, in a straight line, also through the ground.
- Price: 5 % less top speed and boost. Every number is in `k_cc`.
- Never over the start line (no lap can be missed), and only to a place where the road goes on for 36 units without a sharp bend: with none the bar is kept.

## The thin aura (user, 2026-12-28)

- While the ability can be used (`chaos_aura`: Chaos Spear from half the bar, the others with a full one) a thin see-through aura stands round him: green
  Chaos Control, yellow Chaos Spear, red Chaos Blast. It comes and goes in 15 steps.
- After his body aura in Shadow Generations (chr_shadow_aura: light at the edges only; ec_sd_dpower_aura_body01: smoke and sparks): a rim made of his own
  draws (gx_render.c racer_outline, racer tag 4, two copies a frame), and that effect's pictures (gx_chaos_aura.h, `chaos/aura.rraura`,
  `tools/super_flight/chaos_aura.py`; EffectCommon.pac), all behind his body. Without the file only the rim is drawn.
- With his wings out the coloured rim takes the dark one's place.

## Chaos Spear (user, 2026-12-28)

- Half the bar. A ring shows the nearest rival ahead along the course (up to 180 units ahead, 14 beside it); Z shows only then.
- The bolt (gx_chaos_spear.h, glows and rays, no pictures) flies along the course line to him, 2.8 units a step. On the road he crashes
  and loses at least 10 rings; in the air or on a rail it stays on him for up to 90 steps, and lost, its half of the bar comes back.
- It is sent with Shadow's own body (rr_anim.c shock_ring_send); which view is drawn is told from where his body is in it.
- PC, by script (SR_CHAOS_SPEAR=1): 62 throws on tracks 1, 3, 4, 6, 7, 11, 13, 16: 48 hits, 13 lost, no crash. By scripted buttons: change,
  ring, Z, hit (Metal City).

- **The hit** (user: "the same slow effect that getting hit with a car from Metal City does"): the game's own crash, racer state 23 with +0xD94 =
  the float at 819C7218 and +0xD98 = 819C7204, as every obstacle does it (81888D3C, e.g. 8188BB60). Natural ones in a Metal City race: 60 km/h for
  60 steps; ours the same: 45 hits on six tracks 140 to 65 km/h on average half a second later. Before, the pass-through knockdown of a boost
  (state 22) was used for both moves: rivals went on at 169 of 172 km/h [confirmed: PC].
- **His throw** (rr_run.c rr_chaos_throw): `chaos/throw.rrflight`, two clips (on the ride, in a boost) from the maintainer's own Shadow Generations
  (character/shadow.pac: attack_c_spear_run and _boost; pac.py, acl_dump, chaos_throw.py). Back, head and arms only, over whatever his legs do. The
  bolt leaves his hand after 6 steps. `SR_CHAOS_TRACE=1` logs every racer's speed after a crash.

## Chaos Blast (user, 2026-12-28)

- A full bar. He gathers himself for 112 steps (1.9 s) while he rolls on and steers, then a wave goes out from him: 55 units in 30 steps
  (`k_cc.blast`, `k_cc.wave`; the same numbers in gx_chaos_blast.h; 30 units before the user's "should be BIGGER"). The bar does not fill meanwhile.
- **Rivals lie charred on the road** (user, same day: "a vanilla animation when Wave's level 3 attack hits"), and lose at least 10 rings; one in the
  air or on a rail when he is back on the road (up to 180 steps later). How: see "Charred" below.
- **It smashes what a Power type breaks by driving into it** (`smash`): kinds and routine under "Things a Power type breaks" below.
- Falling or being knocked down before it breaks loose stops it and gives the bar back.
- Move, effect and sound are the ones of Shadow the Hedgehog (2005), converted from the maintainer's own disc by
  `tools/super_flight/chaos_blast.py <disc.iso> <chaos folder> <vgmstream-cli>` into blast.rrflight, blast.rrblast and blast.wav; players need no disc.
  In that game: motion `sh_CB` (SHADOW.MTP 37), its events at frames 100 and 110; effect `ChaosBlast` / `ChaosBlastB` in COMMONEFFECT.EFD
  (models EFFCBSPHEREA / B, EFFCBTHUNDER / B, the last sphere about 175 units wide of his 10); jingle `sng_jin_cblast_e.adx`.
  `CAM_CB_CAMERA1.SNB` is its camera: not used, the player still drives.
- Tricks and rails keep the game's own moves (rr_run.c rr_chaos_blast).

## Game facts [confirmed on PC, 2026-12-28]

- **Charred** (Wave's level 3 attack): a knockdown (state 22) is run by f_81891680 through the table 819E8224[kind of the attacker], kind = byte
  81A17304[2 x racer + 1] = his character (Wave 6), and drawn through 819E82BC. The victim's +0xF38 = attacker, +0xF40 = the attack's entry
  (819E73E4 + kind x 0x9C + level x 0x34; +0x25 = level, +0x2C = animation, +0x2D = the step of the blow). Wave: 818EC3AC, level 3 = 818EC460: until
  the blow's step it wants the attacker in state 21, else it ends at once; at that step the bomb goes off, then the victim lies there by himself.
  Ours: `burn` sets what 81896E54 sets and the counter +0x8D9 to the blow's step; three hooks (818EC52C, 818EC558, 818EC734) and `shoes_knock_type`
  stand in for Wave, who need not be in the race.
- **Things a Power type breaks**: tasks (list 8021C30C, next +0x08, work +0x10, state +0x14, kind +0x16). Collision pass 81888D3C, kinds 2080, 5030-5032,
  7020, 7410, 7420, 12030, 12101, 12520, 12560-12565: 8188E60C(racer, task) turns the thing away from him, sets work +0x30 / +0x31 and pays him air. 2080
  with work +0x66 = 2 is a piece of the stage's own mesh: byte [81A075A4][work +0x62] = 1 and [81A075A8][same] = the player, its task (818D26FC)
  breaks it. Not done: 7410.

- **Course line**: 81A173B4 -> +0x08 points (3 floats), +0x0C links (0x30 bytes: u16 from, u16 to, +0x20 length, +0x28 line << 16 |
  place), +0x20 count. Racer +0x5E6 = his link. Point 0 = the start line.
- **Stage collision**: 81A16FE4 -> 0x0101, u16 count at +4, then 0x30 bytes a mesh from +8 (centre, radius squared, lists, type << 16, 0,
  points, normals, number of lists). A list is u16 kind, u16 triangles: **bit 0 of the kind = a strip** (two points more than
  triangles; both 1 and 0x101 occur), else three points a triangle. One normal a triangle. Checked against riding racers: 0.000 off.
  `under()` in gravity_wall.c (branch claude/zg-track) reads separate triangles only: right for converted stages, wrong for the game's own.
- **Racer +0x674** (s16) = the path he is beside (tracker at +0x638), -1 = none, look again (81816700). Whoever moves a racer
  must set it to -1: kept, 818644F8 followed the path from the new place and read outside memory (crash on track 4).

## Psycho Smash (Silver)

Same bar and button, `smash_step` in chaos_shadow.c, numbers in `k_ps`; pose `rr_psycho_smash` (rr_run.c), picture gx_psycho_smash.h (no picture files). Content: `characters/Silver/psychic/`
(smash.rrflight by tools/super_flight/psycho_smash.py, icons by psycho_icon.py). Tests: `SR_SMASHFX=0` leaves the light out, to see his pose.

## Teleport Dash (Silver)

`k_td`, MOVE_DASH; `chaos_control(..., dash)` does the way for both, `own_lane` keeps him beside the course line as he was, held Z tries again every 8 steps while there is no safe place.
Files in the same folder: dash.rrflight, dash.wav, dash-card / dash-hud / dash-name.png.

## Axel Tornado (Blaze)

`k_ax`, MOVE_TORNADO, `axel_step`, `axel_line` (the weave), `axel_touch` (who is on it: charred); the way and the camera are Chaos Control's (`chaos_control(..., 2)`), the bar fills as
slowly as Chaos Blast's. Pose `rr_own_moves` (rr_run.c), pictures gx_axel_tornado.h (the whirl; `axel_trail_show`, the fire on the line); files in `characters/Blaze/tornado/` (character.ini `tornado = <folder>, <name>`).

## Tests

`SR_CHAOS_TRACE=1` also logs his way in states (3 = fell) and how he comes out of a dash, `=2` speed, air and stick; `SR_CHAOS_GONE=<units>` shows Chaos Control's flash so far ahead of
every player; `SR_BIKEWALK=<z>,<x>,<y>,<z>` moves him and his seat hand beside the Dark Rider.

`SR_CHAOS=1` (player 1 has it, also with the AI driving), `SR_CHAOS_SPEAR=1` / `=2` (begins with the spear / the blast), `SR_CHAOS_EVERY=<steps>`, `SR_CHAOS_FILL=1`, `SR_CHAOS_TRACE=1` (the road ahead,
a sign every 3 units: `#` road, `v` / `^` far below / above, `.` none).
2026-12-28, PC, the AI driving: all 16 tracks, 151 jumps before the sharp-bend rule (3 falls within 4 seconds, one of them right after landing in
a hairpin on track 6: the reason for the rule), then tracks 2, 4, 6, 8, 11, 12, 14 with it: 41 jumps, 1 fall 195 steps later. No crash
after the +0x674 fix. Rivals hit go to state 22 and lose 10 rings. With the longer jump (same day, later): all 16 tracks, 105 jumps of
48 to 138 units, no fall, no crash; the bar alone full after 1,500 steps; four sounds load (not heard by an agent). By scripted buttons: taken on the card, bar, Z, flash, camera (Metal City).

## Not done

His move and effect for Chaos Control (a flash for now), online, a hand on the controller, split screen, other platforms, the Zero Gravity stages
(their Z is the dive). Content folder `chaos/`, listed in tools/extra_files.py and setup.ps1: card-control / card-spear / card-blast.png (`chaos_icons.py`),
name.png, name-spear.png, name-blast.png and digits.png (`chaos_name.py`), voice / warp / arrive / ready.wav (sources in its CREDITS.txt).
