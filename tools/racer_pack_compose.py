"""Compose an added character's racer pack from its own model pack and a native racer pack (prototype of the runtime
composer, runtime/src/racer_pack.c; docs/notes/custom-characters.md "Native-pack characters").

An added character made to replace a native racer (same 71-node skeleton) runs on that racer's own animations. Two
things its pack may lack or carry in the wrong place, both fixed here from data, never by hand:
  * the gear: a pack made for a game that keeps gear models in separate files has no board. The board (every mesh
    on the gear node, 2) is taken from the native racer's own pack for that gear, read from the player's disc;
  * meshes on nodes the base character's animations use for something else (Amy: node 28 carries her hammer and is
    moved by her attack motions) are rebound to another node (the head, 9) with --rebind 28:9.
Inputs are unpacked packs (runtime switch SR_UNPACK). The output is an unpacked pack; the game reads unpacked packs
as they are (header word without the packed bit). Output is game-derived (holds the native board): never in git.

    py -3 -I tools/racer_pack_compose.py <character.bin> <native gear pack.bin> <out> [--rebind 28:9 ...] [--no-gear]
"""
import struct
import sys

GEAR_NODE = 2


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def archive(b):
    """[(type, [part bytes...]), ...] in file order."""
    groups = be32(b, 0)
    counts = list(b[4:4 + groups])
    index = (groups + 7) & ~3
    offs_at = index + 4 * groups
    total = sum(counts)
    offs = [be32(b, offs_at + 4 * i) for i in range(total)]
    ends = sorted(set(o for o in offs if o) | {len(b)})
    out = []
    for g in range(groups):
        first = struct.unpack_from(">H", b, index + 2 * g)[0]
        gtype = struct.unpack_from(">H", b, index + 2 * (groups + g))[0]
        parts = []
        for s in range(counts[g]):
            o = offs[first + s]
            parts.append(b[o:next(x for x in ends if x > o)] if o else b"")
        out.append((gtype, parts))
    return out


def write_archive(groups):
    n = len(groups)
    counts = bytes(len(p) for _, p in groups)
    index = (n + 7) & ~3
    total = sum(counts)
    head = bytearray(index + 4 * n + 4 * total)
    struct.pack_into(">I", head, 0, n)
    head[4:4 + n] = counts
    first = 0
    for g, (gtype, parts) in enumerate(groups):
        struct.pack_into(">H", head, index + 2 * g, first)
        struct.pack_into(">H", head, index + 2 * (n + g), gtype)
        first += len(parts)
    body = bytearray(head)
    k = 0
    for gtype, parts in groups:
        for p in parts:
            while len(body) % 0x20:
                body.append(0)
            struct.pack_into(">I", body, index + 4 * n + 4 * k, len(body) if p else 0)
            body += p
            k += 1
    return bytes(body)


class Ninja:
    """One Ninja model file: NGIF, NGTL, NGOB, NOF0, [NFN0], NEND. Data = bytes from the pointer base (end of the
    NGIF chunk) to NOF0; pointers (base-relative) listed in NOF0."""

    def __init__(self, b):
        assert b[:4] == b"NGIF"
        self.base = 8 + struct.unpack_from("<I", b, 4)[0]
        self.chunks, p = {}, 0
        while p + 8 <= len(b):
            cid = b[p:p + 4].decode()
            n = struct.unpack_from("<I", b, p + 4)[0]
            self.chunks[cid] = (p, n)
            p += 8 + n
            if cid == "NEND":
                break
        nof0, n = self.chunks["NOF0"]
        self.data = bytearray(b[self.base:nof0])
        cnt = be32(b, nof0 + 8)
        self.ptrs = [be32(b, nof0 + 16 + 4 * i) for i in range(cnt)]
        self.tail = b[nof0 + 8 + n:]  # NFN0 / NEND as they were
        self.ngtl = self.chunks["NGTL"][0] - self.base
        self.ngob = self.chunks["NGOB"][0] - self.base

    def u32(self, o):
        return be32(self.data, o)

    def put(self, o, v):
        struct.pack_into(">I", self.data, o, v & 0xFFFFFFFF)

    def obj(self):
        return self.u32(self.ngob + 8)


