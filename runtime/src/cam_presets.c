/* Right-stick look around the game's solo race camera (on by default since v0.13.0; SR_CAMERA=off turns it off).
 *
 * The game builds each viewport's view matrix from its camera block in one place (818B5900: camera
 * 0x81A05D74 + vp * 0x38 -> view 0x81A0583C + vp * 0x30), then derives the culling frustum, the Ninja view
 * and every object's model-view from that matrix. patches.txt calls cam_look_view right after the view is
 * built, so the look-around rotation is part of the game's own camera: stage culling, environment and
 * projected textures, skinned and indexed geometry all agree. (The earlier version rotated position
 * matrices in the GX FIFO; geometry that did not pass through those loads smeared across the screen.)
 * The director still owns the intro and the stage flyby: look is allowed from the countdown on. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "runtime.h"
#include "rr_math.h"

enum {
    CAM_VIEW = 0x81A0583Cu,        /* view matrices, 0x30 per viewport */
    CAM_STEP = 0x8021BB64u,        /* game step counter */
    RACER_POS = 0x1E4u,            /* racer world position */
};

static int g_env = -1;
static float g_yaw, g_pitch;
static uint32_t g_last_step;

int cam_look_enabled(void) {
    if (g_env < 0) {
        const char* e = getenv("SR_CAMERA");
        g_env = !(e && !strcmp(e, "off"));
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

/* the right stick (C stick) -> look-around angles: the stick's direction picks where to look from (right = his
 * right side, down = behind, up = a little higher); eased towards it while held, back to 0 on release.
 * Advanced once per game step, so faster frame-rate modes ease at the same speed. */
static void look_update(const GcPad* p, uint32_t step) {
    uint32_t n = step - g_last_step;
    g_last_step = step;
    if (n == 0) return;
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

/* O: a rotation in view space about pv (yaw about up, pitch about side). */
static void orbit(float O[3][4], const float pv[3], const float up[3], const float side_in[3]) {
    float side[3] = {side_in[0], side_in[1], side_in[2]}, qy[4], qp[4], q[4];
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

/* patches.txt (818B5A40): the viewport's view matrix at `view` was just built from its camera. */
/* SR_CAMFOLLOW=<racer 1-8>[,<from step>] (testing only: eight-players E3, docs/notes/eight-players.md): from that
 * game step on, viewport 0's view is moved so it is centred on that racer instead of racer 1 (same orientation,
 * world shifted by racer 1's position minus the racer's). The game then culls, picks detail levels and draws from
 * there, so two runs of the same script show whether the camera's place changes the race. Never set in play. */
uint32_t ppc_detclock_steps(void);
static void cam_follow_view(uint32_t view) {
    static int racer = -1;
    static uint32_t from;
    if (racer < 0) {
        const char* e = getenv("SR_CAMFOLLOW");
        racer = e ? atoi(e) - 1 : 0;
        if (racer < 0 || racer > 7) racer = 0;
        const char* c = e ? strchr(e, ',') : NULL;
        from = c ? (uint32_t)atoi(c + 1) : 0;
        if (racer) rt_log("[camfollow] viewport 0 follows racer %d from step %u", racer + 1, from);
    }
    /* the runtime's step count (CAM_STEP is the scene's own counter and restarts with each scene) */
    if (!racer || view != CAM_VIEW || GAME_MODE() != GAME_TOP_MODE_RACE || ppc_detclock_steps() < from) return;
    uint32_t r0 = GAME_PLAYERS, rn = GAME_PLAYERS + (uint32_t)racer * GAME_PLAYER_SIZE;
    float d[3];
    for (int k = 0; k < 3; k++) {
        d[k] = ldf32(r0 + RACER_POS + 4 * k) - ldf32(rn + RACER_POS + 4 * k);
        if (!isfinite(d[k])) return;
    }
    for (int j = 0; j < 3; j++) {
        float t = ldf32(view + 4 * (4 * j + 3));
        for (int k = 0; k < 3; k++) t += ldf32(view + 4 * (4 * j + k)) * d[k];
        stf32(view + 4 * (4 * j + 3), t);
    }
}

void cam_look_view(uint32_t view) {
    cam_follow_view(view);
    if (!cam_look_enabled()) return;
    static int trace = -1;
    if (trace < 0) trace = getenv("SR_CAMERA_TRACE") != NULL;
    if (trace && ld32(CAM_STEP) % 120 == 0)
        rt_log("[camera] view %08X allowed %d mode %u menu %u phase %u", view, race_look_allowed(), GAME_MODE(),
               ld32(GAME_MENU_FLAG), ld32(GAME_RACE_PHASE));
    if (view != CAM_VIEW) return;  /* viewport 0 (player 1) only */
    if (!race_look_allowed()) {
        g_yaw = g_pitch = 0.0f;
        g_last_step = 0;
        return;
    }
    GcPad p;
    input_get_pad(0, &p);
    look_update(&p, ld32(CAM_STEP));
    if (fabsf(g_yaw) < 1e-3f && fabsf(g_pitch) < 1e-3f) return;

    float V[3][4];
    for (int j = 0; j < 3; j++)
        for (int k = 0; k < 4; k++) V[j][k] = ldf32(view + 4 * (4 * j + k));
    uint32_t racer = GAME_PLAYERS;
    float pw[3] = {ldf32(racer + RACER_POS), ldf32(racer + RACER_POS + 4), ldf32(racer + RACER_POS + 8)};
    if (!isfinite(pw[0]) || !isfinite(pw[1]) || !isfinite(pw[2])) return;
    float pv[3], up[3];
    for (int j = 0; j < 3; j++) {
        pv[j] = V[j][0] * pw[0] + V[j][1] * pw[1] + V[j][2] * pw[2] + V[j][3];
        up[j] = V[j][1];  /* world up in view space */
    }
    float sv[3] = {1, 0, 0};  /* the camera's own horizontal axis */
    rr_norm3(up);
    float O[3][4], R[3][4];
    orbit(O, pv, up, sv);
    rr_m_mul(R, (const float(*)[4])O, (const float(*)[4])V);
    for (int j = 0; j < 3; j++)
        for (int k = 0; k < 4; k++) stf32(view + 4 * (4 * j + k), R[j][k]);
    if (trace)
        rt_log("[camera] right stick at step %u, yaw %.3f pitch %.3f", ld32(CAM_STEP), g_yaw, g_pitch);
}
