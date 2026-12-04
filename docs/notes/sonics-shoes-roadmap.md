# Sonic's Shoes: roadmap and status (single source of truth)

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

## Current checkpoint: 1 (Sonic's Shoes is a real, playable gear). In progress.

| # | Milestone | Status |
|---|---|---|
| 1 | Board trail removed | **researched + auto-tested** (2026-12-04). See "Trail" below. Applied through the gear record in milestone 3. |
| 2 | Gear research | **researched** (2026-12-04). See "Gear facts". |
| 3 | Gear registration | **implemented + auto-tested (PC)**: gear 41 in the table, Player Entry stop, owned, own flag 76, Sonic's own model; name/picture sprites still the default gear's (an overlay panel shows the name). See "Hand-over" |
| 4 | Gear-driven activation (no developer variables) | **implemented + auto-tested (PC)**: rr-anim and stick movement follow racer +0xBB == the shoes |
| 5 | Movement from the stick and Auto Accelerate (F1, saved) | **PC automated** with manual and saved Auto Accelerate settings. The on-screen toggle is available under F1 > Gameplay. |
| 6 | Start line | **PC automated** in Metal City. Ready stance, gameplay movement lock and ground transition at GO. The Shoes use the native paid boost at GO. |
| 7 | Energy floor | **PC automated**. A depleted meter still allows ground movement. |
| 8 | Verification and the Checkpoint 1 build | **PC** build and Desktop shortcut. The stock Blue Star control matched the reference. Dedicated shoe icon and skating type remain open. |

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
- Why type 0 and Sonic's own model: the skate model (PS70) and type 1 make the game draw the head/quills in
  its skate pose over rr-anim [confirmed, PC]. Inheriting the skate tricks needs that solved (Checkpoint 2).
- [auto-tested] Player Entry RIGHT stops on the shoes; race racer0 +0xBB = 41; race loads; rr-anim draws him.

**Test-runner caveat:** with `+IN=3700:RIGHT,3708:-RIGHT` the pick worked in runs race4/st1 but missed in
race5/st2 (same build): Player Entry timing is not fully deterministic. Check the out.txt for
`[shoes] file PS76 served` before trusting a frame. Poking +0xBB at frame 5000 does not work (no file line).

**Start line findings (milestone 6):**

- Racer +0x1034 state: 1 = on foot before the line, 5 = racing, 6 = air, 8 = finish. Setter
  `f_818D1AAC(racer, state)`; the state-1 routine is `f_81872A6C`; it calls the setter 1 -> 5 at 81872CEC
  (animation 70 starts on that path) when +0x102A is set.
- Without help the shoes racer leaves state 1 at step 796 (he walks to the line like any board racer, then
  the game's blast-off). GO is around VI 8305 (step ~647).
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
  setup during the countdown and suppress the stock run-up. On GO the start update sets racer +0x102A and
  enters the normal ground state without the mount animation or the launch-line speed bonus.
- B and X use the native boost path. A held button or a tap in the final 12 simulation steps can fire at GO.
  The active gear level determines the price. The HUD uses the race's existing gauge.
- The fuel updater keeps one internal unit at depletion for the Shoes. The gauge displays empty and ordinary
  boost costs still apply.
- Player Entry hides the colliding stock card and uses the Shoes panel for the name and description. The dedicated icon made from Sonic's own
  shoe art remains open. The gear still uses the board type with the skate record's stats until the skate
  model's rigid draw passes work with the running pose.
- The local Desktop shortcut is named **Play Sonic's Shoes - Test Build**. Its target is
  `build/host-mingw/sonicriders.exe` in this worktree. It launches using the local disc and this worktree's
  own saves and settings. **Play Running Sonic.bat** remains available as the previous prototype.
- PC verification used the minimized, silent Metal City runner in `build/rrtest`. The PS76 marker confirms
  Shoes runs. The ordinary-gear run omits the RIGHT press and uses Blue Star. It matched six PNGs byte for
  byte against the v0.12.1 Windows reference, whose runtime, recompiler, and configuration match
  `origin/main` at 57b9c8d. All 2,832 compared gameplay samples matched across the countdown and early race.
- The Shoes held the same position throughout 300 sampled countdown steps in both manual and Auto Accelerate
  runs. The held B test reached 200 km/h at GO in the ground state. It initialized the native 120-step boost
  timer, charged 22,000 air once at launch and used Hold to boost for the extension. The manual run kept
  accelerating after a zero-air injection and coasted when the stick was released. The short-tap buffer
  still needs a dedicated race test.
- The local playtest writes `sonicriders.log` in this worktree when launched from the shortcut. Automated runs
  write `out.txt` in their respective runner directories.

## Animation coverage table (spec §8). Keep current.

| State | Source | Status |
|---|---|---|
| Standing, breathing | custom | implemented, visually inspected |
| Walk / jog / run / sprint / boost | custom | implemented, visually inspected |
| Countdown stance, ready, blast-off | custom | implemented. The Shoes enter the stance with the countdown and transition to ground running at GO. |
| Coasting to a stop (stick released) | custom | implemented, auto-tested (159 to 136 km/h) |
| Air launch / ready-to-land | custom | implemented |
| Tricks | custom poses (experimental); **target: inherited skate tricks** | to do (Checkpoint 2) |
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
