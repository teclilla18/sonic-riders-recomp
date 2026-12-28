"""Zero Gravity's own Course Select screen, for R in Track Select (runtime/src/zg_menu.c).

    python tools/zg_build_menu.py <Zero Gravity DATA folder> <mods folder>/Zero Gravity Menu

The DATA folder is what Dolphin's "Extract Entire Disc" makes (only files/Image1.cvm and Image2.cvm are read). Everything written
comes from the player's own disc and stays on the player's machine. Standard library only.

The screen is a compiled Flash-like movie (Image1.cvm MMSE.P, magic 'FGB'): pictures (tag 36), shapes already cut into triangles (2),
clips (39) whose tags each carry their frame, exported names (56), names of other clips (71). A clip's tags: 1 end of a frame, 12 a
script, 26 place, 28 remove, 43 a label. docs/notes/zg-tracks.md. The pictures are in MMSEA.P (group 0xCB3E, filename_<id>).

menu.zgm, all little endian: 'ZGM1', counts of pictures, shapes, clips, names; then each kind in turn (write_menu)."""
import array
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zg_build_characters import cvm_listing, unpack  # noqa: E402
import zg_build_track as track  # noqa: E402
import zg_scenery as scenery  # noqa: E402
from zg_voice import adx_decode  # noqa: E402

ROOTS = ("_Trackselect", "_Trackselect_free", "Announce_select", "Announce_back", "st_yajirushi", "_titlebg", "dummy")
TITLE = 1000                                         # added to the numbers of the title screen's movie (TSE.P): the ground behind the menus
STOP, GO = 1, 2


class Reader:
    def __init__(self, b, p=0):
        self.b, self.p = b, p

    def get(self, fmt):
        v = struct.unpack_from(">" + fmt, self.b, self.p)
        self.p += struct.calcsize(">" + fmt)
        return v if len(v) > 1 else v[0]

    def text(self, n):
        s = self.b[self.p:self.p + n].split(b"\0")[0].decode("latin1")
        self.p += n
        return s


def shape(r):
    number = r.get("2H")[0]
    x0, x1, y0, y1 = r.get("4i")
    fills = []
    for _ in range(r.get("I")):
        r.get("I")
        colour = r.get("I")
        r.p += 24 + 12
        fills.append((colour, r.get("2H")[0]))
        r.p += 24
    r.p += 8
    kinds = r.get("I")
    r.p += 4 * kinds
    styles, edges = r.get("2I")
    at = struct.unpack_from(">2i", r.b, r.p + 4) if styles else (0, 0)
    r.p += 32 * styles + 12 * edges
    _, plain, drawn, other = r.get("4B")
    heads = [(textured,) + r.get("2I") for textured in [0] * plain + [1] * (drawn + other)]
    parts = []
    colour, picture = fills[0] if fills else (0xFFFFFFFF, 0)
    for textured, kind, n in heads:
        v = []
        for _ in range(n):
            x, y = r.get("2f")
            own = r.get("I")
            u, w = r.get("2f") if textured else (0.0, 0.0)
            v.append((x + at[0], y + at[1], u, w, own if textured else colour))
        if kind == 5:                                # a strip
            v = [q for i in range(n - 2) for q in v[i:i + 3]]
        parts.append((picture if textured else 0, v))
    return number, ((x0, y0, x1, y1), parts)


def script(r):
    """What a script does to its own clip: (STOP, 0), (GO, label) or None. The rest talks to Zero Gravity's own program."""
    ops = []
    for _ in range(r.get("I")):
        w = r.get("I")
        op, n = w >> 24, w & 0xFFFF
        if op == 0x96:
            for _ in range(w & 0xFFFFFF):
                q = r.get("I")
                r.p += {0: q & 0xFFFF, 1: 4, 6: 8, 7: 4}.get(q >> 24, 0)
        elif op == 0x88:
            sizes = [r.get("H") for _ in range(n)]
            r.p += 2 * (n & 1) + sum(sizes)
        elif op in (0x8B, 0x8C):
            ops.append((op, r.text(n)))
            continue
        elif op == 0x9B:
            r.p += n
            count, _ = r.get("2H")
            sizes = [r.get("H") for _ in range(count)]
            r.p += 2 * (count & 1) + sum(sizes)
        elif op == 0x9F:
            r.p += 4
        elif op >= 0x80 and op not in (0x81, 0x87, 0x99, 0x9D):
            raise ValueError("script instruction %02X at %X" % (op, r.p))
        ops.append((op, w & 0xFFFFFF))
    labels = [v for op, v in ops if op == 0x8C]
    if ops and ops[-1][0] == 7:
        return STOP, 0
    return (GO, labels[-1]) if labels and len(ops) <= 8 else None


