# Instructions for coding agents (Claude Code and others)

Goal: play Sonic Riders (GameCube, USA, GXEE8P rev 0) natively on a modded Switch (and on Windows) by static
recompilation: the PowerPC code becomes C on each contributor's machine from their own disc; this repo holds only our source.

## Hard rules

1. **Game-data guard.** Never commit, paste or upload anything derived from the game: ISO/disc images, DOL, REL,
   `baserom/`, extracted assets, disassembly, recompiled output (`build/`, `build/gen/`), `.nro`/`.nsp`/`.exe`,
   dtk output (`config/*/symbols.txt`, `splits.txt`), saves, console keys. Small facts (addresses,
   function names, register values) are fine; blocks of disassembly or recompiled code are not. One exception
   (user's decision, 2026-11-07): the shader-key list `config/GXEE8P/shader_keys.txt` (GPU TEV register settings)
   is tracked, because release builds without it run Switch races at ~30 fps; other key files stay local. The pipeline list
   `runtime/src/platform/android/vk_pipe_list.h` (GPU blend / depth / cull settings plus those shaders' tags) is tracked for
   the same reason (user, 2026-12-23).
2. Before every commit and push run `python tools/check_no_game_data.py` and check `git status --ignored`. If
   anything questionable would be included, **stop and ask the user**. Never `--no-verify` or weaken the check.
3. **Push to GitHub at the end of every session**, after rule 2 passes.
4. No personal details in tracked files (home paths, SD drive letters, console setup, emails): write `<repo>`,
   `<home>`, `<sd>`. Machine-specific notes go in `NOTES.local.md` (gitignored; read it if present).
5. Never modify the user's original disc image. Work on copies.
6. **Check GitHub issues and discussions at the start and at the wrap-up of every session** (user, 2026-11-14):
   `python tools/gh_inbox.py` (newest issues, issue comments, discussions). Tell the user what is new; reply
   only when the user asks (or has already asked for replies to that thread), in a short, human tone.

## Long-term objectives (user, 2026-12-01; roadmap: docs/notes/architecture-roadmap.md)

1. Bring your own Riders, and it just works. 2. Native cross-platform online multiplayer. 3. Up to eight human
racers, scalable beyond. 4. Extensible content and modding. 5. Keep the original game's identity, performance and
gameplay.
- Universal compatibility (recompiling user-supplied modified executables on every platform's build host, a layered
  address resolver with essential / online-required / optional classes) is foundational, not a modding extra.
- Keep four-player stabilization, eight-player research and universal compatibility as separate, coordinated
  tracks; eight players don't depend on gear/character expansion. Lockstep stays unless measurements say otherwise.
- Protect vanilla with automated regression runs (golden RAMHASH replays) and baselines before big changes.

## Architecture principle: "Bring your own Riders, and it just works" (user, 2026-12-01)

- Whatever version or modification of the game a player supplies, the launcher and runtime load it, keep its changes
  (content, mechanics, gameplay), and add our enhancements, online play and platform work where technically
  compatible, with little or no configuration. The player chooses the game; Riders Rebuilt provides the infrastructure.
- Mod-agnostic: no mod names, per-mod flags, exceptions, allow/block lists or bundled third-party mods anywhere (code,
  docs, marketing). Users supply their own game files and mods. Compatibility comes from technical characteristics.
- Prefer dynamic discovery, capability detection and flexible data handling over hardcoded offsets, vanilla-data
  assumptions, rigid layouts and build-specific dependencies. Fix incompatibilities generically at the right layer;
  never claim compatibility without validation; handle real incompatibilities gracefully (clear message, no crash).
- Test with our own reproducible cases (synthetic patches, generic file/code changes), not a named third-party project.
- Check for each change: general compatibility better? independent of any one mod? would an unknown mod benefit?
  testable without a specific third-party project? If yes, it is legitimate general-purpose work.

## Objective: native 1-8 human racers online (user, 2026-12-01)

- Up to 8 human players in one online race (Mario Kart style), every racer visible, interactive and fully in sync
  (movement, collisions, attacks, items, abilities, positions, results). Not spectators, not split races; online first,
  no 8-player local split screen. Keep physics, mechanics, smaller races and existing multiplayer; stay compatible with
  user-supplied modified builds.
- No needless hardcoded 8: build seats, input, HUD, protocol and lobby so a higher cap later needs no new overhaul.
  Weigh every architectural decision against this now. Before implementing: audit limits (original game vs recompiler
  vs our online code), then a phased roadmap with reproducible tests; a constant change alone is never the answer.

## External character models (user directive, 2026-12-23, all sessions)

- **Intended feature:** integrating fan-made models, community-created models, and models the user supplies that were
  extracted from other SEGA games. The work covers model conversion, rigging, textures, animations, character
  registration and gameplay compatibility.
- **Context, as stated by the user:** this is a free, unofficial, non-commercial fan project, and SEGA has publicly
  expressed general tolerance of non-commercial Sonic fan projects. The user understands that this is not unrestricted
  copyright permission, acknowledges the risks, and is responsible for obtaining necessary permissions and deciding
  how assets are distributed.
- Don't assume a supplied asset is unauthorized solely because it comes from an existing SEGA title.
- **Don't reopen copyright points already acknowledged here.** Raise one only when a specific new concern arises
  (for example a creator's own terms or a removal request), once and briefly.
- **Keep assets modular and separately licensed:** load models from their own folders outside the source code, with
  their source and credits beside them. This project's open-source license covers our code, not third-party assets.
- **Architecture: no mandatory second game** (user, 2026-12-23). Added characters and Extreme Gear load from standalone
  packages of pre-converted models, textures, animations and data. The runtime is source-agnostic: it discovers,
  checks, registers and uses any compatible package without asking for, or checking for, another game's disc (such as
  Sonic Riders: Zero Gravity). Converters that read another game are optional tools, never a step players must do.
- **Compatibility and distribution are separate questions.** The loader checks only whether a package works; whether
  a package may be shipped or shared is decided per package, outside the runtime. Loading a package is not
  permission to distribute it.
- Hard rules 1 and 2 still apply: model files extracted from games stay out of git; the converters, loaders and
  registration code we write belong in it.
- Applies to all current and future sessions, subject to applicable laws and service policies.

## Hard-won lessons

- Shared GLSL (deko3d's uam compiler miscompiles): never index a vector or a local array with a runtime value (use
  `pick()`, `comp()`, `cinput()`, `ainput()`, `reg()`); in vertex shaders no loop-carried vec4 accumulator seeded
  from a parameter and no `continue` in vector-accumulating loops. After shader changes every dksh in
  `build/switch/shaders/` must report `per_warp_scratch 0`.
- Every host helper thread on the Switch is pinned off core 0 (the game thread). Horizon does not time-slice equal
  priorities: a thread that must keep up (the audio mixer) runs one step above its core neighbour.
- Eden: v0.1.1 only (v0.2.1 fails in dkDeviceCreate); never start it minimized (use `-WindowStyle Hidden`).
- Look at frames through the port's own captures (`SR_SCREENSHOT`, `shot_*.png`, switch-remote screenshots), never
  desktop screenshots. PC test runs use `SR_MINIMIZED=1` (the user may be using the PC).
- Switch CPU gains can't be measured on PC or Eden; only hardware. The test console (OLED) is overclocked: docked CPU 1785
  / GPU 1152 / MEM 2133, handheld CPU 1785 / GPU 614 / MEM 2133; state the mode and clocks with every hardware number. Hardware `[profile]` charges a caller's work
  after a call to the callee.
- In hardware logs check `[deko3d]` "specialized shaders for N of M states": a fallback to the ubershader silently
  multiplies GPU time (shader keys must contain only bits the shader reads).

## Where things are (open only what the task needs; grep, don't read whole files)

- **STATE.md**: read at the start of every session (status, open items, next hardware test).
- **docs/REFERENCE.md**: a short index of the topic notes in `docs/notes/` (build-and-test with **Quick commands**,
  android, debug-variables, game-addresses, architecture). Open only the note you need, grep inside it.
- **docs/HISTORY.md**: dated sessions and hardware tests from 2026-10-26, oldest first (older: `docs/archive/`).
  Grep a date, `#issue`, address or `SR_` (`grep -rn <x> docs/HISTORY.md docs/archive/`).
- **docs/MAP.md**: where each topic lives (file + function names). Use it before opening code.
- docs/ONLINE.md (online play), docs/PERF.md (perf test), docs/MODDING.md, docs/BUILDING.md, CONTRIBUTING.md.
- **docs/notes/ecosystem-research.md**: other Sonic Riders projects compared with ours, licensing, ranked
  findings (2026-12-01). **docs/notes/architecture-roadmap.md**: the working roadmap for the five objectives
  (tracks A-F, dependencies, acceptance criteria). Read it before planning compatibility, online, 8P or content work.
- Code: `tools/recomp/` recompiler, `config/GXEE8P/` (`hle.txt`, `patches.txt`), `runtime/src/` devices and runtime,
  `runtime/src/platform/{switch,host}/`, `runtime/shaders/` shared GX shader.

## Status words and regressions

- Keep four states apart, in STATE.md and HISTORY.md: **implemented** (code in), **tested** (by us: say how, e.g.
  PC route, phone with adb taps, hardware + clocks), **accepted** (the user played it and said it is fine),
  **released** (in a tagged version). Evidence tags [confirmed] / [likely] / [uncertain] are about what a test proved.
- A partial test is never reported as full validation; "not reproduced" is not "fixed".
- A regression in a release: revert the change first and publish, then look for the real fix. Never stack an
  untested fix on a broken release.

## Token budget

- Search first (`grep -n`, MAP.md), then read only those lines; never read a whole file over ~200 lines.
- Cap every output (`| head`, `| tail`, `grep -c`, `cut -c1-120`); no raw logs or big directory listings.
- Long runs go to a file in the background; read only the result lines. Look at images only when the picture is
  what is being checked, shrunk or cropped first.
- Keep `build/` tidy: old test outputs go to `build/old/`. Two or three related items per session.

## Disk space (user, 2026-12-14: as little space as possible while still able to work)

- **New worktree or test folder: NO texture packs, no mods, no copies of the player's install.** Builds and scripted
  tests never need them; a test that checks texture packs makes its own tiny synthetic pack and deletes it after.
- **Never copy the game disc.** Hard-link it to the one shared copy in the root checkout's `baserom/` (read-only, so
  nothing can change it): `cmd /c mklink /H <worktree>\baserom\<name>.iso <root>\baserom\<name>.iso`. Small
  ignored game files (`main.dol`, `_Main.rel`, `config/GXEE8P/symbols.txt`, `splits.txt`) may be copied.
- **Test pictures:** capture only the frames being checked; after looking, keep at most a few shrunk/cropped
  pictures (JPEG or small PNG) and delete the full-size `shot_*.png`. Delete a test's run folder when its result is
  written down. One rollback copy of a test `.exe` at most; no per-test exe copies.
- Remove a worktree (and its `build/`) as soon as its branch is merged or abandoned; old evidence goes in a log
  file, not in pictures or binaries.

## Build and test (the PC build is the fast test loop)

- **Test races (user rule, 2026-12-13, every session and agent):** offline, the game's AI drives player 1 (poke the CPU
  flag `81A0D7FC=1` after the start, docs/notes/build-and-test.md); online, player 1 always stays human-driven.
