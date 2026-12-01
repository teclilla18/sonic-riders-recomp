# State (2026-12-01: Switch 2 online works on the four-player branch; Linux online passes PC+WSL races)

## Release candidate v0.11.0 (main, 2026-12-01)

- In: four-player online (LAN + invite codes; relay code present, no server address yet), start-line slow motion fix
  (other views skipped before decode), air gauge fix (NET_COMPAT 14), packet budget + relay limits, Linux online,
  Switch 2 online app (experimental), RecompLauncher Easy Setup (--prepare), #42 Mali safe mode, FPS drop reports,
  #35 Fit-to-screen models + speed view, 32-bit no-PC app (#45 PowerVR freeze = known issue).
- Tested: PC 4P relay room of the merged build 5,400 frames equal; all four targets build. User-played: 4P LAN with
  PC + OLED + S23 + Switch 2 on 62a044a (slow motion seen, since fixed; fix not yet played on consoles).
  Not tested on hardware: the merged Mali / FPS-drop / 32-bit / #35 code; RecompLauncher prepare inside the launcher.
- Known issues for the notes: some 3-4P HUD pieces out of place (other seats' LEVEL UP!!, 4th seat on PC).

## Released

- **[v0.10.2](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.10.2)** (latest, 2026-11-26 late night):
  Switch Open Online crash fixed: the in-game restart is impossible on Switch (the loader maps the next NRO in the same
  process), so online has its own app sonicriders-online.nro ("Sonic Riders Online", Online icon) in
  /switch/sonicriders-online/, plus an Online HOME icon (make_forwarder.py --online, 010053520d9b0000). OLED handheld
  (CPU 1785 / GPU 614 / MEM 2133) vs PC v0.10.1 LAN: 15,600 checksums equal [confirmed]; user ran the update on a second
  Switch 1 with both HOME icons [confirmed, user]. #42: ARM Mali uses legacy Vulkan render passes, crash reports name the
  renderer step (S23 validation 0 errors both paths; no Mali device) [likely]. Launcher banner restored. No-PC app v0.7
  (code 7). Cold Sandbox PASS PC (+ space) and Android. NET_COMPAT unchanged (races v0.10.0 / v0.10.1).
- **v0.10.1** (2026-11-26, `30ba4c3`): end-of-frame present no longer writes into a freed texture (Vulkan/GL/deko3d);
  did not fix #42. **v0.10.0 Online Beta** (2026-11-26, `ecdd995`): 2-player online crossplay (PC, Switch, Android;
  LAN + invite codes; Race Room chat), balanced Super Sonic + Limit Break, Android without a PC. **v0.9.0 Stable**
  (2026-11-20, `bce3a5f`): Hold to boost, Auto spin, Cheats tab; Linux / iOS stay on v0.9.0.
- **[Switch 2 Alpha 3](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.9.0-switch2-alpha.3)**
  (pre-release; tag `67710d8`). Cold Sandbox PASS.
- **Rule (user, 2026-11-20): never delete a GitHub release** (the download totals reset when one is deleted).

## On main since v0.10.2

- **Air gauge fix (62a044a, NET_COMPAT 14):** 3-4P rooms showed a full tank as half (the gauge ran its split-screen
  sequence); now its single-player one. PC: bars match each seat's air, 3P/4P rooms equal [confirmed]. **On the devices
  2026-12-01 (readbacks equal):** OLED sonicriders-online.nro 0463a917 (rollback .before-gauge14.nro), S23 main APK
  2c459280 (rollback online-relay build/old/phone-backup/before-gauge14.apk), Switch 2 online NRO 5e14431d (rollback
  sr2o-before-gauge14.nro), boys' Desktop folder 0463a917 (old copy in online-relay build/old/boys-folder-13). Not played yet.
- **Release line work (2026-12-01, `claude/online-relay` 80cd191, pushed):** linux-online + switch2-online merged
  (532d8d8); input packets sized to the transport budget + relay limits sized for a full room (the stall reproduced
  with tools/netem_proxy.py, then fixed); PC: 4P relay with delay/jitter/2 % loss 3,000 frames equal, plain 4P relay +
  2P LAN 5,400 equal [confirmed]. Not on hardware yet. Next: air tank gauge, 4th-seat HUD, relay deploy.
