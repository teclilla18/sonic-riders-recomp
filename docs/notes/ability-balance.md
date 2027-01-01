# Balance of the Running Gear's Special Abilities and the Cyclone (first measured pass, 2027-01-01)

Asked by the maintainer ("balance the running gear special abilities and cyclone to the best of your abilities"). How it was measured, what came out, what was changed, what is still unknown.

## How

- Whole races on PC with the game driving player 1 (its own driving, as after the finish) against the seven computer racers on Original, the fixed clock, so a run repeats to the hundredth.
- `SR_PARTY=1` (Party Race), `SR_ABILITY=<number>` gives player 1 the ability with its 10 % stat cost (gear_ability.c), `SR_CHAOS=1` lets the driven racer use it; the script taps Z every 70 steps
  (Psycho Smash: held 45), so a bar is spent as soon as it is full. The computer racers get no items, the capsules only the game's own prizes.
- The number is player 1's race time (`[race] player racer 1 ...` in the log). Local script: build/bal.py in the worktree of the day (not in git); it is item.py with a racer's route and the taps.
- **What this does not show:** a human's driving (the game's line is slow and does not boost well), tricks (the bar also fills by tricks), and the Super forms: the driven racer never gathers
  100 rings and presses Z at the right time, so Chaos Emeralds, Excalibur and the Sol Emeralds were only seen in their carrying state.

## Track 1 (Metal City), seconds, before the changes

| Racer and gear | No ability | With an ability |
|---|---|---|
| Sonic, first board | 172.1 | |
| Sonic, Running Gear | 156.3 | Chaos Emeralds (carried, never Super) 169.2; Excalibur (no hits by the driver) 168.7 |
| Shadow, first board | 164.4 | |
| Shadow, Running Gear | 160.0 | Chaos Control 157.3; Chaos Spear 162.2; Chaos Blast 165.0 |
| Silver, Running Gear | 158.4 | Psycho Smash 157.3; **Teleport Dash 142.8** |
| Blaze, Running Gear | 152.3 | Axel Tornado 154.6; Sol Emeralds (carried) 164.6 |
| Tails, first board | 172.8 | |
| Tails, Cyclone | 161.1 | Homing Missiles 169.7 |

- The 10 % cost alone is worth about 3 to 5 s here; an ability that moves him (Chaos Control) wins it back, one that only strikes (Spear, Blast, Smash, Tornado, Missiles) costs 0 to 8 s and pays in rivals thrown down.
- Teleport Dash was far out of line: a third of the bar for 43 units, about 23 dashes a race, 15.6 s faster than no ability (13 s on track 9).
- Running Gear and the Cyclone are 8 to 12 s faster than the first boards with this driver. Not touched: their stats are released and accepted, and the driver is no measure of a player.

## Changed (chaos_shadow.c)

- **Teleport Dash:** half the bar (was a third), 34 units (was 43). After: 155.0 on track 1 (3.3 s faster than none, Chaos Control 2.7 s); 159.9 on track 9 (none 170.6, before 157.6).
- **Axel Tornado:** carries her 84 units (was 96). After: 156.6 on track 1.
- **Homing Missiles:** the bar fills at the usual rate (was 90 %). After: 169.0 on track 1.

## Not done

- The Super forms (Chaos Emeralds, Excalibur, Sol Emeralds) and Silver's telekinesis: no measure yet; needs a driver that gathers rings and transforms, or the maintainer's own races.
- One track and one run each for most numbers; tracks with long air time, split screen, and hits counted properly (the log lines differ by ability) are open.
- The items' odds (docs/notes/items.md) are still a first guess.
