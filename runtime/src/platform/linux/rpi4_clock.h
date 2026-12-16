/* rpi4_clock.h: a cheap host clock for the Raspberry Pi 4 build (SR_RPI4; included by cpu.c only).
 *
 * rt_ticks() is read constantly: the game's time base (mftb, OSGetTime) and the runtime's [perf]/[hitch]
 * timers, 6-10 reads per GX draw on the GP thread. Through clock_gettime(CLOCK_MONOTONIC) a read costs
 * ~44 ns on the Cortex-A72 (vDSO call, seqlock, isb), ~13% of the GP thread's cycles in races (perf, 2026-12-15).
 * The generic timer's virtual count (cntvct_el0, 54 MHz on the BCM2711, shared by all cores) costs ~4 ns.
 * No isb: a read may start a few instructions early, which only blurs a ~19 ns count; rt_ticks() already
 * tolerates a read older than the last one stored.
 *
 * Also: rt_ticks() stores the last read time (for the sleep-gap check) only when it moved on by 1 ms, not
 * on every read: a seq_cst store to a line shared by every thread waits for the core's pending misses.
 * The gap check looks for 2 s, so 1 ms of staleness changes nothing.
 *
 * SR_NO_TICKS=1: clock_gettime and a store on every read, as before. A counter other than 54 MHz also
 * falls back to that.
 *
 * RELAXCLK (2026-12-16): with the fast clock, rt_ticks() loads its shared state (hold flag, base, last read)
 * relaxed (ldr) instead of seq_cst (ldar). On the A72 an ldar waits until it is the oldest instruction, so the
 * caller's pending cache misses drain at every read: perf put 55% of rt_ticks' cycles and L2 refills on its
 * three ldar (replay metal1, GP thread). Nothing is lost:
 *  - the base and the last read only move at a sleep gap (>= 2 s frozen); the counter read (mrs, no isb) was
 *    never ordered after the base load anyway, and a reader racing the shift could see the old base with
 *    seq_cst too;
 *  - the hold flag: an acquire fence before the held time is read (exact; the hold itself is iOS only).
 * SR_NO_RELAXCLK=1: seq_cst loads, as before (also with SR_NO_TICKS=1). */
#ifndef RPI4_CLOCK_H
#define RPI4_CLOCK_H
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

#if defined(__aarch64__)
static int g_rpi4_clock_fast, g_rpi4_clock_relaxed;

static void rpi4_clock_init(void) {
    uint64_t f;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    const char* e = getenv("SR_NO_TICKS");
    g_rpi4_clock_fast = f == 54000000u && !(e && atoi(e) != 0);
    e = getenv("SR_NO_RELAXCLK");
    g_rpi4_clock_relaxed = g_rpi4_clock_fast && !(e && atoi(e) != 0);
}

/* ns = count * 1e9 / 54e6 = count * 500 / 27 (exact; no overflow for ~21 years of uptime) */
static inline uint64_t rpi4_clock_ns(void) {
    uint64_t c;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(c));
    return c * 500u / 27u;
}
#define RPI4_CLOCK_FAST g_rpi4_clock_fast
#define RPI4_CLOCK_RELAXED g_rpi4_clock_relaxed
#else
static void rpi4_clock_init(void) {}
static inline uint64_t rpi4_clock_ns(void) { return 0; }
#define RPI4_CLOCK_FAST 0
#define RPI4_CLOCK_RELAXED 0
#endif

/* rt_ticks()'s loads (RELAXCLK above); RPI4_CLOCK_ACQ(x): x read after the relaxed hold flag was seen set */
#define RPI4_CLOCK_LOAD(p) (RPI4_CLOCK_RELAXED ? atomic_load_explicit((p), memory_order_relaxed) : atomic_load(p))
#define RPI4_CLOCK_ACQ(x) (RPI4_CLOCK_RELAXED ? (atomic_thread_fence(memory_order_acquire), (x)) : (x))

/* how far the time must move on before rt_ticks() stores it again */
#define RPI4_CLOCK_LAST_STEP_NS (RPI4_CLOCK_FAST ? 1000000ull : 0ull)

#endif
