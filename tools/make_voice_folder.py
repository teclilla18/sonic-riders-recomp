#!/usr/bin/env python3
"""Build a character's runtime voice folder (voices/<Name>/, read by runtime/src/voice_bank.c) from an origin record.

    py -3 -I tools/make_voice_folder.py <origins.json> <bank root> <out dir> [--exclude <pack id>]...

origins.json: {"character": ..., "packs": {id: {creator, title, link, actor, game}}, "clips": [{event, file, cue,
audio_pack, label_pack, gain_db, ...}]}; each clip's "file" is relative to <bank root>.

Output, one subfolder per source contribution (e.g. voices/Silver/p01-mirroredgem/): its original WAV files (copied
byte for byte, never re-encoded), its voice.ini (event = file, gain dB), CREDITS.txt and origins.json (that
contribution's records). The top folder holds CREDITS.txt and origins.json for everything shipped.

Removing a contribution (a removal request): run again with --exclude <pack id> (or delete its subfolder and run
again without its pack in origins.json). The game reads every subfolder's voice.ini, so nothing else changes; an
event left without clips is silent (an added character never falls back to another character's voice).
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


def slug(text):
    return "".join(ch.lower() if ch.isalnum() else "-" for ch in text).strip("-").replace("--", "-")


def write(path, text):
    open(path, "w", encoding="utf-8", newline="\n").write(text)


def main():
    args = sys.argv[1:]
    exclude = set()
    while "--exclude" in args:
        i = args.index("--exclude")
        exclude.add(args[i + 1])
        del args[i:i + 2]
    if len(args) != 3:
        print(__doc__)
        return 2
    origins, root, out = args
    data = json.load(open(origins, encoding="utf-8"))
    unknown = exclude - set(data["packs"])
    if unknown:
        raise SystemExit("--exclude: no such pack " + ", ".join(sorted(unknown)))
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(out)
    by_pack = {}
    for c in data["clips"]:
        if c["audio_pack"] in exclude:
            continue
        event = EVENTS.get(c["event"])
        if not event:
            raise SystemExit("unknown event: " + c["event"])
        name = "%s-%s-%s_%s-%dk.wav" % (c["audio_pack"], event, c["label_pack"], c["cue"].replace(" ", "_"),
                                        round(c["sample_rate"] / 1000))
        by_pack.setdefault(c["audio_pack"], []).append((event, name, c))
    credits = ["%s voice clips: sources and credits" % data["character"], "",
               "One folder per contribution; each holds its clips, voice.ini, CREDITS.txt and origins.json.", ""]
    shipped = []
    for pack in sorted(by_pack):
        p = data["packs"][pack]
        sub = "%s-%s" % (pack, slug(p["creator"]))
        os.makedirs(os.path.join(out, sub))
        clips = sorted(by_pack[pack], key=lambda t: t[:2])
        lines = ["# %s voice, %s: %s by %s (%s)" % (data["character"], pack, p["title"], p["creator"], p["link"]),
                 "# event = file, gain in dB (levelled to the quietest pick). Delete this folder to remove it.", ""]
        for event, name, c in clips:
            dest = os.path.join(out, sub, name)
            if os.path.exists(dest):
                raise SystemExit("two clips would share the file name " + name)
            shutil.copyfile(os.path.join(root, c["file"]), dest)
            lines.append("%s = %s, %.1f" % (event, name, c.get("gain_db", 0.0)))
            shipped.append(c)
        entry = ["%s  %s" % (pack, p["title"]),
                 "    Creator: %s   Source: %s" % (p["creator"], p["link"]),
                 "    Game: %s   Voice actor: %s" % (p["game"], p["actor"]),
                 "    Folder: %s   Files: %s" % (sub, ", ".join(n for _, n, _ in clips)), ""]
        credits += entry
        write(os.path.join(out, sub, "voice.ini"), "\n".join(lines) + "\n")
        write(os.path.join(out, sub, "CREDITS.txt"), "\n".join(entry + [NOTICE, ""]))
        write(os.path.join(out, sub, "origins.json"), json.dumps(
            {"character": data["character"], "packs": {pack: p}, "clips": [c for _, _, c in clips]}, indent=1) + "\n")
    credits += [NOTICE, ""]
    write(os.path.join(out, "CREDITS.txt"), "\n".join(credits))
    write(os.path.join(out, "origins.json"), json.dumps(
        {"character": data["character"], "packs": {k: data["packs"][k] for k in sorted(by_pack)}, "clips": shipped},
        indent=1) + "\n")
    print("%s: %d clips from %d packs -> %s%s" % (data["character"], len(shipped), len(by_pack), out,
                                                  " (excluded %s)" % ", ".join(sorted(exclude)) if exclude else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
