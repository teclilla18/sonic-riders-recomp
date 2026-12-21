#!/usr/bin/env python3
"""Statically recompile a GameCube DOL plus its REL module into C.

usage: gcrecomp.py CONFIG_DIR BASEROM_DIR OUTDIR [--insns-per-file N]

Front end for the forked ZeldaWWHDRecomp translator (ppc2c.py, crlive.py, leaflocal.py):

- Function entries come from decomp-toolkit's analysis (CONFIG_DIR/symbols.txt and
  CONFIG_DIR/_Main/symbols.txt), which understands Metrowerks code: it finds functions through
  calls, data relocations and pointer tables. Branch targets that land inside another function are
  added as entries (a fixpoint, as upstream).
- Switch jump tables: Metrowerks emits them as tables of absolute code addresses in .data/.rodata
  (dtk names them jumptable_*). Each table's targets become labels of the function containing
  them, and an indirect `bctr` in that function switches over its targets.
- The REL is linked at a fixed address (REL_BASE): every relocation is applied here, the way
  OSLink would, and the runtime links the module at the same address (runtime/src/rel.c).
- Native replacements (HLE): CONFIG_DIR/hle.txt lists `ADDRESS NAME` lines; f_ADDRESS then calls the
  runtime's hle_NAME(c), and the game's code stays available as f_ADDRESS_orig.
- Code patches: CONFIG_DIR/patches.txt lists `ADDRESS before|after C-STATEMENT` lines (the statement
  in the translator's terms: c->r[n], c->f[n].ps0, ...; it is rewritten with the instruction's) and
  `decl C-DECLARATION` lines for runtime globals the statements use (emitted into funcs.h). Patches
  are the native form of Gecko code hooks; a runtime flag in the statement makes them switchable.

Output (all derived from the game: stays in build/, never committed):
  OUTDIR/funcs.h, OUTDIR/code_NNN.c, OUTDIR/table.c, OUTDIR/report.txt
"""
import argparse
import bisect
import collections
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
from gcbin import Dol, Rel, read_symbols  # noqa: E402
from ppc2c import translate, Unhandled  # noqa: E402
import ppc2c  # noqa: E402
import crlive  # noqa: E402
import leaflocal  # noqa: E402
import singleflow  # noqa: E402

CRLIVE = ppc2c.pass_on("WWHD_RECOMP_CRLIVE")
CR_CHECK = os.environ.get("WWHD_RECOMP_CR_CHECK", "0") == "1"
LEAF = ppc2c.pass_on("WWHD_RECOMP_LEAF")
NONLEAF = ppc2c.pass_on("WWHD_RECOMP_NONLEAF")
GQR_STATIC = ppc2c.pass_on("WWHD_RECOMP_GQR")
HOT = os.environ.get("RECOMP_HOT", "1") != "0"

# Where the REL module lives in guest memory: just above the 24 MiB of MEM1 (the runtime backs a few
# extra MiB there; development hardware had 48 MiB at these addresses). The game still loads and
# "links" its own copy from its heap, as on the console, so it keeps exactly its normal memory; the
# native OSLink points that copy's header at this pre-linked image (runtime/src/rel.c).
REL_BASE = 0x81800000


def sext(v, bits):
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


def branch_target(addr, w):
    op = w >> 26
    if op == 18 and not (w & 1):
        return (sext(w & 0x03FFFFFC, 26) + (0 if w & 2 else addr)) & 0xFFFFFFFF
    if op == 16 and not (w & 1):
        return (sext(w & 0xFFFC, 16) + (0 if w & 2 else addr)) & 0xFFFFFFFF
    return None



def write_if_changed(path, text):
    """Write only a changed file: an unchanged funcs.h kept its date, else every code file (all include it) and the
    runtime are compiled again on each update (10-30 minutes on a Steam Deck)."""
    if os.path.exists(path):
        with open(path) as f:
            if f.read() == text:
                return
    with open(path, "w") as f:
        f.write(text)

