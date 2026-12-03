"""Translate a relinked DOL to native C with an entry at every instruction.

An edition built with a different SDK can change LR, switch stacks and return
from exceptions. Its control flow cannot rely on the host function call stack.
"""
import argparse
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from gcbin import Dol
from ppc2c import translate, Unhandled

# Bound compiler memory on large editions. Each page can enter at any offset.
PAGE_WORDS = 128
PAGES_PER_FILE = 96


class Page:
    imm_override = {}

    def __init__(self, base, end):
        self.base = base
        self.end = end

    def branch(self, addr, target):
        if addr < target < self.end:
            return "goto L_%08X;" % target
        return "c->pc = 0x%08Xu; return;" % target

    call = branch

    def ret(self):
        return "c->pc = c->lr & ~3u; return;"

    def indirect_jump(self, addr):
        return "c->pc = c->ctr & ~3u; return;"

    def indirect_call(self, src, return_address):
        return "c->pc = %s & ~3u; c->lr = 0x%08Xu; return;" % (src, return_address)


def write(path, source):
    if not path.exists() or path.read_text() != source:
        path.write_text(source)


def emit_page(base, code, vector_addi):
    page = Page(base, base + len(code))
    out = ["void page_%08X(Cpu* c) {" % base, "    switch (c->pc) {"]
    for off in range(0, len(code), 4):
        addr = base + off
        out.append("    case 0x%08Xu: goto L_%08X;" % (addr, addr))
    out += ["    default: ppc_unimplemented(c, c->pc, 0); return;", "    }"]
    for i, (word,) in enumerate(struct.iter_unpack(">I", code)):
        addr = base + 4 * i
        try:
            statement = translate(addr, word, page)
            if addr in vector_addi:
                dest, src = (word >> 21) & 31, (word >> 16) & 31
                value = "c->r[%d]" % src if src else "0u"
                statement = "c->r[%d] = %s + edition_vector_imm(c, 0x%08Xu, 0x%04Xu);" % (
                    dest, value, addr, word & 0xffff)
            # Yield after mtmsr so pending interrupts see the next instruction.
            if word >> 26 == 31 and (word >> 1) & 1023 == 146:
                statement += " c->pc = 0x%08Xu; return;" % (addr + 4)
        except Unhandled:
            statement = "ppc_unimplemented(c, 0x%08Xu, 0x%08Xu);" % (addr, word)
        out.append("L_%08X: { %s }" % (addr, statement))
    out += ["    c->pc = 0x%08Xu;" % page.end, "}"]
    return "\n".join(out)



def copied_vector_templates(base, text):
    """Find relocatable exception prologues that save a GPR to SPRG3."""
    words = [word for (word,) in struct.iter_unpack(">I", text)]
    for start, word in enumerate(words):
        if word & 0xfc1fffff != 0x7c1343a6:
            continue
        limit = min(start + 64, len(words))
        end = next((i + 1 for i in range(start + 1, limit) if words[i] == 0x4c000064), None)
        if end is None:
            continue
        valid = True
        for i in range(start, end):
            word = words[i]
            opcode = word >> 26
            if opcode in (16, 18):
                bits = 26 if opcode == 18 else 16
                disp = word & ((1 << bits) - 4)
                disp = (disp ^ (1 << (bits - 1))) - (1 << (bits - 1))
                if word & 3 or not start <= i + disp // 4 < end:
                    valid = False
                    break
            elif opcode == 19 and (word >> 1) & 1023 in (16, 528):
                valid = False
                break
        if valid:
            yield base + start * 4, words[start:end]

