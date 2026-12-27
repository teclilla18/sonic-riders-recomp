# Super Sonic's flight animation

- **What:** five looping clips (ahead, turn left / right, drift left / right) from DHedge's "Flying Super Sonic" mod for
  another Sonic racing game, in `super-sonic/flight.rrflight` beside the game (15 KB, local content: never in git; with
  CREDITS.txt and origins.json). Without the file he keeps the game's animation 34 (`super_flight.c`).
- **When:** Super Sonic on the Chaos Emerald, option "Super Sonic flight" on, in the riding states
  (`super_flight_uses_clip`). Air tricks, rails and spin sections keep the board. Offline the option itself counts, also
  with Time Attack uploads on (fixed clock); in a room the host's value.
- **How:** `rr_run.c` `rr_super_flight_apply` (called from `rr_anim.c` `build_pose`, `super_sonic_flies`). Rows are laid
  out like the drift clips. Quills keep the game's motion; hands follow the forearms; the gear node shrinks away. The stick
  blends the turn clips; a computer racer has no stick, so he only gets the ahead and drift clips.
- **Picture only:** 5,120 steps of all RAM checksums equal with and without the file (PC, 2026-12-26). No NET_COMPAT change.
- **Test:** `SR_FLYCLIP=0` = the game's own animation; `SR_FLYANIM=34` makes the game play it under the fixed clock.
- **Making the file:** `tools/super_flight/` (ACL decoder source, converter). The mod has no skeleton in it: what was
  inferred, and how, is in convert.py's header.
