/* CPU-side runtime for recompiled code: dispatch, supervisor state, timebase, diagnostics. */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "recomp_table.h"
#include "runtime.h"

int g_ppc_trace;
volatile uint32_t g_ppc_cur_fn, g_ppc_cur_lr;
uint8_t* g_mod_hook_flags;

#ifdef SR_STANDALONE_DOL
static _Thread_local struct {
    const Cpu* cpu;
    uint32_t vector, source, end;
} t_vector;

uint32_t edition_vector_imm(Cpu* c, uint32_t addr, uint32_t original) {
    if (t_vector.cpu == c && addr >= t_vector.source && addr < t_vector.end)
        original = ld32(t_vector.vector + addr - t_vector.source);
    return (uint32_t)(int32_t)(int16_t)original;
}
#endif

/* ---- dispatch: guest address -> recompiled function ---- */
extern int g_hudtask_debug;  /* SR_HUDTASK=1: gx_fifo.c marks which guest task draws (debug, presentation only) */
void gx_hudtask_check(uint32_t target);
void ppc_dispatch(Cpu* c) {
#ifdef SR_STANDALONE_DOL
    extern PpcFunc edition_lookup(uint32_t pc);
    const uint32_t return_pc = c->lr & ~3u;
    uint32_t last_pc = 0;
    unsigned repeats = 0, snapshots = 0;
    do {
        uint32_t pc = c->pc;
        if (!(c->msr & 0x20) && pc < MEM1_SIZE) pc |= 0x80000000u;
        PpcFunc fn = edition_lookup(pc);
        if (!fn && pc >= 0x80000100u && pc <= 0x80001700u && !(pc & 0xff)) {
            /* A guest may copy its vector from DOL text during startup. */
            extern uint32_t edition_copied_vector(uint32_t pc, uint32_t* end);
            uint32_t end;
            uint32_t source = edition_copied_vector(pc, &end);
            if (source) {
                t_vector.cpu = c;
                t_vector.vector = pc;
                t_vector.source = source;
                t_vector.end = end;
                pc = source;
                fn = edition_lookup(pc);
            }
        }
        if (t_vector.cpu == c && (pc < t_vector.source || pc >= t_vector.end))
            t_vector.cpu = NULL;
        if (!fn) rt_fatal("Standalone dispatch to %08X (lr %08X, MEM1 word %08X)", pc, c->lr,
                          pc - 0x80000000u < MEM1_SIZE ? ld32(pc) : 0);
        c->pc = pc;
        PPC_ENTER(pc);
        if (c->pc == pc && (c->msr & 0x8000u) && pi_external_pending())
            ppc_enter_exception(c, 0x500u);
        if (c->pc == pc) fn(c);
        if (g_ppc_trace) {
            if (pc == last_pc) {
                if (++repeats == 1024 && snapshots++ < 12)
                    rt_log("[edition] repeating PC %08X LR %08X CTR %08X MSR %08X SRR0 %08X SRR1 %08X PI %08X/%08X",
                           pc, c->lr, c->ctr, c->msr, ppc_mfspr(c, 26), ppc_mfspr(c, 27),
                           mmio_read(0xcc003000u, 4), mmio_read(0xcc003004u, 4));
            } else {
                repeats = 0;
                last_pc = pc;
            }
        }
    } while (c->pc != return_pc);
    if (t_vector.cpu == c) t_vector.cpu = NULL;
#else
    uint32_t a = c->pc;
    if (g_hudtask_debug) gx_hudtask_check(a);
    unsigned lo = 0, hi = g_recomp_func_count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (g_recomp_funcs[mid].addr < a) lo = mid + 1; else hi = mid;
    }
    if (lo < g_recomp_func_count && g_recomp_funcs[lo].addr == a) {
        g_recomp_funcs[lo].fn(c);
        return;
    }
    rt_fatal("dispatch to %08X: not a function entry (lr %08X)", a, c->lr);
#endif
}

void ppc_host_call(Cpu* c, PpcFunc fn) { fn(c); }
void ppc_mod_run(Cpu* c) { ppc_dispatch(c); }

void ppc_unimplemented(Cpu* c, uint32_t addr, uint32_t insn) {
    rt_fatal("unimplemented instruction %08X at %08X (lr %08X)", insn, addr, c->lr);
}
void ppc_trap(Cpu* c, uint32_t addr) { rt_fatal("trap at %08X (lr %08X)", addr, c->lr); }
/* function-entry ring buffer (SR_WATCHDOG=seconds turns it on; dumped by the watchdog) */
#define TRACE_RING 4096
static volatile uint32_t g_trace_ring[TRACE_RING];
static volatile unsigned g_trace_pos;
#ifdef SR_STANDALONE_DOL
#define CAPTURE_MAX 200000
static uint32_t g_capture[CAPTURE_MAX];
static volatile unsigned g_capture_pos;
static volatile int g_capture_on;
#endif
/* SR_TRACE_MIN=<hex>: record only functions at or above that address (e.g. 81800000: the game's REL code, without
 * the SDK's per-frame drawing loop), and dump the whole ring */
