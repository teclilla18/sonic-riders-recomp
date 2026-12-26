"""Convert a GameCube RVZ or WIA disc image (Dolphin's compressed formats) back to a plain 1:1 ISO.

    python -I tools/rvz2iso.py IMAGE.rvz OUT.iso [--sha1 HEX] [--zstd-dir DIR]

The setup runs this when the player picks an .rvz/.wia instead of an .iso, then builds from the ISO
as usual. Everything the formats allow for GameCube discs is handled: compression none, purge (WIA),
bzip2, LZMA, LZMA2 and Zstandard (RVZ's default), any block size, and RVZ's packed junk data (the
disc's padding is regenerated with Nintendo's generator, as Dolphin does). Wii images are refused.

zstd needs Python 3.14's compression.zstd or the 'zstandard' package (--zstd-dir: a folder holding the
unpacked wheel; the Windows setup downloads a pinned one). The rest is the standard library.

The output is written to OUT.iso.part and renamed when complete. --sha1 checks the result's SHA-1
(computed while writing), deletes it on a mismatch and exits with code 3. Format reference: Dolphin's docs/WiaAndRvz.md.
The input file is only read, never changed.
"""
import argparse
import bz2
import hashlib
import lzma
import os
import struct
import sys
import time

BLOCK = 0x8000           # junk data restarts every 32 KiB of the disc (Wii block size in Dolphin)
COMP_NAMES = {0: "none", 1: "purge", 2: "bzip2", 3: "LZMA", 4: "LZMA2", 5: "zstd"}


class Bad(Exception):
    pass


class NeedZstd(Bad):
    """a zstd image on a Python without zstd (the setups show their own plain-words message for it)"""


class NotExact(Bad):
    """the image converts, but the result is not the wanted disc bit for bit (exit code 3; .hint: what to do)"""
    hint = ""


GAME_ID = b"GXEE8P"
NOT_EXACT = ("This is the right game and version, but the data inside the file is not an exact copy of the disc: "
             "the file is damaged or was modified.")


def not_exact_hint(sha1):
    """shown by the Linux and Mac setups too; setup.ps1 has the same words ($badDumpHint)"""
    return ("To check it in Dolphin: right-click the game > Properties > Verify, tick SHA-1, press Verify Integrity. "
            "A good copy shows SHA-1 %s. If yours is different, dump the disc again, or copy the file again from "
            "your original dump. If yours is the same, run the setup again. (Trimmed images and an RVZ made with "
            "'Remove Junk Data' are not exact copies either.)" % sha1)


# ---------------------------------------------------------------- junk data (Dolphin LaggedFibonacciGenerator)
LFG_K, LFG_J, SEED_WORDS = 521, 32, 17
BUF_BYTES = LFG_K * 4


class Junk:
    def __init__(self, seed):
        w = list(struct.unpack(">17I", seed))
        for i in range(SEED_WORDS, LFG_K):
            w.append(((w[i - 17] << 23) ^ (w[i - 16] >> 9) ^ w[i - 1]) & 0xFFFFFFFF)
        # the "shift by 18 instead of 16" of the disc's generator, folded into the buffer
        w = [(x & 0xFF00FFFF) | ((x >> 2) & 0x00FF0000) for x in w]
        self.buf = bytearray(struct.pack(">521I", *w))
        for _ in range(4):
            self.forward()
        self.pos = 0

    def forward(self):
        b = self.buf
        J = LFG_J * 4
        # words 0..31 ^= words 489..520 (not yet updated), then each word ^= the word 32 before it
        b[0:J] = (int.from_bytes(b[0:J], "big") ^ int.from_bytes(b[BUF_BYTES - J:BUF_BYTES], "big")).to_bytes(J, "big")
        for s in range(J, BUF_BYTES, J):
            e = min(s + J, BUF_BYTES)
            n = e - s
            b[s:e] = (int.from_bytes(b[s:e], "big") ^ int.from_bytes(b[s - J:s - J + n], "big")).to_bytes(n, "big")

    def skip(self, n):
        self.pos += n
        while self.pos >= BUF_BYTES:
            self.forward()
            self.pos -= BUF_BYTES

    def take(self, n):
        out = bytearray()
        while n:
            k = min(n, BUF_BYTES - self.pos)
            out += self.buf[self.pos:self.pos + k]
            self.pos += k
            n -= k
            if self.pos == BUF_BYTES:
                self.forward()
                self.pos = 0
        return out


