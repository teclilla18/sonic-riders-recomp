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
 * falls back to that. */
#ifndef RPI4_CLOCK_H
#define RPI4_CLOCK_H
#include <stdint.h>
#include <stdlib.h>

#if defined(__aarch64__)
static int g_rpi4_clock_fast;

static void rpi4_clock_init(void) {
    uint64_t f;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    const char* e = getenv("SR_NO_TICKS");
    g_rpi4_clock_fast = f == 54000000u && !(e && atoi(e) != 0);
}

/* ns = count * 1e9 / 54e6 = count * 500 / 27 (exact; no overflow for ~21 years of uptime) */
static inline uint64_t rpi4_clock_ns(void) {
    uint64_t c;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(c));
    return c * 500u / 27u;
}
#define RPI4_CLOCK_FAST g_rpi4_clock_fast
#else
static void rpi4_clock_init(void) {}
static inline uint64_t rpi4_clock_ns(void) { return 0; }
#define RPI4_CLOCK_FAST 0
#endif

/* how far the time must move on before rt_ticks() stores it again */
#define RPI4_CLOCK_LAST_STEP_NS (RPI4_CLOCK_FAST ? 1000000ull : 0ull)

#endif
