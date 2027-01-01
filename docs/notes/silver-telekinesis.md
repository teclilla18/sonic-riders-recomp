# Silver's telekinesis (Running Gear; 2026-12-31)

Silver's Shoes make him a Fly type and a Power type at once (`running_shoes_type = fly power`), and his Power acts at a
distance (`running_shoes_power = telekinesis`): the Power-type objects ahead of him are caught in cyan light, stand
still, and are thrown aside by the game itself as he comes near. Objects he never gets near, other characters and other
gear are untouched. Code: `runtime/src/silver_tk.c`, the rim in `gx_render.c` (`tk_outline`, `tk_held_draw`).

Status: implemented; tested on PC by scripted races (the game's AI driving Silver); not accepted, not released. Not
checked on Android, Switch, Switch 2, PS5, iOS, Mac, Linux (the rim is drawn by the shared renderer code, but no device
has shown it yet).

## How a Power type breaks things in the game [confirmed by reading the code and by PC runs]

- A racer's type flags are the word at racer +0xBD0: 1 Speed (grind), 2 Fly, 4 Power.
- Stage objects are tasks in the game's task list (head pointer 8021C30C, linked through +0x08): +0x00 update function,
  +0x10 work, +0x14 state (3 = standing / driving, 5 = flying away after a hit), +0x16 kind. The task loop is fn 800E2A78
  (task r31; the task being run is also at 8021C314).
- The work of these objects: +0x00 position (three floats), +0x0C velocity once hit, +0x24 its collision object (whose
  +0x8C points back to the task), +0x30 / +0x31 hit flags (+0x31 not 0 = already hit).
- A racer's collision object is racer +0xA3C: +0x88 bit 2 = something touches it this step, +0x160 the number of
  contacts, +0xA8 + 0x14 n the other collision object of contact n. The racer's step (81816270) runs the collision pass
  fn 81888D3C only when bit 2 is set. The pass switches on the kind of each touched object.
- Kinds the pass tests the Power bit for (22 Power tests in all; the other ten are in the racer's own routines for the
  Power type's ways, 8185xxxx):

  | kind | where (our dump of all 16 tracks) | update function |
  |---|---|---|
  | 2080 | every track but track 10: the common breakable obstacle | 818D26FC |
  | 5030, 5031, 5032 | Metal City, Night Chase: cars (moving) | 8189B458, 8188FD80, 81899E6C |
  | 7020 | track 3 | 819A5F60 |
  | 7410, 7420 | track 11 | 8199146C, 819A7C24 |
  | 12030 | track 8 | 81968340 |
  | 12520, 12560-12565 | track 16 | 819B41FC, 819AE760 |

- The test in each block: the object is not yet hit, and (the racer has the Power bit and its speed is at least the
  number at 819C7018 + 0x1E4, 50 km/h) or an invincibility flag (+0xBB0 bit 4). Then the break: for 2080, the cars and
  12030 the routine fn 8188E60C (racer, task) throws the object away from the racer (velocity = the direction from the
  racer to the object, state 5), followed by that kind's own sounds, rewards and scores. Without Power the racer is
  knocked instead.
- The objects' updates skip their movement while the game's pause flag 8021BB88 is not 0; they are still drawn. The
  cars are not drawn inside their update (a tag round the update does not reach their draws).

## What telekinesis does (`silver_tk.c`)

- Once a game step (frame end): for every racer with telekinesis, objects of those kinds that are standing (state 3, not
  hit) are caught when they are ahead of it within 55 m, in a lane 12 m to each side of its way and 7 m above or below
  (so not the cars of a road beside or above). At most 32 are held.
- Held: the task loop runs the object's update with the pause flag set (`silver_tk_update` at 800E2AA0, put back at
  800E2AA8), so a moving object stands still and is still drawn and hit.
- Reached: before the racer's step looks for contacts (8181626C, `silver_tk_reach`), a held object within 14 m is added
  to the racer's contact list, if the racer has the Power bit and the speed the game asks for. The game's own pass then
  breaks it, as if touched. An object the game does not break after four tries is left alone for five seconds.
- Let go: once it is 6 m behind the racer, 70 m away, held for five seconds, or the racer has no telekinesis any more.
  It then goes on as it was.
- The look: after the tasks have run (800E2AB4, `silver_tk_views`) the place of each held object in every view's space
  (view matrices 81A0583C + 0x30 per view) goes to the renderer as a host-only XF command (`GX_XF_TK_POINT`). A 3D draw
  whose own place (its position matrix) is within 1.5 m of one is drawn again in cyan: once over itself and eight times
  a little to the side and behind, which gives the rim (`tk_outline`). Draws made inside a held object's update are
  tagged as well (`GX_XR_TK`).
- **Colour** (2027-01-01, after studying the fan game Project '06; observations only): a green-leaning teal, the
  object itself r0 g255 b216 (faint), its rim r0 g255 b168 (bright), steady instead of pulsing. Before: cyan
  r30 g235 b255, pulsing.
- **Raised off the ground** (2027-01-01, after the manual of the fan game Project '06: its Psychokinesis "raises
  surrounding objects off the ground"): the draws matched by place happen 1 m higher, reached within 20 steps, then
  bobbing by 0.12 m (`tk_raise`; the raise travels with the place in the same command). Only the drawing moves: the
  game's object stays where it is, so game memory and rooms are unchanged. `SR_TK_RISE=<m>`, 0 = on the ground.
- Everything but the look is decided from game memory, so every machine of a room does the same for the same racer.
  The online number was raised for it.

## Carried, let go with the boost, and the air dash (2027-01-01, after the user played it)

Ideas from studying the fan game Project '06 (observations only), then changed on the user's word after a first play:

- **Caught** only while the racer rides on the ground (state 5), within 38 m ahead, 9 m to each side of its way and 3 m
  above or below: its own road only (the user caught cars of the road below from the upper one with 55 / 12 / 7 m, and
  in a jump or fall the racer's line crosses other roads).
- **Carried:** a held object within 26 m (and within 5 m of its height) of a racer who could break it (Power bit,
  50 km/h, not state 3) comes to the racer and rides along 10 m ahead, 5 m to the left or right of its line (never in
  the middle of the view), 1.5 m up. Its place (work +0x00) is written each step; its update stays paused. An object
  let go unbroken is put back where it was. `SR_TK_CARRY=0` = the old way (broken where it stands, from 14 m).
- **Let go with the boost** (the user): a player's objects ride along until the racer boosts (racer +0xA28 bit 0x400,
  at least 8 steps after the catch), at the latest after 1200 steps. A computer racer lets go after 50 steps.
  `SR_TK_HUMAN=1` (tests): a racer the AI drives follows the player's rule.
- **Thrown any way** (the user: not aimed at rivals): the game throws an object along the line from the racer to it,
  so at the throw each object is put 7 m from the racer in a direction of its own (from its task and the step, the
  same on every machine) and flies off that way. Flying objects are in state 5 (the common obstacle) or 6 (the cars).
- **A rival in its way** is knocked down through the game's boost attack (fn 81896E54, as Running Gear hits,
  `shoes_hit_step`) when a flying object is within 4.5 m, for 150 steps after the throw: same protections, not in
  Survival or Battle, no air won or lost. By chance only.
- **No blow of the racer's own** (the user: no red flash on Silver when he throws): the common throw routine
  (fn 8188E60C) calls fn 818798B4 (racer, the object's work) for the racer's side of the blow; it returns at once
  while a throw by telekinesis runs (`silver_tk_throwing`, patches.txt). `SR_TK_FLASH=1` keeps it. [likely: the call
  is skipped, 15 times in a race by the log; that it is the red flash was not proven by pictures]. A 60-step timer the
  break sets at racer +0xD90 was tried first and is not it.
- **Air:** carrying an object costs 2200 air (`SR_TK_COST`); the game gives 10000 air (racer +0x988) for every break
  with Power, so a throw still wins air on balance [open].
- **Air dash** (the user: a quirk of his Running Gear, not a special ability; first a float, then a short dash he found
  useless): in the air (state 6 or 7), from 10 steps after leaving the ground, a press of jump adds up to 0.45 to the
  racer's speed (97 km/h) for 36 steps: in over 6 steps, out over the last 12; its fall (racer +0xAA4, the speed up and
  down the game integrates; gravity takes 0.026 a step) eases to level and comes back gently; the view opens as in a
  flight (`boost_hold_fly`). About 12 m further than without. Once each time in the air, 1650 air. Not in a time in
  the air that had a flight (states 0x12, 0x13): the user found it broke the flight off a ramp. A computer racer does
  it by itself 20 steps into a fall. `SR_TK_DASH_ALL=1` (tests) = human racers too. Racer +0x200 and +0x29C only
  record the last step's movement; writing them does nothing.
- Online number 89. Everything is decided from game memory.
- Tested [PC, scripted, AI-driven Silver]: Metal City, 3 laps, the computer's rule: 43 carried, all thrown after 50
  steps, 5 dashes, finished, no falls. The player's rule by the switch: carried 8 to 1200 steps, thrown on his boosts,
  15 skipped blows, finished, no falls (5 of 7 racers home when the run ended). Track 3: finished, no falls of his.
- Not built: a glow on his hands. Grab-all becomes a Party Race ability (another branch). Not tested: by hand after
  these changes, rooms, the memory compare for other characters, other devices.

## Silver's Running Gear (the other half)

Taken from the test builds without the special abilities (Psycho Smash, Teleport Dash): `running_shoes_pack = native`
(his figure is worn on Sonic's skeleton from the player's own disc), `running_shoes_size`, `running_shoes_glide`, his
own entrance (`intro.rrflight`, `intro.wav` beside his clips), the cyan light round him while he floats and boosts
(`boost_effect = psychic`). His model and clips are made by `tools/silver_frontiers.py`; they are content beside the
game (credits in their folder and in README Credits), not in the repository.

## Test switches

- `SR_TKLOG=1`: a `[tk]` line for every catch, reach, throw and let-go.
- `SR_TKDUMP=<steps>`: every Power-type object that often (task, update function, kind, state, place).
- `SR_TKSHOT=<n>`: up to n pictures while something is held within 32 m.
- `SR_TK_ALL=1`: player 1 has telekinesis and the Power type, whoever it is.
- `SR_TK_RUN=1`: held objects keep moving. `SR_TK_TOL=<m>`, `SR_TK_GLOW=<x>`, `SR_TK_RIM=<x>`: the rim's match distance,
  brightness and width.
- A scripted race with Silver on his Shoes: `python tools/test_cpu_racers.py ... --extras <folder with characters/Silver
  and running-shoes/> --env SR_CHARSLOT=0:Silver@4285 --poke 4285:81A0D7FB:2B` (gear 43 when his are the third Shoes).

## Open

- The rim on Android (Vulkan pipeline list), Switch (shader keys), Switch 2, PS5, iOS, Mac: not looked at.
- His Running Gear files in the installers and the No-PC apps.
- Kinds 7020, 7410 / 7420 and 12520 / 1256x are broken by the game's own blocks, which are not the shared routine; they
  broke in the scripted runs, but their look when thrown from a distance was not studied one by one.
- The mission mode's car score (race kind test in the cars' block) was not tried.