def rvz_unpack(data, disc_offset, out_len):
    """RVZ packed group: runs of (u32 size, data) or (u32 size | 0x80000000, 68-byte seed) for junk."""
    out = bytearray()
    p = 0
    off = disc_offset
    while len(out) < out_len:
        if p + 4 > len(data):
            raise Bad("packed group ends early")
        size, = struct.unpack_from(">I", data, p)
        p += 4
        junk = size & 0x80000000
        size &= 0x7FFFFFFF
        stored = SEED_WORDS * 4 if junk else size
        if not size or size > out_len - len(out) or p + stored > len(data):
            raise Bad("packed group has an invalid run")
        if junk:
            j = Junk(bytes(data[p:p + SEED_WORDS * 4]))
            j.skip(off % BLOCK)
            out += j.take(size)
        else:
            out += data[p:p + size]
        p += stored
        off += size
    if p != len(data):
        raise Bad("packed group has the wrong size")
    return out


# ---------------------------------------------------------------- decompression
def native_zstd(library):
    # Android already ships this library for its build tools, on both ABIs.
    import ctypes

    try:
        zstd = ctypes.CDLL(library)
    except OSError as error:
        raise Bad("the bundled Zstandard decoder could not start") from error
    decompress = zstd.ZSTD_decompress
    decompress.argtypes = (ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t)
    decompress.restype = ctypes.c_size_t
    is_error = zstd.ZSTD_isError
    is_error.argtypes = (ctypes.c_size_t,)
    is_error.restype = ctypes.c_uint

    def decode(data, size):
        output = bytearray(size)
        buffer = (ctypes.c_char * size).from_buffer(output)
        length = decompress(buffer, size, data, len(data))
        if is_error(length) or length != size:
            raise Bad("invalid Zstandard block")
        return output

    return decode


def make_decompressor(ctype, cdata, zstd_dir, zstd_library=None, max_buffer=None):
    if ctype == 0:
        return lambda d, n: d
    if ctype == 1:
        def purge(d, n):  # segments (u32 offset, u32 size, data), then a SHA-1; the rest is zeros
            out = bytearray(n)
            p = 0
            end = len(d) - 20
            if end < 0:
                raise Bad("purge block ends early")
            while p < end:
                if end - p < 8:
                    raise Bad("purge segment ends early")
                o, s = struct.unpack_from(">II", d, p)
                p += 8
                if s > end - p or o + s > n:
                    raise Bad("purge segment exceeds its block")
                out[o:o + s] = d[p:p + s]
                p += s
            return out
        return purge
    if ctype == 2:
        return lambda d, n: bz2.BZ2Decompressor().decompress(d, max_length=n + 1)
    if ctype in (3, 4):
        if ctype == 3:
            if len(cdata) < 5:
                raise Bad("LZMA settings missing")
            prop = cdata[0]
            lc, rest = prop % 9, prop // 9
            filt = {"id": lzma.FILTER_LZMA1, "lc": lc, "lp": rest % 5, "pb": rest // 5,
                    "dict_size": struct.unpack_from("<I", cdata, 1)[0]}
        else:
            if len(cdata) < 1:
                raise Bad("LZMA2 settings missing")
            p = cdata[0]
            dsz = 0xFFFFFFFF if p >= 40 else (2 | (p & 1)) << (p // 2 + 11)
            filt = {"id": lzma.FILTER_LZMA2, "dict_size": dsz}
        if max_buffer is not None and filt["dict_size"] > max_buffer:
            raise Bad("LZMA dictionary is too large for this device")
        return lambda d, n: lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[filt]).decompress(
            d, max_length=n + 1)
    if ctype == 5:
        if zstd_library is not None:
            return native_zstd(zstd_library)
        try:
            from compression import zstd as z  # Python 3.14+
            return lambda d, n: z.ZstdDecompressor().decompress(d)
        except ImportError:
            pass
        if zstd_dir:
            sys.path.insert(0, zstd_dir)
        try:
            import zstandard
        except ImportError:
            raise NeedZstd("this image uses zstd compression, which needs Python 3.14+ or the 'zstandard' package "
                      "(python3 -m pip install zstandard); or convert it to ISO in Dolphin "
                      "(right-click the game > Convert File > ISO)")
        return lambda d, n: zstandard.ZstdDecompressor().decompressobj().decompress(d)
    raise Bad("unknown compression type %d" % ctype)


