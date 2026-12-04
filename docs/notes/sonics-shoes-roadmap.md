# Sonic's Shoes: roadmap and status (single source of truth)

Kind: roadmap + status. The spec is [docs/SONICS_SHOES_MASTER_SPEC.md](../SONICS_SHOES_MASTER_SPEC.md) (the
user's words). The animation details are in [speed-shoes.md](speed-shoes.md). The long-term frame is Track G in
architecture-roadmap.md §13. Update this file at every milestone.

Status words (spec §25): planned · researched · implemented · compiled · auto-tested · visually inspected ·
playtested · multiplayer verified · cross-platform verified · complete.

## Where the work is

- **Branch:** `claude/modest-chaplygin-b6d01f`, pushed.
- **Worktree:** `.claude/worktrees/modest-chaplygin-b6d01f`.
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
| 3 | Gear registration | planned. Design below. |
| 4 | Gear-driven activation (no developer variables) | planned |
| 5 | Movement from the stick and Auto Accelerate (F1, saved) | movement **implemented** for the prototype (`rr_move_step`); the toggle is planned |
| 6 | Start line: stance from the countdown start, lock until GO, boost at GO, no board jump | the stance and blast-off are **implemented** (late stance); the rest is planned |
| 7 | Energy floor (zero Air keeps him running) | planned |
| 8 | Verification and the Checkpoint 1 build | planned |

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

## Animation coverage table (spec §8). Keep current.

| State | Source | Status |
|---|---|---|
| Standing, breathing | custom | implemented, visually inspected |
| Walk / jog / run / sprint / boost | custom | implemented, visually inspected |
| Countdown stance, ready, blast-off | custom | implemented (late start; must begin at countdown start) |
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