uint32_t g_trace_min;
void ppc_trace_enter(uint32_t addr) {
    if (addr < g_trace_min) return;
#ifdef SR_STANDALONE_DOL
    unsigned pos = g_trace_pos;
    if (pos && g_trace_ring[(pos - 1) % TRACE_RING] == addr) return;
    if (g_capture_on && g_capture_pos < CAPTURE_MAX) g_capture[g_capture_pos++] = addr;
#endif
    g_trace_ring[g_trace_pos++ % TRACE_RING] = addr;
}

#ifdef SR_STANDALONE_DOL
/* SR_TRACE_AFTER_DVD=1: every finished disc read restarts a capture of the next code pages entered; the
 * watchdog writes the last capture to trace_after_dvd.txt (what the guest did after its final read). */
void cpu_capture_restart(void) {
    static int on = -1;
    if (on < 0) on = getenv("SR_TRACE_AFTER_DVD") != NULL;
    if (!on) return;
    g_capture_pos = 0;
    g_capture_on = 1;
}
void cpu_capture_write(void) {
    if (!g_capture_on) return;
    FILE* f = fopen("trace_after_dvd.txt", "w");
    if (!f) return;
    unsigned n = g_capture_pos;
    for (unsigned i = 0; i < n; i++) fprintf(f, "%08X\n", g_capture[i]);
    fclose(f);
    rt_log("[trace] wrote %u page entries after the last disc read to trace_after_dvd.txt", n);
}
#endif

void ppc_float_report(uint32_t addr, double ref, double got) {
    static int n;
    if (n++ < 20) rt_log("[floatcheck] %08X: double-then-single %.9g, single %.9g", addr, ref, got);
}

void ppc_sum_report(uint32_t site, int reg) {
    static int n;
    if (n++ < 20) rt_log("[sumcheck] the call at %08X changed %s%d outside its register summary", site, reg < 32 ? "r" : "f",
                         reg & 31);
}
/* the last n function entries, newest first (debug tools: trace_loads.c) */
int cpu_trace_recent(uint32_t* out, int n) {
    unsigned p = g_trace_pos;
    int k = 0;
    for (int i = 1; i <= TRACE_RING && k < n; i++) {
        uint32_t a = g_trace_ring[(p - i) % TRACE_RING];
        if (a) out[k++] = a;
    }
    return k;
}
void cpu_dump_trace(void) {
#ifdef SR_STANDALONE_DOL
    rt_log("[trace] current guest PC %08X LR %08X", g_ppc_cur_fn, g_ppc_cur_lr);
#endif
    unsigned p = g_trace_pos;
    unsigned SHOW = g_trace_min ? TRACE_RING : 256;
    rt_log("[trace] last %u function entries (oldest first):", SHOW);
    for (unsigned i = TRACE_RING - SHOW; i < TRACE_RING; i++) {
        uint32_t a = g_trace_ring[(p + i) % TRACE_RING];
        if (a) rt_log("[trace]   %08X", a);
    }
}
void ppc_cr_poisoned(Cpu* c, int bit, uint32_t addr) { rt_fatal("CR bit %d read after it was dropped, at %08X", bit, addr); (void)c; }

/* ---- timebase: 40.5 MHz (bus clock / 4) ---- */
static _Atomic uint64_t g_t0;
/* a cheap monotonic clock (platform_now_ns): the game reads the time base constantly (mftb, OSGetTime)
 * and the renderer times its work; on the Switch, CLOCK_REALTIME went through the time service */
static uint64_t host_ns(void) { return platform_now_ns(); }
/* rt_clock_hold: while the host pauses the game (iOS background, lock screen) the time base stands still
 * and carries on from the same value afterwards. A running clock made the pause look like a stalled disc
 * read: the SDK's drive timeout alarm fired on waking and the game showed its "An error has occurred" screen. */
static _Atomic int g_clock_held;
static _Atomic uint64_t g_clock_held_ns;  /* time since boot when held */
/* The same for a pause nobody announced (Switch sleep with the game open, 2026-11-20: 2.5 h asleep, then the
 * same "An error has occurred" screen; no applet message arrived): the clock is read hundreds of times a
 * second (the VI thread alone every few ms), so a gap of CLOCK_GAP_NS between two reads means the whole
 * process was frozen. That gap is taken out of the time base, less one frame. */