# ---------------------------------------------------------------- the image
def convert_image(read, file_size, write, *, expected_size=None, zstd_dir=None, zstd_library=None,
                  max_buffer=None, on_header=None):
    """Decode bounded reads from a seekable source and emit the ISO in disc order."""
    def check_buffer(n):
        if max_buffer is not None and n > max_buffer:
            raise Bad("a compressed block is too large for this device")

    def read_at(off, n):
        check_buffer(n)
        if off + n > file_size:
            raise Bad("the image file is incomplete (truncated download or copy?)")
        data = read(off, n)
        if len(data) != n:
            raise Bad("the image file is incomplete (truncated download or copy?)")
        return data

    h1 = read_at(0, 0x48)
    if len(h1) < 0x48 or h1[:4] not in (b"RVZ\x01", b"WIA\x01"):
        raise Bad("not an RVZ or WIA image")
    rvz = h1[:4] == b"RVZ\x01"
    h2_size, = struct.unpack_from(">I", h1, 12)
    iso_size, = struct.unpack_from(">Q", h1, 0x24)
    if iso_size < 0x80 or (expected_size is not None and iso_size != expected_size):
        raise Bad("the image does not contain a full-size GameCube ISO")
    h2 = read_at(0x48, h2_size)
    if len(h2) < 0xDC:
        raise Bad("header too short (file incomplete?)")
    disc_type, ctype, _level, chunk = struct.unpack_from(">IIiI", h2, 0)
    dhead = h2[0x10:0x90]
    n_part, = struct.unpack_from(">I", h2, 0x90)
    n_raw, raw_off, raw_size = struct.unpack_from(">IQI", h2, 0xB4)
    n_grp, grp_off, grp_size = struct.unpack_from(">IQI", h2, 0xC4)
    cdata = h2[0xD5:0xD5 + h2[0xD4]]
    if disc_type != 1 or n_part:
        raise Bad("this is a Wii image; only GameCube discs are supported")
    if chunk == 0 or chunk % BLOCK:
        raise Bad("unusual block size %d" % chunk)
    if on_header is not None:
        on_header(rvz, ctype, chunk, iso_size)
    check_buffer(chunk)
    dec = make_decompressor(ctype, cdata, zstd_dir, zstd_library, max_buffer)

    def decode(data, size):
        check_buffer(size)
        result = dec(data, size)
        if len(result) != size:
            raise Bad("decompressed block has the wrong size")
        return result

    if max_buffer is not None and n_raw > (iso_size + BLOCK - 1) // BLOCK:
        raise Bad("too many raw data entries")
    raw_ent = decode(read_at(raw_off, raw_size), n_raw * 24)
    gsz = 12 if rvz else 8
    grp_ent = decode(read_at(grp_off, grp_size), n_grp * gsz)
    raws = sorted(struct.unpack_from(">QQII", raw_ent, i * 24) for i in range(n_raw))

    def group(i, disc_off, n):
        if i >= n_grp:
            raise Bad("group %d out of range" % i)
        if rvz:
            o4, dsize, packed = struct.unpack_from(">III", grp_ent, i * 12)
            compressed = dsize >> 31
            dsize &= 0x7FFFFFFF
        else:
            o4, dsize = struct.unpack_from(">II", grp_ent, i * 8)
            packed, compressed = 0, 1
        if dsize == 0:
            return bytes(n)
        d = read_at(o4 * 4, dsize)
        if compressed:
            d = decode(d, packed or n)
        if packed:
            d = rvz_unpack(d, disc_off, n)
        if len(d) != n:
            raise Bad("group %d decompressed to %d bytes, expected %d" % (i, len(d), n))
        return d

    pos = 0

    def emit(data):
        nonlocal pos
        write(data)
        pos += len(data)

    def fill(upto):
        while pos < upto:
            emit(bytes(min(upto - pos, 1 << 20)))

    emit(dhead)
    for off, size, gi, ng in raws:
        end = min(off + size, iso_size)
        start = off - off % BLOCK  # entries start at a 32 KiB boundary inside their first group
        for g in range(ng):
            gs = start + g * chunk
            if gs >= end:
                break
            d = group(gi + g, gs, min(chunk, end - gs))
            lo = max(off, gs)
            if gs + len(d) > pos:
                fill(lo)
                emit(memoryview(d)[max(lo, pos) - gs:])
    fill(iso_size)
    if pos != iso_size:
        raise Bad("output size %d differs from the ISO size %d" % (pos, iso_size))


