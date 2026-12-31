/* Right-stick look around the game's solo race camera (on by default since v0.13.0; SR_CAMERA=off turns it off).
 *
 * The game builds each viewport's view matrix from its camera block in one place (818B5900: camera
 * 0x81A05D74 + vp * 0x38 -> view 0x81A0583C + vp * 0x30), then derives the culling frustum, the Ninja view
 * and every object's model-view from that matrix. patches.txt calls cam_look_view right after the view is
 * built, so the look-around rotation is part of the game's own camera: stage culling, environment and
 * projected textures, skinned and indexed geometry all agree. (The earlier version rotated position
 * matrices in the GX FIFO; geometry that did not pass through those loads smeared across the screen.)
 * The director still owns the intro and the stage flyby: look is allowed from the countdown on, for every
 * player's viewport (split screen and online). */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "runtime.h"

enum {
    CAM_VIEW = 0x81A0583Cu,        /* view matrices, 0x30 per viewport */
    CAM_STEP = 0x8021BB64u,        /* game step counter */
    RACER_POS = 0x1E4u,            /* racer world position */
};

/* Online every machine computes every racer's view (the state checksum covers all of guest RAM), so the look is
 * part of the simulation: each viewport turns by its own player's right stick as latched for the step (si.c,
 * exchanged online), and the math below is bit-identical on every platform: only + - * / and sqrtf (correctly
 * rounded everywhere), no libm angles, and no fused multiply-add. */
#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

#include "same_math.h"
static int g_env = -1;
enum { LOOK_VIEWS = 4 };
typedef struct { float dx, dy; uint32_t last_step; } Look;  /* (dx, dy): the stick's look direction, up = (0, 1) */
static Look g_look[LOOK_VIEWS] = {{0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}};

int cam_look_enabled(void) {
    if (netplay_in_session()) return 1;  /* the same on every machine (part of the simulation) */
    if (g_env < 0) {
        const char* e = getenv("SR_CAMERA");
        g_env = !(e && !strcmp(e, "off"));
    }
    return g_env;
}

int shoes_countdown_active(void);
int shoes_race_started(void);
void si_camera_pad(int ch, GcPad* p);

static int race_look_allowed(void) {
    return GAME_MODE() == GAME_TOP_MODE_RACE && !ld32(GAME_MENU_FLAG) &&
           (!race_phase_finished() || online_own_still_racing()) &&
           (shoes_countdown_active() || shoes_race_started());
}

/* The right stick picks the side to look from (right = his right side, down = behind); the view turns flat around
 * the racer (no tilt), eased towards it while held and back on release. A turn of more than 90 degrees goes
 * through the side the stick is on, so circling the stick circles the camera. Once per game step. */
static void look_update(Look* L, const GcPad* p, uint32_t step) {
    uint32_t n = step - L->last_step;
    L->last_step = step;
    if (n == 0) return;
    if (n > 4) {
        L->dx = 0; L->dy = 1;
        n = 1;
    }
    float sx = ((int)p->c_x - 128) / 100.0f, sy = ((int)p->c_y - 128) / 100.0f;
    float m2 = sx * sx + sy * sy, tx = 0, ty = 1, rate = 0.22f;
    int held = m2 > 0.0625f;  /* outside a quarter of the stick's travel */
    if (held) {
        float inv = 1.0f / sqrtf(m2);
        tx = sx * inv; ty = sy * inv; rate = 0.18f;
    }
    for (uint32_t i = 0; i < n; i++) {
        float gx = tx, gy = ty;
        if (L->dx * tx + L->dy * ty < 0) {  /* more than 90 degrees away: aim at the side first */
            if (L->dx * ty - L->dy * tx >= 0) { gx = -L->dy; gy = L->dx; }
            else { gx = L->dy; gy = -L->dx; }
        }
        float x = L->dx + (gx - L->dx) * rate, y = L->dy + (gy - L->dy) * rate;
        float len = sqrtf(x * x + y * y);
        if (!(len > 1e-6f)) { x = 0; y = 1; len = 1; }
        L->dx = x / len; L->dy = y / len;
    }
    if (!held && L->dy > 0.99999f) { L->dx = 0; L->dy = 1; }
}