/* Only once the game is running (rt_clock_gap_arm, from the VI thread after its first 300 retraces): during start-up a
 * host stall of a few seconds (Switch 2, 2026-11-20: Vulkan setup, 2.4 s) is not a sleep, and shifting the clock
 * there left a disc read waiting forever (the game never started). The base is read before the time, so a thread
 * racing a shift can only see an earlier base (a later time), never a time before the base. */
#define CLOCK_GAP_NS 2000000000ull
static _Atomic uint64_t g_clock_last_ns, g_clock_skipped_ns;
static _Atomic int g_clock_gap_armed;
void rt_clock_gap_arm(void) { atomic_store(&g_clock_gap_armed, 1); }
uint64_t rt_clock_take_skipped_ns(void) { return atomic_exchange(&g_clock_skipped_ns, 0); }
uint64_t rt_ticks(void) {
    if (atomic_load(&g_clock_held)) return atomic_load(&g_clock_held_ns) * 81 / 2000;
    uint64_t t0 = atomic_load(&g_t0);
    uint64_t now = host_ns(), last = atomic_load(&g_clock_last_ns);
    if (last && now > last + CLOCK_GAP_NS && atomic_load(&g_clock_gap_armed)) {
        if (atomic_compare_exchange_strong(&g_clock_last_ns, &last, now)) {  /* one thread takes it out */
            uint64_t gap = now - last - 16666667ull;
            t0 = atomic_fetch_add(&g_t0, gap) + gap;
            atomic_fetch_add(&g_clock_skipped_ns, gap);
        }
    } else if (now > last) {
        atomic_store(&g_clock_last_ns, now);
    }
    return now > t0 ? (now - t0) * 81 / 2000 : 0;  /* ns * 40.5e6 / 1e9 */
}
void rt_clock_hold(int on) {
    if (on == atomic_load(&g_clock_held)) return;
    if (on) {
        atomic_store(&g_clock_held_ns, host_ns() - atomic_load(&g_t0));
        atomic_store(&g_clock_held, 1);
    } else {
        atomic_store(&g_t0, host_ns() - atomic_load(&g_clock_held_ns));  /* before the flag clears */
        atomic_store(&g_clock_last_ns, host_ns());  /* the hold is not a gap */
        atomic_store(&g_clock_held, 0);
    }
}
/* SR_DETCLOCK=1 (online play groundwork, docs/ONLINE.md): the time the game reads follows the game, not
 * the host clock. Each game frame end (frame_pacing.c) moves it on by one 60 Hz frame; within a frame,
 * each guest thread has its own count that moves on one tick per read, so a thread's readings depend
 * only on what it ran, and loops that wait for time to pass still see it pass. (The runtime's own
 * timing, rt_ticks(), stays on the host clock.) */
#define DET_TICKS_PER_STEP 675000u  /* 40.5 MHz / 60 */
static int g_detclock = -1;
static uint32_t g_det_step;
typedef struct { uint32_t ctx, step; uint64_t reads; } DetThread;
static DetThread g_det_threads[32];
int ppc_detclock(void) {
    if (g_detclock < 0) { const char* e = getenv("SR_DETCLOCK"); g_detclock = e && atoi(e) != 0; }
    return g_detclock;
}
void ppc_detclock_force(void) { g_detclock = 1; }  /* netplay.c: recording, replay and online play need it */
void ppc_detclock_step(void) { g_det_step++; }
uint32_t ppc_detclock_steps(void) { return g_det_step; }
uint64_t ppc_detclock_base(void) { return 40500000ull * 60 + (uint64_t)g_det_step * DET_TICKS_PER_STEP; }  /* this frame's start */
/* Guest writes to the time base (mttbl / mttbu, e.g. a runtime setting the clock from the RTC) move what the guest
 * reads from then on. The runtime's own timing reads ppc_timebase_raw(), which never moves. Edition builds only for
 * now: the retail executable never writes it at run time (its OSSetTime is unused). */
