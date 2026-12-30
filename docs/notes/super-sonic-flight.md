# Super Sonic's flight animation

- **What:** five looping clips (ahead, turn left / right, drift left / right) from DHedge's "Flying Super Sonic" mod for
  another Sonic racing game, in `super-sonic/flight.rrflight` beside the game (15 KB, local content: never in git; with
  CREDITS.txt and origins.json). Without the file he keeps the game's animation 34 (`super_flight.c`).
- **Status (user, 2026-12-26): off in normal play.** On the Chaos Emerald his board pops up on tricks, rails and other
  actions, which looks odd. The clips are kept for Running Gear Sonic's planned emerald ability. When it ships: add the
  README Credits line (DHedge), a CHANGELOG entry and put the `super-sonic` folder in the release extras.
- **When (with `SR_FLYCLIP=1`):** Super Sonic on the Chaos Emerald, option "Super Sonic flight" on, in the riding states
  (`super_flight_uses_clip`). Air tricks, rails and spin sections keep the board. Offline the option itself counts, also
  with Time Attack uploads on (fixed clock); in a room the host's value.
- **How:** `rr_run.c` `rr_super_flight_apply` (called from `rr_anim.c` `build_pose`, `super_sonic_flies`). Rows are laid
  out like the drift clips. Quills keep the game's motion; hands follow the forearms; the gear node shrinks away. The stick
  blends the turn clips; a computer racer has no stick, so he only gets the ahead and drift clips.
- **Picture only:** 5,120 steps of all RAM checksums equal with and without the file (PC, 2026-12-26). No NET_COMPAT change.
- **Feet:** `fly_spread` turns both legs outward until the ankles are 0.26 apart (the clips gave 0.10: the soles cut
  through each other).
- **Test:** `SR_FLYANIM=34` makes the game play it under the fixed clock.
- **Making the file:** `tools/super_flight/` (ACL decoder source, converter). The mod has no skeleton in it: what was
  inferred, and how, is in convert.py's header.

## Running Gear Sonic's emerald ability (2026-12-26)

Rules in `emerald_form.c`, every number in its table `k_em`. `SR_EMERALDS=1`: on, he carries the emeralds in every race (the
question at Player Entry is not built). `=2`: pictures only, Z at any time. Offline, a player's Sonic on his Running Gear; off in
rooms (the form is kept outside game memory). A Time Attack run with it is sent with the cheats flag.

- Carrying costs what every special ability costs (`ability_cost_blocks`, gear_ability.c): 90 % of the stats, 110 % air use. Z from 150 rings, Z again turns him back, as often as he has the 150 rings (2026-12-27); `emerald_prompt` shows the button.
- Super: 210 / 300 km/h, acceleration x1.8, turning x1.35, grip 0.98, types 7 (+0xBD0). Air stays full. 2.5 rings a second,
  5 while boosting, 10 a boost; every second ring picked up counts. 0 rings: his own stats, no weakness, no second time.
- Nothing stops him: `emerald_guard` at the state setter 818D1AAC refuses state 22 (knocked down by a racer: 20 rings, once per 90
  steps) and 23 (a crash); in state 5 he keeps up to his top speed unless he brakes. Falling off the track still counts.
- The game's held bits (controller struct +0x8): Z 0x800, START 0x1000 seen set after the start [confirmed, log].
- Tests: `SR_EMERALD_RINGS=<n>` at GO, `SR_EMERALD_HIT=<steps after GO>` racer 2 hits player 1.
- **Sounds** (`emerald_form.c` `sounds`, Effects volume, this device only): `super-sonic/<name>.wav`; the aura and the boost repeat while
  the race's steps go on (`voice_bank_sound_keep`), so a pause is silent. Picture and sound files: tools/super_flight/effects.py.
- **Boost bar** (`gx_boost_gauge.h`, `emerald_meter`): Super yellow, full length, waves of light and sparks; it shows the rings left of
  those he changed with, and blinks under 20 %. In split screen the game's own meters stay, as for all Running Gear.
- **Aura** (`gx_emeralds.h` `emerald_show`): Kewels' 64 frames of wisps and sparks, drawn out behind him by his speed.
- `rr_emerald_age` (steps since the change) drives the pictures:
- `rr_run.c` `rr_emerald_age` / `rr_emerald_apply`: 0-54 steps he curls up (FLY_CHANGE, MysticOtaku), 54 the flash and the
  burst open, held to 68, to 102 the launch roll, then flight. Slow, standing or before GO: FLY_HOVER. Only racer states 1 and
  5-7; tricks, rails, spins and the hanging wire keep the Running Gear's moves (user's wish). The step counter restarts
  between the intro and the countdown: the form is kept there, not in the next race.
- **His look:** `gx_emeralds.h` `super_body` draws DrewsDigitalDesigns' head, hair, body and arms (`body.rrbody`) on our pose: the
  model stands on the game's own 71 joints. `rr_anim.c` `build_pose` shrinks the game's joints 4-32, 40-42, 50-59 to a point
  in the pelvis; gloves, legs and the chosen shoes stay the game's. Legs: `gx_texture.c` `recolor_super` (blue to his gold by hue,
  GX_XR_SHADOW_COLORS = 1). Without `body.rrbody`: Sonic in gold, quills turned up (`SR_EMERALDQUILL`).
