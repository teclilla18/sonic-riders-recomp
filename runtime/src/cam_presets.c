/* Camera presets (render only, a development and viewing aid): Y on the first pad cycles chase cameras of
 * different heights and distances and a first-person view, in the style of driving games.
 *
 * Nothing in guest RAM changes. The game keeps its own camera; at the GPU each 3D position matrix (view x model)
 * is left-multiplied by D, the move from the game's camera to ours, and each normal matrix by D's rotation. D is
 * built in the game's view space from the first racer's body as rr_anim.c rebuilds it at the racer's draw, so it
 * is the move "from where the game's camera is to where ours should be", which changes little from one frame to
 * the next (the GP thread may still be parsing the previous frame when a new D is published).
 *
 * Right stick (C stick) looks around while it is held, in every preset: left / right swing the camera round the
 * racer (full right = his right side), down looks back, up lifts the view; let go and it eases back to the
 * preset's own place quickly and smoothly (first person turns the head instead of orbiting). Driving-game style.
 *
 * SR_CAMERA=on turns the presets on (Y cycles, starting at the game's camera); SR_CAMERA=N (1-4) starts at
 * preset N (for tests). Off by default while this is a development aid. Only in races with one
 * view (split screen keeps the game's cameras). The game still culls with its own camera: far presets may show
 * an object popping in at the edges. */
#include <stdio.h>
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"
#include "rr_math.h"

enum { CAM_GAME, CAM_NEAR, CAM_HIGH, CAM_FAR, CAM_FIRST, CAM_CYCLE, CAM_SIDE = CAM_CYCLE, CAM_N };
static const char* const k_name[CAM_N] = {"game camera", "near chase", "high chase", "far chase", "first person",
                                          "side view (animation work)"};
/* chase presets: distance behind, height above, look-ahead, look height, all in body heights */
static const float k_chase[CAM_N][4] = {
    {0, 0, 0, 0}, {2.4f, 0.75f, 1.2f, 0.45f}, {3.4f, 1.9f, 1.6f, 0.35f}, {5.2f, 1.3f, 2.0f, 0.5f}, {0, 0, 0, 0},
    {0, 0, 0, 0}};

static int g_env = -1;
static int g_preset;
static float g_yaw, g_pitch;  /* right-stick look-around, radians, smoothed */
static uint16_t g_prev_buttons;

/* D for the GP thread, double-buffered */
typedef struct { float m[3][4]; int on; } CamD;
static CamD g_d[2];
static _Atomic int g_d_cur;
static uint32_t g_d_frame;  /* the step at which D was last built (stale D switches itself off) */

static void env_init(void) {
    if (g_env >= 0) return;
    const char* e = getenv("SR_CAMERA");
    g_env = e && e[0] && !(e[0] == '0' && !e[1]);  /* SR_CAMERA=on: start at the game's camera, Y cycles */
    if (e && e[0] > '0' && e[0] < '0' + CAM_N && !e[1]) g_preset = e[0] - '0';
}

int cam_presets_enabled(void) {
    env_init();
    return g_env;
}
int cam_presets_first_person(void) { return g_env > 0 && g_preset == CAM_FIRST; }

static void publish(const float m[3][4], int on) {
    int n = 1 - atomic_load(&g_d_cur);
    memcpy(g_d[n].m, m, sizeof g_d[n].m);
    g_d[n].on = on;
    atomic_store(&g_d_cur, n);
}

/* the right stick (C stick) -> look-around angles: the stick's direction picks where to look from (right = his right
 * side, down = behind, up = a little higher); eased towards it while held, back to 0 on release */
