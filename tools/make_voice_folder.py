#!/usr/bin/env python3
"""Build a character's runtime voice folder (voices/<Name>/, read by runtime/src/voice_bank.c) from an origin record.

    py -3 -I tools/make_voice_folder.py <origins.json> <bank root> <out dir>

origins.json: {"character": ..., "packs": {id: {creator, title, link, actor, game}}, "clips": [{event, file, cue,
audio_pack, label_pack, gain_db, ...}]}; each clip's "file" is relative to <bank root>.

Output: the original WAV files (copied byte for byte, never re-encoded), voice.ini (event = file, gain dB) and
CREDITS.txt. Files carry their source pack in the name and voice.ini groups lines by pack, so one contribution can be
removed by deleting its files and its block. Events come from the audition folder names; an event with no clips is
simply absent (silent in game).
"""
import json
import os
import shutil
import sys

EVENTS = {  # audition folder -> runtime event (voice_bank.c)
    "01 character select": "select", "02 start dash": "start", "03 boost": "boost", "04 trick": "trick",
    "05 jump and exertion": "jump", "06 attack": "attack", "07 damage": "damage", "08 victory": "victory",
    "09 other places": "place", "10 defeat": "defeat",
}

NOTICE = ("Riders Rebuilt respects community creators and original rights holders. If your work is featured in this "
          "project and you would like it removed, replaced, or its attribution corrected, please contact "
          "ridersplusgame@gmail.com. We will address your request promptly.")


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    origins, root, out = sys.argv[1:]
    data = json.load(open(origins, encoding="utf-8"))
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(out)
    by_pack = {}
    for c in data["clips"]:
        event = EVENTS.get(c["event"])
        if not event:
            raise SystemExit("unknown event: " + c["event"])
        src = os.path.join(root, c["file"])
        name = "%s-%s-%s_%s-%dk.wav" % (c["audio_pack"], event, c["label_pack"], c["cue"].replace(" ", "_"),
                                        round(c["sample_rate"] / 1000))
        if os.path.exists(os.path.join(out, name)):
            raise SystemExit("two clips would share the file name " + name)
        shutil.copyfile(src, os.path.join(out, name))
        by_pack.setdefault(c["audio_pack"], []).append((event, name, c))
    lines = ["# %s voice (voice_bank.c). One block per source pack: delete a block and its files to remove that"
             % data["character"], "# contribution. event = file, gain in dB (levelled to the quietest pick)."]
    credits = ["%s voice clips: sources and credits" % data["character"], ""]
    for pack in sorted(by_pack):
        p = data["packs"][pack]
        lines += ["", "# --- %s: %s by %s (%s)" % (pack, p["title"], p["creator"], p["link"])]
        for event, name, c in sorted(by_pack[pack], key=lambda t: t[:2]):
            lines.append("%s = %s, %.1f" % (event, name, c.get("gain_db", 0.0)))
        credits += ["%s  %s" % (pack, p["title"]),
                    "    Creator: %s   Source: %s" % (p["creator"], p["link"]),
                    "    Game: %s   Voice actor: %s" % (p["game"], p["actor"]),
                    "    Files: " + ", ".join(n for _, n, _ in sorted(by_pack[pack], key=lambda t: t[:2])), ""]
    credits += [NOTICE, ""]
    open(os.path.join(out, "voice.ini"), "w", encoding="utf-8", newline="\n").write("\n".join(lines) + "\n")
    open(os.path.join(out, "CREDITS.txt"), "w", encoding="utf-8", newline="\n").write("\n".join(credits))
    print("%s: %d clips from %d packs -> %s" % (data["character"], len(data["clips"]), len(by_pack), out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
