/* Frame rate modes (settings "Frame rate"): keep the game at full speed when a frame takes longer than
 * one 60 Hz retrace.
 *
 * Sonic Riders advances its simulation one step per loop iteration, and an iteration normally ends by
 * waiting for the next retrace and presenting (fn_8000610C). A frame that needs 17 ms misses its
 * retrace and waits for the one after, so the game runs at 30 fps and half speed.
 *
 * The game has its own unused 30 fps mode, which this file drives (NOTES.md "Frame rate modes"):
 *   - GAME_FRAME_MODE (0x8021BB7C) != 0 turns it on. GAME_FRAME_SKIP (0x8021BB80) is then toggled by
 *     the frame end; while it is non-zero the game's draw functions return early (several hundred
 *     `if (skip) return` sites), and the frame end returns without presenting or waiting.
 *   - The next iteration draws, waits for two retraces after the previous present, and presents.
 *   - GAME_FRAME_STEPS (0x8021BBF4, float) = iterations per drawn frame (mode + 1); effect and
 *     animation code that only runs on drawn frames multiplies its step by it.
 * Logic runs on every iteration either way, so the game keeps 60 steps a second.
 *
 * Modes:
 *   FR_60   "60 fps": drawn and presented as Auto (below) while the console keeps up. When frames keep
 *           coming late (S30_TROUBLE times within 60 retraces, not counting loads), it switches to the
 *           game's steady 30 fps mode for the busy section, and back to 60 after a hold (3 s, doubled
 *           each time 60 failed again soon, up to 30 s) once the measured work fits a retrace: the
 *           game thread's work per drawn iteration, the GP thread's per drawn frame and the GPU's time
 *           per frame all under S30_FIT_MS. The game never slows down. (Until 2026-10 this mode was the
 *           original behaviour, slow motion when late: on a console at stock clocks that was unplayable.)
 *   FR_30   the game's own 30 fps mode as it is: every second iteration skips drawing.
 *   FR_AUTO "keep game speed": draws every step while the game keeps up; when it falls behind the
 *           retrace schedule, the next iteration skips drawing (at most FR_MAX_SKIPS in a row), and
 *           a frame that finishes after its retrace is presented at once instead of waiting for the
 *           next retrace (VIWaitForRetrace skipped), as WWHD's "flip when ready" does.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"
#include "game_addrs.h"
#include "settings.h"
#include "achievements.h"

#define GAME_FRAME_MODE   0x8021BB7Cu  /* u32: the game's 30 fps mode (0 off) */
#define GAME_FRAME_SKIP   0x8021BB80u  /* u32: this iteration does not draw */
#define GAME_FRAME_STEPS  0x8021BBF4u  /* f32: iterations per drawn frame */
#define GAME_FRAME_ADV    0x8021B8D4u  /* u32: frame counter advance (the frame end skips the step update while 0) */
#define GAME_SPEED_SCALE  0x8021B8ECu  /* f32: the game's speed scale (scene resets set steps = (mode+1) * scale) */

#define FR_MAX_SKIPS 2   /* Auto: undrawn iterations in a row at most (20 fps drawn at worst) */
#define FR_REBASE 8      /* Auto: further behind than this many retraces (a load, a hitch): restart the schedule */
#define S30_TROUBLE 4     /* 60 fps: late presents + undrawn iterations within 60 retraces that switch to 30 */
#define S30_FIT_MS 13.5   /* 60 fps: work per frame that leaves room in a 16.7 ms retrace */
#define S30_HOLD_MIN 180  /* retraces at 30 before 60 is tried again (3 s) */
#define S30_HOLD_MAX 1800 /* 30 s: the hold doubles each time 60 failed within S30_SHORT */
#define S30_SHORT 600     /* 10 s */

void f_8000610C_orig(Cpu* c);  /* the frame end (generated) */
void f_80017038_orig(Cpu* c);  /* VIWaitForRetrace */

static uint32_t g_present_now; /* guest thread whose frame end skips VIWaitForRetrace (0: none). Other
                                * threads (CRI, sound) wait for retraces in loops: they must never skip */
static uint32_t g_base;        /* Auto: retrace count at which step 0 was due */
static uint32_t g_steps;       /* Auto: iterations since g_base */
static int g_skips_in_row;
static int g_prev_mode = -1;
static uint64_t g_t_exit;                  /* when the previous frame end returned */
static double g_busy_ms = -1.0;            /* game-thread work of a drawn iteration, smoothed */
static double g_gp_ms = -1.0;              /* GP thread work per drawn frame, smoothed */
static uint64_t g_gp_prev;
/* 60 fps mode's steady-30 state */
static int g_s30;
int frame_pacing_at_30(void) { return g_s30; }  /* diag.c */
static uint32_t g_s30_since, g_s30_hold = S30_HOLD_MIN, g_win_field;
static int g_win_trouble, g_win_rebase;
static unsigned g_n_s30_iter, g_n_s30_switch, g_n_s30_total;
/* statistics for the [pace] log line */
static unsigned g_n_iter, g_n_drawn, g_n_late, g_n_rebase;
static uint32_t g_stat_field;

static void set_steps(float n) {
    if (ld32(GAME_FRAME_ADV) == 0) return;  /* as the game's frame end: no update while paused */
    float scale = u32_as_f32(ld32(GAME_SPEED_SCALE));
    if (!(scale > 0.0f && scale < 8.0f)) scale = 1.0f;
    st32(GAME_FRAME_STEPS, f32_as_u32(n * scale));
}