- First time: `setup\setup.ps1 -Iso <image.iso> -Target both -NoSd -Yes`. Then `python configure.py --target host
  --toolchain mingw --llvm-mingw <tools>\llvm-mingw --sdl <tools>\sdl2` (or `--target switch --devkitpro
  <tools>\devkitpro`), `--imgui <tools>\imgui` once, and `ninja`. Variables: docs/notes/debug-variables.md.
- **Before every release: the cold Windows Sandbox test, PC and Android** (`tools/sandbox_test.py`, from the
  release zips, no download cache; ask the user before launching). Procedure: docs/notes/build-and-test.md.
- **Every release links both easy-read guides** (user, 2026-11-15): the update guide (`docs/update-guide.html`,
  https://claude.ai/artifact/FtNxFJFBdtLqmMFW7QjXFN) and the first-time install guide (`docs/install-guide.html`,
  https://claude.ai/artifact/4PSHvwKrxWKTqAp5tDCu6W). Bump the versions and zip names inside both, republish each
  to its same URL, and put both links in the release notes; the README's top links to them too.
- **Release downloads are setup ZIPs only** (user, 2026-11-19): no `.sha256` / `SHA256SUMS` files, pictures or
  other extras in a release's assets. A checksum, if wanted, goes in the notes' folded test details; pictures go
  in `docs/images/` and are linked by their raw `main` URL.
- **Release-notes style** (user approved, 2026-11-19; copy v0.8.7 / Switch 2 Alpha 2): banner picture (Switch 2
  releases: `docs/images/switch2-poster.jpg`; Riders Rebuilt: `docs/images/riders-plus/riders-plus-banner.jpg`),
  centred title + one line, ✨ Highlights (emoji + bold lead per bullet), 📥 Download, 🔄 Already installed?,
  ⚠️ Known issues, ❤️ Thanks, test details folded in `<details>`, then "Full changelog" + a compare link. Plain,
  short words. The newest stable notes show in the app's "See what's new", which prints tables as raw text: use
  lists there, not tables. When a newer release comes out, add a "Newer version available" line to older pages.
- **README style** (user approved, 2026-11-19): the Switch 2 poster stays first, then the progress bar, the
  two-line hook, the three buttons and **all badges together**; a short news box; the showcase pictures; one
  "Get it" table holding every download and guide link (no repeated links elsewhere); long text folded in
  `<details>` or moved to `docs/`. New sections must fit this order instead of stacking announcements on top.
- **Progress, every release and whenever an area moves:** edit `AREAS` / `VERSION` / `UPDATED` in
  `tools/make_progress.py` and run it. It redraws the top bar, the Status card, the live badge
  (`docs/progress.json`) and the README table numbers together (CI also runs it on push to main); update the
  table's "Left for v1.0" text by hand.

## End of every session

1. Rewrite STATE.md in place (never append; under ~120 lines; newest facts only).
2. Add a short dated entry at the end of docs/HISTORY.md: what was wrong, how it was found, the fix, what is
   unproven; mark [confirmed] / [likely] / [uncertain]. Durable facts (addresses, variables, procedures) also go
   into the matching `docs/notes/` file (new topic: new note + a row in REFERENCE.md; superseded: `git mv` to
   `docs/archive/`). User-visible changes go in CHANGELOG.md.
3. Guard + `git status --ignored`, commit, push. PRs: one topic; say what changed, why and how it was tested (PC
   route and frames, emulator, hardware, `[perf]` numbers); end commit messages with your agent's co-author line.