/* the racer driven by controller `port` (its record's first word is its controller struct) */
static uint32_t racer_of_port(int port) {
    uint32_t pad = GAME_PAD_BASE + (uint32_t)port * 0x30u;
    for (int i = 0; i < 8; i++)
        if (ld32(GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE) == pad) return GAME_PLAYERS + (uint32_t)i * GAME_PLAYER_SIZE;
    return 0;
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

/* Blue Sonic with Excalibur in the game's attack scene: the camera stands further back, so the whole swing and the rival are seen
 * (user, 2026-12-27). Offline only, as the ability. */
static void cam_attack_back(uint32_t view) {
    int excalibur_blue(uint32_t racer);
    static struct { float w; uint32_t step; } back[LOOK_VIEWS];
    if (netplay_in_session() || view < CAM_VIEW || (view - CAM_VIEW) % 0x30u) return;
    const uint32_t v = (view - CAM_VIEW) / 0x30u, step = ld32(CAM_STEP);
    if (v >= LOOK_VIEWS || v >= ld32(GAME_HUMAN_COUNT)) return;
    const uint32_t racer = racer_of_port((int)v);
    if (!racer) return;
    const float to = excalibur_blue(racer) && ld8(racer + 0x1034u) == 0x15 ? 1.0f : 0.0f;
    const uint32_t n = step - back[v].step;
    back[v].step = step;
    if (n > 30u) back[v].w = 0.0f;
    else for (uint32_t i = 0; i < n; i++) back[v].w += (to - back[v].w) * 0.12f;
    if (!(back[v].w > 0.002f)) return;
    float away = ldf32(view + 4 * 11);
    for (int k = 0; k < 3; k++) away += ldf32(view + 4 * (8 + k)) * ldf32(racer + RACER_POS + 4 * k);  /* he is at -distance */
    if (isfinite(away) && away < 0.0f && away > -60.0f) stf32(view + 4 * 11, ldf32(view + 4 * 11) + 0.55f * back[v].w * away);
}

/* Chaos Control (chaos_shadow.c): the camera stays where it was for a moment, then flies along the course after him and turns
 * into the game's own view. The game's camera would go straight through the ground. Picture only; offline, as the ability. */
static void cam_eye(const float V[3][4], float e[3]) {
    for (int k = 0; k < 3; k++) e[k] = -(V[0][k] * V[0][3] + V[1][k] * V[1][3] + V[2][k] * V[2][3]);
}
static void cam_chaos(uint32_t view) {
    float chaos_camera(uint32_t racer, float start[3], float now[3], float end[3]);
    static float kept[LOOK_VIEWS][3][4];
    if (netplay_in_session() || view < CAM_VIEW || (view - CAM_VIEW) % 0x30u) return;
    const uint32_t v = (view - CAM_VIEW) / 0x30u;
    if (v >= LOOK_VIEWS || v >= ld32(GAME_HUMAN_COUNT)) return;
    const uint32_t racer = racer_of_port((int)v);
    if (!racer) return;
    float V[3][4], start[3], now[3], end[3];
    for (int j = 0; j < 3; j++) for (int k = 0; k < 4; k++) {
        V[j][k] = ldf32(view + 4 * (4 * j + k));
        if (!isfinite(V[j][k])) return;
    }
    const float t = chaos_camera(racer, start, now, end);  /* 0 still there .. 1 with him, < 0 = no jump */
    if (t < 0.0f) { memcpy(kept[v], V, sizeof V); return; }
    float (*K)[4] = kept[v], from[3], to[3], eye[3], W[3][4];
    cam_eye(K, from);
    cam_eye(V, to);
    for (int k = 0; k < 3; k++) eye[k] = now[k] + (1.0f - t) * (from[k] - start[k]) + t * (to[k] - end[k]);
    /* the turn between the two views: the look direction (row 2) and up (row 1) blended and squared up again */
    for (int j = 1; j < 3; j++) for (int k = 0; k < 3; k++) W[j][k] = K[j][k] + t * (V[j][k] - K[j][k]);
    float l = sqrtf(W[2][0] * W[2][0] + W[2][1] * W[2][1] + W[2][2] * W[2][2]);
    if (!(l > 0.05f)) return;
    for (int k = 0; k < 3; k++) W[2][k] /= l;
    for (int k = 0; k < 3; k++) W[0][k] = W[1][(k + 1) % 3] * W[2][(k + 2) % 3] - W[1][(k + 2) % 3] * W[2][(k + 1) % 3];
    l = sqrtf(W[0][0] * W[0][0] + W[0][1] * W[0][1] + W[0][2] * W[0][2]);
    if (!(l > 0.05f)) return;
    for (int k = 0; k < 3; k++) W[0][k] /= l;
    for (int k = 0; k < 3; k++) W[1][k] = W[2][(k + 1) % 3] * W[0][(k + 2) % 3] - W[2][(k + 2) % 3] * W[0][(k + 1) % 3];
    for (int j = 0; j < 3; j++) {
        W[j][3] = -(W[j][0] * eye[0] + W[j][1] * eye[1] + W[j][2] * eye[2]);
        for (int k = 0; k < 4; k++) stf32(view + 4 * (4 * j + k), W[j][k]);
    }
}

/* patches.txt (818B5A40): the viewport's view matrix at `view` was just built from its camera. */
/* Tails' Cyclone is large: the camera stays farther back (user, 2026-12-30). It goes there while the countdown runs. */
static void cam_machine(uint32_t view) {
    int mech_racer(uint32_t racer);
    static float back[LOOK_VIEWS];
    static uint32_t last[LOOK_VIEWS];
    if (view < CAM_VIEW || (view - CAM_VIEW) % 0x30u) return;
    const uint32_t v = (view - CAM_VIEW) / 0x30u, racer = v < LOOK_VIEWS && v < ld32(GAME_HUMAN_COUNT) ? racer_of_port((int)v) : 0;
    if (!racer) return;
    const uint32_t step = ld32(CAM_STEP), n = step - last[v];
    last[v] = step;
    const float want = race_look_allowed() && mech_racer(racer) ? 1.0f : 0.0f;
    if (n > 60u) back[v] = want; else for (uint32_t i = 0; i < n; i++) back[v] += (want - back[v]) * 0.06f;
    if (back[v] < 0.001f) return;
    stf32(view + 0x1Cu, ldf32(view + 0x1Cu) - 0.12f * back[v]);
    stf32(view + 0x2Cu, ldf32(view + 0x2Cu) - 1.45f * back[v]);
}
/* ... and while it flies (cyclone_fly.c) the view swings in behind it: in a jump the game's camera keeps the old direction */
static void cam_plane(uint32_t view) {
    int cyclone_flying(uint32_t racer, float* pitch, float* bank);
    static struct { float turn; uint32_t last; } o[LOOK_VIEWS];
    if (view < CAM_VIEW || (view - CAM_VIEW) % 0x30u) return;
    const uint32_t v = (view - CAM_VIEW) / 0x30u, racer = v < LOOK_VIEWS && v < ld32(GAME_HUMAN_COUNT) ? racer_of_port((int)v) : 0;
    if (!racer) return;
    const uint32_t step = ld32(CAM_STEP), n = step - o[v].last;
    o[v].last = step;
    const int on = race_look_allowed() && cyclone_flying(racer, NULL, NULL);
    if (n > 60u) o[v].turn = 0;
    if (!on && fabsf(o[v].turn) < 0.002f) return;
    float V[3][4], p[3];
    for (int j = 0; j < 3; j++) for (int k = 0; k < 4; k++) V[j][k] = ldf32(view + 4 * (4 * j + k));
    for (int k = 0; k < 3; k++) p[k] = ldf32(racer + 0x1E4u + 4u * (uint32_t)k);
    const float off = remainderf(ldf32(racer + 0x1F4u) - sm_atan2(-V[2][0], -V[2][2]), 6.2831853f);
    if (!isfinite(off)) { o[v].turn = 0; return; }
    for (uint32_t i = 0; i < n && i < 8u; i++) o[v].turn += remainderf((on ? off : 0.0f) - o[v].turn, 6.2831853f) * (on ? 0.075f : 0.06f);
    o[v].turn = remainderf(o[v].turn, 6.2831853f);
    const float c = sm_cos(-o[v].turn), t = sm_sin(-o[v].turn), q[3] = {p[0] * c + p[2] * t, p[1], -p[0] * t + p[2] * c};   /* the world turned the other way about him */
    for (int j = 0; j < 3; j++) {
        const float x = V[j][0], z = V[j][2];
        stf32(view + 16u * (uint32_t)j, x * c - z * t);
        stf32(view + 16u * (uint32_t)j + 8u, x * t + z * c);
        stf32(view + 16u * (uint32_t)j + 12u, V[j][3] + x * (p[0] - q[0]) + z * (p[2] - q[2]));
    }
}
void cam_look_view(uint32_t view) {
    cam_follow_view(view);
    cam_machine(view);
    cam_plane(view);
    if (view >= CAM_VIEW && (view - CAM_VIEW) % 0x30u == 0 && (view - CAM_VIEW) / 0x30u < ld32(GAME_HUMAN_COUNT) && race_look_allowed()) {
        void gravity_camera(uint32_t view, uint32_t racer, uint32_t seat);       /* gravity_wall.c: walls and ceilings */
        const uint32_t seat = (view - CAM_VIEW) / 0x30u, racer = seat < LOOK_VIEWS ? racer_of_port((int)seat) : 0;
        if (racer) gravity_camera(view, racer, seat);
    }
    cam_attack_back(view);
    cam_chaos(view);
    if (!cam_look_enabled()) return;
    static int trace = -1;
    if (trace < 0) trace = getenv("SR_CAMERA_TRACE") != NULL;
    if (view < CAM_VIEW || (view - CAM_VIEW) % 0x30u) return;
    uint32_t v = (view - CAM_VIEW) / 0x30u;  /* viewport v = player v + 1 (controller port v) */
    if (v >= LOOK_VIEWS || v >= ld32(GAME_HUMAN_COUNT)) return;
    Look* L = &g_look[v];
    if (trace && ld32(CAM_STEP) % 120 == 0)
        rt_log("[camera] view %u allowed %d mode %u menu %u phase %u", v, race_look_allowed(), GAME_MODE(),
               ld32(GAME_MENU_FLAG), ld32(GAME_RACE_PHASE));
    if (!race_look_allowed()) {
        L->dx = 0; L->dy = 1; L->last_step = 0;
        return;
    }
    GcPad p;
    si_camera_pad((int)v, &p);
    look_update(L, &p, ld32(CAM_STEP));
    if (L->dx == 0 && L->dy == 1) return;
    uint32_t racer = racer_of_port((int)v);
    if (!racer) return;

    float V[3][4];
    for (int j = 0; j < 3; j++)
        for (int k = 0; k < 4; k++) V[j][k] = ldf32(view + 4 * (4 * j + k));
    float pw[3] = {ldf32(racer + RACER_POS), ldf32(racer + RACER_POS + 4), ldf32(racer + RACER_POS + 8)};
    if (!isfinite(pw[0]) || !isfinite(pw[1]) || !isfinite(pw[2])) return;
    float pv[3], u[3];
    for (int j = 0; j < 3; j++) {
        pv[j] = V[j][0] * pw[0] + V[j][1] * pw[1] + V[j][2] * pw[2] + V[j][3];
        u[j] = V[j][1];  /* world up in view space */
    }
    float ul = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (!(ul > 1e-6f)) return;
    for (int j = 0; j < 3; j++) u[j] /= ul;
    /* rotation about u by the look angle: cos = dy, sin = dx (Rodrigues), around the racer (pv) */
    float c = L->dy, s = L->dx, t = 1.0f - c;
    float R[3][3] = {
        {c + t * u[0] * u[0], t * u[0] * u[1] - s * u[2], t * u[0] * u[2] + s * u[1]},
        {t * u[1] * u[0] + s * u[2], c + t * u[1] * u[1], t * u[1] * u[2] - s * u[0]},
        {t * u[2] * u[0] - s * u[1], t * u[2] * u[1] + s * u[0], c + t * u[2] * u[2]},
    };
    float O[3][4], W[3][4];
    for (int j = 0; j < 3; j++) {
        for (int k = 0; k < 3; k++) O[j][k] = R[j][k];
        O[j][3] = pv[j] - (R[j][0] * pv[0] + R[j][1] * pv[1] + R[j][2] * pv[2]);
    }
    for (int j = 0; j < 3; j++)
        for (int k = 0; k < 4; k++)
            W[j][k] = O[j][0] * V[0][k] + O[j][1] * V[1][k] + O[j][2] * V[2][k] + (k == 3 ? O[j][3] : 0.0f);
    for (int j = 0; j < 3; j++)
        for (int k = 0; k < 4; k++) stf32(view + 4 * (4 * j + k), W[j][k]);
    if (trace)
        rt_log("[camera] view %u right stick at step %u, dir %.3f %.3f", v, ld32(CAM_STEP), L->dx, L->dy);
}
