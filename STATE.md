# State (2026-12-31, v0.16.10 · Rivals that stay on track is the release)

**v0.16.10 is RELEASED (2026-12-31, tag at bb13b672; No-PC apps d09dfe99, code 70, next 71+), online number 88: races only with itself.** Computer racers of Hard, Expert and Unfair
(docs/notes/cpu-racers.md): no hanging in a flight, no falling out of one flight again and again, no running on foot on Babylon Guardian, braking before bends; Unfair with endless air, rings by themselves, faster.
Added gear's own descriptions (gear.ini `description`, character.ini `running_shoes_description`).
**Tested:** 15 tracks x three levels against v0.16.9, scripted on PC (falls Hard 90 -> 55, Expert 97 -> 67, every racer finishes); Original equal to v0.16.9 on five tracks; in-step and state-sync rooms on PC;
a PC + Mac room with Expert racers, 1,200 checksums equal; all nine description boxes by picture; updates by themselves from v0.16.9 on Windows (64 s) and Mac (67 s); PC and Android zips in Windows Sandbox: PASS;
ten downloads with 180 of 180 content files. The computer-racer commits raced on an S23 in a test app.
**Not run:** played by hand; the release's No-PC apps on a phone; Linux, iPhone, Switch, PS5 (compiled: Linux, Switch, Android, iOS); Switch 2 and PS5 not compiled.
**Open:** computer racers still fall at Babylon Garden's U-turns; braking and slow spots are off in state-sync rooms (a joiner crashed with them, cause not found); #118 (Silver and Blaze not built from one player's disc image: a motion table ends early).