class Image:
    """All guest code: the DOL's text sections and the linked REL's executable section."""

    def __init__(self, dol, rel_img, rel_addrs, rel):
        self.regions = []  # (lo, hi, bytes)
        for lo, data in sorted(dol.text_sections()):
            if self.regions and self.regions[-1][1] == lo:  # merge .init and .text
                plo, _, pdata = self.regions.pop()
                self.regions.append((plo, lo + len(data), pdata + data))
            else:
                self.regions.append((lo, lo + len(data), data))
        self.rel_text = []
        for i, off, size, ex in rel.sections:
            if ex and size:
                lo = rel_addrs[i]
                data = rel_img[off:off + size]
                self.regions.append((lo, lo + size, data))
                self.rel_text.append((lo, lo + size))
        self.regions.sort()
        self.los = [r[0] for r in self.regions]

    def region(self, a):
        i = bisect.bisect_right(self.los, a) - 1
        if i >= 0 and a < self.regions[i][1]:
            return self.regions[i]
        return None

    def in_text(self, a):
        return self.region(a) is not None

    def word(self, a):
        lo, hi, data = self.region(a)
        return struct.unpack_from(">I", data, a - lo)[0]

    def region_end(self, a):
        return self.region(a)[1]


class GcRecompiler:
    def __init__(self, config_dir, baserom):
        self.config_dir = config_dir
        self.dol = Dol(os.path.join(baserom, "main.dol"))
        self.rel = Rel(os.path.join(baserom, "_Main.rel"))
        self.moves = self._load_moves(os.path.join(config_dir, "moves.txt"))
        rel_img, self.rel_addrs, self.rel_bss, self.rel_relocs = self.rel.link(REL_BASE, retarget=self._retarget)
        self._check_moves()
        self.rel_img = rel_img
        self.img = Image(self.dol, rel_img, self.rel_addrs, self.rel)

        self.entries = set()
        self.jt_targets = collections.defaultdict(set)  # function start -> case targets
        self.jt_count = 0
        self._load_dtk(os.path.join(config_dir, "symbols.txt"), rel=False)
        self._load_dtk(os.path.join(config_dir, "_Main", "symbols.txt"), rel=True)
        self.entries.add(self.dol.entry)
        self.hooks = {}  # address -> hle name
        hle = os.path.join(config_dir, "hle.txt")
        if os.path.exists(hle):
            for ln, line in enumerate(open(hle), 1):
                line = line.split("#")[0].strip()
                if not line:
                    continue
                addr, name = line.split()[:2]
                addr = int(addr, 16)
                if addr not in self.entries:
                    raise SystemExit("%s:%d: %08X is not a function entry" % (hle, ln, addr))
                self.hooks[addr] = name
                if name in ("OSSaveContext", "OSLoadContext"):  # context switches: no calling convention
                    leaflocal.NO_ABI.update({"f_%08X" % addr, "f_%08X_orig" % addr})
        self.patches = collections.defaultdict(lambda: ["", ""])  # address -> [before, after]
        self.patch_decls = []
        pf = os.path.join(config_dir, "patches.txt")
        if os.path.exists(pf):
            for ln, line in enumerate(open(pf), 1):
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                if line.startswith("decl "):
                    self.patch_decls.append(line[5:].strip())
                    continue
                addr, where, stmt = line.split(None, 2)
                if where not in ("before", "after"):
                    raise SystemExit("%s:%d: expected before/after" % (pf, ln))
                self.patches[int(addr, 16)][where == "after"] += " " + stmt
        self.imm_override = self._load_imm(os.path.join(config_dir, "imm.txt"))
        self.char_id_offsets, self.char_id_real = self._load_char_slots(os.path.join(config_dir, "char_slots.txt"))
        self._fixpoint()
        self._assign_jump_tables()

    # --- character slots (char_slots.txt): byte loads of a racer's character id go through char_id_seen() ---
    # "offset XX": the id byte's offset in the racer (every lbz with that displacement, except from the stack);
    # "real ADDRESS": a load that sees an added character's own id (all others see its base character's id).
    def _load_char_slots(self, path):
        offs, real = set(), set()
        if not os.path.exists(path):
            return offs, real
        for ln, line in enumerate(open(path), 1):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            kind, value = line.split()[:2]
            if kind == "offset":
                offs.add(int(value, 16))
            elif kind == "real":
                addr = int(value, 16)
                w = self.img.word(addr) if self.img.in_text(addr) else 0
                if w >> 26 != 34 or (w & 0xFFFF) not in offs:
                    raise SystemExit("%s:%d: %08X is not a byte load of a character id" % (path, ln, addr))
                real.add(addr)
            else:
                raise SystemExit("%s:%d: expected offset or real" % (path, ln))
        print("char_slots.txt: id offsets %s, %d loads see added ids" % (
            ",".join("%X" % o for o in sorted(offs)), len(real)), file=sys.stderr)
        return offs, real

    # --- immediate overrides (imm.txt): ADDRESS OLD NEW (hex) replaces an instruction's 16-bit immediate ---
    def _load_imm(self, path):
        out = {}
        if not os.path.exists(path):
            return out
        for ln, line in enumerate(open(path), 1):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            addr, old, new = (int(x, 16) for x in line.split())
            if not self.img.in_text(addr):
                raise SystemExit("%s:%d: %08X is not code" % (path, ln, addr))
            if self.img.word(addr) & 0xFFFF != old:
                raise SystemExit("%s:%d: %08X immediate is %04X, expected %04X" % (
                    path, ln, addr, self.img.word(addr) & 0xFFFF, old))
            out[addr] = new & 0xFFFF
        print("imm.txt: %d immediates overridden" % len(out), file=sys.stderr)
        return out

    # --- data moves (moves.txt): a REL data object placed elsewhere, every relocation retargeted ---
    def _load_moves(self, path):
        """`FROM SIZE TO CAPACITY NAME` (hex): the object at FROM (SIZE bytes) lives at TO instead, with room
        for CAPACITY bytes. The runtime copies the linked bytes over (loader.c) and may append records (gear
        tables). Lets a game table grow without patching every lis/addi pair by hand."""
        moves = []
        if os.path.exists(path):
            for ln, line in enumerate(open(path), 1):
                line = line.split("#")[0].strip()
                if not line:
                    continue
                f, size, to, cap, name = line.split()[:5]
                f, size, to, cap = (int(x, 16) for x in (f, size, to, cap))
                if cap < size:
                    raise SystemExit("%s:%d: capacity below size" % (path, ln))
                moves.append((f, size, to, cap, name))
        return moves

    def _retarget(self, t):
        for f, size, to, _, _ in self.moves:
            if f <= t < f + size:
                return t - f + to
        return t

    def _check_moves(self):
        """Every moved object must start above the REL bss, and no instruction may combine a moved high half
        with an unmoved low half (or the reverse): a shared `lis` would point the other access at the wrong
        place. A backward scan from each low-half relocation finds the `lis` that set its base register."""
        if not self.moves:
            return
        end = self.rel_bss + self.rel.bss_size
        for f, size, to, cap, name in self.moves:
            if to < end or to + cap > 0x81C00000:
                raise SystemExit("moves.txt: %s at %08X+%X must lie between %08X and 81C00000" % (name, to, cap, end))
        addrs, _, _ = self.rel.layout(REL_BASE)
        hi_at = {}
        lo = []
        counts = collections.Counter()
        for mod, sec, off, t, tsec, add in self.rel.relocations():
            if mod != self.rel.id:
                continue
            where, target = addrs[sec] + off, (addrs[tsec] + add) & 0xFFFFFFFF
            moved = self._retarget(target) != target
            if moved:
                counts[t] += 1
            if t in (5, 6):
                hi_at[where & ~3] = moved
            elif t in (3, 4):
                lo.append((where & ~3, moved, target))
            for fm, size, _, _, name in self.moves:
                if target == fm + size:
                    print("moves.txt: note: relocation at %08X points just past %s (left in place)" % (where, name))
        writers = {14, 15, 32, 33, 34, 35, 40, 41, 42, 43, 24, 25, 21, 23, 7, 28, 29}
        img = self.rel.raw
        bad = 0
        for where, moved, target in lo:
            p = where - REL_BASE
            if p < 0 or p + 4 > len(img):
                continue
            insn = struct.unpack_from(">I", img, p)[0]
            ra = (insn >> 16) & 31
            for back in range(1, 65):
                q = p - 4 * back
                if q < 0:
                    break
                w = struct.unpack_from(">I", img, q)[0]
                op, rd = w >> 26, (w >> 21) & 31
                if op == 18 or op == 19 and ((w >> 1) & 0x3FF) in (16, 528):  # b / blr / bctr: block start
                    break
                if rd != ra or not (op in writers or op == 31):
                    continue
                hm = hi_at.get(REL_BASE + q)
                if hm is not None and hm != moved:
                    print("moves.txt: %08X low half (%s, target %08X) uses the lis at %08X (%s)" % (
                        where, "moved" if moved else "not moved", target, REL_BASE + q, "moved" if hm else "not moved"))
                    bad += 1
                break
        if bad:
            raise SystemExit("moves.txt: %d shared high halves; pick another object or split the access" % bad)
        print("moves: %s" % ", ".join("%s %08X->%08X" % (m[4], m[0], m[2]) for m in self.moves),
              "| relocations retargeted by type:", dict(counts))

    # REL section names in dtk's symbols.txt -> REL section index
    REL_SECTIONS = {"text": 1, "rodata": 2, "data": 3, "bss": 4}

    def _addr(self, sym, rel):
        if not rel:
            return sym["addr"]
        sec = self.REL_SECTIONS[sym["section"]]
        return self.rel_addrs[sec] + sym["addr"]

    NO_ABI_NAMES = ("__restore_fpr", "__init_registers", "__OSLoadFPUContext", "OSLoadContext", "OSSwitchFPUContext",
                    "TRKLoadContext")

    def _load_dtk(self, path, rel):
        self.pending_jts = getattr(self, "pending_jts", [])
        self.trk_ranges = getattr(self, "trk_ranges", [])
        for s in read_symbols(path):
            # hand-written routines that set callee-saved registers on purpose: the FPR restore
            # routine (and its _restfpr_N entry labels) for the epilogue that calls it, register
            # set-up at boot, context and FPU context loads. A call there is not a calling-convention
            # call (leaflocal.py reloads every register after it).
            if s["name"] in self.NO_ABI_NAMES or s["name"].startswith("_restfpr_"):
                base, size = self._addr(s, rel), s["size"] or 4
                leaflocal.NO_ABI.update({"f_%08X" % a for a in range(base, base + size, 4)})
            if s["type"] == "function" and s["section"] in ("init", "text"):
                self.entries.add(self._addr(s, rel))
                if s["name"].startswith("TRK"):  # the MetroTRK debugger stub: never runs here
                    base = self._addr(s, rel)
                    self.trk_ranges.append((base, base + (s["size"] or 4)))
            elif s["type"] == "object" and s["size"] >= 4 and s["size"] % 4 == 0 and \
                    s["section"] in ("data", "rodata") and s["addr"] % 4 == 0:
                # candidate: dtk names only some switch tables jumptable_* (others keep names from
                # signatures, e.g. "@740"); _assign_jump_tables keeps the ones that are really tables
                self.pending_jts.append((self._addr(s, rel), s["size"], rel))

    def data_word(self, a, rel):
        if rel:
            return struct.unpack_from(">I", self.rel_img, a - REL_BASE)[0]
        return self.dol.word(a)

    def _assign_jump_tables(self):
        """A switch table: every word is a code address inside one function and not a function
        entry (tables of function pointers point at entries)."""
        for base, size, rel in self.pending_jts:
            words = [self.data_word(base + 4 * k, rel) for k in range(size // 4)]
            if not all(self.img.in_text(t) and t % 4 == 0 and t not in self.entries for t in words):
                continue
            funcs = {self.func_of(t) for t in words}
            if len(funcs) != 1:
                continue
            self.jt_count += 1
            self.jt_targets[funcs.pop()].update(words)

    def _bounds(self):
        self.sorted_entries = sorted(self.entries)

    def func_of(self, a):
        i = bisect.bisect_right(self.sorted_entries, a) - 1
        return self.sorted_entries[i] if i >= 0 else None

    def func_end(self, start):
        i = bisect.bisect_right(self.sorted_entries, start)
        end = self.img.region_end(start)
        if i < len(self.sorted_entries):
            end = min(end, self.sorted_entries[i])
        return end

    def _fixpoint(self):
        # every direct call target is an entry (Metrowerks' _savegpr_NN/_savefpr_NN helpers are
        # called in the middle of one routine that dtk sees as a single function)
        for lo, hi, data in self.img.regions:
            for i in range(0, hi - lo, 4):
                w = struct.unpack_from(">I", data, i)[0]
                if (w >> 26) == 18 and (w & 1):
                    t = (sext(w & 0x03FFFFFC, 26) + (0 if w & 2 else lo + i)) & 0xFFFFFFFF
                    if self.img.in_text(t):
                        self.entries.add(t)
        rounds = 0
        while True:
            self._bounds()
            new = set()
            for lo, hi, data in self.img.regions:
                for i in range(0, hi - lo, 4):
                    a = lo + i
                    t = branch_target(a, struct.unpack_from(">I", data, i)[0])
                    if t is None or not self.img.in_text(t) or t in self.entries:
                        continue
                    if self.func_of(t) != self.func_of(a):
                        new.add(t)
            rounds += 1
            if not new:
                break
            self.entries |= new
        self.fixpoint_rounds = rounds
        self._bounds()

    # --- callbacks used by ppc2c.translate ---
    imm_override = {}

    def branch(self, addr, tgt):
        if self.cur_start <= tgt < self.cur_end:
            self.labels.add(tgt)
            if tgt <= addr:
                return "PPC_LOOP(); goto L_%08X;" % tgt
            return "goto L_%08X;" % tgt
        if tgt in self.entries:
            return "MUSTTAIL return f_%08X(c);" % tgt
        return "c->pc = 0x%08Xu; MUSTTAIL return ppc_dispatch(c);" % tgt

    def call(self, addr, tgt):
        if tgt in self.entries:
            return "f_%08X(c);" % tgt
        return "c->pc = 0x%08Xu; ppc_dispatch(c);" % tgt

    def ret(self):
        return "return;"

    def indirect_jump(self, addr):
        targets = sorted(t for t in self.jt_targets.get(self.cur_start, ()) if self.cur_start <= t < self.cur_end)
        if targets:
            for t in targets:
                self.labels.add(t)
            back = any(t <= addr for t in targets)
            cases = " ".join("case 0x%08Xu: goto L_%08X;" % (t, t) for t in targets)
            return "%sswitch (c->ctr) { %s } c->pc = c->ctr; MUSTTAIL return ppc_dispatch(c);" % (
                "PPC_LOOP(); " if back else "", cases)
        # `lwzx rY, ...; mtctr rY; bctr` is Metrowerks' switch idiom: with no table found, it would
        # reach the dispatcher with a mid-function address at run time
        w1, w2 = self.img.word(addr - 4), self.img.word(addr - 8)
        if (w1 & 0xFC1FFFFF) == 0x7C0903A6 and w2 >> 26 == 31 and (w2 >> 1) & 0x3FF == 23:
            self.untabled_switches.append(addr)
        return "c->pc = c->ctr; MUSTTAIL return ppc_dispatch(c);"

    # --- emission ---
    def summary_of(self, start):
        """leaflocal.summarize over the function's struct-form statements, plus the next function
        when this one falls through into it (no side effects on the report counters)"""
        self.cur_start, self.cur_end = start, self.func_end(start)
        self.labels = set()
        stmts = []
        for a in range(start, self.cur_end, 4):
            try:
                s = translate(a, self.img.word(a), self)
            except Unhandled:
                s = "ppc_unimplemented(c, 0, 0);"
            if a in self.patches:
                pre, post = self.patches[a]
                s = "{%s %s%s }" % (pre, s, post)
            stmts.append(s)
        regs, callees, known = leaflocal.summarize(stmts)
        last = self.img.word(self.cur_end - 4)
        # the last instruction can continue into the next function unless it is b (no link), blr,
        # bctr or rfi
        ends = (last >> 26 == 18 and not (last & 1)) or last in (0x4E800020, 0x4E800420, 0x4C000064)
        if not ends:
            if self.cur_end < self.img.region_end(start):
                callees.add(("f_%08X_orig" if self.cur_end in self.hooks else "f_%08X") % self.cur_end)
            else:
                known = False
        if start in self.hooks:
            known = False
        return regs, callees, known

    def compute_summaries(self):
        saved = (self.unhandled, list(self.untabled_switches))
        funcs = {}
        for start in self.sorted_entries:
            funcs["f_%08X" % start] = self.summary_of(start)
        self.unhandled, self.untabled_switches = saved
        self.summary_count = leaflocal.solve_summaries(funcs)

    def emit_function(self, start):
        self.cur_start, self.cur_end = start, self.func_end(start)
        self.labels = set()
        body = []
        for a in range(start, self.cur_end, 4):
            w = self.img.word(a)
            try:
                s = translate(a, w, self)
            except Unhandled as e:
                self.unhandled[str(e)] += 1
                s = "ppc_unimplemented(c, 0x%08Xu, 0x%08Xu);" % (a, w)
            if a in self.patches:
                pre, post = self.patches[a]
                s = "{%s %s%s }" % (pre, s, post)
            body.append((a, w, s))
        hooked = start in self.hooks
        plain = hooked
        jts = {self.cur_start: (0, 0)}  # crlive only needs to know a bctr leaves the chunk
        if CRLIVE and not plain:
            live_after, fields = crlive.analyze(body, self.cur_start, self.cur_end, {}, branch_target, set())
            body = [(a, w, crlive.rewrite(s, fields[i], live_after[i], CR_CHECK, a)) for i, (a, w, s) in enumerate(body)]
            self.cr_stats[0] += sum(1 for f in fields if f is not None)
        del jts
        if singleflow.ENABLED and not plain:
            def call_keeps(a, w):
                t = branch_target(a, w & ~1)  # the call's target (branch_target skips linking branches)
                return (t is not None and t in self.entries and t not in self.hooks
                        and "f_%08X" % t not in leaflocal.NO_ABI)
            body, seen, done = singleflow.analyze_and_rewrite(body, self.cur_start, self.cur_end, branch_target,
                                                              call_keeps, self.patches)
            self.single_stats[0] += seen
            self.single_stats[1] += done
        fname = "f_%08X_orig" % start if hooked else "f_%08X" % start
        out = []
        if hooked:
            out.append("void f_%08X(Cpu* __restrict c) { hle_%s(c); }\n" % (start, self.hooks[start]))
        out += ["void %s(Cpu* __restrict c) {" % fname, "    PPC_ENTER(0x%08Xu);" % start]
        tail_wb = ""
        stmts = [s for _, _, s in body]
        if LEAF and not plain and leaflocal.eligible(stmts):
            prologue, stmts, tail_wb = leaflocal.transform(stmts)
            body = [(a, w, s) for (a, w, _), s in zip(body, stmts)]
            out += ["    %s" % p for p in prologue]
            self.leaf_count += 1
        elif NONLEAF and not plain:
            done = leaflocal.transform_nonleaf(stmts, [a for a, _, _ in body])
            if done:
                prologue, stmts, tail_wb = done
                body = [(a, w, s) for (a, w, _), s in zip(body, stmts)]
                out += ["    %s" % p for p in prologue]
                self.nonleaf_count += 1
        # a function that keeps r1 in a local: an interrupt delivered at a loop back-edge must see the
        # current stack pointer (its frame may already be below the struct's stale r1)
        if any("r1 = c->r[1]" in p for p in out[2:]):
            body = [(a, w, s.replace("PPC_LOOP();", "PPC_LOOP_R1(r1);")) for a, w, s in body]
        for a, w, s in body:
            if a in self.labels:
                out.append("L_%08X: ;" % a)
            out.append("    %s /* %08X: %08X */" % (s, a, w))
        if self.cur_end < self.img.region_end(start):
            nxt = ("f_%08X_orig" if self.cur_end in self.hooks else "f_%08X") % self.cur_end
            out.append("    %sMUSTTAIL return %s(c);" % (tail_wb + " " if tail_wb else "", nxt))
        else:
            out.append("    ppc_unimplemented(c, 0x%08Xu, 0); /* fell off end of text */" % self.cur_end)
        out.append("}")
        return "\n".join(out), len(body)

    def static_float_gqrs(self):
        """GQRs that always hold 0 (plain floats): no mtspr writes anything else to them. Writes that
        do not count: a value set by `li rS, 0` just before (the OS's start-up clear), writes inside
        natively replaced functions (OSLoadContext) and in the MetroTRK debugger stub (never runs).
        Threads' contexts start with GQRs cleared, and OSLoadContext only restores saved values."""
        hooked = [(a, self.func_end(a)) for a in self.hooks]
        skip = hooked + self.trk_ranges
        written = set()
        for lo, hi, data in self.img.regions:
            for i in range(0, hi - lo, 4):
                w = struct.unpack_from(">I", data, i)[0]
                if w >> 26 == 31 and (w >> 1) & 0x3FF == 467:
                    spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5)
                    if 912 <= spr <= 919 or 896 <= spr <= 903:
                        a = lo + i
                        if any(s0 <= a < s1 for s0, s1 in skip):
                            continue
                        rs = (w >> 21) & 31
                        j = i - 4
                        while j >= 0:  # back over the run of mtspr before it
                            p = struct.unpack_from(">I", data, j)[0]
                            if not (p >> 26 == 31 and (p >> 1) & 0x3FF == 467):
                                break
                            j -= 4
                        if j >= 0 and struct.unpack_from(">I", data, j)[0] == (0x38000000 | rs << 21):  # li rS, 0
                            continue
                        written.add((spr - 912) if spr >= 912 else (spr - 896))
        return sum(1 << n for n in range(8) if n not in written)

    def run(self, outdir, per_file):
        os.makedirs(outdir, exist_ok=True)
        self.unhandled = collections.Counter()
        self.cr_stats = [0, 0]
        self.hot_count = 0
        self.single_stats = [0, 0]
        self.leaf_count = self.nonleaf_count = 0
        self.untabled_switches = []
        self.summary_count = 0
        if NONLEAF and leaflocal.USE_SUMMARY:
            self.compute_summaries()
        # hot functions first, in the list's order (config/GXEE8P/hot_functions.txt, tools/hot_functions.py):
        # the code a race runs then sits together in the program. RECOMP_HOT=0 keeps address order.
        hot = []
        hot_path = os.path.join(self.config_dir, "hot_functions.txt")
        if HOT and os.path.exists(hot_path):
            seen = set()
            for line in open(hot_path):
                line = line.split("#")[0].strip()
                if not line:
                    continue
                a = int(line, 16)  # an entry, or an address inside a function (a caller's return address)
                f = self.func_of(a) if self.img.in_text(a) else None
                if f is not None and a < self.func_end(f) and f not in seen:
                    seen.add(f)
                    hot.append(f)
        hot_set = set(hot)
        order = hot + [e for e in self.sorted_entries if e not in hot_set]
        self.hot_count = len(hot)
        files, cur, n = [], [], 0
        for k, start in enumerate(order):
            src, count = self.emit_function(start)
            cur.append(src)
            n += count
            if n >= per_file or k + 1 == len(hot):  # the hot functions get files of their own
                files.append(cur)
                cur, n = [], 0
        if cur:
            files.append(cur)
        for i, funcs in enumerate(files):
            path = os.path.join(outdir, "code_%03d.c" % i)
            text = '#include "funcs.h"\n\n' + "\n\n".join(funcs) + "\n"
            if not os.path.exists(path) or open(path).read() != text:  # keep mtimes for ninja
                open(path, "w").write(text)
        self.write_headers(outdir)
        self.write_report(outdir, len(files))

    def write_headers(self, outdir):
        gqr = "#define PPC_GQR_STATIC_FLOAT 0x%02X\n" % self.static_float_gqrs() if GQR_STATIC else ""
        lines = ['#pragma once\n%s%s#include "ppc.h"\n' % ("#define PPC_CR_CHECK 1\n" if CR_CHECK else "", gqr)]
        for e in self.sorted_entries:
            lines.append("void f_%08X(Cpu* __restrict c);" % e)
        if self.patch_decls:
            lines.append("\n/* runtime state used by code patches (config/GXEE8P/patches.txt) */")
            lines += self.patch_decls
        if self.char_id_offsets:
            lines.append("\n/* character slots (config/GXEE8P/char_slots.txt, runtime/src/char_slots.c) */")
            lines.append("uint32_t char_id_seen(uint32_t id, uint32_t ea, uint32_t site);")
        lines.append("\n/* native replacements (config/GXEE8P/hle.txt) */")
        for a, name in sorted(self.hooks.items()):
            lines.append("void f_%08X_orig(Cpu* __restrict c);\nvoid hle_%s(Cpu* c);" % (a, name))
        write_if_changed(os.path.join(outdir, "funcs.h"), "\n".join(lines) + "\n")

        t = ['#include "funcs.h"\n#include "recomp_table.h"\n']
        t.append("const RecompEntry g_recomp_funcs[] = {")
        t += ["    {0x%08Xu, f_%08X}," % (e, e) for e in self.sorted_entries]
        t.append("};\nconst unsigned g_recomp_func_count = %d;" % len(self.sorted_entries))
        t.append("const RecompHle g_recomp_hle[] = {")
        t += ['    {0x%08Xu, "%s", f_%08X_orig},' % (a, n, a) for a, n in sorted(self.hooks.items())]
        t.append("    {0u, 0, 0}};\nconst unsigned g_recomp_hle_count = %d;" % len(self.hooks))
        t.append("const uint32_t g_recomp_entry_point = 0x%08Xu;" % self.dol.entry)
        t.append("const uint32_t g_rel_base = 0x%08Xu, g_rel_bss = 0x%08Xu, g_rel_bss_size = 0x%08Xu;" % (
            REL_BASE, self.rel_bss, self.rel.bss_size))
        t.append("const RecompMove g_data_moves[] = {%s{0u, 0u, 0u, 0u}};\nconst unsigned g_data_move_count = %d;" % (
            "".join("{0x%08Xu, 0x%08Xu, 0x%08Xu, 0x%08Xu}, " % m[:4] for m in self.moves), len(self.moves)))
        t.append("const uint32_t g_rel_prolog = 0x%08Xu;" % (self.rel_addrs[self.rel.prolog_section] + self.rel.prolog))
        t.append("const RecompRange g_code_ranges[] = {%s};\nconst unsigned g_code_range_count = %d;" % (
            ", ".join("{0x%08Xu, 0x%08Xu}" % (lo, hi) for lo, hi, _ in self.img.regions), len(self.img.regions)))
        write_if_changed(os.path.join(outdir, "table.c"), "\n".join(t) + "\n")

    def write_report(self, outdir, nfiles):
        with open(os.path.join(outdir, "report.txt"), "w") as f:
            f.write("REL linked at %08X (bss %08X, %d relocations), prolog %08X\n" % (
                REL_BASE, self.rel_bss, len(self.rel_relocs),
                self.rel_addrs[self.rel.prolog_section] + self.rel.prolog))
            for lo, hi, _ in self.img.regions:
                f.write("code %08X-%08X\n" % (lo, hi))
            f.write("functions: %d (fixpoint rounds %d)\nfiles: %d\n" % (
                len(self.sorted_entries), self.fixpoint_rounds, nfiles))
            f.write("jump tables: %d, case targets: %d\n" % (self.jt_count, sum(len(v) for v in self.jt_targets.values())))
            f.write("native replacements: %d\n" % len(self.hooks))
            f.write("switch dispatches without a jump table: %d%s\n" % (
                len(self.untabled_switches), "".join(" %08X" % a for a in self.untabled_switches[:40])))
            f.write("CR writers rewritten: %d\nleaf functions in locals: %d\nnon-leaf in locals: %d\n" % (
                self.cr_stats[0], self.leaf_count, self.nonleaf_count))
            f.write("hot functions emitted first: %d\n" % self.hot_count)
            f.write("functions with a register summary (calls to them sync only those): %d\n" % self.summary_count)
            f.write("round25 multiplier operands: %d, left out as already single precision: %d%s\n" % (
                self.single_stats[0], self.single_stats[1], " (checking build)" if singleflow.CHECK else ""))
            f.write("unhandled instruction kinds (op=0: zero/data words inside function ranges, never run):\n")
            for k, v in self.unhandled.most_common():
                f.write("  %6d  %s\n" % (v, k))
            for note in ppc2c.REPORT_NOTES:
                f.write("note: %s\n" % note)
        print("recompiled %d functions into %d files (details: %s)" % (
            len(self.sorted_entries), nfiles, os.path.join(outdir, "report.txt").replace("\\", "/")))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("config_dir")
    ap.add_argument("baserom")
    ap.add_argument("outdir")
    ap.add_argument("--insns-per-file", type=int, default=20000)
    a = ap.parse_args()
    GcRecompiler(a.config_dir, a.baserom).run(a.outdir, a.insns_per_file)
