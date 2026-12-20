/* SR_RBTEST=<S>,<K>,<R> (rollback research, docs/notes/rollback-feasibility.md; test only, off by default).
 *
 * At the entry of game step S (hle_frame_end) the whole game state this harness knows about is saved to memory:
 * guest RAM, ARAM, every guest thread's host-side registers, the frame-locked clock and the decrementer. At the
 * entry of step S+K it is put back, so the game runs steps S..S+K again; R times. Every 4 KiB page of guest RAM
 * is hashed at every step of the window in the first run, and each rerun is compared page by page:
 *   [rb] pass P step S+i: equal | N pages differ (first addresses ...)
 * It also measures, from step 1 on:
 *   - work per step: host time from one frame end's return to the next frame end's entry (the game's own work
 *     for one frame, without the wait for the retrace), plus the frame end's own work before that wait;
 *   - pages written per step: each step's RAM compared with the previous step's copy (the copy kept current),
 *     and how long that compare-and-copy (an incremental snapshot) takes;
 *   - a full save (memcpy of RAM + ARAM) and a full restore.
 * Summaries go to the log as [rb] lines every SR_RBTEST_EVERY steps (default 600).
 * SR_RBTEST_RACERS=<n>: racers in a race (patches.txt 8193F6DC), humans + CPUs. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"

#define PAGE 4096u
#define NPAGES (GUEST_RAM_SIZE / PAGE)
#define ARAM_BYTES 0x01000000u
#define MAXT 32
#define MAXK 600

uint8_t* aram_ptr(uint32_t addr);
size_t cpu_rb_size(void);
void cpu_rb_io(uint8_t* p, int put);
int sched_rb_count(void);
void sched_rb_get(int i, uint32_t* ctx, Cpu* cpu, uint32_t bt[12], int* self);
void sched_rb_set_cpu(int i, const Cpu* cpu);
void sched_rb_dec(int64_t v[2], int put);
extern unsigned long long g_game_frames_done;
size_t gx_fifo_rb_io(uint8_t* p, int put);
size_t dsp_rb_io(uint8_t* p, int put);
size_t vi_rb_io(uint8_t* p, int put);
size_t si_rb_io(uint8_t* p, int put);
size_t di_rb_io(uint8_t* p, int put);
typedef size_t (*RbIo)(uint8_t*, int);
static const struct { const char* name; RbIo io; } k_dev[] = {
    {"gx", gx_fifo_rb_io}, {"dsp", dsp_rb_io}, {"vi", vi_rb_io}, {"si", si_rb_io}, {"di", di_rb_io},
};
#define NDEV (sizeof k_dev / sizeof k_dev[0])
static uint8_t* g_snap_dev[NDEV];
static unsigned g_dev_mask = ~0u;  /* SR_RBTEST_DEV=<mask>: which devices are put back (bit i = k_dev[i]) */

static int g_on = -1;
static unsigned g_S, g_K, g_R, g_every = 600;
static unsigned g_step;         /* steps seen (own count; rewinds with the state) */
static unsigned g_pass;         /* 0 = first run, 1..R = reruns */
static uint8_t* g_snap_ram;
static uint8_t* g_snap_aram;
static uint8_t* g_snap_cpu;
static Cpu g_snap_main;
static int g_snap_nt;
static uint32_t g_snap_ctx[MAXT], g_snap_bt[MAXT][12];
static Cpu g_snap_tcpu[MAXT];
static int64_t g_snap_dec[2];
static uint64_t* g_hash;        /* [K+1][NPAGES] first run's page hashes */
static unsigned g_mism_total;

/* timing */
static uint8_t* g_prev;         /* RAM as of the previous step (incremental snapshot) */
static uint64_t g_exit_ns, g_wait_ns, g_entry_ns;
typedef struct { double sum, max; unsigned n; float v[4096]; } Stat;
static Stat st_work, st_endwork, st_inc, st_dirty, st_work_drawn, st_work_undrawn;
static unsigned g_dirty_hist[8];
static unsigned g_inc_from, g_inc_to;  /* SR_RBTEST_INC=<from>-<to>: steps that run the incremental compare */

