#!/usr/bin/env python3
"""Refuse anything game-derived or private in git (used by the pre-commit hook and GitHub Actions).

  check_no_game_data.py            every tracked file (the working tree's index)
  check_no_game_data.py --staged   the files staged for commit (tools/git-hooks/pre-commit)
  check_no_game_data.py --history  every file version in every commit reachable from any ref

This repository holds only our own source, docs and tooling. Refused:
  - game-data / build directories (baserom/, build/, gen/, asm/, ...) and file types (disc images,
    DOL/REL, ADX/SFD/AFS, objects, NRO/NSO/NSP, APK/AAB/.so/.dex, shader binaries (dksh, SPIR-V), signing keystores, keys, saves, logs, screenshots);
  - files over 512 KB, binary files (NUL bytes);
  - the game's own files by hash (ISO, main.dol, _Main.rel, SonicR.str);
  - disassembly (decomp-toolkit asm lines) and recompiled C (the recompiler's per-instruction lines);
  - secrets written as key = hex, and personal home-folder paths.
Exit status 1 and one line per problem when something is refused.
"""
import hashlib
import os
import re
import subprocess
import sys

MAX_BYTES = 512 * 1024
DIRS = ("baserom/", "orig/", "game/", "build/", "asm/", "gen/", "extracted/", "saves/", "assets_out/",
        ".gradle/", "android/app/build/")
EXTS = (".iso", ".gcm", ".rvz", ".ciso", ".gcz", ".wbfs", ".tgc", ".dol", ".rel", ".str", ".plf", ".elf",
        ".map", ".adx", ".sfd", ".afs", ".bnr", ".thp", ".s", ".o", ".obj", ".a", ".lib", ".exe", ".dll",
        ".nro", ".nso", ".nsp", ".nca", ".xci", ".npdm", ".nacp", ".dksh", ".bin", ".keys", ".raw", ".gci",
        ".sav", ".log", ".bmp", ".tga", ".wav", ".dtm", ".dat", ".ipa",  # .ipa: the iOS app (recompiled code)
        # Android build products: they hold recompiled game code (or signing keys) and are built locally
        ".apk", ".aab", ".apks", ".idsig", ".so", ".dex", ".spv", ".keystore", ".jks")
# SHA-1 of the user's disc image and the files on it (Redump GXEE8P rev 0); never committable
GAME_SHA1 = {
    "ce0cecf57034bef8bab7d6f588ce92c85a849613": "the disc image",
    "e90a13504974b917a675d59f07014e0e817c5e5d": "main.dol",
    "1607fbb1ccabf116642c3c59ee9b21c304a1db26": "_Main.rel",
    "caf827eb8c510744c0825304f68ae89250bb11a3": "SonicR.str",
}
# patterns are built from pieces so this file does not match itself
ASM_LINE = re.compile(r"^/\* [0-9A-F]{8} [0-9A-F]{8}  ([0-9A-F]{2} ){4}\*/", re.M)          # dtk asm
RECOMP_LINE = re.compile(r"/\* 8[0-9A-F]{7}: [0-9A-F]{8} \*/")                                  # recompiled C
SECRET = re.compile(r"(?i)\b[a-z0-9_]*(?:" + "key" + r"|kek)[a-z0-9_]*\s*=\s*[0-9a-f]{32}\b")
HOME_PATH = re.compile(r"(?i)(?:[a-z]:[\\/]" + "users" + r"[\\/][^\\/\s]+|/c/" + "users" + r"/[^/\s]+|/home/[^/\s]+)")
# placeholders allowed in docs
HOME_OK = re.compile(r"(?i)(users[\\/](?:<[^>]+>|(?:you|name|username|me|public)\b)|/home/(?:<|(?:you|user|runner)\b))")


