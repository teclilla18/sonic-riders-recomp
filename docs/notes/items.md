# Items out of the random capsules (items.c, gx_items.h; since 2026-12-30)

- User: capsules that act like Mario Kart's items, with Sonic's things. Option `item_capsules` (F1 > Gameplay, on by default). Offline only: it is game state no other machine knows of.
  Not in Time Attack, Survival and missions. Computer racers get none yet.
- **Getting one:** a random capsule (type 11, 11 to 30 on a track) gives a player whose slot is empty an item, or, one time in three at every place (`k_items` row 0; user, 2026-12-31), the game's own prize by its own table; with a full slot always that prize. `SR_ITEM_GAME=<weight>` (tests; ours add up to 100).
  Hooks: 81889CE0 (what stands on the capsule), 81889E98 (before the prize; out through 8188BC04, the pass's own exit).
- **Using it:** Y (racer's pad struct +8, bit 8; the original game does nothing with it in a race). A turbulence that asks for Y goes first.
- **Shields** (10 s, one hit of anything, cars and obstacles too): Flame chars whoever struck, Thunder draws rings in (the game's Magnetic Barrier, its own bubble hidden) and makes the striker crash, Aqua fills 40 % of the air over its
  time. `items_block(victim, attacker)` is asked before every hit: the game's boost attack (8188B13C), `hit_call` (shoes_gear.c), `crash` and `burn` (chaos_shadow.c). 75 steps of peace after it. The answer to
  the striker waits until the collision pass is over (`pay`). Falls go through.
- **Spikes and spring** (45 s on the road, 16 at most, the oldest goes): laid where he is; used in the air or before he rides, they wait until he is on the road (`drop`). They stand on the road's own
  slope (racer +0x34C), for everybody incl. himself once he was 4 units away; not for his partner in Tag Mode. Spikes: a crash, once. Spring: the game's own jump (state 6, 81870A48) with +0xBD8 = 36
  steps of rise for its usual 18 (+0xBDC = what the rise loses each step, 819C56A0), four times as high, 55 % of the speed; three times. A shield takes both.
  Models: `item_trap_show` (gx_items.h), made in code, in the stage's light. `SR_ITEM_AHEAD=<units>`: laid ahead of him (tests).
- **Missiles** (user, 2026-12-30: like Mario Kart's green and red shells; placeholder models, his own come later): *missile* straight on over the road (`mis_straight`: the ground leads it, a step of more than 1.9 or
  14 steps without ground = it goes off), at least 1.4 a step faster than he is; *homing* as the Cyclone's, one, with its sight on the rival; without a rival it flies straight. Stick back with Y: either
  flies straight back. Two of a player at once. `SR_ITEM_BACK=1` (tests).
- **Odds by place** (user, 2026-12-30: as Mario Kart): `k_items` has a weight for the leader and one for the last, the place (+0x102C) goes between them. Homing and swap 0 % in front, 33 % and 26 % at the end.
- **Swap** (user, 2026-12-30: Sonic 2's monitor): he and the racer one place ahead change spot, direction and point of the course (`chaos_swap`); each keeps his speed. Waits up to 5 s until both ride (state 5) in the
  same lap (+0x102A, +0x102B equal: laps are never touched), else he keeps it. The leader gets none and cannot use one. The camera flies over (`chaos_camera`).
- **Every capsule is a random one** while the items are on (user, 2026-12-30), but the 100 rings (12) and the max air (13): `items_capsule_type` where they are made (8180B580, 8180B588 by the track's list, 81880338).
- **Not items** (user, 2026-12-30: the game already has those): invincibility, speed shoes; the ring magnet for the same reason (Magnetic Barrier). They were in 11ae9ea0.
- **Pictures:** `items/<name>.png` (flies in) and `<name>-slot.png` (the slot), made from Xtuart's sheet by tools/item_monitors.py; sounds tools/item_sounds.py. Folder `items/` beside the game (tools/extra_files.py). Drawn into every
  view by `chaos_gone_send`; the slot's place per number of views in `item_hud_draw`.
- **A new item:** a number in items.h, a row in `k_items`, its use in `use()`, two pictures. No pictures left in stock.
- Tests: `SR_ITEM_ONLY=<n>`, `SR_ITEM_GIVE=<n>` (99: only makes the self-driven player 1 count as a player), `SR_ITEM_USE=1`, `SR_ITEM_RIVALS=<n>`.
- A racer who takes a capsule is marked (+0xBA8 bit 0x200000) and gets nothing from others until the prize code clears it, 59 steps later; an item clears it itself (`mark`, items.c).