/* Game time takes over the frame end in the middle of a run: an online room starting from the menus
 * (native_lobby.inc live_poll, ppc_detclock_force; a game started with fixed timing never gets here). The pacing in
 * this file stops there, so the game's 30 fps mode must not stay as the last paced iteration left it. A machine
 * that was a retrace late just then (Auto and 60: the next iteration was to skip its drawing), or that draws at 30
 * (the 30 fps setting, 60's busy sections), took that mode into the session: its frame end then waits for two
 * retraces, an online session hands over one per frame end (vi.c det_raise, since 2026-12-17), and the game stood
 * still for good in the session's second frame while the room waited for it (rooms of 3-4 players, 2026-12-22:
 * "the game froze as the room started"). Every machine starts its session with the mode switched off. */
/* Fixed timing offline ("Upload my Time Attack runs"): a picture that takes too long slows the whole race down, and the sound, which
 * follows game time, breaks up (user on Megalo Station at 33 pictures a second, 2026-12-28). A stage converted from Zero Gravity
 * has no board to send a run to, so there the race keeps its 60 steps a second by leaving pictures out, as a state-sync race does.
 * 1 the next step is not drawn, 0 it is, -1 nothing to do with it. */
static int heavy_stage_skip(void) {
    int extra_stages_converted(void), shoes_race_started(void);
    static uint64_t due;
    static int row, off = -1, left_out, steps;
    if (off < 0) off = getenv("SR_TESTSPEED") != NULL && !getenv("SR_TEST_HEAVY");
    if (off || !extra_stages_converted() || !shoes_race_started()) { due = 0; row = 0; return -1; }
    const uint64_t now = platform_now_ns();
    due += 16666667ull;
    if (!due || due == 16666667ull || now > due + 200000000ull || due > now + 60000000ull) { due = now; row = 0; return 0; }     /* begins; a hitch */
    if (++steps >= 600) { if (left_out > 20) rt_log("[pace] a heavy stage: %d of the last 600 steps not drawn, to keep the race at full speed", left_out); steps = left_out = 0; }
    if (now > due + 9000000ull && row < 2) { row++; left_out++; return 1; }
    row = 0;
    return 0;
}
static int g_paced;  /* this file has set the game's frame mode since game time last took over */
static void pacing_hand_over(void) {
    static int off = -1;  /* SR_TEST_NOPACEFIX=1 (comparison runs): the mode stays as it was left */
    if (off < 0) off = getenv("SR_TEST_NOPACEFIX") != NULL;
    uint32_t mode = ld32(GAME_FRAME_MODE), skip = ld32(GAME_FRAME_SKIP);
    if (mode || skip)
        rt_log("[pace] game time takes over with the game's 30 fps mode on (mode %u, skip %u, %d skipped in a row): %s",
               mode, skip, g_skips_in_row, off ? "left on (SR_TEST_NOPACEFIX)" : "switched off");
    if (off) return;
    st32(GAME_FRAME_MODE, 0);
    st32(GAME_FRAME_SKIP, 0);
    float scale = u32_as_f32(ld32(GAME_SPEED_SCALE));
    if (!(scale > 0.0f && scale < 8.0f)) scale = 1.0f;
    st32(GAME_FRAME_STEPS, f32_as_u32(scale));  /* one iteration per drawn frame, as a paced iteration that keeps up leaves it */
    g_skips_in_row = 0;
}

static uint32_t g_main_thread;  /* the guest thread that runs the frame end (SR_DETCLOCK) */
void hle_vi_wait_retrace(Cpu* c) {
    if (g_present_now && g_present_now == ld32(OS_CURRENT_THREAD)) return;
    { int ppc_detclock(void); void vi_det_frame_wait(uint32_t thread);
      if (ppc_detclock() && ld32(OS_CURRENT_THREAD) == g_main_thread) {
          vi_det_frame_wait(g_main_thread);
          f_80017038_orig(c);
          void vi_det_frame_done(void);
          vi_det_frame_done();
          return;
      } }
    f_80017038_orig(c);
}

static void stats(int drawn, int late) {
    g_n_iter++;
    g_n_drawn += drawn;
    g_n_late += late;
    uint32_t f = vi_field_count();
    if (!g_stat_field) g_stat_field = f;
    if (f - g_stat_field >= 600) {
        double s = (f - g_stat_field) / 59.94;
        rt_log("[pace] %s: %.1f steps/s, %.1f drawn frames/s, %u late presents, %u schedule restarts; "
               "game work %.1f ms per drawn frame, GP thread %.1f ms, GPU %.1f ms per frame",
               settings_framerate_name(g_settings.framerate), g_n_iter / s, g_n_drawn / s, g_n_late, g_n_rebase, g_busy_ms,
               g_gp_ms, platform_gpu_frame_ms());
        if (g_settings.framerate == FR_60)
            rt_log("[pace]   60 fps: at a steady 30 %.0f%% of the time, %u switches to 30, next try at 60 after %.0f s",
                   g_n_iter ? 100.0 * g_n_s30_iter / g_n_iter : 0.0, g_n_s30_switch, g_s30_hold / 59.94);
        g_n_iter = g_n_drawn = g_n_late = g_n_rebase = g_n_s30_iter = g_n_s30_switch = 0;
        g_stat_field = f;
    }
}

/* SR_TEST_GAME_LOAD_MS=DRAW[:LOGIC[:FIELD]] (testing): busy-wait DRAW ms in every drawn iteration and
 * LOGIC ms in every iteration, on the game thread before the frame end, to imitate a slower console on
 * PC; with FIELD only until that VI field (a heavy scene that ends) */
