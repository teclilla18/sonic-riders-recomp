# RecompLauncher (setup/recomplauncher.json)

RecompLauncher (a catalogue and launcher for recomps) reads `recomplauncher.json` at the top of the PC, Linux and Mac zips
(`tools/make_release.py` puts it there). Its guide and schema: <https://recomplauncher.com/sdk-files/recomplauncher-agent.md>.

- **Programs:** Windows `SonicRidersLauncher.exe`, Linux and Mac `RidersRebuilt.sh`. Both take `--prepare [--iso=IMAGE]` and
  `--play`; the Windows one also `--window` (open our launcher instead: the "Play Opens" choice). Started without these,
  the launcher and the installers behave as before.
- **--prepare** asks nothing and prints `progress 0.4 text` lines; a failure ends with its reason; a wrong disc prints
  `wrong-input game <reason>`. It runs again after every update: a game that is already this version ends at once with
  `Already built`. Without `--iso` it uses the disc image kept in `baserom/` (`keeps_copy`).
- **`prepared.txt`** (in `RECOMPLAUNCHER_DATA`, else `build/`) is written when a build has finished and removed before one
  starts: the manifest's `done` file. The new program is copied under another name first, so a stopped setup never
  leaves half a program.
- **Everything stays in the game's folder** when `RECOMPLAUNCHER_DATA` is set: tools and the kept build folder go to
  `recompdata/tools` (first setup: about 3 GB with the disc link; the setup's normal place in the home folder is not used). No
  menu entry, no shortcut, no Desktop app on the Mac. The PC zip's optional `Graphics` folder is not installed then.
- **Settings** in the manifest are keys of `saves/settings.ini` with the defaults of `runtime/src/settings.c`: change both.
- **Checking:** validate against the schema (`https://recomplauncher.com/sdk-files/`, `jsonschema`), then run the setup from
  a folder with spaces, with stdout piped: the first time, again (Already built), after a VERSION change without the disc.