static void stat_add(Stat* s, double v) {
    s->sum += v;
    if (v > s->max) s->max = v;
    if (s->n < 4096) s->v[s->n] = (float)v;
    s->n++;
}
static int fcmp(const void* a, const void* b) { float x = *(const float*)a, y = *(const float*)b; return (x > y) - (x < y); }
static void stat_line(const char* name, Stat* s) {
    if (!s->n) return;
    unsigned n = s->n < 4096 ? s->n : 4096;
    qsort(s->v, n, sizeof(float), fcmp);
    rt_log("[rb] %-14s n %u mean %.3f median %.3f p95 %.3f max %.3f", name, s->n, s->sum / s->n, s->v[n / 2],
           s->v[n * 95 / 100], s->max);
    memset(s, 0, sizeof *s);
}

static uint64_t page_hash(const uint8_t* p) {
    const uint64_t* q = (const uint64_t*)p;
    uint64_t h0 = 0x9E3779B97F4A7C15ull, h1 = 1, h2 = 2, h3 = 3;
    for (unsigned i = 0; i < PAGE / 8; i += 4) {
        h0 = ((h0 << 5) | (h0 >> 59)) ^ q[i];
        h1 = ((h1 << 7) | (h1 >> 57)) + q[i + 1];
        h2 = ((h2 << 11) | (h2 >> 53)) ^ q[i + 2];
        h3 = ((h3 << 13) | (h3 >> 51)) + q[i + 3];
    }
    return (h0 ^ (h1 * 3) ^ (h2 * 5) ^ (h3 * 7)) * 0x100000001B3ull;
}

static int on(void) {
    if (g_on < 0) {
        const char* e = getenv("SR_RBTEST");
        g_on = 0;
        if (e && sscanf(e, "%u,%u,%u", &g_S, &g_K, &g_R) >= 1) {
            if (!g_K) g_K = 8;
            if (g_K > MAXK) g_K = MAXK;
            g_on = 1;
            if (getenv("SR_RBTEST_EVERY")) g_every = (unsigned)atoi(getenv("SR_RBTEST_EVERY"));
            if (!getenv("SR_RBTEST_INC") || sscanf(getenv("SR_RBTEST_INC"), "%u-%u", &g_inc_from, &g_inc_to) != 2) {
                g_inc_from = g_S > 600 ? g_S - 600 : 1;
                g_inc_to = g_S ? g_S - 1 : 0;
            }
            g_snap_ram = malloc(GUEST_RAM_SIZE);
            g_snap_aram = malloc(ARAM_BYTES);
            g_snap_cpu = malloc(cpu_rb_size());
            g_prev = malloc(GUEST_RAM_SIZE);
            for (unsigned d = 0; d < NDEV; d++) g_snap_dev[d] = malloc(k_dev[d].io(NULL, 0));
            if (getenv("SR_RBTEST_DEV")) g_dev_mask = (unsigned)strtoul(getenv("SR_RBTEST_DEV"), NULL, 0);
            g_hash = calloc((size_t)(g_K + 1) * NPAGES, sizeof(uint64_t));
            if (!g_snap_ram || !g_snap_aram || !g_snap_cpu || !g_prev || !g_hash) g_on = 0;
            else memcpy(g_prev, mem_phys(0), GUEST_RAM_SIZE);
            rt_log("[rb] test: save at step %u, back at %u, %u reruns", g_S, g_S + g_K, g_R);
        }
    }
    return g_on;
}

int rbtest_racers(void) {
    static int n = -1;
    static int logged;
    if (n < 0) n = getenv("SR_RBTEST_RACERS") ? atoi(getenv("SR_RBTEST_RACERS")) : 0;
    if (n > 0 && logged++ < 3) rt_log("[rb] racers in this race: %d (SR_RBTEST_RACERS)", n);
    return n;
}

static void save(Cpu* c) {
    uint64_t t0 = platform_now_ns();
    memcpy(g_snap_ram, mem_phys(0), GUEST_RAM_SIZE);
    uint64_t t1 = platform_now_ns();
    memcpy(g_snap_aram, aram_ptr(0), ARAM_BYTES);
    uint64_t t2 = platform_now_ns();
    cpu_rb_io(g_snap_cpu, 0);
    g_snap_main = *c;
    g_snap_nt = sched_rb_count();
    if (g_snap_nt > MAXT) g_snap_nt = MAXT;
    for (int i = 0; i < g_snap_nt; i++) {
        int self;
        sched_rb_get(i, &g_snap_ctx[i], &g_snap_tcpu[i], g_snap_bt[i], &self);
    }
    sched_rb_dec(g_snap_dec, 0);
    for (unsigned d = 0; d < NDEV; d++) k_dev[d].io(g_snap_dev[d], 0);
    uint64_t t3 = platform_now_ns();
    rt_log("[rb] save at step %u (game frame %llu): RAM %.3f ms, ARAM %.3f ms, other %.3f ms, %d threads", g_step,
           g_game_frames_done, (t1 - t0) / 1e6, (t2 - t1) / 1e6, (t3 - t2) / 1e6, g_snap_nt);
}

