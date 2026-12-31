# Release readiness checklist (community content and added characters)

One consolidated list, kept current by every agent. Policy (user, 2026-12-19): the maintainer personally handles
contributor permissions, correspondence and removal requests. Agents credit every contribution (README Credits,
CONTRIBUTING.md "Community content"), keep each one a separate removable folder with its CREDITS.txt and
origins.json, and record a NEW, concrete concern here once. Items below are not raised again in sessions, never block
development, and never change the intended distribution model; the maintainer decides what ships.


## Before every release: every device has every file (the maintainer, 2026-12-30)

1. `python tools/check_release_content.py --extras <release-extras> <folder with all downloads>`: must end with "every device has every file" for all ten downloads, the No-PC apps included.
2. The cold tests from those same zips show everything new by pictures, offline and in a room of two clean installs: gear and character lists, card, the race itself (model, sound, effects), no desync to the finish.
3. A new kind of file (a new ending, or a new folder beside running-shoes, characters, gear, voices) must be added to embed_content.py, extra_files.py and setup.ps1 together; `python tests/test_extra_files.py` compares them.
4. `python tools/content_history.py add <release-extras>` whenever a content file changed, and commit config/content_history.txt: a program updated alone (.nro, .apk) then replaces the older files next to it, and leaves a player's own. make_release.py refuses without it. An old Blaze or Silver settings file also takes both out of every room that player joins.

## Permissions and attribution (status recorded once; the maintainer resolves)

