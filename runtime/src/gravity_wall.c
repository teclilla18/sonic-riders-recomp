/* Zero Gravity's turned gravity on the stages converted from it (extra_stages.c): walls, ceilings and tubes to drive on.
 *
 * Riders keeps for each racer which way is up (a quaternion, racer +0x1B4, from the normal +0x34C of what he stands on) and
 * looks for the road along it, as Zero Gravity does: whoever stands on a wall steers, boosts and jumps there by the game's own
 * rules, and falls the world's way when he leaves it [confirmed 2026-12-27]. What Riders has not is a way onto a wall that begins
 * above the road, and off its end. There, and only there, a player is carried: by a stretch of the stage's rides (extra_stages.c)
 * from where the surface ends to where the next one begins. The converter wrote for each point of a ride whether there is
 * something to drive on (tail +0x2C, a byte a point). The computer racers keep the whole rides: they cannot steer on walls.
 *
 * In the air above a wall or a ceiling he falls back to it, not to the ground (gravity_moved): there a racer's gravity comes from
 * the world, or from the wall's path [read from its program]; ours lasts as long as the surface is under him.
 *
 * The camera turns with him, as Zero Gravity's does (it hands the racer's own up to its camera): gravity_camera, from
 * cam_presets.c. Tests: SR_STAND, SR_WALLLOG=1. SR_TURNGRAV=0: the rides as they were. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "runtime.h"

enum { UP_Q = 0x1B4, UP_SEEN = 0x440, UP_WAS = 0x2C4, UP_NOW = 0x500, UP_LAST = 0x520, YAW_Q = 0x540, YAW_Q2 = 0x560, SEEN_YAW = 0x480, SEEN_YAW2 = 0x490,
       SEEN_YAW3 = 0x4A0, NORMAL = 0x34C, NORMAL_WAS = 0x2E0, WAY = 0x358 };
void f_818D1AAC(Cpu* c);                 /* a racer's state: r3 racer, r4 state */
static float rf(uint32_t a) { return u32_as_f32(ld32(a)); }
static void wf(uint32_t a, float v) { uint32_t w; memcpy(&w, &v, 4); st32(a, w); }
static void put4(uint32_t at, const float q[4]) { for (uint32_t k = 0; k < 4; k++) wf(at + 4u * k, q[k]); }
static void put3(uint32_t at, const float p[3]) { for (uint32_t k = 0; k < 3; k++) wf(at + 4u * k, p[k]); }

/* v turned back by the turn q */
static void unturn(const float q[4], const float v[3], float out[3]) {
    const float x = -q[0], y = -q[1], z = -q[2], w = q[3];
    const float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    out[0] = v[0] + w * tx + y * tz - z * ty;
    out[1] = v[1] + w * ty + z * tx - x * tz;
    out[2] = v[2] + w * tz + x * ty - y * tx;
}

/* He stands at p on a surface that looks along n and drives along go. */
void gravity_stand(Cpu* c, uint32_t racer, const float p[3], const float n[3], const float go[3]) {
    static const uint16_t places[] = {0x1E4, 0x2D4, 0x310, 0x31C, 0x6AC, 0x6D8, 0x704, 0x730};
    float q[4] = {n[2], 0, -n[0], 1.0f + n[1]};                  /* the shortest turn from the world's up to n */
    float len = sqrtf(q[0] * q[0] + q[2] * q[2] + q[3] * q[3]);
    if (len < 0.001f) { q[0] = 1; q[2] = q[3] = 0; len = 1; }    /* straight down */
    for (int k = 0; k < 4; k++) q[k] /= len;
    float at[3];
    unturn(q, go, at);
    const float yaw = atan2f(at[0], at[2]), y[4] = {0, sinf(0.5f * yaw), 0, cosf(0.5f * yaw)};
    for (int k = 0; k < 8; k++) put3(racer + places[k], p);
    put4(racer + UP_Q, q); put4(racer + UP_SEEN, q); put4(racer + UP_WAS, q); put4(racer + UP_NOW, q); put4(racer + UP_LAST, q);
    put4(racer + YAW_Q, y); put4(racer + YAW_Q2, y); put4(racer + SEEN_YAW, y); put4(racer + SEEN_YAW2, y); put4(racer + SEEN_YAW3, y);
    wf(racer + 0x1F4u, yaw); wf(racer + 0x1FCu, yaw); wf(racer + 0x434u, yaw); wf(racer + 0x4F4u, yaw);
    put3(racer + NORMAL, n); put3(racer + NORMAL_WAS, n); put3(racer + WAY, go);
    st32(racer + 0xBA8u, (ld32(racer + 0xBA8u) & ~0x830u) | 5u);
    st8(racer + 0x102Fu, 0);
    st32(racer + 0xBE8u, 0);
    Cpu t = *c;
    t.r[1] -= 0x200u;
    t.r[3] = racer; t.r[4] = 5;
    f_818D1AAC(&t);
}


int extra_stages_converted(void);
int gravity_holds_wall(uint32_t racer);  /* gravity.c: X, or a computer racer */
int netplay_in_session(void);
uint32_t stage_ride_from(Cpu* c, uint32_t racer, uint32_t number, uint32_t from, float kmh);     /* extra_stages.c */
void stage_fly_end(uint32_t racer);

enum { PATHS = 0x81A17084, MESH = 0x81A16FE4, STEP = 0x8021BB64, RIDE = 0x5EC, MARK = 0x52494445 };
#define RACER_SIZE 0x1080u
typedef struct {
    uint32_t last_path, path, on, count;           /* the ride he is on (0 = none), its byte a point */
    uint32_t begun, lost;                /* steps: when it began, when he was let go (0 = not waiting to stand) */
    uint32_t last, when, stand;          /* the gap he went over last (ride << 16 | point + 1) and when; where he is to stand */
    int gap, kerb;                       /* he has come over the gap; it began at a kerb: up on the wall counts as over */
    float off[3], kmh, up[3], speed;     /* speed: a step ago */
    float wall[4], at[3], rise, flies;          /* the turn of the surface he drove on last; in the air above it: where, how fast off it */
    uint32_t hole, ramp, least;                /* he has just left a wall's jump ramp; a ride has him at least so many steps */
    uint32_t drove, air;                 /* steps: when he drove there, when he left it (0 = not in its air) */
} Walk;
static Walk g_walk[8];

static int turned_on(void) {
    static int v = -1;
    if (v < 0) { const char* e = getenv("SR_TURNGRAV"); v = !e || atoi(e) != 0; }
    return v && extra_stages_converted() && !netplay_in_session();
}
static int guest(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u; }
/* the racer drives by himself: a player on a converted stage */
int gravity_walks(uint32_t racer) {
    static int all = -1;                 /* SR_WALKAI=1 (tests): also while the game drives player 1 */
    if (all < 0) all = getenv("SR_WALKAI") != NULL;
    return turned_on() && (racer - GAME_PLAYERS) / RACER_SIZE < 8u && (!ld8(racer + 0xBCu) || (all && racer == GAME_PLAYERS));
}

