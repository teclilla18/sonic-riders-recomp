#pragma once
#include "settings.h"

/* All decision state lives on the GL thread. Never write adaptive values to
 * preferences, game memory or network state. */
typedef struct {
    int level, warm, n, heavy, spare, hold, retry, probation;
    float sum, last;
} PcBudget;

static inline void pc_budget_reset(PcBudget* b) {
    PcBudget zero = {0};
    *b = zero;
    b->warm = 90;
}

/* Evaluate windows, not one-off hitches. Wait longer to restore effects, and
 * back off after an unsuccessful restore so a marginal GPU doesn't oscillate. */
static inline void pc_budget_sample(PcBudget* b, float ms, int limit) {
    if (!(ms > 0 && ms < 100)) return;
    if (b->warm) { b->warm--; return; }
    b->sum += ms > 33 ? 33 : ms;
    if (++b->n < 60) return;
    b->last = b->sum / b->n;
    b->n = 0;
    b->sum = 0;
    if (b->retry) b->retry--;
    if (b->probation) b->probation--;
    if (b->hold) { b->hold--; return; }
    b->heavy = b->last > 15.5f ? b->heavy + 1 : 0;
    b->spare = b->last < (b->level == 3 ? 6.0f : 11.0f) ? b->spare + 1 : 0;
    if (b->heavy >= 2 && b->level < limit) {
        b->level++;
        b->hold = 2;
        if (b->probation) b->retry = 30;
        b->probation = 0;
    } else if (b->spare >= 6 && b->level && !b->retry) {
        b->level--;
        b->hold = 3;
        b->probation = 12;
    } else return;
    b->heavy = b->spare = 0;
}

/* High switches to 3x. As in the benchmark, require a measurement at that
 * output size or higher. A window ending in a restore still reflects the
 * cheaper settings, so wait for a full window at the restored quality. */
static inline int pc_suggest_preset(const PcBudget* b, int previous_level, int output) {
    if (b->level >= 2 || b->last > 15.5f) return PC_PERFORMANCE;
    if (!previous_level && !b->level && output >= 3 && b->last > 0 && b->last < 8.0f) return PC_HIGH;
    return PC_BALANCED;
}

typedef struct {
    float gpu_ms;
    int level, scale, output, targets_mb, recommendation, samples, track, race;
    int display, peak;
    char gpu[96];
} PcPictureInfo;

#ifdef __cplusplus
extern "C" {
#endif
const PcPictureInfo* render_pc_picture_info(void);
typedef struct {
    int active, capture, result;
    float x, y, z, yaw, pitch, exposure, focus, blur;
} PcPhoto;
PcPhoto* render_pc_photo(void);
#ifdef __cplusplus
}
#endif
