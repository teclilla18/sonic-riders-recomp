"""Zero Gravity's own voice of a character, read from the player's disc files, as plain WAV clips.

    python tools/zg_voice.py <folder with Image2.cvm> <output folder> [--list]

Reads the sound banks <language><number>.DAT (Sega `gcax` DTPK: a sample table of 0x44-byte records, then DSP ADPCM
samples) and the spoken lines in <language>2.AFS (CRI ADX), and writes each sample as a 16-bit WAV. --list prints
what every bank holds without writing. Everything written comes from the player's own disc: it stays on their
machine and is never part of this repository or a release."""
import os, struct, sys, wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zg_build_characters import cvm_listing


def dsp_decode(data, nsamples, coefs):
    """Nintendo DSP ADPCM: 8-byte frames (a header byte: predictor << 4 | scale, then 14 4-bit samples)."""
    out = []
    h1 = h2 = 0
    for f in range(0, len(data) - 7, 8):
        head = data[f]
        scale = 1 << (head & 15)
        c1, c2 = coefs[2 * ((head >> 4) & 7)], coefs[2 * ((head >> 4) & 7) + 1]
        for i in range(14):
            b = data[f + 1 + i // 2]
            n = (b >> 4) if i % 2 == 0 else (b & 15)
            if n >= 8:
                n -= 16
            s = ((n * scale) << 11) + 1024 + c1 * h1 + c2 * h2 >> 11
            s = max(-32768, min(32767, s))
            out.append(s)
            h2, h1 = h1, s
            if len(out) >= nsamples:
                return out
    return out


def bank_samples(d):
    """[(rate, sample count, coefs, data offset)] of one DTPK bank."""
    # (2026-12-23: +0x40 was first read as a sample count, which cut every clip at 57% of its length)
    if d[:8] != b"gcaxDTPK":
        return []
    at = struct.unpack_from(">I", d, 0xB8)[0]   # the sample table: a count (minus one), then the records
    pcm = d.find(b"gcaxPCMD")
    if at <= 0x60 or pcm < 0:
        return []
    n = struct.unpack_from(">I", d, at)[0] + 1
    out = []
    for i in range(n):
        r = at + 4 + 0x44 * i
        if r + 0x44 > pcm:
            break
        off, kind = struct.unpack_from(">II", d, r)
        coefs = struct.unpack_from(">16h", d, r + 12)
        rate = struct.unpack_from(">H", d, r + 0x3C)[0]
        size = struct.unpack_from(">I", d, r + 0x40)[0]   # the sample data's length in BYTES (8 bytes hold 14 samples)
        count = (size + 7) // 8 * 14
        if not rate or not count or kind != 2:
            continue
        out.append((rate, count, coefs, pcm + off))
    return out


def adx_decode(d):
    """CRI ADX (type 3, 4-bit ADPCM, 18-byte frames): (rate, channels, interleaved samples)."""
    if d[0] != 0x80:
        raise ValueError("not ADX")
    start = struct.unpack_from(">H", d, 2)[0] + 4
    enc, bs, bits, ch = d[4], d[5], d[6], d[7]
    rate, total = struct.unpack_from(">II", d, 8)
    cutoff = struct.unpack_from(">H", d, 16)[0]
    import math
    a = math.sqrt(2) - math.cos(2 * math.pi * cutoff / rate)
    b = math.sqrt(2) - 1
    c = (a - math.sqrt((a + b) * (a - b))) / b
    c1, c2 = int(c * 2 * 4096), int(-(c * c) * 4096)
    per = (bs - 2) * 2
    out = [0] * (total * ch)
    hist = [[0, 0] for _ in range(ch)]
    frames = (total + per - 1) // per
    for f in range(frames):
        for k in range(ch):
            p = start + (f * ch + k) * bs
            if p + bs > len(d):
                break
            scale = (struct.unpack_from(">H", d, p)[0] & 0x1FFF) + 1
            h1, h2 = hist[k]
            for i in range(per):
                by = d[p + 2 + i // 2]
                n = (by >> 4) if i % 2 == 0 else (by & 15)
                if n >= 8:
                    n -= 16
                s = n * scale + ((c1 * h1 + c2 * h2) >> 12)
                s = max(-32768, min(32767, s))
                idx = f * per + i
                if idx < total:
                    out[idx * ch + k] = s
                h2, h1 = h1, s
            hist[k] = [h1, h2]
    return rate, ch, out


def write_wav(path, rate, ch, samples):
    with wave.open(path, "wb") as w:
        w.setnchannels(ch)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(struct.pack("<%dh" % len(samples), *samples))


def afs_files(d):
    n = struct.unpack_from("<I", d, 4)[0]
    ent = [struct.unpack_from("<II", d, 8 + 8 * i) for i in range(n)]
    toff = struct.unpack_from("<I", d, 8 + 8 * n)[0]
    names = [d[toff + 48 * i:toff + 48 * i + 32].split(b"\0")[0].decode("latin1") for i in range(n)] if toff else ["%03d" % i for i in range(n)]
    return [(names[i], d[o:o + s]) for i, (o, s) in enumerate(ent)]


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    listing = "--list" in sys.argv
    only = [a.split("=", 1)[1].upper().split(",") for a in sys.argv if a.startswith("--banks=")]
    spoken = [a.split("=", 1)[1] for a in sys.argv if a.startswith("--spoken=")]
    cvm = os.path.join(args[0], "Image2.cvm")
    files = cvm_listing(cvm)

    def read(name):
        off, size = files[name]
        with open(cvm, "rb") as f:
            f.seek(off)
            return f.read(size)

    out = args[1] if len(args) > 1 else None
    if out:
        os.makedirs(out, exist_ok=True)
    for name in sorted(files):
        if not name.endswith(".DAT") or (only and name[:-4] not in only[0]):
            continue
        d = read(name)
        s = bank_samples(d)
        if listing:
            print("%-8s %3d samples  %s" % (name, len(s), " ".join("%.2f" % (c / r) for r, c, _, _ in s[:40])))
            continue
        for i, (rate, count, coefs, off) in enumerate(s):
            write_wav(os.path.join(out, "%s-%02d.wav" % (name[:-4], i)), rate, 1, dsp_decode(d[off:off + (count + 13) // 14 * 8], count, coefs))
    for tag in spoken:   # e.g. E_bl: the lines of <language>2.AFS whose name starts so
        d = read(tag[0].upper() + "2.AFS")
        for n, blob in afs_files(d):
            if n.lower().startswith(tag.lower()):
                rate, ch, smp = adx_decode(blob)
                if listing:
                    print("%-16s %.2f s %d Hz %d ch" % (n, len(smp) / ch / rate, rate, ch))
                else:
                    write_wav(os.path.join(out, os.path.splitext(n)[0] + ".wav"), rate, ch, smp)


if __name__ == "__main__":
    main()