static float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void cross3(const float a[3], const float b[3], float o[3]) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
static float unit3(float v[3]) {
    const float l = sqrtf(dot3(v, v));
    if (l > 1e-6f) for (int k = 0; k < 3; k++) v[k] /= l;
    return l;
}
static void get3(uint32_t at, float o[3]) { for (uint32_t k = 0; k < 3; k++) o[k] = rf(at + 4u * k); }
/* v turned by q */
static void turned(const float q[4], const float v[3], float out[3]) { const float r[4] = {-q[0], -q[1], -q[2], q[3]}; unturn(r, v, out); }

/* What is under p for someone whose up is u, on the stage's collision (zg_build_track.py write_collision): the place, its normal. */
static int under(const float p[3], const float u[3], float above, float below, float hit[3], float normal[3]) {
    const uint32_t m = ld32(MESH);
    if (!guest(m) || ld16(m) != 0x0101u) return 0;
    const uint32_t n = ld16(m + 4);
    float best = 1e9f;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t e = m + 8 + 0x30u * i, type = ld32(e + 0x14) >> 16;
        if (type == 1u || type == 2u || (type == 8u && u[1] < 0.6f)) continue;   /* walls that only stop, where one falls, a half-pipe's edge */
        const float c[3] = {rf(e) - p[0], rf(e + 4) - p[1], rf(e + 8) - p[2]}, far = above + below;
        const float r2 = rf(e + 12);
        if (dot3(c, c) > r2 + 2.0f * far * sqrtf(r2) + far * far) continue;
        uint32_t lists = ld32(e + 0x10), v = ld32(e + 0x1C), at = ld32(e + 0x20), tris = 0;
        if (!guest(lists)) { lists += m; v += m; at += m; }
        if (!guest(lists) || !guest(v) || !guest(at)) continue;
        for (uint32_t k = 0; k < ld8(e + 0x24); k++) tris += ld16(lists + 4 * k + 2);
        for (uint32_t t = 0; t < tris && t < 400u; t++) {
            float a[3][3], nn[3];
            get3(at + 12 * t, nn);
            const float d = dot3(nn, u);
            if (d < 0.5f) continue;
            for (uint32_t k = 0; k < 3; k++) get3(v + 36 * t + 12 * k, a[k]);
            const float w[3] = {p[0] - a[0][0], p[1] - a[0][1], p[2] - a[0][2]}, s = dot3(nn, w) / d;
            if (s < -above || s > below || fabsf(s) >= fabsf(best)) continue;
            const float q[3] = {p[0] - s * u[0], p[1] - s * u[1], p[2] - s * u[2]};
            int in = 1;
            for (int k = 0; k < 3 && in; k++) {
                const float *b = a[k], *g = a[(k + 1) % 3], f[3] = {g[0] - b[0], g[1] - b[1], g[2] - b[2]}, h[3] = {q[0] - b[0], q[1] - b[1], q[2] - b[2]};
                float x[3];
                cross3(f, h, x);
                in = dot3(x, nn) > -0.05f * sqrtf(dot3(f, f));
            }
            if (!in) continue;
            best = s;
            for (int k = 0; k < 3; k++) { hit[k] = q[k]; normal[k] = nn[k]; }
        }
    }
    return best < 1e8f;
}

static uint32_t ride_path(uint32_t number, uint32_t* paths) {
    *paths = ld32(PATHS);
    if (!guest(*paths) || ld32(*paths) != 0x01024743u || number >= ld32(*paths + 8)) return 0;
    const uint32_t p = ld32(*paths + 12 + 4 * number);
    return guest(p) && ld32(p + 0x20) == MARK ? p : 0;
}
static uint32_t on_bytes(uint32_t paths, uint32_t p) { const uint32_t o = ld32(p + 0x2C); return o ? paths + o : 0; }

/* Is this ride only a stretch of road to a player (extra_stages.c asks at its beginning)? A gap within its first steps: he is
 * carried over that one. */
int gravity_ride_begins(uint32_t racer, uint32_t number) {
    uint32_t paths;
    const uint32_t p = ride_path(number, &paths), on = p ? on_bytes(paths, p) : 0;
    if (!on || !gravity_walks(racer)) return 1;
    const Walk* w = &g_walk[(racer - GAME_PLAYERS) / RACER_SIZE];
    if (w->last == number << 16 && ld32(STEP) - w->when < 200u) return 0;        /* it has just had him */
    if (ld32(p + 0x24) & 0x10000u) return 1;                     /* a kerb up to a wall */
    const uint32_t n = ld16(p + 0x1C);
    for (uint32_t k = 0; k < 3u && k < n; k++) if (!ld8(on + k)) return 1;
    float q[4], up[3], u[3];                                     /* it begins on a wall and he stands on the floor before it: he is taken over */
    const float y[3] = {0, 1, 0};
    for (uint32_t k = 0; k < 4; k++) q[k] = rf(racer + UP_Q + 4u * k);
    turned(q, y, up);
    get3(ld32(p + 8) + 12, u);
    return up[1] > 0.6f && dot3(up, u) < 0.5f;
}
/* How near a player must come to a ride without a kerb: further when it begins on a wall and he drives at that wall. */
float gravity_ride_reach(uint32_t racer, uint32_t number) {
    uint32_t paths;
    const uint32_t p = ride_path(number, &paths);
    if (!p || !on_bytes(paths, p) || !gravity_walks(racer)) return 26.0f;
    float q[4], up[3], go[3], u[3];
    const float yaw = rf(racer + 0x1F4u), y[3] = {0, 1, 0}, flat[3] = {sinf(yaw), 0, cosf(yaw)};
    for (uint32_t k = 0; k < 4; k++) q[k] = rf(racer + UP_Q + 4u * k);
    turned(q, y, up);
    turned(q, flat, go);
    get3(ld32(p + 8) + 12, u);
    return up[1] > 0.6f && dot3(up, u) < 0.5f && dot3(go, u) < -0.25f ? 42.0f : 26.0f;
}
/* A ride took him (its number, from which point): he goes with it from where he is, and only over the gap. */
void gravity_ride_begun(uint32_t racer, uint32_t number, uint32_t from, int over) {
    uint32_t paths;
    const uint32_t p = ride_path(number, &paths), i = (racer - GAME_PLAYERS) / RACER_SIZE;
    if (i > 7) return;
    Walk* w = &g_walk[i];
    w->path = 0;
    if (!p || !on_bytes(paths, p) || !gravity_walks(racer)) return;
    float at[3], me[3];
    get3(ld32(p + 4) + 12 * from, at);
    get3(racer + 0x1E4u, me);
    w->path = p; w->on = on_bytes(paths, p); w->count = ld16(p + 0x1C);
    w->least = 4;
    w->gap = over; w->kerb = from == 0; w->begun = ld32(STEP); w->lost = 0;
    if (!from) { w->last = number << 16; w->when = w->begun; }
    w->kmh = fmaxf(rf(racer + 0xAACu) * 216.0f, 120.0f);
    for (int k = 0; k < 3; k++) w->off[k] = me[k] - at[k];
    if (dot3(w->off, w->off) > 70.0f * 70.0f) w->off[0] = w->off[1] = w->off[2] = 0;
}
/* where the ride has him: beside its way by what he was beside it (extra_stages.c, gravity.c gravity_ride_place) */
void gravity_walk_place(uint32_t racer) {
    const uint32_t i = (racer - GAME_PLAYERS) / RACER_SIZE;
    if (i > 7 || !g_walk[i].path || ld8(racer + 0x1032u) != 2) return;
    for (uint32_t k = 0; k < 3; k++) wf(racer + 0x1E4u + 4u * k, rf(racer + RIDE + 0x24u + 4u * k) + g_walk[i].off[k]);
}