# The one exception to "no binary files" (the user's OK, 2026-11-03): the touch-control pictures, the
# maintainer's own art (not from the game), exactly these files with exactly this content. A new or changed
# picture is refused until its SHA-1 is put here. The temporary art notices are also listed by exact hash.
OWN_ART = {
    "asset_explorer/art/icon_16.png": "3ccdb6deaf30870be9a9f27821dadbe8760d4cc0",  # Asset Explorer: the app's logo, supplied by the maintainer (2026-12-29)
    "asset_explorer/art/icon_32.png": "f99692019d773223d5c176752c41984a0a88d6d9",  # Asset Explorer: the app's logo, supplied by the maintainer (2026-12-29)
    "asset_explorer/art/icon_48.png": "42283741aa8ae11abf06545a3994ac8fca80d104",  # Asset Explorer: the app's logo, supplied by the maintainer (2026-12-29)
    "asset_explorer/art/icon_256.png": "15a029b61e38c3c2f3e7430d23128a4873b1bfda",  # Asset Explorer: the app's logo, supplied by the maintainer (2026-12-29)
    "asset_explorer/art/logo.png": "097351ab4d009ae69d6ec579f1057aa809e9356f",  # Asset Explorer: the app's logo, supplied by the maintainer (2026-12-29)
    "docs/images/v0.16.0/achievements.jpg": "bdfa3bf3a8e117ffb7e5e6d77b308cc34b6e0466",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.16.0/black-shots.jpg": "bf5a459662f7d047b2de137fe49921856ab87936",  # v0.16.0: test pictures of Shadow's two added boards (cards + riding), approved by the maintainer 2026-12-26
    "docs/images/v0.16.0/blaze.jpg": "f24235f35ed3a69f57454ce7330e85b111603490",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.16.0/boost-bar.jpg": "053e796344406ee692fd55010fb259714a82d359",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.16.0/doom-wings.jpg": "f5b0953cd620a92747397a497319474fe7516adb",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.16.0/phoenix.jpg": "b0a0d7d8b859736cfb1b39077d9efb69c9b3eb3d",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.16.0/rail-boost.jpg": "5504a0674db709111330aa161755a6a533ba7765",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.16.0/silver.jpg": "3854f252f5a387e68b42d1723cf9318691d6edac",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.16.0/turbulence-y.jpg": "38592761c6bc3158f2723c7e09f68a62a6740ee4",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.16.0/two-new-racers.jpg": "947af05ef6b5bf462508494a4c8bd662da990469",  # v0.16.0: a frame of the maintainer's own "What's New" video (their recording and titles), offered by them for the changelog (2026-12-25)
    "docs/images/v0.14.0/shadow-the-hedgehog.jpg": "6152ad3eeff668721812ff3b4ac252efe2b89cae",  # v0.14.0 hero and strip made from the maintainer's own screenshots (2026-12-10), supplied for the release page
    "docs/images/v0.14.0/shoes-and-boosts.jpg": "3393bc4616e7ae1c09d573234418f93dd0aab848",  # v0.14.0 picture row made from the maintainer's own gameplay screenshots
    "docs/images/v0.15.0/ipad-touch-pad.jpg": "025a75c7c71d67d93c4933ed5f1016cb724218de",  # v0.15.0: the maintainer's own iPad running the port (Metal City attract demo with the on-screen GameCube pad), user approved 2026-12-18
    "docs/images/v0.15.0/collage.jpg": "ca282108df908048d432db69414c894f9930f448",  # v0.15.0 collage made from the maintainer's project's own PC captures (8-player race, Player Entry, track vote, start charge, cloud sky), user approved 2026-12-18
    "docs/images/v0.15.1/extra-details.jpg": "8f4641b5f40f8819199f2c2ed579772d6b9054b0",  # v0.15.1: the maintainer's own PC capture (Night Chase, Extra details: wet reflective floor), approved by the user for the changelog
    "docs/images/v0.14.0/menu-and-music.jpg": "c326e00cccaba7a25662d307a1f6d954a7a877b7",  # v0.14.0: the maintainer's screenshots of the new menu and the launcher's Custom Music page (song name replaced by a neutral one)
    "docs/images/v0.13.5/super-shadow-toggle.jpg": "5ff73c078b875a31bf2876631c7ccbc6c09f7e30",  # Maintainer overlay screenshot (Gameplay tab, Shadow underlined), requested for the v0.13.5 notes 2026-12-07
    "docs/images/v0.13.5/shoes-and-shadow-labeled.jpg": "6e89f5efce94ec7d9128510a04e8a2f062ac649c",  # v0.13.0 collage (maintainer screenshots) with labels, approved for v0.13.5
    "docs/images/v0.13.0/shoes-and-shadow.jpg": "1bc83ae14a7b61495234763f7413852fe4cc6eeb",  # Maintainer's own gameplay screenshots, collage approved for v0.13.0
    "docs/images/v0.11.0/riders-online-crossplay.jpg": "5396d6ed51e5203ba9f9e6511807f8559c1f8ab7",  # Maintainer's Canva artwork (v0.11.0 Riders Online Crossplay release banner), supplied 2026-12-01
    "docs/images/v0.10.0/online-crossplay.jpg": "f129cedbdcb85a73034e8369a40d640181d00cb0",  # Maintainer's Canva artwork (v0.10.0 Online Crossplay) using their gameplay capture
    "docs/images/v0.9.0/riders-rebuilt-overview.jpg": "367159e2206ec59ffcba9181a18b0c29b865df58",  # Maintainer's Canva artwork using their gameplay capture
    "docs/images/switch2-alpha3-banner.jpg": "ccbd00b191343185ca1d6a2145c82a1ebd9fe09d",  # Maintainer-approved Switch 2 composite with blue background
    "docs/images/v0.8.2/rainbow-rush.jpg": "4ef97573b2fd22e9a5ad24c321dfa982fdda91bd",  # Lanmana artwork supplied and approved by the maintainer for v0.8.2
    "docs/images/sonic-riders-readme.jpg": "f073efe44153a731bc96f6f1f4a3473180487f2c",  # SEGA promotional artwork supplied by the maintainer for the README
    # User-requested documentation: reviewed current installer UI, privacy masks and vector annotations.
    "docs/images/installation/switch-completion.png": "1cb4e8d8313b987baf8fdc731e780fd6b4de6dc0",
    "docs/images/installation/switch-installer.png": "76fe8771aefad69448b6c98767a9e02cb566a664",
    "docs/images/installation/switch-options.png": "d3f833422dd4516892cf3c3d6f0081adcc328ad3",
    "docs/images/installation/switch-select-card.png": "11edb8b1b22b4918e675a8ab53135bda53652b70",
    "docs/images/installation/switch-select-disc.png": "61022475a40e09d810c6109c18162d854e26b1c4",
    "docs/images/installation/switch2-completion.png": "7df010349711695f3d83e43102044fe16a16c4dd",
    "docs/images/installation/switch2-installer.png": "248bd149a28d6219df463c49de49ee75c5f59065",
    "docs/images/installation/switch2-options.png": "38d20665c4661e4bf94671f9de4b58b0d6d2df55",
    "docs/images/installation/switch2-select-card.png": "3415e8d035862c907f3cdeefe8bd3dbe7e84a600",
    "docs/images/installation/switch2-select-disc.png": "eff37dd176652aa70c7c8977d04d0e95f70abfcb",
    "docs/images/switch2-alpha1-banner.jpg": "50f383f932945e183f8a2ab34c8d84d9083e9887",  # Temporary commissioned-art notice
    "docs/images/switch2-poster.jpg": "ccbd00b191343185ca1d6a2145c82a1ebd9fe09d",  # Maintainer-approved Switch 2 composite with blue background
    "docs/images/riders-plus/riders-plus-banner.jpg": "065f4b4a5abb043bf441df1faba65dddb3d70d26",  # the maintainer's handmade Riders Rebuilt logo (Procreate, 2026-12-08)
    "docs/images/v0.9.0/super-sonic-banner.jpg": "79a2665eb5b64fbce7f0c94920175405cf4e656e",  # Temporary commissioned-art notice
    "launcher/banner.jpg": "a1d51fb7890668be5dfd126311b946aec8744339",  # the original banner again: official-style art, not AI (user, 2026-11-26)
    # README comparison screenshots, original vs this port (the user's OK, 2026-11-11): exactly these four
    "docs/images/compare/original-1.jpg": "4bd5401024ca6f240715dc878434d6d298f59421",
    "docs/images/compare/recomp-1.jpg": "0c6a55e5adb65b61a34af262b847ada0e7df3a8e",
    "docs/images/compare/original-2.jpg": "12b047881bffee3a6474c4d276a37ad03c827d6b",
    "docs/images/compare/recomp-2.jpg": "fcd82ec1a09589caf26a55fcaf501e0f7bd4cdde",
    "docs/images/settings-display.jpg": "c02503fd7d6f88b77049d5b695505cab0fc6bb7b",  # settings menu screenshot for the v0.8.0 notes (the user's OK, 2026-11-11)
    # v0.8.2 release notes (the user's OK, 2026-11-14): the user's ChatGPT banners and a PC race screenshot pair
    "docs/images/v0.8.2/riders-plus-banner.jpg": "50f383f932945e183f8a2ab34c8d84d9083e9887",  # Temporary commissioned-art notice
    "docs/images/issues/mp-level-hud.jpg": "e8d45030f746c1ce4f90e66e622662965dd961e0",  # issue: split-screen HUD stays Lv 3 (user, 2026-11-16)
    "docs/images/v0.8.2/online-coming-soon.jpg": "e4710f7b6b9a3e3f14b827d7dc1e8db5dfa89aac",  # Temporary commissioned-art notice
    "docs/images/v0.8.2/riders-plus-lv5.jpg": "334b4f1100ec2981fd006e6ea71ffbc81046e2e1",
    # README Riders Rebuilt section (the user's OK, 2026-11-16): the user's recorded PC race, replayed at 21:9
    "docs/images/riders-plus/lv4-level-up.jpg": "49e32a6731443637290c05c66091ecf539dfbbd5",
    "docs/images/riders-plus/lv5-level-up.jpg": "e943e0f254e90fc9076ac0dedd5fbbde8db8b0c1",
    "docs/images/riders-plus/gold-capsule-298.jpg": "785f018329aae3140b9fa36fadfc437808b482fb",
    "docs/images/riders-plus/lv5-boost.jpg": "56cefaa56117aa79fc437d676cc7f10fe9287daa",
    "docs/images/riders-plus/trick-rank-ss.jpg": "d8d432b8da8a8a35b25ecaf7131ad59e8620f533",
    "docs/images/riders-plus/tunnel-294.jpg": "8ac53a61c267a2e2cbb103b35d38f4c7b229803d",
    "launcher/icon_256.png": "c8bac521a6eb2731b692121dfe2969232bb87092",  # the maintainer's handmade Riders Rebuilt logo (Procreate, 2026-12-08)
    "launcher/icon_32.png": "45c0804c28c078d7b787cb3706a0741e9a669b80",  # the maintainer's handmade Riders Rebuilt logo (Procreate, 2026-12-08)
    "launcher/logo.png": "5c3997ef9559cab47a5f2314ac6955657f2d68b2",  # the maintainer's handmade Riders Rebuilt logo (Procreate, 2026-12-08)
    "setup/icon.png": "b84f997daba5df2563d0c3526cf633aa87151ebf",  # game icon: cedry2kio's fan-made icon (user's OK, 2026-11-10; README credits)
    "setup/icon_256.jpg": "4ab58b2f4da4418a9febadea57937eae7f2da5a6",  # the same, 256 x 256 for the Switch NRO
    # "Sonic Riders Online" icon (the maintainer's picture, user's OK 2026-11-26): Online NRO + HOME-screen icon
    "setup/icon_online.png": "2c16680f0209e6aca912c08385f90e3d2a0185e8",
    "setup/icon_online_256.jpg": "1ebc5b526fa80f5ff89c32174ed03e16f651a9cb",
    "android/touch_icons/boost_b.png": "e91d748d8a99c76b0aad985ea40ae1437c10e982",
    "android/touch_icons/drift_r.png": "45e1558994abaad8f85966ad7c8ff32ee5cde5ac",
    "android/touch_icons/jump_a.png": "d1ff0d81d64478b89993997059c635d42cd3c331",
    "android/touch_icons/stick_base.png": "7279efbd5b60980cf5af16cb5a1c6666f34a1455",
    "android/touch_icons/stick_knob.png": "181e6e6f4882716c1c743ee5fdd85286224dd6dc",
    "android/touch_icons/tornado_lr.png": "5ab1c2552a4a15757d974abf7aa8e87226a2b441",
    "android/touch_icons/switch_x.png": "b4d3ab24e0c559fc80689a2885d5d0720056d5fb",  # the maintainer's X button (2026-12-17)

    "android/touch_icons/switch_y.png": "9939bc546298b15648a66aab86f7bc2989f26abc",  # the maintainer's Y, L, R, Z (2026-12-18)

    "android/touch_icons/shoulder_l.png": "4500ccccd0835ae6ec520ec3a99ab941692761d0",

    "android/touch_icons/shoulder_r.png": "d9743cb61b25db09a3da4eb4a50c7975287c1e13",

    "android/touch_icons/trigger_z.png": "fcfdcf14ec097c55f6d1fe65ab1f35f0c3bb67f7",
}


