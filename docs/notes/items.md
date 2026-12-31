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
- **Five more (user, 2026-12-31; numbers 9 to 13):** *Ivory Lightning*: every racer ahead of him is struck (`zap`: when he next rides on the road, state 5; `chaos_shock`), the leader gets none. *Eggman monitor*: a trap as the spikes are, laid
  where he is; whoever drives into it crashes. *Orange Rocket*: 4 s at 290 km/h, the game drives him (his CPU flag +0xBC is set for that time and taken off again; `g_it.cpu`, `player()` knows him still), nothing touches him. *Jade Ghost*: 8 s in which
  hits, traps and blasts go through him (`beyond()` in `items_block`, `items_guard`, `traps_step`). *Black Bomb*: thrown 24 units ahead along the course (`chaos_way_point`), or laid where he is with the stick back; it goes off when a rival comes
  within 3 units or after 5 s, and everybody within 7 units crashes but he who threw it (each racer in his own step: `traps_step`).
- **Their looks** (gx_items.h `item_fx_show`, code 11 of `chaos_gone_send`: 0 bolt, 1 rocket flame, 2 monitor, 3 bomb, 4 / 5 the wisps): the Jade Ghost's haze is shield kind 0. The **wisps** beside the racer are `items/wisp-<rocket|ghost>.rrwisp`
  ('RRW1', u32 points, indices, parts; a part: u32 first, count, picture (0 body, 1 eye, 2 none), 4 f32 colour; then points of 8 f32: place, normal, uv; u32 indices; 1 unit high on y = 0, looking along +z) with `-body.png` / `-eye.png`.
  Without the files there is no wisp; everything else is drawn by the code.
- **The forms** (maintainer, 2026-12-31: "Rocket didnt transform me into rocket form like in sonic colors ultimate"): with `items/form-<rocket|ghost>.rrwisp` (+ `-body.png`; same layout, 1 unit long, middle at 0, nose along +z) the racer is
  turned into the rocket or the ghost while the power lasts: `items_form` (items.c), rr_anim.c `rr_anim_draw` hides him and his gear (racer tag 2) and draws nothing of ours, chaos_shadow.c `form_send` puts the form in his place with its nose
  the way he travels (code 11: 6 rocket, 7 ghost, 8 the rocket's thin flame). Without the files he stays himself with the wisp at his shoulder. Made by `.local/colors-wisps/mk_forms.py` (rscc.py reads its compressed materials, view.py shows a model).
- **From Sonic Colors: Ultimate** (the maintainer's own copy, 2026-12-31; local scripts `.local/colors-wisps`: pck.py = its Godot packs, csb.py = its sounds (CSB tables, DSP ADPCM), rsrc.py = its meshes, stex.py = its pictures, mk_sounds.py, mk_wisps.py):
  lightning.wav, rocket.wav, boom.wav, wisp.wav and the two wisp models. tools/item_sounds.py makes plain stand-ins of the sounds. Its announcer's lines are in snd/se_voice_system_e: which one says what is not known yet.
- The pool: ours add up to 138 for the leader and 165 for the last; the game's own prize is half of the sum again (a third of all).
- **A new item:** a number in items.h, a row in `k_items`, its use in `use()`, two pictures. No pictures left in stock.
- Tests: `SR_ITEM_ONLY=<n>`, `SR_ITEM_GIVE=<n>` (99: only makes the self-driven player 1 count as a player), `SR_ITEM_USE=1`, `SR_ITEM_RIVALS=<n>`.
- A racer who takes a capsule is marked (+0xBA8 bit 0x200000) and gets nothing from others until the prize code clears it, 59 steps later; an item clears it itself (`mark`, items.c).
