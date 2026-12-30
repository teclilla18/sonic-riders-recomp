# Windows launcher (2026-11-07, implemented, not released)

`launcher/launcher.cpp` → `SonicRidersLauncher.exe`, modelled on Tag Force Recomp's launcher (notes/plans-2026-11.md).
It holds no game code or data, so a ready-made copy can go in the PC release zip (packaging not done yet).

- Build: `python tools/build_launcher.py [--root-copy]` (llvm-mingw clang++ and Dear ImGui from the setup's tools
  folder; Win32 + Direct3D 11, static, ~1.3 MB, no DLLs). It must live in the port's root folder (next to setup\,
  build\, baserom\, saves\, mods\): `--root-copy` puts it there (the root copy is ignored by git). Started from a subfolder (build\launcher\) it
  uses the nearest parent folder with setup\setup.ps1 as the root.
- Pages: Play (ready check: game built, disc image in baserom\, saves\card_a.raw, graphics card; quick settings),
  Online (lobby: name, host / join, docs/ONLINE.md "Lobby"), Graphics (screen: 4:3 or Fit to screen, FOV 80-130, window mode, frame rate, frame counter), Game (Chaos Emerald,
  saves folder), Mods (on/off + order, writes mods\mods.ini), Controls (button map, below), About
  (version from VERSION, links, Rebuild).