- **Architecture roadmap, second pass** (2026-12-01, docs only, approved in principle): docs/notes/architecture-roadmap.md
  = tracks A (4P release, now), L (loader safety + build manifest), F, B, C, D, E, R, with an 18-step order and
  acceptance. Found in code: **the relay drops input packets above 1,024 bytes of payload, but the host sends up to
  1,102 at 4 players** (32-frame resend window): a 4P relay room can stall after a ~0.5 s hiccup [likely, test
  pending] = release blocker, step 1. Also confirmed: si.c latch [4] (`ch & 3`), hud_tasks[..][4], M_VOTES fixed
  12 bytes, maxSeats 4, no range checks in the DOL loader, runtime DOL not tied to the build.
- **README badges** (30ca493, user's request 2026-11-30): big "Riders Rebuilt - Official website" badge on top,
  shields grouped in three rows, Decomp Buddy pair, RecompLauncher alone and centred at the bottom.
- **RecompLauncher support** (f43bf7b, 837844f): `setup/recomplauncher.json` (schema-valid) goes into the PC zip next to
  the launcher; the launcher takes `--iso <path>` (pre-selects the disc; tested by launcher screenshot, path with
  spaces); with RECOMPLAUNCHER=1 the launcher and game skip their update checks (compiled only, not run); README
  badge. Not tried inside RecompLauncher itself [uncertain]. Ships in the next release's PC zip.
- Race Room typing chat (website) is live: server/race-room/ (Cloudflare Worker riders-rebuilt-race-room); deploy steps in
  its README.md; Game Dev links/media accepted live, video player untested.

## Work in progress (branches, not on main)

0. **FPS drop reports** (`claude/fps-drop-report` 90075f5 from main, pushed; no-PC Android copy `claude/standalone-drop`
   04191d08, pushed): in a race, under 85 % of 60 fps over a second or one frame over 100 ms saves the last 5 s
   (per-frame split, GPU, settings, newest log lines) to fps-drop-reports/; F1 > About > FPS drops > Share (Android
   share sheet + copy in Download/SonicRiders; PC opens the folder; Switch shows the path). On by default
   (drop_reports). Tested: PC perftest with SR_TEST_GAME_LOAD_MS=14; S23 QA slot: 3 reports, share sheet, earlier
   report found after restart [confirmed]. Not built for Switch. A test zip (no-PC arm64 code 10, same signer as v0.7)
   went to the requesting Ayn Thor player on Discord (user sent it). Next: read their report; merge for the next release.
00. **RVZ import + clear disc errors** (`claude/standalone-rvz` 925c28e, pushed): shipped to #45 as the 32-bit test zip v0.9.

1. **Music packs** (`claude/music-loader`, worktree `.local/music-loader`, pushed): own songs per stage
   (`mods/<pack>/music/<stage>/`, MP3/OGG/FLAC/WAV/ADX), shuffle per race, D-pad hold picks song 1-4, Music tab in
   the settings menu, `music.ini` choices. Notes: docs/notes/music.md (on the branch).
   - Tested: PC routes; **user-played on Switch 1: shuffle and all four D-pad picks work** [confirmed]. Format
     conversion tested on PC only. The guard's file limit is 1 MB on this branch (user's choice, for dr_flac.h).
   - **Next: the PC launcher Music page** (one focused piece; design = the mockup
     https://claude.ai/artifact/Xd8GembqJmoXYtM55yVLER), **then docs/MUSIC.md** (player guide with pictures), then
     merge to main and release. Menu-music categories (S20...) and naming the D-pad directions are open.
2. **Switch 2 online** (`claude/switch2-online` **375ae12**+ pushed, worktree `.local/switch2-online`; = online-relay
   a84e312 + merge of claude/switch2-mainline + Linux keepalive): the Switch 2 Online app was black because start-up
   (lobby, net) ran before the main thread drew; now `boot_after_render` runs on its own thread (main.c, cb90ff2).
   Second NRO "Sonic Riders Online - Switch 2" with the Online icon (tools/switch2_build.py). Crash timeline ring
   (timeline.c, dumped on GPU loss), log flushed twice a second + streamed to the PC over nxlink
   (tools/switch2_netload.py, platform_switch2.c nxlink_tail; connect now retried, untested). **Hardware
   (handheld, stock clocks; kaiHEN 2026-11 + SDK 20261117):** offline scripted race OK; online S2 hosts in the lobby,
   PC joins: 5,159 then **17,813 frames, all checksums equal, ~60 fps, no GPU loss** (old build lost the GPU at
   ~700) [confirmed]. Not yet: finish line (auto-stop SR_SWITCH2_FRAMES too low), 3 back-to-back races, relay,
   4-player with OLED/S23, S2 vs Linux. Newer SDK (libounce 20261127, OunceVK 20261123.1) opt-in, compiles, not run.
2b. **Linux / Steam Deck online** (`claude/linux-online` df02ad4, pushed): keepalive thread resends the last input
   packet while the game is held >1 s (netplay.c ka_thread; WSL shader stalls dropped players after 4 s; NET_COMPAT
   stays 13), restart-to-Online keeps the disc path (platform_host.c), Linux setup adds "Sonic Riders Online" launcher.
   Tested PC + WSL Ubuntu 24.04 (tools/test_online_room.py --linux-seats): 2P direct 5400 equal, 4P relay (2 Linux +
   2 Windows) 5400 equal, 2P LAN full race to the finish 24000 equal [confirmed]. Not tried: a real Deck, Linux vs
   Switch/Android (an S23 attempt failed on my side: adb path).

## Open items (priority order)

**Next release scope (user, 2026-12-01, yes / no per item):** yes: four-player online (after the packet budget
fix), our relay server on Oracle Always Free US East as the internet default (LAN / direct stay), Linux / Steam Deck
online, the Switch 2 online app (experimental), the #42 Mali fix (whole safe mode if the single setting is not found
in time), FPS drop reports on every platform (check a frame cap below 60 against the target), a live "Online now"
count on website + launcher, the guest-to-guest relay shortcut only if the harness proves it, the 32-bit no-PC
Android app as an official download (#45 PowerVR freeze as a known issue), #35 Fit-to-screen model fix + the speed
view, a first compatibility check naming differing mod / game files (texture packs allowed). No: music packs, #37
volume sliders.

0. **v1.0 scope (user, 2026-11-28):** no crashes on any platform + what was promised (four-player online, #37
   volume sliders) + **achievements** (built in on every platform, own list, Unleashed Recompiled style; no unlocks
   with any Cheats option on; split-screen: player 1 only; also forwarded to RecompLauncher's Recomp Achievements
   when it starts the game) + music packs. Graphics polish (#7, #4, #3) and stock-clock 60 fps (#1, #2) after v1.0.
1. **#42: the Mali test build fixes the crash** (reporter, 2026-11-30 22:43: Free Race and Story start, every
   drawing style, Mali-G57, 15-25 fps) [confirmed by the reporter]. Build: `claude/issue42-pipelog` 47e708a (from main),
   no-PC copy `claude/standalone-issue42` 2560a2d (not merged); zip RidersRebuilt-Android-NoPC-Mali-test.zip on the
   v0.10.2 release. On ARM Mali a safe mode turns off dual-source blending, push descriptors, specialized shaders,
   the pipeline cache and prewarm (SR_VK_MALI_SAFE=0 off, =1 on other GPUs); on the S23 it costs 1.5x fps
   (35.6/41.5 vs 51.7/54.4). Earlier: v0.10.1 and v0.10.2 did not fix it (driver SIGSEGV libGLES_mali.so+8FB1A0 after
   vkCreateGraphicsPipelines). **Next:** find which switch matters (one at a time, a test build per switch or an
   env.txt switch the reporter can flip), keep only that one for Mali, then ship in the next release. No reply sent
   yet (needs the user's OK; a short thanks + "we will find the one setting that matters" fits).
2. **Four-player online update** (promised as "coming soon"): `claude/online-relay` **a84e312** (pushed, not merged;
   **NET_COMPAT 13**): rooms of 4, one picture per device for 3-4P, voting, leavers become CPU racers.
   **Hardware race 5 (2026-11-30, 8acde1c; OLED host handheld CPU 1785 / GPU 614.4 / MEM 2133, S23, PC bot):** ~299,000
   checksums equal; no red bars on the left (user); the bot (mid-race) and the S23 (race 2) became CPU racers at
   once (user saw the S23 one) [confirmed]; the Retry race set up the solo HUD again (log) [likely]. The S23 fell
   from 60 to ~52 fps halfway through a long race (likely heat; the others waited for it) [likely].
   New from the user: the S23 player's item capsule and wrong-way icons showed on the OLED.
   **Fixed on PC since (a84e312, PC 3P/4P/2P + leave runs, checksums equal):** other players' action icons hidden
   (scene renderer 818201C8 racer loops tagged per seat); own icon moved with its view; trick rank (task 8181F020)
   in the 1P spots at full size, others' hidden; air tank Lv 2/3 checked against an offline 1P race (same marks).
   Item capsule / wrong-way icons: likely the same loops, not seen on PC [likely]. Built for Switch + Android and
   on the devices (below), **not played yet**. Decisions: Player Entry stays as is; vote stays 15 s (ends 1 s after
   all voted). Open: the 4th seat's HUD is pulled in with the timer under the map in a 4P PC room (older than these
   fixes) [uncertain]; racer tags / player markers. Debug: SR_HUDTASK=1 / SR_HIDE_TASK / SR_TRICKLOG.
   Notes: docs/notes/online-roadmap.md (on the branch). User wishes: wrong way without respawn or ring loss (an
   option, NET_COMPAT), less heat / better speed on Android (study other recomps), Linux / Steam Deck in online
   crossplay (Linux builds the same POSIX network code; needs a build + crossplay race + zip).
   Also promised for the next release: **#37** in-game volume sliders. Follow-ups: #39 Android cutscenes after sleep,
   first-use texture-pack stalls online, #38 can be answered/closed (no-PC Android shipped in v0.10.0; user's call).
3. Switch 2 into the main release (above).
4. **Super Sonic flight fix** (off-by-default option): after an air trick he stays on his board. SR_FLYLOG=1
   (runtime/src/super_flight.c). Also: iOS v0.9.0 zip from the Mac session.
5. **Switch 2 online GPU crash**: not seen on claude/switch2-online (17,813 frames, 2026-12-01) [likely gone; cause
   of the old one unknown]. The timeline ring will show it if it returns.
6. **#45 32-bit Android** (was #33, closed 2026-11-27 as off topic; Redmi A3, PowerVR GE8320). New: a **no-PC
   32-bit app** (`claude/standalone-armv7` 91ee6eb, not merged): 32-bit Termux clang/lld, Python 3.11 (last Chaquopy
   with 32-bit ARM), armv7 dtk; includes test 2 (PowerVR full-area EFB + quad clears). Tested on the S23 in 32-bit:
   on-phone build ~6 min, Metal City race ~43-47 fps [confirmed on S23]; **not tried on PowerVR** [uncertain].
   Test zip RidersRebuilt-Android-NoPC-32bit-test.zip on the v0.10.2 release, **replaced 2026-11-27 night by v0.9**
   (code 9: RVZ import + clear disc errors; the reporter's "ISO" was rejected by v0.8's one generic message).
   #45 comment 7228732515 (user's casual tone). 2026-11-28 the reporter: disc accepted, but a black screen after
   pressing Start. 2026-11-29 reply (comment 7263035492) asks whether the app closes or stays black, the crash
   report from Download/SonicRiders, phone model and Android version. **2026-11-30 reporter:** the black screen is
   gone; after character select and Start the game freezes at the stage and the phone's System UI crashes (phone
   restart needed): likely a GPU driver hang, no report attached [uncertain]. Next (no reply yet, user's call): a
   log-always 32-bit test build (log flushed to Download/SonicRiders every second) to see the last step.
   Zip names from the next release: RidersRebuilt-Android-NoPC-64bit-<v>.zip (+ -32bit-); never rename
   SonicRiders-Android-Setup-<v>.zip (the launcher updater matches it).
7. **#6** rare post-race "Now Loading" hang (docs/notes/loading-hang.md). **#29**: fix released in v0.8.7; ask the
   user whether it can be closed. **#31**: Switch Lite update stuck at 0.1.0, no reply yet.
8. **Online lag, PC vs PC internet (2026-11-27, v0.10.2)**: the joiner's PC at 3x + 4x MSAA was GPU-bound in race 2
   and lockstep made the host wait 7-15 ms/frame [confirmed by both logs]. Open [uncertain]: ~100 "game code" hitches
   (50-90 ms) at the same frames on both PCs, and 0.45-0.6 s hitches at the same frames on all three devices in
   hardware race 5. That tester is no longer available (user, 2026-11-30): a rerun needs another player.
9. **#46** (opened by the user 2026-11-27 from a Discord idea): Mario Kart style catch-up items, an off-by-default
   option; ideas only. Discussions #44 (EzyGC, future support) and #47 ("Free Play" mode) not answered yet.
10. **Switch texture-pack first-appearance freezes**: decode on a worker (texpack.c, gx_texture.c). The user's 4K pack
   caused 113 of 126 stalls on Switch 1 (and audio speed wobble, since everything follows game speed). A YouTube comment (2026-11-30) asks the same on PC (RTX 3090: HD packs stutter) and for a sharper 4-3-2-1 countdown.
11. Super Sonic overhaul (Riders Rebuilt only; plan only). History-only CI failure: ask before changing `--history`.

## Devices (user's own)

- **Switch 1 (OLED)**: /switch/sonicriders-online/sonicriders-online.nro = **online-relay a84e312 (0ad25d0f, NET_COMPAT
  13)**, rollbacks there: .before-relay4.nro (8acde1c 42568d6d), .before-relay3.nro (4cb2b36 f5339dcc),
  .before-relay2.nro, .before-m3.nro. /switch/sonicriders/sonicriders.nro = v0.10.2 test build bdaf608a; the
  music-pack build kept as sonicriders.music-v090-before-v0101.nro. Online HOME icon NSP in /switch/sonicriders-online/.
  sys-clk profiles for 010053520D9A0000 / 9B0000 (handheld 1785/614/2133, docked 1785/1152/2133).
- **Second Switch 1**: updated to v0.10.2 with the release installer (both HOME icons installed, user-confirmed);
  leftovers in /switch/sonicriders/_delete-me/. Runs stock clocks (no sys-clk profile; user's call).
- **S23**: main app net.srnative.sonicriders = **online-relay a84e312 (2fa5c7c6)**, rollbacks in
  .local/online-relay/build/old/phone-backup/: before-relay4.apk (8acde1c 48f90225), before-relay3.apk (f6cdcf95),
  before-relay2.apk. No-PC app net.srnative.sonicriders.standalone v0.7 (code 7). QA slot
  (net.srnative.sonicriders.standalone.qa): #42 Mali test code 16; rollback .local/standalone-armv7/build/old/phone-backup/.
- **Switch 2** (for the user's own play, 2026-12-01 night): /switch/sonicriders-switch2/sonicriders-switch2.nro =
  switch2-online 8b6e04e offline build bca6dbbb (v0.10.2-era, no music packs), /switch/sonicriders-switch2-online/
  sonicriders-switch2-online.nro = 8b6e04e 1330b8ce (NET_COMPAT 13, same as OLED/S23 a84e312); readbacks OK. env.txt
  clean (SR_SWITCH2_FRAMES=0; old test script kept as env.online-test.txt); mods on: HD textures, music, astro
  waterfall (GXSRTE off). Rollbacks on the SD: sr2-before-online.nro (music build f51cd3d9),
  .nro.online-test-1d0a6313, sr2o-before-relay.nro. kaiHEN 20261128.1 + seedsow-semi-untethered: homebrew is back
  (user; first re-entry took ~30 min of retries, so restarts stay rare). Never ask for a restart.
  File copy: **SW2Transfer** FTP port 6700 (fast, used 2026-12-01) or OunceFTP 10.0.0.114:1337 (cwd + short names).
- **Boys' two Switch 1s**: still v0.10.2 Online (older compat); the a84e312 online NRO (0ad25d0f) + steps are in a
  Desktop folder for the user to copy by hand.
  Its FTP server (OunceFTP, 10.0.0.114:1337) needs cwd + short names (full paths with spaces fail) and once crashed
  on a folder create by full path; cwd + MKD name worked.

## Next hardware test

- **Family play result (user, 2026-12-01 night):** Switch 2 offline and online both worked [confirmed, user]. The air
  tank was still wrong in the last online race: S23 screenshots show a full tank at level 2 but the gauge only half
  full [confirmed, user; not yet looked at]. Next: compare the gauge fill code with the 1P race (four-player HUD work).
- Switch 2 on kaiHEN 20261128.1 (homebrew back): do the SDK20261117 builds just installed start and play (user's
  family play: S2 + OLED/S23 + boys' Switches once updated)? Then the online pass bar:
  full race to the finish, 3 back-to-back lobby -> race -> lobby, one over the relay, S2 + OLED + S23 + PC 4P,
  S2 vs Linux; offline fps vs the old build. Use the netloader (hbmenu Y).
- Four-player online, a84e312 (OLED + S23 + PC bot): own icons only; trick rank; air tank; Retry HUD (mode + clocks).
- #42: which safe-mode switch matters. #45: log-always 32-bit build. Ayn Thor: FPS drop report.
