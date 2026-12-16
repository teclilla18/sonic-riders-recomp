# State (2026-12-15, v0.14.4 released)

The PC room test has an opt-in loopback coordinator for host isolation experiments.
It preserves guest throttle through a 96-tick P1 outage in a three-seat test.
The normal network still depends on the host. Verify pacing on separate machines
and measure input duration under load. The fourth-finish timer fix is in version 35.

Native Online WIP (2026-12-16). Mode Select now runs the lobby in process.
PC public room through race start passed once on loopback. Another pair diverged
at frames 857-858 in Player Entry despite matching P2 presses. Direct 2-6 passed, 7-8 pending after a requested
pause. Check offline card integrity and startup before hardware. The press
animation overlaps text and dynamic names still need matching lettering.
See [Online roadmap](docs/notes/online-roadmap.md).

Eight-player online standard races use online version 35. PC finish order and Retry
passed for 30,000 frames. The last racer’s clock advanced after the fourth finish.
Standings appeared early on that seat. The results menu still overlaps the table. Auto Spin now covers all eight online seats.
Android and OLED matched the PC host for 7,260 frames together.
The course was visible during the opening sweep. Windows uses installed skies by default.
Check results artwork, personal HUD effects and sustained network problems. See [eight-player status](docs/notes/eight-players.md).

Optional Sonic locomotion and footwear selection (GameCube X beside the confirmed preview) on the feature branch only. PC integration tested on Metal City. Two local players verified in the PC lighting build. Check rails and device playback before distribution. See [Running Shoes](docs/notes/running-shoes.md).

Shoes branch (2026-12-14). Offline movement loads tuning independently of Sonic's animation. Shadow stays steady at rest and builds stride speed gradually during acceleration. Both pairs skip wheel and push-off audio offline. Optional local Air Shoe effects and stride audio cover Shadow’s Shoes and compatible Super Shadow models. The optional Running Shoe bank adds shared boost audio for both Shoes and Super forms. See docs/notes/sonics-shoes-roadmap.md for conversion and test notes.

## Latest release: v0.14.4 · Look Around (fix) (2026-12-12)

[Release page](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.14.4), tag v0.14.4 = 7175793, seven zips (No-PC apps code 27 from `claude/nopc-release-0142` e75e9a2). Online version 28.
- Fixes: the Shoes card at online character select is drawn render-only (game memory untouched), so Steam Deck/Linux and Windows no longer desync when the Shoes are picked; faster updates (recompiler writes funcs.h/table.c only when changed; funcs.h order-only for runtime files).
- v0.14.3 (card pose written into game memory) desynced across devices; its GitHub release was deleted at the user's request (tag kept).
- Tested: PC vs Linux (Steam Deck-style install in WSL, no system compiler): v0.14.3 reproduced the desync (page 80B1E000); v0.14.4 Sonic's and Shadow's Shoes all checks equal into the race (~4,000 frames). PC two copies with the user's files equal. User PC install updated (44 s rebuild). S23 both apps installed (readback equal; No-PC on-phone build not run yet, phone locked). NOT tested: OLED (asleep), a real Steam Deck, Sandbox, a race between real players.
- Known: a player who deletes shadow-air-shoes.glb can still desync with Shadow's Shoes (draw-state difference); every zip has the file.

## PC picture options branch (claude/visual-pack-taa-wip, unmerged)

- Start with Balanced under F1 > Picture. See [PC picture options](docs/notes/remaster-look.md)
  for all six presets, automatic quality, the benchmark, photo mode, track exposure, comparison,
  optional skies, ray effects, temporal upscaling and Windows display settings.
- Offline AI testing at 3440×1440 on RTX 3060 covered all 16 course IDs. Remaster preserves more
  shadow detail on Green Cave, White Cave, Egg Factory and Sand Ruins. Each matched all 8,130
  simulation checks at Balanced and custom settings. Check other GPUs and split screen.
- Live preset advice waits for a full sample at 3x or above before suggesting High. Tested on PC.
- The updated Windows graphics module corrects DLSS jitter and can keep two instances when
  memory permits. Median adaptive restore fell from 62.88 to 29.46 ms. Rebuild it separately.
  Fixed DLSS output on Metal City averaged 59.84 FPS at 3× and 44.57 at 4×. Investigate GPU cost.
- Windows indexed all 1,044 test pack entries with extended paths. One 8K upload took 25 ms.
  Photo mode passed a 300-render hold. A 165 Hz SDR display was measured. Earlier fence waits
  reduced throughput. Physical HDR, VRR, input latency, fullscreen pacing and online tests remain open.
