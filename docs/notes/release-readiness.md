# Release readiness checklist (community content and added characters)

One consolidated list, kept current by every agent. Policy (user, 2026-12-19): the maintainer personally handles
contributor permissions, correspondence and removal requests. Agents credit every contribution (README Credits,
CONTRIBUTING.md "Community content"), keep each one a separate removable folder with its CREDITS.txt and
origins.json, and record a NEW, concrete concern here once. Items below are not raised again in sessions, never block
development, and never change the intended distribution model; the maintainer decides what ships.

## Permissions and attribution (status recorded once; the maintainer resolves)

| Content | Creator / source | Credited | Status |
|---|---|---|---|
| Silver's voice, packs 01, 02, 05 | mirroredgem, Catgod13, Nia the Gormotti (GameBanana) | README, voices/Silver/CREDITS.txt | Pages list CC BY-NC-ND 4.0; permission for the conversion / trimming being confirmed by the maintainer. Ships by default (maintainer decision). |
| Silver select artwork | chellchell (DeviantArt) | README | Maintainer. |
| Blaze model | TDRR, extraction JT_0907 ([GameBanana 526765](https://gamebanana.com/mods/526765)) | README, characters/Blaze/tdrr-model/CREDITS.txt | Creator's terms: "Feel free to use and redistribute with credit." Nothing outstanding. |
| Blaze card picture | scrimblocrimbo ([DeviantArt](https://www.deviantart.com/scrimblocrimbo/art/Blaze-the-Cat---Sonic-Riders-946575464)) | README, characters/Blaze/scrimblocrimbo-card/CREDITS.txt | Outstanding: redistribution permission (no terms recorded). The source link was found by title in the artist's gallery; the shipped card is cut from the copy the maintainer supplied (original kept unchanged in `.local/character-sources/Blaze/`). |
| Game icon | cedry2kio (DeviantArt) | README | Maintainer. |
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
