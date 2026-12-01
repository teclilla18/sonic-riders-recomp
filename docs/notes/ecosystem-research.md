# Ecosystem research and architecture assessment (2026-12-01)

Kind: Research. Research only: nothing here is implemented. It compares other Sonic Riders projects with Riders
Rebuilt and ranks improvements. Each recommendation says what it does, why it matters, how it fits our code and how
we would check it. Evidence tags: [confirmed] = read in source or docs, [likely], [uncertain].

Read with: docs/notes/reference-projects.md (older reference list), docs/ONLINE.md, docs/MODDING.md,
docs/notes/online-roadmap.md (branch claude/online-relay).

## 1. Verified inventory (checked 2026-12-01 with the GitHub API)

| Project | What it is | License | Last push | Use for us |
|---|---|---|---|---|
| [KnivesDevilish/SR-Source](https://github.com/KnivesDevilish/SR-Source) | Riders GC (GXEE8P) + Zero Gravity, DolRecomp + a fork of ModernGekko (Dolphin-derived runtime). JIT64 by default; the static path is slower and `_Main.rel` runs on the JIT | GPL-3.0 | 2026-11-29 | Concepts and formats only (GPL vs our MPL) |
| [KnivesDevilish/ModernGekko](https://github.com/KnivesDevilish/ModernGekko) (branch `knives/srzgs-launcher`) | SR-Source's runtime: launcher, netplay lobby, mod loader, mod sounds/HUD | GPL-3.0 | 2026-11-29 | Concepts only |
| [BittahBandit1/Turbulence](https://github.com/BittahBandit1/Turbulence) | Riders GC on DolRecomp (LLVM) + ModernGekko; macOS first, also Windows/Linux/Android/iOS; `_Main.rel` recompiled at a fixed base | GPL-3.0 | 2026-11-29 | One key concept (chunk hash check, section 3.1) |
| [TheFunHero/SRGZ-PC](https://github.com/TheFunHero/SRGZ-PC) | Zero Gravity PC port, static recompilation. README only, no source, no license | none | 2026-11-29 | Feature ideas only |
| [YuutaTsubasa/Free-Riders-Recompiled](https://github.com/YuutaTsubasa/Free-Riders-Recompiled) | Sonic Free Riders (Xbox 360), XenonRecomp + native runtime; Windows/Linux/Android | GPL-3.0 | 2026-11-29 | Testing, PGO, achievements, docs practice |
| [Sewer56/Riders.Tweakbox](https://github.com/Sewer56/Riders.Tweakbox) | PC Riders (2006 PC version) all-in-one mod: netplay, custom gears, music, textures. Discontinued | GPL-3.0 | 2025-09 | Netcode design, custom-gear technique, file-format knowledge |
| [Sewer56/SonicRiders.Index](https://github.com/Sewer56/SonicRiders.Index) ([site](https://sewer56.dev/SonicRiders.Index/)) | Hacking wiki: file formats, 010 Editor templates (PackMan.bt, ObjectLayout.bt), archive/texture tools, object id table; `GcaxDatInjector` edits GameCube sound .DAT | no license on the wiki; tools GPL-3.0 | 2026-10 | Documented knowledge (formats, ids) |
| [Sewer56/Sewer56.SonicRiders](https://github.com/Sewer56/Sewer56.SonicRiders) | PC Riders SDK: structs, functions, file formats | GPL-3.0 | 2024-05 | Struct layouts as knowledge (PC addresses differ from GC) |
| [doldecomp/sonicriders](https://github.com/doldecomp/sonicriders) | Early decompilation: asm split + linker scripts, builds a matching DOL | none | 2022-02 | Stalled. Function boundaries at most; never copy its asm (rule 1) |
| [BlueSwordM/Riders-Dolphin-EX](https://github.com/BlueSwordM/Riders-Dolphin-EX) | ExGL's (Extreme Gear Labs) Dolphin build | GPL-3.0 | 2021-10 | **Not used**: made by EGL (our agreement); not looked at beyond the README |
| [Carlsonic/sonic-riders-recomp-macos](https://github.com/Carlsonic/sonic-riders-recomp-macos), [Tokaroy/sonic-riders-recomp](https://github.com/Tokaroy/sonic-riders-recomp) | Forks of our repo (macOS; general) | MPL-2.0 | 2026-11 | Check now and then for fixes we could take back |
| "Sonic Riders: Turbulence" | The only public match is BittahBandit1/Turbulence above (a recomp, not a mod) | | | |

Not found: any public rollback netcode for Riders, any GameCube struct documentation beyond ours, any public eight-human
online Riders mode.

## 2. Architecture compared (how each one runs the game)

| | Riders Rebuilt | SR-Source / Turbulence | Free Riders Recompiled | Tweakbox |
|---|---|---|---|---|
| Code | Full static recompilation of DOL + REL to C, own runtime, no emulator in the loop | Static where it matches, Dolphin JIT fallback | Full static (XenonRecomp) + own runtime | Original PC exe, hooked (Reloaded II) |
| Graphics | Own GX on GL / Vulkan / deko3d | Dolphin VideoCommon | Own D3D12 / Vulkan | Original D3D9 |
| Platforms | PC, Linux, Switch, Switch 2, Android, iOS | Desktop (+ Turbulence mobile) | Desktop, Android | PC only |
| Online | Delay-based lockstep, all-memory checksums, relay, 4 players (branch) | Dolphin netplay (lockstep), up to 4 | Emulated Xbox LIVE server | State sync per player + jitter buffer |

Our full static runtime is the main reason Switch, Switch 2 and phones run at all, and why the online checksums are
equal across devices. The other GC projects carry Dolphin. This research found nothing that suggests changing the
base. The gaps are around it: accepting changed game files, finding addresses without hard-coding them, tests and
mod tools.

## 3. Discoveries by objective, compared with our code

Verdicts: **have** (ours equal or better), **partial** (can be improved), **missing**, **blocked** (architecture),
**rework** (useful idea, needs our own design).

### 3.1 Recompilation and executable compatibility (objectives 1, 3, 4, 13): partial, the biggest gap

- Ours: `tools/extract_iso.py` rejects any disc that is not the exact Redump SHA-1 of GXEE8P rev 0, and it also checks
  the `main.dol` SHA-1 [confirmed]. A changed `main.dol` / `_Main.rel` (code mods, ROM hacks) cannot be installed,
  although our recompiler itself is generic. This goes against "Bring your own Riders".
- Fixed layout: 74 different guest addresses are written into `runtime/src/*.c` (loader.c 16, netplay.c 15,
  vi.c 13, sched.c 8, game_levels.c 8, ...), 26 in `game_addrs.h`, plus about 17 HLE lines and 195 lines in
  `config/GXEE8P/patches.txt` [confirmed, counts by grep].
- Turbulence: every recompiled chunk is hash-checked against guest RAM before it runs; a chunk that doesn't match
  falls back to the JIT instead of running wrong code [confirmed, docs/STATUS.md]. SR-Source: its replacement
  table is keyed by address (`src/core/replacements.c`), and with StaticRecomp it ignores code changes in mods
  [confirmed].
- **Rework for us:** we have no JIT and shouldn't add one. The same safety can happen at install time. Recompile
  whatever DOL/REL the player supplies (the translator already does that). For each HLE / patch / runtime address,
  keep a short fingerprint of the original bytes (masked for relocations). At install, look it up in the player's
  code. If it is found at the same address, use it; if found elsewhere, move it; if not found, turn that feature off
  and say so in plain words. See R3 and R4.

### 3.2 Loading user-supplied files (objective 2): mostly have

- Ours: virtual disc, `mods.ini` order, gear stats by name, km/h, `+=` / `*=` (from SR-Source, 2026-11), memory
  writes, simple Gecko writes, Dolphin-format texture packs, music packs (branch) [confirmed].
- SR-Source has two things we don't: **data patches by file offset** (`_Main.rel@0x1000:f32 += 80 km/h`,
  types u8...f32 and hex bytes, applied to an in-memory copy) and **"can't be used" reasons** shown in orange in the
  launcher, per mod [confirmed, README "Data patches", "Making a mod"]. File-offset patches don't depend on
  any named mod, so they fit the mod-agnostic rule. For code sections they would need the R3 recompile.
- SRGZ-PC: imports saves from Dolphin / a real console and exports them back [README only]. **Missing** for us,
  and players often ask for it.

### 3.3 Online (objectives 5, 6, 8)

- Ours: delay-based lockstep, 8 bytes per port per frame, rolling 1 MB-block checksums (desync found within 28
  frames), NET_COMPAT + build check, LAN + invite codes + UPnP + a free relay, 4-player rooms with one picture per
  device (branch), leavers become CPU racers, keepalive while a peer stalls (Linux branch) [confirmed]. This is
  ahead of SR-Source (Dolphin netplay, 4 players, it checks game files and mods) and SRGZ-PC (2-4, room codes).
- **Gap: mods and game files are not part of the join check.** Only NET_COMPAT and the build are compared
  (netplay.c hello at +72) [confirmed]. The music-pack desync (2026-11-20, frame 5514) is this kind of bug.
  SR-Source fingerprints game files + mods in order, leaving texture packs out (`tools/netplay_compatibility.cpp`
  `CompatibilityFingerprint`) [confirmed]. See R2.
- Tweakbox: each player sends its own physics state (position, speed, rotation, analog input, movement flags) as
  unreliable packets through a per-player **jitter buffer**. Events (attacks, laps, pit exits, boost tornado)
  go reliably, and the random seed is synced (`SRandSync`). Menus are synced screen by screen, plus speed and
  teleport anti-cheat [confirmed, `Components/Netplay/Components/Game/Race.cs`, `Messages/Reliable/Structs/Gameplay/`].
  It tolerates lag and never desyncs by design, but the game state is no longer the same on every machine
  ("accurate attacks, client-side"). **Have/better for us:** lockstep keeps the races exactly equal, which state
  sync can't. The ideas worth keeping are the **spectator mode** and the **jitter buffer for input arrival**
  (absorbing late packets before stalling).
- Rollback: no Riders project has it. For us it would mean saving the whole state (28 MB guest RAM + GX, audio
  and timer state) every frame and running several frames again within one frame. Switch / Android CPU time
  can't afford that today [likely]. **Rework instead:** adaptive input delay from the measured round trip, per
  room (R6). Rollback stays research, starting with a measurement of what a snapshot costs.

### 3.4 Four to eight human racers (objective 7): partial

- The game already runs 8 racers; racer +0xBC is the CPU flag we use for leavers [confirmed, our notes]. Lockstep
  traffic grows only linearly (8 bytes x 8 ports per frame). The real limits are the slowest device (everyone
  waits for it; the S23 heat drop in race 5 shows this) and the one-picture-per-device HUD work for seats 5-8.
- Tweakbox's state sync was built so each player only has to send its own data, with a "32-player" TODO
  [confirmed comment]. That shows the per-player data is small. It is not a reason to drop lockstep.
- Order: R6 (adaptive delay) and a "slow device" warning first, then an 8-seat audit (seat arrays, HUD loops
  818201C8, Player Entry 8193F6DC limits) as planned in AI_HANDOFF row 8p.

### 3.5 Custom characters, gear, tracks, assets (objective 9): partial

- Tweakbox adds up to 254 gears (`CustomGearCodePatcher.cs`, `MaxGearCount = 254`, slot 255 = "unjoined"). It
  moves the gear table to a bigger array, re-points every reference, patches the bounds checks / max-id compares,
  and gives custom gears separate model and unlock indices that also survive in saves [confirmed]. The same
  technique fits our extra character tiles (docs/notes/roster.md). With us the patches would be recompiler
  `patches.txt` entries or HLE instead of runtime asm hooks. **Caution:** Tweakbox's `Riders.Tweakbox.Gearpack`
  contains DX gear data (files named `*DX.cs`): never take from it.
- SonicRiders.Index: archive format (PackMan.bt), object layout format (ObjectLayout.bt), object id ranges
  (00XXX stage, 02XXX common objects, 05XXX stage objects...) [confirmed]. Mostly the PC version; the GameCube
  files share the archive layout [likely, GcaxDatInjector targets GC]. Useful knowledge for "new track slots"
  (MODDING.md roadmap step 4).
- SR-Source mod sounds / HUD (`mod_sounds_core.hpp`, `mod_hud_core.hpp`): a mod's code writes "heartbeat"
  and state words to fixed guest addresses, and the host plays WAVs / draws a meter. Mods get new feedback
  without new engine code [confirmed]. Low priority for us until code mods exist.

### 3.6 Rendering, audio, input, performance (objectives 10, 11)

- Free Riders: **Android PGO** with a sparse LLVM IR profile collected on a real phone (AYN Thor, three scripted
  runs) and shipped in the repo (`data/pgo/`), on by default with an off switch [confirmed]. We have no PGO on
  any target [confirmed, grep]. A good fit for the S23 heat / Android fps wish (R5). The profile is built from
  generated code, so it would stay local like `shader_keys.txt` (would need the user's decision if tracked).
- Turbulence Android notes: the biggest gain came from not scanning vertices in GPU-mapped memory for widescreen
  classification [confirmed, docs/ANDROID-RP5-PERFORMANCE.md]. **Have:** our GX path doesn't read back mapped
  buffers [likely]. Worth a check if Android traces ever show slow reads of mapped memory.
- Free Riders docs cover many runtime details (memory barriers, handheld timing, high-frame-rate races, async
  file startup). Concepts only.

### 3.7 Launcher, setup, updates (objective 12): have

- Ours already has one-click setup from the disc (+ RVZ), update checks, RecompLauncher manifest, the no-PC Android
  app, the Music page. SR-Source / SRGZ-PC extras: a gamepad-driven launcher, "file check progress that resumes",
  a game icon taken from the player's disc, and a firewall "allow" button [confirmed READMEs]. Small polish
  items only.

### 3.8 Testing and regression prevention (objective 14): partial

- Ours: good scripted tests (perf test, sandbox test, test_online_room.py, test_vk_*, tests/*.c), but GitHub CI
  runs only the guard and the progress card [confirmed, .github/workflows].
- Free Riders: 251 game-free tests (instruction semantics such as add-carry and vector loads, input, layout,
  update check) run in CI on Windows, Linux (software Vulkan under xvfb) and a macOS build check. Its benchmark
  kit records the inputs and anonymizes the results [confirmed, build.yml, docs/benchmark-scenarios.md].
- **Quick win R1:** run our game-free tests in CI.

### 3.9 Maintainability (objective 15)

- Free Riders keeps one small doc per runtime topic (about 150 notes) and dated plans. Our docs/notes + MAP.md are
  similar. Nothing to change.
- Achievements (v1.0): Free Riders shows a bottom-centre toast for about 4 s that queues, a page with progress, a
  launcher switch, and keeps unlocks next to the saves (`docs/achievements.md`) [confirmed]. Matches our plan; use as
  a design check, not code.

## 4. Licensing and reuse

- Our code is MPL-2.0. **GPL-3.0 code (SR-Source, ModernGekko, Turbulence, Free Riders, Tweakbox) is not copied
  into the repo.** We take ideas, formats and documented facts, written again by us. File formats and
  offsets are facts, so they are fine to use with credit in the notes.
- SRGZ-PC and doldecomp have no license: look only. doldecomp is game-derived asm: never copy it (rule 1).
- Nothing made by Extreme Gear Labs (Riders DX, Riders-Dolphin-EX, Regravitified, DX gear data inside the Tweakbox
  gearpack). If a player brings such a mod themselves, it should just work like any other (mod-agnostic). We never
  name it, ship it or special-case it.

## 5. Ranked recommendations

Impact / complexity / risk on a 1-3 scale (3 = high). Effort in focused sessions.

| # | What | Impact | Cplx | Risk | Effort | Depends on |
|---|---|---|---|---|---|---|
| R1 | CI runs the game-free tests (tests/*.c, tools/test_*.py that need no disc) on Windows + Linux | 2 | 1 | 1 | 1 | - |
| R2 | Online join check includes a fingerprint of the active mods (files, stats, memory/Gecko lines, music packs in order; texture packs left out), with a plain message saying which mod differs | 3 | 1 | 1 | 1 | - |
| R3 | Accept modified discs: drop the hard SHA-1 gate (keep it as "clean disc" information). Recompile the player's DOL/REL and log what differs from the clean one | 3 | 3 | 2 | 3-4 | R4 |
| R4 | Address fingerprints: every HLE / patch / runtime address gets a masked byte signature; install resolves them against the supplied code and writes a resolved table; features whose signature is missing turn off with a message | 3 | 3 | 2 | 3-4 | - |
| R5 | Android PGO (sparse profile from the S23 on a scripted race), compare fps and heat | 2 | 2 | 1 | 2 | - |
| R6 | Adaptive input delay per room from the measured round trip + a jitter allowance; "slow device" note in the lobby | 2 | 2 | 2 | 2 | - |
| R7 | File-offset data patches in mod.ini (`file@offset:type = / += / *=`), and "can't be used" reasons in the Mods page | 2 | 1 | 1 | 1 | R3 for code sections |
| R8 | Gear / character slot expansion by table relocation (Tweakbox technique) through recompiler patches | 3 | 3 | 2 | 4+ | R4 |
| R9 | Save import / export with Dolphin GCI (and a real memory card dump) | 2 | 2 | 1 | 1-2 | - |
| R10 | Spectator seat in online rooms (inputs only, no racer) | 1 | 2 | 1 | 2 | 4-player merge |
| R11 | Eight humans online: seat audit then phased roadmap | 3 | 3 | 2 | 4+ | R6, 4-player release |
| R12 | Rollback feasibility measurement only (snapshot cost on Switch / S23) | 1 | 2 | 1 | 1 | - |

### How each one is checked

- R1: CI is green on a clean runner with no game files; a deliberately broken test makes it fail once.
- R2: two PCs with different mods.ini can't join (clear message); same mods join; a texture pack difference still
  joins; `test_online_room.py` 2P with music packs on both stays equal.
- R3 + R4: (a) a clean disc gives the same generated code and the same 28 MB checksums as today over a scripted
  race (no regression). (b) A test copy with one known-harmless code byte changed installs, the log names the
  changed function, and the race still runs. (c) A hook whose bytes are made unrecognisable turns off with a
  message instead of crashing. Never touch the user's original image (rule 5): work on copies.
- R5: perf_test.py on the S23 (same scene, 10 min), fps and temperature before/after; online checksums still
  equal against a PC.
- R6: test_online_room.py with added latency (localhost delay) at 20/80/150 ms: stalls per minute and checksums.
- R7: unit test of the parser + a PC route with one patched gear value, read back in memory.
- R8: a mod adds one gear: selectable, stats applied, saves load on a build without the mod, and online
  checksums stay equal.
- R9: round trip Dolphin GCI -> ours -> Dolphin, the card still loads in Dolphin.

## 6. Roadmap (dependency order)

1. **Now (small, safe):** R1, R2 (before the next online release: it prevents the music-pack desync class), R7.
2. **Next:** R5 and R6 next to the four-player release work; R9 when a save request comes in.
3. **Architecture step (own plan-mode session):** R4, then R3. This is what makes "Bring your own Riders" true
   for code as well as files. Work on copies only; the clean-disc regression check gates every step.
4. **After R4:** R8 (new gear and character slots), then R11 (eight humans), with R10 along the way.
5. **Research only:** R12 rollback; SonicRiders.Index object layouts for new track slots.

## 7. Regression and compatibility concerns

- R3/R4 change setup for every player: the clean-disc path must give byte-identical generated code (compare
  hashes of build/gen) before anything else ships.
- Online: any mod fingerprint or delay change bumps NET_COMPAT; mixed old/new builds must fail with the existing
  plain message.
- PGO profiles are made from generated code: never commit one without the user's decision (rule 1 exception
  process, as with shader_keys.txt).
- Slot expansion (R8) touches saves: a save made with extra gears must still load without the mod.