- See [History](docs/HISTORY.md) for measurements. No release or user acceptance of these changes yet.

## Previous: v0.14.2 · Look Around (2026-12-11)

[Release page](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.14.2), tag v0.14.2 = 6827211, seven zips (No-PC apps code 25 from `claude/nopc-release-0142`, not main). Online version 26 (NET_COMPAT 26).
- In it: right-stick camera online and in split screen, per-player online inputs (about half the delay), slow device skips pictures, 100-ring capsules room rule, voting only in Free Race, Chaos Emerald unlock without the Shop, ring rules (#55), Import save, Shoes full model in multiplayer, Shoes Auto Accelerate default on, Mali/Android drawing work (#56 #57 #66), controller-you-press-first is player 1 (#86), #58 #59 #60 #85, Auto spin (#54, Sand Ruins arrow shot), 3-4 views + CPU racers track fix, Running Shoes camera width setting (120% default, not in the notes by user choice), handmade logo on the tip screen and menu, long menu labels cut with "..." and sliding.
- Tested: PC scripted (online 2-4 players, long-distance delay, Auto spin on 4 tracks, Shoes camera, Chaos Emerald byte); cold Sandbox PC + Android PASS (on c481883; it first caught a missing logo file in the setup build folder, fixed); OLED (handheld, CPU 1785 / GPU 614 / MEM 2133) vs S23 online race on b3ebb12 (15,000 equal). Final build installed on the user's PC (installer update), OLED (both NROs) and S23 (both apps, No-PC on-phone build + boot OK). Not tested: an online race on the final build, any Mali phone, Switch 2 hardware.
- Next: #92 title screen logo (plan `.local/plans/2026-12-11-title-screen-logo.md`, on by default); eight players on `claude/eight-players-b227cf` (merge main first).

## Shadow's Shoes development branch

Windows builds and scripted Metal City tests exercise Shadow's native gear, separate card, boardless preview, race start, skating and boost. The optional local animation bake uses the permitted SA2-inspired stride and the supplied modern actions. The local Air Shoes GLB supplies both shoe bodies, sock cuffs and gold ankle rings to the icon and footwear renderer. A confirmed card uses the same normal-skating clip on the independent Player Entry clock and renders the complete shoes after the native body using the stock Shadow skate camera. The supplied footwear uses its original side weights, the final native ankle palette, and the same ultrawide card projection as the character. Fullscreen freeze reproduction and broader device and multiplayer validation are pending.

## Latest release

**[v0.14.1 · Shadow the Hedgehog, music fix](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.14.1)** (December 10): v0.14.0 plus one fix. A custom song went silent after it had played once (races longer than the song, about 3 laps); converted songs now loop. Online version stays 22.
- Tested: PC, a 12-second song looped for a whole Metal City race (read log, not by ear). All seven builds compile. Not tested: any console or phone, the launcher's converter by hand, Sandbox.

**[v0.14.0 · Shadow the Hedgehog](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.14.0)** (December 10): everything works online now. Sonic's Shoes, the new Shadow's Shoes and Super Shadow race online and offline (online version 22), CPU racers fill online rooms, the Riders Rebuilt menu is a new left panel with a Sound page, and Custom Music plays your own songs per stage (launcher page, in-game Music page, Add songs on Android). Details: [CHANGELOG.md](CHANGELOG.md).
- Tested: PC, scripted, on the release code: two-copy online race with both Shoes and CPU racers (6,600 checksums equal); 3 and 4 players on LAN and 4 players over the relay (5,400 matching records each); forced desync reported with its memory page; Custom Music (launcher page, a song in a race, music off online with checksums equal). All seven builds compile (Windows, Linux, Switch, Switch 2, Android PC-assisted 64-bit and 32-bit, Android No-PC 64-bit and 32-bit signed). OLED: the release build boots at 60 fps.
- Accepted (user, on PC test builds during development): the new menu, Shadow's Shoes, Super Shadow's flight quills, Sonic's Shoes changes, the launcher's Custom Music page.
- Not tested: Switch 2 hardware (user decision: ships untested), a race on any console or phone with the release build, the No-PC apps on a phone, a Steam Deck, internet rooms with real players on this version.
- Known: Shadow's animations still need polish (ships as it is); #51 Super Shadow's fur on Switch; #45 PowerVR phones.


**[v0.13.7 · Direct links and Leaderboards](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.13.7)** (December 10) connects online players directly when their routers allow it (server path as fallback, 2-4 players), adds the in-game Time Attack leaderboard upload (F1 > Leaderboards, Windows and Linux only), the handmade logo and Discord links, and puts the Shoes/aura/card files back in the setup zips (v0.13.6 setup zips had missed them).
- Tested: Windows two-copy relay races (direct 3,000 frames equal; blocked direct path 3,000 equal; link cut at 45 s: 0.77 s pause, 5,400 equal); full Time Attack upload against a local copy of the leaderboard server. Not tested: live leaderboard upload, a real two-home direct link, consoles, phones, Sandbox. Live relay runs v0.13.7. Version v0.13.7 is approved on the leaderboard server (maintainer, December 10).
- Leaderboard server and page: Worker `server/race-room/boards.js` deployed (times cut off to hundredths like the game's clock), `leaderboards.html` live, Discord personal-best webhook set. Tested: `node test_boards.mjs`, a full flow on local workerd, live routes. Not seen yet: a real player upload or a real Discord post. Each later release that uploads needs its version approved (`POST /lb/admin/build`, Game Dev key). Notes: [docs/notes/leaderboards.md](docs/notes/leaderboards.md).

**[v0.13.6 · Online delay fix](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.13.6)** (December 10): the automatic online input delay covers the full round trip, so far-apart players no longer drop to ~45 fps. PC relay with 197 ms added delay: 60 fps, checksums equal.

**[v0.13.5 · Shoes and Shadow Everywhere](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.13.5)** (December 7) brings Sonic's Shoes, drifting, Super Shadow and the supplied boost auras to Switch, Switch 2 and Android (they were PC-only in practice), restores the Shoes in the no-PC Android app (v0.13.0 no-PC zips were pulled), and gives that app the game icon. Online Mode gets these features in the next update.
- Tested: OLED handheld (CPU 1785 / GPU 614.4 / RAM 2133): Shoes GLB card, drift, blue and gold auras, Super Shadow card. S23 no-PC ARM64 and PC-assisted: same checks, both auras in the logs. No-PC ARMv7: package checks. Cold Sandbox PC and PC-assisted Android, both paths. Not tested: Switch 2 hardware (no homebrew access), 32-bit gameplay.
- Known: texture packs can override Super Shadow's gold fur (seen on OLED with two packs).

**[v0.13.0 · Shoes and Shadow](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.13.0)** (December 7) adds Sonic's Shoes (Sonic runs on foot, Unleashed-style drifting, offline) and Super Shadow on the Chaos Emerald (offline), 50 starting rings for offline Chaos Emerald riders, and the screen-mode fix for gear cards. Super Shadow's skates and the Shoes gear-select run are made from the player's own disc at run time; no disc-derived files ship. Online compatibility stays 20.
- Tested: seven builds (Windows, Linux, Switch, Switch 2, Android PC-assisted, Android No-PC 64/32-bit); Windows fresh-run skate and Shoes captures equal to the reference; Linux WSL Shoes smoke; Switch Eden boot; cold Sandbox PC and PC-assisted Android, both paths. Not tested: physical Switch, Switch 2 and Android gameplay.
- Accepted (user): right-stick camera (needs SR_CAMERA=on, no menu option yet), Shoes boost aura, drift trigger fix. Pending user verdicts: Super Shadow card, drift look. Not in this release: Lv. 2 Shoes spin roll (uncommitted in .local/super-shadow), idle skate sound fix.

**[v0.12.1 · Online Quickfix](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.12.1)** includes the HD texture and countdown changes, Game Chat updates, balanced speed caps of 190/200/210 km/h, and the generated online save defaulting Announce off. Crossplay uses compatibility 20.

**[v0.12.0 · Race Together](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.12.0)** shipped December 2. The Linux / Steam Deck setup ZIP was refreshed December 2 at 12:26 p.m. EST with the compiler fallback fix for #49. Windows, Switch, experimental Switch 2 and PC-assisted Android also have setup ZIPs. iOS / iPadOS uses v0.9.0 for offline play.

- Released: two to four racers per room, Quick race, open rooms, server-issued private room codes, track voting and one full-screen view per device. The [public Race Room chat](https://teclilla18.github.io/sonic-riders-recomp/race-room.html#race-public-title) helps players find each other.
- Tested: four Windows peers matched for 5,400 frames on the relay. Two Linux guests in WSL and two Windows peers also matched for 5,400 frames. A PC and S23 raced over the public server. A four-player LAN session included PC, OLED, S23 and Switch 2. A physical Steam Deck and repeated Switch 2 finishes remain unverified.
- Also released: #42 Mali safe mode, #35 split-screen character model fix, speed view, FPS drop reports and RecompLauncher Easy Setup. See [CHANGELOG.md](CHANGELOG.md) and [test details](https://github.com/teclilla18/sonic-riders-recomp/releases/tag/v0.11.0).
- Known issues: misplaced HUD elements in 3–4 player rooms, experimental Switch 2 online, stage freezes on some PowerVR Android phones (#45). The #42 reporter played Free Race and Story on the Mali test build. The smallest necessary subset of safe-mode settings is still unknown.
- Keep existing GitHub releases so their download counts are preserved.

The signed v0.12.1 64-bit Android No-PC installer and separate 32-bit PowerVR test are on the v0.12.1 release. Older downloads are still available.

## Next tests and open work

- Chaos Emerald starts offline with 50 rings. Windows Metal City verified Super Shadow in Balanced and Limit Break, and the synthetic gameplay test verified both riders plus the regular gear and legacy rules controls.

- A flying Super Shadow boost knocked down two CPU racers on the Windows Metal City replay while keeping the boost active. With flight off, the control retained the native stopping attack.

- The Super Shadow skate renderer uses the active animation bank to map the board clock to the full skate stride. Windows zero-ring tests reached 119–129 km/h and matched the control’s complete racer state at four sampled frames. The Limit Break stat test confirms both Chaos Emerald riders use the same base, Lv. 4, and Lv. 5 targets.

- Super Shadow's skate renderer adds a six-step blend for abrupt clip changes that have no native blend. The Windows Metal City ramp used the same trick request sequence as Shadow on his normal skates. Wider trick and course coverage remains open.

- Windows Metal City captures show the softer supplied boost auras on Sonic's Shoes, Super Sonic, and Super Shadow. The local GLBs are loaded by the same entry points.

- The Windows offline Shoes test uses the native skate pose on grind rails and automatic trails. The optional local GLB aura rendered during the Metal City launch boost. Check the rail and trail transitions in a hands-on race.

- The offline Shoes camera now uses right-stick look during the countdown and race. The stage intro keeps the director's camera. The Y preset cycle and numbered presets were removed.

- Sonic's Shoes Player Entry can play a private 60 Hz animation and separate orthographic presentation profile. Windows verified a complete loop at 4:3 and four confirmed cards in ultrawide Fit to Screen. The shared countdown remains the separately authored crouch and reached full weight at step 18, with native gameplay resuming after GO. The offline Shoes test launcher is the target. See [animation notes](docs/notes/speed-shoes.md#private-shoes-player-entry-loop).

- Super Shadow's race flight samples the disc's Super Sonic clip through the native evaluator. Windows controls compared the two characters and replayed their sampled game state against the previous build. Included in the offline Shoes test candidate. Other platforms and live online remain unverified.

- Super Shadow's colour update is implemented on the Windows feature branch. Player Entry and Metal City captures show charcoal shoe uppers, cream-gold fur, crimson eyes, green lenses, charcoal wrist panels and an apricot-cream muzzle. The generated model also has a revised hover, speed-driven flight and a gold boost aura. Next, check flight in a hands-on race and trace the native skate motion setup for the pre-countdown intro.

- Android No-PC v0.12.1 ARM64 is signed and tested on the S23. The fresh and in-place builds passed, the disc, saves, settings and mod hashes stayed identical across the update, and a complete Windows/S23 race matched 26,820 input and checksum records. The public ZIP checksum matches the signed release bundle.
- Android No-PC v0.12.1 ARMv7 PowerVR test is signed and booted in the isolated 32-bit S23 slot. Keep it separate from the stable downloads. Issue #45 stays open until the reporter completes a race on the affected Redmi A3. The test link is posted in #45.

- Four-player Metal City on the pre-quickfix candidate 4886517 completed on PC, OLED, Switch 2 and S23 with matching checksums. Release candidate v0.12.1 adds the PC double-tap Back fix and defaults Announce off in the generated online save. Switch 2 logged a roughly four-second late-race disc stall.

- Race Room message controls are ready on local Worker and website branches. Game Dev can edit or delete posts from the browser that sent them. Chat shows each post's original time in the reader's local time zone.

- The user accepted the four-device test of party return on the preceding QA build. v0.12.0 adds QWERTY, Caps and Quick chat. The release roster thresholds are Lv. 4 at 140 and Lv. 5 at 200. Website news, guides and the chart ship with the release.

- Public-room join requests use a 90-second cooldown per player. A second player can request the same room immediately. The relay suite covers both cases. Live spectators and admission at stage or character select still need a synchronized join path.
- The host can return a whole party to the same relay room, with 90 seconds to reclaim reserved seats. Both Windows clients relaunched and reclaimed their seats in a local relay smoke test. Relay tests confirm a new player can enter the reopened room. Switch builds compile. Switch forwarder auto-restart, Homebrew Menu and Switch 2 manual reopen, Android and Linux still need platform smoke tests.
- Room chat is implemented on the hotfix branch for online relay rooms. Two local Windows clients used a custom shortcut to chat before race start and during a separate race. Both racers matched all 5,400 input and checksum records.
- Balanced Super Sonic costs 40 rings per boost, gains 20% more from landings, and levels up at 120 and 180 rings. Online compatibility is 20. Older public and prerelease recordings keep their original thresholds.
- Follow-up deferred by the user. Solo return to the lobby on Windows reproduced the lobby handoff warning consistently. The coordinated return worked in the hardware test. The changelog calls out the solo case. Preserve the PC QA logs before retrying.

- Run a complete Switch 2 race over the relay, then three lobby-to-finish cycles. Check guest air, LEVEL UP and fourth-seat HUD on the release build. Record the devices, mode and clocks. See [Switch 2 notes](docs/notes/switch2.md).
- Test a real Steam Deck against another device. Check RecompLauncher’s disc preparation from within the launcher.
- #45 needs the Redmi A3 race result on the PowerVR test. #42 needs one-setting-at-a-time tests on Mali hardware.
- v1.0 scope also includes #37 volume sliders, achievements and music packs. The eight-player proposal and compatibility work are described in the [architecture roadmap](docs/notes/architecture-roadmap.md).

## Feature branches and other open items

**Sonic's Shoes** (`claude/sonics-shoes`, `.local/sonics-shoes`) completed Checkpoint 1 on Windows. The Shoes
are a skating-type gear with a native card and running ready preview. Metal City tests covered the countdown,
a released boost tap at GO, the first lap crossing, depleted air and a byte-identical Blue Star control.
Auto Accelerate brakes with either trigger. Checkpoint 2 now blends into native skate tricks and landings on
the tested Metal City ramp. The Windows finish-line crash is fixed. Player feedback, grinding, damage and
recovery remain open.
See [the Shoes roadmap](docs/notes/sonics-shoes-roadmap.md).

1. **Music packs** (`claude/music-loader`, worktree `.local/music-loader`, pushed): own songs per stage
   (`mods/<pack>/music/<stage>/`, MP3/OGG/FLAC/WAV/ADX), shuffle per race, D-pad hold picks song 1-4, Music tab in
   the settings menu, `music.ini` choices. Notes: docs/notes/music.md (on the branch).
   - Tested: PC routes; **user-played on Switch 1: shuffle and all four D-pad picks work** [confirmed]. Format
     conversion tested on PC only. The guard's file limit is 1 MB on this branch (user's choice, for dr_flac.h).
   - **Next: the PC launcher Music page** (one focused piece; design = the mockup
     https://claude.ai/artifact/Xd8GembqJmoXYtM55yVLER), **then docs/MUSIC.md** (player guide with pictures), then
     merge to main and release. Menu-music categories (S20...) and naming the D-pad directions are open.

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
12. **Sonic's Running Shoes + rr-anim** (`claude/modest-chaplygin-b6d01f`, docs/notes/speed-shoes.md steps 5–8).
   PC prototype: arms-back run, sprint blend at 110–165 km/h, boost run, and air tricks. The CPU skins Sonic
   twice and the renderer uses the alternate vertices during his draw. Both sides count the same GPU command
   bytes. The leg solve ends at the ankle so the shoe keeps its shape. Tested in Metal City at 155 and 200 km/h,
   including entering boost and taking a ramp. On/off RAMHASH matched all 8800 steps. User playtest pending.
   Reference-pose revision tested: deeper lean, longer reach and higher heel recovery. Horizontal camera look reversed. Stride timing revised and compared in matched sprint and boost loops. Offline launcher: build/Play-Running-Sonic-Flow.bat.
