# Imported editions: which Riders Rebuilt features work (2026-12-03)

An imported edition is a GameCube disc image whose executable is one relinked DOL (tools/import_edition.py,
launcher Mods > Game Editions). It is translated page by page (tools/recomp/edition.py) and runs with
hardware-level interrupts (SR_STANDALONE_DOL builds). Nothing sits at the retail addresses, so every feature
that reads or patches retail code or data (config/GXEE8P/patches.txt, hle.txt, runtime/src/game_addrs.h)
needs a generic replacement. Rule (user, 2026-12-03): every Rebuilt feature should work with editions, except
character and game stat changes, which the edition controls.

## Status per feature

| Feature | How it works in vanilla | Editions | Status |
|---|---|---|---|
| Resolution, anti-aliasing, sharpness, colour, per-pixel light, field of view | renderer | same code | works (not each checked) |
| Settings overlay, controls remapping, screenshots, bug report | runtime | same code | works (user used overlay + bug report in a race) |
| Texture packs (Dolphin format) | texture hashes | same code | untested |
| Fit to screen: wide 3D view | camera aspect patch (fn_800645DC) | gx.vert divides perspective x by k (GX_WIDE_GAME_43) | works |
| Fit to screen: HUD at the edges in races | game mode / race phase addresses | gx_world_view(): 1200+ perspective draws/frame for 8 frames | works (captures 2026-12-03) |
| Bloom in races only | game mode address | gx_world_view() | implemented, bloom seen in race captures |
| Frame-drop reports (races) | in_race from game mode | gx_world_view() | implemented, bloom seen in race captures |
| Results screen rows kept together | race phase address | not yet: world view stays on over results | open |
| Player Entry models in wide modes (#35) | menu screen address | off | open |
| Frame rate modes (30 fps fallback, keep speed), PC in-between pictures | frame end hook (hle_frame_end) | off: needs a generic frame end (XFB copy) | open |
| Hold to boost, Auto spin, speed view (boost FOV) | racer state + patched boost tick | off: need the racer's state found generically | open |
| Online play (LAN, relay, rooms, chat) | lockstep + racer/menu addresses + deterministic clock | off (netplay_init not called) | open, largest item |
| Update check | GitHub | off in edition builds | open (easy) |
| Mods (file replacement), music packs | mods.c / branch | mods.c maps after the edition's disc size | untested |
| Ring cap 999, gear levels 4/5, charge jump, spin rewards, Super Sonic tuning / flight / magnet / ring replenish, Chaos Emerald unlock, Anyone can be anyone | patches on retail code | edition controls these | by design: not applied |

## Generic signals available

- Draw statistics per frame (gx_render.c world_view_frame; SR_DRAWSTATS=1 logs them every 30 frames).
- Thread records of the edition's own thread runtime (watchdog dump), time base / decrementer writes (SR_TIMELOG).
- Code pages entered (SR_TRACE_AFTER_DVD), raw memory (SR_DUMP_MEM).

## Fixed hazards

- Guest time base writes were ignored: a homebrew-style runtime lost its time slice (loading hang). cpu.c offset.
- Draw done lost when a token interrupt was still pending (token handler cleared both bits). gx_fifo.c pe_finish
  waits up to 5 ms for the token acknowledgement. Stress test: SR_GPSLOW=4.