/* The way of the stage nearest to a place, of those whose up is not far from `like`: its point two further on, its up there. */
static int nearest_way(const float me[3], const float like[3], float reach, float ahead[3], float way_up[3], uint32_t* number, uint32_t* point) {
    uint32_t paths = ld32(PATHS);
    float near = reach * reach;
    int found = 0;
    for (uint32_t i = 0, n = guest(paths) && ld32(paths) == 0x01024743u ? ld32(paths + 8) : 0; i < n && i < 64u; i++) {
        const uint32_t p = ride_path(i, &paths);
        if (!p || !on_bytes(paths, p)) continue;
        const uint32_t pts = ld32(p + 4), ups = ld32(p + 8), count = ld16(p + 0x1C);
        for (uint32_t k = 0; k + 2 < count; k++) {
            float a[3], u[3];
            get3(pts + 12 * k, a);
            for (int j = 0; j < 3; j++) a[j] -= me[j];
            const float far = dot3(a, a);
            if (far >= near) continue;
            get3(ups + 12 * k, u);
            if (dot3(u, like) < 0.3f) continue;
            near = far;
            found = 1;
            get3(pts + 12 * k + 24, ahead);
            memcpy(way_up, u, sizeof u);
            if (number) { *number = i; *point = k; }
        }
    }
    return found;
}

static int talks(void);
/* gravity.c: falling back to a wall (then no gravity turn); and how much room there is above him, at most reach */
int gravity_on_wall_air(uint32_t racer) {
    const uint32_t i = (racer - GAME_PLAYERS) / RACER_SIZE;
    return i < 8u && g_walk[i].air != 0;
}
float gravity_room(uint32_t racer, float reach) {
    float me[3], hit[3], n[3];
    const float down[3] = {0, -1, 0};
    get3(racer + 0x1E4u, me);
    return under(me, down, 0, reach, hit, n) ? hit[1] - me[1] : reach;
}
/* may a diver go on so far to his right (or left)? Not through a wall, and only where something is below him */
int gravity_open(uint32_t racer, float to_right) {
    float me[3], hit[3], n[3];
    get3(racer + 0x1E4u, me);
    const float yaw = rf(racer + 0x1F4u), s = to_right < 0 ? -1.0f : 1.0f, side[3] = {-cosf(yaw) * s, 0, sinf(yaw) * s}, in[3] = {-side[0], 0, -side[2]}, up[3] = {0, 1, 0};
    me[1] += 1.0f;
    if (under(me, in, 0.5f, fabsf(to_right) + 2.5f, hit, n)) return 0;
    for (int k = 0; k < 3; k++) me[k] += side[k] * (fabsf(to_right) + 2.5f);
    return under(me, up, 1.0f, 70.0f, hit, n);
}
/* the road under him, or far below; and does he stand upright, not on a wall? */
float gravity_floor(uint32_t racer, float reach) {
    float me[3], hit[3], n[3];
    const float up[3] = {0, 1, 0};
    get3(racer + 0x1E4u, me);
    return under(me, up, 3.0f, reach, hit, n) ? hit[1] : -1e9f;
}
int gravity_upright(uint32_t racer) {
    float q[4], up[3];
    const float y[3] = {0, 1, 0};
    for (uint32_t k = 0; k < 4; k++) q[k] = rf(racer + UP_Q + 4u * k);
    turned(q, y, up);
    return up[1] > 0.85f;
}
void gravity_turned(uint32_t racer);     /* gravity.c */
/* Zero Gravity still sets a racer down on an edge he comes to a little too low (its jumps are made to land right on them, as the
 * third ramp of Megalo Station does on the high road). Riders lets him fall past: he is lifted onto it. */
