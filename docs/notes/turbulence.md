# Turbulence, and "Turbulence with Y"

Legend: **[confirmed]** = verified directly; **[likely]** = strong evidence, not proven; **[uncertain]** = guess.
Addresses are this build's (REL at 0x81800000). Found 2026-12-24 on PC with probes in patches.txt (removed again).

## How the game enters turbulence

- The stream behind a racer is a **track surface of its own, type 24** (racer +0x6C0, u16; +0x6BC not 0 = a hit;
  +0x6B8 the polygon; +0xBA0 the last surface type). [confirmed]
- A racer who touches it runs one of **three copies of the same entry code**: fn 818616B8 (racer r3; called from the
  surface function 8185FD80 at 81860628), and the type 24 cases 8185CD20 / 8185F4A4 of the surface functions
  8185BB4C / 8185E1A8 (racer r31). Which one runs depends on the racer's collision mode, +0x102F. [confirmed: all
  three seen as entries in one race]
- The entry sets status bit **0x800 in +0xBA8**, puts the racer on the surface, starts the wind effect for a human
  (+0xBC == 0: a task that watches the bit) and sets +0x102F = 3. The riding and jump states then see the bit and call
  the state setter **fn 818D1AAC(racer, 16)**; state 16 (+0x1034) is riding turbulence. [confirmed]
- While in it (+0x102F == 3) the step function 81810A20 asks only the stream for its surface (fn 818BFB44, then
  818C1888 builds the polygon); no hit, or the bit gone: +0x102F back to 1 and the bit cleared. [likely, read only]
- While a racer who was kept out rides inside a stream, the entry code is reached again every second game step,
  for as long as it overlaps the stream. [confirmed]
- **Heavy Bike** (gear 27): never gets the surface reported, so none of the three sites runs for it (0 calls in
  1,800 race frames with the AI and in 980 with a "human", against 17 entries by the other racers). The check that
  keeps it out sits before the surface report and was **not located**. [confirmed behaviour, check not found]
- Controller struct +0x8 (u32, held): B 0x0002, X 0x0004, **Y 0x0008**. The original game does nothing with Y in a
  race [likely: nothing happened in the scripted runs]; Player Entry uses Y for "Information".

## Turbulence with Y (turb_button.c, option `turb_button`, saved as `turbulence_y`; off by default since 2026-12-28)

- The racer's step, fn 81810A20 (racer r30): fn 8186CBF0 first says whether a stream is in reach (stack byte r1+8;
  forced to 0 while +0x1053 counts or +0xA28 has 0x5000). Then **two questions to the stream** (fn 818BFB44): at
  81811220 the hit goes to +0x6BC and **takes the place of the track's own collision for that step** (81811284:
  hit = skip the track query); at 81811814 a second answer (stack, r1+0x160, hit at +0x10) starts the **pull**
  towards the stream: rumble and speed change before the entry. [confirmed by play test + rumble log]
- patches.txt hooks both answers (81811224, 81811818): for a player kept out they become "no hit". The first version
  hooked only the entry sites: the player still felt the pull and the rumble and lost speed (user, 2026-12-24).
- patches.txt also puts `turb_button_gate(racer)` at the top of the three entry sites (second lock). It returns 1 (leave the entry out)
  when the option is on, the racer is a player (+0xBC == 0) and that player's Y is not held; the site then returns /
  goes to its function's common end. Computer racers and the option off: the game's code runs untouched.
- A racer kept out rides on as if the stream was not there (state stays 5, speed normal). Holding Y while reaching a
  stream enters at once, like the original.
- The prompt: `turb_button_prompt(racer index)` is true for 4 scene steps (0x8021BB64) after the last refused entry.
  gx_render.c `charge_gauge_frame` draws it through the view's own air-meter plate (gx_turb_prompt.h). The picture is
  the GameCube Y button (since 2026-12-28 from Zacksly's pack, tools/make_button_icons.py), embedded as pixels in turb_y_icon.h (before: the user's first icon pack,
  2026-12-24; its black background cut away; source and licence in that file and the README credits). Place: right of the middle, a little above half the height (the spot the user circled, 2026-12-24); smaller in a split screen.
- Settings: F1 > Gameplay and the launcher's Game page, "Turbulence with Y". Online and in
  recordings it is game state: the host's value goes out in WELCOME (byte 7 bit 6), a recording keeps it in header
  flag `REC_TURB_BUTTON` (1 << 29; older recordings: off). **NET_COMPAT 65** (52-64 are used on the unreleased
  Silver / Blaze branch).
- Test variables: `SR_TURB_LOG=1` logs every gate decision (`[turb] step N racer R ... kept out | enters`);
  `SR_TURB_SHOW=1` shows the button in every view; `SR_AUTO_Y=1` (self-driving online players) holds Y five seconds
  in every ten.
- Test recipe (PC, deterministic): Metal City on the generated save, the AI drives player 1 (CPU flag 81A0D7FC = 1
  at go+20 and go+150), then `SR_POKEAT=<go+430>:81A0D7FC:00` makes it a player again six steps before the stream it
  would enter at go+436 (go = step 3910 on that route).

## Who is riding keeps the choice (2026-12-26)

`turb_button_step(racer)` (818160CC, once a step) notes a racer in state 16 or with +0xBA8 bit 0x800 as riding, and forgets it on the
ground (state <= 5, bit clear). The gate lets a riding racer through without Y: riding needs both stream answers every step (the second
one carries the racer at the stream's speed), and a jump (7) or trick (8-13) comes back to the stream as a new contact.