static void restore(Cpu* c) {
    /* what the host side holds now that the snapshot cannot put back: callee-saved registers the recompiled
     * callers keep in C locals, and where each parked thread is waiting */
    int diff_regs = 0;
    for (int r = 13; r < 32; r++) if (c->r[r] != g_snap_main.r[r]) diff_regs++;
    rt_log("[rb] main thread r13-r31 that differ from the snapshot: %d (r1 %08X/%08X lr %08X/%08X)", diff_regs,
           c->r[1], g_snap_main.r[1], c->lr, g_snap_main.lr);
    int nt = sched_rb_count();
    int moved = 0;
    for (int i = 0; i < nt && i < MAXT; i++) {
        uint32_t ctx, bt[12]; Cpu cpu; int self;
        sched_rb_get(i, &ctx, &cpu, bt, &self);
        if (self) continue;
        if (i >= g_snap_nt || ctx != g_snap_ctx[i] || memcmp(bt, g_snap_bt[i], sizeof bt)) {
            moved++;
            rt_log("[rb]   thread %d ctx %08X parked at %08X %08X %08X, at the save %08X %08X %08X", i, ctx, bt[0], bt[1],
                   bt[2], g_snap_bt[i][0], g_snap_bt[i][1], g_snap_bt[i][2]);
        }
    }
    if (nt != g_snap_nt) rt_log("[rb]   threads now %d, at the save %d", nt, g_snap_nt);
    uint64_t t0 = platform_now_ns();
    memcpy(mem_phys(0), g_snap_ram, GUEST_RAM_SIZE);
    memcpy(aram_ptr(0), g_snap_aram, ARAM_BYTES);
    cpu_rb_io(g_snap_cpu, 1);
    void* th = c->thread;
    *c = g_snap_main;
    c->thread = th;
    for (int i = 0; i < g_snap_nt; i++) sched_rb_set_cpu(i, &g_snap_tcpu[i]);
    sched_rb_dec(g_snap_dec, 1);
    for (unsigned d = 0; d < NDEV; d++) if (g_dev_mask >> d & 1) k_dev[d].io(g_snap_dev[d], 1);
    uint64_t t1 = platform_now_ns();
    memcpy(g_prev, mem_phys(0), GUEST_RAM_SIZE);
    rt_log("[rb] restore to step %u: %.3f ms (threads parked elsewhere than at the save: %d)", g_S, (t1 - t0) / 1e6,
           moved);
}

