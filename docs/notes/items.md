# Items out of the random capsules (items.c, gx_items.h; since 2026-12-30)

- User: capsules that act like Mario Kart's items, with Sonic's things. Option `item_capsules` (F1 > Gameplay, on by default). Offline only: it is game state no other machine knows of.
  Not in Time Attack, Survival and missions. Computer racers get none yet.
- **Getting one:** a random capsule (type 11, 11 to 30 on a track) gives a player whose slot is empty an item; with a full slot it gives the game's own prize, so air and rings stay as they were.
  Hooks: 81889CE0 (what stands on the capsule), 81889E98 (before the prize; out through 8188BC04, the pass's own exit).
- **Using it:** Y (racer's pad struct +8, bit 8; the original game does nothing with it in a race). A turbulence that asks for Y goes first.
- **Shields** (20 s, one hit): Flame chars whoever struck, Thunder draws rings in (the game's Magnetic Barrier, its own bubble hidden) and makes the striker crash, Aqua fills 40 % of the air over its
  time. `items_block(victim, attacker)` is asked before every hit: the game's boost attack (8188B13C), `hit_call` (shoes_gear.c), `crash` and `burn` (chaos_shadow.c). 75 steps of peace after it. The answer to
  the striker waits until the collision pass is over (`pay`). Obstacles and falls go through.
- **Spikes and spring** (45 s on the road, 16 at most, the oldest goes): laid where he is; used in the air or before he rides, they wait until he is on the road (`drop`). They stand on the road's own
  slope (racer +0x34C), for everybody incl. himself once he was 4 units away; not for his partner in Tag Mode. Spikes: a crash, once. Spring: the game's own jump (state 6, 81870A48) with +0xBD8 = 36
  steps of rise for its usual 18 (+0xBDC = what the rise loses each step, 819C56A0), four times as high, 55 % of the speed; three times. A shield takes both.
  Models: `item_trap_show` (gx_items.h), made in code, in the stage's light. `SR_ITEM_AHEAD=<units>`: laid ahead of him (tests).
- **Not items** (user, 2026-12-30: the game already has those): invincibility, speed shoes; the ring magnet for the same reason (Magnetic Barrier). They were in 11ae9ea0.
- **Pictures:** `items/<name>.png` (flies in) and `<name>-slot.png` (the slot), cut by tools/item_icons.py; sounds tools/item_sounds.py. Folder `items/` beside the game (tools/extra_files.py). Drawn into every
  view by `chaos_gone_send`; the slot's place per number of views in `item_hud_draw`.
- **A new item:** a number in items.h, a row in `k_items`, its use in `use()`, two pictures. No pictures left in stock.
- Tests: `SR_ITEM_ONLY=<n>`, `SR_ITEM_GIVE=<n>` (99: only makes the self-driven player 1 count as a player), `SR_ITEM_USE=1`, `SR_ITEM_RIVALS=<n>`.
