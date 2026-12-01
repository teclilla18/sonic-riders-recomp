/* A small in-memory timeline of recent frames for crash reports (Switch 2 online GPU loss, 2026-12-01).
 * tl_mark() only writes a few words into a ring (no locks, no I/O), so it does not change the timing it measures;
 * tl_dump() writes the ring to the log once, when something has gone wrong (a lost GPU device). */
#include "runtime.h"
#include <stdatomic.h>
#include <stdint.h>

enum { TL_N = 512 };
typedef struct { uint64_t ns; uint32_t kind, a, b, c; } TlEntry;
static TlEntry g_tl[TL_N];
static _Atomic uint32_t g_tl_next;
static _Atomic int g_tl_dumped;

void tl_mark(uint32_t kind, uint32_t a, uint32_t b, uint32_t c) {
    uint32_t i = atomic_fetch_add_explicit(&g_tl_next, 1, memory_order_relaxed) % TL_N;
    g_tl[i].ns = platform_now_ns(); g_tl[i].kind = kind; g_tl[i].a = a; g_tl[i].b = b; g_tl[i].c = c;
}

static const char* tl_name(uint32_t kind) {
    switch (kind) {
    case 'N': return "net latch (frame, wait us, polls)";
    case 'K': return "net keepalive (game held, ms since last poll)";
    case 'S': return "gpu submit (frames done, submit us, pipeline switches)";
    case 'W': return "gpu fence wait (slot, wait us, ok)";
    default: return "?";
    }
}

void tl_dump(const char* why) {
    if (atomic_exchange(&g_tl_dumped, 1)) return;
    uint32_t end = atomic_load(&g_tl_next), n = end < TL_N ? end : TL_N;
    uint64_t last = n ? g_tl[(end - 1) % TL_N].ns : 0;
    rt_log("[timeline] %s: the last %u marks (time before the last mark; kinds N/K/S/W)", why, n);
    for (uint32_t k = end - n; k != end; k++) {
        const TlEntry* e = &g_tl[k % TL_N];
        rt_log("[timeline] -%8.3f s %c %u %u %u  %s", (double)(last - e->ns) / 1e9, (char)e->kind, e->a, e->b, e->c,
               k + 1 == end || e->kind != g_tl[(k + 1) % TL_N].kind ? tl_name(e->kind) : "");
    }
}