static void edge_help(uint32_t racer, uint32_t i) {
    static struct { float at[3]; uint32_t step; } was[8];
    const float reach = 5.0f, up[3] = {0, 1, 0};
    float me[3], hit[3], n[3];
    get3(racer + 0x1E4u, me);
    const uint32_t now = ld32(STEP), state = ld8(racer + 0x1034u);
    if (state == 8u && now - was[i].step == 1u && me[1] < was[i].at[1] - 0.2f && under(me, up, reach, 0, hit, n) && n[1] > 0.7f &&
        hit[1] - me[1] > 0.8f && !under(was[i].at, up, reach + was[i].at[1] - me[1], 0, hit, n)) {
        under(me, up, reach, 0, hit, n);
        rt_log("[jump] step %u: racer %u comes to an edge %.1f too low at %.0f %.0f %.0f", now, i + 1, hit[1] - me[1], me[0], me[1], me[2]);
        static const uint16_t places[] = {0x1E8, 0x314, 0x320};
        for (int k = 0; k < 3; k++) wf(racer + places[k], hit[1] + 0.3f);
        me[1] = hit[1] + 0.3f;
    }
    memcpy(was[i].at, me, sizeof me);
    was[i].step = now;
}
/* after the game has moved a racer (patches.txt 81812CE8) */
void gravity_moved(Cpu* c, uint32_t racer) {
    const uint32_t i = (racer - GAME_PLAYERS) / RACER_SIZE, now = ld32(STEP);
    if (i < 8u && extra_stages_converted()) edge_help(racer, i);
    gravity_turned(racer);
    if (i > 7u || !gravity_walks(racer)) return;
    Walk* w = &g_walk[i];
    const uint32_t state = ld8(racer + 0x1034u), ground = ld32(racer + 0xBA8u) & 1u;
    if (ld8(racer + 0x1032u) || w->path || state < 5u || state > 13u) { w->air = w->drove = 0; return; }
    const float yaw = rf(racer + 0x1F4u), flat[3] = {sinf(yaw), 0, cosf(yaw)}, y[3] = {0, 1, 0};
    if (ground) {
        float q[4], up[3];
        for (uint32_t k = 0; k < 4; k++) q[k] = rf(racer + UP_Q + 4u * k);
        turned(q, y, up);
        if (w->air && talks()) rt_log("[wall] step %u: player %u is on the ground again", now, i + 1);
        w->air = 0;
        w->drove = up[1] < 0.6f ? now : 0;
        memcpy(w->wall, q, sizeof q);
        w->flies = rf(racer + 0xAACu);
        get3(racer + 0x1E4u, w->at);
        return;
    }
    if (!w->air && (!w->drove || now - w->drove > 2u)) return;
    float up[3], go[3], hit[3], n[3], me[3];
    turned(w->wall, y, up);
    turned(w->wall, flat, go);
    const float v = w->flies;                                    /* the game's own grows as he falls by the world */
    if (!w->air) {                                               /* he has just left it: by a jump, or over its edge */
        get3(racer + 0x1E4u, me);
        float d[3];
        for (int k = 0; k < 3; k++) d[k] = me[k] - w->at[k] - go[k] * v;
        w->drove = 0;
        if (state == 8u) { w->ramp = now ? now : 1; return; }    /* off a jump ramp: gravity_wall_step */
        w->rise = fmaxf(state == 6u ? 0.6f : 0, fminf(1.1f, sqrtf(dot3(d, d))));
        if (state != 6u) {                                       /* no jump: the surface bends away from him. It holds him */
            float ahead[3], way[3];
            const int on_way = nearest_way(me, up, 40.0f, ahead, way, NULL, NULL);
            int is = under(me, up, 5.0f, 12.0f, hit, n);
            if (!is && on_way) is = under(me, way, 5.0f, 14.0f, hit, n);
            if (is) {
                const float a = dot3(go, n);
                for (int k = 0; k < 3; k++) go[k] -= a * n[k];
                if (unit3(go) > 0.1f) {
                    gravity_stand(c, racer, hit, n, go);
                    wf(racer + 0xAACu, v);
                    w->drove = now;
                    memcpy(w->at, hit, sizeof hit);
                    for (uint32_t k = 0; k < 4; k++) w->wall[k] = rf(racer + UP_Q + 4u * k);
                    if (talks()) rt_log("[wall] step %u: player %u is held at %.0f %.0f %.0f", now, i + 1, hit[0], hit[1], hit[2]);
                    return;
                }
            }
            float to[3] = {ahead[0] - me[0], ahead[1] - me[1], ahead[2] - me[2]};
            if (on_way && dot3(to, to) < 45.0f * 45.0f && unit3(to) > 0.1f && dot3(to, go) > 0.45f) w->hole = w->ramp = now ? now : 1;
            return;                                              /* a hole or its rim, on his way along it: gravity_wall_step; else he falls */
        }
        w->air = now ? now : 1;
        if (talks()) rt_log("[wall] step %u: player %u in the air of a wall at %.0f %.0f %.0f, off it by %.2f", now, i + 1, me[0], me[1], me[2], w->rise);
    }
    float ahead[3], way[3];
    const int near = nearest_way(w->at, up, 70.0f, ahead, way, NULL, NULL);
    if (near) {                                                  /* down is where the way of the wall says: turned a little a step */
        for (int k = 0; k < 3; k++) way[k] = up[k] + (way[k] - up[k]) * 0.07f;
        unit3(way);
        float x[3];
        cross3(up, way, x);
        float q[4] = {x[0], x[1], x[2], 1.0f + dot3(up, way)}, o[4];
        const float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]), *b = w->wall;
        for (int k = 0; k < 4; k++) q[k] /= l;
        o[0] = q[3] * b[0] + q[0] * b[3] + q[1] * b[2] - q[2] * b[1];
        o[1] = q[3] * b[1] - q[0] * b[2] + q[1] * b[3] + q[2] * b[0];
        o[2] = q[3] * b[2] + q[0] * b[1] - q[1] * b[0] + q[2] * b[3];
        o[3] = q[3] * b[3] - q[0] * b[0] - q[1] * b[1] - q[2] * b[2];
        memcpy(w->wall, o, sizeof o);
        turned(w->wall, y, up);
        float to[3] = {ahead[0] - w->at[0], ahead[1] - w->at[1], ahead[2] - w->at[2]}, in[3];
        unturn(w->wall, to, in);                                 /* a jump there follows the stage's way: he is turned with it */
        float turn = atan2f(in[0], in[2]) - yaw;
        while (turn > 3.14159f) turn -= 6.28318f;
        while (turn < -3.14159f) turn += 6.28318f;
        if (fabsf(turn) < 1.5f) {
            const float to_yaw = yaw + fmaxf(-0.025f, fminf(0.025f, turn)), f2[3] = {sinf(to_yaw), 0, cosf(to_yaw)};
            wf(racer + 0x1F4u, to_yaw);
            wf(racer + 0x1FCu, to_yaw);
            turned(w->wall, f2, go);
        } else turned(w->wall, flat, go);
    }
    for (int k = 0; k < 3; k++) w->at[k] += go[k] * v + up[k] * w->rise;
    w->rise -= 0.045f;
    const int below = under(w->at, up, 3.0f, 45.0f, hit, n);
    if ((!below && !near) || now - w->air > 200u) {              /* nothing of it about him any more: the world has him again */
        if (talks()) rt_log("[wall] step %u: player %u leaves the wall's air at %.0f %.0f %.0f", now, i + 1, w->at[0], w->at[1], w->at[2]);
        w->air = 0;
        return;
    }
    static const uint16_t places[] = {0x1E4, 0x310, 0x31C};
    for (int k = 0; k < 3; k++) put3(racer + places[k], w->at);
    put4(racer + UP_Q, w->wall); put4(racer + UP_SEEN, w->wall); put4(racer + UP_NOW, w->wall);
    const float high = !below ? 1e9f : (w->at[0] - hit[0]) * up[0] + (w->at[1] - hit[1]) * up[1] + (w->at[2] - hit[2]) * up[2];
    if (below && w->rise < 0 && high < 0.6f) {
        const float a = dot3(go, n);
        for (int k = 0; k < 3; k++) go[k] -= a * n[k];
        if (unit3(go) < 0.1f) { w->air = 0; return; }
        gravity_stand(c, racer, hit, n, go);
        wf(racer + 0xAACu, v);
        if (talks()) rt_log("[wall] step %u: player %u is back on it at %.0f %.0f %.0f", now, i + 1, hit[0], hit[1], hit[2]);
        w->air = 0;
    }
}

static int talks(void) { static int v = -1; if (v < 0) v = getenv("SR_WALLLOG") != NULL; return v; }

/* Tests (SR_WALKAI): the game's driver knows flat directions only and turns round on a wall. There he steers as a player would:
 * along the nearest way of the stage, a few degrees a step. */
static void test_driver(uint32_t racer, const float me[3], const float up[3], const float q[4]) {
    float to[3], u[3], at[3];
    if (!nearest_way(me, up, 45.0f, to, u, NULL, NULL)) return;
    for (int j = 0; j < 3; j++) to[j] -= me[j];
    if (unit3(to) < 0.1f) return;
    unturn(q, to, at);
    const float yaw = rf(racer + 0x1F4u);
    float turn = atan2f(at[0], at[2]) - yaw;
    while (turn > 3.14159f) turn -= 6.28318f;
    while (turn < -3.14159f) turn += 6.28318f;
    turn = fmaxf(-0.035f, fminf(0.035f, turn));
    wf(racer + 0x1F4u, yaw + turn);
    wf(racer + 0x1FCu, yaw + turn);
}

