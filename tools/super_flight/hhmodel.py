"""A Hedgehog Engine .model (sample chunk, big endian, triangle lists or strips: Sonic Frontiers) -> nodes and meshes as numpy arrays."""
import struct
import numpy as np

def read(path, root=0):
    """root: a file of the older engine (Sonic Generations, gens.py) has no sample chunk, its root stands there"""
    d = open(path, "rb").read(); H = root or 16
    b = root or d.index(b"Contexts") + 8
    t = -1 if root else d.find(b"Topology"); strips = t < 0 or struct.unpack_from(">I", d, t - 4)[0] != 3
    U = lambda o, n=1: struct.unpack_from(">%dI" % n, d, H + o)
    S = lambda o: d[H + o:d.index(b"\0", H + o)].decode("ascii", "replace")
    c = struct.unpack_from(">9I", d, b)
    nn, no, mo = c[5], c[6], c[7]
    if root or nn > 4096: nn, no, mo = c[4], c[5], c[6]
    nodes = []
    for i in range(nn):
        o = U(U(no + 4 * i)[0], 2); inv = np.frombuffer(d, ">f4", 16, H + mo + 64 * i).reshape(4, 4).astype("f8")
        nodes.append((S(o[1]), -1 if o[0] == 0xFFFFFFFF else o[0], inv))
    meshes = []
    for g in range(c[0]):
        go = U(U(c[1] + 4 * g)[0] if False else c[1] + 4 * g)[0]
        for slot in range(3):
            n, p = U(go + 8 * slot, 2)
            for k in range(n):
                f = U(U(p + 4 * k)[0], 14)
                idx = np.frombuffer(d, ">u2", f[1], H + f[2]).astype("i4")
                if strips: idx = unstrip(idx)
                idx = idx.reshape(-1, 3)
                raw = np.frombuffer(d, "u1", f[3] * f[4], H + f[5]).reshape(f[3], f[4])
                m = {"material": S(f[0]), "slot": slot, "tri": idx}
                bones = np.frombuffer(d, "u1", f[7], H + f[8]).astype("i4")
                e = f[6]
                while True:
                    st, off, fmt, meth, use, ui, _ = struct.unpack_from(">HHIBBBB", d, H + e); e += 12
                    if st == 0xFF or fmt == 0xFFFFFFFF: break
                    m[(use, ui)] = decode(raw[:, off:], fmt)
                m["bones"] = bones; meshes.append(m)
    return nodes, meshes

def read_near(path, level=0):
    """the newest kind (Sonic Frontiers, a NEDARCV holds several levels of detail): counts big endian, every pointer little endian and counted from its own place"""
    d = open(path, "rb").read(); at = []; i = d.find(b"\x01\x33\x05\x4a")
    while i >= 0: at.append(i - 4); i = d.find(b"\x01\x33\x05\x4a", i + 4)
    d = d[at[level]:]; d = d[:struct.unpack_from(">I", d)[0] & 0x1FFFFFFF]
    P = lambda o: o + struct.unpack_from("<I", d, o)[0]; B = lambda o: struct.unpack_from(">I", d, o)[0]; S = lambda o: d[o:d.index(b"\0", o)].decode("ascii", "replace")
    b = d.index(b"Contexts") + 8; t = d.find(b"Topology"); strips = t < 0 or B(t - 4) != 3
    nodes = [(S(P(o + 4)), -1 if B(o) == 0xFFFFFFFF else B(o), np.frombuffer(d, ">f4", 16, P(b + 24) + 64 * i).reshape(4, 4).astype("f8")) for i in range(B(b + 16)) for o in (P(P(b + 20) + 4 * i),)]
    meshes = []
    for g in range(B(b)):
        go = P(P(b + 4) + 4 * g)
        for slot in range(3):
            for k in range(B(go + 8 * slot)):
                f = P(P(go + 8 * slot + 4) + 4 * k); idx = np.frombuffer(d, ">u2", B(f + 4), P(f + 8)).astype("i4"); idx = (unstrip(idx) if strips else idx).reshape(-1, 3)
                n, stride = B(f + 12), B(f + 16); raw = np.frombuffer(d, "u1", n * stride, P(f + 20)).reshape(n, stride); m = {"material": S(P(f)), "slot": slot, "tri": idx}; e = P(f + 24)
                while True:
                    st, off, fmt, meth, use, ui, _ = struct.unpack_from(">HHIBBBB", d, e); e += 12
                    if st == 0xFF or fmt == 0xFFFFFFFF: break
                    m[(use, ui)] = decode(raw[:, off:], fmt)
                m["bones"] = np.frombuffer(d, "u1", B(f + 28), P(f + 32)).astype("i4"); m["bones2"] = np.frombuffer(d, ">u2", B(f + 28), P(f + 32)).astype("i4"); meshes.append(m)
    return nodes, meshes

def unstrip(i):
    out = []
    for s in np.split(i, np.nonzero(i == 0xFFFF)[0]):
        s = s[s != 0xFFFF]
        for k in range(len(s) - 2):
            a, b, c = s[k:k + 3]
            if a != b and b != c and a != c: out += [a, b, c] if k % 2 == 0 else [b, a, c]
    return np.array(out, "i4")

def decode(r, fmt):
    f = lambda t, n: np.frombuffer(r[:, :np.dtype(t).itemsize * n].tobytes(), t).reshape(len(r), n)
    if fmt == 0x2C83A4: return f(">f4", 1).astype("f8")
    if fmt == 0x2C23A5: return f(">f4", 2).astype("f8")
    if fmt == 0x2A23B9: return f(">f4", 3).astype("f8")
    if fmt == 0x1A23A6: return f(">f4", 4).astype("f8")
    if fmt == 0x2C235F: return f(">f2", 2).astype("f8")
    if fmt == 0x1A2360: return f(">f2", 4).astype("f8")
    if fmt in (0x1A2286, 0x1A2086, 0x182886): return f("u1", 4) / 255.0 if fmt != 0x1A2286 else f("u1", 4).astype("f8")
    if fmt == 0x1A2386: return np.maximum(f("i1", 4), 0).astype("f8")
    if fmt == 0x1A2186: return f("i1", 4) / 127.0
    if fmt in (0x2A2187, 0x2A2190):
        v = f(">u4", 1)[:, 0].astype("i8"); s = lambda x, k: np.where(x >= 1 << (k - 1), x - (1 << k), x)
        if fmt == 0x2A2187: return np.stack([s(v & 1023, 10), s(v >> 10 & 1023, 10), s(v >> 20 & 1023, 10)], 1) / 511.0
        return np.stack([s(v & 2047, 11) / 1023.0, s(v >> 11 & 2047, 11) / 1023.0, s(v >> 22, 10) / 511.0], 1)
    if fmt == 0x1A225A: return f(">u2", 4).astype("f8")
    return ("raw", fmt, r[:, :8])
