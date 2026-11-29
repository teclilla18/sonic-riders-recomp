# State (2026-11-28: RecompLauncher support, v1.0 plan)

## Released

- **[v0.10.2](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.10.2)** (latest, 2026-11-26 late night):
  Switch Open Online crash fixed: the in-game restart is impossible on Switch (the loader maps the next NRO in the same
  process), so online has its own app sonicriders-online.nro ("Sonic Riders Online", Online icon) in
  /switch/sonicriders-online/, plus an Online HOME icon (make_forwarder.py --online, 010053520d9b0000). OLED handheld
  (CPU 1785 / GPU 614 / MEM 2133) vs PC v0.10.1 LAN: 15,600 checksums equal [confirmed]; user ran the update on a second
  Switch 1 with both HOME icons [confirmed, user]. #42: ARM Mali uses legacy Vulkan render passes, crash reports name the
  renderer step (S23 validation 0 errors both paths; no Mali device) [likely]. Launcher banner restored. No-PC app v0.7
  (code 7). Cold Sandbox PASS PC (+ space) and Android. NET_COMPAT unchanged (races v0.10.0 / v0.10.1).
- **[v0.10.1](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.10.1)** (2026-11-26; tag `30ba4c3`):
  #42 fix. Since v0.10.0 every frame's end-of-frame present ran as an EFB copy into texture 0 (0x0 area); after the
  texture cache freed texture 0 (often at race start) frames wrote into a destroyed image, and Mali drivers crashed.
  Now only the pre-boot Online screen copies (copy[4] set), in render_vk.c / render_gl.c / render_deko.c. Tested: S23
  Vulkan validation 15 -> 0 errors, PC scripted demo, Switch built only; **not run on a Mali phone** [likely fixed].
  Cold Sandbox PASS (PC + space path, Android). Android no-PC app v0.6 (code 6, same signer) carries the fixed
  runtime.o: S23 update over v0.2 kept data, Build update on the phone, scripted 1P/2P races ran [confirmed on S23].
  NET_COMPAT unchanged: v0.10.0 and v0.10.1 race each other.
  **#42 NOT fixed for the reporter** (comment 2026-11-26 night): same crash at race / story start on v0.10.1 itself
  (no-PC app 0.6, build 30ba4c3e), Infinix X6886, Mali-G57 MC2, Android 16: SIGSEGV address 0x64 inside
  libGLES_mali.so (+8FB1A0). Log kept locally in .local/issue42-logs/ [confirmed: the fix did not cover this phone].
- **[v0.10.0 Online Beta](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.10.0)** (2026-11-26;
  tag `ecdd995`): two-player online crossplay (PC, Switch family, 64-bit Android; LAN + internet invite codes; Race Room
  live chat on the website), balanced Super Sonic + Limit Break option, Android without a PC (beta,
  `RidersRebuilt-Android-NoPC-v0.10.0.zip`), Riders Rebuilt name, RR launcher icon. Cold Sandbox PASS (PC + space path,
  Android) on d3a83ee; the later commits only change the launcher icon and docs. Linux / iOS stay on v0.9.0.
  Four-player online: next update (in testing on codex/online-four).