- `gx_emeralds.h` `emerald_show`: emeralds with their facet lines, burst ring, flash, golden light.
- Files, local only: `super-sonic/flight.rrflight` (9 clips: convert.py, add_hover.py, add_change.py), `emeralds.rrgems`
  (gems.py), `body.rrbody` (super_body.py); all in `tools/super_flight/`.

## Choosing it: the ability list (2026-12-26)

`gear_ability.c` / `.h`: confirming a Running Gear that has abilities turns its Player Entry card into a list like the gear list.
Left / right change the ability, A takes it (that press goes on to the game, which confirms the gear), B goes back to the gears.
Sonic's Running Gear: `<None>` (first) and `Chaos Emeralds`. **To add one:** a line in `k_ability` (name, 128 x 128 picture) and its
number in a row of `k_set` (one row per Running Gear); the ability asks `ability_on_racer()`. The card shows it through
`shoes_gear.c` `ability_tick` / `ability_art`: one picture and one name sprite per player (81BC0000, 81AE2000), rewritten while he
browses. It exists only for the two gears with a card of their own (Sonic, Shadow); an added character's card (`char_slots.c`)
needs a few lines first. Off without `SR_EMERALDS=1`, in online rooms and in Time Attack.
The confirmed card shows the seven emeralds round him (`rr_anim_menu_draw_end`: after the figure, the game sets the projection in
between). The picture: `tools/super_flight/ability_card.py`.

## After the user's play test (2026-12-26, late)
- **Before the countdown** the seven emeralds circle the Sonic who carries them; as the countdown starts they go into him
  (`emerald_circle`, emerald_form.c; `EM_INTRO` in gx_emeralds.h).
- **Walls:** nothing takes Super Sonic's speed, so a wall met head-on held him pinned at 210 km/h, stick or not. When he drives
  but moves less than half his speed he now turns along the wall (`off_the_wall`): the stick's side, else the side he slips to,
  else back towards his heading before. Free in about a quarter of a second.
- **Standing upright (all Running Gear):** the game leans the whole racer while it stands and turns, as a rider on a board.
  Racer +0xC4 is the drawn matrix, +0x400 the same rotation without the lean, +0x1E4 the position. `stand_steady` (rr_anim.c)
  puts the difference into the base of our pose below 20 km/h, fading out to 70. Never into X: the game's own CPU-skinned parts are
  drawn with X and matched by it (tried: face and hands came apart from the body).
- **Shoes while he floats:** level beside each other (`fly_shoe`, rr_run.c). **Flight ramps** (state 0x13): the flying pose.
- **Boost bar:** its clocks run only while the scene step counter moves, so it stands still in the pause menu.
- **One hand on each arm:** in a boost at Lv. 2 and up the game's list shows hand shape 1 steadily and shape 3 (fist) every other few
  steps, for its spin ball; under the flying pose both were seen. `one_hand_each` (rr_anim.c, for the draw only): the fist in flight.
- **No level-up show as Super** (user, 2026-12-27; `emerald_quiet_level`, patches 818360E4 -> 81836BF0): the level goes up without sound
  A9010D00, sparkles, LEVEL UP!! panel, big digit and the bar's flash. The skipped branch also closes a panel still open (table 81A16C84,
  one per seat): it has to be done here, or a LEVEL DOWN panel (task 818248C4) counts for ever and the game stands still. LEVEL DOWN
  is skipped the same way (81836A10). The Chaos Emerald gear's Super Sonic is unchanged.
- **Power obstacles** (user, 2026-12-27): `shoes_obstacle_types` counts Sonic's Running Gear as Power only in a boost and took the bit away
  from Super too; as Super he now has it always. Test spot, Metal City: the cars after about (-167, -65.7, -223), heading 3.1.
