"""Find the game's per-character tables: every place where a racer's character id indexes data or is compared.

Reads the recompiled code (build/gen/code_*.c: every instruction with its address and its word, relocations
resolved) and follows the id from its loads (byte at +0xBA / +0xBF of the racer, and the id passed in a register to
the functions it is handed to) through register arithmetic, per function in address order (a simple, conservative
data flow: branches are ignored, a register keeps its last value). Reports:
  table   <function> <instruction>  base <address>  row <bytes>  access <size>  (+ the displacement used)
  compare <function> <instruction>  id <op> <value>
  store   <function> <instruction>  the id written to <offset>(rN)  (copies into other structs: follow by hand)
Used to grow every per-character table for added characters (docs/notes/custom-characters.md, "Character slots").
Output is facts about addresses and sizes only (no code), and goes to stdout.

    py -3 -I tools/char_table_scan.py [build/gen] [--offsets BA,BF]
"""
import glob
import os
import re
import sys
from collections import defaultdict

LINE = re.compile(r"/\* ([0-9A-F]{8}): ([0-9A-F]{8}) \*/")
FUNC = re.compile(r"^void f_([0-9A-F]{8})\(")


def sext16(v):
    return v - 0x10000 if v & 0x8000 else v


def load_code(gen):
    funcs = {}
    for path in sorted(glob.glob(os.path.join(gen, "code_*.c"))):
        cur = None
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                m = FUNC.match(line)
                if m:
                    cur = int(m.group(1), 16)
                    funcs[cur] = []
                    continue
                if cur is None:
                    continue
                for a, w in LINE.findall(line):
                    funcs[cur].append((int(a, 16), int(w, 16)))
    for k in funcs:
        funcs[k] = sorted(set(funcs[k]))
    return funcs


