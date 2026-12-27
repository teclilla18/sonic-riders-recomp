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

## Preview: Running Gear Sonic turns Super during a race (2026-12-26)

- `SR_EMERALDS=1`, player 1 on Sonic's Running Gear, offline. **Z** starts it (in a race, or before the countdown); Z again
  ends it. Picture only: no speed, ring or rule changes; not the finished ability.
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