static _Atomic int64_t g_tb_offset;
uint64_t ppc_timebase(void) { return ppc_timebase_raw() + (uint64_t)atomic_load(&g_tb_offset); }
static void tb_write(int upper, uint32_t v) {
    uint64_t raw = ppc_timebase_raw(), cur = raw + (uint64_t)atomic_load(&g_tb_offset);
    uint64_t want = upper ? ((uint64_t)v << 32) | (cur & 0xFFFFFFFFu) : (cur & ~0xFFFFFFFFull) | v;
    atomic_store(&g_tb_offset, (int64_t)(want - raw));
}
uint64_t ppc_timebase_raw(void) {
    if (!ppc_detclock()) return rt_ticks();
    const uint8_t* cp = mem_phys(0x800000D4u);  /* OS_CURRENT_CONTEXT: the running guest thread */
    uint32_t ctx = (uint32_t)cp[0] << 24 | (uint32_t)cp[1] << 16 | (uint32_t)cp[2] << 8 | cp[3];
    DetThread* t = NULL;
    for (int i = 0; i < 32 && !t; i++)
        if (g_det_threads[i].ctx == ctx || g_det_threads[i].ctx == 0) t = &g_det_threads[i];
    if (!t) t = &g_det_threads[31];
    if (t->ctx != ctx || t->step != g_det_step) { t->ctx = ctx; t->step = g_det_step; t->reads = 0; }
    /* a fixed start (a minute in), then one frame per step; a thread reading more than a frame's worth
     * of ticks in one step (a long wait loop) runs into the next frame's time, which is harmless */
    return 40500000ull * 60 + (uint64_t)g_det_step * DET_TICKS_PER_STEP + t->reads++;
}

/* ---- supervisor state ---- */
static uint32_t g_spr[1024];

uint32_t ppc_mfmsr(Cpu* c) { return c->msr; }
void ppc_mtmsr(Cpu* c, uint32_t v) {
#ifdef SR_STANDALONE_DOL
    c->msr = v;  /* the translated page returns to the dispatch safepoint */
#else
    uint32_t old = c->msr;
    c->msr = v;
    if (!(old & 0x8000u) && (v & 0x8000u)) sched_interrupts_enabled(c);
#endif
}
uint32_t ppc_mfspr(Cpu* c, int spr) {
    (void)c;
    if (spr == 287) return 0x00083214;  /* PVR: Gekko */
    if (spr == 22) return sched_get_decrementer();
    return g_spr[spr & 1023];
}
void ppc_mtspr(Cpu* c, int spr, uint32_t v) {
    (void)c;
#ifdef SR_STANDALONE_DOL
    static int log_time = -1;
    if (log_time < 0) log_time = getenv("SR_TIMELOG") != NULL;
    if (log_time && (spr == 22 || spr == 284 || spr == 285)) {
        static unsigned n;
        if (n++ < 60) rt_log("[timelog] mtspr %d = %08X at pc %08X lr %08X, timebase %016llX", spr, v, c->pc, c->lr,
                             (unsigned long long)ppc_timebase());
    }
#endif
    if (spr == 22) sched_set_decrementer(v);  /* DEC: OSAlarm's timer */
#ifdef SR_STANDALONE_DOL
    if (spr == 284 || spr == 285) tb_write(spr == 285, v);
#endif
    g_spr[spr & 1023] = v;
}
#ifdef SR_STANDALONE_DOL
void ppc_enter_exception(Cpu* c, uint32_t vector) {
    /* With translation off, dispatch uses a cached MEM1 alias. */
    g_spr[26] = (c->msr & 0x20u) ? c->pc : c->pc & PPC_PHYS_MASK;
    g_spr[27] = c->msr & 0x87c0ffffu;
    c->pc = vector | ((c->msr & 0x40u) ? 0xfff00000u : 0);
    c->msr &= ~0x0004ef36u;
}
#endif

void ppc_rfi(Cpu* c, uint32_t addr) {
#ifdef SR_STANDALONE_DOL
    uint32_t target = ppc_mfspr(c, 26) & ~3u;
    uint32_t mask = 0x87c0ffffu;
    c->msr = ((c->msr & ~mask) | (ppc_mfspr(c, 27) & mask)) & ~0x00040000u;
    static unsigned trace_count;
    if (g_ppc_trace && trace_count++ < 24)
        rt_log("[edition] rfi %08X -> %08X MSR %08X LR %08X", addr, target, c->msr, c->lr);
    c->pc = target;
#else
    rt_fatal("rfi at %08X (OS exception code should be replaced natively)", addr);
    (void)c;
#endif
}
void ppc_sc(Cpu* c, uint32_t addr) { (void)c; (void)addr; }  /* __OSSystemCall: sync + isync, nothing to do */

void cpu_init(Cpu* c) {
    memset(c, 0, sizeof *c);
    c->msr = 0x00002032;  /* FP, IR, DR set; EE clear (as at boot) */
    g_t0 = host_ns();
}

/* the single-precision tracking's checking build (ppc.h ppc_single_chk): log the first reports */
void ppc_single_report(uint32_t addr, double v) {
    static int n;
    if (n < 50) {
        n++;
        uint64_t b;
        memcpy(&b, &v, 8);
        rt_log("[recomp] operand at %08X is not single precision (%016llX): singleflow.py is wrong here", addr,
               (unsigned long long)b);
    }
}