# register value kinds: ("c", value) constant; ("t", scale, off) id * scale + off;
# ("a", base, scale, off) address base + id * scale + off; None unknown
def scan(funcs, offsets):
    tables, compares, stores = [], [], []
    param_taint = defaultdict(set)  # callee -> {arg register}
    for _round in range(4):
        new_params = defaultdict(set)
        for fa, insns in funcs.items():
            regs = [None] * 32
            for r in param_taint.get(fa, ()):
                regs[r] = ("t", 1, 0)
            for a, w in insns:
                op = w >> 26
                d, ra, rb = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
                imm = sext16(w & 0xFFFF)
                uimm = w & 0xFFFF

                def get(r):
                    return regs[r]

                def table(kind_size, base_kind, disp, store=False):
                    _, base, scale, off = base_kind
                    tables.append((fa, a, base + off + disp, scale, kind_size, store))

                if op == 15:  # addis / lis
                    regs[d] = ("c", (uimm << 16) & 0xFFFFFFFF) if ra == 0 else (
                        ("c", (get(ra)[1] + (uimm << 16)) & 0xFFFFFFFF) if get(ra) and get(ra)[0] == "c" else None)
                elif op == 14:  # addi / li
                    s = get(ra) if ra else ("c", 0)
                    if s is None:
                        regs[d] = None
                    elif s[0] == "c":
                        regs[d] = ("c", (s[1] + imm) & 0xFFFFFFFF)
                    elif s[0] == "t":
                        regs[d] = ("t", s[1], s[2] + imm)
                    else:
                        regs[d] = ("a", s[1], s[2], s[3] + imm)
                elif op == 24:  # ori
                    s = get(d)  # rS is in the d field
                    regs[ra] = ("c", s[1] | uimm) if s and s[0] == "c" else (s if uimm == 0 else None)
                elif op == 7:  # mulli
                    s = get(ra)
                    regs[d] = ("t", s[1] * imm, s[2] * imm) if s and s[0] == "t" else None
                elif op == 21:  # rlwinm
                    s = get(d)
                    sh, mb, me = (w >> 11) & 31, (w >> 6) & 31, (w >> 1) & 31
                    if s and s[0] == "t":
                        if me == 31 - sh and mb <= 24:
                            regs[ra] = ("t", s[1] << sh, s[2] << sh)
                        elif sh == 0:
                            regs[ra] = s
                        elif mb + sh <= 32 and me == 31 - sh + 0 or (mb >= 32 - sh - 8 and me <= 31 - sh + 32):
                            regs[ra] = ("t", s[1] << sh, s[2] << sh)
                        else:
                            regs[ra] = None
                    else:
                        regs[ra] = None
                elif op in (10, 11):  # cmpli / cmpi
                    s = get(ra)
                    if s and s[0] == "t" and s[1] == 1:
                        compares.append((fa, a, "u" if op == 10 else "s", (uimm if op == 10 else imm) - s[2]))
                elif op == 31:
                    xo = (w >> 1) & 0x3FF
                    if xo == 266:  # add
                        x, y = get(ra), get(rb)
                        if x and y and x[0] == "c" and y[0] == "t":
                            regs[d] = ("a", x[1], y[1], y[2])
                        elif x and y and x[0] == "t" and y[0] == "c":
                            regs[d] = ("a", y[1], x[1], x[2])
                        elif x and y and x[0] == "t" and y[0] == "t":
                            regs[d] = ("t", x[1] + y[1], x[2] + y[2])
                        elif x and y and x[0] == "a" and y[0] == "c":
                            regs[d] = ("a", x[1] + y[1], x[2], x[3])
                        elif x and y and x[0] == "c" and y[0] == "a":
                            regs[d] = ("a", y[1] + x[1], y[2], y[3])
                        elif x and y and x[0] == "c" and y[0] == "c":
                            regs[d] = ("c", (x[1] + y[1]) & 0xFFFFFFFF)
                        else:
                            regs[d] = None
                    elif xo == 444:  # or (mr)
                        regs[ra] = get(d) if d == rb else None
                    elif xo in (954, 922):  # extsb / extsh
                        regs[ra] = get(d)
                    elif xo in (87, 279, 343, 23, 535, 599, 151, 407, 215, 663, 727):  # indexed loads / stores
                        x, y = get(ra) if ra else ("c", 0), get(rb)
                        size = {87: 1, 279: 2, 343: 2, 23: 4, 535: 4, 599: 8, 151: 4, 407: 2, 215: 1, 663: 4, 727: 8}[xo]
                        store = xo in (151, 407, 215, 663, 727)
                        for p, q in ((x, y), (y, x)):
                            if p and q and p[0] == "c" and q[0] == "t":
                                tables.append((fa, a, p[1] + q[2], q[1], size, store))
                                break
                            if p and q and p[0] == "a" and q[0] == "c":
                                tables.append((fa, a, p[1] + p[3] + q[1], p[2], size, store))
                                break
                        if store and get(d) and get(d)[0] == "t" and get(d)[1] == 1:
                            stores.append((fa, a, "indexed", ra))
                        if not store:
                            regs[d] = None
                    elif xo == 0 or xo == 32:  # cmp / cmpl
                        x, y = get(ra), get(rb)
                        if x and y and x[0] == "t" and y[0] == "c":
                            compares.append((fa, a, "reg", y[1]))
                    else:
                        if xo not in (0, 32, 1014, 86, 54, 470, 278, 246):
                            # anything else writing rD clears it (conservative)
                            regs[d] = None
                            regs[ra] = None if xo in (24, 28, 60, 124, 284, 316, 412, 476, 536, 792, 824) else regs[ra]
                elif op in (32, 34, 40, 42, 48, 50):  # lwz lbz lhz lha lfs lfd
                    size = {32: 4, 34: 1, 40: 2, 42: 2, 48: 4, 50: 8}[op]
                    s = get(ra) if ra else None
                    if s and s[0] == "a":
                        table(size, s, imm)
                    if op == 34 and (imm & 0xFFFF) in offsets:
                        regs[d] = ("t", 1, 0)
                    elif op in (48, 50):
                        pass  # FPR destination
                    else:
                        regs[d] = None
                elif op in (36, 38, 44, 52, 54):  # stw stb sth stfs stfd
                    size = {36: 4, 38: 1, 44: 2, 52: 4, 54: 8}[op]
                    s = get(ra) if ra else None
                    if s and s[0] == "a":
                        table(size, s, imm, True)
                    v = get(d)
                    if op in (36, 38, 44) and v and v[0] == "t" and v[1] == 1 and v[2] == 0:
                        stores.append((fa, a, f"{imm & 0xFFFF:#x}(r{ra})", size))
                elif op in (33, 35, 41, 43):  # update forms
                    regs[d] = None
                    regs[ra] = None
                elif op == 18:  # b / bl
                    if w & 1:
                        tgt = (a + (((w & 0x3FFFFFC) ^ 0x2000000) - 0x2000000)) & 0xFFFFFFFF if not (w & 2) else 0
                        for r in range(3, 11):
                            v = regs[r]
                            if v and v[0] == "t" and v[1] == 1 and v[2] == 0:
                                new_params[tgt].add(r)
                        for r in (0,) + tuple(range(3, 13)):
                            regs[r] = None
                elif op == 16 or op == 19:
                    pass
                elif op in (12, 13, 8, 20, 25, 26, 27, 28, 29, 23, 9, 3, 2):
                    tgt = ra if op in (24, 25, 26, 27, 28, 29, 20, 23) else d
                    regs[tgt] = None
        changed = False
        for k, v in new_params.items():
            if not v <= param_taint[k]:
                param_taint[k] |= v
                changed = True
        if not changed:
            break
        tables.clear(); compares.clear(); stores.clear()
    return tables, compares, stores, param_taint


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    gen = args[0] if args else "build/gen"
    offs = {0xBA, 0xBF}
    for a in sys.argv[1:]:
        if a.startswith("--offsets="):
            offs = {int(x, 16) for x in a.split("=", 1)[1].split(",")}
    funcs = load_code(gen)
    tables, compares, stores, params = scan(funcs, offs)
    by_table = defaultdict(list)
    for fa, a, base, scale, size, store in tables:
        if scale > 0 and 0x80000000 <= base < 0x81C00000:
            by_table[(base, scale)].append((fa, a, size, store))
    print(f"# {len(funcs)} functions, {len(by_table)} tables, {len(compares)} compares, {len(stores)} id stores, "
          f"{sum(len(v) for v in params.values())} id parameters")
    for (base, scale), uses in sorted(by_table.items()):
        kinds = sorted({u[2] for u in uses})
        w = "W" if any(u[3] for u in uses) else "R"
        fns = sorted({u[0] for u in uses})
        print(f"table {base:08X} row {scale:#x} access {kinds} {w} rows17 {base + 17 * scale:08X} "
              f"uses {len(uses)} in " + " ".join(f"f_{f:08X}" for f in fns[:8]) + (" ..." if len(fns) > 8 else ""))
    for fa, a, kind, v in compares:
        print(f"compare f_{fa:08X} {a:08X} id {kind} {v}")
    for fa, a, where, size in stores:
        print(f"store f_{fa:08X} {a:08X} {where} {size}")


if __name__ == "__main__":
    main()
