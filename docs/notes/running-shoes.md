# Running Shoes: one table, one folder, one switch

Since 2026-12-14 (user: "they should all be in one place in the game's files and in one place in our own menu",
branch `claude/running-shoes-unify`). Older plans and animation facts: [speed-shoes.md](speed-shoes.md),
[sonics-shoes-roadmap.md](sonics-shoes-roadmap.md).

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

## Adding a character

1. Append a row to `k_rs[]` (character id from `game_addrs.h`, folder name, gear name, description, style).
2. Raise `RS_MAX` and give the new card slot its texture/sprite/font entries in `shoes_gear.c` (`native_install`,
   `native_art`: today two slots, `SHADOW_PIC`/`SHADOW_LABEL`/`SHADOW_TEXT` are slot 1); check the moved gear
   tables have room (`moves.txt` caps; the log says "no room").
3. Put its files in `running-shoes/<Folder>/`. A new way of moving needs a new style in the animation code.
4. Online: a new row adds a gear id, so bump NET_COMPAT.

## Tested (2026-12-14, PC, scripted Metal City, game AI drives player 1)

See docs/HISTORY.md 2026-12-14.
