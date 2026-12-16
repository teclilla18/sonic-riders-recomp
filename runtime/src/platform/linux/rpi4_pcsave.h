/* rpi4_pcsave.h: the periodic pipeline cache save off the render thread on the Raspberry Pi 4 build (SR_RPI4;
 * included by render_vk.c only, before pcache_save).
 *
 * pcache_save(0) runs on the render thread right after the present, at most every 10 s, when a pipeline was made.
 * It read the whole cache twice with vkGetPipelineCacheData (15 MB on the Pi) and hashed it there: the frame took
 * 70-90 ms, once ~10 s after start (the pipelines prewarmed from the disk count as new) and again in a race
 * ~10 s after the first pipeline it had not met before, even when nothing was to be written (logs play_*,
 * 2026-12-16: 13 of 13 present stalls right after "pipeline cache saving/unchanged").
 *
 * Here the reading, the hash, the compare with the disk and the write happen on a helper thread on cpu0 (role 3,
 * the least busy core). The pipeline cache is internally synchronized (the prewarm helper already makes pipelines
 * in it while the render thread does). The pipeline keys file is still written on the render thread (small). A
 * forced save (exit) and device_teardown first join the helper, so it never reads a destroyed cache and never
 * writes the file at the same time as the forced save.
 *
 * SR_NO_PCASYNC=1: as before, all on the render thread. */
#ifndef RPI4_PCSAVE_H
#define RPI4_PCSAVE_H
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <threads.h>

static int g_pcs_on = -1;   /* -1: SR_NO_PCASYNC not read yet */
static thrd_t g_pcs_thr;
static int g_pcs_live;      /* render thread: a helper was started and not joined yet */
static atomic_int g_pcs_busy;

typedef struct { unsigned fresh, total; } PcsArg;

static int pcs_thread(void* arg) {
    PcsArg a = *(PcsArg*)arg;
    free(arg);
    rt_thread_pin(3);  /* cpu0: off the game, render and GP cores */
    uint64_t t0 = platform_now_ns();
    size_t n = 0;
    void* d = NULL;
    if (vkGetPipelineCacheData(g_dev, g_pcache, &n, NULL) == VK_SUCCESS && n && (d = malloc(n)) &&
        vkGetPipelineCacheData(g_dev, g_pcache, &n, d) == VK_SUCCESS) {
        uint64_t h = pcache_hash(d, n);
        double ms = (double)(platform_now_ns() - t0) / 1e6;
        if (n == g_pcache_disk_len && h == g_pcache_disk_hash) {
            rt_log("[vk] pipeline cache unchanged (%u pipelines, %zu KB, read in %.0f ms on the helper): not rewritten",
                   a.total, n >> 10, ms);
            free(d);
        } else {
            rt_log("[vk] pipeline cache saving: %u pipelines, %zu KB (%u made since the last save; read in %.0f ms on the helper)",
                   a.total, n >> 10, a.fresh, ms);
            PcacheJob* j = malloc(sizeof *j);
            if (j) {
                j->data = d;
                j->n = n;
                j->hash = h;
                pcache_write(j);  /* frees j and the data */
            } else {
                free(d);
            }
        }
    } else {
        free(d);
        __atomic_fetch_add(&g_pipes_new, a.fresh, __ATOMIC_RELAXED);  /* not saved: again at the next save */
    }
    atomic_store_explicit(&g_pcs_busy, 0, memory_order_release);
    return 0;
}

/* render thread: wait for the helper (if any) to finish */
static void rpi4_pcsave_wait(void) {
    if (!g_pcs_live) return;
    thrd_join(g_pcs_thr, NULL);
    g_pcs_live = 0;
}

/* render thread, in place of pcache_save: 1 = done here, 0 = the caller saves as before */
static int rpi4_pcsave(int force) {
    if (g_pcs_on < 0) {
        g_pcs_on = getenv("SR_NO_PCASYNC") == NULL;
        rt_log("[vk] pipeline cache saves: %s", g_pcs_on ? "read, hashed and written on a helper thread (cpu0)"
                                                        : "on the render thread (SR_NO_PCASYNC)");
    }
    if (!g_pcs_on) return 0;
    if (force) {  /* the save at exit: as before, after the helper */
        rpi4_pcsave_wait();
        return 0;
    }
    uint64_t now = platform_now_ns();
    if (now - g_pcache_saved_ns < 10000000000ull) return 1;
    keys_save();
    if (g_mali_safe || atomic_load_explicit(&g_pcs_busy, memory_order_acquire)) return 1;
    unsigned fresh = __atomic_exchange_n(&g_pipes_new, 0, __ATOMIC_RELAXED);
    if (!fresh) return 1;
    rpi4_pcsave_wait();  /* the last helper has finished (not busy): join it */
    PcsArg* a = malloc(sizeof *a);
    if (a) {
        a->fresh = fresh;
        a->total = g_pipes_total;
        atomic_store_explicit(&g_pcs_busy, 1, memory_order_relaxed);
        if (thrd_create(&g_pcs_thr, pcs_thread, a) == thrd_success) {
            g_pcs_live = 1;
            g_pcache_saved_ns = now;
            return 1;
        }
        atomic_store_explicit(&g_pcs_busy, 0, memory_order_relaxed);
        free(a);
    }
    __atomic_fetch_add(&g_pipes_new, fresh, __ATOMIC_RELAXED);
    return 0;  /* no thread: as before */
}

#endif
