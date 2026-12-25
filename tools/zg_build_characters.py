#!/usr/bin/env python3
"""Build Silver's and Blaze's models and clips from the player's own Sonic Riders: Zero Gravity files.

    python tools/zg_build_characters.py <Zero Gravity DATA folder> <output folder> --ninja2glb <ninja2glb exe>

<Zero Gravity DATA folder>: what Dolphin's "Extract Entire Disc" (or DolphinTool extract) makes from the player's
disc: it holds files/Image1.cvm, Image2.cvm, Image3.cvm. Nothing is changed there.

Writes, per character, <output>/characters/<Name>/character.glb (the body with every clip of its eight motion
sets as a named animation: "<set> <slot> - <Name>" for its own clips, "<set> <slot> - Shared" for the common ones)
and <output>/gear/<Gear>/gear.glb (its board). Everything written comes from the player's disc: it stays on their
machine and never goes into this repository or a release. Standard library only.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

CHARACTERS = [  # name, body pack, motion-table suffix, gear pack, gear name, base racer's file letter, sets left out,
    # the base's attack props that become a ball of fire and a blade of fire (() = none; None = the base's riding
    # sets as they are)
    ("Silver", "CIDEF_1V.P", "SLV", "G_SLV.P", "Psychic Wave", "D", (0, 26), (), ()),
    ("Blaze", "CBDEF_1V.P", "BLZ", "G_BLZ.P", "Flame Lance", "W", (0, 29), ("bomb.gvr", "renchi.gvr", ("wav_eff_en_00.gvr", "wav_eff_en_01.gvr"), ("wav_fire_00.gvr", "wav_fire_01.gvr")), "S"),
]
# the walk-up before the countdown: its own from Zero Gravity with its board and on its Running Shoes (the maintainer's
# pick, 2026-12-24); on skates and bikes, which Zero Gravity has no walk-up for, that of the racer with this file letter
OTHER_START = {"Blaze": "A"}
# The body on the game's own skeleton (zg_refit_racer.refit), per character:
SHOES_ON_TOES = {"Silver"}        # big stiff shoes: they follow the base's toe bones (its stance on its toes dug them into the floor)
# the base racer's attack effects in the character's own colour (texture names in the base's riding sets, colour)
ATTACK_TINT = {"Silver": (("sha_pera_back", "sha_pera_front", "sha_lv3_1", "sha_lv3_2", "nuc_atkeff_Lv3"), (0.15, 0.95, 1.0))}
# its own voice on the Zero Gravity disc: the tag of its spoken lines, its bank of race sounds ("" = none taken).
# Written to voices/<Name>/p06-zero-gravity/ with the voice.ini of tools/zg_templates; only the clips that ini names stay.
VOICES = {"Silver": ("E_sv", ""), "Blaze": ("E_bl", "E41")}
# its marker on the course map: Zero Gravity's own, a cell of the 128 x 128 sheet of head shapes in G2DE.P (the pack's
# second texture; cells 32 wide, 25.6 high): (left, top, right, bottom) of the cell. Written as characters/<Name>/
# map-icon.png (character.ini map_icon; the game shows it 18 x 18).
MAP_ICONS = {"Silver": (1, 76, 31, 101), "Blaze": (92, 50, 126, 76)}
TAIL_DROOP = {"Blaze": (54, 50)}  # (tail root joint, degrees down): straight back it ran through the board she carries
SETS = ("BD", "SK", "BK", "AR", "SF", "WH", "SW", "WK")
CVM_BASE = 0x1800  # a .cvm is this header followed by a plain ISO9660 image


def cvm_listing(path):
    """{upper-case name: (offset, size)} of one .cvm."""
    out = {}
    with open(path, "rb") as f:
        f.seek(CVM_BASE + 16 * 2048)
        pvd = f.read(2048)
        if pvd[1:6] != b"CD001":
            raise ValueError("%s is not a Zero Gravity .cvm" % path)
        todo = [(struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0])]
        while todo:
            lba, size = todo.pop()
            f.seek(CVM_BASE + lba * 2048)
            d = f.read(size)
            i = 0
            while i < len(d):
                n = d[i]
                if not n:
                    i = (i // 2048 + 1) * 2048
                    continue
                elba, esize = struct.unpack_from("<I", d, i + 2)[0], struct.unpack_from("<I", d, i + 10)[0]
                name = d[i + 33:i + 33 + d[i + 32]]
                if name not in (b"\x00", b"\x01"):
                    if d[i + 25] & 2:
                        todo.append((elba, esize))
                    else:
                        out[name.decode("latin1").split(";")[0].upper()] = (CVM_BASE + elba * 2048, esize)
                i += n
    return out


def unpack(d):
    """Zero Gravity 'OOCH' (and Riders 80000001) files: bits, most significant first: 0 + 8 bits = a literal byte,
    1 + 8 bits distance + 8 bits length = a copy from that far back."""
    if d[:4] == b"OOCH":
        size, c = struct.unpack_from(">I", d, 12)[0], d[0x800:]
    elif d[:4] == b"\x80\x00\x00\x01":
        size, c = struct.unpack_from(">I", d, 4)[0], d[0x20:]
    else:
        return d
    out = bytearray()
    acc = nb = i = 0
    while len(out) < size:
        while nb < 17 and i < len(c):
            acc = (acc << 8) | c[i]
            i += 1
            nb += 8
        if nb < 9:
            break
        if (acc >> (nb - 1)) & 1:
            if nb < 17:
                break
            v = (acc >> (nb - 17)) & 0xFFFF
            nb -= 17
            off, n = v >> 8, v & 0xFF
            if not off or off > len(out):
                raise ValueError("damaged compressed file")
            if off >= n:
                out += out[-off:len(out) - off + n]
            else:
                for _ in range(n):
                    out.append(out[-off])
        else:
            out.append((acc >> (nb - 9)) & 0xFF)
            nb -= 9
        acc &= (1 << nb) - 1
    return bytes(out)


def carve_model(pack, index, folder):
    """Write the index-th Ninja model of an unpacked pack as model.gno with its textures into `folder`."""
    textures = []
    for m in re.finditer(b"GCIX", pack):
        p = m.start()
        if pack[p + 16:p + 20] == b"GVRT":
            textures.append(pack[p:p + 24 + struct.unpack_from("<I", pack, p + 20)[0]])
    p = seen = used = 0
    while True:
        p = pack.find(b"NGIF", p)
        if p < 0:
            raise ValueError("model %d not found in the pack" % index)
        q, names, has_object = p, [], False
        while q + 8 <= len(pack) and pack[q:q + 1] == b"N" and pack[q:q + 4].isalnum():
            tag, size = pack[q:q + 4], struct.unpack_from("<I", pack, q + 4)[0]
            if tag == b"NGTL":
                names = [x.decode("latin1") for x in re.findall(rb"[\x20-\x7e]{3,40}\.gvr", pack[q:q + 8 + size], re.I)]
            has_object |= tag == b"NGOB"
            q += 8 + size
            if tag in (b"NEND", b"NGND"):
                break
        if has_object:
            if seen == index:
                os.makedirs(folder, exist_ok=True)
                with open(os.path.join(folder, "model.gno"), "wb") as f:
                    f.write(pack[p:q])
                for k, name in enumerate(names):
                    if used + k < len(textures):
                        with open(os.path.join(folder, name), "wb") as f:
                            f.write(textures[used + k])
                return
            seen += 1
            used += len(names)
        p = max(q, p + 4)


def write_clips(table, set_name, who, folder):
    """One .gnm per filled slot of a motion table (count, total size, offsets; each slot a complete motion)."""
    count, total = struct.unpack_from(">II", table, 0)
    offsets = [struct.unpack_from(">I", table, 8 + 4 * s)[0] for s in range(count)]
    ends = sorted(set(o for o in offsets if o) | {min(total, len(table))})
    n = 0
    for slot, off in enumerate(offsets):
        if not off or table[off:off + 4] != b"NGIF":
            continue
        end = next(e for e in ends if e > off)
        with open(os.path.join(folder, "%s %02d - %s.gnm" % (set_name, slot, who)), "wb") as f:
            f.write(table[off:end])
        n += 1
    return n


def riders_file(iso, name):
    """One file of a GameCube disc image (the player's own Sonic Riders)."""
    with open(iso, "rb") as f:
        f.seek(0x424)
        fst_off, fst_size = struct.unpack(">II", f.read(8))
        f.seek(fst_off)
        d = f.read(fst_size)
        n = struct.unpack_from(">I", d, 8)[0]
        for i in range(1, n):
            w, off, size = struct.unpack_from(">III", d, i * 12)
            s = n * 12 + (w & 0xFFFFFF)
            if not w >> 24 and d[s:d.index(b"\0", s)].decode("latin1").upper() == name.upper():
                f.seek(off)
                return f.read(size)
    sys.exit("ERROR %s is not on this Sonic Riders disc image" % name)


def gvr_index8(blob):
    """An 8-bit indexed GVR texture with its own RGB5A3 palette -> (width, height, rows of RGBA bytes)."""
    g = blob.find(b"GVRT")
    if g < 0 or blob[g + 11] != 9 or blob[g + 10] >> 4 != 2:
        raise ValueError("not an indexed texture with an RGB5A3 palette")
    w, h = struct.unpack_from(">HH", blob, g + 12)
    o = g + 16
    pal = []
    for i in range(256):
        v = struct.unpack_from(">H", blob, o + 2 * i)[0]
        if v & 0x8000:
            pal.append(((v >> 10 & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v & 31) * 255 // 31, 255))
        else:
            pal.append(((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12 & 7) * 255 // 7))
    o += 512
    rows = [bytearray(4 * w) for _ in range(h)]
    for by in range(0, h, 4):       # 8 x 4 tiles
        for bx in range(0, w, 8):
            for y in range(4):
                for x in range(8):
                    if bx + x < w and by + y < h:
                        rows[by + y][4 * (bx + x):4 * (bx + x) + 4] = bytes(pal[blob[o]])
                    o += 1
    return w, h, rows


def write_png(path, w, h, rows):
    import zlib

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    raw = b"".join(b"\0" + bytes(r) for r in rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def zg_map_icon(a, name, read):
    """characters/<Name>/map-icon.png: the character's marker on Zero Gravity's course map, cut from its sheet.
    Left alone where the player already has that file."""
    dst = os.path.join(a.out, "characters", name, "map-icon.png")
    if name not in MAP_ICONS or os.path.isfile(dst):
        return
    pack = read("G2DE.P")
    textures = [m.start() for m in re.finditer(b"GCIX", pack) if pack[m.start() + 16:m.start() + 20] == b"GVRT"]
    p = textures[1]
    w, h, rows = gvr_index8(pack[p:p + 24 + struct.unpack_from("<I", pack, p + 20)[0]])
    if (w, h) != (128, 128):
        raise ValueError("the sheet of markers is not where it was expected")
    x0, y0, x1, y1 = MAP_ICONS[name]
    cell = [r[4 * x0:4 * x1] for r in rows[y0:y1]]
    # trimmed to what is drawn
    used_rows = [k for k, r in enumerate(cell) if any(r[3::4])]
    used_cols = [x for x in range(x1 - x0) if any(r[4 * x + 3] for r in cell)]
    if not used_rows or not used_cols:
        raise ValueError("the marker's cell is empty")
    cell = [r[4 * used_cols[0]:4 * (used_cols[-1] + 1)] for r in cell[used_rows[0]:used_rows[-1] + 1]]
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    write_png(dst, used_cols[-1] + 1 - used_cols[0], len(cell), cell)
    print("  %s: its course-map marker from this disc" % name, flush=True)


def zg_voice_folder(a, name):
    """voices/<Name>/p06-zero-gravity/: the character's own clips from this disc, as its template voice.ini picks them.
    Left alone where the player already has that folder's voice.ini."""
    if name not in VOICES or not a.templates:
        return
    sub = os.path.join("voices", name, "p06-zero-gravity")
    src, dst = os.path.join(a.templates, sub), os.path.join(a.out, sub)
    if not os.path.isfile(os.path.join(src, "voice.ini")) or os.path.isfile(os.path.join(dst, "voice.ini")):
        return
    tag, bank = VOICES[name]
    # the disc as Dolphin unpacks it (DATA/files/) or the bare .cvm files in one folder (the launcher reads just those)
    files = os.path.join(a.data, "files") if os.path.isdir(os.path.join(a.data, "files")) else a.data
    work = tempfile.mkdtemp(prefix="zgvoice-")
    try:
        subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "zg_voice.py"),
                        files, work, "--banks=" + (bank or "NONE"), "--spoken=" + tag], check=True)
        wanted = set()
        for line in open(os.path.join(src, "voice.ini"), encoding="utf-8", errors="replace"):
            if "=" in line and line.strip()[:1] not in ";#":
                wanted.add(line.split("=", 1)[1].split(",")[0].strip())
        missing = [w for w in sorted(wanted) if not os.path.isfile(os.path.join(work, w))]
        if missing:
            raise RuntimeError("not on the disc: " + ", ".join(missing))
        os.makedirs(dst, exist_ok=True)
        for w in sorted(wanted):
            shutil.copyfile(os.path.join(work, w), os.path.join(dst, w))
        for fn in os.listdir(src):
            shutil.copyfile(os.path.join(src, fn), os.path.join(dst, fn))
        print("  %s: %d voice clips of its own from this disc" % (name, len(wanted)), flush=True)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("data", help="the Zero Gravity DATA folder (holds files/Image1.cvm ...)")
    ap.add_argument("out", help="where characters/ and gear/ are written")
    ap.add_argument("--ninja2glb", default="", help="the ninja2glb program (tools/ninja2glb)")
    ap.add_argument("--only", help="build just this character (Silver or Blaze)")
    ap.add_argument("--templates", help="a folder with characters/<Name>/ and gear/<Gear>/ settings files "
                                        "(tools/zg_templates): copied where the output has none yet")
    ap.add_argument("--voices-only", action="store_true", help="only the extras: voices/<Name>/p06-zero-gravity and the map markers")
    ap.add_argument("--keep-gear", action="store_true", help="leave a gear.glb that is already there alone")
    ap.add_argument("--riders", help="the player's own Sonic Riders disc image (.iso): each body is also re-fitted onto "
                                     "its base racer's skeleton as a native racer pack, characters/<Name>/body.pack "
                                     "(tools/zg_refit_racer.py), which the game draws and animates itself")
    a = ap.parse_args()
    files_dir = os.path.join(a.data, "files") if os.path.isdir(os.path.join(a.data, "files")) else a.data
    index = {}
    for n in (1, 2, 3):
        path = os.path.join(files_dir, "Image%d.cvm" % n)
        if not os.path.isfile(path):
            sys.exit("ERROR %s is missing: this is not a Zero Gravity DATA folder" % path)
        for name, where in cvm_listing(path).items():
            index[name] = (path, where)

    def read(name):
        if name.upper() not in index:
            sys.exit("ERROR %s is not on this disc (North American Zero Gravity, RS9E8P, is needed)" % name)
        path, (off, size) = index[name.upper()]
        with open(path, "rb") as f:
            f.seek(off)
            return unpack(f.read(size))

    todo = [c for c in CHARACTERS if not a.only or c[0].lower() == a.only.lower()]
    for step, (name, body, suffix, gear_pack, gear_name, base_letter, left_out, fire_attack, shoes_base) in enumerate(todo, 1):
        print("STEP %d/%d %s" % (step, len(todo), name), flush=True)
        try:
            zg_voice_folder(a, name)
        except Exception as e:  # a voice is an extra: the character is built without it
            print("  %s: no voice from this disc (%s)" % (name, e), flush=True)
        try:
            zg_map_icon(a, name, read)
        except (Exception, SystemExit) as e:  # so is its map marker: without one the map shows its base's
            print("  %s: no course-map marker from this disc (%s)" % (name, e), flush=True)
        if a.voices_only:
            continue
        work = tempfile.mkdtemp(prefix="zgbuild-")
        try:
            carve_model(read(body), 0, os.path.join(work, "body"))
            clips = os.path.join(work, "clips")
            os.makedirs(clips)
            own = shared = 0
            for s in SETS:
                own += write_clips(read(s + suffix + ".TBL"), s, name, clips)
                shared += write_clips(read(s + "UNI.TBL"), s, "Shared", clips)
            cdir = os.path.join(a.out, "characters", name)
            os.makedirs(cdir, exist_ok=True)
            subprocess.run([a.ninja2glb, os.path.join(cdir, "character.glb"), os.path.join(work, "body", "model.gno"),
                            os.path.join(work, "body"), "--clips", clips], check=True)
            if a.riders:
                sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
                from zg_refit_racer import refit, attack_pack
                pack, kept, ntex, _ = refit(os.path.join(work, "body"), riders_file(a.riders, "P%s00" % base_letter), set(left_out),
                                             shoes_on_toes=name in SHOES_ON_TOES, tail_droop=TAIL_DROOP.get(name),
                                             hand_shapes=True)
                with open(os.path.join(cdir, "body.pack"), "wb") as f:
                    f.write(pack)
                if shoes_base:  # the same body on another racer's skeleton, for Running Shoes that borrow its clips
                    spack = refit(os.path.join(work, "body"), riders_file(a.riders, "P%s00" % shoes_base), set(left_out))[0]
                    with open(os.path.join(cdir, "shoes-body.pack"), "wb") as f:
                        f.write(spack)
                    # that racer's own joint matrices (the body's are shifted onto its parts): what its clips are read against
                    with open(os.path.join(cdir, "shoes-body.rest"), "wb") as f:
                        f.write(refit.base_binds)
                    # the same without its footwear (ankle and toe joints): the body under footwear worn as a model
                    # (character.ini running_shoes_model_body)
                    # its head alone: under a body worn as a model, the game still draws (and animates) the face
                    with open(os.path.join(cdir, "shoes-head.pack"), "wb") as f:
                        f.write(refit(os.path.join(work, "body"), riders_file(a.riders, "P%s00" % shoes_base), set(left_out), (), {9})[0])
                    print("   head-only body: %d points of skinned meshes folded away" % refit.folded)
                    with open(os.path.join(cdir, "shoes-barefoot.pack"), "wb") as f:
                        f.write(refit(os.path.join(work, "body"), riders_file(a.riders, "P%s00" % shoes_base), set(left_out), {48, 49, 52, 53})[0])
                    # native/P_Z: its riding set on the Shoes, the base's skate set without any attack prop
                    from zg_refit_racer import propless_pack
                    os.makedirs(os.path.join(cdir, "native"), exist_ok=True)
                    with open(os.path.join(cdir, "native", "P_Z"), "wb") as f:
                        f.write(propless_pack(riders_file(a.riders, "P%sS" % base_letter)))
                    # its own footwear as a model, for the Running Shoes' card picture (ankle and toe joints of both legs)
                    from zg_refit_racer import subset_model
                    subset_model(os.path.join(work, "body"), os.path.join(work, "boots"), {48, 49, 52, 53})
                    subprocess.run([a.ninja2glb, os.path.join(cdir, "shoes.glb"), os.path.join(work, "boots", "model.gno"),
                                    os.path.join(work, "boots"), "--rigid"], check=False)
                # its own riding sets (board O, skates S, bike B, P): each carries the base racer's attack figure, the
                # base's own upper body with what it holds, drawn over the racer in the stronger attacks. The copies
                # lose the base's body; Blaze's hold fire. Served in place of the base's (char_slots.c "files").
                if fire_attack is not None:
                    from zg_refit_racer import Model, archive_parts
                    base_racer = riders_file(a.riders, "P%s00" % base_letter)
                    base_model = next(p[2] for p in archive_parts(unpack(base_racer)) if p[0] == 0 and p[1] == 0)
                    base_body_textures = Model(base_model).texture_names()
                    os.makedirs(os.path.join(cdir, "native"), exist_ok=True)
                    for set_letter in "OSBP":
                        try:
                            base_set = riders_file(a.riders, "P%s%s" % (base_letter, set_letter))
                        except SystemExit:
                            continue
                        with open(os.path.join(cdir, "native", "P_" + set_letter), "wb") as f:
                            f.write(attack_pack(base_set, base_body_textures, *(fire_attack or (None, None)), tint=ATTACK_TINT.get(name)))
                    if name in OTHER_START:
                        from zg_intro import other_start, own_start
                        body_glb = os.path.join(cdir, "character.glb")
                        made = lambda n: open(os.path.join(cdir, n), "rb").read()
                        for ours, theirs in (("O", None), ("S", "S"), ("B", "B"), ("P", "P"), ("Z", None)):
                            path = os.path.join(cdir, "native", "P_" + ours)
                            if not os.path.isfile(path):
                                continue
                            old = open(path, "rb").read()
                            if theirs:
                                new = other_start(old, riders_file(a.riders, "P%s%s" % (OTHER_START[name], theirs)))
                            elif ours == "O":   # the board in its hand
                                new = own_start(old, body_glb, "WK 08 - " + name, made("body.pack"))[0]
                            else:               # free hands
                                new = own_start(old, body_glb, "SW 08 - " + name, made("shoes-body.pack"), gear=False)[0]
                            with open(path, "wb") as f:
                                f.write(new)
                print("  %s: native body, %d mesh sets, %d textures" % (name, kept, ntex), flush=True)
            carve_model(read(gear_pack), 0, os.path.join(work, "gear"))
            gdir = os.path.join(a.out, "gear", gear_name)
            os.makedirs(gdir, exist_ok=True)
            if not (a.keep_gear and os.path.isfile(os.path.join(gdir, "gear.glb"))):
                subprocess.run([a.ninja2glb, os.path.join(gdir, "gear.glb"), os.path.join(work, "gear", "model.gno"),
                                os.path.join(work, "gear"), "--rigid"], check=True)
            if a.templates:  # our own settings files, only where the player (or a release) has none
                for sub in (os.path.join("characters", name), os.path.join("gear", gear_name)):
                    src = os.path.join(a.templates, sub)
                    for fn in (os.listdir(src) if os.path.isdir(src) else []):
                        if not os.path.exists(os.path.join(a.out, sub, fn)):
                            shutil.copyfile(os.path.join(src, fn), os.path.join(a.out, sub, fn))
            print("  %s: %d own clips, %d shared clips" % (name, own, shared), flush=True)
        finally:
            shutil.rmtree(work, ignore_errors=True)
    print("DONE")


if __name__ == "__main__":
    main()
