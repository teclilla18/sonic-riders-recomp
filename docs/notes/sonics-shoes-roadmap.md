# Sonic's Shoes: roadmap and status (single source of truth)

## Shared Running Shoe boost audio (2026-12-14)

Build the optional bank from an extracted local timing and sound project with
`python tools/build_shoe_boost.py --work INPUT --out OUTPUT/shoes-boost.rrsnd`.
Place the generated bank alongside the executable's other local shoe files.
The inputs and generated PCM stay private. RBS1 stores bounded PCM16 blocks in
source sample order with rates, channel counts and loop ranges. The converter
checks the cue index, PCM hashes and pair compatibility.

`boost_sfx.c` loads the bank once. `shoe_boost.h` selects a shared ground or
Super mix in shoe_mix. Future gears can return either profile or add a mix.
The native game request is unchanged. The shelved experimental RSND is only
available with SR_BOOSTSFX=on and no usable RBS1 bank. Missing or invalid RBS1
keeps the earlier Air Shoe wind. SR_BOOSTSFX=off disables the shared bank.
Master, Effects and the existing boost gain scale playback. The legacy
boost_sound switch belongs to the shelved experiment.

One activation starts the rise, impact, sweep and wind. The slower body enters
underneath. Ground starts and air starts use different attacks. Transitions in
flight change the drive and wind balance without replaying the attack.
The mixer reads the active boost flag and ride/air state per local seat.
A brief interruption can resume the release cursor for up to three steps.
A pause freezes that cursor while the audible copy fades. Long gaps, native
interruptions and scene changes release the voices. No game state is written.

Run `cc -std=c11 -Iruntime/src tests/shoe_boost.c -lm` and execute it to test
synthetic data. An output path argument uses the local bank in the current
directory and writes stereo PCM16 at 32 kHz. Use SR_BOOSTSFX_LOG=1 and
SR_WAVOUT for actual race verification. SR_BOOSTSFX_SOLO isolates the boost.
Only the device's online seat or local human racers contribute to this mix.

## Optional Air Shoe presentation (2026-12-14)

Run `python tools/build_air_jets.py --help` for local conversion. Use extracted reference and timing
folders, the installed play directory with AJT1 and the aligned bank, the corresponding pre-alignment
RSK2, Blender and Pillow. Place the generated `shadow-air-shoes.rrjetfx` beside the shoe GLB and
`.rrjets`. Regenerate it if the skate bank is retimed. Keep all inputs and outputs private.
The converter checks the bind against all ten AJT1 anchors, emitter mapping, cue and PCM digests.
AJF1 checks the exact anchor bytes, axes, times, colors, PCM lengths and loop limits before use.
Without a usable profile Shadow keeps the old jets and Super keeps his stock footwear.

The final ankle skin and shin bend supply both meshes. Super needs the default skater model,
matching skeleton, mesh sets and material indices. His flight and ring settings stay independent.
One additive atlas draw per active foot replaces the legacy draw. Crossed flame layers use the
flame sheet and emitter lifetimes for animation, with glow at each vent, a larger halo at outlet
three and a brief toe puff. The halo approximates the light locally. No scene lighting or
normal-map distortion is added. There are no detached particles to clear.

Regular pushes share the blended dash phase. Super uses his native ride clock. Contact phases
drive the two short skate variations, with a bounded lead for attack time. Toe phases drive
the brighter pulse. The menu has a separate visual clock and no sound. Each local human gets
up to two tails and one wind loop. The loop uses the active boost flag and source sample
boundaries. Master and Effects apply. No contact sounds in flight. Surface, brake, trick and
rail audio stay native. No inputs, physics or network messages are added.

Use `cc -std=c11 -Iruntime/src tests/air_shoe_audio.c -lm` and run the result.
For local QA use SR_WAVOUT, SR_SHOTSTEP, SR_SHADOWANIM_LOG and SR_JET_TRACE.
SR_JET_TEST_AI enables the offline first seat in CPU-driven capture runs only.

## Shadow's Shoes development

Offline, rr_move_step polls running-shoes.ini before checking move_on. Shadow's skate pose can bypass rr_run_apply entirely.
At 8181633C both Shoes take the existing branch to 81816448 offline, skipping the two wheel handles at +0xF44 and +0xF48.
The animation independently starts sound AE010100 on each push (+0xF60/+0xF64). Offline, skip the sound blocks
at 818B6DDC and 818B6F44 for both Shoes. The latter resumes at 818B704C so motion selection continues.
For Shadow's idle, use rest offsets for body and hips, plant the lower body and let the upper body breathe.
Keep the same body offsets across the idle and ride transition. Blend back to native offsets between
95 and 120 km/h to preserve the high-speed stance. This only changes the rendered pose.
In rr_anim.c, Shadow's skating cadence follows the faster of two exponential curves. The start
curve rises from 0.86× to 0.92× at 120 km/h. The cruising curve runs at 1.04× at 160 km/h.
Both share the original 1.35× ceiling. The boost and idle clips use separate clocks.
Online retains the host mixer filter so the game's sound allocations stay in sync with existing builds.

