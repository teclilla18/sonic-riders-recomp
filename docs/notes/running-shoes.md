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
- Off with Original Rules, in recordings made before it (`REC_RUNNING_GEAR_STATS`), and in tests with `SR_SHOES_STATS=0`. NET_COMPAT 51.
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
