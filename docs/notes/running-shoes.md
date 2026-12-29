# Running Shoes: one table, one folder, one switch

Since 2026-12-14 (user: "they should all be in one place in the game's files and in one place in our own menu",
branch `claude/running-shoes-unify`). Older plans and animation facts: [speed-shoes.md](speed-shoes.md),
[sonics-shoes-roadmap.md](sonics-shoes-roadmap.md).

## Optional Sonic movement and footwear

Sonicvoir (@edieleneal22) — [sonic adventure 2: sonic model remake (rigged)](https://sketchfab.com/3d-models/sonic-adventure-2-sonic-model-remake-rigged-3c3e74419d3e4521937aa21d7dfaa919), [Creative Commons Attribution 4.0 International](https://creativecommons.org/licenses/by/4.0/). Riders Rebuilt uses only the Soap Shoes and their base-color texture. The pair was converted to GLB, resized and aligned to the Riders Sonic ankles with shin blending at the cuffs. This license covers Sonicvoir’s contribution and does not extend to native game assets or motion studies.

Keep the credit in the README and in distributions containing this model. The conversion embeds the attribution in the GLB copyright field. Copy the credit above to Credits.txt beside the model. Do not package the reference archives, local comparison project, native mesh, or study-derived animation bank.

Confirm Sonic’s Shoes, then press the GameCube X button shown beside the preview to switch between standard footwear and Soap Shoes. Sonic always uses the Riders body. The native Y Information control remains available during browsing. Each local port keeps the footwear bit of its saved pair in running_appearance0. Older body bits are ignored. Online sessions or unavailable shoe assets use native footwear.

### Local conversion with Blender 5.1

Run each command from the checkout with local paths in place of the examples. Use a writable staging directory and keep the old 12-clip bank separate. The comparison mesh is a local PS00 GLB with the original numbered materials and Joint names. Scripts run with automatic execution disabled.

```
blender -b -Y sonic.blend --python-exit-code 2 -P tools/soap_fit.py -- stage/shoes.glb
blender -b -Y study.blend --python-exit-code 2 -P tools/soap_motion.py -- ps00.bin modern.rrskate stage/skate.rrskate
blender -b -Y study.blend --python-exit-code 2 -P tools/soap_project.py -- ps00.bin body.glb stage working.blend
blender -b -Y working.blend --python-exit-code 2 -P tools/soap_export.py -- ps00.bin stage/skate.rrskate revision.rrskate
```

Copy stage/shoes.glb as running-shoes/Sonic/soap.glb to keep the existing card art. Copy skate.rrskate and Credits.txt alongside it. Only the material named `Soap Shoes PS00` on a compatible two-shoe GLB enables the PS00 replacement. Other GLBs remain card art. The existing loader checks the 71-node signature. The draw checks the mesh layout, suppresses eight rigid passes and one overlay, folds the shared skin’s foot vertices inside the cuff on the render copy, then restores draw counts. Ankle slots 62/67 and shin slots 61/66 drive the pair. The study faces -X and the footwear faces +X, so the two conversions use different axes.

The optional 14-clip RSK2 bank appends speedwalk and jog. Walk, speedwalk, jog, run and dash share the modern forward-foot phase, 80 intervals and a closing key. The smoothed speed crossovers run from 10 to 24, 24 to 44, 44 to 68 and 88 to 140 km/h. Race controls and physics are unchanged. The editor shows the sampled pose before live height correction, steering and state blending. Edit RR actions on Riders Sonic, frames 0–79. The exporter closes the loop and retains all other tracks. Preview • Walk to sprint uses frames 0–320.

### Further studies

The lean and crouch studies 104–111 have different start and end poses. Evaluate them as transitions or shoulder offsets once a repeatable rail capture is available. Reverse and balance-loss variants lack a verified state mapping. Keep native tricks 114–117 equivalents tied to the existing events. Preserve existing charge, jump, damage, recovery and boost routing. Idle 088 closes cleanly and is a candidate for longer stops. The longer victory and introduction studies need a separate camera and event pass.


## Where things are

- **Sonic's usual shoes** (`running-shoes/Sonic/normal.glb`, optional; user, 2026-12-27): his third pair, X on the card goes Riders, Soap, usual. Made
  by `tools/super_flight/normal_shoes.py`; worn as the Soap Shoes are (`SHOE_USUAL`). `running_appearance0` holds two bits a port: 0, 2, 3.
  Offline only: online X stays between the first two (the card's picture number is game state).
- **Table:** `runtime/src/running_shoes.c` `k_rs[]`: character, folder, gear name, card description, style.
  Row order = gear ids after the game's own gears (Sonic 41, Shadow 42): append new rows, never reorder.
- **Gears:** `shoes_gear.c` `rel_moves_linked` clones the skate gear once per row (only that character may pick it,
  owned from the start), `rs_row_of_gear()`, `rs_racer_row()`. `shoes_racer_on()` / `shadow_shoes_racer()` are
  now "on Running Shoes of style RUN / AIR" for the style-specific animation code.
- **Styles:** `RS_STYLE_RUN` = runs on foot with his own sampled clips (`rr_run.c`, Sonic); `RS_STYLE_AIR` = the
  native skate rig with a worn shoe model (`rr_anim.c` air set, `gear_icon.c` `gear_air_shoes`, Shadow).
- **Files:** `running-shoes/<Folder>/` (list in `running_shoes.h`): `shoes.glb`, `skate.rrskate`, `drift.rrdrift`,
  `entry.rrmot`, `entry.rrprofile`, `boost-aura.glb`, `shoes.rrjets`. `rs_path()` looks in every enabled mod's
  `running-shoes/<Folder>/` (last listed mod wins; also the old `gear/<gear name>.glb`), then the game folder's
  `running-shoes/<Folder>/`, then the pre-2026-12-14 loose names (`sonic-shoes.rrskate`, `shadow-air-shoes.glb`, ...),
  so older installs, SD cards and phones keep working. Every file is picture/animation only: never game state.
- **Switch:** setting `running_shoes` (default 1), F1 page "Running Shoes" (`menu.cpp` `tab_running_shoes`, also
  holds Auto Accelerate, Sonic's drift animation, camera width), PC launcher Game page "RUNNING SHOES".
  Decided once at start-up (`rs_enabled()`): off = `rel_moves_linked` adds no gear, the gear tables stay as the
  disc has them. Online launches (lobby or `SR_NET`) always have them: every machine must hold the same gears.
- **Packaging:** `setup.ps1` copies the whole `running-shoes` folder (PC zip root, SD card, phone);
  `make_release.py --extras` and the No-PC `package_poc.py --extras` already keep sub-folders.

## The category's stats (2026-12-24, user)

- One rule for every row of `k_rs[]` (`running_shoes.h` `RS_STAT_PERCENT` 110 / `RS_AIR_PERCENT` 120; the first try the same day was 115 / 115): a new character gets it by itself.
  Not for the Chaos Emerald (Super Sonic, Super Shadow), which has its own tuning (`super_tuning.h`).
- `rs_stats_built` (818F2604, the end of the game's stat constructor): each level block's speeds +0x00..+0x08, accelerations
  +0x0C..+0x14, off-road +0x18, drift dash +0x30, boost +0x34, costs of a boost +0x28 and a tornado +0x2C; and the racer's cornering
  +0x998 (speed kept in a turn), +0x99C / +0x9A0 (turn rate slow / fast). The tank (+0x1C) keeps its size.
- `rs_air_drain` (81815FB8): the steady drain per step (riding +0x20, drifting +0x24, held jump). Riding takes 8 a step, so the part
  under one unit is spread over the steps by the race step counter 8021BB64: 576 a second for 480, measured.
- Off in recordings made before it (`REC_RUNNING_GEAR_STATS`), and in tests with `SR_SHOES_STATS=0`. NET_COMPAT 51.
- Sonic and Shadow are both speed types and have the same numbers. km/h, before -> now (Lv. 4 and 5 multiply Lv. 3, `game_levels.c`):

| | Lv. 1 | Lv. 2 | Lv. 3 | Lv. 4 | Lv. 5 |
|---|---|---|---|---|---|
| Top speed | 162 -> 178 | 162 -> 178 | 180 -> 198 | 200 -> 220 | 215 -> 237 |
| Boost | 200 -> 220 | 230 -> 253 | 250 -> 275 | 275 -> 303 | 300 -> 330 |
| Drift dash | 50 -> 55 | 80 -> 88 | 100 -> 110 | 110 -> 121 | 125 -> 138 |
| Air tank | 100,000 | 150,000 | 200,000 | 200,000 | 200,000 |
| Air for a boost or tornado | 22,000 -> 26,400 | 26,000 -> 31,200 | 35,000 -> 42,000 | same as Lv. 3 | same as Lv. 3 |
| Air per second, drifting (on top of riding) | 6,960 -> 8,352 | 12,000 -> 14,400 | 16,980 -> 20,376 | same as Lv. 3 | same as Lv. 3 |

Cornering 0.80 -> 0.88 (speed kept), turn rate 0.0253 -> 0.0278 slow and 0.0096 -> 0.0106 fast. The start charge's launch (250 km/h) is a
fixed number and did not change.

## Adding a character

1. Append a row to `k_rs[]` (character id from `game_addrs.h`, folder name, gear name, description, style).
2. Raise `RS_MAX` and give the new card slot its texture/sprite/font entries in `shoes_gear.c` (`native_install`,
   `native_art`: today two slots, `SHADOW_PIC`/`SHADOW_LABEL`/`SHADOW_TEXT` are slot 1); check the moved gear
   tables have room (`moves.txt` caps; the log says "no room").
3. Put its files in `running-shoes/<Folder>/`. A new way of moving needs a new style in the animation code.
4. Online: a new row adds a gear id, so bump NET_COMPAT.

## Tested (2026-12-14, PC, scripted Metal City, game AI drives player 1)

See docs/HISTORY.md 2026-12-14.

## Running Shoes of an added character (2026-12-22)

- character.ini: `running_shoes = <gear name>` adds a row at start-up (`rs_add_row`, up to `RS_ROWS` rows in all;
  folder `running-shoes/<Name>/`), style RUN. `running_shoes_clips = Sonic`: files its own folder lacks come from
  that folder, and the racer runs with Sonic's code paths (`shoes_like_sonic`). `running_shoes_pack = <file>`: the
  character's body on the skeleton those clips were made on (tools/zg_build_characters.py writes
  `shoes-body.pack`, the same re-fit on Sonic's 71 joints); served as `P<letter>98`, which `shoes_path` asks for
  instead of `00`. Its inverse binds differ from Sonic's, so `shoes_signature` (rr_anim.c) counts it as Sonic's.
- Only that character is offered the gear (`char_slots_gear_rider`; the record's mask is its own id's bit).
- Not done: a card slot (rows past `RS_MAX` show the cloned skate gear's card), its own shoe model on the card,
  online (a row adds a gear id).
- Tested: PC, scripted Metal City, Blaze on gear 43 (poked): on foot with Sonic's run, start meter, no crash
  [pictures]. Not played by hand; the Player Entry list was not walked.

Later the same night:
- Test runs must have `running-shoes/` in the run folder (the clips are looked up from the working directory, not
  from `SR_CUSTOM_ROOT`); without it the built-in procedural run shows. `build/blaze/race.ps1` copies it now.
- `shoes-body.rest` beside the pack (the borrowed skeleton's own inverse binds) is read for the clip code's rest
  pose (`char_slots_shoes_rest`); rigid loads are also matched for joints with a palette entry and by palette
  value for such a body (`g_arm_all_nodes`, `by_palette_value`).
- NOT a bug (2026-12-23): "her spine and arms stay stiff with the clips". Compared in numbers with Sonic at the same
  step (`SR_SONICWHY=1`, lines "arms" / "roots" / "armed"): her joints get the same rotations, in the run and in the
  drift; the dash clip holds the arms straight back. Seen from behind on another part of the track it read as a
  T pose. Two racers are at different places with different cameras: compare numbers, or `SR_RRRUN_YAW=90`
  side views, never two behind views. (The first palette check was of the Player Entry model, the Wave-based body;
  `SR_RRANIM_PALCHECK` now logs each object.) Serving Sonic's riding set to her crashes the race load.
- Player Entry: the confirmed card's dash loop also for `shoes_like_sonic` racers (it was Sonic only: she waddled).
- Her card: `shoes_cards_extend` / `char_slots_gear_card` (char_slots.c) give the gear its picture and name as menu
  entries in the placeholders the added gears leave free; the picture is `shoes-card.png` or the model `shoes.glb`
  in the character's folder (the builder cuts her boots, joints 48/49/52/53, from the body). Before, a row without
  a card slot read sprite `pic - 2`: another gear's picture ("Red Rock").
- Fire on her Shoes: the cone at every level (`boost_fx_now`), the Shoes' shared boost effect is not drawn for a
  character with its own (`char_slots_own_boost_fx`), no attacker halo on the Shoes.

## Another model on the Running Shoes (2026-12-23)

- character.ini `running_shoes_model = <folder>` (in the character's folder: `character.glb`, `motion-map.ini`,
  optional `shoes.glb` for the card picture). In a race on its Shoes the racer is drawn by our renderer with that
  model (`registry_render_gltf` / `registry_racer_name` give "<Name>/<folder>"; the voice stays the character's);
  the menus keep the native body.
- The model follows the pose the Shoes build: rr_anim.c hands `g_mw_pose` (our pose, saved before the game's model
  is collapsed) and the borrowed skeleton's inverse binds to `gx_custom_racer_pose`.
- motion-map.ini `follow_bones = own` (gx_custom_racer.h `cr_follow`): each joint takes only the turn of its base
  joint and stands at its own bind offset from its parent, so a model with other proportions is not pulled apart
  (moving every part onto the base joints stretched the shoes between ankle and toe). The first joint goes where
  the base joint is: size the model so its pelvis is at the racer's pelvis height.
- Making one: `tools/shoes_model_blender.py` (Blender, from a .blend with bip_* bones) then
  `tools/shoes_model_follow.py`. The card picture uses the Shoes' own angle; its textures must be PNG, 1024 px at most
  (gear_icon.c), or no picture is made (sprite -1 in the log).
- Tested: PC, scripted Metal City, Blaze on her Shoes picked in Player Entry: card picture, start line, run
  [pictures]. Not tested: tricks, attacks, drift with this model, other stages, 2-4 players, Switch speed (24,848
  triangles).

Later (2026-12-23, the user: "the model looks strange; Zero Gravity Blaze with J.C.'s clothing and shoes"):
- `tools/shoes_model_blender.py` takes a fifth argument, the character's own racer-sized `character.glb`: its head
  (joints 7-26) and tail (54-62) are put on the armature's head and pelvis bones in place of the model's own head,
  hair and tail. Blaze's Shoes model is that hybrid now.
- Player Entry: `shoes_gear_value` counted only rows with a card slot, so her confirmed card was never "confirmed"
  and stood still; and in the menus the seat holds the base's id, so `rs_racer_row` takes an added row by its gear
  alone. Her confirmed card runs the dash loop now [tested: PC pictures] (with her native body: the menus do not
  use the Shoes model).
- The ball of fire's flame is round (it stood upright through the boost cone at level 3).
- Still open: the user reports her drift "reversed"; in numbers her drift pose equals Sonic's. Ask what is reversed.

Third pass (2026-12-23, the user's test):
- Card still skating: (1) the menu's `sk.signature` was the plain one, so `rr_mot_sonic_start` refused her body;
  (2) `entry_view_measure` refused her card's view (the game draws an added character's card model 1.05 times larger;
  the size check allows that now, `SR_ENTRYCAM=1` logs fits and refusals); (3) her card's view is not Sonic's (the
  run came out front-on and high), so for player 1 the run is laid out for Sonic's card view (`k_sonic_card`, the
  measured matrix) and carried into her card's (`card_fix`). Other seats keep their own view (not checked).
- On the Shoes no attack prop: `native/P_Z` (tools `propless_pack`: the base's skate set with every model's meshes
  taken out) is read in place of the skate set (`char_slots_path`); no spin ball for a borrowed run (`own_ball` is
  Sonic's), so she runs through every boost; the Shoes' pass-through attack already applies to her.
- Drift side: the game draws Blaze as a mirror image, so clips made for Sonic turned the wrong way. `rr_racer_mirrored` (rr_anim.c) reads it
  from her root matrix since 2026-12-29; the `running_shoes_drift` key is gone.
- Model: fur brought to the clothing's purple (a little lighter), coat grown and body slimmed a little against
  clipping (tools/shoes_model_blender.py).
- Results name: Z is made from E (arms and a doubled stem as the diagonal), not from a turned N.
- Correction (the user, same day): the carried-over card run showed her from behind; I had called it side-on. A quarter
  turn about her up axis (`CARD_FIX_YAW` 90, chosen from pictures of 90 / 180 / 270 beside Sonic's card) makes it
  Sonic's view. Lesson: judge a pose only against the reference picture side by side.

Fourth pass (2026-12-23):
- Cards of the Shoes (Sonic's too): lower, a touch right and nearer to the card's camera, so the runner is in the middle
  of the picture box and larger (`shoes_entry_placement`, `SR_ENTRYCARD=<down>,<right>,<nearer>`; 0.17, 0.06, 0.60).
- Blaze's card: the quarter turn is about her own place (about the origin it swung the placement round), and she is
  moved across the card's picture plane (`CARD_FIX_RIGHT` -0.60, `CARD_FIX_UP` 0.12, `SR_CARDFIX_SHIFT`). The fitted
  view of her card is evidently not exact (turn and shift both come from it); values chosen beside Sonic's card.
- Model colours, three wrong tries: editing the picture inside Blender broke it (grey head); one fur picture for all
  worn materials sampled its white part (white head); a plain multiply turned the light fur white (grey head, the
  material multiplies by 0.533). Now `tools/shoes_model_fur.py` writes a recoloured copy of the character's own
  glb (purple pixels moved towards white so the main purple lands on the target) and the worn parts keep their
  imported materials. Blaze: target 170,109,237.
- Race model without smoothing (`smooth` 0, about a third of the triangles); the card's `shoes.glb` keeps one level.
- The user's slow start (log read 2026-12-23): render side, not game code: a 3.3 s stall at the race load and about
  20 s at 15-25 fps at 2x of 3440x1441 until the automatic quality step; the same pattern in the run before. Cause
  not proven (first-use shader work / upscaler start-up likely; the heavier model possible).
- Open: the backwards walk. The game plays the skate gear's animation 23 only in short spells while the stick is held
  back (log: 60 steps after about 340); in between the run clip shows. Showing 23 all through needs either the
  game's animation request or a sampled copy of that clip: not done.

Fifth pass (2026-12-23, the user: "clothes look really bad, overlapping, blocky: J.C.'s body with her Zero Gravity
head"): the Shoes model is J.C.'s body, clothes, shoes and tail as they are (no coat growing, one level of smoothing
again), only the head, ears and hair are her own; the head's materials lose their fixed 0.533 factor and its fur is
recoloured to the body's purple (134,93,193). "She does not show on the card with her board": not reproduced (fresh
pick, and Shoes first then Flame Lance): ask which board.

Sixth pass (2026-12-23, the user: "J.C. has a V2: use that in its entirety"): the Shoes model is J.C. Thornton's
Blaze the Cat V2, whole, nothing of the Zero Gravity body. It ships as SMD text files, which Blender 5 does not open,
so `tools/smd_to_glb.py` writes the GLB itself (joints at their reference places without a turn of their own, parents
as in the file; `--skip cell` leaves out ten flame shells, `--hang Tail:-58` hangs the tail, `--only shoes` writes the
card's shoes unskinned); `tools/shoes_model_follow.py` knows its joint names too. 20,288 triangles, 110 joints.
[tested: PC pictures: card, start line, run]

Seventh pass (2026-12-23, the user's test of V2):
- The ten "cell" materials are the FUR (shells at wrists and ankles, cut-out pictures), not flames: six are kept
  (`--skip cellbase01 --skip cell05 --skip cell07 --skip cell09`); the racer drawing cuts pictures out already.
- Eyes: the reference pose has closed lids. `--open-eyes 70` turns the points of the EyeLidUp* / Eyelash* bones up
  round the eye (the lower lids a little down) [checked: a front picture rendered in Blender, 40 and 70 degrees].
- Card shoes: `--only shoes --only cellbase03 --only cell06 --only cell10 --bones Socks,Foot,Toe,Calf --solid 245`
  (the card drawing does not cut pictures out, so the fur shells are made solid white); picture `fill` 0.60.
- Blue flame look (6) is quick (speed 5.6): the level 3 ball (smaller and denser), the hit ball, and the boost flame
  on the Shoes at level 3 (`gx_draw_boost_aura` flag 256). The fuse's little fire (`wav_fire_*`) made a second ball
  beside her: its pictures are cleared (`attack_pack(..., hide_textures=...)`).
- Board body: the head part is set 0.05 down onto the neck (`HEAD_DROP`, tools/zg_refit_racer.py).
- Not reproduced: "invisible on the card with her board" (visible here with the user's own picture settings too);
  "Wave's voice in the countdown" (line 0x13 is muted; the lines asked for from the intro to GO on Shoes and on a
  board were 05, 02, 37, 10, 03, 0C: none known as a voice). Ask for the exact moment / a clip.

Eighth pass (2026-12-23, user: the whole V2 figure looks off; her own body with only the heels of the model):
- `running_shoes_model_body = shoes-barefoot.pack` (character.ini): the model in `running_shoes_model` is only WORN.
  The game draws the body from that pack (her Shoes body without the mesh sets of the ankle and toe joints,
  `refit(..., drop_joints)`, composed as P<letter>97) and our renderer draws the model over it (rr_anim.c `worn`:
  no collapse of the game's pose, racer tag 1, the draw goes on after `custom_racer_send`).
- 97 is served only in a race's load (`char_slots_shoes_bare`: top mode race / multiplayer; the menu flag is still 1
  while a race loads, so it cannot tell); the menus' card keeps 98, the whole body.
- The pair: `smd_to_glb.py --only shoes --ankle Foot_L=0.116,0.226,-0.049 --ankle Foot_R=-0.116,0.226,-0.049`
  (the base skeleton's ankle places in its bind pose, read from shoes-body.rest nodes 62 / 67); `--ankle` makes each
  shoe one stiff piece on its side's bone. motion-map.ini lists only the two Foot joints (`follow = 94:62 100:67`):
  in the plain follow mode a part moves by (base joint - FIRST joint listed for that base), so listing every joint
  put the pair on the ground under her.
  [tested: PC race pictures, start line and run; log "PY97". Not seen from the side or front yet.]

Ninth pass (2026-12-23): the heels worn over her own body clipped with her boots (user) and are off
(`running_shoes_model_body` commented out in her local character.ini; the code stays). Her Shoes model is now a
rigged .glb by User8411-s7u, whole: `tools/shoes_model_glb_blender.py` (tail -58 degrees, rest pose, 512 px),
`tools/glb_display_colors.py`, `tools/shoes_model_follow.py`. Lesson: glTF colour factors are linear light and the
racer drawing uses them as shown colours, so a figure coloured by factors alone (coat 0.23/0.11/0.64) came out dark
blue; the tool rewrites them to sRGB [tested: PC race pictures beside the user's reference picture].
- Same day: a plain-glTF material with a black colour factor (eyelashes, nose) was drawn white: gx_custom_racer.h
  took "diffuse 0" for one of our exporter's glow materials. Now only when the material's extras name the game's
  material (`riders_material` / an ambient colour). Card shoes: `tools/shoes_card_glb_blender.py` (footwear by bone,
  plain colours as small pictures because the card drawing takes pictures only, fur laid over near-white)
  [tested: PC pictures of the card and the intro close-up]. J.C. Thornton's pack is no longer used.

## Blaze's phoenix form (2026-12-23)
- character.ini `running_shoes_type = fly` (also `speed` / `power`): type flags her Running Shoes add, ORed into
  racer +0xBD0 where the game makes them (patch 818F2470, `char_slots_gear_types`). Game state, the same on every
  device that has the same character.ini. [tested: PC log "type flags 1 -> 3"; the game's AI then takes Metal City's
  flight ramp with her.]
- `flight_model = <folder>`: while she is in state 0x13 (flying off a flight ramp) on her Shoes, our renderer draws
  characters/<Name>/<folder>/character.glb with its `default` clip instead of her (registry_racer_name gives
  "<Name>/<folder>"; `racer_in_flight_form`). Her fire is round the figure all the flight (boost effect flag 512: a
  wide, long cone). Draw side only.
- gx_custom_racer.h keeps the model a racer had before aside, so changing to the figure and back loads each once.
- The figure: `tools/flight_model_blender.py <fbx> <textures> <out.glb> 3.0 -90` (pictures by material name, loop
  named "fly", sized 3x, turned to face +Z), motion-map.ini `default = fly`.
  [tested: PC pictures, steps 1556-1772 of a Metal City race: phoenix with flames, herself again on landing.]
- Not done: a flight sound; the figure's own colours are kept (red / green / blue); players 2-4 and online unchecked.

## Her own head on the worn body (2026-12-23)
- User: the model's head is a little big and its face does not move when she talks; use Zero Gravity Blaze's head.
  The face only animates when the GAME draws the head, so: `running_shoes_model_body = shoes-head.pack` (her Shoes
  body with only the head left), the model without its head (`shoes_model_glb_blender.py ... nohead`: everything the
  bone "Head" and its children carry), and motion-map.ini `pin = <Head joint>` (with `follow_bones = own`: that joint
  stands where the base joint is, so the neck meets the head the game draws).
- shoes-head.pack (`refit(..., keep_nodes={9})`): rigid sets on other nodes are dropped; a SKINNED set is kept whole
  and its points that mostly follow another node are folded onto one kept point (no area, not drawn). Her ponytail
  is in the same skinned set as the coat: cutting that set out (in the file, or at draw time by matrix slot) left
  the ponytail as loose shards far from the head [seen in pictures, both ways].
- A re-fitted body's sets all hang on node 1 and name their part by the matrix slot at +0x14 (log `SR_CR_GEARLOG`),
  so `gear_only_begin` with a node other than the gear goes by the kept node's slot (`running_shoes_model_keep`,
  `SR_GO_KEEP`: research; not used for Blaze because of the shards).
  [tested: PC pictures, intro close-up, start line, run, boost.]
- Phoenix figure, second version (user: BelBuilds' model with Norberto3D's animation): the model is one solid .stl
  for printing (1.9 million faces, upright, no bones or colours). `tools/flight_sculpture_blender.py <stl> <fbx>
  B_Left_Wing_8 B_Left_Wing_0 <out.glb> 20000 3.0 55`: thinned, leaned forward 55 degrees, a fire gradient picture,
  five bones, and the wings turned by the other bird's flap angle per frame (tip above shoulder, 0.6 of its sweep).
  Licence CC BY-NC 4.0 (recorded in release-readiness.md). [tested: Blender preview and PC race pictures.]
- Head gap (user): the model keeps its neck (points the bone "Head" itself carries up to a little above its joint)
  and the head-only pack sets the head a further 0.05 down (`HEAD_ALONE_DROP`) [tested: six intro angles].

## One model again, with hands and a mouth that move (2026-12-24)
- User: the head's colour was far off the body's, the fingers stayed splayed, and Norberto3D's own bird was better.
- Correction: Zero Gravity Blaze's head can NOT talk: it is one rigid part (joint 7) with no mouth and no jaw joint.
  The game lights it (near black on the unlit side in dark places) while our renderer lights the body. So the worn
  model is whole again (`running_shoes_model_body` off), its own head at 0.9 size (`shoes_model_glb_blender.py ... head=0.9`).
- Hands: the game shows one of six whole hands by a node status list (34-39 left, 44-49 right): 0 relaxed, 1 flat,
  2 open, 3 fist, 4 two fingers, 5 pointing [the shapes rendered from the re-fitted body; log `SR_HANDLOG=1`: fists
  while running, relaxed in the intro, flat in a boost]. motion-map.ini `finger = <L|R> <0 thumb..4> <hand> <j1 j2 j3>`:
  a followed figure's own fingers bend to the shape shown, eased over about a tenth of a second.
- Mouth: `mouth = <joint> <x y z>`: moved by the loudness of the racer's voice clip (`voice_bank_loudness`). Both
  lists are written by tools/shoes_model_follow.py from the joint names. This rig's eyelid joints carry no points
  (no blinking). Draw side only: nothing the game or an online session sees.
  [tested: PC pictures: intro, start, run, boost, flight.]

## Boost hits, smaller auras, burning phoenix (2026-12-24)
- "She hurts nobody when boosting on her Shoes" [reproduced, SR_ATKLOG, same script as Sonic's]: the hit landed but the
  rival stayed in state 5. The knockdown's kind goes by the attacker's character (`shoes_knock_type`): Blaze's rivals
  got Wave's dynamite kind, which ends at once when the attacker does not stop. A racer on its Running Shoes now gives
  kind 0 like Sonic [tested: state 22, speed 1.0 -> 0.3, attacker stays in 5, the same as Sonic's log].
- Boost flame (gx_draw_boost_aura flag 128): radius 0.85 -> 0.50 on a board, 0.38 on foot (flag 1024); round the flight
  figure (512) 1.5 -> 0.50.
- motion-map.ini `size = <factor>`: the whole figure larger or smaller about its origin (the phoenix: 0.85).
- motion-map.ini `burn = <height>` (the phoenix: 0.11): the figure's own surface burns (`cr_burn`: six layers along the
  normals, blown back, a tiling flame pattern cut harder further out, added light) over an ember tint of its colours.

## Phoenix take-off, start charge without a ball (2026-12-24)
- The phoenix was stretched over the screen for its first ~9 frames: gx_custom_racer.h posed the nodes in file order,
  but Blender's .glb does not list parents first, so a joint took its parent's place from the frame before (one level a
  frame; at a change of figure, the other figure's). Parents are placed first now, for every animated .glb [tested:
  frame by frame, 6670 on]. Two earlier guesses (the ease between poses, the blend between clips) were not it; both
  stay switched off at a change of figure / for a figure with a single clip.
- `cr_contour`: with `burn`, a thin rim of fire outside the figure's outline (its shape a little larger, set behind it);
  the flame cone round the flight figure is gone. Boost flame radius 0.62 on a board, 0.48 on foot.
- character.ini `spinball = no` (Blaze): the start charge keeps the start stance, no curled roll in Shoes jumps, no spin
  sound (A9011E00) [tested: pictures, 0 requests in the log]. The start charge's aura is orange for a character of fire
  (flag 2048, profile 5).
- motion-map.ini `ruffle = <joint> <degrees>`: hair, tail, skirt, ears blown about by the aura (start charge, boost).
- "Sonic's voice when she hits someone": the log shows only the rival's own hurt line (8199EA78 line 15, racer = the
  rival, at 818C8A90) and her own attack clip; it is Sonic when Sonic is the one hit.

## Confirm card, light, start flames, Wave at the start (2026-12-24)
- Wave's line at every race start: 8199EA78 takes r3 = the CHANNEL (4 = everybody) and r4 = the RACER; the mute read r3
  as the racer. At the start (81838C40) that is channel 4, racer 0 [log: "character 18, base 6 ... not played"].
- Confirmed Player Entry card: a character with a Shoes model of its own shows it (`registry_card_shoes_model`,
  `custom_racer_card_model`), posed in Sonic's card view (X = k_sonic_card, equal to his real card matrix). Wave's card
  base is a MIRROR image (x = -1): that was the odd quarter turn of the older card fix; it is undone for the model.
- Light on our figures: they are sent before the game's own draws set the racer's lights, so mostly the fixed light was
  used (flat, bright). The hidden draws of that racer now leave their lights for its next frame (`cr_light_note`).
- Start charge of a character of fire: orange under the green area, blue in it, all colours racing over it (profile 7).
  [all tested on PC with pictures beside Sonic's.]
- 15 fps in the maintainer's race at 01:52: another session ran four test games at once then; GPU time per picture was
  normal (15-20 ms), the wait 60 ms.

## Shadow's wings, Sonic's Power and grind boost, momentum (2026-12-24)
- Shadow's Shoes add the Fly type (`char_slots_gear_types`). Off a flight ramp (state 0x13): boost pose, wings from
  `running-shoes/Shadow/wings` on node 8 (`shadow_wings`, made by tools/shoes_wings_blender.py), a thin dark red and
  black outline of his body (racer tag 3, gx_render.c `racer_outline`) [tested: PC pictures of a real flight; he was
  put on the ramp by a poke]. `SR_WINGTEST=1`: wings while riding.
- Wings, second pass (user, 2026-12-24): in the flying pose his chest leans about 70 degrees forward, so the wings made for a
  standing body beat down-and-forward on the up stroke. tools/shoes_wings_blender.py `TILT` puts the arm edge (+X) in front, the
  feathers behind and the beat up and down. Dark outline more see-through (`racer_outline` alphas 85 / 45, were 200 / 120).
- Wings, third pass (user, 2026-12-24; replaces the beating ones above): held still like in Shadow Generations, no flapping, about 1.6
  times bigger, on the upper spine, dripping something black. Clips "fly" (wide, 4 s sway) and "boost" (closer, further back), chosen
  by motion-map.ini (0 / `1 = boost`, `shadow_wings`). The script takes the held joint angles from a local hold.json and makes the
  strands and drops itself; nothing of that game is in our files [PC pictures: riding, boost, a real ramp flight, card].
- Grind boost view (user, 2026-12-24): `boost_hold_grind` opens the field of view 30 % at once, easing to 22 % within 24 steps, back in
  a quarter of a second. Picture only, one local player [PC pictures of a computer racer's rail boost, SR_GRINDTEST=1].
- Player Entry: the card's measured view (`g_entry_view`) belongs to one racer + gear; `view_of` starts afresh on another pick. Before,
  Sonic picked after Shadow used Shadow's view for up to a second and stood outside his box [reproduced, fixed, PC pictures].
- X on Shadow's shoe card (browsing) switches "Wings", like Sonic's footwear (`appearance_kind` 2, `running_appearance1`; needs
  `wings/character.glb`, picture `wings/card.png`, made by the same script): on, the wings and the outline are out in every boost
  (`shadow_winged`), open in 12 steps, fold in 9. A flight ramp shows them either way. The confirmed card has no switch (his name
  takes both lines) [tested: PC pictures of the card, boosts with it on and off, a real ramp flight with SR_SHOES_STATS=0].
- Only Sonic's boost counts as Power (`shoes_obstacle_types`, 22 checks now, not only breakable objects); Shadow's and
  Blaze's no longer [by code; not yet seen on an obstacle].
- Sonic's grind boost (`shoes_grind_step`, 8187B944): +40 km/h over the grind's own speed, normal air cost, tap or hold;
  after it the extra fades over 600 steps, a new boost brings it back to +40, linked rails keep it. The game's own rail
  law runs without the extra (8187B418 / 8187B44C) [tested on a computer racer's rails, SR_GRINDTEST=1/2 + SR_GRINDLOG=1;
  look checked while riding, SR_GRINDTEST=3; not by hand, sound not listened to].
- Momentum out of a boost, Sonic's and Shadow's Shoes (`shoes_momentum_*`): two things slowed them, the game's easing
  above top speed (81815ABC, now x0.4) and our own coasting in rr_move_step (skipped with the stick forward). 200 -> 162
  km/h: 0.4 s before, about 5 s now. Braking, walls and hits as before. `SR_MOMENTUMLOG=1`, `SR_MOMENTUM=<share>` [PC logs].
- Hills, same two (`shoes_hill_step`, user 2026-12-24): riding without a boost, a descent adds 0.55 km/h a step x its steepness
  (sine of the slope), past top speed too but less and less (nothing at 45 km/h over), and nothing fades there; a climb costs 0.3 a step x steepness on top of
  the game's own loss; flat: the slow fade above. While boosting hills do nothing. A boost started faster than its own speed
  keeps the higher speed, fading slowly. Metal City's first descent: 178 -> 192 km/h, before 178 (first numbers, 1.6 / 0.6 / up to 320 = 232 km/h: far too much, user). `SR_HILLS=<down>,<up>` [PC logs].
- Player Entry type words (`type_words_extend`): Speed over Power (Sonic), Speed over Fly (Shadow, Blaze), browsing and
  confirmed. Sprite records are u, v, WIDTH, HEIGHT. An added character's card shows its own type and stars (8193FD54),
  not its base's [tested: PC pictures].

## Boost cost, hits in the air, rail boost look (2026-12-24, user)

- **Hold to boost, as in Sonic Frontiers** (`shoes_hold_pay`, `boost_hold.c shoes_tick`): a player boosts while B or X is held; a tap runs
  90 steps (1.5 s). Starting costs nothing by itself: every step takes tank x 41 % / 120 (`RS_BOOST_TANK_PERCENT`; 33 % was too cheap, 44 % too dear), so a
  full bar lasts 4.9 seconds at every level and a tap takes 31 % of it; any air left can start one. An interrupted boost goes
  on while the button stays down; an emptied bar needs a new press. Independent of the Hold to boost option. Computer racers keep the game's
  two seconds, paid at once. Ordinary gear: unchanged.
  - A press is remembered for 12 steps (`TAP_MEMORY`, `shoes_boost_pressed`): a tap in a step in which the game takes no boost (the air
    just before a landing) starts one as soon as it can. Scripted taps of one frame always worked; the user's quick taps by hand did not.
  - A held jump (A) ends the game's boost every other step and the held button starts it again: the step between is charged too
    (`need *= 2` after a gap of one step), so A + B costs what B costs [log: 380 a step against 367 + the jump's own drain].
- **A boost gauge, not an air tank** (`shoes_low_air`): the game compares the air with one boost's price for the red blinking, DANGER!!, two
  alarms and the shaking rider (reads listed in patches.txt); Running Gear answers 0. No red tail either.
- **Hits:** the game's own test (818980D8) needs attacker and rival both riding (racer +0x1034 = 5), so a boost in the air, in flight or on
  a rail, or at a rival who jumps, tricks or grinds, never hit. `shoes_hit_step` (818160CC, every step) adds those: reach 3, the same rival
  again after 120 steps; not in Survival / Battle (81A16CA0 = 400 / 500; a normal race is 700), own team or a rival who is protected.
  A rival with no ground under him cannot be knocked down (81891728 turns it into a fall at once): the hit is done again where he lands.
- **Start charge:** every racer has Blaze's colours, orange, then blue, then rainbow (rr_anim.c, flag 2048).
- **Flight:** the view opens 22 % for all Running Gear in state 0x13 (`boost_hold_fly`).
- **Every Running Gear boost** (`shock_step`): a ring round the racer, a ripple over the picture (PC, only while a picture effect runs; not in
  split screen) and a boom we synthesize (boost_sfx.c). Not again within 20 steps of the last boost.
- **Sonic's rail boost:** view +59 % in one step, settling at +47 %; the camera stays, so he looks far away and fast (user).
- **Shadow's wing outline:** half as wide, darker and dimmer (`racer_outline`).
- Tests: `SR_GRINDTEST=3` (rail look on the road), `SR_HITWANT=<state>` with `SR_ATKLOG=1`, `SR_FLYFOV=1`.

## Boost bar (2026-12-24)
- `gx_boost_gauge.h`: the Running Gear's boost bar at the bottom right, in place of the air meter, the game's SPEED word and digits
  inside its wide end (one view on screen). Pieces are
  copies of the air meter's plate draw with our own textures (`bg_make`), placed in 640 x 480 game pixels (`gauge_pt`), right-anchored
  in wide modes. HUD facts: air meter plates = thin parts of the 512 sheet at u 0.945-0.975, v 0.135-0.152; its frame u 0.781,
  v 0.586-1.0 (the lower 30 % is the foot under SPEED); the plate's picture part runs bottom to top (our pictures are drawn
  the other way up). `shoes_boost_meter(seat, &fill, &boosting, &ready)`; max air = racer +0x8DC + level x 0x38 + 0x1C.
  `SR_NO_BOOST_GAUGE=1`: off (the game's meter).

## An added character's own clips (2026-12-29)

`characters/<Name>/<running_shoes_model>/skate.rrskate`: the format of `running-shoes/Sonic/skate.rrskate` ("RSK2", signature 0x1D2D669A, the same 21
joints, 14 clips: idle, walk, run, dash, boost, boost left, boost right, brake, air boost, fall, jump, land, fast walk, jog; the gaits share one stride,
right foot first at the same phase). Turns are each joint's own against the T pose of its body. The height track is the hips over the road (metres of the game's
model, 0 = the rest pose): the game does not correct it. Without the file the character runs by Sonic's. Blaze's comes from tools/blazy_mix.py.

## Silver, the gear order, the launch rule (2026-12-29)

- `running_shoes_pack = native`: the added character is drawn from its own folder on Sonic's skeleton, taken from the player's own disc (no body file
  of its own needed). Silver: tools/silver_frontiers.py writes character.glb, motion-map.ini, skate.rrskate and shoes.glb.
- `graft` (motion-map.ini): puts the head of another figure on the body, `<file> <joint:joint,...> <scale> <x> <y> <z> <joints left out>`
  (gx_custom_racer.h cr_graft). Blaze wears the head of ../character.glb.
- `boost_effect = psychic` on Running Gear: cyan light along the body, faint from 100 km/h, full at 160 (`char_slots_float_light`), stronger in a boost.
- Node 5 (between hips and spine) has node 4 as its parent, not 3. A converter with 3 there counts the hips' lean twice.
- Mirror image: `rr_racer_mirrored()` = the root matrix has a negative determinant (Silver and Blaze; not Sonic, not Shadow). Drift clips and Super
  Sonic's flight lean swap sides for such a racer.
- Gear list: a character's own Running Gear is second, or right after the gears marked `list = first` (Shadow: fourth). Scripted routes:
  Sonic, Blaze and Silver RIGHT x1, Shadow RIGHT x3 with Black Shot, Black Shot II and Dark Rider installed. Not for computer racers.
- Launch rule: for 4 s after GO a Running Gear racer cannot boost (B and X) and its launch hits nobody (`shoes_blast_off`, patch 8188B13C).
- `next_rules()`: the gear order and the launch rule stay off in rooms until NET_COMPAT is above 82 (v0.16.7 is 82). Raise it with the next online release.
- Hit shouts: the attack scenes (code 818C0000-818EFFFF) play a line of the attacker's kind. `voice_attack_skip` (patch 8009A600) and
  voice_bank.c leave it out when the attacker is an added character or on Running Gear. Test: SR_HITWANT=5 SR_ATKLOG=1 SR_VOICELOG=5.