static void test_load(int drawn) {
    static int init;
    static double draw_ms, logic_ms;
    static uint32_t until, from;
    if (!init++) {
        const char* e = getenv("SR_TEST_GAME_LOAD_MS");
        if (e) {
            draw_ms = atof(e);
            const char* k = strchr(e, ':');
            if (k) logic_ms = atof(k + 1);
            if (k && (k = strchr(k + 1, ':'))) until = (uint32_t)atoi(k + 1);
            if (k && (k = strchr(k + 1, ':'))) from = (uint32_t)atoi(k + 1);  /* <draw>:<logic>:<until, 0 none>:<from> */
            rt_log("[pace] test load: %.1f ms per drawn iteration, %.1f ms per iteration, until field %u", draw_ms,
                   logic_ms, until);
        }
    }
    if (until && vi_field_count() >= until) return;
    if (from && vi_field_count() < from) return;
    double ms = logic_ms + (drawn ? draw_ms : 0.0);
    if (ms <= 0.0) return;
    uint64_t end = platform_now_ns() + (uint64_t)(ms * 1e6);
    while (platform_now_ns() < end) {}
}

static void hle_frame_end_mode(Cpu* c, int mode, int skipped);

static void auto_restart_schedule(void) {
    g_base = vi_field_count();
    g_steps = 0;
    g_skips_in_row = 0;
}

/* SR_RAMHASH=<steps> (determinism testing, online play groundwork): at each of the first <steps> frame
 * ends, a checksum of each 1 MB block of guest RAM, logged as "[hash] <step> <block hashes>". Two
 * runs with the same inputs (or a PC and a Switch run) must print the same lines; the first line and
 * block that differ show where they diverged. */
#ifdef __SWITCH__
#define DUMP_DIR "sdmc:/switch/sonicriders/"  /* RAM dumps next to the log */
#else
#define DUMP_DIR "build/"
#endif
/* SR_RAMHASH_REF=<file>: another machine's SR_RAMHASH log (same settings and inputs). Each step's
 * checksums are compared with it; where a block first disagrees after agreeing (up to
 * SR_RAMHASH_REF_DUMPS times, default 3) all of RAM goes to ramdiff_<step>.bin, to be compared with
 * the other machine's SR_RAMDUMPAT dump at that step. That catches a difference that comes and goes
 * at a different place each run. */
static void ram_hash_ref(unsigned step, const uint32_t* hv, uint32_t blk_mask) {
    static uint32_t (*ref)[28];
    static uint32_t* have;  /* bit per step: the reference has it */
    static unsigned nref;
    static int init, dumps_left;
    static uint32_t prev_bad;
    if (!init) {
        init = 1;
        const char* path = getenv("SR_RAMHASH_REF");
        FILE* f = path ? fopen(path, "r") : NULL;
        if (!f) { if (path) rt_log("[hash] SR_RAMHASH_REF: cannot open %s", path); return; }
        nref = 20000;
        ref = calloc(nref, sizeof *ref);
        have = calloc((nref + 31) / 32, 4);
        dumps_left = getenv("SR_RAMHASH_REF_DUMPS") ? atoi(getenv("SR_RAMHASH_REF_DUMPS")) : 3;
        static char l[512];
        unsigned got = 0;
        while (fgets(l, sizeof l, f)) {
            char* q = strstr(l, "[hash] ");
            if (!q) continue;
            char* e;
            unsigned st = (unsigned)strtoul(q + 7, &e, 10);
            if (st >= nref || e == q + 7) continue;
            if (!strncmp(e, " key=", 5)) strtoul(e + 5, &e, 10);
            for (int b = 0; b < 28; b++) {
                while (*e == ' ') e++;
                if (*e == '-') { ref[st][b] = 0; e++; continue; }
                ref[st][b] = (uint32_t)strtoul(e, &e, 16);
            }
            have[st / 32] |= 1u << (st % 32);
            got++;
        }
        fclose(f);
        rt_log("[hash] SR_RAMHASH_REF: %u reference steps from %s", got, path);
    }
    if (!ref || step >= nref || !(have[step / 32] >> (step % 32) & 1)) return;
    uint32_t bad = 0;
    for (int b = 0; b < 28; b++)
        if (blk_mask >> b & 1 && ref[step][b] && ref[step][b] != hv[b]) bad |= 1u << b;
    if (bad & ~prev_bad) {
        rt_log("[hash] step %u differs from the reference in blocks %08X", step, bad);
        if (dumps_left > 0) {
            dumps_left--;
            char path[96];
            snprintf(path, sizeof path, DUMP_DIR "ramdiff_%u.bin", step);
            FILE* f = fopen(path, "wb");
            if (f) { fwrite(mem_phys(0), 1, GUEST_RAM_SIZE, f); fclose(f); }
        }
    }
    prev_bad = bad;
}

/* Guest memory only the GPU reads and that holds local-only bytes (pictures made from a player's own files): the
 * checksum counts it as zero, so a different file on another machine is not a desync. */
static struct { uint32_t lo, hi; } g_hash_ignore[8];
static int g_hash_ignores;
void ram_hash_ignore(uint32_t lo, uint32_t hi) {
    lo &= 0x01FFFFFFu; hi &= 0x01FFFFFFu;
    if (g_hash_ignores < 8 && hi > lo) { g_hash_ignore[g_hash_ignores].lo = lo; g_hash_ignore[g_hash_ignores++].hi = hi; }
}

