# One-tap grind (option `one_tap_grind`, off by default)

Legend: **[confirmed]** = verified directly; **[likely]** = strong evidence, not proven; **[uncertain]** = guess.
Players' request (2026-12-26): get on a rail with one press of A, as in Sonic Riders: Zero Gravity.

## How Riders puts a racer on a rail (addresses: this build, REL at 0x81800000) [confirmed, static]

- The racer's step fn 81815C2C asks for a rail at 818161D8 (fn 8187C7D4, its only caller) when all of these hold:
  input bit 0x10000 of racer +0xA28 (tested once, 818161B0); falling (vertical speed +0xAA4 below 0); not on a rail
  (+0xBA8 bit 0x10000); the stage has rails (81A17088); the scene is not 300.
- Fn 8187C7D4 looks for the nearest rail within **3 units** (fn 818655CC, result at racer +0x5EC, hit at +0x38), wants
  the racer above it, sets +0xBA8 bit 0x10000 and calls the state setter 818D1AAC(racer, 18).
- A player's input bit comes from the pad routine fn 818A699C (818A6C10): A pressed in the air, a gear that
  grinds (+0xBD0 bit 0), not on a rail. **The bit then stays set until the landing** (818A69A0 keeps it from step to
  step): one second A at any moment in the air is enough, no timing at the rail. [confirmed: SR_GRAB_LOG, 14 of 14]
- A computer racer's bit comes from fn 818A3CCC (818A4034): set by itself when a rail is in reach.

## How Zero Gravity does it (RS9E8P, `_MAIN.REL` at 0x81800000) [confirmed, static]

- Racer states are pairs of functions (start, step) in a table at 81B24880, 24 bytes a state; state 18 is the rail
  here too, 14 a plain jump, 15 a trick jump, 13 a fall [14 / 15 / 13: likely, from who sets them].
- Fn 81974E50 is the rail catch: a gear that grinds, nearest rail within **4.5 units** (fn 81A3C824, the same rail
  data as Riders), at least one step of rail left, falling (or no rail ridden yet), then state 18.
- It has two callers. **The plain jump's step (819793C4) calls it every time, with no button test.** The trick jump's
  step (8197C9F0) calls it when bit 0x1000 of racer +0xADC is set: fn 819C36B0 sets that bit on an A press in the
  air and clears it only on the ground. The fall's step never calls it.

## What the option does (one_tap_grind.c)

- `one_tap_grind_gate` answers the test at 818161B0: yes for a player in a jump (state 6) without a second A; in a
  trick jump (8-13) the game's own answer, so A is needed once in the air, in both games.
  `one_tap_grind_reach`: 4.5 units instead of 3 in both cases. No memory of its own between steps.
- **Rails side by side (ours, not Zero Gravity's):** in a jump off a rail (previous state +0x1035 = 18) the search leaves
  out the rail just left (its number stays at racer +0x628). Only when no other rail is in reach does it count again: within
  1.5 units, or 3 after an A in the air. Zero Gravity takes the nearest rail, the old one for most of the hop. Night
  Chase's rails 0 and 1 run 3.3 units apart. Hooks 8186565C (skip), 8187C824 (search again), 8187C8E8 (keep the number).
- Everything else stays the game's: falling, above the rail, a gear that grinds. The second A of the original works
  as before; a fall off an edge (state 7) keeps the original rule. Computer racers are untouched.
- **Online each player has their own choice** (not the host's): a joiner sends it in HELLO byte 80, the host sends the
  mask of racers in WELCOME byte 80, every machine runs every racer by it. **NET_COMPAT 78** (77 before the rule for rails side by side). A recording keeps the
  mask in bits 8-15 of the ports word; older recordings: nobody.
- **Leaderboards:** with the original rules and this option on, a Time Attack run is not uploaded (the server knows no
  such option and would list it as original). With Riders Rebuilt rules it uploads, with `one_tap_grind` in its options.
- Tests: docs/HISTORY.md 2026-12-26. `SR_GRAB_LOG=1` logs every change of a racer's state with the place, and every catch with its rule.
