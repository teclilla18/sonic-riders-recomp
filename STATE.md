# State (2026-12-16, eight-player integration under test)

Latest public release is v0.14.4. The candidate uses online version 38.
Mode Select → Online is the in-game entry point. The relay budget now includes
the save packet header, and all eight seats completed a real public relay
handshake on Switch OLED, Android and Windows.

Release remains blocked by the intermittent Player Entry desync. The hardware
room entered Player Entry at frame 2,990 and desynced at 3,116. Loopback
instrumentation found 86 changed bytes in a single racer record. The checksum
remains unchanged while the writer and its timing are investigated.

Windows loopback tests cut the relay at Mode Select and Player Entry. Both peers
returned to Mode Select with Online selected and the local save restored. A
separate countdown loss test failed to return both peers. Race recovery and
reported audio problems remain open.
## macOS game (2026-12-17, merged to main, not released)

The Mac setup (`tools/setup_mac.py --for mac|ios|both`) builds the PC game for Apple silicon Macs (OpenGL, renderer on
the main thread) and makes `Riders Rebuilt.app`; frame rates Auto / 30 / 60 like phones. Tested on an M1 Pro (race 60
fps, GPU 2.3 W, update re-run 4 s); user played it with their save and the Shoes. Not tested: a release zip, sound,
pads. GL state cache + merged draws on by default on macOS only (`SR_GL_FAST=1` elsewhere, untested on Windows).
Notes: docs/notes/ios.md "macOS game".

## Latest release: v0.14.4 · Look Around (fix) (2026-12-12)

The candidate includes the Metal City lighting, Super Shadow appearance,
Running Shoes, and audio changes. Offline player limits are unchanged.

Windows direct rooms passed with 2 through 8 seats. Four two-player in-game
relay runs passed after the frame-end disc and audio alignment fix in 321d4d7b.
Eight-seat direct rooms with seven Windows guests and a Linux (WSL), Switch OLED,
Android arm64 or No-PC Android arm64 host each matched for 5,400 records.
Windows and Linux completed the offline performance test.
Switch 2 built, hardware verification pending. Check results artwork, personal
HUD effects, real-player pacing and the room flow on separate networks before release.
See docs/notes/eight-players.md for test scope and remaining limitations.

The PC loopback coordinator remains opt-in. The normal network still depends
on the host. Retest the results menu overlap and final standings with eight racers.
Track separate work on shoe movement and effects in docs/notes/running-shoes.md
and docs/notes/sonics-shoes-roadmap.md.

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