/* Game bytes that our drawing code overwrites only for the picture (the Player Entry preview's posed matrices, made
 * from local animation files): online, the checksum sees what the game itself had there. ram_hash_keep saves the
 * game's bytes just before such a write; the saved bytes count until the next checksum (ram_hash_keep_clear). */
enum { KEEP_CAP = 64 * 1024, KEEP_SPANS = 256 };
static uint8_t g_keep_bytes[KEEP_CAP];
static struct { uint32_t lo, len, at; } g_keep[KEEP_SPANS];
static uint32_t g_keeps, g_keep_used;
void ram_hash_keep(uint32_t addr, uint32_t len) {
    addr &= 0x01FFFFFFu;
    for (uint32_t k = 0; k < g_keeps; k++)  /* already saved this frame: the first copy is the game's */
        if (addr >= g_keep[k].lo && addr + len <= g_keep[k].lo + g_keep[k].len) return;
    if (g_keeps >= KEEP_SPANS || g_keep_used + len > KEEP_CAP || addr + len > GUEST_RAM_SIZE) return;
    memcpy(g_keep_bytes + g_keep_used, mem_phys(addr), len);
    g_keep[g_keeps].lo = addr; g_keep[g_keeps].len = len; g_keep[g_keeps].at = g_keep_used;
    g_keeps++; g_keep_used += len;
}
void ram_hash_keep_clear(void) { g_keeps = 0; g_keep_used = 0; }

/* 1 MB block `blk` of guest RAM as the checksums see it */
const uint8_t* ram_block_view(uint32_t blk) {
    const uint8_t* p = mem_phys(0) + ((size_t)blk << 20);
    const uint32_t b0 = blk << 20, b1 = b0 + (1u << 20);
    {   /* the CPU-to-GPU command FIFO: draw commands only (posed matrices of a menu preview go through it), never
         * read by game logic; registered once the game has set it up */
        static uint32_t fifo_lo;
        void gx_pi_fifo_range(uint32_t* base, uint32_t* end);
        uint32_t lo, hi;
        gx_pi_fifo_range(&lo, &hi);
        if (lo && hi > lo && lo != fifo_lo && g_hash_ignores < 8) {
            fifo_lo = lo;
            ram_hash_ignore(lo, hi + 32u);
            rt_log("[hash] GPU command FIFO %08X-%08X left out of the checksums", lo | 0x80000000u, hi | 0x80000000u);
        }
    }
    int touched = 0;
    for (int k = 0; k < g_hash_ignores && !touched; k++) touched = g_hash_ignore[k].hi > b0 && g_hash_ignore[k].lo < b1;
    for (uint32_t k = 0; k < g_keeps && !touched; k++) touched = g_keep[k].lo + g_keep[k].len > b0 && g_keep[k].lo < b1;
    if (!touched) return p;
    static uint8_t copy[1u << 20];
    memcpy(copy, p, sizeof copy);
    for (uint32_t k = 0; k < g_keeps; k++)
        for (uint32_t i = 0; i < g_keep[k].len; i++) {
            uint32_t a = g_keep[k].lo + i;
            if (a >= b0 && a < b1) copy[a - b0] = g_keep_bytes[g_keep[k].at + i];
        }
    for (int j = 0; j < g_hash_ignores; j++) {
        uint32_t lo = g_hash_ignore[j].lo > b0 ? g_hash_ignore[j].lo : b0;
        uint32_t hi = g_hash_ignore[j].hi < b1 ? g_hash_ignore[j].hi : b1;
        if (hi > lo) memset(copy + (lo - b0), 0, hi - lo);
    }
    return copy;
}

/* the checksum of 1 MB block `blk` of guest RAM (SR_RAMHASH; netplay.c's per-frame state checksum) */
uint32_t ram_block_hash(uint32_t blk) {
    const uint64_t* p = (const uint64_t*)ram_block_view(blk);
    uint64_t h0 = 0x9E3779B97F4A7C15ull, h1 = 0, h2 = 0, h3 = 0;  /* cheap: 4 lanes, add/xor/rotate */
    for (size_t i = 0; i < (1u << 20) / 8; i += 4) {
        h0 = ((h0 << 5) | (h0 >> 59)) ^ p[i];
        h1 = ((h1 << 7) | (h1 >> 57)) + p[i + 1];
        h2 = ((h2 << 11) | (h2 >> 53)) ^ p[i + 2];
        h3 = ((h3 << 13) | (h3 >> 51)) + p[i + 3];
    }
    uint64_t h = (h0 ^ (h1 * 3) ^ (h2 * 5) ^ (h3 * 7)) * 0x100000001B3ull;
    return (uint32_t)(h ^ (h >> 32));
}

