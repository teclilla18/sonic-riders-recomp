# Items out of the random capsules (items.c, gx_items.h; since 2026-12-30)

- User: capsules that act like Mario Kart's items, with Sonic's things. Option `item_capsules` (F1 > Gameplay, on by default). Offline only: it is game state no other machine knows of.
  Not in Time Attack, Survival and missions. Computer racers get none yet.
- **Getting one:** a random capsule (type 11, 11 to 30 on a track) gives a player whose slot is empty an item; with a full slot it gives the game's own prize, so air and rings stay as they were.
  Hooks: 81889CE0 (what stands on the capsule), 81889E98 (before the prize; out through 8188BC04, the pass's own exit).
- **Using it:** Y (racer's pad struct +8, bit 8; the original game does nothing with it in a race). A turbulence that asks for Y goes first.
- **Shields** (20 s, one hit): Flame chars whoever struck, Thunder draws rings in (the game's Magnetic Barrier, its own bubble hidden) and makes the striker crash, Aqua fills 40 % of the air over its
  time. `items_block(victim, attacker)` is asked before every hit: the game's boost attack (8188B13C), `hit_call` (shoes_gear.c), `crash` and `burn` (chaos_shadow.c). 75 steps of peace after it. The answer to
  the striker waits until the collision pass is over (`pay`). Obstacles and falls go through.
- **Invincibility stars** (10 s, half as likely as the others): `items_guard` refuses the states 22 and 23 at the state setter (818D1AAC, through `emerald_guard`), every hit is blocked, who comes within 3.6 units
  crashes (once per 150 steps), what a Power type breaks breaks (`shoes_obstacle_types`), 10 % over his top speed. A tune of our own plays.
- **Power Sneakers** (5 s): 34 % over his top speed (177 to 237 km/h), no air used; L or R lets him slow down.
- **Pictures:** `items/<name>.png` (flies in) and `<name>-slot.png` (the slot), cut by tools/item_icons.py; sounds tools/item_sounds.py. Folder `items/` beside the game (tools/extra_files.py). Drawn into every
  view by `chaos_gone_send`; the slot's place per number of views in `item_hud_draw`.
- **A new item:** a number in items.h, a row in `k_items`, its use in `use()`, two pictures. Ready pictures: ring, spikes, spring.
- Tests: `SR_ITEM_ONLY=<n>`, `SR_ITEM_GIVE=<n>` (99: only makes the self-driven player 1 count as a player), `SR_ITEM_USE=1`, `SR_ITEM_RIVALS=<n>`.