The second record uses gear 42 and ownership flag 77 on GXEE8P. It starts with the Sonic's Shoes skate baseline. Local data mods can override its statistics through `[gear.Shadow's Shoes]`. The runtime uses the native Shadow skate model and motion cache. A valid `shadow-shoes.rrskate` sidecar adds retargeted rotations on the 71-node skate skeleton, with native motions for unsupported states or absent clips. `tools/bake_shadow_shoes.py` reads the supplied Blender bind rig and actions plus a locally unpacked native skate model and can accept a separately imported SA2-inspired dash. Keep those inputs, the sidecar and the Blender inspection project local.

`tools/extract_shadow_air_shoes.py` exports `shadow-air-shoes.glb` and its `.rrjets` anchors from the supplied textured bind rig and the same native skate bind. The GLB supplies the icon and the complete shoe and cuff meshes on each ankle. The two render paths use one embedded albedo. Use source foot and sock weights when isolating each shoe because the meshes cross the source bind centerline. The native mesh filter retains the calves and replaces the footwear only for the signed skate layout. In ultrawide Player Entry, the complete shoes share the native body's seat-specific projection shift. The native final ankle palettes drive placement. The confirmed preview plays the same dash data as the race using the Player Entry field clock and the game’s live skate view transform. Draw the footwear after either native character draw branch so the card projection is active. The sidecar retains periodic vertical body motion and omits cumulative travel.

Kind: roadmap + status. The spec is [docs/SONICS_SHOES_MASTER_SPEC.md](../SONICS_SHOES_MASTER_SPEC.md) (the
user's words). The animation details are in [speed-shoes.md](speed-shoes.md). The long-term frame is Track G in
architecture-roadmap.md §13. Update this file at every milestone.

Status words (spec §25): planned · researched · implemented · compiled · auto-tested · visually inspected ·
playtested · multiplayer verified · cross-platform verified · complete.

## Where the work is

- **Branch:** `claude/sonics-shoes`, pushed (from e8799de, the older branch `claude/modest-chaplygin-b6d01f`).
- **Worktree:** `.local/sonics-shoes`.
- **Base:** main 57b9c8d.
- **Build:** `ninja build/host-mingw/sonicriders.exe`, using the setup tools ninja.
- **Test runner:** `build/rrtest/run_until.py <name> <file-or-log-text> [VAR=val] [+IN=frame:button,...]`. It
  runs the scripted Metal City route minimized with the deterministic clock (local, not committed).
- **Old prototype shortcut:** Desktop "Play Running Sonic.bat" (SR_RRANIM=1, offline).

## Checkpoint 1 complete on Windows (Sonic's Shoes is a real, playable gear)

| # | Milestone | Status |
|---|---|---|
| 1 | Board trail removed | **researched + auto-tested** (2026-12-04). See "Trail" below. Applied through the gear record in milestone 3. |
| 2 | Gear research | **researched** (2026-12-04). See "Gear facts". |
| 3 | Gear registration | **implemented + auto-tested (PC)**: gear 41 in the table, Player Entry stop, owned, own flag 76, Sonic's own model; **native Player Entry card** with a 3D picture from Sonic's shoe geometry, gear-name lettering and a description in the Information box. See "Native Player Entry card". |
| 4 | Gear-driven activation (no developer variables) | **implemented + auto-tested (PC)**: rr-anim and stick movement follow racer +0xBB == the shoes |
| 5 | Movement from the stick and Auto Accelerate (F1, saved) | **PC automated** with the unlocked save. In Auto Accelerate, L or R brakes and pulling the stick back leaves acceleration on. The toggle is under F1 > Gameplay. |
| 6 | Start line | **PC automated** in Metal City. Ready stance, gameplay movement lock and ground transition at GO. The Shoes use the native paid boost at GO. |
| 7 | Energy floor | **PC automated**. A depleted meter still allows ground movement. |
| 8 | Verification and the Checkpoint 1 build | **PC** build and Desktop shortcut. Blue Star matched the release reference. Checkpoint 2 covers the rest of the skating mechanics. |

## Requirement inventory (spec → done / inherit / new)

| Area | Already done (prototype) | Inherit from the game | New work |
|---|---|---|---|
| Run animation | Gaits, IK, blends, idle, countdown stance, blast-off, F1 tuning, live ini | none | Polish, slopes, turning lean, skid |
| Render isolation | Pose swap, CPU-skin double pass, guest RAM identical | none | Keep for every new state |
| Gear | none | Skate type 1 record (Darkness/Grinder/Advantage/Cannonball family): physics, tricks, grind, trails | A new record, selector entry, name, icon, description, Sonic-only mask |
| Board trail | none | Gear record exhaust-trail count | Count 0 in our record |
| Movement | Stick-capped speed (offline, player 1) | Skate acceleration | All humans, deterministic, Auto Accelerate |
| Start line | Stance late in the countdown, launch | Race-start state machine | Lock to GO, boost at GO, skip board jump, energy visible |
| Boost Energy | none | Air system | Floor, relabel, economy (Checkpoint 2) |
| Tricks | Five original poses (experimental, kept) | **Skate trick animations and logic** | Blend run to trick to run |
| Super Sonic | Riders Rebuilt Super Sonic exists (character 11, `lv_*`) | Super model on the disc | Transformation state, drain, 20-ring boost (Checkpoint 3) |
| Animation Studio | Blender plan approved | none | Checkpoint 4 |
| Multiplayer | Render-only parts are cosmetic | NET_COMPAT gating | Sync every gameplay value (Checkpoint 5) |

## Gear facts (USA rev 0, PC RAM dump at a race, 2026-12-04) [confirmed]

- **Gear table** 0x819EA240: 41 records of 0x1D0. Field layout as in the public TE `gear.hpp`, which matches
  vanilla for these fields:
  - +0x00 character mask;
  - +0x04 type (0 board, 1 skates, 2 bike);
  - +0x05 model / flag index;
  - +0x06 shop cost;
  - +0x0C acceleration, +0x10 top-speed modifier, +0x14 off-road;
  - +0x60 special flags;
  - level blocks at +0x68 / +0x84 / +0xA0 (0x1C each: max air, passive drain, drift cost, boost cost, tornado
    cost, drift dash, boost speed);
  - +0xC8 two 0x84-byte exhaust-trail records (cruising, tricking).
  Right after record 40 comes other data, so the table cannot grow in place.
- **Types:** 0 for gears 0–24, 2 (bikes) for 25–34 (models 40–49), **1 (skates) for 35–40** (Darkness, Grinder,
  Advantage-S/F/P, Cannonball; models 70–75). Darkness and Cannonball masks (0x777F) include Sonic.
- **Selector** 0x819D55F8 (walked by the code at 81999080): 54 entries (u16 model/flag index, s16 character), in
  Player Entry order. Flag 0 means a character's own board (character in the second half); others use -1.
  Entries go 1–24, 40–49 and 70–75.
- **Save status bytes** 0x81AAD348 + flag index (bit 0 owned). Indices 0–75 are used. The save struct keeps
  +0x348..+0x39F before the character bytes at +0x3A0, so **flag indices 76–87 are free**.
- **REL layout:** linked at 0x81800000, bss 0x819FF380 + 0xBA6F4, ending 0x81AB9A74. Guest RAM is backed to
  0x81C00000, so **0x81AB9A74–0x81C00000 (~1.3 MB) is unused**. A grown table can live there.
- The table base is built with `lis/addi` pairs (about 40 sites, e.g. 8180FDBC, 818C2E88, 8183D0D0...). The REL
  relocations are applied statically by `tools/recomp/gcrecomp.py` (`rel.link(REL_BASE)`).

## Trail [confirmed, PC, 2026-12-04]

The glowing streak is the gear's **exhaust trail**:

- trail record +0x81 = trail count; boards have 1 trail, skates 2 (one per foot);
- the cruising record is at +0xC8 and the tricking record at +0x14C.

`SR_POKEAT=3000:819EA389:00,3000:819EA40D:00` (Blue Star's counts set to 0), with the same route, camera 5,
boost at 8610 and frames 8580/8640: the streak is gone. Only the rows where the streak was differ (552–690), and
the rest of the frame is identical. Decision: Sonic's Shoes' record has both counts 0. Other gears keep their
trails.

## Gear registration design (milestone 3)

1. **Grow the tables without fixed addresses.** The recompiler gets a generic "data move" option in
   `config.yml`: relocations whose target lies in a named data range are retargeted to a new address in the free
   area above the REL bss, with the same offset. Two moves are needed:
   - gear table → new base, with room for 41 + N records;
   - selector → new base, 54 + N entries.
   At link time the runtime copies the original records there (the disc data stays the player's own) and appends
   the shoes record.
2. **Counts:** find the code that bounds gear ids (41) and the selector walk (54), and patch those compares to the
   discovered counts in `patches.txt`.
3. **The record:**
   - cloned at run time from the first skate record (type 1) whose mask includes Sonic;
   - mask = Sonic only, flag/model index = the first free index (76);
   - name and description from our string table, stats from a central balance header;
   - exhaust-trail counts 0.
4. **Ownership:** status byte for index 76 set "owned" in memory only when a save loads (as the Chaos Emerald
   unlock in game_mods.c does).
5. **Name, icon, description in Player Entry:** find how the selector entry's name and picture are drawn
   (texture atlas per model index?). Our name is drawn as text; the icon is built at run time from Sonic's shoe
   texture decoded from the player's disc.
6. **Editions:** the move is configured per game id (config/GXEE8P). An imported edition without that config
   keeps its own tables, and the shoes are not offered, with a log line.
7. **Model:** the skate model for index 76 must load. Map the model id to the cloned skate's model files, or skip
   the gear model draw, because rr-anim hides the gear nodes anyway.

Open questions for milestone 3:

- where the names and pictures come from;
- how the racer's gear id is derived from the selector's flag index (a search on +0x05?);
- the gear shop and the "Default" per-character flag 0 rules.

## Milestone 3 progress (2026-12-04)

**Done:** recompiler data moves. `config/GXEE8P/moves.txt` lists `FROM SIZE TO CAPACITY NAME`.

- `tools/recomp/gcrecomp.py` (`_load_moves`, `_retarget`, `_check_moves`) and `tools/gcbin.py`
  (`Rel.link(retarget=)`) retarget every relocation into a moved object. The runtime does the same in
  `loader.c` (`rel_retarget`), copies the linked bytes and calls `rel_moves_linked()` (`shoes_gear.c`, empty
  for now).
- `_check_moves` refuses a `lis` shared between a moved and an unmoved access.
- Gear table → 0x81AC0000 (room for 64 records). Selector → 0x81AC8000 (room for 128 entries). 75 HA/LO pairs
  are retargeted, with no shared halves.
- [auto-tested, PC] Menus and the Metal City race give frames 8580/8640 byte-identical to the unmoved build.
- Note: the build's recomp rule did not rerun on its own. Run
  `py -3 tools/recomp/gcrecomp.py config/GXEE8P baserom build/gen` after changing moves.txt or gcrecomp.py.

**Found (code_032 region, Player Entry):**

- **Gear id from a selector entry:** 13 loops search the gear table for model == flag index, bounded by
  `cmplwi 41`:
  - 8199326C, 819932A8, 819934A8, 819934E4, 81993668, 819936A4, 819937A4, 81993970;
  - 81993C94, 81993CD0, 81998D20, 81998F3C, 819992C8.
  Other compares with 41 are not gear-table loops (8199311C walks 41 halfwords; 8192257C and 8003E11C are
  unrelated).
- **Gear to selector index:** 81997CDC–81997D18 walk the 54 selector entries (`cmplwi 54` at 81997CF0 and
  81997D14) and store the index at work +0xB4.
- **The panel's picture and name are two sprites per selector index:** `0x39 + 2*idx` and `0x3A + 2*idx`
  (81997D44–81997D64, stored at +0x88/+0x8A/+0x94/+0x96).
- **The cursor index is `(s8)p[0x0B] * 18 + (s8)p[0x0F]`** (81998C14–81998C30). That is 3 x 18 = 54, so the
  scroll keeps a "row" and "column" internally; the screen shows one gear at a time with left/right.
- The availability check is 81998C3C: flag 0 means the character is unlocked, else the status byte +0x348 bit 0.
- The object right after the selector (0x819D56D0, a byte table used when +0x?? == 2) is not part of it and
  stays in place.

Steps 1-4 and 6 of the old cold-start list are done (commits 8616e59, 683d995). Step 5 (sprites) is open.

## Hand-over (2026-12-04, Claude to Codex)

**Done on `claude/sonics-shoes` 683d995** (all PC, scripted Metal City route, minimized and silent):

- `config/GXEE8P/imm.txt` + `_load_imm` in gcrecomp.py: the 13 shop loops go 41 -> 42 and the Player Entry cycler's
  wrap (819415DC, 819415F4) 40 -> 41. The random gear pick (mulli 41 at 81941614) stays 41: CPU racers never draw
  the shoes.
- moves.txt also moves the gear -> flag table (0x819D38B0, 41 bytes). `mods_data.c relocate()` follows moved
  objects (gear-stat mods and Gecko codes wrote the old copy since ad53ed9).
- `shoes_gear.c`: the record (gear 41, flag 76, Sonic only, type 0, no cost, no trails), owned every frame,
  `shoes_racer_on()`, `shoes_path()` (PS76 -> PS00 at DVDConvertPathToEntrynum 80012EA8), Player Entry
  "seen" hooks (81941060 r31, 81940830 r4) for the overlay panel (`menu.cpp shoes_box`).
- The first build used type 0 because type 1 drive motions displaced parts of the procedural rig. The current
  build retains the cloned skate's type and uses Sonic's PS00 model. For race poses, the running rig derives
  joint offsets from bind matrices and uses unit scale for those joints. Advanced tricks remain Checkpoint 2.
- [auto-tested] Player Entry RIGHT stops on the shoes; race racer0 +0xBB = 41; race loads; rr-anim draws him.

**Test-runner caveat:** with `+IN=3700:RIGHT,3708:-RIGHT` the pick worked in runs race4/st1 but missed in
race5/st2 (same build): Player Entry timing is not fully deterministic. Check the out.txt for
`[shoes] file PS76 served` before trusting a frame. Poking +0xBB at frame 5000 does not work (no file line).

**Start line findings (milestone 6):**

- Racer +0x1034 state: 1 = on foot before the line, 5 = racing, 6 = air, 8 = finish. Setter
  `f_818D1AAC(racer, state)`; the state-1 routine is `f_81872A6C`; it calls the setter 1 -> 5 at 81872CEC
  (animation 70 starts on that path) when +0x102A is set.
- Without help the shoes racer leaves state 1 at step 796 (he walks to the line like any board racer, then
  the game's blast-off). GO is at presented frame ~7946 (scene step 301) in the scripted route (the old
  "VI 8305" was wrong).
- `SR_POKEAT=8306:81A0E76A:01` (racer0 +0x102A = 1 at GO) moved 1 -> 5 to step 662, then 5 -> 6 at 695 and
  6 -> 5 at 728 (a short hop: the "board jump" to remove). Not yet seen with the shoes actually picked.

**Next steps (exact):**

1. Rerun the start-line test until the out.txt has the PS76 line:
   `py -3 run_until.py st4 build/shot_8640.png +IN=3700:RIGHT,3708:-RIGHT SR_POKEAT=8306:81A0E76A:01 SR_SCREENSHOT=8200,8320,8640 TIMEOUT=500`
   (in `build/rrtest`; it sets SR_NOAUDIO=1 and runs minimized). A temporary state log helps:
   patches.txt `818D1AAC before shoes_dbg_state(c->r[3], c->r[4], c->lr);` with a small logger in shoes_gear.c
   (removed before commit).
2. In code: when a shoes racer is in state 1 and the countdown reaches GO, set +0x102A (patch in f_81872A6C or
   a per-frame check in `shoes_gear_frame`); skip the 5 -> 6 hop (or keep him grounded) so there is no board
   jump; lock stick movement in rr_run.c until GO; buffer a boost press for GO.
3. Stance from the countdown start (rr_anim stance currently starts late).
4. Energy floor (milestone 7): when air reaches 0 a shoes racer keeps running (find the air value and the
   "out of air" state switch; clamp for shoes racers only).
5. Regression: same route without the RIGHT press must give frames identical to main's build.
6. Desktop shortcut "Play Sonic's Shoes - Test Build" -> `.local/sonics-shoes/build/host-mingw/sonicriders.exe`
   (no developer variables); keep the old "Play Running Sonic.bat" as the fallback; user instructions in the
   Checkpoint 1 format of the spec.
7. Sprites (old step 5): name/picture for gear 41 still collide with Sonic's default (u16 table 0x819D37F8,
   index gear-1, or 40+char for gear 0).

## Checkpoint 1 Windows build (2026-12-04)

- The race director marks GO when its progress reaches race kind + 3. The Shoes keep native standing-state
  setup during the countdown and suppress the stock run-up. On GO the start hook takes the grounded path
  without the mount animation or the launch-line speed bonus. The track updates lap +0x102A at the gate.
- B and X use the native boost path. A held button or a tap in the final 20 simulation steps can fire at GO.
  The active gear level determines the price. The HUD uses the race's existing gauge.
- The fuel updater keeps one internal unit at depletion for the Shoes. The gauge displays empty and ordinary
  boost costs still apply.
- The Desktop shortcut **Play Sonic's Shoes - Test Build** opens **Play Running Sonic.bat**. The batch file
  launches the local disc from `build/play`, enables right-stick camera look and uses the unlocked save in that folder.
- PC verification used the minimized, silent Metal City runner in `build/rrtest`. The PS76 marker confirms
  Shoes runs. The ordinary-gear run omits the RIGHT press and uses Blue Star. It matched six PNGs byte for
  byte against the v0.12.1 Windows reference, whose runtime, recompiler, and configuration match
  `origin/main` at 57b9c8d. All 2,832 compared gameplay samples matched across the countdown and early race.
- The Shoes held the same position throughout 300 sampled countdown steps in both manual and Auto Accelerate
  runs. The held B test reached 200 km/h at GO in the ground state. It initialized the native 120-step boost
  timer, charged 22,000 air once at launch and used Hold to boost for the extension. The manual run kept
  accelerating after a zero-air injection and coasted when the stick was released. The skating-type short-tap
  run released B before GO and verified the native 120-step boost and one charge.
- The local playtest writes `sonicriders.log` under `build/play`. Automated runs write `out.txt` in their
  respective runner directories.

## Native Player Entry card (requirement since 2026-12-04, user correction)

**Rule:** Sonic's Shoes is a native Extreme Gear entry. Its name, picture, description and stats appear in the
game's own Player Entry card, fonts and Information box, before the gear is confirmed. No overlay, no custom
selection screen, no text replaced on another gear, no developer toggle. The F1 overlay is only for optional
settings (Auto Accelerate, animation tuning, developer tests). See the master spec, "Native Extreme Gear integration".

How it works (`runtime/src/shoes_gear.c`, "Player Entry" section; hooks in `config/GXEE8P/patches.txt`):

- The card is the game's Sys2d object (0xC0 bytes): +0x40 sprite data, +0x44 texture list, sprite slots +0x88
  (picture), +0x90 (name, browse path), +0x8E (name, confirmed path). Sprite record 0x14 bytes {u32 texture,
  f32 x, y, w, h}; texture entry 0x40 bytes (+0x10 GXTexObj, +0x30 image - 0x20).
- On first sight we copy the menu's texture list and sprite list to free RAM (0x81B00000 / 0x81B08000), add
  the picture texture, the fallback label and the C4 lettering when its atlas is recognized, then append two
  sprites and repoint the object. Hooks: browse 81940898 (gear r27, picture r12, name r4), confirmed
  81940274 (gear r10, name r0), description 81940418 after (gear r7, text id r30). Other gears untouched.
- Description: a new string in the menu font's string table (subfont 1, 801AFCA8: copied to 0x81B10000, count
  +1, string at 0x81B14000). Glyph pairs (0x40 | width, cell); 0x80 0x02 space, 0x80 0x01 newline, 0x80 0x00 end.
  The game's box wraps mid-word, so our text carries its own line breaks (4 lines fit).
- Name label: a 94 x 15 sprite assembled from the native gear-name atlas with its original palette. The
  fallback uses the menu's glyph strip when its hash is recognized.
- Picture: `gear_icon_render` supersamples textured geometry into straight RGBA, then the runtime writes a
  128 x 128 GX RGBA8 picture. The game's streaming decompressor unpacks PS00 at menu time. The virtual disc
  allows a mod's PS00 replacement to supply the model. On PC the stock model yielded 416 shoe triangles and
  two textures. The card displays them at 60% fill. An explicit mesh selection can render a converted gear
  model through the same API. It uses zero-based sub-object and mesh-set indices and keeps the model's layout.
- Online: all card hooks do nothing in a netplay session (the gear stays hidden online until Checkpoint 5).

## Animation coverage table (spec §8). Keep current.

| State | Source | Status |
|---|---|---|
| Standing, breathing | custom | implemented, previously visually inspected; four fresh PC angles captured at 0 km/h |
| Walk / jog / run / sprint / boost | custom | implemented, previously visually inspected; fresh PC 0–200–0 km/h pose sweep confirms the arms-back latch |
| Local two-player ready screen | custom for the Shoes | PC scripted check with P1 Shoes and P2 stock gear. P2 matched the Blue Star control pixel for pixel in all four frames. |
| Countdown stance, ready, blast-off | custom | implemented. The Shoes enter the stance with the countdown and transition to ground running at GO. |
| Coasting to a stop (stick released) | custom | implemented, auto-tested (159 to 136 km/h) |
| Air launch / ready-to-land | custom | implemented |
| Skate ramps and tricks | native skate rotations and body movement on the Shoes rig | implemented and PC-tested in Metal City |
| Turning lean, skid, brake | none | missing |
| Grind, damage, respawn, finish, results | none | missing (Checkpoint 2) |
| Super Sonic states | none | missing (Checkpoint 3) |

## Decisions (reversible, documented)

- The trail is removed through the gear record, not a render hack.
- Online: Sonic's Shoes stays hidden in online rooms until its gameplay values are synchronized (Checkpoint 5).
- The prototype's own trick poses are kept as experimental material. Inherited skate tricks become the default.

## Failed approaches

- Hiding the six race-only draw tasks to find the trail: the trail is not drawn there. It comes from the gear's
  exhaust-trail data.

## Hand-over (2026-12-04 late, Claude to Codex): read this first

Done and tested on PC this session (claude/sonics-shoes, unlocked save):
- **3D gear picture** [confirmed, PC]: `runtime/src/gear_icon.c` (new, generic) renders the pair of shoes from Sonic's
  own racer model at menu time (PS00 unpacked by the game's decompressor, see `sheet_preload` in shoes_gear.c):
  skinned body feet + rigid toe/heel mesh sets, own textures (GVM archive after NEND), 3/4 view, 3x supersampled,
  straight RGBA 128x128 into NATIVE_PIC. Format notes are in the file's header comment. Log: `[gearicon] feet
  rendered from the racer model: 416 triangles, 2 textures`. The old flat texture crop, SHEET_HASH and the
  GXInitTexObj hook (80031E2C) are removed. View: `k_view` in shoes_gear.c {yaw -60, pitch 20, roll 12, cut 0.21,
  stagger dx 0.05 dz -0.18, fill 0.80}.
- **Name** in the game's own gear-name lettering [confirmed, PC]; **ready-screen preview** runs (menu mode of
  rr_run) and backing out to Blue Star restores the skate preview [confirmed, PC, back1].
- **Arms-back latch** (spd_armsback_on 122 / off 106) [likely, PC sweep: arms stay back through 108-132 km/h].
- Tests now use the **unlocked online save**: `build/rrtest/card.raw` (copied from the online test folder's
  saves/card_a.raw; run_until.py copies it into every test). Route changes with it: the "start with Game Data 01?"
  prompt costs one A, so character confirm is A at 3750 and gear confirm A at 4000; the Shoes are **LEFT** of Blue
  Star (`+IN=3950:LEFT,3958:-LEFT`, highlighted frame 3990). Old scripts (RIGHT at 3700) need moving.
- Player copy: `build/play/` (exe, SDL2.dll, saves/card_a.raw = unlocked save); Desktop `Play Running Sonic.bat`
  starts it. Refresh with `cp build/host-mingw/sonicriders.exe build/play/` when the user is not running it.

Next steps, in order:
1. Picture overlaps the right arrow and the card's bottom edge: shrink the picture sprite rectangle (sprite record
   for g_pic_sprite in native_install: w/h/x/y) or lower `fill`; check against Blue Star's frame; no overlap with
   name, stats or arrows. Then verify highlight (3990) and confirm.
2. Clean standing views (front, side, rear, 3/4) and a fresh speed sweep with the unlocked-save route.
3. Multi-player ready screen check; docs: HISTORY entry, CHANGELOG (3D picture, lettering, preview, arm latch),
   STATE.md, coverage table; master spec "Native Extreme Gear integration" (3D picture done).
4. Framework: gear_icon.c is the seed of the Custom Extreme Gear Manager's icon generator (architecture-roadmap
   12.1): next, accept a mesh selection from a gear package instead of "feet below a cut".

### Windows follow-up (2026-12-04, Codex)

- Set picture fill to 60% from 80% with the same native quad. At frame 3990, the before/after difference is
  confined to the picture area. Blue Star was captured at the same frame. Confirming at input field 4000 loaded
  PS76 and started the running preview. The renderer refactor reproduced the resized highlight byte for byte.
- The unlocked-save Metal City route captured four standing angles at frames 8050, 8090, 8130 and 8170 with a
  side camera and model yaw. The forced pose speed swept from 0 to 200 km/h and back to 0. The latch turned on at
  filtered 122.5 km/h (raw 128.5), stayed on through the 108–132 km/h swings, and turned off at filtered
  105.6 km/h (raw 99.6).
- With two local controllers, P1 ran in the ready screen. The P2 half at frames 3990, 4100, 4360 and 4500
  matched the same route with P1 on Blue Star.
- `gear_icon_render` accepts sub-object and mesh-set indices for a converted gear model. A synthetic Windows
  fixture rendered either of two meshes and the pair, and rejected missing and duplicate indices. The package
  importer and manifest wiring remain future work.

### Checkpoint 1 feedback (2026-12-04)

- The unlocked-save Auto Accelerate route holds the stick back at input fields 8100–8179. The old build
  stood at 0 km/h at frame 8160; the corrected build showed 129 km/h. L and R each slowed Sonic and releasing
  them resumed acceleration. Manual stick braking is unchanged. Both desktop launch paths use the unlocked
  save and enable right-stick camera look.
- A skating-type probe with PS00 showed detached parts in race play. Using bind-pose offsets and scales for
  the running rig closed the visible gaps in standing, running and airborne captures. The native ready
  preview used the existing menu pose throughout.
- The final track test held position for 300 countdown steps. A released B tap launched at 200 km/h, set the
  120-step timer and charged 22,000 energy once. The HUD stayed on lap 0 at GO and reached lap 1 at the first
  gate crossing. With forced depletion, Sonic stayed grounded and accelerated from 75 to 100 km/h. Blue Star
  matched the release reference across six PNGs and 843 complete gameplay samples.
- The next hands-on check is how the acceleration, boost and skating-type handling feel in a normal race.
  Checkpoint 2 covers inherited tricks, rails, damage and recovery.

### Original boost aura (Windows)

Three procedural energy arcs sweep around Sonic while the Shoes are actively boosting. The effect follows
the racer in the 3D view. The renderer queues it with the racer draw, uses additive vertex colors and restores
the graphics state before returning to the game. The first-person camera hides the effect close to the eye.
Windows chase and side captures show the arcs during boost. The isolated comparison matched 716 complete
gameplay samples with the pre-effect build.

## Checkpoint 2 (in progress)

- The Shoes now blend into the game's skate rotations and body motion on trick ramps and keep that pose
  through the native landing sequence. The running rig retains the model's bind proportions and hides gear.
  The blend enters over five game steps and returns to running over eight. The experimental procedural trick
  loop is still available through the original prototype. Ordinary jumps keep the procedural air pose.
- The Windows Metal City ramp route with rightward stick input passed through state 8, recorded
  native animations 73, 11 and 13 and returned to ground running. All 841 complete sampled gameplay states
  matched the Checkpoint 1 build. A neutral ramp route reached state 15 and animation 17, then returned to
  running with the game's rank C and +20 Air. A separate A-button jump exercised states 5 → 6 → 5.
- Next, capture rail grinding, braking and skidding, damage, respawn and recovery on representative routes.
- Finish-line crash [confirmed, Windows Metal City]. Seeding the final lap and crossing the real finish gate
  reproduced the player crash in the original build. The reverse animation-event scan now checks that its
  table is present and fits in guest RAM before reading it. The same finish route survived on the Shoes and
  on Blue Star. This addresses the crash while finish and results animation polish remains open.
- Windows Metal City controls [confirmed]. At rest, clear the pending native acceleration along with speed.
  Manual mode held position before movement and after coasting. Trigger input with lateral steering now
  leaves drift entry to the game, and the speed cap also yields to the native drift-dash request. The left
  and right scripted drift turns stayed above 80 km/h where the prior build reached 0 km/h. A straight trigger
  press still braked. A charged drift-dash release and physical-controller stick thresholds remain unverified.
- Player Entry icon [visually checked, Windows]. Darkness was the framing reference. The renderer now
  depth-tests both triangle windings so it keeps the near surfaces of mixed-winding shoe meshes. The same
  two textures decoded in both runs. The view aligns the feet from their splayed bind pose, uses a steeper
  three-quarter tilt, and keeps both shoes inside the card at 63% fill. This is separate from in-race seams.
- Manual backward walking [confirmed, Windows Metal City]. Pulling back brakes forward motion, then ramps
  up to 24 km/h backward at full stick. The walking cycle plays in reverse. Releasing the stick settles
  to zero speed and fixed position. Holding forward resumes running, and Auto Accelerate keeps moving
  forward with the stick held down. A side-view screenshot confirmed a 024 speed display in reverse.
- Stationary steering [confirmed, Windows Metal City]. Apply a wider horizontal dead zone to the
  Shoes below 1 km/h. A full-air replay held heading during short left and right taps. A deliberate
  turn from rest and gentle steering while moving both still worked.
- Open: let the Shoes break eligible Power-type obstacles only while actively boosting.


### Custom Player Entry card on Windows

An enabled pack can supply `mods/<pack>/gear/Sonic's Shoes.glb`. The card reads the two named shoe objects from the GLB, applies their Blender object transforms, samples their embedded PNGs and uses the existing stock-skate view. Reopen the game after changing the file. When no pack provides a usable model, the card uses the disc racer. The race model still uses the native racer.
