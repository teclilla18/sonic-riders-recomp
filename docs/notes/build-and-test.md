# Build, test and tools

**Reference.** Moved from docs/REFERENCE.md on 2026-11-03 (content unchanged). Index: [REFERENCE.md](../REFERENCE.md).

Legend: **[confirmed]** = verified directly; **[likely]** = strong evidence, not proven; **[uncertain]** = guess / needs work.

## Quick commands (copy-paste; `<tools>` = %LOCALAPPDATA%/SonicRidersSetup/tools)

build.ninja holds one target at a time: configure, then ninja. From Git Bash use `<tools>/ninja/ninja.exe` (the
`ninja` on PATH is devkitPro's), `T=$(cygpath -m "$LOCALAPPDATA/SonicRidersSetup/tools")`.
- Android: `python configure.py --target android --android-sdk $T/android-sdk --jdk $T/jdk17 --sdl-src $T/sdl2-src
  --abi arm64-v8a --keystore $T/android/sonicriders-local.keystore [--icon <file>]` → `build/android/sonicriders-arm64-v8a.apk`.
- Switch: `DEVKITPRO=$T/devkitpro python configure.py --target switch --devkitpro $T/devkitpro --imgui $T/imgui`
  (keep `DEVKITPRO` exported for ninja) → `build/switch/sonicriders.nro`.
- PC: `python configure.py --target host --toolchain mingw --llvm-mingw build/ext/llvm-mingw-20261006-ucrt-x86_64
  --sdl build/ext/SDL2-2.32.10-mingw` → `build/host-mingw/sonicriders.exe`. A PC run logs to **stdout** (redirect
  it); `sonicriders.log` in the root is not written by test runs started this way.
- Phone run: `MSYS_NO_PATHCONV=1 python tools/android_run.py --apk build/android/sonicriders-arm64-v8a.apk --package
  net.srnative.sonicriders --args "SR_..." --wait "<regex>" --pull <file> --out C:/.../build/android/run/<name>
  [--keep-running] > build/android/run/<name>.txt` (Windows paths as `C:/...` with MSYS_NO_PATHCONV). Screen
  3088x1440; touch layout in units of H = 1440; the menu's 16:9 rect is x 264-2824 (overlay px x2 + 264).
- Synthetic touch on the phone: `adb shell input tap X Y` / `input swipe X0 Y0 X1 Y1 MS`; menu button (202, 122).
- `SR_RAMHASH=<N>` is a **step limit** (hashing and `SR_RAMDUMPAT` dumps happen only for steps < N); with
  `SR_RAMHASH_BLOCKS=none SR_RAMHASH_KEY=<addr>` it logs one u32 per step cheaply (watch a variable over a run).
- Find a game variable: dumps at known steps (`SR_RAMDUMPAT`), keep words equal within each group and different
  between groups (e.g. menus vs races). Det-route steps (`SR_PERFTEST=1 SR_DETCLOCK=1 SR_FRAMERATE=0`): intro ~1500,
  title ~2900, 1P demo race 3304-7183 (e.g. 5300), title 8000, 2P demo race from 9013 (e.g. 10500).
- **Test races: the game's AI drives player 1 (user rule, 2026-12-13, every session and agent).** After the race
  starts set racer 1's CPU flag (GAME_PLAYERS 0x81A0D740 + 0xBC):
  `SR_POKEAT=...,5470:81A0D7FC:01,5600:81A0D7FC:01,5900:81A0D7FC:01`. The racer then gets around the whole track. Use it
  in both runs of an on/off comparison. **Online tests are the exception: player 1 always stays human-driven (scripted
  inputs), never the AI** (user rule, 2026-12-13).
- **Room starts in a loop (2026-12-23):** `python tools/test_online_start.py --exe build/host-mingw/sonicriders.exe --iso <image.iso>
  --relay-exe build/riders-relay.exe --out build/online-start --players 4 --runs 25` starts a room of self-driving
  copies again and again and keeps only the starts that did not get going (logs, and native stacks with `--lldb
  <llvm-mingw>/bin/lldb.exe`). `--seat-env 2:SR_FRAMERATE=2 --env SR_TEST_NOPACEFIX=1` is the room-start freeze on
  demand; `--after 300 --until "race phase A" --env SR_AUTO_LASTLAP=2` follows a room through its race. `--extras <play folder>` copies its `running-shoes/` and loose custom files into every copy's folder (Running Gear races); `--keep-good --env SR_REARSHOT=6` keeps the pictures of a good run.
- **Chaos Emerald tests (2026-12-22):** on the generated online save (`SR_ONLINE_SAVE=1 SR_ONLINE_RULES=1`) the
  Chaos Emerald is 17 stick presses right on Sonic's gear list and 19 on Shadow's (Shadow = DOWN, RIGHT, RIGHT from
  Sonic); the racer's gear byte (+0xBB) follows the list while it is browsed. A racer with the CPU flag never pays
  rings on the Chaos Emerald (its rings sit at 100), so ring-cost tests drive player 1 by script, not by the AI.
  `python tools/test_emerald_boost.py` runs the offline cases (about 20 min); `--online` runs rooms of two
  self-driving copies (`SR_AUTO_ONLINE`, `SR_AUTO_PICK=0,17` Super Sonic / `10,19` Super Shadow, `SR_AUTO_DRIVE=1`)
  over a private relay (`go build -o ../../build/riders-relay.exe .` in server/relay), host and guest with
  different settings of their own. `tools/test_online_room.py` cannot do this on main today: its lan / relay modes
  use `SR_LOBBY_TEST`, which only the removed overlay lobby read, and its direct mode loses sync at frame 1821
  (the vote sounds, known since 2026-12-18). Unit test without the game: `clang -std=c11 -Iruntime/src -Iruntime/include -Ibuild/gen
  tests/test_game_levels.c runtime/src/boost_hold.c -o build/tests/test_game_levels.exe`.
- PC menu route from an empty card (`SR_CARD=<new file>`): START at 300/600/900/1200, A every 250 from 1500 to 6500
  → Player Entry; then START + A at 6800/7100/... → Free Race at Metal City (mode 8 from step ~6825).
- Full race to the results screen and back (2026-11-11, bloom check): the menu route above, START 6800, A at
  7100/7400/7700/8000, then `8300:SY=100` and every 120 fields `SX=-60/+60` with an A tap until 26000 (3 laps of
  Metal City, finish ~27800); A every 400 from 26500 to 28100 through the results; the results menu (Restart /
  Replay / Back to Menu) is up at ~28600: DOWN 28700, DOWN 28850, A 29000 -> Normal Race / Track Select /
  Player Entry by ~30600. A at 28900 instead picks Restart. ~545 steps; ~10 min minimized; not deterministic
  without SR_DETCLOCK (take shots every 100-200 frames).

## Switch: build, install and test

Older manual steps (the setup tool and `configure.py --target switch --devkitpro <tools>\devkitpro` are the current way, see CLAUDE.md and BUILDING.md):

**Switch: build, install and test**
- Build:
  ```
  $env:DEVKITPRO="C:/devkitPro"
  python configure.py --target switch
  ninja
  ```
  The result is `build/switch/sonicriders.nro`. It contains recompiled game code: never share or commit it.
- SD card layout (`sdmc:/switch/sonicriders/`):
  - `sonicriders.nro`
  - a **copy** of the user's disc image (any `*.iso`, GXEE8P rev 0)
  - created at runtime: `saves/card_a.raw` (memory card) and `sonicriders.log`
- Launch from the Homebrew Menu **in title mode** (hold R while starting any installed game). The guest memory window prefers `svcMapProcessCodeMemory`; without it, it falls back to `svcMapMemory`, and the log's `[mem]` line says which was used. Applet mode is untested and has much less memory.
- Controls: A B X Y = A B X Y, + = START, ZL/ZR = L/R, R = Z, sticks = main/C, D-pad. HOME exits. Hold − (Minus) for the settings menu.
- The log's `[perf]` lines give fps every 120 frames, plus a ms/frame breakdown. `[deko3d]` lines give render-thread and GPU ms/frame. `shot_<frame>.png` files (frames 300 … 7200) are self-captures. `env.txt` sets debug variables.

## Host (Windows): build and run

Original clang + MSVC method (the setup's llvm-mingw build is the current way, see CLAUDE.md):

**How to build/run (host, Windows):**
```
build/tools/dtk.exe dol split config/GXEE8P/config.yml build/GXEE8P   # once (analysis; writes config/GXEE8P/*symbols.txt)
python tools/recomp/gcrecomp.py config/GXEE8P baserom build/gen        # recompile (also run by ninja)
. tools/host/env.ps1                                                   # PowerShell: clang + MSVC/SDK paths (vcvars64.bat fails on this PATH)
python configure.py ; ninja                                            # ninja: %APPDATA%\Python\Python312\Scripts\ninja.exe
build/host/sonicriders.exe "baserom/Sonic Riders (USA) (En,Ja,Fr,De,Es,It).iso"
```
After a fresh clone, run `git config core.hooksPath tools/git-hooks` (the game-data guard).

## Host (Linux / Steam Deck): build, WSL test loop (2026-11-06)

- Build: `python3 configure.py --target host --toolchain linux [--cc "zig cc" --cxx "zig c++"] [--sdl DIR]; ninja`
  -> `build/host-linux/sonicriders`. Links the runtime `libSDL2-2.0.so.0` and `libGL.so.1` by full path (no -dev
  package needed; SteamOS has none); GL 1.1 calls are linked, the rest via `SDL_GL_GetProcAddress`. Static
  libstdc++/libgcc, `rpath $ORIGIN`. On Linux the log goes to stderr; `Sonic Riders.sh` (written by the setup)
  sends it to `sonicriders.log` unless stderr is a terminal.
- Setup: `SonicRidersSetup.sh` -> `tools/setup_linux.py` (6 steps; tools in `~/.local/share/SonicRidersSetup/tools`,
  pinned in `setup/toolchain.json` "linux": dtk, ninja, zig 0.17.1, SDL2 headers; per `uname -m`). Release:
  `make_release.py --flavor linux` (`.sh` mode 0755 in the zip).
- Zig fallback (#30): the setup writes `zig-cc` / `zig-c++` wrappers with
  `-target <arch>-linux-gnu.<installed-glibc-version>` (version from `os.confstr("CS_GNU_LIBC_VERSION")`). This
  explicitly selects Zig's bundled libc headers/startup files; the executable still loads system glibc, SDL2
  and OpenGL. Native Zig can fail with `LibCStdLibHeaderNotFound` on a partial toolchain. Do not remove the
  compiler check or switch to musl. Both compile and link must use the wrappers.
  Select the compiler before SDL headers: explicit-target Zig always uses the pinned downloaded SDL headers,
  because Debian/Ubuntu's installed SDL_config.h redirects into multiarch include paths Zig does not search.
  System compilers keep installed headers when available and download them only when missing. Runtime SDL2/GL
  linking stays on the system libraries; no development packages or system changes are needed for Zig.
- Before selecting a system compiler pair, setup compiles a C statement with the same `musttail` attribute as
  the generated code. A pair that can link C++ but fails the C probe is skipped. Auto mode then uses Zig (#49).
- Setup regressions: `python3 -m unittest discover -s tools -p test_setup_linux.py`. Optional real Debian/Ubuntu
  multiarch regression: set `SR_TEST_ZIG` to the pinned Zig executable and `SR_TEST_SDL_HEADERS` to its downloaded
  SDL headers folder before running the suite. It checks that the affected system headers fail with explicit
  target Zig and the headers actually selected by setup compile successfully. For a stripped-system
  build test use unprivileged bubblewrap with a read-only root, hidden `/usr/include`, unavailable development
  tools and **`--dev /dev`**; otherwise compiler discovery can fail differently and mask #30. A fresh full
  setup/build passed this test on x86_64 Ubuntu 24.04 / glibc 2.39 (cached tools, new build/cache/home).
  The full offscreen demo route also completed both samples (1,800 steps each), wrote results and exited normally.
  SteamOS/Deck hardware, audio, controllers and visual correctness remain unverified.
- Background WSL runs: `SR_MINIMIZED=1` alone can still show a WSLg window. For tests while the PC is in use,
  require `SDL_VIDEODRIVER=offscreen`, `SDL_AUDIODRIVER=dummy`, `SR_NOAUDIO=1` and unset `DISPLAY` /
  `WAYLAND_DISPLAY`; if offscreen initialization fails, stop without falling back to a desktop display.
- WSL test loop on this PC (Ubuntu 24.04; clang 18, libsdl2-dev, gdb, bubblewrap, unzip installed): mirror the
  tree into `~/sr` with rsync (not /mnt/c: slow, and it would share build.ninja), plus baserom and build/gen.
  Drive WSL from Git Bash with `MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu -- bash -c ...`; PowerShell 5.1 mangles
  quotes, so longer commands go into a script file (strip CRs). WSLg gives llvmpipe by default; `GALLIUM_DRIVER=d3d12`
  uses the default Windows adapter (the Intel iGPU here). Both are slow in races: not a Deck measure.
- Deck-like run: bubblewrap with `/usr/include` on tmpfs and every compiler, linker, `sdl2-config` and
  `pkg-config` bound to `/bin/false` (bind the resolved real file: bwrap can't mount over a symlink).
- glibc pitfall: `exit()` runs C++ static destructors, and glibc's `pthread_cond_destroy` waits for waiters
  (menu.cpp's helper thread), so exit hung on Linux only; that condition variable is now never destroyed.

## Setup tool, releases, PC icon

**RVZ / WIA input (2026-11-15, v0.8.4):** `tools/rvz2iso.py IN OUT [--sha1] [--zstd-dir]` turns Dolphin's
compressed images back into the 1:1 ISO (GameCube only; reference: Dolphin docs/WiaAndRvz.md). The setups call it
when the picked file starts with `RVZ`/`WIA`; the ISO goes to `<folder>/baserom/`. zstd: Windows uses the
toolchain's zstandard wheel, Mac/Linux a pinned wheel from toolchain.json ("mac"/"linux"."zstandard") fetched
only for an RVZ. Test images: `DolphinTool convert -f rvz -c zstd -b 131072 -l 5` (also none/lzma2/bzip2, `-f wia`);
`sandbox_test.py --iso <file.rvz>` runs the cold test from an RVZ.

**Tagging a release (2026-11-16):** push the tag yourself first (`git tag vX <commit>; git push origin vX`), then
`gh release create vX --verify-tag ...`. Without an existing tag gh tags the remote default branch (v0.8.5 got the
wrong commit that way and the tag had to be force-moved by the user).

**Stale VERSION file (2026-12-26):** an untracked `VERSION` in a worktree's root wins over the git tag (tools/write_version.py). Before
a release build look at it in every worktree that builds something, the No-PC one too: v0.16.3's first No-PC apps had the new code but
called themselves v0.16.2, so they would have offered the update for ever. Check the label inside the APK's `standalone-tools.zip` /
`runtime.o`, and start the app once.

**Setup tool and releases (2026-10-22):** `SonicRidersSetup.bat` → `setup/setup.ps1` builds everything from the user's disc image with a SHA-256-pinned toolchain (`setup/toolchain.json`; downloads through Windows' `curl.exe`, since devkitPro's server refuses .NET's web client even with the pacman user agent). PC builds from it use llvm-mingw (`configure.py --toolchain mingw`, output `build/host-mingw/`). `tools/make_release.py --version X` zips the files tracked at HEAD (guard-checked) plus a `VERSION` file; the port logs `[build] <version or git describe>` first (`build/<target>/gen/version.c`, written by `tools/write_version.py` at configure time and again before every ninja build). Hardware performance so far is with an overclock (CPU 1785 / GPU 1152 / MEM 2133); stock clocks run poorly.

**Clean-install release test in Windows Sandbox (2026-11-04)** [confirmed: PC and Android pass, cold]. Run it for PC
and Android before every release, from the zips users download (not from the repo):

1. `python tools/make_release.py --flavor pc --version <v>` and `--flavor android` (zips in `build/release/`).
2. `python tools/sandbox_test.py --flavor pc --space --launch` (then `--flavor android`; `--zip` picks another zip;
   one sandbox at a time). It writes `build/sandbox/<run>/` (the .wsb + logon script; gitignored, the .wsb names
   the disc image's folder) and an empty `build/sandbox/results/<run>/`, the only writable mapping. The disc image:
   `--iso`, else a `sandbox-iso: <path>` line in NOTES.local.md, else `baserom/*.iso`; its folder and the zip
   folder are mapped read-only. 8 GB RAM, networking on, no vGPU (installing is tested, not playing).
3. Inside, like a new user: the zip is copied to Downloads with a Zone.Identifier (ZoneId=3), extracted with the
   Explorer shell (the mark reaches the .bat), and "Install Sonic Riders (<Plat>).bat" runs with `-Iso <image>
   -NoSd -Yes` (Android adds `-AcceptAndroidSdkLicense -Install no`; the .bat adds `-Target`). `SR_NOPAUSE=1`
   skips the .bat's pause; the .bat returns setup's exit code. `--space` installs a second time into
   `C:\Sonic Riders Test` (tools are then already downloaded).
4. PASS = exit code 0 and `build\host-mingw\sonicriders.exe` / `build\android\sonicriders-arm64-v8a.apk`. Results:
   `RESULT.txt` (always written), `progress.txt`, `setup-N.log` (copied every 30 s); nothing built or from the disc.
   The sandbox closes itself (`--keep-open` to look inside). Watch `progress.txt` with Monitor.
- `--launch` starts it minimized without focus (the user can keep using the PC); the VM's priority cannot be
  lowered without admin. On this PC a cold PC run takes ~1.5 min per install, Android ~3 min (fast network).
- While a sandbox runs, `build/release` is mapped into it: make_release cannot rename a new zip there (WinError 32);
  use `--out build/release2` and move the zips after the sandbox closes.
- `--cache <downloads folder>` seeds the tools' downloads read-only: fix-and-rerun loops only; the release check
  runs cold.
- Found on its first day (all on `main`, 2026-11-04): dtk.exe needs VCRUNTIME140.dll (copied from the embeddable
  Python); Android-only setups lacked `--imgui`; every Android build from a release zip failed at the APK step
  (VERSION "v0.4.0 (commit)" split `--version-name`); a reset connection in the 1 GB NDK download ended the setup
  (now 5 tries with resume); `adb devices` left an adb server running (Start-Process -Wait hung on it).

**PC program icon (2026-10-23; since 2026-11-11 no longer used: every default icon is `setup/icon.png`, the PC .ico is made by configure.py `default_pc_icon`):** [confirmed] `tools/make_icon.py` reads the memory card save icon (32x32 CI8, 8x4 tiles; RGB5A3 palette) from the verified `_Main.rel` at 0x1F7660 (palette at 0x1F7420; found by matching the icon in a real save in `saves/card_a.raw`), writes `build/icon.ico` (PNG entries 16/32/64/128/256: 2x2 average for 16, nearest 2x/4x/8x above) and `configure.py` compiles it in with llvm-mingw's windres when the file exists. SDL2 takes the window/taskbar icon from the program's first icon resource. The setup makes it after step 4 for the PC target (failure only warns). The disc banner (`opening.bnr`, 96x32 logo only) was too wide to read as a square icon.

## GitHub and pushing

**GitHub:** https://github.com/teclilla18/sonic-riders-recomp (public). Push at the end of every work session, after `python tools/check_no_game_data.py` passes.
- **Push at the end of every work session.**
- Before pushing, check `git status --ignored`: no ISO, DOL, REL, assets, disassembly, recompiled output or dtk symbol files.
- If anything questionable would be included, stop and ask the user.

## Testing tools: Eden, Dolphin, test scripts

**Eden** (Switch emulator): the original notes follow below ("Testing without hardware"). Also: start it with
`-WindowStyle Hidden`, never minimized (zero-size surface: divide-by-zero crash / rendering stalls); it is muted
(`user/config/sdl2-config.ini`); SR_INPUT now works there too through env.txt; GPU waits at new scenes are Eden
compiling shaders, and its numbers (JIT) are indicative only.

**Dolphin** (reference for how the real game looks):
- Dolphin 2609a, official build, portable in `build/ext/dolphin` (gitignored).
- `Dolphin.exe -b -e <iso>` with no input, unthrottled, frame dump (AVI; ffmpeg from the imageio-ffmpeg package
  reads it even unfinalized): the attract-mode demo races are the reference (Metal City race at Dolphin frames
  ~8800-12300). Runs are not frame-deterministic: compare by averages or the race timer.
- Hand-made `.dtm` input movies are ignored. For menus, `tools/dolphin_dsu_input.py` is a DSU (cemuhook) server that
  Dolphin reads as a controller (device `DSUClient/0/Script`; Start = Options, A = Cross; face buttons need the
  analog bytes). Player Entry with Sonic at Dolphin frame ~2590 from an empty card.
- `SR_DFF` frames play in Dolphin with `Dolphin.exe -b -e frame.dff`; needs `Core.RAMOverrideEnable=True`,
  `Core.MEM1Size=29360128` (our REL sits above 24 MB).
- `GFX.Settings.DumpTextures` via `-C` dumped nothing.

**Hardware over Wi-Fi:** the switch-remote MCP (buttons, screenshots, FTP, nxlink). The game's log is locked while
it runs (FTP read fails), and a read held open at launch made the game skip its log and env.txt. HOME tiles wrap; the
game tile asks "Who is using the software?" first; presses can be dropped, so check with a screenshot.
Console-specific details are in NOTES.local.md.

**Test routes and scripts (scratchpad, not committed; recreate if missing):** from the 2026-10-19 STATE notes:

**Test routes (scratchpad, recreate if missing):** route1p.txt (race), route2p/route4p.txt (Free Race 2/4 players, SR_PADS), routestory.txt / routestory2.txt (story, A presses through cutscenes), routestory3.txt (story, START skips); mp.ps1 -Keys -Shots -Secs -Pads [-Watchdog] (sets SR_NOAUDIO=1, SR_MINIMIZED=1); loop4p.ps1; cmpadx.py + adx.py (ADX decode and correlation against a WAV).

**Dolphin reference status:** installed and works for attract-mode demos (no input needed). Input movies (-m) do NOT take effect in 2609a here; if menu comparisons are needed, try a DSU (cemuhook UDP) fake controller with BackgroundInput.

Useful PC routes: the user's save route (START 1500/1800/2100, A 2450/2700/3050/3400; menu input from ~field 3930);
Player Entry (START at 300/600/900/1200, A at 1500..3300 every 250-300 fields); the 2P online route (mk2p.py, see
docs/ONLINE.md phase 3).
