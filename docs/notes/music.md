# Custom music (music.c, music_convert.c, the Music pages)

Branch `claude/custom-music` (2026-12-10, from `claude/sonic-shoes-anim`), not merged, not released. Players add
their own songs; none are shipped. The first version was `claude/music-loader` (2026-11-20, old base): its code was
ported as fresh commits, that branch is never merged.

## Layout and behaviour

- `mods/<pack>/music/<category>/<songs>`. Categories (19): the 16 stages (a folder named by number 1-16, by stage
  name, or both: `01 Metal City`) and three menus: `Title screen`, `Main menu`, `Results`. Formats: `.adx`, `.mp3`,
  `.ogg`, `.flac`, `.wav`. A mod with only a `music/` folder counts as a mod (mods.c `is_mod_dir`).
- `mods/My Music` is the player's own pack: the PC launcher and the Android screen copy songs into it; on devices
  without the launcher the game makes its empty category folders and a `How to add songs.txt` (music.c
  `music_make_folders`; Windows only with `SR_MUSIC_FOLDERS=1`).
- A pack's defaults: `music.ini` in a category folder: `shuffle = on|off`, `original = off|rare|normal|often`,
  `play = original|<file>`, `<file> = off|rare|normal|often`.
- The player's choices: `music.ini` next to `settings.ini` (`saves/` on PC, the game folder on consoles), sections
  `[Metal City]`, keys `shuffle`, `original`, `play` (shuffle off: `original` or `<pack>/<file>`), `<pack>/<file>`.
  Written by the launcher page and the in-game page, read after the packs.
- Defaults: stages shuffle on, original Rare; menus shuffle off (one song), original Normal. A menu's first added
  song becomes its `play` song.
- Pick order (music.c `pick_for`): stages only, d-pad held by player 1 (song 1-4, see below) > shuffle off: the `play`
  song > weighted shuffle that never repeats the last song (everything Off: the original). A song that can't be
  converted falls back to the original and is set to Off.
- Chances shown on both pages (`music_chance`, launcher `music_chances`): because a song never plays twice in a
  row, song i's long-run share is w_i (T - w_i) / sum_j w_j (T - w_j), T = all weights. (The design mockup showed
  w_i / T; with weights 1,0,3,1,2 that is 14/0/43/14/29 %, the real shares are 18/0/35/18/29 %.) [confirmed: 100,000
  simulated picks in the game (`SR_MUSIC_SIM`) and in the launcher (`SR_LAUNCHER_MUSIC_SIM`) match to 0.6 points, 0
  repeats]
- **Off in online sessions and replays** (`SR_NET`, `SR_REPLAY` set: music.c `disabled`): no slots, no picks, the
  disc's own files. Lockstep needs the same bytes on every machine; the first branch desynced at stage load when
  host and joiner shuffled different songs (2026-11-20). The in-game page says so (`music_off_reason`). A later
  version could let the host's choice play for everyone only if every player has the same file.
- Volume: custom songs are served to the game's own ADX player, so the Sound page's Music volume applies as for the
  game's music (nothing extra in ax.c).

## How it hooks the game

- Stage songs: 8 files, `S1.ADX`-`S8.ADX`; stage *k* and *k+8* share `S<k>` [confirmed on PC and Switch 1,
  2026-11-20]. Menu songs found with `SR_DVDLOG=1` on a scripted PC route (2026-12-10): **`S24.ADX` starts at the
  title screen, `S20.ADX` at the main menu and keeps playing through the menus and character select (one song, so
  "Character select" cannot be its own category), `S30.ADX` about two seconds after the finish line (rank and save
  message; about 14 s in the test route before the next race's song)**; `S32.ADX` is the final-lap jingle (not a
  category). [confirmed: custom songs in all three were picked and read at those points on PC]
- `mods.c` turns each such file into a **music slot** (`music_slot_for`, `music_vfile`): FST size = its largest song
  (48 MB while a song is not converted yet; reads past the served file return zeros). `mods_read` calls
  `music_pick(slot)` when a read starts at offset 0 after another slot or a 2 s gap (a loop back to the start while
  streaming keeps the song). Slots 1-8 = stages, 9-11 = the menus.
- Current stage: u32 at REL bss + 0x17928, 1-16. D-pad: player 1 controller struct `0x801AF9F0` + 0x8 (held); the
  highest of bits 0x80/0x40/0x20/0x10 picks song 1-4, 0x01 the original. Which physical direction is which: not
  noted yet. Menus ignore the d-pad (it moves the cursor there).

## Conversion (music_convert.c)