def disc_id(src):
    """the disc's first 8 bytes, kept uncompressed in the image's second header"""
    with open(src, "rb") as f:
        f.seek(0x48 + 0x10)
        return f.read(8)


def not_exact(src, want_sha1):
    """the error for an image that is damaged or converts to something else than the wanted disc"""
    head = disc_id(src)
    if head[:6] != GAME_ID or head[7:8] != b"\0":
        return Bad("this is not Sonic Riders (USA), GXEE8P revision 0: the disc's game ID is %s, revision %d"
                   % (head[:6].decode("ascii", "replace"), head[7] if len(head) > 7 else 0))
    e = NotExact(NOT_EXACT)
    e.hint = not_exact_hint(want_sha1.lower())
    return e


def convert(src, dst, want_sha1=None, zstd_dir=None, progress=True):
    part = dst + ".part"
    sha = hashlib.sha1()
    t0 = time.time()
    last = t0
    iso_size = 0
    with open(src, "rb") as source, open(part, "wb") as out:
        file_size = os.fstat(source.fileno()).st_size
        pos = 0

        def read_at(offset, size):
            source.seek(offset)
            return source.read(size)

        def describe(rvz, ctype, chunk, size):
            nonlocal iso_size
            iso_size = size
            print("Converting %s (%s, %s, %d KiB blocks) to ISO..." % (
                os.path.basename(src), "RVZ" if rvz else "WIA", COMP_NAMES.get(ctype, "?"), chunk // 1024),
                flush=True)

        def emit(b):
            nonlocal pos, last
            out.write(b)
            sha.update(b)
            pos += len(b)
            now = time.time()
            if progress and now - last >= 5:
                last = now
                print("  %3d%% (%d MB)" % (pos * 100 // iso_size, pos >> 20), flush=True)

        try:
            convert_image(read_at, file_size, emit, zstd_dir=zstd_dir, on_header=describe)
        except (Bad, OSError, MemoryError):
            raise
        except Exception as e:  # a part that can't be unpacked (each library has its own errors): a damaged file
            print("  damaged data in the image: %s" % e, flush=True)
            if want_sha1:
                raise not_exact(src, want_sha1)
            raise Bad("the image is damaged: %s" % e)
    digest = sha.hexdigest()
    print("Done in %.0f s: %d bytes, SHA-1 %s" % (time.time() - t0, pos, digest), flush=True)
    if want_sha1 and digest != want_sha1.lower():
        os.remove(part)
        raise not_exact(src, want_sha1)
    os.replace(part, dst)
    return digest


def is_compressed_image(path):
    with open(path, "rb") as f:
        return f.read(4) in (b"RVZ\x01", b"WIA\x01")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--sha1", help="expected SHA-1 of the ISO (fail and delete it on a mismatch)")
    ap.add_argument("--zstd-dir", help="folder holding the unpacked 'zstandard' package")
    a = ap.parse_args()
    if os.path.abspath(a.src) == os.path.abspath(a.dst):
        sys.exit("error: the output must be a different file")
    try:
        convert(a.src, a.dst, a.sha1, a.zstd_dir)
    except (Bad, OSError, lzma.LZMAError, ValueError, EOFError) as e:
        try:
            os.remove(a.dst + ".part")
        except OSError:
            pass
        print("error: %s" % e, file=sys.stderr)
        sys.exit(3 if isinstance(e, NotExact) else 1)


if __name__ == "__main__":
    main()