def textures(n):
    """[(name bytes, entry 0x14 bytes)] from NGTL."""
    lst = n.u32(n.ngtl + 8)
    cnt, ents = n.u32(lst), n.u32(lst + 4)
    out = []
    for i in range(cnt):
        e = ents + 0x14 * i
        name_at = n.u32(e + 4)
        name = bytes(n.data[name_at:n.data.index(b"\0", name_at)])
        out.append((name, bytes(n.data[e:e + 0x14])))
    return out


def tex_archive(b):
    cnt = struct.unpack_from(">H", b, 0)[0]
    offs = [be32(b, 4 + 4 * i) for i in range(cnt)] + [len(b)]
    p = 4 + 4 * cnt + (cnt if struct.unpack_from(">H", b, 2)[0] else 0)
    names = []
    for _ in range(cnt):
        e = b.index(b"\0", p)
        names.append(b[p:e])
        p = e + 1
    return [(names[i], b[offs[i]:offs[i + 1]]) for i in range(cnt)]


def write_tex_archive(items):
    cnt = len(items)
    head = bytearray(struct.pack(">HH", cnt, 0) + b"\0" * (4 * cnt))
    for name, _ in items:
        head += name + b"\0"
    while len(head) % 0x20:
        head.append(0)
    body = bytearray(head)
    for i, (_, blob) in enumerate(items):
        struct.pack_into(">I", body, 4 + 4 * i, len(body))
        blob = bytearray(blob)
        if blob[:4] == b"GCIX":
            struct.pack_into(">I", blob, 8, i)  # the texture's global index
        body += blob
        while len(body) % 0x20:
            body.append(0)
    return bytes(body)