- dr_mp3 / dr_flac / dr_wav / stb_vorbis -> stereo -> 48 kHz -> ADX v3 (the layout of the game's `S1.ADX`), whole-song
  loop or the OGG's LOOPSTART/LOOPLENGTH/LOOPEND. Cached as `<category folder>/.converted/<file>.<size>.v2.adx`.
- Loop start must be on a disc sector (2026-12-10 fix): the game's player restarts a loop at the sector holding the
  loop's first frame and takes its first byte as the frame (stock `S1.ADX`: loop start byte 0xB9800). A loop from byte
  0x334 played ~1 s of the second pass, then silence. The converter puts up to 0.34 s of silence in front so the loop
  start lands on a sector; old copies (`.adx` without `v2`) are deleted. Test: `SR_DVDLOG=1`, a 12 s song, reads
  restart at +1000 every 12 s for a whole race [confirmed on PC by the read log, not by ear].
- The PC launcher builds the same file (`-DMUSIC_STANDALONE`, tools/build_launcher.py) and converts on a
  background thread when songs are added or found unconverted, so the game has nothing left to do. Without the
  launcher the game converts a song the first time it is picked (during loading). Switch conversion time: not measured.
- File names: the game opens files with the C library (system code page on Windows), so the launcher and the Android
  screen replace characters outside plain ASCII with `_` when they copy a song. Songs copied by hand with other
  letters in their names may not open on Windows.

## PC launcher: Custom Music page (launcher.cpp `page_music`)

Drawn by hand to match the approved mockup (https://claude.ai/artifact/Xd8GembqJmoXYtM55yVLER): header and search,
left list (stages, menus, coloured tiles, song counts, shuffle mark), the chosen category's card (Shuffle every
race, Try 5 races, one row per song with listen button, tag, Off / Rare / Normal / Often or Use this / Playing, the
drop zone and Add songs), and "What plays next" (chance bar, list, five sample races). The page hides the banner
and scales with the window: the design is 1040 units wide and a unit is never under 1.2 pixels (user, 2026-12-10:
the first size "looks too small"), so the launcher window opens at 1520 x 880 and cannot be made narrower than
that (no sideways scroll bar, ever). Only on a screen narrower than that does "What plays next" go under the songs.
The stage list and the middle column scroll up and down when they need to, and the wheel wraps around after a
short rest at the edge (bottom to top, top to bottom), as Up / Down do in the in-game menu. Long names end in "..."
and move slowly to their end and back while the mouse is on the song's row. Differences from the mockup, on purpose: no "PC launcher / In
game" switch (it was a mockup control), real chances (see above), three menu categories instead of four, no
EXAMPLE rows. Extras: right-click a song of My Music to remove it or open its folder; listen works for every added
song (decoded on a thread, played with waveOut; ADX through a small decoder), not for the game's own song.
- Tests: `SR_LAUNCHER_PAGE=5 SR_LAUNCHER_SHOT=<png>` with `SR_LAUNCHER_MUSIC_CAT=<1-19>`, `SR_LAUNCHER_MUSIC_ADD=
  <file>;<file>` (as a drop), `SR_LAUNCHER_MUSIC_SET="<entry>=<0-3>,shuffle=<0|1>,play=<entry>"`,
  `SR_LAUNCHER_MUSIC_PLAY=<entry>` (silent), `SR_LAUNCHER_MUSIC_SIM=<races>` (writes `<png>.sim.txt`).

## In-game Music page (menu.cpp `tab_music`, page 10, on Home under Sound)

The panel's row style: the list of stages and menus that have songs ("4 songs, shuffle >"), then one of them:
Shuffle every race, and per song a row that steps Off / Rare / Normal / Often with its chance (shuffle off: a
choice list with the original). Changes are saved at once and apply the next time that music starts. Shows why
custom music is off in online sessions. Tests: `SR_TEST_MENU=10`, `SR_TEST_MUSIC=<category>[:step]`.

## Without a PC (design, 2026-12-10)

The same in-game page everywhere; what differs is how songs get onto the device.
- **Android (both apps)**: the game's folder (`Android/data/<package>/files/mods`) cannot be reached by phone file
  managers on current Android, so the app has its own screen, `MusicActivity.java`: the list of stages and menus,
  **Add songs** (Android's file picker, several files at once, copied into `mods/My Music/music/<category>/`),
  Remove per song. Opened from the in-game Music page (row "Add songs", `platform_open_music` ->
  `SonicRidersActivity.openMusic`) and from the No-PC app's start screen (button "Custom Music" in SetupActivity).
  New songs are found at the next start of the game (the virtual disc is built at start-up), and the game converts
  each the first time it plays.
- **Switch and Switch 2**: no file picker exists, so the route is the SD card: the game makes
  `mods/My Music/music/<category>/` with a short `How to add songs.txt` the first time it runs; the player copies
  songs into a stage's folder (card reader, or FTP / MTP homebrew) and starts the game. Choosing is on the in-game
  page. The Switch setup tool on the PC could later offer the launcher's page for the SD card (not built).
- **Linux / Steam Deck**: as the Switch (folders made by the game, file manager to copy).
- Not built yet: adding songs while the game runs (needs slots of a fixed size and a rescan), a listen button in
  game, the No-PC app's newest line (`claude/nopc-shoes`) has to take `MusicActivity` and the SetupActivity button
  when it is merged with this branch.

## Open

- Tests and what was not tested: docs/HISTORY.md 2026-12-10. The Android screen compiles into the PC-assisted app;
  nothing was run on a phone or a console from this branch.
- Naming the d-pad directions; Switch conversion time for MP3; the host's song for everyone online; now-playing
  toast, loudness matching (plan `.local/plans/2026-11-29-music-and-poll.md`, local).
