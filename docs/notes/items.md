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
- **Second round (maintainer, 2026-12-31: "revisit the current items and improve upon each of them and the current system", "start balancing everything too"):**
  - *Computer racers take and use items* (`cpu_items`, `cpu_use`; `SR_ITEM_CPU=0` off): shields, traps and the ghost 2.5 to 11 s after they got them; a missile, the bomb, the homing one, the swap and the lightning wait
    for somebody to aim at, 15 s at most. Their sounds are heard within 45 units of a player (`sound_far`).
  - *The slot spins* through the pictures for `ROLL_STEPS` (40) before it shows the item (roll.wav, then get.wav); it cannot be used while it spins.
  - *Shields have a move* (Y again with an empty slot; the shield's picture stays in the slot while it is on; `shield_move`): Flame a dash (70 km/h more for a second, whoever is within 7 units is charred),
    Thunder strikes everybody within 14 units, Aqua fills the air at once. The shield is gone after it. `SR_ITEM_MOVE=<steps>` (tests).
  - *Missile:* three in one (`shots`, drawn as a stack in the slot). *Homing:* its picture blinks at the bottom of the view of whoever it is after (`missile_after`, `item_warn_draw`; `SR_ITEM_WARN=1`).
  - *Spikes:* three across the road (2.7 apart). *Spring:* who laid it keeps his speed (a jump for tricks); others lose 45 %. *Eggman monitor* and *Ivory Lightning* take what the victim holds, unless a shield took the hit.
  - *Orange Rocket:* throws down whoever is within 3.2 units; lasts 3 s for the leader and 25 steps more a place (`rocket_all`). *Jade Ghost:* takes the item of the best placed racer who holds one (`steal_from`).
  - *Black Bomb:* sets off the bombs within its reach and clears the traps there (`blast`). `ITEM_TRAPS` 24.
  - *Balance:* odds in `k_items` (leader / last): flame 18/6, thunder 15/9, aqua 15/8, spikes 18/3, spring 12/3, missile 10/12, homing 0/24, swap 0/14, lightning 0/10, eggman 14/4, rocket 0/16, ghost 10/10,
    bomb 10/12. One lightning in 30 s for the whole race and never two in slots (`g_bolt_step`). Whoever an item threw down is left alone for 2.5 s (`items_hit`).
  - Open: the ghost form is not see-through; no Game rules switch for the computer racers' items yet; split screen, sounds by ear and other devices not checked.
- **Party Race (maintainer, 2027-01-01; party.c, gx_party_menu.h):** the items and the Running Gear's Special Abilities are on only there: a row of its own on the Normal Race page under Free Race
  ("Race with items and Special Abilities."), an extra stop on Free Race's own index (menu work +0x0D stays 0; hook 81913E9C, the page's handler from 81913DC8: rows' help texts at 819F1DC4, A at 81913F28).
  `party_active()` is the one switch: `on()` of items.c, `abilities_enabled()` (gear_ability.c), emerald_form.c `mode()`, rr_run.c `emerald_preview()`. It holds from the A press until Mode Select is back (81913C50).
  The option "Item capsules" is gone from F1; `SR_EMERALDS=1` no longer turns the abilities on (2 stays a test). **Tests: `SR_PARTY=1`** = every race is a Party Race (scripted routes open at Track Select).
  - Its menus have a dark mode (first a royal blue; maintainer, 2027-01-01: "not pleasant to look at ... a dark mode of sorts maybe", "the pictures of the tracks shouldn't be affected"): `GX_XR_GRADE` = 1
    (gx_render.c; gx.frag: the flat draws' blues and greys lose most colour and go down a curve, greys gently (1.6), blue backgrounds steeply (2.8); white, black and strong other colours stay). Pictures and models
    are left out: gx_party_menu.h `party_theme_frame` gives those draws a copy of their state without the grade (`party_picture`: the shown part of the texture has strong colours that are not blue, or a bright deep
    blue, or is busy all over; a texture drawn into; anything that is no quad), and the shader skips GX_XR_ENTRY_PREVIEW and GX_XR_RACER. PC only so far: the other platforms' shaders were not built.
  - `SR_ABILITY=<number>` (tests; gear_ability.c): player 1 has that Special Ability without the card.
  - The row's picture: the box 38 higher, Free Race 19 up, the others 19 down, "Party Race" in the rows' own letters (`mode_word_pixels`). The help text: `menu_help_custom` (shoes_gear.c; the menu font has no capital X).
  - **Items in Story Mode and World Grand Prix:** a switch inside their pages (cpu_menu.c `g_row` 2, `items_button`, `cpu_menu_items`; gx_cpu_menu.h): the Story menu's fourth row under CPU Difficulty, a button right of
    CPU Difficulty on World Grand Prix's Track Select. Settings `items_story`, `items_gp` (off by default). On = items and Special Abilities there too (`party_context`, `g_where`).
  - Game rules > "Computer racers use items" (`items_cpu`, on by default).
  - Mode Select: Right is the achievement list's; its input words never show Left / Right. The Normal Race page's preview picture is not among the flat draws (it cannot be moved with them).
  - Not done: the launcher has no switch for `items_cpu`; Tag Mode and Survival have no items; the theme on Switch / Android / Mac; the race display is not themed.
