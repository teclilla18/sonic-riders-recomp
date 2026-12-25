# Our own achievements

**Approved by the user 2026-12-24** (44 drafted, then the Running Gear cups, the Mission Mode set and the junk set added).
Offline, no account, on every platform. The code is `runtime/src/own_ach.c` (what is earned) and
`runtime/src/achievements.c` (list, pop-ups, pictures). Written from scratch: the list on RetroAchievements was never opened or copied.

## Rules

- **Each save in the game has its own list.** `saves/achievements/save<number>.txt`. A new save starts from zero, also one
  made in the place of a deleted one (`save<number>-2.txt`, the old list stays). No save loaded: nothing is earned.
  The save's date (+0x6B8) changes with every save, so a file keeps the last date and the play time: the same date, or a play
  time that did not go back, is the same save.
- What a save already holds (stories, cups, missions, junk, gear, characters) is given at its first look, as one message.
- A race counts only if nothing on the Cheats page was on at any time in it. Every rule option
  counts. A mod that changes the game's rules pauses everything.
- In an online room your own racer still earns the driving ones and the three online extras; the save is not looked at (a room
  races on the host's).
- None is secret (user, 2026-12-24): every one shows its name and what to do.
- "Rebuilt" needs every other one except the online extras.
- "Good as Gold" and "Chaos Control" come together: the game gives the Chaos Emerald gear for 100 gold medals. Our Chaos
  Emerald option does not give either.

## Look

The game's own menus (user, 2026-12-24): slanted blue plates with a dark left end on Mode Select, the pause menu's box beside
it, a plate that slides up as the pop-up (gold for the last one). menu.cpp `ach_plate`, `ach_list_box`, `ach_pause_box`,
`ach_toast_box`. Titles: Russo One (OFL, `runtime/src/font_russo.h`), the same on every device. The lists end at the picture's
right edge (`settings_picture_right`), never over a black bar.

## Pictures

- Folder `achievements` beside the game (the phone's `files` folder, `/switch/sonicriders/`), PNG or JPEG, any size up to
  4096 x 4096: the middle square is used, shown at 26 to 64 units, drawn from 128 x 128. Best supplied square, 256 x 256.
- The name is the achievement's title; capitals, spaces and signs do not matter, so letters a file cannot have are left out:
  `First Gust.png`, `Why Hover When You Can Run.png`. A number in front is ignored (`01 First Gust.png`). Only a number
  (`1.png`) means that place in the list below; titles are safer, places move when one is added in between.
- One picture each: the game makes the grey one. None: a ring with the number. Read when first shown; a new one needs a restart.
  The log says how many were found, and names each file that fits no achievement (`[ach]`).
- Shipping: `.local/release-extras/achievements/`; every setup copies the folder like `running-shoes/`. The No-PC apps' own
  packing must be checked when the first pictures ship. Pictures are not in git.

## The list

| # | Name | How |
|---|------|-----|
| 1 | First Gust | Finish any race. |
| 2 | Front of the Pack | Win a race against CPU racers. |
| 3 | Off the Road | Grind a rail. |
| 4 | Open Sky | Take a flying route. |
| 5 | Coming Through | Smash through an obstacle with Power. |
| 6 | Borrowed Wind | Ride another racer's turbulence. |
| 7 | Crowd Pleaser | Land a trick with rank X. |
| 8 | Excuse Me | Knock down a rival with a boost. |
| 9 | City Limits | Win on Metal City and Night Chase. |
| 10 | River Deep | Win on Splash Canyon and Red Canyon. |
| 11 | Overtime | Win on Egg Factory and Ice Factory. |
| 12 | Cave Dweller | Win on Green Cave and White Cave. |
| 13 | Sandstorm | Win on Sand Ruins and Dark Desert. |
| 14 | Head in the Clouds | Win on Babylon Garden and Sky Road. |
| 15 | Logged In | Win on Digital Dimension. |
| 16 | High Score | Win on SEGA Carnival and SEGA Illusion. |
| 17 | Hero's Welcome | Finish the Heroes story. |
| 18 | Rogue's Reward | Finish the Babylon story. |
| 19 | Guardian Down | Beat the Babylon Guardian. |
| 20 | World Class | Win a World Grand Prix. |
| 21 | Double Crown | Win both World Grand Prix cups. |
| 22 | Two of a Kind | Win in Tag Mode. |
| 23 | Last One Riding | Win in Survival. |
| 24 | On the Clock | Finish a Time Attack run. |
| 25 | Around the World | Finish a Time Attack run on all 15 race tracks. |
| 26 | Weathered the Storm | Clear all of Storm's missions. |
| 27 | Rode the Wave | Clear all of Wave's missions. |
| 28 | Jet Set | Clear all of Jet's missions. |
| 29 | Good as Gold | Clear every mission with a gold medal. |
| 30 | Chaos Control | Earn the Chaos Emerald gear. |
| 31 | One Rogue's Trash | Bring back your first piece of junk from a mission. |
| 32 | A Bit of Everything | Bring back all five kinds of junk. |
| 33 | Scrap Collector | Bring back 100 pieces of junk. |
| 34 | Some Assembly Required | Build a gear from junk. |
| 35 | Another Rogue's Treasure | Build all four junk gears. |
| 36 | Right on Time | Cross the start line at full speed right on GO. |
| 37 | Never Look Back | Win while leading at the end of every lap. |
| 38 | Only Way Is Up | Level up your gear and win without ever losing a level. |
| 39 | Not Over Yet | Win after starting the last lap in last place. |
| 40 | Air to Spare | Win without ever running out of air. |
| 41 | No Shortcuts | Win without boosting once. |
| 42 | Three Ways to Ride | Win on a board, on skates and on a bike. |
| 43 | Pocket Change | Finish a race with 100 rings or more. |
| 44 | Fourth Gear | Reach gear level 4 in a race. |
| 45 | High Five | Reach gear level 5 in a race. |
| 46 | New Ride | Get a new Extreme Gear. |
| 47 | Full Garage | Own every Extreme Gear. |
| 48 | Everybody's Here | Unlock every character. |
| 49 | Many Faces | Win with 10 different characters. |
| 50 | On Foot | Win on foot with Running Gear. |
| 51 | Hover Shoes | Win as Shadow with Running Gear. |
| 52 | Hot on Their Heels | Win as Blaze with Running Gear. Listed only when Blaze is in the game. |
| 53 | Why Hover When You Can Run? | Finish the Heroes Cup using only Running Gear. |
| 54 | Gear? What Gear? | Finish the Babylon Cup using only Running Gear. |
| 55 | Golden Hour | Win as Super Sonic. |
| 56 | Second Dawn | Win as Super Shadow. |
| 57 | Good Company | Online extra: finish an online race. |
| 58 | Room Champion | Online extra: win an online race. |
| 59 | Full House | Online extra: finish an online race with 8 players. |
| 60 | Rebuilt | Earn every achievement except the online extras. |

Wording (user, 2026-12-24): the modded shoes are officially called "Running Gear", as the game's boards, skates and bikes are "Extreme Gear".
Use that name in every achievement text.

Numbers in the progress files are the enum in own_ach.c, not the place in this list: never reuse or change one.

## Where the game keeps it (USA rev 0, runtime addresses)

- Loaded save 81AAD000; its number on the card 819F73F0; last saved +0x6B8, play time +0x6E4.
- Stories +0x003 (bit 0 Heroes, bit 1 Babylon). Best cup places +0x01B (low half Heroes, high half Babylon, 0 = first).
- Missions +0x022, 100 x 8 bytes: result (3 = gold), then bit 0 = open. Storm 0-39, Wave 40-79, Jet 80-99 [confirmed by
  pictures of Mission Mode].
- Junk +0x33C, five 16-bit counters; a repair subtracts its price (819F2698: 4 pointers to 5 prices) and sets gear 4, 5, 3
  or 14 as owned. "Brought back" is therefore the counters plus the prices of what is built.
- Gear +0x348 (places 0-24, 40-49, 70-75: 41 gears), characters +0x3A0.
- Game kind 81A16CA0: 200 mission, 300 tag, 600 Time Attack, 700 Free Race, 800 World Grand Prix; 400 / 500 the two
  Survival games [likely]. Cup 81A16CAC, race of the cup 819F3DF0.

## Tests

`SR_ACHLOG=1` logs racer states, `SR_ACHTEST=1` also counts a race the game's AI drives from the start,
`SR_TESTSPEED=<n>` (with `SR_DETCLOCK=1`) runs a scripted offline game up to n times faster.

## Levels and the pause menu (2026-12-24)

- Level = `lv_level()` (game_levels.c): the game's 1-3, and our 4 and 5, so those two need the Riders Rebuilt rules (not "levels 4 and 5" off).
  "Keep gear level" is a cheat and pauses them. "Only Way Is Up" needs at least one level gained; a level counts as lost after 5 steps below the highest.
- The small list beside the race's pause menu: `netplay_pause_rows()` (task 8193637C in state 4), `ach_pause_box` (menu.cpp); right enters it, left or B leaves, START closes
  the pause as always. Its cursor sound comes from the pause task (819363BC). Not in online rooms (no pause there). Both lists go round: up on the first row reaches the last.