def compose(char_pack, gear_pack, rebinds, take_gear=True, log=print):
    ca = archive(char_pack)
    ga = archive(gear_pack) if gear_pack else []
    cmodel = dict((t, p) for t, p in ca)[0]
    ch = Ninja(cmodel[0])
    obj = ch.obj()
    # object header words (after centre[3], radius): nMat pMat nVtx pVtx nPrim pPrim nNode depth pNode nPal nSub pSub nTex
    H = lambda k: obj + 0x10 + 4 * k
    n_node, p_node = ch.u32(H(6)), ch.u32(H(8))
    n_sub, p_sub = ch.u32(H(10)), ch.u32(H(11))

    # 1. rebinds: meshes on node A move to node B (B takes A's matrix slot)
    for a, bnode in rebinds:
        slot_a = struct.unpack_from(">h", ch.data, p_node + 0x80 * a + 4)[0]
        slot_b = struct.unpack_from(">h", ch.data, p_node + 0x80 * bnode + 4)[0]
        moved = 0
        for k in range(n_sub):
            sub = p_sub + 0x14 * k
            n_set, p_set = ch.u32(sub + 4), ch.u32(sub + 8)
            for m in range(n_set):
                r = p_set + 0x24 * m
                if struct.unpack_from(">i", ch.data, r + 0x10)[0] == a:
                    ch.put(r + 0x10, bnode)
                    moved += 1
        if slot_a >= 0 and slot_b < 0:
            struct.pack_into(">h", ch.data, p_node + 0x80 * bnode + 4, slot_a)
            struct.pack_into(">h", ch.data, p_node + 0x80 * a + 4, -1)
        log(f"rebind node {a} -> {bnode}: {moved} mesh sets, matrix slot {slot_a} now follows node {bnode}")

    ctex = textures(ch)
    ctex_files = tex_archive(cmodel[1])
    gear_sets = []
    if take_gear and ga:
        gmodel = dict((t, p) for t, p in ga)[0]
        gn = Ninja(gmodel[0])
        gobj = gn.obj()
        GH = lambda k: gobj + 0x10 + 4 * k
        gp_mat, gp_vtx, gp_prim = gn.u32(GH(1)), gn.u32(GH(3)), gn.u32(GH(5))
        g_sub = gn.u32(GH(11))
        for k in range(gn.u32(GH(10))):
            sub = g_sub + 0x14 * k
            for m in range(gn.u32(sub + 4)):
                r = gn.u32(sub + 8) + 0x24 * m
                if struct.unpack_from(">i", gn.data, r + 0x10)[0] == GEAR_NODE:
                    gear_sets.append((k, bytes(gn.data[r:r + 0x24])))
        gtex = textures(gn)
        gtex_files = tex_archive(gmodel[1])
    if not gear_sets:
        log("no gear meshes taken")

    # 2. new data: [NGTL'] [character NGOB data] [gear data copy] [new arrays]
    out = bytearray()
    ptrs = []
    # NGTL: header + entries + list + names (character textures, then the gear pack's)
    all_tex = ctex + (gtex if gear_sets else [])
    ngtl = bytearray(8 + 4)  # chunk header + list pointer
    ents_at = len(ngtl)
    ngtl += b"\0" * (0x14 * len(all_tex))
    list_at = len(ngtl)
    ngtl += struct.pack(">II", len(all_tex), ents_at)
    ptrs.append(list_at + 4)
    for i, (name, ent) in enumerate(all_tex):
        e = ents_at + 0x14 * i
        ngtl[e:e + 0x14] = ent
        struct.pack_into(">I", ngtl, e + 4, len(ngtl))
        ptrs.append(e + 4)
        ngtl += name + b"\0"
    while len(ngtl) % 0x20:
        ngtl.append(0)
    struct.pack_into(">I", ngtl, 8, list_at)
    ngtl[0:4] = b"NGTL"
    struct.pack_into("<I", ngtl, 4, len(ngtl) - 8)
    out += ngtl

    # character NGOB chunk data (from its chunk header to the end of the data) moves by delta
    c_from = ch.ngob
    delta = len(out) - c_from
    cblob = bytearray(ch.data[c_from:])
    for p in ch.ptrs:
        if p >= c_from:
            v = be32(cblob, p - c_from)
            struct.pack_into(">I", cblob, p - c_from, v + delta)
            ptrs.append(p + delta)
    out += cblob
    obj_new = obj + delta
    struct.pack_into(">I", out, c_from + delta + 8, obj_new)
    O = lambda k: obj_new + 0x10 + 4 * k

    if gear_sets:
        n_mat, n_vtx, n_prim = be32(out, O(0)), be32(out, O(2)), be32(out, O(4))
        p_mat, p_vtx, p_prim = be32(out, O(1)), be32(out, O(3)), be32(out, O(5))
        # the gear pack's whole object data, appended with its own pointers moved
        while len(out) % 0x20:
            out.append(0)
        g_from = gn.ngob + 8
        gdelta = len(out) - g_from
        gblob = bytearray(gn.data[g_from:])
        for p in gn.ptrs:
            if p >= g_from:
                v = be32(gblob, p - g_from)
                struct.pack_into(">I", gblob, p - g_from, v + gdelta)
                ptrs.append(p + gdelta)
        out += gblob
        G = lambda off: off + gdelta  # a gear-data offset in the new file
        # textures of gear materials follow the character's in the new list
        used = sorted({struct.unpack_from(">5i", s, 0x10)[2] for _, s in gear_sets})
        vtxs = sorted({struct.unpack_from(">5i", s, 0x10)[3] for _, s in gear_sets})
        prims = sorted({struct.unpack_from(">5i", s, 0x10)[4] for _, s in gear_sets})

        def grow(n_old, p_old, picks, gp):
            """old 8-byte {type, ptr} array + the picked gear entries; returns (count, offset, index map)."""
            while len(out) % 4:
                out.append(0)
            at = len(out)
            out.extend(out[p_old:p_old + 8 * n_old])
            for i in range(n_old):
                ptrs.append(at + 8 * i + 4)
            remap = {}
            for j, idx in enumerate(picks):
                t, p = struct.unpack_from(">II", gn.data, gp + 8 * idx)
                out.extend(struct.pack(">II", t, G(p)))
                ptrs.append(at + 8 * (n_old + j) + 4)
                remap[idx] = n_old + j
            return n_old + len(picks), at, remap

        nm, pm, mat_map = grow(n_mat, p_mat, used, gp_mat)
        nv, pv, vtx_map = grow(n_vtx, p_vtx, vtxs, gp_vtx)
        np_, pp, prim_map = grow(n_prim, p_prim, prims, gp_prim)
        for k, v in ((0, nm), (1, pm), (2, nv), (3, pv), (4, np_), (5, pp)):
            struct.pack_into(">I", out, O(k), v)
        # texture index inside each taken material: + character texture count
        for idx in used:
            mp = G(gn.u32(gp_mat + 8 * idx + 4))
            for w in range(28):
                if be32(out, mp + 4 * w) == 0x400C0101:
                    struct.pack_into(">I", out, mp + 4 * w + 4, be32(out, mp + 4 * w + 4) + len(ctex))
                    break
        struct.pack_into(">I", out, O(12), len(all_tex))
        # mesh sets: each sub-object's array gets the gear's sets of the same sub-object kind
        ps = be32(out, O(11))
        for k in range(be32(out, O(10))):
            sub = ps + 0x14 * k
            add = [s for kk, s in gear_sets if kk == k]
            if not add:
                continue
            n_set, p_set = be32(out, sub + 4), be32(out, sub + 8)
            while len(out) % 4:
                out.append(0)
            at = len(out)
            for s in add:  # gear first (the native order: board drawn before the body)
                s = bytearray(s)
                node, slot, mat, vtx, prim = struct.unpack_from(">5i", s, 0x10)
                struct.pack_into(">5i", s, 0x10, node, slot, mat_map[mat], vtx_map[vtx], prim_map[prim])
                out.extend(s)
            out.extend(out[p_set:p_set + 0x24 * n_set])
            struct.pack_into(">II", out, sub + 4, n_set + len(add), at)
            # texture list of the sub-object: add the gear textures
            n_t, p_t = be32(out, sub + 0xC), be32(out, sub + 0x10)
            tl = [be32(out, p_t + 4 * i) for i in range(n_t)]
            for idx in used:
                mp = G(gn.u32(gp_mat + 8 * idx + 4))
                for w in range(28):
                    if be32(out, mp + 4 * w) == 0x400C0101:
                        t = be32(out, mp + 4 * w + 4)
                        if t not in tl:
                            tl.append(t)
                        break
            at2 = len(out)
            for t in tl:
                out.extend(struct.pack(">I", t))
            struct.pack_into(">II", out, sub + 0xC, len(tl), at2)
        log(f"gear: {len(gear_sets)} mesh sets, materials {used}, textures +{len(gtex)}")

    while len(out) % 0x20:
        out.append(0)
    # chunk sizes: NGOB runs from its header to the end of the data
    ngob_at = c_from + delta
    struct.pack_into("<I", out, ngob_at + 4, len(out) - ngob_at - 8)
    ptrs = sorted(set(ptrs))
    nof0 = bytearray(b"NOF0" + b"\0" * 4 + struct.pack(">II", len(ptrs), 0) + b"".join(struct.pack(">I", p) for p in ptrs))
    while len(nof0) % 0x20:
        nof0.append(0)
    struct.pack_into("<I", nof0, 4, len(nof0) - 8)
    ngif = bytearray(cmodel[0][:ch.base])
    struct.pack_into(">I", ngif, 8 + 8, len(out))           # data size
    struct.pack_into(">I", ngif, 8 + 12, ch.base + len(out))  # NOF0 offset
    struct.pack_into(">I", ngif, 8 + 16, len(nof0))         # NOF0 size
    model = bytes(ngif) + bytes(out) + bytes(nof0) + ch.tail
    tex = write_tex_archive(ctex_files + (gtex_files if gear_sets else []))
    groups = [(t, [model, tex] if t == 0 else p) for t, p in ca]
    return write_archive(groups)


if __name__ == "__main__":
    args = [a for a in sys.argv[1:]]
    rebinds = []
    while "--rebind" in args:
        i = args.index("--rebind")
        a, b = args[i + 1].split(":")
        rebinds.append((int(a), int(b)))
        del args[i:i + 2]
    take = "--no-gear" not in args
    args = [a for a in args if a != "--no-gear"]
    char = open(args[0], "rb").read()
    gear = open(args[1], "rb").read() if args[1] != "-" else None
    open(args[2], "wb").write(compose(char, gear, rebinds, take))
    print("wrote", args[2])