**v0.16.9 is RELEASED (2026-12-31, tag at b901d186; No-PC apps aacd5fd2, code 69, next 70+), online number 86, races with v0.16.8:** Shadow's hands free in his show before the countdown, nothing else (accepted by the maintainer).
Tested: PC pictures, split screen, PC + Mac on v0.16.8 in a room, updates by themselves from v0.16.8 on Windows and Mac. Not run: phones, Switch, Switch 2, PS5, Linux, Windows Sandbox. Player documents and booklets corrected (many still said v0.16.7).
**In work, not released:** choosing the number of computer racers and the rivals (`claude/cpu-choice`, paused). Learned laps for Unfair (in the code, switched off: `learn` / `line` 0 in cpu_racers.c; a tester's first race with them was a minute slower). Silver's Running Gear with telekinesis (`claude/silver-telekinesis-d24cbb`).

**v0.16.8 is RELEASED (2026-12-30 23:00, tag at 7ac9834d; No-PC apps 99984f92, code 68, next 69+), online number 86 (test builds 87+):** Tails' Cyclone (flies) and Shadow's Dark Rider, Computer racers
(docs/notes/cpu-racers.md), updates that install themselves (Windows, Linux, Mac, No-PC Android), Random Stage, the chat box, CPU Difficulty in rooms, touch layouts, own racer's sounds only, Blaze on Running Gear, renewed older content files.
**Run:** Switch (OLED, handheld, CPU 1020) + Mac + PC in one room with both machines, S23 + PC (before the machines): no desync; Switch 35-60 fps. Split screen. PC and Android zips in Windows Sandbox: PASS. Ten downloads, 180 of 180 content files.
Both machines by pictures from fresh installs of the public PC and Mac zips, offline and in a room; Silver and Blaze built from the disc.
**Not run:** iPhone, PS5, Switch 2, Steam Deck, the machines on a phone.
**Accepted:** both machines, on the test build. **Open:** Switch, Switch 2, PS5, iOS and Android with a PC do not update by themselves.

**Asset Explorer 1.0 is RELEASED (2026-12-29, tag `asset-explorer-v1.0`):** a separate Windows app that takes a player's own disc image apart
(`asset_explorer/`; `python tools/build_asset_explorer.py --zip`). Accepted by the user; vanilla content only (user's decision). Whole disc: 65,394 things converted, 1,160 raw only with a
reason, 0 failed; clean Windows 11 Sandbox PASS from the zip (`tools/test_asset_explorer_sandbox.py`). **Not run:** Windows 10 or "N", a weak PC. On the website
(download page, guides). The website, the Mac app's version and the Discord post take only `v...` releases. Never make it "latest": the game's update check reads that.

**v0.16.7 is RELEASED (2026-12-29, tag at 85b66e5a; No-PC apps 81c5947d, code 67, next 68+), online number 82 (HISTORY 2026-12-29 (later)):** Story rooms of up to four where everybody
races; the room freeze between scenes (`load_gate_block`); a won story race goes on (no replay); the host answers Retry; a lighter Blaze on weak chips; bodies on the cards.
**Run:** Mac + PC + S23 + OLED in one story room, five races, 44,818 checksums equal. **Not run:** the Babylon story, a story to its end, iPhone, PS5, Blaze on an Adreno 61x phone (#116 waits for the player).

**v0.16.6 (2026-12-29, tag at bb99cd91; No-PC apps af2ee8a7, code 66), online number 81: only races with itself (HISTORY 12-28 evening and night):** players 1-4 no longer black after player 5 falls,
black boxes, full tracks in rooms of three and more, Shadow's empty cards, Story picker, mission HUD, online Random, room list, music at 0 %, a new cause for
the Adreno 61x's missing rings / boards (test app 3 waits for the player). Added at night: 5P-8P labels, two online crashes after a line that dropped
out (a racer's record is only taken whole, `g_ss_heal`; `racer_trick_check`), Babylon Guardian's finish (`ss_lap_decided`). Tested on the Mac with up to
five copies; OLED and S23 ran the build before those three.

**v0.16.5 (2026-12-28, tag at 7d6a0979; No-PC apps a27abdce, code 64).** Online number 80.
Online: two-player HUD flicker, the host's steering from a Grand Prix's second race on, a Grand Prix that waited for A, leaving during the results, skate
sounds, Shadow's added boards parting a room (HISTORY 12-27 night, 12-28); PS5 finds gear/ and characters/; Turbulence with Y off by default.
**Run:** a whole online Grand Prix on the maintainer's PC + PS5 (3cc21f02, "it works" but for the wait for A); two PC copies for that one;
clean installs in Windows Sandbox from the zips, PC and Android.
**Not run:** No-PC apps, Switch, PS5 from its zip, Linux, Mac, iPhone / iPad (all compiled). **Switch 2: not compiled.**
**Open:** players kicked from rooms of about five on v0.16.3, no log (ON-53); a guest's lost sounds on a home network (ON-50; its flicker is likely
ON-56, fixed); an Adreno 618 player's missing rings / boards / turbulence (AN-12, waits for the player); levels 4 / 5 end online with the first
finish; Blaze missing in a race (not reproduced); Time Attack runs on tracks whose race phase is not 0xE may not be saved (time_trial.c).
**Next release may take in** Sonic's Chaos Emerald ability (`claude/dhedge-flight`), Super Shadow after Super Sonic is balanced: ask first.

**v0.16.4 (2026-12-27, tag at e9d9673d):** requests to the online server are repeated; the boost bar with a texture pack.

**v0.16.3 (2026-12-26 night, tag at 1fdc437e):** slowdown reports, Blaze's model, character select, type gears, turbulence, HUD, cheats. Number 80.

**v0.16.2 (2026-12-26 evening, tag at 53a91cc5):** the host stuck after a race, Audio Room songs. Online number 79.

**v0.16.1 (2026-12-26 afternoon, tag at 5b35f547):** the Cheats page, Silver and Blaze from every installer.
**Rule:** players may delete their Zero Gravity image; no later version may ask for it again.

**v0.16.0 is RELEASED (2026-12-26, tag at 3a6a5369; No-PC apps from 424d077c, app code 56).** Online number **78**: it cannot
race with v0.15.7 or older. Guides, website (gh-pages) and v0.15.7's "newer version" line are updated. Older details of
every feature: docs/HISTORY.md (dates below) and docs/notes/; the long STATE.md of before is in git at 679036e0.

## What was run from the release (docs/HISTORY.md 2026-12-26, morning)

- **Cold installs PASS:** Mac from the final zip; S23 No-PC app over an older one; Windows Sandbox PC + Android from e77c9219
  (the release differs by the added boards' `trails` key and Black Shot II's files).
- **PC + Mac + S23 + OLED Switch, real server, 3 races on state sync:** the same places on all four, no desync. Switch
  handheld (CPU 1785 / GPU 614 / MEM 2133) 29-60 fps, median about 53; Mac and S23 median 59.9.
- **Compiled only:** Switch 2, PS5 (from its zip), iPhone / iPad, 32-bit Android. Linux: an earlier commit started in WSL.
- **Not tested:** Switch docked, eight players in one room, separate networks by hand, split screen with One-tap grind.

## New in v0.16.0 (all **released**; "accepted" = the user played it and said so)

- **Zero-Delay Online (state sync)** in Free Race, World Grand Prix, Tag Mode and Survival rooms; Story rooms and the menus stay
  lockstep, `SR_SS=0` on the host = lockstep races. The original Switch is online again (rooms of up to four).
  docs/notes/state-sync.md. Survival's hits and knock-outs untested.
- **Silver and Blaze**, built from the player's Zero Gravity disc by the Windows launcher or the No-PC Android app; a room
  where not everyone has them races without them. docs/notes/custom-characters.md.
- **Black Shot and Black Shot II** for Shadow (accepted); gear.ini `trails` places an added board's trail lights.
- **Running Gear:** hold to boost, boost bar, 10 % more of each stat, 20 % more air. docs/notes/running-shoes.md.
- **Achievements** (own_ach.c; docs/notes/achievements-list.md): offline; the pictures come from the user, none ship yet.
- **Turbulence with Y** (accepted; off by default since v0.16.5), **One-tap grind** (accepted on PC, off by default), rear-view icons online,
  RecompLauncher support (tested with a script in its place only), the Steam start fix (not tried inside Steam).

## Known problems

- **PowerVR driver crash:** worked around in v0.16.2, not tried on such a phone. PC-11 (tracks load late): no log.
- **Story rooms stay lockstep** (a little input delay); with five to eight players only the host races.
- Rooms of two: the start countdown's decimals are cut off at the edge of the picture (v0.16.6 too).
- A six-player room lost every player at once (needs a guest's log); a fifth player falling off the map (not reproduced).
- Other racers can move unevenly on a shaky line (no smoothing yet). Nothing checks what a machine says about its racer.
- **Rare hang while booting** (2 of 200 starts with 8-11 copies on one PC): guest threads wait in `handoff()` (sched.c). [confirmed]
- Humans 5-8 show as COM tags. Switch 2: online off until a hardware run.
- PowerVR phones: start crash and picture size fixed (#45), races can be slow; no such phone here.
- A replay's checksums differ from the recording for 278 frames from frame 6142 (never the racers). Not looked into.
- `tools/test_online_room.py` cannot reach a session; use `SR_AUTO_ONLINE` rooms (`tools/test_online_start.py`).

## Next tests and open work

1. The tied-finish menu fault above, then smoother movement of other racers; Story rooms on state sync.
2. Players' reports on v0.16.0 (Discord #bug-reports, `py -3 tools/gh_inbox.py`); #110 RecompLauncher is open.
3. Hardware runs: Switch docked, Switch 2 online, PS5 (community tester), iPhone, a real Steam Deck, eight real players.
4. A stand-in for rooms where not everyone has Silver and Blaze. Before each release open every settings page once
   (`SR_TEST_MENU=<0-13>`): the Cheats crash was missed that way.
5. #6 rare "Now Loading" hang after a race: the `[stuck]` log report should catch it (docs/notes/loading-hang.md).
6. v1.0 scope: #37 volume sliders, music packs; docs/notes/architecture-roadmap.md.

## Release build and test

- `tools/make_release.py --version <v> --flavor <pc|android|switch|switch2|linux|ps5|mac|ios> --extras <content folder>`; the PS5
  zip needs a clean tree and `--ps5-buildkit`. The content folder is local (142 files) and never in git.
- PS5 alpha (community port by magatsu_): built each release, not run on hardware by the maintainer.
- PC zips can be content-checked against the last release before upload; release assets are zips only.