static void ram_hash(void) {
    static int limit = -1;
    static unsigned step;
    if (limit < 0) limit = getenv("SR_RAMHASH") ? atoi(getenv("SR_RAMHASH")) : 0;
    if (!limit || step >= (unsigned)limit) return;
    {   /* SR_RAMDUMPAT=<step>[,<step>...]: all of guest RAM at that step to build/ramstep.bin (the first
         * step) or build/ramstep_<step>.bin (the others), to diff two runs or find variables */
        const char* d = getenv("SR_RAMDUMPAT");
        for (const char* q = d; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) {
            if ((unsigned)atoi(q) != step) continue;
            char path[64];
            if (q == d) snprintf(path, sizeof path, DUMP_DIR "ramstep.bin");
            else snprintf(path, sizeof path, DUMP_DIR "ramstep_%u.bin", step);
            FILE* f = fopen(path, "wb");
            if (f) { fwrite(mem_phys(0), 1, GUEST_RAM_SIZE, f); fclose(f); }
        }
    }
    {   /* SR_RAMSAMPLE=<file>: hex addresses, one per line (up to 4096); logs "[ramsample] step N addr old new"
         * whenever one of those u32s changes, to keep only the candidates of a RAM-dump diff that never flip */
        static uint32_t* sa;
        static uint32_t* sv;
        static int sn = -1;
        if (sn < 0) {
            sn = 0;
            FILE* f = getenv("SR_RAMSAMPLE") ? fopen(getenv("SR_RAMSAMPLE"), "r") : NULL;
            if (f) {
                sa = malloc(4096 * sizeof *sa);
                sv = malloc(4096 * sizeof *sv);
                unsigned a;
                while (sa && sv && sn < 4096 && fscanf(f, "%x", &a) == 1) {
                    sa[sn] = a & ~3u;
                    sv[sn] = ld32(sa[sn]);
                    sn++;
                }
                fclose(f);
                rt_log("[ramsample] %d addresses", sn);
            }
        }
        for (int i = 0; i < sn; i++) {
            uint32_t v = ld32(sa[i]);
            if (v != sv[i]) rt_log("[ramsample] step %u %08X %X %X", step, sa[i], sv[i], v);
            sv[i] = v;
        }
    }
    char line[64 + 28 * 9];
    /* SR_RAMHASH_KEY=<address>: also log that u32 (e.g. 8021BB64, frames since the race scene started),
     * to line up two runs whose loading took a different number of frames */
    static uint32_t key_addr = 1;
    if (key_addr == 1) key_addr = getenv("SR_RAMHASH_KEY") ? (uint32_t)strtoul(getenv("SR_RAMHASH_KEY"), NULL, 16) : 0;
    {   /* SR_RAMDUMPKEY=<value>[,<value>...]: RAM to build/ramkey.bin (first value) or
         * build/ramkey_<value>.bin (the others) the first time the key reaches that value */
        static uint32_t done;  /* bit per list entry */
        const char* dk = getenv("SR_RAMDUMPKEY");
        const char* after = getenv("SR_RAMDUMPKEY_AFTER");  /* not before this frame (a later scene) */
        int idx = 0;
        if (key_addr && (!after || step >= (unsigned)atoi(after)))
            for (const char* q = dk; q && *q && idx < 32; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL, idx++) {
                if (done >> idx & 1 || ld32(key_addr) != (uint32_t)atoi(q)) continue;
                done |= 1u << idx;
                char path[64];
                if (q == dk) snprintf(path, sizeof path, DUMP_DIR "ramkey.bin");
                else snprintf(path, sizeof path, DUMP_DIR "ramkey_%d.bin", atoi(q));
                FILE* f = fopen(path, "wb");
                if (f) { fwrite(mem_phys(0), 1, GUEST_RAM_SIZE, f); fclose(f); }
            }
    }
    int n = key_addr ? snprintf(line, 64, "[hash] %u key=%u", step++, ld32(key_addr)) : snprintf(line, 64, "[hash] %u", step++);
    /* SR_RAMHASH_BLOCKS=<from>-<to>[,...] (MB): hash only those blocks (others print "-"), so the
     * measurement stays cheap enough not to slow frames down; "none" logs only the step and key */
    static uint32_t blk_mask = 0;
    static int blk_init;
    if (!blk_init) {
        blk_init = 1;
        const char* bl = getenv("SR_RAMHASH_BLOCKS");
        if (!bl) blk_mask = 0xFFFFFFFFu;
        for (const char* q = bl; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) {
            int a = atoi(q), b = a;
            const char* dash = strchr(q, '-');
            const char* comma = strchr(q, ',');
            if (dash && (!comma || dash < comma)) b = atoi(dash + 1);
            for (int i = a; i <= b && i < 32; i++) if (i >= 0 && (*q >= '0' && *q <= '9')) blk_mask |= 1u << i;
        }
    }
    const uint8_t* ram = mem_phys(0);
    uint32_t hv[32] = {0};
    for (uint32_t blk = 0; blk < GUEST_RAM_SIZE >> 20; blk++) {
        if (!(blk_mask >> blk & 1)) { n += snprintf(line + n, sizeof line - n, " -"); continue; }
        hv[blk] = ram_block_hash(blk);
        n += snprintf(line + n, sizeof line - n, " %08x", hv[blk]);
    }
    rt_log("%s", line);
    ram_hash_ref(step - 1, hv, blk_mask);
    {   /* SR_RAMHASH_SUB=<block>: also 64 checksums of 16 KB each inside that 1 MB block ("[hsub] <step>
         * ..."), to narrow down which variable two runs disagree on */
        static int sub = -2;
        if (sub == -2) sub = getenv("SR_RAMHASH_SUB") ? atoi(getenv("SR_RAMHASH_SUB")) : -1;
        if (sub >= 0 && sub < (int)(GUEST_RAM_SIZE >> 20)) {
            char sl[32 + 64 * 9];
            int m = snprintf(sl, 32, "[hsub] %u", step - 1);
            for (int k = 0; k < 64; k++) {
                const uint32_t* p = (const uint32_t*)(ram + ((size_t)sub << 20) + ((size_t)k << 14));
                uint32_t h = 2166136261u;
                for (size_t i = 0; i < (1u << 14) / 4; i++) h = (h ^ p[i]) * 16777619u;
                m += snprintf(sl + m, sizeof sl - m, " %08x", h);
            }
            rt_log("%s", sl);
        }
    }
}