/* hle_frame_end, at its entry: one game step has ended */
void rbtest_frame_entry(Cpu* c) {
    if (!on()) return;
    g_entry_ns = platform_now_ns();
    if (g_exit_ns && g_pass == 0) {
        double w = (g_entry_ns - g_exit_ns) / 1e6;
        stat_add(&st_work, w);
        stat_add(ld32(0x8021BB80u) ? &st_work_undrawn : &st_work_drawn, w);  /* GAME_FRAME_SKIP: this step drew nothing */
    }
    g_step++;
    /* incremental snapshot: the pages written since the previous step, copied */
    if (g_pass == 0 && g_step >= g_inc_from && g_step <= g_inc_to) {
        if (g_step == g_inc_from) memcpy(g_prev, mem_phys(0), GUEST_RAM_SIZE);
        uint64_t t0 = platform_now_ns();
        unsigned dirty = 0;
        uint8_t* cur = mem_phys(0);
        for (unsigned p = 0; p < NPAGES; p++) {
            size_t o = (size_t)p * PAGE;
            if (memcmp(cur + o, g_prev + o, PAGE)) { memcpy(g_prev + o, cur + o, PAGE); dirty++; }
        }
        uint64_t t1 = platform_now_ns();
        stat_add(&st_inc, (t1 - t0) / 1e6);
        stat_add(&st_dirty, dirty);
        unsigned b = dirty < 64 ? 0 : dirty < 128 ? 1 : dirty < 256 ? 2 : dirty < 512 ? 3 : dirty < 1024 ? 4 : dirty < 2048 ? 5 : dirty < 4096 ? 6 : 7;
        g_dirty_hist[b]++;
        g_entry_ns = platform_now_ns();  /* the frame end's own work is measured without this */
    }
    if (g_S && g_step >= g_S && g_step <= g_S + g_K) {
        unsigned i = g_step - g_S;
        uint64_t* h = g_hash + (size_t)i * NPAGES;
        const uint8_t* cur = mem_phys(0);
        if (g_pass == 0) {
            for (unsigned p = 0; p < NPAGES; p++) h[p] = page_hash(cur + (size_t)p * PAGE);
        } else {
            unsigned nd = 0, first[8], shifted = 0;
            for (unsigned p = 0; p < NPAGES; p++) {
                uint64_t hp = page_hash(cur + (size_t)p * PAGE);
                if (hp == h[p]) continue;
                if (nd < 8) first[nd] = p;
                nd++;
                for (unsigned j = 0; j <= g_K; j++) if (g_hash[(size_t)j * NPAGES + p] == hp) { shifted++; break; }
            }
            if (nd) rt_log("[rb]   of those, %u equal the first run's page at another step of the window", shifted);
            if (!nd) rt_log("[rb] pass %u step %u (+%u): equal", g_pass, g_step, i);
            else {
                char buf[128]; int n = 0;
                for (unsigned j = 0; j < nd && j < 8; j++) n += snprintf(buf + n, sizeof buf - n, " %08X", 0x80000000u + first[j] * PAGE);
                rt_log("[rb] pass %u step %u (+%u): %u pages differ:%s", g_pass, g_step, i, nd, buf);
                g_mism_total++;
            }
        }
        if (i == 0 && g_pass == 0) save(c);
        if (i == g_K && g_pass <= 1 && getenv("SR_RBTEST_DUMP")) {  /* local diagnosis only: never kept */
            char path[64];
            snprintf(path, sizeof path, "build/rbdump_p%u.bin", g_pass);
            FILE* f = fopen(path, "wb");
            if (f) { fwrite(mem_phys(0), 1, GUEST_RAM_SIZE, f); fclose(f); }
        }
        if (i == g_K && g_pass < g_R) {
            if (g_pass == 0) {  /* pages written over the whole window */
                unsigned d = 0;
                for (unsigned p = 0; p < NPAGES; p++)
                    if (memcmp(cur + (size_t)p * PAGE, g_snap_ram + (size_t)p * PAGE, PAGE)) d++;
                rt_log("[rb] pages that differ from the snapshot after %u steps: %u of %u (%.1f MB)", g_K, d, NPAGES,
                       d * (double)PAGE / 1048576.0);
            }
            g_pass++;
            g_step = g_S;
            restore(c);
        } else if (i == g_K && g_pass == g_R) {
            rt_log("[rb] done: %u reruns of %u steps, %u steps differed", g_R, g_K, g_mism_total);
        }
    }
    if (g_pass == 0 && g_every && g_step % g_every == 0) {
        rt_log("[rb] --- steps %u-%u (ms; pages of 4 KiB) ---", g_step - g_every + 1, g_step);
        stat_line("work", &st_work);
        stat_line("end-work", &st_endwork);
        stat_line("work-drawn", &st_work_drawn);
        stat_line("work-undrawn", &st_work_undrawn);
        stat_line("inc-snapshot", &st_inc);
        stat_line("dirty-pages", &st_dirty);
        rt_log("[rb] dirty pages per step: <64 %u, <128 %u, <256 %u, <512 %u, <1k %u, <2k %u, <4k %u, more %u",
               g_dirty_hist[0], g_dirty_hist[1], g_dirty_hist[2], g_dirty_hist[3], g_dirty_hist[4], g_dirty_hist[5],
               g_dirty_hist[6], g_dirty_hist[7]);
        memset(g_dirty_hist, 0, sizeof g_dirty_hist);
    }
}
/* the frame end's own work is done; the wait for the retrace starts */
void rbtest_frame_wait(void) {
    if (g_on != 1) return;
    g_wait_ns = platform_now_ns();
    if (g_pass == 0 && g_entry_ns) stat_add(&st_endwork, (g_wait_ns - g_entry_ns) / 1e6);
}
/* hle_frame_end returns: the game's next step starts */
void rbtest_frame_exit(void) {
    if (g_on != 1) return;
    g_exit_ns = platform_now_ns();
}