- **[v0.9.0 Stable](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.9.0)** (2026-11-20;
  tag `bce3a5f`): Hold to boost, Auto spin (#23), same character for several players, Super Sonic ring magnet /
  Ring Replenish / 350 km/h held boost, Cheats tab, Switch sleep + start-up clock fixes, unpacked-not-installed
  check. Super Sonic flight is an experimental option, off by default. Zips: PC, Switch, Android, Linux. Cold
  Sandbox PASS: PC (+ space path), Android. iOS zip SonicRiders-iOS-Setup-v0.9.0.zip added to v0.9.0 2026-11-23 (no cold Mac test); guides point to it.
- **[Switch 2 Alpha 3](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.9.0-switch2-alpha.3)**
  (pre-release; tag `67710d8`). Cold Sandbox PASS.
- **Rule (user, 2026-11-20): never delete a GitHub release** (the download totals reset when one is deleted).

## On main since v0.10.2

- **RecompLauncher support** (f43bf7b, 837844f): `setup/recomplauncher.json` (schema-valid) goes into the PC zip next to
  the launcher; the launcher takes `--iso <path>` (pre-selects the disc; tested by launcher screenshot, path with
  spaces); with RECOMPLAUNCHER=1 the launcher and game skip their update checks (compiled only, not run); README
  badge. Not tried inside RecompLauncher itself [uncertain]. Ships in the next release's PC zip.
- Race Room typing chat (website) is live: server/race-room/ (Cloudflare Worker riders-rebuilt-race-room); deploy steps in
  its README.md; Game Dev links/media accepted live, video player untested.

## Work in progress (branches, not on main)

000. **Online relay roadmap** (user's plan 2026-11-28: lobby + relay before four-player; `claude/online-relay`, pushed;
   roadmap in docs/notes/online-roadmap.md, design + capacity in docs/notes/online-relay.md). **Milestone 1**
   implemented + PC-tested: in-race connection box (ping / delay / bars, rolling median, colour from lockstep's
   margin), check-digit invite codes (old codes still read), same-house join of an internet room (CODEFIND probe),
   docs/MULTIPLAYER.md. **Milestone 2** implemented + PC-tested: Go lobby/relay server (server/relay, 11 unit tests,
   load test 400 players 0 % loss on this PC) and the game client (relay.c; Online tab: Quick race, rooms, 10-digit
   private codes); two-copy races by code / quick / browse each 5,400 frames, checksums equal. Switch and Android
   build; **nothing run on hardware or across real networks; nothing deployed** (no server built in). Website link on
   local branch `claude/online-relay-site` (gh-pages, not pushed). Waiting on the user: Oracle sign-up, HTTPS status
   choice, guide pictures.
   **Milestone 3** (301d00a) implemented + PC-tested: rooms of up to 4; own full-screen picture for 3 and 4 players
   (other views' draws dropped); a guest leaving keeps the race going (frozen, then CPU, places last; silent guest
   dropped after 4 s); F1 > Online "Leave and go back to the lobby" (PC/Android); ready ticks in relay rooms; stage
   voting at Track Select (16 tracks, SR_NOVOTE=1 off). PC: 4P/3P relay 5,400 equal; 4P leave + finish 26,000 equal.
   **Hardware race 1** (2026-11-28, Home network: OLED host handheld CPU 1785 / GPU 614.4 / MEM 2133, S23, PC bot
   killed mid-race): 30,236 checksums equal, leaver placed 3rd, vote ran, OLED ~60 fps [confirmed]. Seen there and
   fixed after (PC-checked only): smeared speed blur in a quarter of the screen (3-view trail), floating COM / 3P
   tags (now hidden), 9.9 s pause when a guest vanished (now 4 s). Next: hardware race 2 with these fixes.
0. **FPS drop reports** (`claude/fps-drop-report` 90075f5 from main, pushed; no-PC Android copy `claude/standalone-drop`
   04191d08, pushed): in a race, under 85 % of 60 fps over a second or one frame over 100 ms saves the last 5 s
   (per-frame split, GPU, settings, newest log lines) to fps-drop-reports/; F1 > About > FPS drops > Share (Android
   share sheet + copy in Download/SonicRiders; PC opens the folder; Switch shows the path). On by default
   (drop_reports). Tested: PC perftest with SR_TEST_GAME_LOAD_MS=14; S23 QA slot: 3 reports, share sheet, earlier
   report found after restart [confirmed]. Not built for Switch. A test zip (no-PC arm64 code 10, same signer as v0.7)
   went to the requesting Ayn Thor player on Discord (user sent it). Next: read their report; merge for the next release.
00. **RVZ import + clear disc errors** (`claude/standalone-rvz` 925c28e, on top of standalone-armv7, pushed): the
   no-PC app converts Dolphin RVZ/WIA on the phone and names wrong files (PAL / Japanese / other game / Wii /
   archive / GCZ / NKit / trimmed / damaged). S23: 32-bit and 64-bit RVZ setups ~16-20 s, race OK [confirmed];
   not tried on a slow phone. Shipped to #45 as the 32-bit test zip v0.9 (code 9, replaced on the v0.10.2 release
   with the user's OK).

1. **Music packs** (`claude/music-loader`, worktree `.local/music-loader`, pushed): own songs per stage
   (`mods/<pack>/music/<stage>/`, MP3/OGG/FLAC/WAV/ADX), shuffle per race, D-pad hold picks song 1-4, Music tab in
   the settings menu, `music.ini` choices. Notes: docs/notes/music.md (on the branch).
   - Tested: PC routes; **user-played on Switch 1: shuffle and all four D-pad picks work** [confirmed]. Format
     conversion tested on PC only. The guard's file limit is 1 MB on this branch (user's choice, for dr_flac.h).
   - **Next: the PC launcher Music page** (one focused piece; design = the mockup
     https://claude.ai/artifact/Xd8GembqJmoXYtM55yVLER), **then docs/MUSIC.md** (player guide with pictures), then
     merge to main and release. Menu-music categories (S20...) and naming the D-pad directions are open.
2. **Switch 2 into main** (`claude/switch2-mainline`, worktree `.local/switch2-mainline`, pushed WIP 8330af0):
   main + Switch 2-only files + three-way merge of render_vk.c / launcher.cpp / sandbox_test.py (Alpha 3 had lost
   main's #32, installer_layout and unpacked-not-installed fixes). Installer: UPDATE NOW for Switch 2
   (`SonicRiders-Switch2-Setup-<version>.zip` in each release), texture-pack button, no "Alpha". All four targets
   build; nothing run on a device yet. Next: PC launcher check, Switch 2 hardware run (log `[vk] ... dynamic`),
   README/booklets/guides, then one release with the user's OK and Sandbox tests (PC, Android, Switch 2).

3. **Online Beta: LAN + internet** (`codex/online-beta` 6bef6d4, pushed, not merged; PC / Switch / Android;
   `codex/online-beta-switch2` be04843 for Switch 2, left out). Internet play **implemented and tested**: invite
   codes (public IPv4, 10 digits / 15 with the port), one UDP socket STUN + lobby + game, host approval, session id,
   ping-based delay, both-codes punching, best-effort UPnP (unproven: nothing answered at home), 10 s STUN keepalive.
   [confirmed] S23 on an iPhone hotspot hosting vs PC (ethernet): equal through 14,400; vs OLED (handheld, CPU 1785 /
   GPU 614.4 / MEM 2133): equal through 26,328; both needed both codes. LAN regression S23 host / OLED join: two
   races equal through 29,741 (user-played). Fixed: player 2 losing control when player 1 finished (per-player
   finish, racer +0xBC) [confirmed]; Super Sonic flight now follows the host online (NET_COMPAT 2) [PC only].
   Known: slow-motion countdown online when a device has texture packs (first-use lookups up to 682 ms on the OLED
   stall the lockstep); posted codes reveal the host's IP (share privately). Notes: docs/notes/online-beta.md.
   Since: no CPU racers online (43110ca, NET_COMPAT 3, PC localhost tested); letter keys type text in menu text
   boxes (ab358f6, built, not tried by typing); launcher Online page points to in-game internet play.
   **First two-home race (2026-11-24, user-played, PC vs PC, beta.3 zip ab358f6)**: connected fine; 2 races, 54,639
   frames, all checksums equal, ping ~55 ms, no network stalls [confirmed by both logs]. Bugs seen: glitchy rings/HUD
   and the other racer vanishing after a short distance (likely: host 2.39 ultrawide vs joiner 1.78, the room camera
   follows the host) [likely]; audio stutter (game-code hitches up to ~300 ms on both PCs) [likely]; Auto spin stuck
   on after a grind until the next auto path ended (no frame numbers in [autospin] lines) [uncertain cause].
   Plan only (needs approval): docs/notes/online-roadmap.md (4P, Super Sonic online rules: no held boost + Ring
   Replenish at half, quick chat, stage voting, rematches).

## Open items (priority order)

0. **v1.0 scope (user, 2026-11-28):** no crashes on any platform + what was promised (four-player online, #37
   volume sliders) + **achievements** (built in on every platform, own list, Unleashed Recompiled style; no unlocks
   with any Cheats option on; split-screen: player 1 only; also forwarded to RecompLauncher's Recomp Achievements
   when it starts the game) + music packs. Graphics polish (#7, #4, #3) and stock-clock 60 fps (#1, #2) after v1.0.
1. **#42 NOT fixed by v0.10.2** (reporter, 2026-11-27, 4 tries; log in .local/issue42-logs/): the legacy render-pass
   path really ran, yet the same driver SIGSEGV (libGLES_mali.so+8FB1A0, addr 0x64) on the render thread right
   "after vkCreateGraphicsPipelines (0)", after the 7 race-start pipelines (90-310 ms each) [confirmed]. Not the
   render-pass path. Next: a test build that logs each pipeline's key/state before creating it, plus Mali switches
   to turn off dual-source blending and push descriptors (and try without the pipeline cache). No reply posted yet.
2. **Four-player online update** (promised in every v0.10.0 text as "coming soon"): `codex/online-four` (compat 8,
   private) has 3-4P rooms; v0.10.0 limits rooms to 2 (LAN_ROOM_LIMIT on `claude/online-balance`). The 3P test showed
   each device drawing every split view (blurry HUD, S23 GPU-bound ~53 fps): one screen per player first.
   Also promised for the next release: **#37** in-game volume sliders. Follow-ups: #39 Android cutscenes after sleep,
   first-use texture-pack stalls online, #38 can be answered/closed (no-PC Android shipped in v0.10.0; user's call).
3. Switch 2 into the main release (above).
4. **Super Sonic flight fix** (off-by-default option): after an air trick he stays on his board. SR_FLYLOG=1
   (runtime/src/super_flight.c). Also: iOS v0.9.0 zip from the Mac session.
5. **Switch 2 online GPU crash** (frame ~700, above): rerun the 11-20 pair (S2 normal app 37c357d9510b + OLED
   f0a106b8) to split build vs console, then bisect c572d99..be04843.
6. **#45 32-bit Android** (was #33, closed 2026-11-27 as off topic; Redmi A3, PowerVR GE8320). New: a **no-PC
   32-bit app** (`claude/standalone-armv7` 91ee6eb, not merged): 32-bit Termux clang/lld, Python 3.11 (last Chaquopy
   with 32-bit ARM), armv7 dtk; includes test 2 (PowerVR full-area EFB + quad clears). Tested on the S23 in 32-bit:
   on-phone build ~6 min, Metal City race ~43-47 fps [confirmed on S23]; **not tried on PowerVR** [uncertain].
   Test zip RidersRebuilt-Android-NoPC-32bit-test.zip on the v0.10.2 release, **replaced 2026-11-27 night by v0.9**
   (code 9: RVZ import + clear disc errors; the reporter's "ISO" was rejected by v0.8's one generic message).
   #45 comment 7228732515 (user's casual tone). Next: their new message or race screenshot; if it works, ship
   32-bit in the next release.
   Zip names from the next release: RidersRebuilt-Android-NoPC-64bit-<v>.zip (+ -32bit-); never rename
   SonicRiders-Android-Setup-<v>.zip (the launcher updater matches it).
7. **#6** rare post-race "Now Loading" hang (docs/notes/loading-hang.md). **#29**: fix released in v0.8.7; ask the
   user whether it can be closed. **#31**: Switch Lite update stuck at 0.1.0, no reply yet.
8. **Online lag, PC vs PC internet (user + brother, 2026-11-27, v0.10.2)**: race 2 of the 20:24 session lagged
   because the joiner's PC (RTX 4060, GL, 3x resolution + 4x MSAA + FSR + bloom) fell to 46-49 fps at ~8,000
   draws/frame (12 ms render-thread wait); lockstep made the host wait 7-15 ms/frame [confirmed by both logs].
   Ping 30-32 ms, 46,782 checksums equal. Advice given: 1x/2x, MSAA off. Open [uncertain]: ~100 "game code" hitches
   (50-90 ms) at the same frames on BOTH PCs (21,000-24,000, 39,000-42,000) and 385/421 ms at frame 30,690; cause
   not logged (needs per-interval worst net wait + what game code waited on). Joiner's [settings] says 1x while
   [gl] EFB ran 3x (pc_scale=3): check the line. Logs: the user's Desktop/SonicRiders-PC/sonicriders.log, brother's
   bug-report-20261127-212250.zip (user's Downloads).
9. **#46** (opened by the user 2026-11-27 from a Discord idea): Mario Kart style catch-up items, an off-by-default
   option; ideas only. Discussions #44 (EzyGC, future support) and #47 ("Free Play" mode, the user's brother) not answered yet.
10. **Switch texture-pack first-appearance freezes**: decode on a worker (texpack.c, gx_texture.c). The user's 4K pack
   caused 113 of 126 stalls on Switch 1 (and audio speed wobble, since everything follows game speed).
11. Super Sonic overhaul (Riders Rebuilt only; plan only). History-only CI failure: ask before changing `--history`.

## Devices (user's own)

- **Switch 1 (OLED)**: v0.10.2 test builds from claude/issue42-mali: /switch/sonicriders/sonicriders.nro (bdaf608a) and
  /switch/sonicriders-online/sonicriders-online.nro (cb6713de, Online icon); the user's music-pack build kept as
  sonicriders.music-v090-before-v0101.nro; old builds/shots in /switch/sonicriders/_delete-me/. Online HOME icon NSP
  in /switch/sonicriders-online/ (install with DBI). sys-clk: profiles for 010053520D9A0000 and 010053520D9B0000 added
  2026-11-26 (handheld 1785/614/2133, docked 1785/1152/2133); before that Riders ran at stock clocks from HOME icons.
- **Second Switch 1**: updated to v0.10.2 with the release installer (both HOME icons installed, user-confirmed);
  leftovers in /switch/sonicriders/_delete-me/. Runs stock clocks (no sys-clk profile; user's call).
- **Online M3 test builds (2026-11-28, 301d00a)**: OLED /switch/sonicriders-online/sonicriders-online.nro
  4126818026b38d3b (rollback sonicriders-online.before-m3.nro beside it); S23 main app net.srnative.sonicriders APK
  d812ea8a3f863875 (rollback .local/online-relay/build/old/phone-backup/before-m3.apk, afe27c41).
- **S23**: no-PC app net.srnative.sonicriders.standalone v0.7 (code 7, v0.10.2 engine), updated over v0.6 with data
  kept; on-phone Build update started 2026-11-26 (result not checked). Main app: v0.9.0-25 dev APK (backup
  .local/issue42-mali/build/old/phone-backup/before-issue42-mali.apk); a debuggable validation APK was installed
  over it for #42 tests and is still there (GPU debug-layer settings removed after the tests). QA slot
  (net.srnative.sonicriders.standalone.qa): FPS-drop test build code 15 (arm64), data kept; rollback APK (code 11
  d0221ad5) + saves in .local/standalone-armv7/build/old/phone-backup/qa-before-rvz/.
- **Switch 2**: Alpha 3 + music loader + Music tab (NRO cf00d5dc..., local branch claude/s2-music, never pushed);
  Alpha 3 kept as sonicriders-switch2.nro.before-music on the console and in .local/s2-music/build/mtp/. Same mods.
  Its FTP server (OunceFTP, 10.0.0.114:1337) needs cwd + short names (full paths with spaces fail) and once crashed
  on a folder create by full path; cwd + MKD name worked.

## Next hardware test

- **Online Milestone 3 race 2** (builds already on the OLED online app and the S23 main app, `claude/online-relay`
  301d00a): OLED hosts on Home network, S23 joins, PC bot (`sh build/hw-m3/start-pc.sh` in .local/online-relay)
  joins by itself; check a clean picture at speed, no floating tags, ~4 s pause when the PC bot is killed mid-race,
  voting again after the results screen (803E0FFE is a heap address). Logs: OLED /switch/sonicriders/sonicriders.log,
  S23 /sdcard/Android/data/net.srnative.sonicriders/files/sonicriders.log.

- OLED Online race again now that sys-clk covers the Riders title IDs: state mode + clocks from the log's
  [hardware] line; the bad race (stock 1020/307/1331, host) fell to ~28 fps at 8,000+ draws/frame late in the
  stage, checksums all equal.
- #42 reporter (Mali-G57): the next test build (pipeline logging + Mali feature switches), once built.
- Ayn Thor player: an FPS drop report from the test zip (Discord, via the user).
- Online PC vs PC (user + brother): same screen shape; rings/HUD and the other racer; Auto spin on a grind.
- Switch 2: music build + 512 texture pack (music speed wobble), state the mode and clocks.
