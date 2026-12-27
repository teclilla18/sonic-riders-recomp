#!/usr/bin/env python3
"""List or unpack a Sonic Frontiers archive (PACx403L: an LZ4 root archive and its split archives) the user has:
    python pac.py <file.pac> [<out folder> [<name filter, regex>]]      (lz4)"""
import os, re, struct, sys
import lz4.block

def unchunk(b, o, pairs):
    out = bytearray()
    for c, u in pairs:
        out += b[o:o + c] if c == u else lz4.block.decompress(b[o:o + c], uncompressed_size=u, dict=bytes(out[-65536:]))
        o += c
    return bytes(out)

def entries(p):
    """(name, extension, data or None when it lies in a split) of an unpacked archive"""
    q = lambda f, o: struct.unpack_from("<" + f, p, o)
    s = lambda o: p[o:p.index(b"\0", o)].decode("utf-8", "replace")
    size, nodes, splits, data, strs, fdata, offs = q("7I", 12)
    out = []
    def tree(base):
        n, dn, no, _ = q("IIQQ", base)
        return [q("QQQiiiHBB", no + 40 * i) for i in range(n)]
    for t in tree(48):
        if not t[7] or not t[1]: continue
        for f in tree(t[1]):
            if not f[7] or not f[1]: continue
            name, k = "", f
            chain, F = [], tree(t[1])
            while True:
                if k[0]: chain.append(s(k[0]))
                if k[3] < 0: break
                k = F[k[3]]
            # a node with data hangs under the one that ends its name
            uid, dsz, _, dptr, _, ext, flags = q("IIQQQQQ", f[1])
            out.append(("".join(reversed(chain)), s(ext) if ext else "", None if flags & 0xFF == 1 or not dptr else p[dptr:dptr + dsz]))
    return out

def load(path):
    d = open(path, "rb").read()
    size, ro, rc, ru = struct.unpack_from("<4I", d, 12)
    for t in range(0x40, 0x600, 4):
        n = struct.unpack_from("<I", d, t)[0]
        if 0 < n < 4000:
            T = struct.unpack_from("<%dI" % (2 * n), d, t + 4)
            if sum(T[0::2]) == rc and sum(T[1::2]) == ru: break
    else: raise SystemExit("no chunk table")
    root = unchunk(d, ro, list(zip(T[0::2], T[1::2])))
    q = lambda f, o: struct.unpack_from("<" + f, root, o)
    all_ = {(a, b): c for a, b, c in entries(root)}
    nodes, splits = q("2I", 16)
    if splits:
        n, ptr = q("QQ", 48 + nodes)
        for i in range(n):
            nm, cs, us, pos, cn, cp = q("QIIIIQ", ptr + 32 * i)
            part = unchunk(d, pos, [q("II", cp + 8 * k) for k in range(cn)])
            for a, b, c in entries(part):
                if c is not None: all_[(a, b)] = c
    return all_

if __name__ == "__main__":
    A = load(sys.argv[1]); want = re.compile(sys.argv[3] if len(sys.argv) > 3 else "", re.I)
    for (n, e), c in sorted(A.items()):
        f = f"{n}.{e}"
        if not want.search(f): continue
        if len(sys.argv) > 2 and sys.argv[2] != "-":
            os.makedirs(sys.argv[2], exist_ok=True)
            if c is not None: open(os.path.join(sys.argv[2], re.sub(r'[<>:"/\\|?*]', "_", f)), "wb").write(c)
        print(len(c) if c is not None else "-", f)