def clip(r):
    for _ in range(r.get("I")):
        r.p += 8
    number, frames, tags = r.get("2HI")
    labels, scripts, layers = {}, {}, {}
    for _ in range(tags):
        frame, tag = r.get("2I")
        if tag == 12:
            done = script(r)
            if done:
                scripts[frame] = done
        elif tag == 43:
            labels[r.text(r.get("2H")[0])] = frame
        elif tag == 28:
            layers.setdefault(r.get("2H")[1], []).append((frame, None))
        elif tag == 26:
            flags, depth, child, until = r.get("4H")
            if flags & ~0x113:
                raise ValueError("a placement with flags %X at %X" % (flags, r.p))
            if flags & 0x10:
                m = r.get("6f")
            else:
                at = r.get("I")
                m = struct.unpack_from(">6f", r.b, at) if at else None
            coloured, tint = r.get("I"), None
            if flags & 0x100:
                q = r.get("8h")
                tint = tuple(v / 256 for v in q[4:]) if coloured else (1.0,) * 4
            layers.setdefault(depth, []).append((frame, [child, until, m, tint]))
        elif tag not in (0, 1):
            raise ValueError("tag %d in a clip at %X" % (tag, r.p))
    for keys in layers.values():
        keys.sort(key=lambda k: k[0])
        before, dye, masks = None, (1.0,) * 4, (0, 0)
        for _, k in keys:                            # a move keeps what it does not say: matrix, colour, being a mask
            if k and k[2] is None:
                k[2] = before or (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
            if k and k[3] is None:
                k[3] = dye
            if k and not k[1] and masks[0] == k[0]:
                k[1] = masks[1]
            before, dye, masks = (k[2], k[3], (k[0], k[1])) if k else (None, (1.0,) * 4, (0, 0))
    return number, (max(1, frames), labels, scripts, layers)


def movie(b):
    r = Reader(b, 0x3C)
    shapes, clips, names = {}, {}, {}
    while True:
        tag = r.get("I")
        if tag == 2:
            k, v = shape(r)
            shapes[k] = v
        elif tag == 36:
            r.p += 8
        elif tag == 39:
            k, v = clip(r)
            clips[k] = v
        elif tag in (56, 71):
            r.p += 4 if tag == 56 else 16
            k, n = r.get("2H")
            name = r.text(n)
            if tag == 56:
                names[name] = k
        else:
            return shapes, clips, names


def rgba(blob, kinds=(9,)):
    """(width, height, pixels) of a picture with 16 or 256 colours of 3 + 5 bits a part."""
    g = blob.index(b"GVRT")
    kind, w, h = struct.unpack_from(">B2H", blob, g + 11)
    if kind == 6:                                    # full colour: 4 x 4 a tile, alpha and red first, then green and blue
        out, at = [None] * (w * h), g + 16
        for y in range(0, h, 4):
            for x in range(0, w, 4):
                for i in range(16):
                    a, red = blob[at + 2 * i], blob[at + 2 * i + 1]
                    out[(y + i // 4) * w + x + i % 4] = bytes((red, blob[at + 32 + 2 * i], blob[at + 33 + 2 * i], a))
                at += 64
        return w, h, b"".join(out)
    if kind not in kinds:
        raise ValueError("a menu picture of kind %d" % kind)
    colours = []
    for v in struct.unpack_from(">%dH" % (256 if kind == 9 else 16), blob, g + 16):
        colours.append(bytes(((v >> 10 & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v & 31) * 255 // 31, 255)) if v & 0x8000 else
                       bytes(((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12 & 7) * 255 // 7)))
    if kind == 8:                                    # two points a byte, 8 x 8 a tile
        out, at = [None] * (w * h), g + 16 + 32
        for y in range(0, h, 8):
            for x in range(0, w, 8):
                for row in range(8):
                    for col in range(8):
                        v = blob[at + 4 * row + col // 2]
                        out[(y + row) * w + x + col] = colours[v & 15 if col & 1 else v >> 4]
                at += 32
        return w, h, b"".join(out)
    out, at = [None] * (w * h), g + 16 + 512
    for y in range(0, h, 4):
        for x in range(0, w, 8):
            for row in range(4):
                for col in range(8):
                    out[(y + row) * w + x + col] = colours[blob[at + 8 * row + col]]
            at += 32
    return w, h, b"".join(out)


TEXTS = list(range(144, 160)) + [83]                 # FNTEMN.P: what the sixteen courses are like; "Choose a course ..."


def lines(font, width=720):
    """The TEXTS in the menu's own letters, each in up to two lines: [(width, height, how much of each point is covered)]."""
    sizes, sheet, table = font
    count = struct.unpack_from(">I", sizes, 16)[0]
    per_row, step, high = (struct.unpack_from(">H", sizes, k)[0] for k in (34, 42, 38))
    letters = {}
    for i in range(count):
        before, wide, after, sign, number = struct.unpack_from(">3i2H", sizes, 56 + 16 * i)
        letters[number] = chr(sign), before, wide, after
    w, _, px = rgba(scenery.pictures(sheet)[0][1], (8, 9))
    n = struct.unpack_from(">I", table, 16)[0]
    at = struct.unpack_from(">%dI" % n, table, 20) + (len(table),)
    out = []
    for t in TEXTS:
        words, word = [], []
        for p in range(at[t], min(at[t + 1], len(table) - 3), 4):
            what, number = struct.unpack_from(">2H", table, p)
            if what or letters.get(number, " ")[0] == " ":       # a new line or a space
                if word:
                    words.append(word)
                word = []
                if what == 0x0100 and not number:
                    break
            else:
                word.append(number)
        space = sum(next(q for q in letters.values() if q[0] == " ")[1:])

        def long(word):
            return sum(sum(letters[q][1:]) for q in word)
        rows, x = [[]], 0
        for word in words + ([] if not word else [word]):
            if x and x + long(word) > width and len(rows) < 2:
                rows.append([])
                x = 0
            rows[-1].append((x, word))
            x += long(word) + space
        wide = max(x + long(word) for row in rows for x, word in row) + 2
        cover = bytearray(wide * step * len(rows))
        for y, row in enumerate(rows):
            for x, word in row:
                for q in word:
                    _, before, own, after = letters[q]
                    x += before
                    sx, sy = q % per_row * step, q // per_row * step
                    for j in range(high):
                        for i in range(own):
                            cover[(y * step + j) * wide + x + i] = px[((sy + j) * w + sx + i) * 4 + 3]
                    x += own + after
        out.append((wide, step * len(rows), bytes(cover)))
    return out


def add_ground(shapes, clips, names, pictures, title, art):
    """The blueprint behind Zero Gravity's menus: clip _titlebg of the title screen's movie, its numbers out of the way."""
    more, played, called = title
    for k, (box, parts) in more.items():
        shapes[k + TITLE] = box, [(p + TITLE if p else p, v) for p, v in parts]
    for k, (frames, labels, scripts, layers) in played.items():
        clips[k + TITLE] = frames, labels, scripts, {d: [(f, key and [key[0] + TITLE] + list(key[1:])) for f, key in keys]
                                                     for d, keys in layers.items()}
    names["_titlebg"] = called["_titlebg"] + TITLE
    pictures.update({k + TITLE: q for k, q in art.items()})


def write_menu(shapes, clips, names, pictures, texts):
    rules = names["Announce_rule02"]                  # the hint for Zero Gravity's rule settings: Riders keeps its own
    for _, _, _, layers in clips.values():
        for depth in [d for d, keys in layers.items() if any(k and k[0] == rules for _, k in keys)]:
            del layers[depth]
    want = [names[n] for n in ROOTS]
    for k in range(1, 17):
        want += [names["st_img_%dst" % k], names["img_%dst_01" % k]]
    seen = set()
    while want:
        k = want.pop()
        if k in seen:
            continue
        seen.add(k)
        if k in clips:
            want += [key[0] for keys in clips[k][3].values() for _, key in keys if key]
    used = sorted({p for k in seen if k in shapes for p, _ in shapes[k][1] if p})
    keep = {n: k for n, k in names.items() if k in seen}
    out = bytearray(b"ZGM1" + struct.pack("<4I", len(used), sum(k in shapes for k in seen), sum(k in clips for k in seen), len(keep)))
    for p in used:
        w, h, px = rgba(pictures[p])
        out += struct.pack("<2I", w, h) + px
    for k in sorted(seen):
        if k in shapes:
            box, parts = shapes[k]
            out += struct.pack("<I4fI", k, *box, len(parts))
            for p, v in parts:
                out += struct.pack("<iI", used.index(p) if p else -1, len(v))
                for x, y, u, w, c in v:              # ARGB -> bytes R G B A
                    out += struct.pack("<4f4B", x, y, u, w, c >> 16 & 255, c >> 8 & 255, c & 255, c >> 24)
    for k in sorted(seen):
        if k in clips:
            frames, labels, scripts, layers = clips[k]
            out += struct.pack("<5I", k, frames, len(labels), len(scripts), len(layers))
            for n, f in labels.items():
                out += struct.pack("<24sI", n.encode()[:23], f)
            for f, (what, to) in sorted(scripts.items()):
                out += struct.pack("<3I", f, STOP if what == GO and to not in labels else what, labels.get(to, 0) if what == GO else 0)
            for depth, keys in sorted(layers.items()):
                out += struct.pack("<2I", depth, len(keys))
                for f, key in keys:
                    child, until, m, tint = key or (0xFFFF, 0, (0.0,) * 6, (0.0,) * 4)
                    out += struct.pack("<2H2H10f", f, child, until, 0, *m, *tint)
    for n, k in sorted(keep.items()):
        out += struct.pack("<28sI", n.encode()[:27], k)
    out += struct.pack("<I", len(texts))
    for w, h, cover in texts:
        out += struct.pack("<2I", w, h) + cover + bytes(-len(cover) % 4)
    return bytes(out)


def wave(song):
    """A song (ADX) as a WAV of 32000 Hz with its sides, to the end of its loop."""
    rate, ch, pcm = adx_decode(song)
    start = struct.unpack_from(">H", song, 2)[0]
    if start > 0x30 and struct.unpack_from(">I", song, 0x18)[0] == 1:
        pcm = pcm[:struct.unpack_from(">I", song, 0x24)[0] * ch]
    out, frames = array.array("h"), len(pcm) // ch
    for i in range(int(frames * 32000 / rate) - 2):
        at = i * rate / 32000
        k = int(at)
        for c in range(ch):
            a, b = pcm[k * ch + c], pcm[(k + 1) * ch + c]
            out.append(int(a + (b - a) * (at - k)))
    if sys.byteorder == "big":
        out.byteswap()
    data = out.tobytes()
    return (b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, ch, 32000, 64000 * ch, 2 * ch, 16) +
            b"data" + struct.pack("<I", len(data)) + data)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    data, folder = sys.argv[1:]
    cvm = os.path.join(data, "files", "Image1.cvm")
    where = cvm_listing(cvm)

    def packed(name):
        with open(cvm, "rb") as f:
            f.seek(where[name][0])
            return track.zg_groups(unpack(f.read(where[name][1])))
    shapes, clips, names = movie(packed("MMSE.P")[0xCB43][0])
    pictures = {int(n.split(b"_")[1]): q for n, q in scenery.pictures(packed("MMSEA.P")[0xCB3E][0])}
    art = scenery.pictures(next(iter(packed("TSEA.P").values()))[0])
    add_ground(shapes, clips, names, pictures, movie(packed("TSE.P")[0xCB4D][0]), {int(n.split(b"_")[1]): q for n, q in art})
    os.makedirs(folder, exist_ok=True)
    menu = write_menu(shapes, clips, names, pictures, lines(packed("FNTEMN.P")[0xC36E]))
    with open(os.path.join(folder, "menu.zgm"), "wb") as f:
        f.write(menu)
    song = track.song_file(data, "B10_SELECT.ADX")
    if song:
        with open(os.path.join(folder, "menu.wav"), "wb") as f:
            f.write(wave(song))
    with open(os.path.join(folder, "mod.ini"), "w", encoding="utf-8", newline="\n") as f:
        f.write("[mod]\nname = Zero Gravity Menu\ntype = other\ngame = GXEE8P\n")
    print("%d shapes and %d clips read, %.1f MB written" % (len(shapes), len(clips), len(menu) / 1e6))


if __name__ == "__main__":
    main()
