"""Exercise a standalone guest decrementer vector with our native runtime."""
import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
RUNNER = r"""
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "runtime.h"
static uint8_t mem1[0x6000];
uint8_t* ppc_mem_base_var = mem1;

uint64_t platform_now_ns(void) { return 0; }
void rt_thread_pin(int core) { (void)core; }
void rt_thread_start(int (*fn)(void*), void* arg) { (void)fn; (void)arg; }
void rt_fatal(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    exit(1);
}

/* Device, render and online services aren't exercised by this guest. */
uint32_t mmio_read(uint32_t addr, int size) {
    rt_fatal("Unexpected MMIO read at %x (%d bytes)", addr, size);
}
void mmio_write(uint32_t addr, uint32_t value, int size) {
    rt_fatal("Unexpected MMIO write at %x: %x (%d bytes)", addr, value, size);
}
void rt_log(const char* fmt, ...) { (void)fmt; }
void platform_sleep_ns(uint64_t ns) { (void)ns; }
void gx_tl(char type, uint32_t a) { (void)type; (void)a; }
size_t gx_gp_backlog(void) { return 0; }
int gx_det_deliver(void) { return 0; }
int gx_det_wg(void) { return 0; }
int di_det_busy(void) { return 0; }
int vi_det_idle(void) { return 0; }
int vi_det_time_moving(void) { return 0; }
int netplay_in_session(void) { return 0; }
void os_irq_retry(void) {}
void di_det_poll(void) {}
void gx_pipe_idle(void) {}
void profile_dump(void) {}
void render_dump(void) {}
void di_dump(void) {}
void dsp_dump(void) {}
void os_irq_dump(void) {}
void profile_register_thread(void) {}

static int external_pending;
int pi_external_pending(void) {
    if (!external_pending) return 0;
    external_pending = 0;  /* one scripted interrupt from the synthetic device */
    return 1;
}

static int run(int external) {
    const uint32_t vector = external ? 0x80000500 : 0x80000900;
    /* Relocate the synthetic handler from its compiled address to vector RAM. */
    st32(vector + 0, 0x7CD343A6);
    st32(vector + 4, 0x7C9A02A6);
    st32(vector + 8, 0x7CC000A6);
    st32(vector + 12, 0x38E01234);
    st32(vector + 16, 0x4C000064);
    Cpu cpu;
    cpu_init(&cpu);
    cpu.pc = 0x80004000;
    cpu.r[3] = cpu.msr | 0x8000;
    cpu.r[1] = 0x80006000;
    if (external) external_pending = 1;
    else rt_irq_raise(RT_IRQ_DEC);
    ppc_dispatch(&cpu);
    if (cpu.pc != 0 || cpu.lr != 0 || cpu.r[1] != 0x80006000 ||
        cpu.r[4] != 0x80004004 || cpu.r[5] != 0xA55A ||
        cpu.r[6] != 0 || cpu.r[7] != 0x1234 || cpu.msr != cpu.r[3]) {
        fprintf(stderr, "Unexpected exception state: pc=%x srr0=%x msr=%x handler=%x mark=%x\n",
                cpu.pc, cpu.r[4], cpu.msr, cpu.r[6], cpu.r[5]);
        return 1;
    }
    printf("%s resumed the interior instruction with PC and MSR restored\n",
           external ? "External interrupt" : "Decrementer");
    return 0;
}

int main(void) {
    sched_init();
    return run(0) || run(1);
}
"""


def fixture(path):
    entry = 0x80004000
    vector_template = 0x80005000
    sections = [
        (entry, [0x7C600124, 0x60A5A55A, 0x4E800020]),  # mtmsr r3; ori r5,r5,mark; blr
        (vector_template, [0x7CD343A6, 0x7C9A02A6, 0x7CC000A6, 0x38E00000, 0x4C000064]),
    ]
    image = bytearray(0x100)
    for index, (addr, words) in enumerate(sections):
        struct.pack_into(">I", image, index * 4, len(image))
        struct.pack_into(">I", image, 0x48 + index * 4, addr)
        struct.pack_into(">I", image, 0x90 + index * 4, len(words) * 4)
        image.extend(struct.pack(">" + "I" * len(words), *words))
    struct.pack_into(">I", image, 0xE0, entry)
    path.write_bytes(image)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", required=True, type=Path)
    cc = parser.parse_args().cc.resolve()
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        work = Path(tmp)
        disc = work / "synthetic.dol"
        fixture(disc)
        runner = work / "runner.c"
        runner.write_text(RUNNER)
        gen = work / "gen"
        subprocess.run([sys.executable, ROOT / "tools/recomp/edition.py", disc, gen], check=True)
        exe = work / "decrementer.exe"
        subprocess.run([cc, "-std=gnu11", "-DSR_STANDALONE_DOL", "-ffunction-sections", "-fdata-sections",
                        "-Iruntime/include", "-Iruntime/include/compat", "-Iruntime/src", "-Wl,--gc-sections", runner, *gen.glob("*.c"),
                        "runtime/src/cpu.c", "runtime/src/sched.c", "-o", exe], cwd=ROOT, check=True)
        subprocess.run([exe], timeout=5, check=True)


if __name__ == "__main__":
    main()
