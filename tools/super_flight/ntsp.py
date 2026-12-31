"""Streamed textures of Sonic Frontiers: a .dds in a .pac that begins with "NTSI" is only a note; its picture lies in texture_streaming/<package>.ntsp.
    load(name, note, folder) -> an RGBA array of its largest size          (numpy, Pillow)"""
import io, os, struct
import numpy as np
from PIL import Image
_packs = {}
def pack(path):
    """header: magic, version, pictures, pieces, size of the header; a picture: 24 bytes (hash, first piece, pieces, width, height, its name's place); a piece: offset, size (two u64)"""
    if path not in _packs:
        f = open(path, "rb"); _, _, n, blobs, size = struct.unpack("<4sIIIQ", f.read(24)); h = b"\0" * 24 + f.read(size - 24); t = {}
        for i in range(n):
            _, first, many, w, hi, at = struct.unpack_from("<IIIHHQ", h, 24 + 24 * i); a = h.rindex(b"\0", 0, at + 1) + 1 if h[at] else at
            t[h[a:(h + b"\0").index(b"\0", a)].decode()] = first, many, w, hi
        _packs[path] = f, t, [struct.unpack_from("<QQ", h, 24 + 24 * n + 16 * k) for k in range(blobs)]
    return _packs[path]
def load(name, note, folder):
    if note[:4] != b"NTSI": return np.asarray(Image.open(io.BytesIO(note)).convert("RGBA"))
    n = struct.unpack_from("<I", note, 12)[0]; f, t, pieces = pack(os.path.join(folder, note[24:24 + n].split(b"\0")[0].decode() + ".ntsp")); first, many, w, h = t[name]
    head = bytearray(note[note.index(b"DDS "):]); struct.pack_into("<2I", head, 12, h, w); at, size = pieces[first]; f.seek(at); struct.pack_into("<I", head, 20, size); struct.pack_into("<I", head, 28, 1)
    return np.asarray(Image.open(io.BytesIO(bytes(head) + f.read(size))).convert("RGBA"))