# Earlier versions of approved pictures, accepted only by --history (they sit in old commits; GitHub Actions scans
# every version ever committed). Fan art the project uses with credit (README credits): the banner (public fan art,
# the user's choice, 2026-11-07) and cedry2kio's game icon (the user's OK, 2026-11-10); and the maintainer's own
# touch-control art. Committing any of these again as a new file is still refused unless it is in OWN_ART.
PAST_ART = {
    "docs/images/switch2-alpha3-banner.jpg": {"3bc7fa019646a0f6b0ad97200748e7a830820fbb"},
    "docs/images/switch2-poster.jpg": {"1b3ad238b2a0864f3b838fbde681415262cc5d47", "557fff627f1130606981565212eb3223e3e86544"},
    "docs/images/installation/switch-installer.png": {"c99dbc9b73cd2eff24ca90320837d46c7323a15d"},
    "docs/images/installation/switch-completion.png": {"117e009d71e381fddb4c4cb6332ece8c87c3f63d"},
    "docs/images/installation/switch2-installer.png": {"2d0427e65a7c73bfdd9d84250ac27995cd60bf60"},
    "docs/images/installation/switch2-completion.png": {"871abff16aa48ed974e3197b4ff43e4ed9fcfb43"},
    "docs/images/riders-plus/riders-plus-banner.jpg": {"db92bc23219a1cc21e32f950d26c205b56a49c11", "7fa3b8313fe95d24cd5c040a76954685fef24315"},
    "docs/images/v0.9.0/super-sonic-banner.jpg": {"66e4eda38e8f110669f51927ebde8a326b82d195"},
    "docs/images/v0.8.2/riders-plus-banner.jpg": {"74a6b9d10125473c5be6130b8520b29aabc5c750"},
    "docs/images/v0.8.2/online-coming-soon.jpg": {"2d581b0f9a375a972d77d26a7d870cfeade37af2"},
    "docs/images/switch2-alpha1-banner.jpg": {"b4be7ce0f7e34e3b56735283781a58c775fc5161"},
    "launcher/icon_256.png": {"f9b393122164043da06b4002970f1a78aee9d7af", "80541e60eb82d9440c001da3bc4c7240bda2b111", "aaf442318fc0c29a1f378ef7650db4a6fa47ded8"},
    "launcher/icon_32.png": {"086786f3ba04dfc99c50e9956dd6614db8327640", "24e3018e7e6651be4cbba8228f81364bf9d0a70e", "1ab1e760b6743d71eb7b37359346e99703ab4242"},
    "docs/images/banner.jpg": {"54c9de3ff1b1c31237fc9649449e1f4bdfae4f9b", "4c0e681fef3ff69d583129825b1023f00a86f0c5"},  # removed from README 2026-11-19
    "launcher/banner.jpg": {"0c0d252792e9f873acabec1def46d38675b10f8f"},  # the 2026-11-25 placeholder notice
    "setup/icon.png": {"b84f997daba5df2563d0c3526cf633aa87151ebf", "b42362f551138986cd53dda64721510c101a80e2"},
    "setup/icon_256.jpg": {"4ab58b2f4da4418a9febadea57937eae7f2da5a6", "849b075587a60443ed7ac41ab4cbf3f61736b4a0"},
    "android/touch_icons/stick_knob.png": {"0c95f1650e2502ae0522a3da1351c9961b19b472"},
}


