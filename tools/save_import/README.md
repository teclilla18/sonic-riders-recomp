# Save Importer

`RidersRebuilt-SaveImporter.exe` (Windows) puts a Sonic Riders (USA, GXEE) save into the game's memory card,
`saves/card_a.raw` (a 59-block GameCube card image, see `runtime/src/exi.c`). It ships as its own zip on the release
page (user, 2026-12-11), built by `tools/make_save_importer.py`.

- `save_import.c` / `.h`: the card logic. Input: a `.gci`, a `.gcs`, or a whole memory card image (`.raw`, any size,
  e.g. Dolphin's); from a card every Sonic Riders file is taken. MaxDrive `.sav` is refused with a message. Only the
  files with the same name (`SONICRIDERS_GAMEDATA_01`, `SONICRIDERS_GHOSTDATA_01`) are replaced; other saves stay.
  The old card is copied to `saves/card_a.before-import-<date>.raw` first. With no card yet it formats one exactly
  like the game does (flash ID 0), so the game accepts it. `find_folders`: the program's own folder and the ones
  above, Desktop/Documents/Downloads/home folders with the usual names, `<drive>:\switch\sonicriders` and
  `sonicriders-switch2` (SD card in the PC).
- `importer_ui.cpp`: the window, in the website's style (gh-pages `assets/css/site.css` colours, cut-corner panels,
  slanted buttons; Dear ImGui + Direct3D 11 like the launcher). Pick or drop the save, pick the place, "Put the save
  in". Embedded: the website's fonts (SIL Open Font License, licences in `fonts/`; the build fetches the font files
  from the Google Fonts repository and checks their SHA-256, since the repo keeps no binary files) and
  `launcher/logo.png`.
- Test hooks: `RidersRebuilt-SaveImporter.exe [save] [game folder]`; `SI_SHOT=<png>` draws hidden, saves the picture
  and exits; `SI_NOFIND=1` skips the search; `SI_CLICK=1` presses "Put the save in".
- Command-line build for tests (any system; on Windows add `-DSAVE_IMPORT_CLI -include initguid.h -include
  knownfolders.h ... -lshell32 -lole32 -luuid`): `save_import <save> <game folder or card .raw>`.

Build: `py -3 tools/make_save_importer.py --version <v> [--llvm-mingw <dir>] [--imgui <dir>]`.

Tested (2026-12-11, PC): a card's two Sonic Riders files into a new card, a `.gci` into a full card and into a fresh
card, all byte-identical; the game booted on the imported card loaded the same save data as on the original (444
save words compared, control without the save differs); the window's own import (SI_CLICK) gave the same card; the
four screens checked in pictures. Not tested: clicking through the window by hand, a save downloaded from the
internet, a Switch SD card, other screen scales.
