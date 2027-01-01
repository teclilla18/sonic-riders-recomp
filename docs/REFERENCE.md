# Reference (index)

Durable facts about the port live in topic notes; this page only points to them. Dated stories of how things were
found: [HISTORY.md](HISTORY.md) (older entries in [archive/](archive/)); current status: [../STATE.md](../STATE.md);
where code lives: [MAP.md](MAP.md). Open only the note you need, and grep inside it (`grep -n '^## '`).

| Note | Kind | What is in it |
|---|---|---|
| [Illustrated console booklets](index.md) / [verification](guide-verification.md) | Guide | Separate Switch Stable and Switch 2 Alpha picture booklets, Markdown alternatives, current installer screenshots, safe updates and source/test evidence |
| [notes/website.md](notes/website.md) | Reference | Riders Rebuilt website on GitHub Pages (gh-pages branch): build, live data, booklet sync, socials, rollback |
| [notes/console-booklets.md](notes/console-booklets.md) | Reference | Booklet content/generator, offline fonts, screenshot provenance, GitHub Pages and maintenance checks |
| [ASSET-EXPLORER.md](ASSET-EXPLORER.md) | Guide | Asset Explorer for players: taking everything out of your own disc |
| [notes/disc-formats.md](notes/disc-formats.md) | Reference | Every file format on the disc: archives, models, motions, textures, texts, object lists, rails, collision, sound banks, movies; what is not worked out |
| [notes/build-and-test.md](notes/build-and-test.md) | Reference | **Quick commands** (configure/build/run for every target, phone runs, RAM tools), Switch / PC builds, setup, releases, GitHub, Eden / Dolphin / test routes |
| [SWITCH2-ALPHA.md](SWITCH2-ALPHA.md) | Guide | Separate native Switch 2 alpha download, compatibility, installation, manual updates and known issues |
| [notes/music.md](notes/music.md) | Reference | Custom music: folders, music.ini, which disc files are the stage and menu songs, picks and chances, conversion, the launcher / in-game / Android pages, the no-PC design, test switches |
| [notes/android.md](notes/android.md) | Reference | Android build, install, test, touch controls, app icon, triggers, phone facts |
| [notes/android-standalone-installer.md](notes/android-standalone-installer.md) | Plan | Phone-only install feasibility, on-device native module build, S23 Ultra probe and acceptance criteria |
| [notes/vulkan-legacy.md](notes/vulkan-legacy.md) | Reference | #32 Vulkan 1.1 fallback/shutdown, tests, exact public Android source/hash and reproduction |
| [notes/achievements-list.md](notes/achievements-list.md) | Reference | Our own achievements: the list, the rules, one list per save, where the game keeps things, tests |
| [archive/retroachievements.md](archive/retroachievements.md) | Archive | RetroAchievements on PC, removed 2026-12-24 (never released): how it read memory, the European disc compared with the USA one |
| [notes/recomplauncher.md](notes/recomplauncher.md) | Reference | RecompLauncher's setup file: --prepare / --play, prepared.txt, where things are written, how to check it |
| [notes/loading-hang.md](notes/loading-hang.md) | Investigation | #6 historical CRI/DI evidence, Green Cave/Tails Mali report and remaining diagnostic work |
| [notes/debug-variables.md](notes/debug-variables.md) | Reference | every `SR_*` debug variable, `RECOMP_*` switches |
| [notes/game-addresses.md](notes/game-addresses.md) | Reference | game addresses (modes, players, gear, SDK map pointers) |
| [notes/leaderboards.md](notes/leaderboards.md) | Reference | Time Attack leaderboards: server routes, run record, run statuses, linking a game, Game Dev tools, Discord posts, what is not done |
| [notes/gear-stats.md](notes/gear-stats.md) | Reference | vanilla top speed / boost per gear and level (GameFAQs guide numbers) |
| [notes/riders-plus-local-hud.md](notes/riders-plus-local-hud.md) | Reference | Super Sonic's fuel ceiling, live-stat ownership, split HUD placement, separate #29 digit path and local validation |
| [notes/switch2-mtp.md](notes/switch2-mtp.md) | Local workflow | OunceMTP/WPD detection, verified backups, temporary probes, explicit deployment, SHA-256 readback and FTP fallback |
| [notes/roster.md](notes/roster.md) | Research | expanded character roster: character tables and ids, how TE did it, injection tests, load tracer, proposed design |
| [notes/custom-characters.md](notes/custom-characters.md) | Research | additional characters and gears (Silver + Psychic Wave): package audit, 65 vs 71 node skeleton, motion tables, routes, packaging |
| [notes/architecture.md](notes/architecture.md) | Reference | project goal, GLSL (uam) rules, device/HLE boundary, shader cache plan, architecture decisions, SDK map, naming |
| [ONLINE.md](ONLINE.md), [PERF.md](PERF.md), [MODDING.md](MODDING.md), [ANDROID_PLAN.md](ANDROID_PLAN.md) | Reference | online play, perf test, mods, Android plan |
| [notes/online-research.md](notes/online-research.md) | Draft | online play and cross-play research (2026-11-14): how Dolphin, Slippi, Anchor, CoopNet, Ryujinx connect players; recommended lobby codes + hole punching + relay server; steps |
| [notes/leaderboards.md](notes/leaderboards.md) | Reference | Time Attack leaderboards: server routes, run record, run statuses, linking a game, Game Dev tools, Discord posts, what is not done |
| [notes/online-beta.md](notes/online-beta.md) | Reference | LAN lobby, pre-game launch/restart, compatibility version, deterministic disc read-ahead and Beta 1 test limits |
| [notes/ultrawide-fov.md](notes/ultrawide-fov.md) | Plan | ultrawide without stretching (fit-window mode, wider EFB, 2D at 4:3 proportions) and a FOV setting; FOV input of `fn_800645DC` |
| [notes/remaster-look.md](notes/remaster-look.md) | Working | PC picture options, Metal City and Night Chase skies, Windows HDR and Reflex, TAA and temporal scaling, Windows Vulkan module setup, DLSS, FSR 3.1, ray shadows and contact shading, capture comparisons and limits |
| [notes/picture-presets.md](notes/picture-presets.md) | Current | PC picture presets: what each does, measured GPU ms and drawn FPS, how to repeat the proof; F9 tester logs |
| [notes/picture-options-port.md](notes/picture-options-port.md) | Draft | PC picture options on Linux / Android / Switch: what exists, agreed order, Android (Vulkan) pass design |
| [notes/architecture-roadmap.md](notes/architecture-roadmap.md) | Plan | the roadmap for the five long-term objectives: tracks A-G (4P release, universal compatibility, eight humans, online compatibility, content, validation, render-only animation + Animation Studio), dependencies, acceptance |
| [notes/chaos-control.md](notes/chaos-control.md) | Facts | Running Gear Shadow's Chaos Control; the game's course line and stage collision formats |
| [notes/items.md](notes/items.md) | Facts | Items out of the random capsules: slot, shields, how to add one; Party Race, where the items and Special Abilities are on |
| [notes/ability-balance.md](notes/ability-balance.md) | Research | The Special Abilities and the Cyclone measured against "no ability" (scripted races), what was changed |
| [notes/running-shoes.md](notes/running-shoes.md) | Facts | Running Shoes for every character: the table (running_shoes.c), the running-shoes/<Character>/ folder, the one on/off switch, adding a character |
| [notes/zg-tracks.md](notes/zg-tracks.md) | Facts | Zero Gravity courses as stage mods: formats, traps, rides, what is missing |
| [notes/super-sonic-flight.md](notes/super-sonic-flight.md) | Facts | Super Sonic flight clips (DHedge): the file, the code, the converter |
| [notes/eight-players.md](notes/eight-players.md) | Research + plan | Track C: limits for 8 human racers in three layers (game, runtime, online code), E1 (racers 5-8 driven by controller structs 4-7) and E3 (camera vs simulation) results, phased plan with tests |
| [notes/speed-shoes.md](notes/speed-shoes.md) | Plan + facts | Sonic's Running Shoes (Sonic runs on foot, original Modern-style run): rr-anim render-only override, Ninja Next skeleton facts, hooks, test variables, phases |
| [notes/release-readiness.md](notes/release-readiness.md) | Release | the one consolidated checklist: community content credits and permission status (the maintainer handles permissions), packaging of added characters, checks before they ship |
| [notes/ecosystem-research.md](notes/ecosystem-research.md) | Research | other Sonic Riders projects (SR-Source, Turbulence, Free Riders, Tweakbox, SonicRiders.Index...) vs ours; ranked improvements R1-R12 |
| [notes/opensmash-online-study.md](notes/opensmash-online-study.md) | Research + plan | OpenSmash online study (relay lobby, room list, ping, delay rule) vs our v0.10.2 and the next online release; efficiency numbers and the changes planned |
| [notes/reference-projects.md](notes/reference-projects.md) | Reference | other recompilation projects we borrow ideas from: what each is, what was taken, license cautions |
| [notes/one-tap-grind.md](notes/one-tap-grind.md) | Facts | how Riders and Zero Gravity put a racer on a rail (the button test, reach, states), the "One-tap grind" option, online and recording bytes |
| [notes/cpu-racers.md](notes/cpu-racers.md) | Facts | how the game's computer racers drive (path graph in the track, boost rules, free air, speed help by the gap, 13 rows of skill), the option "Computer racers" Original / Hard / Expert / Unfair, measured before / after, online |
| [notes/turbulence.md](notes/turbulence.md) | Facts | how the game enters turbulence (surface type 24, three entry sites, state 16, Heavy Bike), the "Turbulence with Y" option, its test recipe |
| [notes/launcher.md](notes/launcher.md) | Reference | Windows launcher: build, pages, settings, install flow, SR_LAUNCHER_SHOT |
| [notes/plans-2026-11.md](notes/plans-2026-11.md) | Plan | look-back camera, nitrous-style boost toggle, windowed launcher, building on Linux/Deck/Android, custom icons per device |
| [notes/boost-effect.md](notes/boost-effect.md) | Plan | NFS-style boost camera (FOV kick, pull-back, edge radial blur) at boost levels 2/3; research on speed cues; steps |
| [notes/ps4-ps5-research.md](notes/ps4-ps5-research.md) | Investigation | PS4/PS5 homebrew scene (2026-11-03): jailbreak firmware, PS5 RADV Vulkan driver, recomp ports, suggested order |
| [notes/ios.md](notes/ios.md) | Current | iOS port (first boot 2026-11-07; build/test commands at the end): SDL2 host layer + Vulkan renderer on MoltenVK, `<threads.h>` shim, free-account signing (7 days), Documents folder for disc/saves/log, touch + pads, steps |
| [notes/vita-research.md](notes/vita-research.md) | Investigation | PS Vita scene (2026-11-03): HENlo/Enso, VitaSDK, vitaGL/GXM, Vita recomp ports, CPU estimate, remote control (vitacompanion), probe build |
| [archive/recon-2026-10.md](archive/recon-2026-10.md) | Historical | first recon, the superseded matching-decomp plan, original debugging and Eden notes, recon-era open questions |
| [archive/history-2026-10-16_to_25.md](archive/history-2026-10-16_to_25.md) | Historical | HISTORY entries 2026-10-16 to 2026-10-25 |
| [archive/history-2026-10-26_to_12-01.md](archive/history-2026-10-26_to_12-01.md) | Historical | HISTORY entries 2026-10-26 to 2026-12-01 |

Kinds: **Reference** = maintained, current; **Historical** = true when written, "current" / "next" in it meant then;
**Investigation** = analysis of a problem and its evidence limits; **Draft** = design or research, not evidence of
implementation. When a note is superseded, move it to `docs/archive/` with `git mv` and fix the links here.

- [Switch 2 technical handoff](notes/switch2-handoff.md): architecture, native fixes, regression evidence, release validation and remaining work.

- [Windows installer layout](notes/installer-layout.md): responsive shared GUI, DPI and completion/output folders; regression and package checks.