- **Shout** (user's clip, 2026-12-27): `super-sonic/voice.wav`, from the press of Z, on the voice volume; it fades when he turns back. The words
  take 1.5 s, the shout starts at 1.8 s; the gold flash is at 0.9 s and was left where it is.
- Turning back (Z on the ground, or 0 rings) gives him his carrying stats again and shows the ring of light (`emerald_left_age`).

## Excalibur, ability 2 (user, 2026-12-27)
- List entry `ABILITY_EXCALIBUR` (gear_ability.c), picture = the sword.
- **Blue Sonic:** he hits only by boosting into a rival (user, 2026-12-30; before, his attack was always on as the gear Berserker's, racer +0x9D4 bit 0x1000), and
  10 hits change him (4 after he turned back; `k_em.need_hits`), on the ground only; a rival's hit costs one.
  Each hit raises his stats from Lv. 1 to Lv. 4 (`hit_stats`, each gain 1.27 times the last; all of it at 90 %); the game keeps him at Lv. 1, so no level-up
  shows. Rings are held at 0 and the counter shows the hits left instead (one-player race screen fn 8183172C, hooks 81831CFC to 818331F0).
- **Excalibur:** Lv. 5 speeds, 100 rings that drain as Super Sonic's but not in the air, on rails or on auto paths, +25 for each hit, no level on the screen; out of rings or Z = blue again.
  Numbers: `k_em` in emerald_form.c. **Test builds: `SR_EXCALIBUR_HITS=0`** = Z transforms at any time. `SR_EMERALD_CARRY=2`,
  `SR_EXCALIBUR_RIVAL=<steps>` (a rival put ahead of him every n steps): tests.
- On the road his legs run on under an attack (`slash_run`, rr_run.c): a pose counts as standing by its lower ankle; new combos can be posed standing.
- Attacks: four combos in `excalibur/attack.rrflight` (`excalibur_attacks.py`: posed by hand, two moves from the mod), any but the last
  one each time, played by `slash_apply` (rr_run.c). The scene (state 21) waits for them: its counter +0x8D9, +0x770 and +0x8A4 stand still for
  him and for the rival (`excalibur_scene_step`), whose stagger (state 22) ends the scene; the blow falls on the last strike; in the game's attack scene the camera stands back (`cam_attack_back`, cam_presets.c).
- The sword (rr_anim.c): `sword_hold` = straight wrist, blade square to the forearm with a lean of at most 32 degrees, diagonally up on a
  rail; `sword_place` = grip, and the turn round him before the countdown; `sword_level` = level with the ground in a boost, where the
  ground's up is `ground_up` (the game leans the whole racer in a turn). The custom shoes are off while he wears the armour.
- Hits: `excalibur_hit`, patch 818972C0 (r28 the attacker). Same code and same limits as the emeralds (emerald_form.c): offline only.
- Files (local, beside the game): `excalibur/body.rrbody`, `sword.rrbody` (gx_emeralds.h `super_body`), `flight.rrflight` (rr_run.c `g_ex`),
  `ability-card.png`. Tools: `pac.py` (Frontiers archives), `hhmodel.py` (models), `pxd.py` + `acl_dump.cpp` (animations),
  `excalibur.py` (fits the armour to Riders' joints: both rigs stand in a T), `excalibur_flight.py`.
- Flying the sword trails at his side, in a boost it points ahead. Regular Sonic: `sword_hold` (rr_anim.c): steady arm, blade out and back with
  a lag, broad side to the camera, point kept off the ground; not drawn in his spin ball.
- His hit on the road stops him as a normal gear's does (`g_stop_attack`, shoes_gear.c; both racers in state 5), in the air and on rails he
  passes through. `excalibur_struck`: a hit he takes costs one. `char_slots_no_spinball` is 1 with the sword; `excalibur_no_spin`
  (81897688) drops the Lv. 2 spin sound. `emerald_quiet_level` stays on for two seconds after he turned back.
- Race screen: gx_excalibur_hud.h. The level panel and its "Lv." are one 12-index piece of the HUD sheet (uv 0.1445,0.1641-0.4844,0.3008).
- His intro before the countdown (`rr_excalibur_intro`, emerald_form.c; the game's animation 86; user, after the scene in Sonic and the Black Knight): `excalibur/burst.rrflight` (`excalibur_burst.py`, posed by hand) from
  EMERALD_GOLD on, then `excalibur_burst` (gx_emeralds.h) draws the sword's burst and the flames behind the shoes. He says
  `excalibur/intro-voice.wav` (the first words of super-sonic/voice.wav) in place of the game's line; at the countdown he is himself.
  In the race his change is Super Sonic's.
- Hands: the armour's fingers hang on joints 34 / 35 (left) and 44 / 45 (right) and `hands_close` (rr_anim.c) curls them: the right always,
  the left when its palm is on the handle; blue Sonic's left hand shows its fist then. `clasp` (excalibur_burst.py) puts the left palm there.
- Not there: a sound of its own (he uses the user's shout), the hit counter in split screen, online.

## A form of an added character: Burning Blaze (2026-12-29)

`character.ini`: `super_model = <folder>, <name>` gives an added character's Running Gear a special ability of its own: the same rules, flight
poses and sounds as Sonic's Chaos Emeralds (`k_em`; never his voice), with its own files from `characters/<Name>/<folder>/`: `character.glb` +
`motion-map.ini` (the figure it turns into), `emeralds.rrgems`, `ability-card.png`. A folder with a file missing is not offered. Nothing
names Blaze in the code. `ABILITY_OWN_EMERALDS` (gear_ability.c), `registry_super*` (char_slots.c), `emerald_own` (emerald_form.c).
- Bound to `shoes-body.rest` as every Running Gear figure: the T pose, first joint on the hips. It needs `super-sonic/` (flight poses, sounds).
- Picture: gx_boost_aura flag 4194304 = its own gems, light in the colours of fire (`k_em_light`, gx_emeralds.h).
- motion-map.ini `burn_materials = <material> ...`: only those parts burn; a glTF material with KHR_materials_unlit keeps its own colours.
- Blaze's folder is `burning`: tools/burning_blaze.py (needs pyooz) from the two works named in the README.