/* SR_SHOTSTEP=<frame>[,<frame>...] (determinism tests): a screenshot of the frame drawn at those game
 * frames (frame ends), so two runs can be compared picture by picture even when their presented-frame
 * counts differ (the game's 30 fps mode while loading); they are saved in that order */
static void shot_step(void) {
    static const char* list = (const char*)1;
    static unsigned step;
    if (list == (const char*)1) list = getenv("SR_SHOTSTEP");
    step++;
    for (const char* q = list; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
        if ((unsigned)atoi(q) == step) {
            void overlay_request_screenshot(void);
            overlay_request_screenshot();
            rt_log("[det] screenshot requested at game frame %u", step);
        }
    /* SR_SCREENAT=<frame>:<screen mode>[,...] (testing): change the screen setting at that game frame, as the
     * menu does (not saved) */
    static const char* sw = (const char*)1;
    if (sw == (const char*)1) sw = getenv("SR_SCREENAT");
    for (const char* q = sw; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
        if ((unsigned)atoi(q) == step && strchr(q, ':')) {
            void settings_test_screen(int mode);
            settings_test_screen(atoi(strchr(q, ':') + 1));
        }
    /* Fixed-frame picture comparisons in isolated offline test runs. */
    static const char* preset = (const char*)1;
    if (preset == (const char*)1) preset = getenv("SR_PC_PRESET_AT");
    for (const char* q = preset; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
        if ((unsigned)atoi(q) == step && strchr(q, ':'))
            settings_pc_preset(atoi(strchr(q, ':') + 1));
    static const char* rate = (const char*)1;
    if (rate == (const char*)1) rate = getenv("SR_FPS_AT");
    for (const char* q = rate; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
        if ((unsigned)atoi(q) == step && strchr(q, ':')) {
            int fps = atoi(strchr(q, ':') + 1);
            if (settings_pc_fps_valid(fps)) {
                g_settings.pc_fps = fps;
                rt_log("[limit] game step %u cap %d", step, fps);
            }
        }
    /* SR_SCALEAT=<frame>:<scale>[,...] (testing, PC): change the internal resolution at that game frame, as the
     * Picture page does (not saved) */
    static const char* sc = (const char*)1;
    if (sc == (const char*)1) sc = getenv("SR_SCALEAT");
    for (const char* q = sc; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
        if ((unsigned)atoi(q) == step && strchr(q, ':')) {
            void settings_test_scale(int scale);
            settings_test_scale(atoi(strchr(q, ':') + 1));
        }
}

/* SR_POKEAT=<frame>:<addr>:<hex bytes>[,...] (testing): write guest memory at the end of that game frame
 * (frame ends counted from 1, as SR_SHOTSTEP), e.g. 2000:81AAD3A0:0101 */
static void poke_at(void) {
    static const char* list = (const char*)1;
    static unsigned frame;
    if (list == (const char*)1) list = getenv("SR_POKEAT");
    frame++;
    for (const char* q = list; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) {
        char* e;
        if (strtoul(q, &e, 10) != frame || *e != ':') continue;
        uint32_t a = (uint32_t)strtoul(e + 1, &e, 16);
        if (*e != ':') continue;
        unsigned n = 0;
        for (const char* h = e + 1; h[0] && h[1] && h[0] != ','; h += 2, n++) {
            char b[3] = {h[0], h[1], 0};
            *mem_phys((a + n) & 0x3FFFFFFF) = (uint8_t)strtoul(b, NULL, 16);
        }
        rt_log("[poke] frame %u: %u bytes at %08X", frame, n, a);
    }
}

/* the host pauses the game (iOS: Control Center, a call, the app leaving the screen): the game thread waits at
 * its next frame end, so the race, music and timers stop together. Set from the render loop. */
static volatile int g_host_pause;
void rt_host_pause(int on) { g_host_pause = on; rt_clock_hold(on); }  /* timers stop too */

static void frame_end_body(Cpu* c);
/* game frames ended: the same count on every machine of an online race (unlike presented pictures) */
unsigned long long g_game_frames_done;
void hle_frame_end(Cpu* c) {
    g_game_frames_done++;
    { void rbtest_frame_entry(Cpu* c); rbtest_frame_entry(c); }  /* SR_RBTEST (rbtest.c): rollback research */
    while (g_host_pause) platform_sleep_ns(10000000);
    void perftest_frame_begin(void); void perftest_frame_done(void);
    perftest_frame_begin();  /* SR_PERFTEST (perftest.c): the game's work per step */
#ifdef __ANDROID__
    static uint64_t step_start;
    uint64_t now = platform_now_ns();
    if (step_start) platform_game_step_work(now - step_start);  /* ADPF hint (platform_host.c) */
#endif
#ifdef _WIN32
    static int trace = -1;
    static uint64_t previous_end;
    if (trace < 0) trace = getenv("SR_PACE_TRACE") != NULL;
    uint64_t begin = trace ? platform_now_ns() : 0;
#endif
    frame_end_body(c);
#ifdef _WIN32
    if (trace) {
        uint64_t end = platform_now_ns();
        if (previous_end && end - previous_end > 22000000ull)
            rt_log("[step-time] step %llu field %u, work %llu us, frame end %llu us",
                   g_game_frames_done, vi_field_count(), (unsigned long long)((begin - previous_end) / 1000),
                   (unsigned long long)((end - begin) / 1000));
        previous_end = end;
    }
#endif
    perftest_frame_done();
    { void rbtest_frame_exit(void); rbtest_frame_exit(); }
#ifdef __ANDROID__
    step_start = platform_now_ns();
#endif
}

static void frame_end_body(Cpu* c) {
    { void lv_racers_frame(void); lv_racers_frame(); }
    ach_frame();  /* achievements.c */
    if (ach_toast_sound() && !netplay_in_session()) {  /* an unlock: the game's own ring sound (81889620, the ring pick-up) */
        void f_80089120(Cpu*);
        Cpu s = *c;
        s.r[3] = 0xA9013800u;
        f_80089120(&s);
    }
    { void time_trial_frame(void); time_trial_frame(); }  /* Time Attack leaderboard runs (time_trial.c) */
    poke_at();
    { void pack_unpack_frame(Cpu* c); pack_unpack_frame(c); }  /* SR_UNPACK (developer tool, pack_unpack.c) */
    { void char_slots_frame(void); char_slots_frame(); }  /* SR_CHARSLOT test switch (char_slots.c) */
    ram_hash();
    { void netplay_frame_start(void); netplay_frame_start(); }  /* the state checksum for record/replay/online */
    shot_step();
    g_main_thread = ld32(OS_CURRENT_THREAD);
    { void ppc_detclock_step(void); ppc_detclock_step(); }  /* SR_DETCLOCK: game time moves one frame on */
    { void di_det_poll(void); di_det_poll(); }  /* SR_DETCLOCK: a disc command in progress completes */
    { int ppc_detclock(void); void ai_det_frame(void); void sched_det_frame(void);
      if (ppc_detclock()) { ai_det_frame(); sched_det_frame(); } }  /* this frame's audio interrupts; due alarms */
    { int ppc_detclock(void); void si_det_latch(void); if (ppc_detclock()) si_det_latch(); }  /* and the next frame's input */
    {   /* SR_DETCLOCK: no frame pacing (its skips and its 30 fps switch follow the host's timing and
         * change the game's step); the game's own frame end, as on the console, including its own
         * 30 fps mode while loading */
        int ppc_detclock(void); void vi_det_frame_end(uint32_t thread, int in);
        if (ppc_detclock()) {
            if (g_paced) { g_paced = 0; pacing_hand_over(); }
            /* SR_DET_SKIP=1 (testing, online "own frame rate" research): the game's own 30 fps mode on every
             * frame, to compare a session's game state drawn at 60 and at 30 */
            static int det_skip = -1;
            if (det_skip < 0) det_skip = getenv("SR_DET_SKIP") ? atoi(getenv("SR_DET_SKIP")) : 0;
            if (det_skip) st32(GAME_FRAME_MODE, 1);
            { void vote_sounds(Cpu* c); vote_sounds(c); }  /* the online track vote's menu sounds (netplay.c) */
            { void rbtest_frame_wait(void); rbtest_frame_wait(); }
            /* A state-sync race (netplay statesync.inc "Pace"): every machine runs its own copy of the race and
             * no checksums are compared, so the game's undrawn iteration is free to use, as Auto does offline. A
             * machine that is behind runs the next iteration without drawing and without waiting for the retrace:
             * the race keeps its 60 steps a second whatever the machine manages to draw. The mode is put back
             * before the menus (lockstep, checksums) go on. */
            int netplay_ss_skip(void);
            static int ss_paced;
            test_load(ld32(GAME_FRAME_SKIP) == 0);  /* SR_TEST_GAME_LOAD_MS: a machine that is slow at drawing */
            int ss = netplay_ss_skip();
            if (!netplay_in_session()) ss = heavy_stage_skip();
            /* undrawn: the game's skip path. Only once this machine has left a picture out in this race: until
             * then the game's own value stands, as without state sync. */
            if (ss_paced) st32(GAME_FRAME_MODE, ld32(GAME_FRAME_SKIP) != 0 ? 1 : 0);
            vi_det_frame_end(g_main_thread, 1);
            f_8000610C_orig(c);
            vi_det_frame_end(g_main_thread, 0);
            if (ss > 0) {
                ss_paced = 1;
                g_skips_in_row++;
                st32(GAME_FRAME_MODE, 1);
                st32(GAME_FRAME_SKIP, 1);
                set_steps(2.0f);
            } else if (ss_paced) {
                st32(GAME_FRAME_MODE, 0);
                st32(GAME_FRAME_SKIP, 0);
                set_steps((float)(1 + g_skips_in_row));  /* the drawn frame covers the skipped steps too */
                g_skips_in_row = 0;
                if (ss < 0) {  /* the race is over: every machine goes on with the same values */
                    float scale = u32_as_f32(ld32(GAME_SPEED_SCALE));
                    if (!(scale > 0.0f && scale < 8.0f)) scale = 1.0f;
                    st32(GAME_FRAME_STEPS, f32_as_u32(scale));
                    ss_paced = 0;
                }
            }
            return;
        }
    }
    g_paced = 1;
    int mode = g_settings.framerate;
    int skipped = ld32(GAME_FRAME_SKIP) != 0;  /* this iteration's draws were left out */
    test_load(!skipped);
    /* the game thread's work in this iteration: since the previous frame end returned (its wait for the
     * retrace is not work) */
    uint64_t now = platform_now_ns();
    if (!skipped && g_t_exit) {
        double ms = (now - g_t_exit) / 1e6;
        if (ms < 50.0) g_busy_ms = g_busy_ms < 0 ? ms : g_busy_ms * 0.95 + ms * 0.05;
    }
    if (!skipped) {  /* the GP thread's work since the previous drawn frame */
        uint64_t gx_gp_busy_total(void);
        uint64_t total = gx_gp_busy_total();
        if (g_gp_prev) {
            double ms = (double)(total - g_gp_prev) / 40500.0;
            if (ms < 60.0) g_gp_ms = g_gp_ms < 0 ? ms : g_gp_ms * 0.95 + ms * 0.05;
        }
        g_gp_prev = total;
    }
    if (mode != g_prev_mode) {
        auto_restart_schedule();
        g_prev_mode = mode;
        g_s30 = 0;
        g_s30_hold = S30_HOLD_MIN;
        g_s30_since = g_win_field = vi_field_count();
        g_win_trouble = g_win_rebase = 0;
    }
    hle_frame_end_mode(c, mode, skipped);
    g_t_exit = platform_now_ns();
}

static void hle_frame_end_mode(Cpu* c, int mode, int skipped) {

    if (mode == FR_30) {
        st32(GAME_FRAME_MODE, 1);  /* the frame end toggles the skip flag: drawn and undrawn in turn */
        f_8000610C_orig(c);
        set_steps(2.0f);  /* scene resets set this too; a change in the middle of a race does not wait for one */
        stats(!skipped, 0);
        return;
    }

    if (mode == FR_60 && g_s30) {
        st32(GAME_FRAME_MODE, 1);  /* as FR_30 */
        f_8000610C_orig(c);
        set_steps(2.0f);
        g_n_s30_iter++;
        stats(!skipped, 0);
        uint32_t f = vi_field_count();
        double gpu = platform_gpu_frame_ms();
        int fits = g_busy_ms >= 0 && g_busy_ms < S30_FIT_MS && g_gp_ms < S30_FIT_MS && gpu < S30_FIT_MS;
        /* back to 60 after an undrawn iteration (the next one draws, covering both steps) */
        if (skipped && f - g_s30_since >= g_s30_hold && fits) {
            rt_log("[pace] back to 60 after %.1f s at 30: game %.1f ms, GP thread %.1f ms, GPU %.1f ms (limit %.1f)",
                   (f - g_s30_since) / 60.0, g_busy_ms, g_gp_ms, gpu, S30_FIT_MS);
            g_s30 = 0;
            g_s30_since = g_win_field = f;
            g_win_trouble = g_win_rebase = 0;
            st32(GAME_FRAME_MODE, 0);
            auto_restart_schedule();
        }
        return;
    }

    /* FR_AUTO, and FR_60 at 60. An undrawn iteration ends through the game's skip path (mode 1, skip
     * 1 -> 0: no present, no wait); a drawn one through the normal path (mode 0): wait for the retrace,
     * present. */
    int late = 0;
    st32(GAME_FRAME_MODE, skipped ? 1 : 0);
    if (!skipped) {
        /* this step's present was due at retrace g_base + g_steps + 1: if that has passed, present now */
        late = (int32_t)(vi_field_count() - (g_base + g_steps + 1)) >= 0;
        g_present_now = late ? ld32(OS_CURRENT_THREAD) : 0;
    }
    f_8000610C_orig(c);
    g_present_now = 0;
    g_steps++;

    int32_t lag = (int32_t)(vi_field_count() - (g_base + g_steps));
    if (lag > FR_REBASE || lag < -2) {
        g_base = vi_field_count() - g_steps;
        lag = 0;
        g_n_rebase++;
        g_win_rebase = 1;  /* a load or a hitch: not a reason to switch to 30 */
    }
    if (mode == FR_60) {  /* keeps falling behind: the game's steady 30 fps mode from the next iteration */
        g_win_trouble += late + (lag >= 1);
        uint32_t f = vi_field_count();
        if (f - g_win_field >= 60) {
            if (g_win_trouble >= S30_TROUBLE && !g_win_rebase) {
                if (f - g_s30_since < S30_SHORT && g_n_s30_total)
                    g_s30_hold = g_s30_hold * 2 > S30_HOLD_MAX ? S30_HOLD_MAX : g_s30_hold * 2;
                else if (f - g_s30_since >= 2 * S30_SHORT)
                    g_s30_hold = S30_HOLD_MIN;
                g_s30 = 1;
                rt_log("[pace] switch to 30: %d late frames in 60 retraces; game %.1f ms, GP thread %.1f ms, GPU %.1f ms; "
                       "next try at 60 after %.0f s", g_win_trouble, g_busy_ms, g_gp_ms, platform_gpu_frame_ms(),
                       g_s30_hold / 60.0);
                g_s30_since = f;
                g_n_s30_switch++;
                g_n_s30_total++;
            }
            g_win_field = f;
            g_win_trouble = g_win_rebase = 0;
        }
    }
    if (lag >= 1 && g_skips_in_row < FR_MAX_SKIPS) {  /* behind: the next iteration only runs the game */
        g_skips_in_row++;
        st32(GAME_FRAME_MODE, 1);
        st32(GAME_FRAME_SKIP, 1);
        set_steps(2.0f);  /* as the game's own mode during an undrawn iteration */
    } else {
        st32(GAME_FRAME_MODE, 0);
        st32(GAME_FRAME_SKIP, 0);
        set_steps((float)(1 + g_skips_in_row));  /* the drawn frame covers the skipped steps too */
        g_skips_in_row = 0;
    }
    stats(!skipped, late);
}
