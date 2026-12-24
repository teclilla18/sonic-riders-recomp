> Removed 2026-12-24 (the user: our own achievements instead). Never released. The code is in git at fe9e6a3b.

# RetroAchievements (PC)

Code: `runtime/src/achievements.c` / `.h`, the page and the pop-up in `menu.cpp` (`tab_achievements`, `ach_button_box`,
`ach_toast_box`), `console_byte` in `mods_data.c`. Library: `third_party/rl_achievements` (Recomp Achievements, unchanged copy;
its README.txt names the commit). Built for `--target host` only (`SR_RETROACH`); elsewhere the calls do nothing.

- **Rules of the site** (docs.retroachievements.org, "Recomps and decomps", read 2026-12-23): casual mode only, the existing set
  unchanged, a User-Agent of our own. Casual mode allows cheats in general; the page says nothing about a port's own extras.
- **Memory:** the set uses the GameCube's addresses. Main memory is the same here, but the game's module (`_Main.rel`: racers,
  laps, rings, save data) lies at 81800000 instead of 803FBD00. `console_byte` translates each address and also shows stored
  pointers into the module as the console's own. Heap objects may lie elsewhere than on a console: a rule with a
  fixed heap address would not work; one that follows pointers does. [likely fine, not checked against the real set]
- **Our features count.** The set sees at most 100 rings, the Chaos Emerald as the save had it before our option unlocked it,
  and not the added Shoes among the owned gears. The gear level byte stays 0-2 with our levels 4 and 5 (game_levels.c).
- **Paused:** a cheat from the Cheats page, an online room, a mod with a `files/` folder or data / Gecko changes. A race begun while
  paused does not count when the reason goes away; checking starts afresh after it (`rl_ra_reset`).
- **Original Rules** (`original_rules` in settings.ini): on Mode Select, stick right, then A; also on the page. Every gameplay
  option counts as off and the choices are kept. Online rooms and recordings ignore it (`settings_room_rules`). A Chaos
  Emerald already unlocked in the save stays, and the Running Shoes stay on the gear list.
- **Sign-in:** the password goes to the library, is sent to the site and wiped; `saves/retroachievements.json` keeps the site's token.
- **Test:** `tools/ra_test/fake_ra_server.py <port> <log>`, then the game with `SR_RA_HOST=http://127.0.0.1:<port>` and
  `SR_RA_LOGIN=<any name>` (only with SR_RA_HOST; `wrong` is refused). Rooms: `tools/test_emerald_boost.py --online --only original`.
- **The set is for the European disc only** [confirmed 2026-12-23, the user's real sign-in]. The site knows the USA disc's hash
  (250d4cadac4d40361ea75b9b2ccf67bd) but answers game 1000006314 "Unsupported Game Version (Sonic Riders)", with no real achievements;
  its hash list gives game 6314 to b3fe27d7d71a3b02395a9df93ef295c3 only, "Sonic Riders (Europe)" in RetroAchievements/RAHashes. Two
  honest ways on: the set's developers add the USA version, or the port learns to run the European disc. Never send the European
  hash for a USA game: the rules would read the wrong addresses and the unlocks would be false.
- **Mode Select** (`ach_menu_pad`, `ach_button_box`): the switch on top, under it the list, four rows, locked first (the site's grey
  badges), then the unlocked in colour. Right reaches the switch, down / up the list (held: goes on), left or B leaves.

## The pop-up (2026-12-23)

- Timing, order and colours are RetroAchievements' own (RAIntegration, MIT, `third_party/RAIntegration-LICENSE.txt`): 5 s in all, 0.8 s slide in
  and out, casual-mode blue, gold for a finished set. Ours stands in the middle (lap and record are at the left) and uses Verdana.
- Badges: `ach_badge(url)` fetches a picture once from media.retroachievements.org (test server too, nothing else), four at a time,
  and keeps it in `saves/achievements/`. A pop-up waits up to 2 s for its picture; without one it shows a gold ring. The list on the page
  fetches only the badges on screen.
- Sound: the game's own ring pick-up, id A9013800 (81889620, asked only for a human racer), through 80089120 at the frame's end;
  not in an online room. The same tones come out in the menus and in a race (two recordings compared).
- Tests: the pretend server draws badges; user "almost" has all but one, for the finished set.
- Badges are drawn at their own 64 x 64 units, so nothing is resampled: with real pictures from the site (`RA_TEST_PICTURES`) the pop-up's badge and
  the list's grey one equal the original on every pixel at 2560x1440. The game's icon (96 x 96, finished set) is averaged down to 64.

## European disc study (2026-12-24, research only, nothing built)

- The European disc (GXEP8P, RetroAchievements hash `b3fe27d7d71a3b02395a9df93ef295c3`) is the version the set supports;
  checked against a real dump. [confirmed]
- It is nearly the same program as the USA disc: same main.dol + `_Main.rel` layout, 1,650 of 1,669 shared disc files
  equal. By masked instruction matching, 2,875 of 2,881 main.dol functions and 2,306 of 2,321 REL functions have the
  same shape. [confirmed]
- Our addresses that have a match: 310 of 314 patches.txt addresses (not 818960BC, 81913CA8, 81913D04, 81913D34), all 16 in
  hle.txt, all 30 game functions the runtime calls. Data mostly moves by a few fixed distances; a few runtime constants
  need a look by hand (one code address: 8196C8D4). [confirmed for the addresses; not that the features work]
- So a European build looks like a second config folder made by a mapping tool, not a new port. [likely]
- Not known yet: 50 Hz mode, the module's address on a real European console (`console_byte` needs it), saves, the
  set's own rules. Online between the two versions should stay off until checked.
- The same map read backwards could let the set's rules read a USA game, but RetroAchievements must accept the USA disc
  first; their recomp page allows address translation and casual mode only.