| Content | Creator / source | Credited | Status |
|---|---|---|---|
| Silver's voice, packs 01, 02, 05 | mirroredgem, Catgod13, Nia the Gormotti (GameBanana) | README, voices/Silver/CREDITS.txt | Pages list CC BY-NC-ND 4.0; permission for the conversion / trimming being confirmed by the maintainer. Ships by default (maintainer decision). |
| Silver select artwork | chellchell (DeviantArt) | README | Maintainer. |
| Blaze model | TDRR, extraction JT_0907 ([GameBanana 526765](https://gamebanana.com/mods/526765)) | README, characters/Blaze/tdrr-model/CREDITS.txt | Creator's terms: "Feel free to use and redistribute with credit." Nothing outstanding. |
| Blaze card picture | scrimblocrimbo ([DeviantArt](https://www.deviantart.com/scrimblocrimbo/art/Blaze-the-Cat---Sonic-Riders-946575464)) | README, characters/Blaze/scrimblocrimbo-card/CREDITS.txt | Outstanding: redistribution permission (no terms recorded). The source link was found by title in the artist's gallery; the shipped card is cut from the copy the maintainer supplied (original kept unchanged in `.local/character-sources/Blaze/`). |
| Game icon | cedry2kio (DeviantArt) | README | Maintainer. |
| Tails' Cyclone: model, motions, sounds (2026-12-30) | Sonic Frontiers (SEGA), from the maintainer's own copy | README, gear/Cyclone/CREDITS.txt | A SEGA game's own files, not fan-made: put to the maintainer once before v0.16.8; their decision. |
| Shadow's Dark Rider | model and riding animations DHedge; engine Cmart94 (CC BY 4.0); start / land sounds Shadow the Hedgehog (SEGA) | README, gear/Dark Rider/CREDITS.txt | Maintainer. |
| Blaze voice, 30 picked clips (maintainer, 2026-12-21) | Ariami (CrossWorlds, gamebanana 83382) 17, zhaodaniel228 (Olympics, 80950 + 80090) 11, Turkey83 (Smash Ultimate, 56779) 2 | README, voices/Blaze/CREDITS.txt | Listings show CC BY-NC-ND 4.0; permission for public in-game use unverified (maintainer). Only the picks ship (voices/Blaze/, one folder per creator); the source collection stays out of release artifacts. |

Underlying character rights belong to SEGA (README: "Sonic Riders is © SEGA"); documented once, not re-raised.

## Packaging (maintainer's release extras, `make_release.py --extras .local/release-extras`)

- `voices/Silver/` and `voices/Blaze/` (one folder per creator) and `characters/Blaze/` (`tdrr-model/`, `scrimblocrimbo-card/`, each with
  CREDITS.txt and origins.json; `character.ini`, `CREDITS.txt`, `origins.json` at the top).
- setup.ps1 (PC, Switch SD, Android phone), setup_mac.py / ios_run.py (Mac, iOS) copy `running-shoes/`, `voices/` and
  `characters/` whole. Check the zips list them.
- Removal on request: delete that contribution's subfolder and its README Credits line. Without its model a character
  is left out of the roster (logged, no hang); without its card picture it shows its base's picture and face tile.

## Technical checks before an added character ships

- [ ] Switch, Android, iOS, Mac: the game finds `characters/` in its own folder (tested on PC only).
- [ ] Online: both machines need the same added characters in the same order (roster handshake not built yet).
- [ ] Player Entry with 2+ local players on the second page.
- [ ] Blaze: her own stats / type (Amy's now; maintainer's call), her voice (silent until recordings are supplied),
      results-screen names and the minimap face (results faces done), the head during Amy's attack animation (picture still missing: Blaze computer racers ran 6 attacks with Amy's attack entry without errors; recipe in custom-characters.md), skate / bike gears (6 of 68 packs carry no board).
- [ ] Cold Windows Sandbox test from the zips (release skill), PC and Android.

- 2026-12-23: Blaze's flaming sword (characters/Blaze/item.glb, local content) is made from "Fire Swords Concept" by
  zonked, CC0 (https://opengameart.org/content/fire-swords-concept). No credit required; listed in her CREDITS.txt.
- 2026-12-22: Blaze's fire sounds (tools/zg_templates/characters/Blaze/fire-boost.wav, fire-ball.wav; tracked by the maintainer's decision, guard list OWN_SOUND) are
  cut from "Flamethrower.wav" by sidequesting, CC0 (https://freesound.org/people/sidequesting/sounds/494085/). The
  fire ball's bright heart follows the method of the core shader of "Stylized Flame FX" by Binbun3D, CC0
  (bun3d.com); no file of that pack is used. No credit required for either; both named in her CREDITS.txt.
- 2026-12-23: Blaze's Running Shoes model and card shoes are "Blaze the Cat V2" from J.C. Thornton's Sonic The Hedgehog
  Model Pack, used whole (the maintainer: free to use, and the maintainer answers for that; credited by name without a
  link in README Credits and running-shoes/CREDITS.txt). The model files are local content (characters/ is not in git).
- 2026-12-24: Blaze's phoenix model (BelBuilds) is CC BY-NC 4.0: credit is required and nothing that includes it
  may be sold or put behind a paywall (paid builds, supporter-only downloads). Fine while the project is free;
  if that ever changes, the model comes out or its creator is asked first. The maintainer knows (2026-12-23).
  Not used since later on 2026-12-24 (the maintainer prefers Norberto3D's bird, CC Attribution).
- 2026-12-23: a second Blaze model supplied for the Shoes (by Ser21) is file-for-file the same model as the V2 above
  (same mesh files, byte for byte), and its own archive names a Sonic Generations (PC) folder as its source. Not
  used: the user had already turned that figure down for its look. If either is ever wanted in a release, the
  maintainer decides with this in view; until then only the card picture's shoes come from it (local files).
- 2026-12-24: Shadow's doom wings (credited to Guilherme Navarro as supplied): the files inside carry the names a game's
  own assets have (`chr_shadow_dwing`, `Dwing1_L`, `_abd/_prm/_nrm` textures: Shadow Generations' naming). Local content
  only (not in git); the maintainer decides with this in view before a release includes them.
- 2026-12-24: the maintainer's decision: the Silver / Blaze / Shoes work of this branch goes into a release once it is
  finished (not yet). To settle per item at that point: files taken from a game disc (Blaze's Zero Gravity voice
  clips) cannot be in a public download under CLAUDE.md rule 1; the wings' file names (entry above).
- 2026-12-24: the two board models credited to CrossTheWorlds (Flame Lance, Psychic Wave; local content) carry a note inside
  that names their base: ripped by Sonic Konga from Sonic Free Riders, "Please credit if used". Game-extracted base, so the
  files stay out of git (rule 1) and whether they go into a release is the maintainer's call; both names are in the gears' CREDITS.txt.
  2026-12-25: a third board credited to CrossTheWorlds as supplied (Black Shot, for Shadow) joins them under the same
  call; its folder came without a note about its base.
- 2026-12-25: the maintainer's decision on Shadow's doom wings (entry of 2026-12-24): they ship with everything else ("everything ships and that meant wings too"); the files are in the release folder with their credit and origin files.