def generate(dol_path, out):
    dol = Dol(dol_path)
    out.mkdir(parents=True, exist_ok=True)
    pages = []
    chunks = []
    sources = []
    count = 0
    ranges = []
    templates = []
    for base, text in sorted(dol.text_sections()):
        ranges.append((base, base + len(text), len(pages)))
        section_templates = list(copied_vector_templates(base, text))
        templates.extend(section_templates)
        vector_addi = {addr + i * 4 for addr, words in section_templates
                       for i, word in enumerate(words) if word >> 26 == 14}
        for off in range(0, len(text), PAGE_WORDS * 4):
            addr = base + off
            code = text[off:off + PAGE_WORDS * 4]
            chunks.append(emit_page(addr, code, vector_addi))
            pages.append(addr)
            count += len(code) // 4
            if len(chunks) == PAGES_PER_FILE:
                sources.append(chunks)
                chunks = []
    if chunks:
        sources.append(chunks)
    for i, chunks in enumerate(sources):
        write(out / ("code_%03d.c" % i), '#include "funcs.h"\n' + "\n".join(chunks) + "\n")
    # A rebuild with fewer pages must not link translation units from an old run.
    names = {"code_%03d.c" % i for i in range(len(sources))}
    for old in out.glob("code_*.c"):
        if old.name not in names:
            old.unlink()
    write(out / "funcs.h", '#pragma once\n#include "ppc.h"\n'
          'uint32_t edition_vector_imm(Cpu*, uint32_t, uint32_t);\n' +
          "\n".join("void page_%08X(Cpu*);" % a for a in pages) + "\n")
    table = ['#include "funcs.h"', '#include "recomp_table.h"', "const RecompEntry g_recomp_funcs[] = {"]
    table += ["    {0x%08Xu, page_%08X}," % (a, a) for a in pages]
    table += ["};", "const unsigned g_recomp_func_count = %d;" % len(pages),
              "const RecompHle g_recomp_hle[] = {{0, 0, 0}};", "const unsigned g_recomp_hle_count = 0;",
              "const uint32_t g_recomp_entry_point = 0x%08Xu;" % dol.entry,
              "const uint32_t g_rel_base = 0, g_rel_bss = 0, g_rel_bss_size = 0, g_rel_prolog = 0;",
              "const RecompRange g_code_ranges[] = {"]
    table += ["    {0x%08Xu, 0x%08Xu}," % (lo, hi) for lo, hi, _ in ranges]
    table += ["};", "const unsigned g_code_range_count = %d;" % len(ranges),
              "PpcFunc edition_lookup(uint32_t pc) {", "    if (pc & 3) return 0;"]
    for lo, hi, idx in ranges:
        table.append("    if (pc >= 0x%08Xu && pc < 0x%08Xu) return g_recomp_funcs[%d + (pc - 0x%08Xu) / %d].fn;"
                     % (lo, hi, idx, lo, PAGE_WORDS * 4))
    table += ["    return 0;", "}"]
    table += ["uint32_t edition_copied_vector(uint32_t pc, uint32_t* end) {"]
    for addr, words in templates:
        table.extend(["    {",
                      "        static const uint32_t words[] = {%s};" %
                      ", ".join("0x%08Xu" % word for word in words),
                      "        unsigned i = 0;",
                      "        for (; i < sizeof words / sizeof words[0]; ++i) {",
                      "            uint32_t mask = words[i] >> 26 == 14 ? 0xffff0000u : ~0u;",
                      "            if ((ld32(pc + i * 4) ^ words[i]) & mask) break;",
                      "        }",
                      "        if (i == sizeof words / sizeof words[0]) {",
                      "            *end = 0x%08Xu;" % (addr + len(words) * 4),
                      "            return 0x%08Xu;" % addr, "        }", "    }"])
    table += ["    (void)pc; (void)end;", "    return 0;", "}"]
    write(out / "table.c", "\n".join(table) + "\n")
    report = "%d instructions, %d entry pages, %d C files" % (count, len(pages), len(sources))
    write(out / "report.txt", report + "\n")
    print(report)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("dol", type=Path)
    ap.add_argument("output", type=Path)
    args = ap.parse_args()
    generate(args.dol, args.output)