/* once a step for each racer (extra_stages.c extra_stages_ride), before the rides look whom to take */
void gravity_wall_step(Cpu* c, uint32_t racer) {
    static float v[10];
    static int step = -2;
    const uint32_t now = ld32(STEP), who = (racer - GAME_PLAYERS) / RACER_SIZE;
    if (step == -2) {                    /* SR_STAND=<race step>,<x>,<y>,<z>,<normal x y z>,<way x y z>[,<km/h>] (tests): player 1 stands there */
        const char* e = getenv("SR_STAND");
        v[9] = 180;
        if (!e || sscanf(e, "%d,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &step, v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8, v + 9) < 10) step = -1;
    }
    if (racer == GAME_PLAYERS && step >= 0 && now == (uint32_t)step) {
        gravity_stand(c, racer, v, v + 3, v + 6);
        wf(racer + 0xAACu, v[9] / 216.0f);
        rt_log("[wall] step %d: stands at %.0f %.0f %.0f", step, v[0], v[1], v[2]);
        return;
    }
    if (who > 7) return;
    Walk* w = &g_walk[who];
    if (!gravity_walks(racer)) { w->path = 0; w->lost = 0; return; }
    const uint32_t riding = ld8(racer + 0x1032u);
    if (w->lost) {                       /* the ride has let him go: he stands on what is under him, or he falls */
        const uint32_t since = now - w->lost;
        if (riding && since < 6u) return;
        w->lost = 0;
        w->path = 0;
        if (riding || since > 20u) return;
        float p[3], hit[3], n[3], go[3];
        get3(racer + 0x1E4u, p);
        const uint32_t s = ld8(racer + 0x1034u);
        int is = under(p, w->up, 9.0f, 14.0f, hit, n);
        for (uint32_t k = 1; !is && k < 4u && w->stand + k < w->count; k++) {     /* the ride has carried him past it: a little further on */
            get3(ld32(w->last_path + 4) + 12 * (w->stand + k), p);
            is = under(p, w->up, 9.0f, 14.0f, hit, n);
        }
        if (!is || s == 3) { if (talks()) rt_log("[wall] step %u: player %u let go in the air at %.0f %.0f %.0f", now, who + 1, p[0], p[1], p[2]); return; }
        for (int k = 0; k < 3; k++) go[k] = w->off[k];
        const float d = dot3(go, n);
        for (int k = 0; k < 3; k++) go[k] -= d * n[k];
        if (unit3(go) < 0.1f) return;
        gravity_stand(c, racer, hit, n, go);
        wf(racer + 0xAACu, w->kmh / 216.0f);
        if (talks()) rt_log("[wall] step %u: player %u drives on at %.0f %.0f %.0f, up %.2f %.2f %.2f, %.0f km/h", now, who + 1, hit[0], hit[1], hit[2], n[0], n[1], n[2], w->kmh);
        return;
    }
    if (w->path && riding == 2) {
        const uint32_t k = ld16(racer + RIDE + 0x3Au);
        for (int j = 0; j < 3; j++) w->off[j] *= 0.90f;
        gravity_walk_place(racer);
        if (k >= w->count) return;
        if (!ld8(w->on + k) || (w->kerb && rf(ld32(w->path + 8) + 12 * k + 4) < 0.5f)) w->gap = 1;    /* over the gap, or up the kerb already */
        int more = 1;                                            /* no ledge: a stretch to drive on */
        for (uint32_t j = k + 1; j < k + 4u && j < w->count; j++) more &= ld8(w->on + j) != 0;
        if (w->gap && ld8(w->on + k) && more && now - w->begun > w->least && dot3(w->off, w->off) < 6.0f) {
            const uint32_t pts = ld32(w->path + 4), a = k + 1 < w->count ? k : k - 1;
            float p[3], q[3], hit[3], n[3];
            get3(ld32(w->path + 8) + 12 * k, w->up);
            get3(racer + 0x1E4u, p);
            if (!under(p, w->up, 9.0f, 14.0f, hit, n)) return;
            get3(pts + 12 * a, p); get3(pts + 12 * a + 12, q);
            stage_fly_end(racer);
            w->last_path = w->path; w->stand = k;
            w->lost = now ? now : 1;
            for (int j = 0; j < 3; j++) w->off[j] = q[j] - p[j];         /* from here on: the way he goes */
        }
        return;
    }
    if (w->path && now - w->begun > 10u) w->path = 0;            /* it came to its own end */
    if (riding) { w->speed = 0; return; }
    /* the end of a surface with a ride over the gap behind it: when he drives over it there, it takes him */
    const uint32_t state = ld8(racer + 0x1034u);
    if (state < 5u || state > 8u) return;
    float me[3], up[3], q[4], go[3];
    get3(racer + 0x1E4u, me);
    for (uint32_t k = 0; k < 4; k++) q[k] = rf(racer + UP_Q + 4u * k);
    const float yaw = rf(racer + 0x1F4u), flat[3] = {sinf(yaw), 0, cosf(yaw)}, y[3] = {0, 1, 0};
    turned(q, y, up);
    turned(q, flat, go);
    if (ld8(racer + 0xBCu) && up[1] < 0.75f) test_driver(racer, me, up, q);
    /* The surface pulls him, not the world: Riders slows whoever drives up. What is lost faster than that he does himself. */
    const float fast = rf(racer + 0xAACu) * 216.0f, top = rf(racer + 0xAB4u) * 216.0f;
    if (state == 5u && up[1] < 0.8f && w->speed > 20.0f && fast < w->speed + 0.2f && fast > w->speed - 1.6f && w->speed < top + 0.5f && top < 400.0f)
        wf(racer + 0xAACu, fminf(top, w->speed + 0.2f) / 216.0f);
    w->speed = state == 5u ? rf(racer + 0xAACu) * 216.0f : 0;
    if (w->ramp) {                       /* a jump off a wall's ramp follows the way there to its landing, as in Zero Gravity */
        float wall_up[3], ahead[3], way[3];
        uint32_t i, k;
        const uint32_t since = now - w->ramp, hole = w->hole == w->ramp;
        w->ramp = w->hole = 0;
        turned(w->wall, y, wall_up);
        if (since < 4u && nearest_way(me, wall_up, 60.0f, ahead, way, &i, &k)) {
            if (talks()) rt_log(hole ? "[wall] step %u: player %u is pulled over a hole at %.0f %.0f %.0f, ride %u, point %u" : "[wall] step %u: player %u jumps off a wall's ramp at %.0f %.0f %.0f, ride %u, point %u", now, who + 1, me[0], me[1], me[2], i, k);
            const float kmh = fmaxf(w->flies * 216.0f, hole ? 60.0f : 170.0f);
            stage_ride_from(c, racer, i, k + 1, kmh);
            gravity_ride_begun(racer, i, k + 1, 1);
            w->kmh = kmh;
            w->least = hole ? 6 : 30;
            return;
        }
    }
    uint32_t paths = ld32(PATHS);
    if (!guest(paths) || ld32(paths) != 0x01024743u) return;
    const uint32_t n = ld32(paths + 8);
    for (uint32_t i = 0; i < n && i < 64u; i++) {
        const uint32_t p = ride_path(i, &paths), on = p ? on_bytes(paths, p) : 0;
        if (!on) continue;
        const uint32_t pts = ld32(p + 4), ups = ld32(p + 8), count = ld16(p + 0x1C);
        for (uint32_t k = (ld32(p + 0x24) & 0x10000u) ? 5u : 1u; k + 1 < count; k++) {
            if (!ld8(on + k) || ld8(on + k + 1) || k + 3 >= count) continue;     /* the very end of a ride: he drives off it */
            if (w->last == (i << 16 | (k + 1)) && now - w->when < 200u) continue;    /* not twice in a row */
            float a[3], b[3], u[3], d[3], t[3];
            get3(pts + 12 * k, a);
            for (int j = 0; j < 3; j++) d[j] = me[j] - a[j];
            if (dot3(d, d) > 34.0f * 34.0f) continue;
            get3(pts + 12 * k + 12, b);
            get3(ups + 12 * k, u);
            if ((ld32(p + 0x24) & 0x40000u) && k < 12u && !gravity_holds_wall(racer)) continue;  /* a half-pipe's kerb: only with X */
            for (int j = 0; j < 3; j++) t[j] = b[j] - a[j];
            if (unit3(t) < 0.1f) continue;
            const float along = dot3(d, t), high = dot3(d, u);
            if (along < -3.0f || along > 14.0f || fabsf(high) > 9.0f || dot3(go, t) < 0.35f || dot3(up, u) < 0.4f) continue;
            const float kmh = rf(racer + 0xAACu) * 216.0f;
            if (kmh < 40.0f) continue;
            if (talks()) rt_log("[wall] step %u: player %u over the gap of ride %u, point %u, at %.0f %.0f %.0f", now, who + 1, i, k, me[0], me[1], me[2]);
            w->last = i << 16 | (k + 1);
            w->when = now;
            stage_ride_from(c, racer, i, k, fmaxf(kmh, 150.0f));
            gravity_ride_begun(racer, i, k, 0);
            return;
        }
    }
}

/* X in mid-air beside something to ride on with turned gravity (gravity.c): he goes over to it. 1 = he does. */
int gravity_wall_catch(Cpu* c, uint32_t racer) {
    uint32_t paths = ld32(PATHS), found = 0, at = 0;
    if (!guest(paths) || ld32(paths) != 0x01024743u || !gravity_walks(racer)) return 0;
    float me[3], near = 45.0f * 45.0f;
    get3(racer + 0x1E4u, me);
    const float yaw = rf(racer + 0x1F4u), go[3] = {sinf(yaw), 0, cosf(yaw)};
    const uint32_t n = ld32(paths + 8);
    for (uint32_t i = 0; i < n && i < 64u; i++) {
        const uint32_t p = ride_path(i, &paths), on = p ? on_bytes(paths, p) : 0;
        if (!on) continue;
        const uint32_t pts = ld32(p + 4), ups = ld32(p + 8), count = ld16(p + 0x1C);
        uint32_t k = 1;                                          /* the wall itself, not the kerb before it */
        if (ld32(p + 0x24) & 0x10000u) for (uint32_t j = 1; j < 24u && j < count; j++) if (!ld8(on + j)) k = j + 1;
        for (; k + 3 < count; k++) {
            if (!ld8(on + k) || !ld8(on + k + 1) || rf(ups + 12 * k + 4) > 0.6f) continue;
            float a[3], b[3], d[3];
            get3(pts + 12 * k, a); get3(pts + 12 * k + 12, b);
            for (int j = 0; j < 3; j++) { d[j] = a[j] - me[j]; b[j] -= a[j]; }
            const float r = dot3(d, d);
            if (r >= near || dot3(b, go) < 0) continue;
            near = r; found = i + 1; at = k;
        }
    }
    if (!found) return 0;
    stage_ride_from(c, racer, found - 1, at, fmaxf(180.0f, fminf(220.0f, rf(racer + 0xAACu) * 216.0f)));
    gravity_ride_begun(racer, found - 1, at, 1);
    return 1;
}

void gravity_look(uint32_t racer, float* lift, float* tip);
int gravity_look_yaw(uint32_t racer, float* yaw);
/* The view turns with him: the camera behind a racer on a wall stands behind and above him by his own up. The game's camera
 * knows only the world's; while he stands upright its distance, height and look are remembered, and as his up turns away the
 * view built from them takes over. */
void gravity_stays(uint32_t racer);
int gravity_dive_view(uint32_t racer, float* yaw, float* climb, int* rush, int* clings);        /* gravity.c */
void gravity_camera(uint32_t view, uint32_t racer, uint32_t seat) {
    static struct { float up[3], go[3], back, high, dip, w; uint32_t step; } cam[8];
    if (seat > 7u || !gravity_walks(racer)) return;
    const uint32_t now = ld32(STEP), n = now - cam[seat].step;
    float me[3], q[4], up[3], go[3];
    gravity_stays(racer);
    get3(racer + 0x1E4u, me);
    for (uint32_t k = 0; k < 4; k++) q[k] = rf(racer + UP_SEEN + 4u * k);
    const float len = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    if (!(len > 0.5f && len < 1.5f) || !isfinite(me[0] + me[1] + me[2])) return;
    const float yaw = rf(racer + 0x1F4u), flat[3] = {sinf(yaw), 0, cosf(yaw)}, y[3] = {0, 1, 0};
    turned(q, y, up);
    for (uint32_t k = 0; k < 4; k++) q[k] = rf(racer + UP_Q + 4u * k);
    turned(q, flat, go);
    float V[3][4], eye[3];
    for (uint32_t j = 0; j < 3; j++) for (uint32_t k = 0; k < 4; k++) V[j][k] = rf(view + 4u * (4u * j + k));
    for (int k = 0; k < 3; k++) eye[k] = -(V[0][k] * V[0][3] + V[1][k] * V[1][3] + V[2][k] * V[2][3]);
    if (n > 30u || cam[seat].back < 1.0f) {                      /* another race, or he was put back */
        memcpy(cam[seat].up, y, sizeof y);
        memcpy(cam[seat].go, go, sizeof go);
        if (cam[seat].back < 1.0f) { cam[seat].back = 4.6f; cam[seat].high = 1.5f; cam[seat].dip = 0.08f; }
        cam[seat].w = 0;
    }
    for (uint32_t i = 0; i < n && i < 4u; i++) {
        for (int k = 0; k < 3; k++) {
            cam[seat].up[k] += (up[k] - cam[seat].up[k]) * 0.14f;
            cam[seat].go[k] += (go[k] - cam[seat].go[k]) * 0.11f;
        }
        if (unit3(cam[seat].up) < 0.05f) memcpy(cam[seat].up, up, sizeof up);
    }
    cam[seat].step = now;
    const float upright = cam[seat].up[1], want = upright > 0.86f ? 0 : upright < 0.55f ? 1.0f : (0.86f - upright) / 0.31f;
    for (uint32_t i = 0; i < n && i < 4u; i++) cam[seat].w += (want - cam[seat].w) * 0.16f;
    if (upright > 0.97f && cam[seat].w < 0.02f && ld8(racer + 0x1034u) == 5u) {
        const float d[3] = {eye[0] - me[0], eye[1] - me[1], eye[2] - me[2]}, back = sqrtf(d[0] * d[0] + d[2] * d[2]), dip = asinf(fmaxf(-1.0f, fminf(1.0f, V[2][1])));
        if (back > 3.0f && back < 14.0f && d[1] > 0.8f && d[1] < 7.0f && dip > -0.2f && dip < 0.6f) {
            cam[seat].back += (back - cam[seat].back) * 0.03f;
            cam[seat].high += (d[1] - cam[seat].high) * 0.03f;
            cam[seat].dip += (dip - cam[seat].dip) * 0.03f;
        }
    }
    if (talks() && n && now % 60u == 0) rt_log("[wallcam] step %u: w %.2f, up %.2f %.2f %.2f (his %.2f %.2f %.2f), go %.2f %.2f %.2f, back %.1f high %.1f dip %.2f, eye off %.1f %.1f %.1f", now, cam[seat].w,
        cam[seat].up[0], cam[seat].up[1], cam[seat].up[2], up[0], up[1], up[2], cam[seat].go[0], cam[seat].go[1], cam[seat].go[2], cam[seat].back, cam[seat].high, cam[seat].dip, eye[0] - me[0], eye[1] - me[1], eye[2] - me[2]);
    {   /* a gravity turn: the view swings round to where he will shoot off, and meets the game's own again afterwards */
        static struct { float yaw, w; } to[8];
        float want;
        const int turns = gravity_look_yaw(racer, &want) && upright > 0.97f;
        const float own = atan2f(-V[2][0], -V[2][2]);
        if (turns && to[seat].w <= 0) to[seat].yaw = own;
        if (n > 30u) to[seat].w = 0;
        if (turns) to[seat].w = 1.0f;
        for (uint32_t i = 0; i < n && i < 4u && to[seat].w > 0; i++) {
            float by = want - to[seat].yaw;
            while (by > 3.14159f) by -= 6.28318f;
            while (by < -3.14159f) by += 6.28318f;
            to[seat].yaw += by * 0.14f;
            if (!turns) to[seat].w = fmaxf(0, to[seat].w - 1.0f / 45.0f);
        }
        if (to[seat].w > 0) {
            float by = to[seat].yaw - own;
            while (by > 3.14159f) by -= 6.28318f;
            while (by < -3.14159f) by += 6.28318f;
            by *= to[seat].w * to[seat].w * (3.0f - 2.0f * to[seat].w);
            const float sa = sinf(by), ca = cosf(by);
            float e[3] = {eye[0] - me[0], eye[1], eye[2] - me[2]};
            for (int j = 0; j < 4; j++) {
                float* v = j < 3 ? V[j] : e;
                const float x = v[0], z = v[2];
                v[0] = x * ca + z * sa;
                v[2] = z * ca - x * sa;
            }
            eye[0] = me[0] + e[0]; eye[2] = me[2] + e[2];
            const float gx = go[0], gz = go[2];
            go[0] = gx * ca + gz * sa; go[2] = gz * ca - gx * sa;
            for (uint32_t j = 0; j < 3; j++) {
                for (uint32_t k = 0; k < 3; k++) wf(view + 4u * (4u * j + k), V[j][k]);
                V[j][3] = -dot3(V[j], eye);
                wf(view + 4u * (4u * j + 3u), V[j][3]);
            }
        }
    }
    {   /* a gravity turn: the view rises with him and looks where he looks, from behind him, never from under the road */
        static float up_by[8], look[8];
        float lift, tip;
        gravity_look(racer, &lift, &tip);
        for (uint32_t i = 0; i < n && i < 4u; i++) { up_by[seat] += (lift - up_by[seat]) * 0.12f; look[seat] += (tip - look[seat]) * 0.12f; }
        if (fabsf(look[seat]) > 0.004f || up_by[seat] > 0.02f) {
            const float cl = cosf(look[seat]), sl = sinf(look[seat]);
            float side[3] = {go[2], 0, -go[0]}, e[3], r[3][3];
            unit3(side);
            const float mid[3] = {me[0], me[1] + 1.0f, me[2]};
            for (int k = 0; k < 3; k++) e[k] = eye[k] - mid[k];
            for (int j = 0; j < 4; j++) {                        /* about the axis to his side: forward goes up */
                const float* v = j < 3 ? V[j] : e;
                float x[3];
                cross3(side, v, x);
                const float d = dot3(side, v);
                for (int k = 0; k < 3; k++) { const float to = v[k] * cl - x[k] * sl + side[k] * d * (1.0f - cl); if (j < 3) r[j][k] = to; else e[k] = to; }
            }
            const float near = fminf(1.0f, up_by[seat] / 2.0f);   /* measured on the original: 3.5 behind him and 1.1 above, closer than on the road */
            for (int k = 0; k < 3; k++) eye[k] = mid[k] + e[k] * (k == 1 ? 1.0f : 1.0f - 0.28f * near);
            eye[1] = fmaxf(eye[1] + up_by[seat] - 0.6f * near, me[1] + 0.5f);
            {   /* he stays in the picture: a little below its middle at the lowest */
                const float d[3] = {me[0] - eye[0], me[1] + lift + 1.0f - eye[1], me[2] - eye[2]};
                const float low = -0.24f - atan2f(dot3(r[1], d), -dot3(r[2], d));
                if (low > 0) {
                    const float ca = cosf(low), sa = sinf(low);
                    for (int k = 0; k < 3; k++) { const float u = r[1][k], z = r[2][k]; r[1][k] = u * ca - z * sa; r[2][k] = z * ca + u * sa; }
                }
            }
            if (talks() && now % 10u == 0) {
                const float d[3] = {me[0] - eye[0], me[1] + lift + 1.0f - eye[1], me[2] - eye[2]};      /* where he is in the picture */
                rt_log("[look] step %u: he looks up %.0f, the view %.0f, off the road %.1f; eye %.1f over it, he is %.2f %.2f before it %.1f", now, tip * 57.3f, look[seat] * 57.3f, lift,
                       eye[1] - me[1], dot3(r[0], d) / -dot3(r[2], d), dot3(r[1], d) / -dot3(r[2], d), -dot3(r[2], d));
            }
            for (uint32_t j = 0; j < 3; j++) {
                for (uint32_t k = 0; k < 3; k++) { V[j][k] = r[j][k]; wf(view + 4u * (4u * j + k), r[j][k]); }
                wf(view + 4u * (4u * j + 3u), -dot3(r[j], eye));
            }
        }
    }
    {   /* a Gravity Dive [held against a video of Zero Gravity, 2026-12-28]: the view flies after him the way he came, a good deal
         * farther off than on the road, level, just above him; when he dashes off or bursts he gets away from it, then it catches up */
        static struct { float p[96][3], w, back, face, turn, base[3], own[3][3], look[3]; uint32_t n, step; } fly[8];
        float yaw, climb;
        int rush, clings;
        const int dives = gravity_dive_view(racer, &yaw, &climb, &rush, &clings);
        const uint32_t past = now - fly[seat].step;
        if (past > 30u) { fly[seat].n = 0; fly[seat].w = 0; fly[seat].back = 4.6f; }
        fly[seat].step = now;
        /* the game's own view jolts when the ride begins: the way over starts from the last one before it */
        if (!dives && fly[seat].w <= 0) {
            for (int k = 0; k < 3; k++) { fly[seat].base[k] = eye[k] - me[k]; for (int j = 0; j < 3; j++) fly[seat].own[j][k] = V[j][k]; }
        } else if (dives) {
            for (int k = 0; k < 3; k++) { eye[k] = me[k] + fly[seat].base[k]; for (int j = 0; j < 3; j++) V[j][k] = fly[seat].own[j][k]; }
        }
        if (past) {
            const float* l = fly[seat].p[(fly[seat].n + 95u) % 96u];
            const float d[3] = {me[0] - l[0], me[1] - l[1], me[2] - l[2]}, far = dot3(d, d);
            if (far > 400.0f) fly[seat].n = 0;
            if (!fly[seat].n || far > 0.09f) memcpy(fly[seat].p[fly[seat].n++ % 96u], me, sizeof me);
            if (dives && fly[seat].w <= 0) { fly[seat].face = yaw; fly[seat].turn = 0; }
            for (uint32_t i = 0; i < past && i < 4u; i++) {
                fly[seat].w = fmaxf(0, fminf(1.0f, fly[seat].w + (dives ? 1.0f / 30.0f : -1.0f / 45.0f)));
                if (!dives) continue;
                const float want = clings ? 4.6f : rush < 0 ? 4.9f : rush < 45 ? 5.3f : 3.55f;    /* measured on the original: 5 while he gathers and dashes off, then 4 from him */
                fly[seat].back += (want - fly[seat].back) * (want > fly[seat].back ? 0.09f : 0.035f);
                float by = yaw - fly[seat].face;
                while (by > 3.14159f) by -= 6.28318f;
                while (by < -3.14159f) by += 6.28318f;
                fly[seat].turn += by * 0.0196f - fly[seat].turn * 0.28f;       /* it swings after him without a jerk: a road's line has corners */
                fly[seat].face += fly[seat].turn;
            }
        }
        if ((fly[seat].w > 0 || dives) && upright > 0.9f) {
            float e[3], left = fly[seat].back, at[3];
            memcpy(at, me, sizeof at);
            const uint32_t have = fly[seat].n < 96u ? fly[seat].n : 96u;
            for (uint32_t i = 1; i <= have && left > 0; i++) {    /* so far back along his way */
                const float* q = fly[seat].p[(fly[seat].n - i) % 96u];
                const float d[3] = {q[0] - at[0], q[1] - at[1], q[2] - at[2]}, l = sqrtf(dot3(d, d));
                if (l < 0.001f) continue;
                const float f = fminf(1.0f, left / l);
                for (int k = 0; k < 3; k++) at[k] += d[k] * f;
                left -= l;
            }
            const float sf = sinf(fly[seat].face), cf = cosf(fly[seat].face);
            if (left > 0) { at[0] -= sf * left; at[2] -= cf * left; }
            const float w = fly[seat].w * fly[seat].w * (3.0f - 2.0f * fly[seat].w);
            static float high[8];
            high[seat] += ((rush < 0 ? 1.44f : 1.95f) - high[seat]) * 0.05f;
            const float over = high[seat];
            for (int k = 0; k < 3; k++) e[k] = at[k] + (k == 1 ? over : 0);
            e[1] = rush < 0 ? me[1] + over : e[1] * 0.5f + (me[1] + over) * 0.5f;
            const float aim[3] = {me[0] + sf * 15.0f, me[1] - 0.4f + 8.0f * climb, me[2] + cf * 15.0f};
            float z[3], u[3] = {0, 1, 0}, x[3];
            for (int k = 0; k < 3; k++) { z[k] = e[k] - aim[k]; }
            unit3(z);
            if (fly[seat].w < 0.05f && dives) memcpy(fly[seat].look, z, sizeof z);
            for (uint32_t i = 0; i < past && i < 4u; i++) for (int k = 0; k < 3; k++) fly[seat].look[k] += (z[k] - fly[seat].look[k]) * 0.22f;     /* the road's line has corners: he shakes a little on it, the view does not */
            memcpy(z, fly[seat].look, sizeof z);
            for (int k = 0; k < 3; k++) { z[k] = z[k] * w + V[2][k] * (1.0f - w); eye[k] = e[k] * w + eye[k] * (1.0f - w); u[k] = u[k] * w + V[1][k] * (1.0f - w); }
            if (unit3(z) > 0.05f) {
                cross3(u, z, x);
                if (unit3(x) > 0.05f) {
                    cross3(z, x, u);
                    const float* row[3] = {x, u, z};
                    for (uint32_t j = 0; j < 3; j++) {
                        for (uint32_t k = 0; k < 3; k++) { V[j][k] = row[j][k]; wf(view + 4u * (4u * j + k), row[j][k]); }
                        V[j][3] = -dot3(row[j], eye);
                        wf(view + 4u * (4u * j + 3u), V[j][3]);
                    }
                }
            }
        }
    }
    {   /* SR_CAMLOG=1 (tests): the view of every step, to look for jumps */
        static int log = -1;
        static uint32_t last;
        if (log < 0) log = getenv("SR_CAMLOG") != NULL;
        if (log && !seat && now != last) {
            last = now;
            rt_log("[cam] %u eye %.3f %.3f %.3f back %.4f %.4f %.4f up %.4f he %.3f %.3f %.3f", now, eye[0], eye[1], eye[2], V[2][0], V[2][1], V[2][2], V[1][1], me[0], me[1], me[2]);
        }
    }
    if (cam[seat].w < 0.004f) return;
    float f[3], u[3];
    const float a = dot3(cam[seat].go, cam[seat].up);
    for (int k = 0; k < 3; k++) f[k] = cam[seat].go[k] - a * cam[seat].up[k];
    if (unit3(f) < 0.05f) return;
    const float w = cam[seat].w * cam[seat].w * (3.0f - 2.0f * cam[seat].w), cd = cosf(cam[seat].dip), sd = sinf(cam[seat].dip);
    float z[3], ey[3];                                           /* z: from what it looks at to the eye, as in the matrix's third row */
    for (int k = 0; k < 3; k++) {
        ey[k] = (me[k] - cam[seat].back * f[k] + cam[seat].high * cam[seat].up[k]) * w + eye[k] * (1.0f - w);
        z[k] = (cam[seat].up[k] * sd - f[k] * cd) * w + V[2][k] * (1.0f - w);
        u[k] = cam[seat].up[k] * w + V[1][k] * (1.0f - w);
    }
    float x[3];
    if (unit3(z) < 0.05f) return;
    cross3(u, z, x);
    if (unit3(x) < 0.05f) return;
    cross3(z, x, u);
    const float* row[3] = {x, u, z};
    for (uint32_t j = 0; j < 3; j++) {
        for (uint32_t k = 0; k < 3; k++) wf(view + 4u * (4u * j + k), row[j][k]);
        wf(view + 4u * (4u * j + 3u), -dot3(row[j], ey));
    }
}
