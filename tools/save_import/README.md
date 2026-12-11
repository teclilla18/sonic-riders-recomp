# Save Importer

`RidersRebuilt-SaveImporter.exe` puts a Sonic Riders (USA, GXEE) save into the game's memory card,
`saves/card_a.raw` (a 59-block GameCube card image, see `runtime/src/exi.c`).

- Input: a `.gci`, a `.gcs`, or a whole memory card image (`.raw`, any size, e.g. Dolphin's); from a card every
  Sonic Riders file is taken. MaxDrive `.sav` is refused with a message.
- It replaces only the files with the same name (`SONICRIDERS_GAMEDATA_01`, `SONICRIDERS_GHOSTDATA_01`); other saves
  on the card stay. The old card is copied to `saves/card_a.before-import-<date>.raw` first. With no card yet it
  formats one exactly like the game does (flash ID 0), so the game accepts it.
- Finding the game: its own folder and the ones above, Desktop/Documents/Downloads/home folders with the usual
  names, and `<drive>:\switch\sonicriders` / `sonicriders-switch2` (SD card in the PC); otherwise a folder picker.

Build (Windows, llvm-mingw):

```
x86_64-w64-mingw32-clang -O2 -municode -mwindows -DUNICODE -D_UNICODE -include initguid.h -include knownfolders.h \
  tools/save_import/save_import.c -o RidersRebuilt-SaveImporter.exe -lcomdlg32 -lshell32 -lole32 -luuid
```

Command-line build for tests (any system; on Windows add `-DSAVE_IMPORT_CLI`):
`save_import <save> <game folder or card .raw>`.

Tested (2026-12-11, PC): a card's two Sonic Riders files into a new card, a `.gci` into a full card and into a fresh
card, all byte-identical; the game booted on the imported card loaded the same save data as on the original (444
save words compared). Not tested: the Windows dialogs by hand, a save downloaded from the internet, a Switch SD card.