static void look_update(const GcPad* p, uint32_t step) {
    static uint32_t last;
    uint32_t n = step - last;
    last = step;
    if (n > 4) n = 1;
    float sx = ((int)p->c_x - 128) / 100.0f, sy = ((int)p->c_y - 128) / 100.0f;
    float mag = sqrtf(sx * sx + sy * sy);
    float ty = 0, tp = 0, rate = 0.22f;  /* release: back to the preset in about a third of a second */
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

/* O: rotate the scene (view space) round pivot pv by the look-around angles: yaw round the racer's up, pitch round
 * the side axis. sgn -1 = the camera orbits the pivot (the scene turns the other way), +1 = the camera turns in
 * place at the pivot (first person) */
static void orbit(float O[3][4], const float pv[3], const float up[3], const float fwd[3], float sgn) {
    float side[3], qy[4], qp[4], q[4];
    rr_cross(side, up, fwd);
    rr_norm3(side);
    rr_q_axis(qy, up, sgn * g_yaw);
    rr_q_axis(qp, side, sgn * -g_pitch);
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

/* rr_anim.c, at the first racer's draw (game thread): body and head in the game's view space, the racer's
 * up and forward (unit, view space), the body height in view units, and the step counter */
void cam_presets_racer(const float body[3], const float head[3], const float up[3], const float fwd[3], float h,
                       uint32_t step) {
    env_init();
    if (!g_env) return;
    GcPad p;
    input_get_pad(0, &p);
    if ((p.buttons & 0x0800) && !(g_prev_buttons & 0x0800)) {
        g_preset = g_preset >= CAM_CYCLE ? CAM_GAME : (g_preset + 1) % CAM_CYCLE;
        rt_log("[camera] %s", k_name[g_preset]);
    }
    g_prev_buttons = p.buttons;
    g_d_frame = step;
    static const float I[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    look_update(&p, step);
    if (h <= 1e-6f) { publish(I, 0); return; }
    if (g_preset == CAM_GAME) {
        if (fabsf(g_yaw) < 1e-3f && fabsf(g_pitch) < 1e-3f) { publish(I, 0); return; }
        float O[3][4];
        orbit(O, body, up, fwd, -1.0f);
        publish(O, 1);
        return;
    }

    /* the forward direction, smoothed (it is in the game camera's space, which already follows the racer) */
    static float sf[3];
    static uint32_t last_step;
    if (step - last_step > 4) memcpy(sf, fwd, sizeof sf);
    last_step = step;
    for (int i = 0; i < 3; i++) sf[i] += (fwd[i] - sf[i]) * 0.25f;
    float f[3] = {sf[0], sf[1], sf[2]};
    rr_norm3(f);

    float c[3], t[3];
    if (g_preset == CAM_FIRST) {  /* at the eyes: from the head a little forward, looking ahead and slightly down */
        for (int i = 0; i < 3; i++) {
            c[i] = head[i] + f[i] * 0.10f * h + up[i] * 0.05f * h;
            t[i] = c[i] + f[i] * 4.0f * h - up[i] * 0.35f * h;
        }
    } else if (g_preset == CAM_SIDE) {  /* beside the racer at hip height, looking at him */
        float side[3];
        rr_cross(side, up, f);
        rr_norm3(side);
        /* SR_CAMERA_SIDE=distance[,camera height[,aim height[,azimuth from the front]]].
         * Distances use body heights; a negative distance uses the opposite side. */
        static float dist = 0, ch = 0.1f, th = 0, azimuth = 90.0f;
        if (dist == 0) {
            const char* e = getenv("SR_CAMERA_SIDE");
            if (e) sscanf(e, "%f,%f,%f,%f", &dist, &ch, &th, &azimuth);
            if (dist == 0) dist = 2.0f;
        }
        float radians = azimuth * (3.14159265358979323846f / 180.0f);
        float lateral = azimuth == 90.0f ? 1.0f : sinf(radians);
        float forward = azimuth == 90.0f ? 0.0f : cosf(radians);
        for (int i = 0; i < 3; i++) {
            c[i] = body[i] + (side[i] * lateral + f[i] * forward) * dist * h + up[i] * ch * h;
            t[i] = body[i] + up[i] * th * h;
        }
    } else {
        const float* k = k_chase[g_preset];
        for (int i = 0; i < 3; i++) {
            c[i] = body[i] - f[i] * k[0] * h + up[i] * k[1] * h;
            t[i] = body[i] + f[i] * k[2] * h + up[i] * k[3] * h;
        }
    }
    /* the new camera: looks along -Z, up from the racer's up blended with the game camera's (no roll on bumps) */
    float zc[3] = {c[0] - t[0], c[1] - t[1], c[2] - t[2]};
    rr_norm3(zc);
    float upb[3] = {up[0] * 0.5f, up[1] * 0.5f + 0.5f, up[2] * 0.5f};
    float xc[3], yc[3];
    rr_cross(xc, upb, zc);
    if (rr_len3(xc) < 1e-6f) { publish(I, 0); return; }
    rr_norm3(xc);
    rr_cross(yc, zc, xc);
    /* D = [R^T | -R^T c], R = (xc yc zc) as columns */
    float D[3][4];
    const float* rows[3] = {xc, yc, zc};
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) D[r][k] = rows[r][k];
        D[r][3] = -rr_dot(rows[r], c);
    }
    if (fabsf(g_yaw) >= 1e-3f || fabsf(g_pitch) >= 1e-3f) {  /* look-around: orbit the scene round the pivot first */
        float O[3][4], DO[3][4];
        if (g_preset == CAM_FIRST) orbit(O, c, up, f, 1.0f);  /* turn the head: rotate round the eyes */
        else orbit(O, body, up, f, -1.0f);
        rr_m_mul(DO, (const float(*)[4])D, (const float(*)[4])O);
        publish(DO, 1);
        return;
    }
    publish(D, 1);
}

/* gx_fifo.c (GP thread): an XF load of n words at addr; persp = the projection now is perspective. Rewrites
 * position matrices (0x000-0x077, 12 words) and normal matrices (0x400-0x45F, 9 words) in place (host-endian
 * words, already read from the FIFO). */
void cam_presets_xf(uint32_t addr, uint32_t* w, uint32_t n, int persp) {
    if (!persp) return;
    const CamD* d = &g_d[atomic_load(&g_d_cur)];
    if (!d->on || ld32(0x8021BB64u) - g_d_frame > 8) return;  /* no racer drawn lately: menus, other scenes */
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

