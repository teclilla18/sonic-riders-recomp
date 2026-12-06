/* Right-stick look around the game's solo race camera.
 * The game keeps its own camera and culling. Only the rendered view and
 * normal matrices are rotated. The director owns the intro and any stage flybys. */
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "runtime.h"
#include "rr_math.h"

static int g_env = -1;
static float g_yaw, g_pitch;
static uint32_t g_last_step;

typedef struct { float m[3][4]; int on; uint32_t step; } CamD;
static CamD g_d[2];
static _Atomic int g_d_cur;

int cam_look_enabled(void) {
    if (g_env < 0) {
        const char* e = getenv("SR_CAMERA");
        g_env = e && !strcmp(e, "on");
    }
    return g_env;
}

int shoes_countdown_active(void);
int shoes_race_started(void);

static int race_look_allowed(void) {
    return GAME_MODE() == GAME_TOP_MODE_RACE && !ld32(GAME_MENU_FLAG) &&
           ld32(GAME_RACE_PHASE) != GAME_RACE_FINISHED &&
           (shoes_countdown_active() || shoes_race_started()) &&
           !netplay_in_session();
}

int cam_look_race(void) {
    if (race_look_allowed()) return 1;
    g_yaw = g_pitch = 0.0f;
    g_last_step = 0;
    return 0;
}

static void publish(const float m[3][4], int on, uint32_t step) {
    int n = 1 - atomic_load(&g_d_cur);
    memcpy(g_d[n].m, m, sizeof g_d[n].m);
    g_d[n].on = on;
    g_d[n].step = step;
    atomic_store(&g_d_cur, n);
}

/* the right stick (C stick) -> look-around angles: the stick's direction picks where to look from (right = his right
 * side, down = behind, up = a little higher); eased towards it while held, back to 0 on release */
static void look_update(const GcPad* p, uint32_t step) {
    uint32_t n = step - g_last_step;
    g_last_step = step;
    if (n > 4) {
        g_yaw = g_pitch = 0.0f;
        n = 1;
    }
    float sx = ((int)p->c_x - 128) / 100.0f, sy = ((int)p->c_y - 128) / 100.0f;
    float mag = sqrtf(sx * sx + sy * sy);
    float ty = 0, tp = 0, rate = 0.22f;  /* release: back to the game's camera */
    if (mag > 0.25f) {
        if (mag > 1) mag = 1;
        float m = (mag - 0.25f) / 0.75f;
        ty = atan2f(-sx, sy);                    /* up 0, right -90 degrees, down 180 (behind), left +90 */
        if (sy > 0) tp = 0.45f * m * sy / mag;  /* up lifts the view */
        rate = 0.18f;
    }
    for (uint32_t i = 0; i < n; i++) {
        float d = ty - g_yaw;
        while (d > 3.14159265f) d -= 6.2831853f;
        while (d < -3.14159265f) d += 6.2831853f;
        g_yaw += d * rate;
        g_pitch += (tp - g_pitch) * rate;
    }
    if (g_yaw > 3.14159265f) g_yaw -= 6.2831853f;
    if (g_yaw < -3.14159265f) g_yaw += 6.2831853f;
    if (mag <= 0.25f && fabsf(g_yaw) < 2e-3f && fabsf(g_pitch) < 2e-3f) g_yaw = g_pitch = 0;
}

/* Rotate the scene in view space around the racer. */
static void orbit(float O[3][4], const float pv[3], const float up[3], const float fwd[3]) {
    float side[3], qy[4], qp[4], q[4];
    rr_cross(side, up, fwd);
    rr_norm3(side);
    rr_q_axis(qy, up, -g_yaw);
    rr_q_axis(qp, side, g_pitch);
    rr_q_mul(q, qy, qp);
    float R[3][3];
    for (int k = 0; k < 3; k++) {
        float e[3] = {k == 0, k == 1, k == 2}, r[3];
        rr_q_rotate(r, q, e);
        for (int j = 0; j < 3; j++) R[j][k] = r[j];
    }
    for (int j = 0; j < 3; j++) {
        for (int k = 0; k < 3; k++) O[j][k] = R[j][k];
        O[j][3] = pv[j] - (R[j][0] * pv[0] + R[j][1] * pv[1] + R[j][2] * pv[2]);
    }
}

void cam_look_racer(const float body[3], const float up[3], const float fwd[3], uint32_t step) {
    GcPad p;
    input_get_pad(0, &p);
    look_update(&p, step);
    float matrix[3][4];
    orbit(matrix, body, up, fwd);
    int on = fabsf(g_yaw) >= 1e-3f || fabsf(g_pitch) >= 1e-3f;
    publish(matrix, on, step);
    if (getenv("SR_CAMERA_TRACE") && on)
        rt_log("[camera] right stick at step %u, yaw %.3f pitch %.3f", step, g_yaw, g_pitch);
}

/* gx_fifo.c (GP thread): an XF load of n words at addr; persp = the projection now is perspective. Rewrites
 * position matrices (0x000-0x077, 12 words) and normal matrices (0x400-0x45F, 9 words) in place (host-endian
 * words, already read from the FIFO). */
void cam_look_xf(uint32_t addr, uint32_t* w, uint32_t n, int persp) {
    if (!persp) return;
    const CamD* d = &g_d[atomic_load(&g_d_cur)];
    if (!d->on || ld32(0x8021BB64u) - d->step > 8 || !race_look_allowed()) return;
    if (addr < 0x78 && n == 12 && addr % 4 == 0) {
        float m[3][4], o[3][4];
        memcpy(m, w, sizeof m);
        rr_m_mul(o, (const float(*)[4])d->m, (const float(*)[4])m);
        memcpy(w, o, sizeof o);
    } else if (addr >= 0x400 && addr < 0x460 && n == 9) {
        float m[3][3], o[3][3];
        memcpy(m, w, sizeof m);
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 3; k++) o[r][k] = d->m[r][0] * m[0][k] + d->m[r][1] * m[1][k] + d->m[r][2] * m[2][k];
        memcpy(w, o, sizeof o);
    }
}

