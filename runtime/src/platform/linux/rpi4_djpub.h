/* rpi4_djpub.h: publishing a vertex decode job cheaply on the Raspberry Pi 4 build (SR_RPI4; included by
 * gx_render.c only, after FastPlan).
 *
 * In busy races (4-6 thousand draws a frame) the GP thread spent ~1.2 us per draw publishing the job to the
 * decode helper (perf, 2026-12-15): every job held a copy of the draw's whole FastPlan (656 B; 4096 jobs =
 * 2.7 MB, more than the 1 MB L2, so the copies missed), and the four job counters shared one cache line,
 * which the helper's compare-and-swap kept taking away: the release store of g_dj_pub waited for both.
 *
 * Here a job points at a plan kept in an array of its own. A draw whose plan equals the last one queued uses
 * it again (a model is drawn as a run of draws with the same arrays and formats), and a new plan copies only
 * what decode_fast reads (not the unused texture coordinate slots). The counters sit on cache lines of their
 * own. The decoding is unchanged: the same plan contents, bit for bit.
 *
 * SR_NO_DJPUB=1: the whole plan copied for every job and the counters packed in one line, as before. */
#ifndef RPI4_DJPUB_H
#define RPI4_DJPUB_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct DecJob { const FastPlan* fp; GxVertex* out; uint32_t count, src; } DecJob;

/* the counters: g_dj_pub (written by the GP thread), g_dj_next and g_dj_done (the helper), g_dj_sleeping */
static _Alignas(64) _Atomic uint32_t g_djpub_ctr[64];
static struct { _Alignas(64) _Atomic uint32_t* p[4]; } g_djpub_ctrp = {
    {&g_djpub_ctr[0], &g_djpub_ctr[16], &g_djpub_ctr[32], &g_djpub_ctr[48]}};
#define g_dj_pub (*g_djpub_ctrp.p[0])
#define g_dj_next (*g_djpub_ctrp.p[1])
#define g_dj_done (*g_djpub_ctrp.p[2])
#define g_dj_sleeping (*g_djpub_ctrp.p[3])

static int g_djpub_on = 1;
static FastPlan* g_djpub_plans;      /* GP thread; the helper reads the ones its jobs point at */
static const FastPlan* g_djpub_last;  /* the plan of the last job queued in this batch */
static uint32_t g_djpub_n;
static uint64_t g_djpub_jobs, g_djpub_new;

__attribute__((constructor)) static void djpub_init(void) {
    const char* e = getenv("SR_NO_DJPUB");
    if (e && atoi(e) != 0) {
        g_djpub_on = 0;
        for (int k = 0; k < 4; k++) g_djpub_ctrp.p[k] = &g_djpub_ctr[k];
    }
}

_Static_assert(offsetof(FastPlan, tmtx_direct) + sizeof(int) * 8 == 19 * 4, "FastPlan: matrices not packed");
_Static_assert(offsetof(FastPlan, ntex) == offsetof(FastPlan, tex) + sizeof(FastAttr) * 8, "FastPlan: tex not before ntex");

static inline int djpub_attr_eq(const FastAttr* a, const FastAttr* b) {
    return a->type == b->type && a->adv == b->adv && a->base == b->base && a->stride == b->stride && a->rd == b->rd &&
           a->host == b->host && a->hlen == b->hlen && !memcmp(&a->scale, &b->scale, sizeof a->scale);
}

/* field by field (FastAttr has padding); only what decode_fast reads */
static int djpub_plan_eq(const FastPlan* a, const FastPlan* b) {
    if (memcmp(a, b, offsetof(FastPlan, tmtx_direct) + sizeof a->tmtx_direct)) return 0;
    if (!djpub_attr_eq(&a->pos, &b->pos) || !djpub_attr_eq(&a->nrm, &b->nrm) || a->nrm_skip != b->nrm_skip ||
        a->ntex != b->ntex)
        return 0;
    for (int c = 0; c < 2; c++)
        if (a->col_type[c] != b->col_type[c] || a->col_adv[c] != b->col_adv[c] || a->col_base[c] != b->col_base[c] ||
            a->col_stride[c] != b->col_stride[c] || a->col[c] != b->col[c])
            return 0;
    for (int j = 0; j < a->ntex; j++) {
        int t = a->texi[j];
        if (t != b->texi[j] || !djpub_attr_eq(&a->tex[t], &b->tex[t])) return 0;
    }
    return 1;
}

/* the plan for job n of the batch (n == 0: a new batch, every job of the last one finished) */
static const FastPlan* djpub_plan(const FastPlan* fp, uint32_t n, uint32_t cap) {
    if (!g_djpub_plans) {
        g_djpub_plans = malloc(sizeof(FastPlan) * cap);
        if (!g_djpub_plans) rt_fatal("out of memory (decode helper)");
        rt_log("[gx] decode job publish: %s", g_djpub_on ? "plans kept and reused, counters on their own lines"
                                                          : "whole plan per job (SR_NO_DJPUB=1)");
    }
    if (!g_djpub_on) {
        g_djpub_plans[n] = *fp;
        return &g_djpub_plans[n];
    }
    if (n == 0) { g_djpub_n = 0; g_djpub_last = NULL; }
    if (!(++g_djpub_jobs & 0xFFFFF))
        rt_log("[djpub] %llu jobs, plan reused for %.1f%%", (unsigned long long)g_djpub_jobs,
               100.0 * (double)(g_djpub_jobs - g_djpub_new) / (double)g_djpub_jobs);
    if (g_djpub_last && djpub_plan_eq(fp, g_djpub_last)) return g_djpub_last;
    FastPlan* d = &g_djpub_plans[g_djpub_n++];  /* at most one new plan per job: n + 1 <= cap */
    memcpy(d, fp, offsetof(FastPlan, tex));
    for (int j = 0; j < fp->ntex; j++) d->tex[fp->texi[j]] = fp->tex[fp->texi[j]];
    memcpy(&d->ntex, &fp->ntex, sizeof *fp - offsetof(FastPlan, ntex));
    g_djpub_new++;
    return g_djpub_last = d;
}
#endif