# One third-party source file is larger than MAX_BYTES: the public-domain FLAC decoder used by the song converter
# (runtime/src/music_convert.c; github.com/mackron/dr_libs v0.13.5, see runtime/src/third_party/README.md). Only this
# exact content is let through, and only for the size rule: every other check still runs on it. The user allowed
# the decoder on 2026-11-20 (then by raising MAX_BYTES to 1 MB on the music branch; this is narrower).
BIG_SOURCE = {"runtime/src/third_party/dr_flac.h": {"272d110d41977fbda711512da916c91a2094abb9",    # as stored (LF)
                                                     "025caf9e45afdf6ac8daaeeb7495e6c0520d3db7"}}   # a Windows checkout (CRLF)


# Two sound effects that are not from the game (the user's decision, 2026-12-22: "everything on the repo"): cut from
# "Flamethrower.wav" by sidequesting, CC0 (https://freesound.org/people/sidequesting/sounds/494085/). Exactly these
# files with exactly this content; any other .wav is still refused.
OWN_SOUND = {
    "tools/zg_templates/characters/Blaze/fire-ball.wav": "6b2932bc54bd6cb0eee21472451197d05559457a",
    "tools/zg_templates/characters/Blaze/fire-boost.wav": "5c9f814feb630547d04c4bbac50baa0879b34989",
}