- Settings: reads and writes `saves\settings.ini` (the in-game menu's file; unknown keys kept), saved 0.5 s after a
  change and before PLAY; read again when the game closes.
- First run: "Select disc..." + INSTALL AND PLAY runs `setup\setup.ps1 -Target pc -NoSd -Yes -DesktopShortcut no
  -Iso <file>` hidden, output in a log box, progress from its "== N/7" step lines. PLAY starts
  `build\host-mingw\sonicriders.exe` (Stop ends it). Install path not run end to end yet.
- Banner: `launcher\banner.jpg`, public fan art chosen by the user (1800x520 crop of a 1920x1080 picture; not from
  the game). Committed with the user's OK (2026-11-07); the guard allows exactly this file by SHA-1
  (OWN_ART in tools/check_no_game_data.py), so a changed banner needs a new hash there. Without it the banner is a blue gradient.
- Testing: `SR_LAUNCHER_SHOT=<file.png>` (+ `SR_LAUNCHER_PAGE=0-6`, 1 = Online) draws off-screen, saves the picture after
  20 frames and quits (look at the launcher this way, not with desktop screenshots).
  `SR_LAUNCHER_TEST="<s>[;key=value,...]"` (off-screen): sets settings (`fov=111`) and buttons (`key.A=Space`,
  `pad.Z=leftshoulder`) as the pages would, presses PLAY, Stop after <s> seconds, writes build\launcher\test.txt
  (start, exit code, settings read back). With `SR_MINIMIZED=1` (inherited by the game) and an `SR_INPUT` script
  using `M.` menu buttons it tests the F1 menu round trip (2026-11-07: fov 111 reached the game, the scripted menu
  turned the Chaos Emerald option on, the launcher read it back after Stop [confirmed]).
- Button map: `saves\controls.ini` (`key.<IN>=<SDL key name>`, `pad.<IN>=<SDL controller button>` / lefttrigger /
  righttrigger / none; IN = A B X Y Z L R START DPAD_* STICK_* C_*), read once at game start by
  input_sdl.c controls_load (log line `[input] saves/controls.ini: N entries`; unknown names logged and skipped).
  Controller sticks are not remapped; one map for all controllers; keyboard = player 1. The Controls page: click a
  box, press a key (F1/F11 not allowed) or an XInput button (Xbox-style pads via xinput1_4.dll), or pick from the
  list; clashes in red. Tested: the launcher's file read with all 32 entries [confirmed]; real key presses in a
  race not tested by us.
- Icon (2026-12-10, user's choice): `launcher/icon_256.png` + `icon_32.png`: the maintainer's handmade Riders
  Rebuilt logo (Procreate) on its blue background; pinned in the guard's OWN_ART (the old "RR" icon is in PAST_ART).
  The sidebar title is `launcher/logo.png` (the same logo without background, its faint outer glow haze removed;
  text "Sonic RIDERS" is the fallback when the file is missing). build_launcher.py packs them into an .ico. Without that file build_launcher.py falls back to tools/launcher_icon.py's gold ring.
  build_launcher.py compiles it in as resource APPICON. **Every launcher uses this art** (user, 2026-11-09): the PC
  launcher, the Switch / Android installer windows (same exe) and the Mac launcher (build_mac_launcher.py makes
  AppIcon.icns from the same two PNGs, sizes up to 256 px, into build/; gold-ring fallback likewise). Not the
  official-art SonicRidersFanIcon.png (local builds only).
- Next:
  later Switch/Android pages. Done 2026-11-07: the exe in the PC zip (make_release.py builds it from the committed
  source), cold Sandbox install through the launcher PASS (`sandbox_test.py --launcher`, SR_LAUNCHER_INSTALL).

## Installer mode (Switch, Android; 2026-11-09)

The same exe, shipped in the Switch / Android zips as `Install Sonic Riders (<Plat>).exe` (make_release.py), turns
into an installer when its file name contains "switch" or "android" (`SR_INSTALLER=switch|android` for tests).
Pages: Install + About. It asks what setup.ps1 asks and runs it unattended: `-Yes -Iso <disc> -Target switch
[-Sd <card> -CopyIso yes|no | -NoSd] -HomeIcon yes -Keys <prod.keys> | -HomeIcon no [-Icon <picture>]`, or
`-Target android -AcceptAndroidSdkLicense [-Install no] [-Icon ...]`. SD cards: drives with `atmosphere` (or a
removable drive with `switch`); prod.keys pre-filled from `%USERPROFILE%\.switch\prod.keys`. The console setup stays
as `Install Sonic Riders (<Plat>) - command line.bat` (sandbox_test.py falls back to it).
Test: `SR_INSTALLER=switch SR_LAUNCHER_INSTALL=<iso> [SR_INSTALLER_SD=<card>]` builds with the defaults, writes
launcher_test.txt and exits 0 on success; `SR_INSTALLER=... SR_LAUNCHER_SHOT=<png>` for a picture.

## Updates by themselves (2026-12-30, PC)

- `launcher.cpp auto_update_tick`: runs once when the window opens and nothing else works (game, setup, songs, Silver and Blaze). Only from a published version (`update_is_release`: not `-12-g...`, not dirty) to a newer full
  release, only with GitHub's SHA-256 (`digest` in the API's answer; checked with BCrypt, also for UPDATE NOW), not with `update_check=0` or `auto_update=0`, not under RecompLauncher.
- **A game started from its own shortcut** (the desktop one starts sonicriders.exe; `update_check.c`): found within 15 s of the start, the game freezes at that picture (`render_gl.c update_loop`: timers and sound too) and shows
  the logo with "Updating..." and a bar (`menu.cpp update_window`), while `SonicRidersLauncher.exe --auto-update --in-game` works hidden and writes `build\update\progress.txt` (count, D / I / B / Y / N, done, all) ten times
  a second: bytes of the download, then ninja's own `[n/m]`. Y: the game closes and starts its own path again; N, or 60 s without a sign: it goes on where it froze. The running exe and SDL2.dll are renamed to `.old<n>` and copied back so
  the build can replace them (`free_game_files`); the next start deletes them. Only the build missing: `--after-update --by-itself --in-game`.
- Found later: at the game's end, `--auto-update --wait <pid> --then-close`, minimized. `SR_FROM_LAUNCHER=1` (set by the launcher) or `--online`: the game leaves it alone.
- One worker per folder (`claim_work`, a named mutex). A game closed and started again during an update joins the running one (`update_running`: progress.txt younger than 5 s).
- `build\update\tried.txt`: version, time (0: its build failed, only by hand), then the starts without an end (three: a day's rest) or `x` (download failed: a day's rest).
- `build\update\previous\`: what the update replaced (`files\`), the finished game (`built\`), and the files it brought (`added.txt`). A failed build after an automatic update, or About > Go back, runs `back.ps1` with it.
- Tests: `SR_UPDATE_TESTDIR=<folder>` with a `latest.json` in GitHub's form and the zips stands for GitHub, in the game and the launcher; a file `slow` there delays the answer 20 s, `slowcopy` makes the download about 4 MB a second.
  `SR_UPDATE_PICTURES=1`: the update screen as `build/update_<n>.png`, two a second.

## Updates (2026-11-09)

`update_core.h` fetches the newest release (tag, notes as plain text, the address of this flavour's zip:
`SonicRiders-<PC|Switch|Android>-Setup-<tag>.zip`). The sidebar's gold "See what's new" opens the Update page
(P_UPDATE, listed only when there is one): notes, DOWNLOAD AND INSTALL (WinHTTP to build\update\update.zip with a
progress bar), then `build\update\apply.ps1` (written by the launcher): Expand-Archive, the running exe renamed to
`.old` (deleted at the next start), robocopy `/E /IS /IT /IM` of the zip's top folder over the root (without these
robocopy skips same-size, same-time files; /IM because newer Windows files them as "modified"; release zips carry the commit
time for the same reason, so older launchers copy everything too: bug fixed in v0.7.3), then RESTART. A PC update leaves
`build\launcher\rebuild_after_update`: the Play page offers "Rebuild now". The game's F1 > About shows the notes.
Notes view (2026-11-15): the launcher asks for the markdown (`update_fetch_info_ex(..., 1)`) and draws it itself
(`parse_notes` / `render_notes`): headings in bold gold, bullets, quotes, clickable links, pictures (`![alt](url)` and
`<img src alt>`) downloaded in parallel to %TEMP% (`update_download`, own buffer per call) and decoded on a helper
thread: WIC for JPEG/PNG, Direct2D's SVG renderer for SVG plus DirectWrite for its `<text>` (D2D skips text).
Emoji: Segoe UI Emoji merged after Segoe UI Symbol, `IMGUI_USE_WCHAR32` (emoji are above U+FFFF), drawn in one
colour (stb_truetype has no colour glyphs); variation selectors, ZWJ and skin tones are dropped (they showed as "?").
The game's F1 notes (`update_plain_text`) drop emoji, pictures, HTML tags and heading marks. Test notes from a file:
`SR_LAUNCHER_NOTES=<file.md>` with `SR_LAUNCHER_FAKE_VERSION` + `SR_LAUNCHER_PAGE=7` + `SR_LAUNCHER_SHOT` (the shot
waits for the pictures). Tested 2026-11-15: v0.8.2 notes (banner JPEG), gear chart SVG, v0.8.4 notes live.
Tests: `SR_LAUNCHER_FAKE_VERSION=v0.7.0` (pretend to be older), `SR_LAUNCHER_UPDATE_TEST=1` (press the button,
write build\update_test.txt, exit 0 when updated). 2026-11-09: PASS from an unpacked v0.7.1 PC zip and Switch zip
(as v0.7.0): real download from GitHub, exe swapped, saves kept, marker written.


## Unpacked but not installed (2026-11-19, on main, not released)

A release ZIP unzipped over an older folder replaces the sources but not `build\host-mingw\sonicriders.exe`; the old
shortcut then runs the old game. `refresh_ready()` sets `g_ready.stale` when the root's `VERSION` (first line) is not
found inside the exe (`file_contains`, 4 MB chunks); the Play page then shows "UPDATE NOT FINISHED" and the big button
is FINISH UPDATE (`start_install`). The game's `update_check.c` `check_unpacked()` does the same check against
`g_build_version` (Windows: 30 s banner + F1 > About warning). Test: write a VERSION that differs, then
`SR_LAUNCHER_UI_TEST=1 SR_LAUNCHER_SHOT=<png>`; game with `SR_MINIMIZED=1 SR_SCREENSHOT=400`.

## Eject SD card (installer, 2026-11-15, v0.8.4)

`eject_sd()` / `eject_button()` in launcher.cpp, shown on the Switch installer's DONE page when an SD card was chosen:
open `\.\X:`, FSCTL_LOCK_VOLUME (retried 20 x 0.5 s while Explorer lets go), FlushFileBuffers, FSCTL_DISMOUNT_VOLUME,
IOCTL_STORAGE_MEDIA_REMOVAL (allow), IOCTL_STORAGE_EJECT_MEDIA (Microsoft KB165721), on a worker thread. Dismounted =
safe even where the reader ignores the eject command. Tested on a USB card reader; not over hekate UMS.

## Add texture pack (2026-11-16, v0.8.6)

Mods page (and the Switch installer's "4. Texture packs (optional)"): `texpack_install` on a worker thread unpacks
.zip/.7z/.rar with `%SystemRoot%\System32\tar.exe` (libarchive; 7z read checked on this PC's bsdtar 3.8.4) into
mods\.unpacking, finds the GXEE8P folder (any depth; a 6-letter game ID folder for another game gives a plain
message), moves it to mods\<file name, ASCII, max 40>	extures, copies the pack's top-level .txt files, writes
mod.ini, then the UI thread reloads and saves mods.ini (pack on, at the bottom). setup.ps1 copies mods\ to
/switch/sonicriders/mods/ with robocopy /E (skips .unpacking) on every Switch install/update with an SD card.
Testing: `SR_LAUNCHER_ADDPACK=<archive or folder>` runs the install without a window and exits 0 on success.
