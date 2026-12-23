# State (2026-12-20, v0.15.5 · Better Online Compatibility released)

Latest public release: **v0.15.5 · Better Online Compatibility** (2026-12-20, from branch `claude/online-delay`,
merged into main; 7 setup zips + No-PC 64/32-bit code 37 from `claude/nopc-online-test1`). It replaces v0.15.0-v0.15.2
(user decision: their pages removed, their notes folded into v0.15.5's page; copies in `.local/release-tonight-work/
saved-before-v0155/`, local). Online version unchanged (49).

What it fixed (all PC-tested with self-driving copies through a private relay; details docs/HISTORY.md 2026-12-19/20):
far players (relay hello resend, newest-frame packets, delay = 2x slowest leg up to 60 frames, ping before Start);
host waits outside race phase E for a late guest still answering (the "Connection lost after Ready" drop); AX
mixing stays on the game thread after a session (near-silent sound); racer tags in 3-8P one-picture views
(8183377C on the seat's view, swapped self tests); dark split-map panel hidden; end-of-race menu picked at
4/10/16 frames; 5x7 fallback font for labels; start-charge gauge per player; iOS online enabled (Switch stays off).

Tested for the release: regression 8P host hand-over, 3P host gone at load, 3P leave at Player Entry; PC + Mac +
S23 (release-signed No-PC v0.15.5) in one room, in sync, 60 fps on the phone; cold Windows Sandbox PC + Android
PASS (two installs each); all targets compile. NOT tested: iOS on a device, Switch / Switch 2 hardware with this
version (OLED was asleep; still test5), 32-bit No-PC on a device. Known: humans 5-8 show as COM tags; ~1 s ping
apart = late presses (lockstep limit; rollback study `claude/rollback-feasibility`: rollback hides ~3 frames on
PC, 1 on S23, 0 on Switch).

## PlayStation 5 alpha (2026-12-21)

**Released** as an extra download on v0.15.5 (`SonicRiders-PS5-Setup-v0.15.5.zip`): a community port by magatsu_
(Discord), now in the tree (`ps5/`, `setup.ps1 -Target ps5`, `make_release.py --flavor ps5`; guide
docs/install-ps5.md). **Tested** by us: the Windows build from the tree and from the release zip (signed title
folder made). **Not tested** by us: any PS5 (none here; the contributor ran their own build, online with PC
included). Each release: build the PS5 zip too and say it was not run on hardware by the maintainer.

## Chaos Emerald: 25-ring boost, 60-ring start and Limit Break options (2026-12-22, for the next release)

**Implemented** on `claude/limit-break-options` (PR against main): every racer on the Chaos Emerald pays 25 rings
per boost (option `emerald_boost_25`, on by default; off: 40) and starts a race with 60 rings (`emerald_start_60`,
on by default; off: 50 offline, 30 online), and Limit Break has four switches under it
(`lb_speed`, `lb_hold`, `lb_rings`, `lb_cost`, all on = Limit Break as before). F1 > Game rules and the PC
launcher's Game page; a room uses the host's values (WELCOME byte 7; recordings keep theirs). NET_COMPAT 50; online
every Chaos Emerald rider now uses the Super tuning (before: Super Sonic only). **Tested** on PC only: see
docs/HISTORY.md 2026-12-22. **Not tested:** Switch, Android, iOS, Mac, Linux builds and menus; the launcher page by
hand. **Not accepted** yet (the user has not played it).

## PC picture audit, Picture page and Running Gear look-back (2026-12-22, for the next release)

**Implemented** and **tested** on PC only (RTX 3060, 1920x1080; frozen-frame audits on Metal City and the night
track, a unit test, menu pictures). **Accepted** by the user on the Desktop test build (2026-12-23: "Looks good"),
merged to main the same day. Not released.

- Every PC picture option was compared on the same held race frame (`SR_AUDIT`, tools/picture_audit). Fixed: racers
  shaded by sun shadows / ambient occlusion / ray-traced shade (racer mask, also sent to the graphics module in the
  scene copy's alpha), Modern racer light too bright, bounce light and bloom / sun rays lifting whole scenes, High and
  Ultra too dark, occlusion levels out of order, "Effects" renamed Speed lines. Notes: docs/notes/picture-presets.md.
- Picture page: "On day tracks too" under Reflections, Dynamic resolution inside Upscaling, presets keep depth of
  field / lens / rain / the day switch, Volumetric light Ultra and Shadows High move together.
- Running Gear: Sonic no longer looks back at speed (it dropped him into the skating pose).
- The start-charge hint checks the menu font each time (broken letters seen on the night track).
- The optional Windows graphics module (`rr_graphics.dll`) changed (tools/build_pc_graphics.ps1): hand out the new
  build with the picture extras. Old and new modules work with old and new games (no ABI change); with an old
  module ray-traced shade still falls on the racers.
- NOT tested: other graphics cards, macOS (the mask shares a texture unit there), split screen, hands-on play.

## What v0.15.0 holds (status)

- **Eight players online, BETA** (PC, Linux, Android, Mac; never on iOS): up to eight humans in one race, in-game
  Mode Select > Online (no launcher or overlay Online page any more). Tested by the user tonight: fifth live
  8-player round (PC host + S23 + six self-driving fill-ins, live relay): no desync, host hand-over worked, both
  devices back to the menu [confirmed]. Fixed in earlier rounds: false hand-over by a dropped player, black
  Returning screen, cosmetic "games no longer match" (the check compares position, speed, lap, air, level, state).
- **Switch and Switch 2: online off** (Mode Select shows no Online row). Switch installer: one HOME icon, no
  "Sonic Riders Online" app (an old one on a card is updated and just starts the game).
- PC picture overhaul (quality groups, Low-Ultra presets, skies), Running Gear changes, fair 100-ring capsules,
  touch and keyboard fixes, idle sleep (patches.txt 80010574, sched_idle_wait). Details: CHANGELOG.md v0.15.0.
- Android: PowerVR crash self-test + background pipelines (#45) and the stuck-loading report (#6, #104) are now in
  the PC-assisted app too (were No-PC only).

## Tested for the release (2026-12-18)

- All six targets compile (Windows, Switch, Switch 2, Android arm64 + armv7, Linux/WSL). Switch 2 needed a fix
  after the Mac merge (render_vk.c sky fields).
- PC zip: install from the zip + SR_PERFTEST with the AI on player 1: 59.94 fps 1P and 2P demo races, no errors.
- Cold Windows Sandbox from the zips: PC PASS (two installs), Android PASS.
- Mac zip (Mac session): cold install on an M1 Pro, Metal City AI race 60 fps with the custom sky; iOS zip built
  an unsigned .ipa.
- Fair 100-ring capsules: **accepted** by the user (PC, offline, Desktop BAT bf7184e1); not tested online with two
  real players or with the F1 switch off.
- Choose story character (Story Mode as anyone): tested on PC only (not Babylon, four-entry races, Retry, Switch,
  Android).
- NOT tested: Switch / Switch 2 / Android / Linux runs from this commit (idle-sleep change untested on Switch and
  Android hardware), fair capsule pickup by hand, keyboard name typing, phone touch layout, iOS app on a device,
  Mac sound, Mac online with this exact commit.

## Next tests and open work

- No-PC Android apps for v0.15.0: merge `claude/release-8p` into the No-PC line (`claude/nopc-thor-drift`, clean
  merge), version code 34+, release signing needs the user's OK, then an S23 run.
- Eight players: more live rounds with real players on separate networks; results artwork and pacing with 8
  racers; docs/notes/eight-players.md.
- Switch 2 online needs a hardware run before it can be switched on again; Switch 1 cannot hold 8 racers at speed.
- #45 needs a race result from an affected PowerVR phone; #42 one-setting-at-a-time tests on Mali.
- #6 rare post-race "Now Loading" hang: the new `[stuck]` log report should catch it (docs/notes/loading-hang.md).
- Test a real Steam Deck against another device; Super Sonic overhaul is plan only.
- v1.0 scope: #37 volume sliders, achievements, music packs; roadmap in docs/notes/architecture-roadmap.md.
- Feature notes: Running Shoes (docs/notes/running-shoes.md, sonics-shoes-roadmap.md), macOS (docs/notes/ios.md).