def check(path, data, past=False):
    if OWN_SOUND.get(path) == hashlib.sha1(data).hexdigest() and data[:4] == b"RIFF" and len(data) <= MAX_BYTES:
        return []
    if past and hashlib.sha1(data).hexdigest() in PAST_ART.get(path, ()) and (data[:8] == b"\x89PNG\r\n\x1a\n" or data[:3] == b"\xff\xd8\xff") and len(data) <= MAX_BYTES:
        return []
    if OWN_ART.get(path) == hashlib.sha1(data).hexdigest() and (data[:8] == b"\x89PNG\r\n\x1a\n" or data[:3] == b"\xff\xd8\xff") and len(data) <= MAX_BYTES:
        return []
    problems = []
    low = path.lower()
    for d in DIRS:
        if low.startswith(d) or ("/" + d) in low:
            problems.append("game-data/build directory")
            break
    for e in EXTS:
        if low.endswith(e):
            problems.append("forbidden file type (%s)" % e)
            break
    sha = hashlib.sha1(data).hexdigest()
    if len(data) > MAX_BYTES and sha not in BIG_SOURCE.get(path, ()):
        problems.append("%d bytes > %d (possible game data)" % (len(data), MAX_BYTES))
    if sha in GAME_SHA1:
        problems.append("this is %s" % GAME_SHA1[sha])
    if b"\0" in data:
        problems.append("binary file")
        return problems
    text = data.decode("utf-8", "replace")
    if len(ASM_LINE.findall(text)) > 5:
        problems.append("contains disassembly")
    if len(RECOMP_LINE.findall(text)) > 20:
        problems.append("contains recompiled game code")
    if SECRET.search(text):
        problems.append("contains a key = hex secret")
    for m in HOME_PATH.finditer(text):
        if not HOME_OK.search(m.group(0)):
            problems.append("contains a personal path (%s)" % m.group(0))
            break
    return problems


