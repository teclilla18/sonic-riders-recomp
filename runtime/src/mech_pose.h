/* A machine that moves by itself (gear/<Name>/machine.rrmech, tools/super_flight/cyclone.py: Tails' Cyclone): its parts are rigid; each has a place and
 * a turn per frame of each motion. The same sum is done twice, from the same numbers: by the game thread for the seat (bike_gear.c, rr_anim.c) and
 * by the renderer for the picture (gx_custom_racer.h). Points of gear.glb -> the machine's own space (0 = the road under it, y up, z ahead). */
#ifndef MECH_POSE_H
#define MECH_POSE_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rr_math.h"
enum { MECH_MATS = 14, MECH_PARTS = 13, MECH_SEAT = 13, MECH_ROWS = 14, MECH_WHEELS = 11, MECH_BODY = 0 };
enum { MECH_FOLD, MECH_DRIVE, MECH_DRIVE_L, MECH_DRIVE_R, MECH_STAND, MECH_SHOT, MECH_WALK, MECH_CLIPS };
typedef struct { float spin, fold /* 0 on its feet, 1 on its wheels */, side /* -1..1, + to the right on the screen */, side_v /* how fast that changes */, step /* 0 stands, 1 walks */, phase /* of the walk, 0..1 */, time, kick /* it has fired: 1 -> 0 */; } MechIn;
typedef struct { uint32_t owner[MECH_MATS]; float radius, rest[MECH_ROWS][3]; int n[MECH_CLIPS]; float* d[MECH_CLIPS]; } Mech;

static Mech* mech_load(const char* dir) {
    char p[640], magic[4];
    uint32_t h[4];
    snprintf(p, sizeof p, "%s/machine.rrmech", dir);
    FILE* f = fopen(p, "rb");
    if (!f) return NULL;
    Mech* m = calloc(1, sizeof *m);
    int ok = m && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RMC1", 4) && fread(h, 16, 1, f) == 1 && h[0] == MECH_MATS && h[1] == MECH_PARTS && h[2] == MECH_CLIPS &&
             fread(m->owner, sizeof m->owner, 1, f) == 1 && fread(&m->radius, 4, 1, f) == 1 && fread(m->rest, sizeof m->rest, 1, f) == 1;
    for (int k = 0; ok && k < MECH_MATS; k++) ok = m->owner[k] < MECH_PARTS;
    for (int c = 0; ok && c < MECH_CLIPS; c++) {
        uint32_t n = 0;
        const size_t row = sizeof(float) * 7 * MECH_ROWS;
        ok = fread(&n, 4, 1, f) == 1 && n > 0 && n < 4096 && (m->d[c] = malloc(row * n)) != NULL && fread(m->d[c], row, n, f) == n;
        for (uint32_t i = 0; ok && i < 7u * MECH_ROWS * n; i++) ok = isfinite(m->d[c][i]);
        m->n[c] = (int)n;
    }
    fclose(f);
    if (ok) return m;
    if (m) for (int c = 0; c < MECH_CLIPS; c++) free(m->d[c]);
    free(m);
    return NULL;
}
static void mech_mix(float a[MECH_ROWS][7], const float* b, float u) {
    if (u <= 0.0f) return;
    for (int p = 0; p < MECH_ROWS; p++) { for (int k = 0; k < 3; k++) a[p][k] += (b[7 * p + k] - a[p][k]) * u; rr_q_slerp(a[p] + 3, a[p] + 3, b + 7 * p + 3, u); }
}
static void mech_frame(const Mech* m, int c, float x, int loop, float out[MECH_ROWS][7]) {
    const int last = m->n[c] - 1;                          /* a loop's last frame is its first */
    x = !(x > 0.0f) ? 0.0f : loop && last > 0 ? fmodf(x, (float)last) : fminf(x, (float)last);
    const int i = (int)x < last ? (int)x : last;
    memcpy(out, m->d[c] + 7 * MECH_ROWS * i, sizeof(float) * 7 * MECH_ROWS);
    if (i < last) mech_mix(out, m->d[c] + 7 * MECH_ROWS * (i + 1), x - (float)i);
}
/* 3 x 4 rows for each part and, as the last one, the seat (from where it is as it drives) */
static void mech_pose(const Mech* m, const MechIn* in, float out[MECH_ROWS][12]) {
    float a[MECH_ROWS][7], b[MECH_ROWS][7];
    const float fold = in->fold < 0 ? 0 : in->fold > 1 ? 1 : in->fold;
    if (fold < 1.0f) {                                      /* on its feet */
        mech_frame(m, MECH_STAND, in->time, 1, a);
        if (in->step > 0) { mech_frame(m, MECH_WALK, in->phase * (float)(m->n[MECH_WALK] - 1), 1, b); mech_mix(a, b[0], in->step); }
        if (in->kick > 0) { mech_frame(m, MECH_SHOT, in->time, 1, b); mech_mix(a, b[0], in->kick * (1.0f - in->step)); }
    }
    if (fold > 0.0f) {                                      /* on its wheels */
        float w[MECH_ROWS][7];
        mech_frame(m, MECH_DRIVE, in->time, 1, w);
        const float side = in->side < -1 ? -1 : in->side > 1 ? 1 : in->side;
        if (fabsf(side) > 0.01f) { mech_frame(m, side > 0 ? MECH_DRIVE_R : MECH_DRIVE_L, in->time, 1, b); mech_mix(w, b[0], fabsf(side)); }   /* nose and lean go into the bend */
        if (fold >= 1.0f) memcpy(a, w, sizeof a);
        else {                                              /* between: its own way, frames 12 to 60 of it */
            mech_frame(m, MECH_FOLD, 12.0f + 48.0f * fold, 0, b);
            mech_mix(a, b[0], fold < 0.2f ? fold / 0.2f : 1.0f);
            if (fold > 0.8f) mech_mix(a, w[0], (fold - 0.8f) / 0.2f);
        }
    }
    for (int p = 0; p < MECH_ROWS; p++) {
        float q[4], r[3], x[3] = {1, 0, 0}, e[3];
        memcpy(q, a[p] + 3, sizeof q);
        if (p >= MECH_WHEELS && p < MECH_PARTS) { float s[4], o[4]; rr_q_axis(s, x, in->spin); rr_q_mul(o, q, s); memcpy(q, o, sizeof q); }
        rr_q_norm(q);
        for (int c = 0; c < 3; c++) { e[0] = e[1] = e[2] = 0; e[c] = 1; rr_q_rotate(r, q, e); for (int k = 0; k < 3; k++) out[p][4 * k + c] = r[k]; }
        rr_q_rotate(r, q, m->rest[p]);
        for (int k = 0; k < 3; k++) out[p][4 * k + 3] = a[p][k] - r[k];
    }
}
#endif