def read_file(path):
    with open(path, "rb") as f:
        return f.read()


def git(*args):
    return subprocess.run(("git",) + args, capture_output=True, check=True).stdout


def main():
    # a refused path with letters the console can't show must not crash the check (and so pass it)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace")
    mode = sys.argv[1] if len(sys.argv) > 1 else "--tree"
    bad = 0
    if mode == "--staged":
        names = git("diff", "--cached", "--name-only", "--diff-filter=ACMR", "-z").decode().split("\0")
        items = [(n, lambda n=n: git("show", ":" + n)) for n in names if n]
    elif mode == "--history":
        seen = set()
        items = []
        for line in git("rev-list", "--all", "--objects").decode().splitlines():
            parts = line.split(" ", 1)
            if len(parts) != 2 or parts[0] in seen:
                continue
            seen.add(parts[0])
            if git("cat-file", "-t", parts[0]).strip() != b"blob":
                continue
            items.append((parts[1], lambda o=parts[0]: git("cat-file", "blob", o)))
    else:
        names = git("ls-files", "-z").decode().split("\0")
        items = [(n, lambda n=n: read_file(n)) for n in names if n and os.path.isfile(n)]
    for name, get in items:
        if name.replace("\\", "/") == "tools/check_no_game_data.py":
            continue
        for p in check(name, get(), past=(mode == "--history")):
            print("refused: %s: %s" % (name, p))
            bad += 1
    if bad:
        print("check_no_game_data: %d problem(s). Game data, builds, keys, logs and personal paths never go in git." % bad)
        return 1
    print("check_no_game_data: %d file(s) checked, nothing game-derived or private found" % len(items))
    return 0


if __name__ == "__main__":
    sys.exit(main())
