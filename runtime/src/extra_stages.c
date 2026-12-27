/* Stages beyond the game's own (docs/notes/zg-tracks.md).
 *
 * SR_RACELOG=<steps> (tests): every <steps> race steps one [race] line with every racer's place, speed, course segment,
 * lap and state, to see where the game's own racers get stuck on a converted stage.
 * SR_PLACE=<step>,<x>,<y>,<z>,<degrees>[,<racer>] (tests): puts a racer somewhere at that race step. */
#include "runtime.h"
#include "ppc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define RACER(i) (0x81A0D740u + 0x1080u * (uint32_t)(i))
enum { SCENE_STEP = 0x8021BB64 };

static float guest_f32(uint32_t a) { union { uint32_t u; float f; } v = {ld32(a)}; return v.f; }

/* ---- Jumps. The game's ramp jumps come from one table (forward speed, its change, both again for the way down, rise, two
 * gravities, steps; five strengths for a ramp that throws forward). Zero Gravity's upper roads begin farther away than the
 * strongest of them reaches (about 130 units; Megalo Station's second jump needs 172): a converted course's mod.ini says
 * with jump_length = <percent> how much farther a full jump goes there; the next weaker one gets half of that. */
enum { JUMP_FORWARD = 0x819C58E0, JUMP_ROW = 0x20 };
int mods_stage_text(int n, const char* key, char* out, size_t size);
static int stage_number(int n, const char* key) { char v[32]; return mods_stage_text(n, key, v, sizeof v) ? atoi(v) : 0; }
static uint32_t g_jump_own[2][4];
static int g_jump_have, g_jump_now = 100, g_jump_want = 100;
static void jumps_go(int want) {
    if (!g_jump_have || want == g_jump_now) return;
    g_jump_now = want;
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 4; i++) {
            union { uint32_t u; float f; } v = {g_jump_own[k][i]};
            v.f *= k ? want / 100.0f : (100 + want) / 200.0f;
            st32(JUMP_FORWARD + (3 + k) * JUMP_ROW + 4 * i, v.u);
        }
    if (getenv("SR_FULLJUMP"))           /* tests: every ramp jump is the strongest one */
        for (uint32_t r = 0; r < 4; r++) for (uint32_t i = 0; i < 8; i++) st32(JUMP_FORWARD + r * JUMP_ROW + 4 * i, ld32(JUMP_FORWARD + 4 * JUMP_ROW + 4 * i));
}
static void stage_jumps(void) {
    static int stage = -1;
    if (ld32(JUMP_FORWARD + 4 * JUMP_ROW + 0x10) != 0x3FD55555u && !g_jump_have) return;   /* the module is not there yet */
    if (!g_jump_have) {
        for (int k = 0; k < 2; k++) for (int i = 0; i < 4; i++) g_jump_own[k][i] = ld32(JUMP_FORWARD + (3 + k) * JUMP_ROW + 4 * i);
        g_jump_have = 1;
    }
    const int s = ld8(0x81A16CABu);
    if (s != stage) {
        stage = s;
        g_jump_want = stage_number(s, "jump_length");
        if (g_jump_want < 50 || g_jump_want > 300) g_jump_want = 100;
        if (g_jump_want != 100) rt_log("[stage] track %d: a player's full jump goes %d %% as far", s, g_jump_want);
        jumps_go(g_jump_want);
    }
}
/* The computer racers always jump as hard as they can and would fly past the next corner: they keep the game's own jumps.
 * The racers take their steps one after another, so the table is set for the next one at the end of each. */
static void jumps_for_next(uint32_t racer) {
    if (g_jump_want == 100) return;
    const uint32_t n = ld32(0x8021B8C0u), i = (racer - RACER(0)) / 0x1080u;
    if (i >= 8 || !n || n > 8) return;
    jumps_go(ld8(RACER((i + 1) % n) + 0xBC) && !getenv("SR_FULLJUMP") ? 100 : g_jump_want);
}

/* The course map's frame: the game has one per track (28 bytes: A, B, C, D, width, height, 0; a place is drawn at
 * ((A - x) * 128 / B, (C - z) * 256 / D)); a stage of a mod brings its own (mod.ini map_frame = A B C D). */
enum { MAP_FRAMES = 0x819C2904, MAP_FRAME = 28 };
static int g_converted;                  /* the running stage came from tools/zg_build_track.py */
static void stage_map(void) {
    static uint32_t own[4];
    static int changed;                  /* the track whose entry is the mod's now */
    static int stage = -1;
    const int s = ld8(0x81A16CABu);
    if (s == stage || ld32(MAP_FRAMES + 16) != 128u) return;
    stage = s;
    if (changed) for (int i = 0; i < 4; i++) st32(MAP_FRAMES + MAP_FRAME * (uint32_t)(changed - 1) + 4u * i, own[i]);
    changed = g_converted = 0;
    char v[96];
    float f[4];
    if (s < 1 || s > 19 || !mods_stage_text(s, "map_frame", v, sizeof v) || sscanf(v, "%f %f %f %f", f, f + 1, f + 2, f + 3) != 4) return;
    if (!(f[1] > 1.0f) || !(f[3] > 1.0f)) return;
    for (int i = 0; i < 4; i++) {
        const uint32_t at = MAP_FRAMES + MAP_FRAME * (uint32_t)(s - 1) + 4u * i;
        union { float f; uint32_t u; } w = {f[i]};
        own[i] = ld32(at);
        st32(at, w.u);
    }
    changed = s;
    g_converted = 1;
}

/* How far down a racer may fall: the game has a height per track (as if the course ended there) and puts everyone below it
 * back on the road, also half way down a dive. A course that goes deeper brings its own (mod.ini fall_height). */
enum { FALL_HEIGHTS = 0x819C75F4 };
static void stage_fall(void) {
    static uint32_t own;
    static int changed, stage = -1;
    const int s = ld8(0x81A16CABu);
    if (s == stage || ld32(MAP_FRAMES + 16) != 128u) return;
    stage = s;
    if (changed) st32(FALL_HEIGHTS + 4u * (uint32_t)changed, own);
    changed = 0;
    char v[32];
    if (s < 1 || s > 19 || !mods_stage_text(s, "fall_height", v, sizeof v)) return;
    union { float f; uint32_t u; } w = {(float)atof(v)};
    if (!(w.f > -30000.0f && w.f < 30000.0f)) return;
    own = ld32(FALL_HEIGHTS + 4u * (uint32_t)s);
    rt_log("[stage] track %d: racers below %.0f are put back (the game's own: %.0f)", s, w.f, guest_f32(FALL_HEIGHTS + 4u * (uint32_t)s));
    st32(FALL_HEIGHTS + 4u * (uint32_t)s, w.u);
    changed = s;
}

/* once per picture of a race (gx_render.c) */
void extra_stages_frame(void) {
    stage_fall();
    stage_map();
    stage_jumps();
    static int every = -1;
    static uint32_t last;
    if (every < 0) { const char* e = getenv("SR_RACELOG"); every = e ? atoi(e) : 0; }
    if (every <= 0) return;
    const uint32_t step = ld32(SCENE_STEP);
    if (step / (uint32_t)every == last) return;
    last = step / (uint32_t)every;
    char line[900];
    int n = 0;
    for (int i = 0; i < 8; i++) {
        const uint32_t r = RACER(i);
        n += snprintf(line + n, sizeof line - (size_t)n, " | %d %.0f,%.0f,%.0f v%.0f s%u l%u st%u", i, guest_f32(r + 0x1E4), guest_f32(r + 0x1E8),
                      guest_f32(r + 0x1EC), guest_f32(r + 0xAAC) * 216.0f, ld16(r + 0x5E6), ld8(r + 0x102B), ld8(r + 0x1034));
    }
    rt_log("[race] %u%s", step, line);
}

/* ---- Rides: the places where a converted course carries every racer along (tubes, dives, launches). The stage file's
 * object paths (group 0xC9, tools/zg_build_track.py ride_file) hold them, marked in the path's tail; a racer who passes the
 * beginning of one is given to the game's own ride routine, the one of Green Cave's centipede (task 818E328C). */
enum {
    OBJECT_PATHS = 0x81A17084,          /* gpsPath[1]: the stage's object paths */
    RIDE_MARK = 0x52494445,             /* 'RIDE' at a path's +0x20 */
    LINE_MARK = 0x4C494E45,             /* 'LINE' */
    PATH_INIT = 0x81865FF4, TASK_CREATE = 0x800E2724, RIDE_TASK = 0x818E328C, RIDE_PRIORITY = 0x3A98
};
void f_81865FF4(Cpu* c);                /* PathInit_Object: r3 racer + 0x5EC, r4 the paths, r5 number, r6 1 = from its start */
void f_800E2724(Cpu* c);                /* TaskCreate: r3 routine, r4 priority, r5 class */
void f_818E328C(Cpu* c);

/* The game's ride hurries everyone to 240 km/h and calls the racer slow meanwhile: the camera stays far behind. On a wall he
 * keeps the speed he came with (160 at least, 220 at most) and the game is told so. */
static uint32_t g_wall_work[8];
static float g_wall_speed[8];
static void wall_ride_step(uint32_t racer) {
    const uint32_t i = (racer - RACER(0)) / 0x1080u;
    if (i > 7 || !g_wall_work[i]) return;
    const uint32_t w = g_wall_work[i];
    if (ld8(racer + 0x1032) != 2 || ld32(w) != racer) {      /* over (the first steps: not begun) */
        if (g_wall_speed[i] < 0) { g_wall_speed[i] = -g_wall_speed[i]; return; }
        g_wall_work[i] = 0;
        return;
    }
    union { float f; uint32_t u; } v = {fabsf(g_wall_speed[i])};
    st32(w + 4, v.u);
}
/* patches.txt 818E3820: the speed the ride tells the game (a third of its own); the speedometer shows a quarter of that */
void extra_stages_ride_speed(uint32_t racer) {
    const uint32_t i = (racer - RACER(0)) / 0x1080u;
    if (i > 7 || !g_wall_work[i]) return;
    union { float f; uint32_t u; } v = {4.0f * fabsf(g_wall_speed[i])};
    st32(racer + 0xAAC, v.u);
}

static void test_place(uint32_t racer) {
    static float p[4];
    static int at = -2, who;
    if (at == -2) {
        const char* e = getenv("SR_PLACE");
        if (!e || sscanf(e, "%d,%f,%f,%f,%f,%d", &at, p, p + 1, p + 2, p + 3, &who) < 5) at = -1;
    }
    if (at < 0 || racer != RACER(who) || ld32(SCENE_STEP) != (uint32_t)at) return;
    for (int i = 0; i < 5; i++) {
        union { float f; uint32_t u; } v = {i < 3 ? p[i] : p[3] * 3.14159265f / 180.0f};
        static const uint16_t places[] = {0x1E4, 0x2D4, 0x310, 0x31C, 0x6AC, 0x6D8, 0x704, 0x730};   /* and where it was */
        if (i < 3) for (int k = 0; k < 8; k++) st32(racer + places[k] + 4u * i, v.u);
        else st32(racer + (i == 3 ? 0x1F4 : 0x1FC), v.u);
    }
    rt_log("[place] step %d: racer %d at %.0f %.0f %.0f", at, who, p[0], p[1], p[2]);
}

static void put(uint32_t racer, float x, float y, float z) {
    static const uint16_t places[] = {0x1E4, 0x2D4, 0x310, 0x31C, 0x6AC, 0x6D8, 0x704, 0x730};       /* and where it was */
    const union { float f; uint32_t u; } v[3] = {{x}, {y}, {z}};
    for (int k = 0; k < 8; k++) for (uint32_t i = 0; i < 3; i++) st32(racer + places[k] + 4u * i, v[i].u);
}

/* The computer racers steer for their line and can circle for good beside a wall that another road of the course has there.
 * Whoever has got nowhere for four seconds (240 steps) is put on the main road a little further on: the stage's object
 * paths hold places along it, marked 'LINE'. So is whoever falls three times within fifteen seconds: he comes back too slow
 * for the jump there. Never a player. */
static void free_stuck(uint32_t racer) {
    static struct { float x, y, z; uint32_t since, fell, falls, before; } at[8];
    const uint32_t i = (racer - RACER(0)) / 0x1080u, now = ld32(SCENE_STEP), state = ld8(racer + 0x1034);
    if (!g_converted || i > 7) return;
    const float x = guest_f32(racer + 0x1E4), y = guest_f32(racer + 0x1E8), z = guest_f32(racer + 0x1EC);
    const float mx = x - at[i].x, my = y - at[i].y, mz = z - at[i].z;
    if (now < at[i].fell || now - at[i].fell > 900u) at[i].falls = 0;
    if (state == 3 && at[i].before != 3) { at[i].falls++; at[i].fell = now; }
    at[i].before = state;
    const int again = at[i].falls >= 3 && state >= 5 && ld8(racer + 0xBC) && !ld8(racer + 0x1032);
    if (again) at[i].falls = 0;
    else if (!ld8(racer + 0xBC) || ld8(racer + 0x1032) || (state != 3 && state < 5) || now < at[i].since || now < 60u ||
        mx * mx + my * my + mz * mz > 50.0f * 50.0f) {
        at[i].x = x; at[i].y = y; at[i].z = z; at[i].since = now;
        return;
    }
    if (!again && (now - at[i].since < 240u || state == 3)) return;
    at[i].since = now;
    const uint32_t paths = ld32(OBJECT_PATHS);
    if (paths < 0x80000000u || paths >= 0x81800000u || ld32(paths) != 0x01024743u) return;
    const uint32_t count = ld32(paths + 8), p = count && count <= 64u ? ld32(paths + 8 + 4 * count) : 0;    /* the last one */
    if (p < 0x80000000u || p >= 0x81800000u || ld32(p + 0x20) != LINE_MARK) return;
    const uint32_t pts = ld32(p + 4), n = ld16(p + 0x1C);
    uint32_t best = 0;
    float near = 1e30f;
    for (uint32_t k = 0; k < n; k++) {
        const float dx = guest_f32(pts + 12 * k) - x, dy = guest_f32(pts + 12 * k + 4) - y, dz = guest_f32(pts + 12 * k + 8) - z;
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < near) { near = d; best = k; }
    }
    if (best + 6 >= n) return;                       /* never over the start line */
    const uint32_t to = pts + 12 * (best + 5);
    put(racer, guest_f32(to), guest_f32(to + 4), guest_f32(to + 8));
    const union { float f; uint32_t u; } yaw = {atan2f(guest_f32(to + 12) - guest_f32(to), guest_f32(to + 20) - guest_f32(to + 8))};
    st32(racer + 0x1F4, yaw.u);
    st32(racer + 0x1FC, yaw.u);
    static int said;
    if (said < 40) { said++; rt_log("[stage] step %u: racer %u got nowhere at %.0f %.0f %.0f: put on at %.0f %.0f %.0f", now, i, x, y, z, guest_f32(to), guest_f32(to + 4), guest_f32(to + 8)); }
}

/* A racer who fell off a ride half way (or was put back there) has no road below: the ride takes him up again where he is.
 * The point of the ride to go on from, or 0. */
static uint32_t ride_again(uint32_t racer, uint32_t path, float x, float y, float z) {
    static uint32_t fell[8];
    const uint32_t i = (racer - RACER(0)) / 0x1080u, now = ld32(SCENE_STEP), state = ld8(racer + 0x1034);
    if (i > 7) return 0;
    if (state == 3 || fell[i] > now) fell[i] = now;
    if (state != 7 || !fell[i] || now - fell[i] > 150u) return 0;
    const uint32_t pts = ld32(path + 4), n = ld16(path + 0x1C);
    float near = 45.0f * 45.0f;
    uint32_t best = 0;
    for (uint32_t k = 1; k + 3 < n; k++) {
        const float dx = guest_f32(pts + 12 * k) - x, dy = guest_f32(pts + 12 * k + 4) - y, dz = guest_f32(pts + 12 * k + 8) - z;
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < near) { near = d; best = k; }
    }
    return best;
}

/* ---- What waits for the racers: doors that open for whoever comes and close behind him, ramps that rise for a Fly type (or
 * once for everyone). Each is a map model whose motion file says the same in both its keys; the converter's table (tools/
 * zg_build_track.py wait_table, behind the 'LINE' path) holds the real motion, and once a step the values of now go into
 * the file. A rising ramp's collision is plain road until it stands. */
uint32_t shoes_obstacle_types(uint32_t racer, uint32_t types, uint32_t site);
static void waiting_things(void) {
    enum { MOST = 32, DOOR = 1, FLY = 2, NEAR = 3 };
    static float phase[MOST];
    static uint8_t went[MOST];
    static uint32_t last_step, last_table;
    const uint32_t paths = ld32(OBJECT_PATHS), step = ld32(SCENE_STEP), racers = ld32(0x8021B8C0u);
    if (!g_converted || paths < 0x80000000u || paths >= 0x81800000u || ld32(paths) != 0x01024743u) return;
    const uint32_t count = ld32(paths + 8), line = count && count <= 64u ? ld32(paths + 8 + 4 * count) : 0;
    if (line < 0x80000000u || line >= 0x81800000u || ld32(line + 0x20) != LINE_MARK || !ld32(line + 0x24)) return;
    const uint32_t table = paths + ld32(line + 0x24);
    if (table >= 0x81800000u || ld32(table) != 0x4D4F5645u) return;                                /* 'MOVE' */
    const int fresh = table != last_table || step < last_step;
    last_table = table;
    last_step = step;
    const uint32_t things = ld32(table + 4);
    for (uint32_t i = 0; i < things && i < MOST; i++) {
        const uint32_t e = table + 8 + 64 * i, kind = ld32(e);
        const float x = guest_f32(e + 4), y = guest_f32(e + 8), z = guest_f32(e + 12), reach = guest_f32(e + 16);
        const float first = guest_f32(e + 20), end = guest_f32(e + 24), fps = guest_f32(e + 28);
        if (fresh) { phase[i] = first; went[i] = 0; }
        int near = 0;
        for (uint32_t k = 0; k < racers && k < 8; k++) {
            const uint32_t r = RACER(k);
            const float dx = guest_f32(r + 0x1E4) - x, dy = guest_f32(r + 0x1E8) - y, dz = guest_f32(r + 0x1EC) - z;
            if (dx * dx + dy * dy + dz * dz > reach * reach || dy < -60.0f || dy > 60.0f) continue;
            if (kind == FLY && !(shoes_obstacle_types(r, ld32(r + 0xBD0), 0x818D26FCu) & 2u)) continue;
            near = 1;
            break;
        }
        const float was = phase[i], by = fps / 60.0f;
        if (kind == NEAR) {                              /* runs to its end; a machine starts over when everyone has gone */
            if (near && !went[i] && step > 30u) { went[i] = 1; rt_log("[stage] step %u: thing %u starts", step, i); }
            if (went[i]) phase[i] += by;
            if (phase[i] >= end) { phase[i] = end; if (!near && ld32(e + 52)) { phase[i] = first; went[i] = 0; } }
        } else {
            phase[i] += near ? by : -by;
            if (phase[i] > end) phase[i] = end;
            if (phase[i] < first) phase[i] = first;
            static int said;
            if (was == first && phase[i] != first && said < 40) { said++; rt_log("[stage] step %u: thing %u opens", step, i); }
        }
        if (phase[i] == was && !fresh) continue;
        const uint32_t rows = ld32(e + 32), at = table + ld32(e + 36);
        for (uint32_t k = 0; k < rows; k++) {
            const uint32_t row = at + 16 * k, out = paths + ld32(row), n = ld32(row + 8), keys = table + ld32(row + 12);
            if (out < 0x80000000u || out >= 0x81800000u || !n) continue;
            uint32_t j = 0;
            while (j + 1 < n && guest_f32(keys + 8 * (j + 1)) <= phase[i]) j++;
            uint32_t v = ld32(keys + 8 * j + 4);
            const float f0 = guest_f32(keys + 8 * j);
            if (j + 1 < n && phase[i] > f0) {
                const float f1 = guest_f32(keys + 8 * j + 8), t = f1 > f0 ? (phase[i] - f0) / (f1 - f0) : 1.0f;
                if (ld32(row + 4)) {                     /* an angle */
                    const int32_t a = (int32_t)v, b = (int32_t)ld32(keys + 8 * j + 12);
                    v = (uint32_t)(int32_t)((float)a + (float)(b - a) * t);
                } else {
                    union { float f; uint32_t u; } w = {guest_f32(keys + 8 * j + 4)};
                    w.f += (guest_f32(keys + 8 * j + 12) - w.f) * t;
                    v = w.u;
                }
            }
            st32(out, v);
            st32(out + 8, v);
        }
        for (uint32_t k = 0; k < 3; k++) {               /* the ramp's collision meshes: type 5 once it stands */
            const uint32_t m = ld32(e + 40 + 4 * k) ? paths + ld32(e + 40 + 4 * k) : 0;
            if (m >= 0x80000000u && m < 0x81800000u && (ld32(m) == 5u << 16 || !ld32(m)))
                st32(m, phase[i] > first + 0.6f * (end - first) ? 5u << 16 : 0u);
        }
    }
}

/* once a step for each racer (patches.txt 818160CC) */
void extra_stages_ride(Cpu* c, uint32_t racer) {
    jumps_for_next(racer);
    if (racer == RACER(0)) waiting_things();
    test_place(racer);
    free_stuck(racer);
    wall_ride_step(racer);
    static uint32_t told;                /* the game's memory in a race: a bump allocator without a check for its end */
    if (racer == RACER(0) && ld32(SCENE_STEP) == 60u && told != 60u) {
        rt_log("[stage] game memory: used up to %08X, %d KB free", ld32(c->r[13] - 0x75A0u), (int32_t)ld32(c->r[13] - 0x75A8u) / 1024);
    }
    if (racer == RACER(0)) told = ld32(SCENE_STEP);
    const uint32_t paths = ld32(OBJECT_PATHS);
    if (paths < 0x80000000u || paths >= 0x81800000u || ld32(paths) != 0x01024743u) return;
    const uint32_t n = ld32(paths + 8);
    if (n > 64u || ld8(racer + 0x1032)) return;      /* already on a ride, a rail, ... */
    const float x = guest_f32(racer + 0x1E4), y = guest_f32(racer + 0x1E8), z = guest_f32(racer + 0x1EC);
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = ld32(paths + 12 + 4 * i);
        if (p < 0x80000000u || p >= 0x81800000u || ld32(p + 0x20) != RIDE_MARK) continue;
        const uint32_t pts = ld32(p + 4);
        const float ax = guest_f32(pts), ay = guest_f32(pts + 4), az = guest_f32(pts + 8);
        const float dx = x - ax, dy = y - ay, dz = z - az;
        const uint32_t tail = ld32(p + 0x24);          /* a spring: only when it is touched; a wall: and driving its way */
        const float reach = tail ? (float)(tail & 0xFFFFu) : 26.0f;
        const uint32_t again = tail ? 0 : ride_again(racer, p, x, y, z);
        if (!again && dx * dx + dy * dy + dz * dz > reach * reach) continue;
        const float bx = guest_f32(pts + 12) - ax, by = guest_f32(pts + 16) - ay, bz = guest_f32(pts + 20) - az;
        if (!tail && !again && dx * bx + dy * by + dz * bz < 0.0f) continue;   /* not at the beginning yet */
        if (tail >> 16) {
            const float yaw = guest_f32(racer + 0x1F4), len = sqrtf(bx * bx + bz * bz);
            if ((sinf(yaw) * bx + cosf(yaw) * bz) < 0.2f * len || guest_f32(racer + 0xAAC) * 216.0f < 60.0f) continue;
        }
        Cpu t = *c;
        t.r[1] -= 0x200u;
        t.r[3] = racer + 0x5ECu; t.r[4] = paths; t.r[5] = i; t.r[6] = 1;
        f_81865FF4(&t);
        if (again) {                                   /* not from its beginning */
            st16(racer + 0x5ECu + 0x3Au, (uint16_t)again);
            for (uint32_t k = 0; k < 12u; k += 4) st32(racer + 0x5ECu + 0x24u + k, ld32(pts + 12 * again + k));
        }
        t.r[3] = RIDE_TASK; t.r[4] = RIDE_PRIORITY; t.r[5] = 1;
        f_800E2724(&t);
        const uint32_t work = ld32(t.r[3] + 0x10);
        for (uint32_t k = 0; k < 0x18u; k += 4) st32(work + k, 0);
        st32(work, racer);
        if (tail >> 16) {
            const uint32_t who = (racer - RACER(0)) / 0x1080u;
            const float v = guest_f32(racer + 0xAAC) * 216.0f;
            g_wall_work[who] = work;
            g_wall_speed[who] = -(v < 160.0f ? 160.0f : v > 220.0f ? 220.0f : v) / 216.0f;    /* below 0: not begun */
        }
        st32(work + 0x10, i);
        static int said;
        if (said < 40) { said++; rt_log("[ride] step %u: racer %u starts ride %u%s at %.0f %.0f %.0f", ld32(SCENE_STEP), (racer - RACER(0)) / 0x1080u, i, again ? " half way" : "", x, y, z); }
        return;
    }
}

/* ---- Breaking doors (Riders' own 0x824 with the converted course's model). The game only knows a ball there, and a racer
 * who hits it at a slant drives on through the door: on a converted course a whole door is a wall, as wide and high as its
 * model, for everyone who cannot break it. Once a step for each such object (patches.txt 818D26FC, its task). */
uint32_t shoes_obstacle_types(uint32_t racer, uint32_t types, uint32_t site);
void extra_stages_door(Cpu* c) {
    (void)c;
    if (!g_converted) return;
    const uint32_t task = ld32(0x8021C314u), d = ld32(task + 0x10);
    if (ld8(task + 0x14) != 3 || ld8(d + 0x64) != 4) return;          /* whole; type 0x824 */
    const uint32_t model = ld32(0x81A08F58u + 4u * ld8(d + 0x67));
    if (model < 0x80000000u || model >= 0x81800000u) return;
    const uint32_t box = ld32(model + 0x30) + 0x80;                    /* the mesh node: middle +0x60, half size +0x74 */
    const float mx = guest_f32(box + 0x60), my = guest_f32(box + 0x64), hx = guest_f32(box + 0x74), hy = guest_f32(box + 0x78);
    const float yaw = (float)(int16_t)ld32(d + 0x1C) * 3.14159265f / 32768.0f, sn = sinf(yaw), cs = cosf(yaw);
    const float px = guest_f32(d), py = guest_f32(d + 4), pz = guest_f32(d + 8), stop = 3.0f;
    const uint32_t racers = ld32(0x8021B8C0u);
    for (uint32_t i = 0; i < racers && i < 8; i++) {
        const uint32_t r = RACER(i);
        const float x = guest_f32(r + 0x1E4) - px, y = guest_f32(r + 0x1E8) - py, z = guest_f32(r + 0x1EC) - pz;
        const float ox = guest_f32(r + 0x2D4) - px, oz = guest_f32(r + 0x2DC) - pz;     /* a step before */
        const float lx = x * cs - z * sn - mx, lz = x * sn + z * cs, was = ox * sn + oz * cs;
        if (fabsf(lx) > hx + 1.0f || fabsf(y - my) > hy + 1.0f || fabsf(was) > 12.0f || fabsf(lz) > 12.0f) continue;
        const float side = was < 0.0f ? -1.0f : 1.0f;
        if (lz * side >= stop) continue;
        const float speed = guest_f32(r + 0xAAC) * 216.0f;
        if ((ld32(r + 0xBB0) & 8u) || ((shoes_obstacle_types(r, ld32(r + 0xBD0), 0x818D26FCu) & 4u) && speed >= 50.0f)) continue;
        const float back = side * stop - lz;
        const float nx = x + px + back * sn, nz = z + pz + back * cs;
        static const uint16_t places[] = {0x1E4, 0x2D4, 0x310, 0x6AC, 0x6D8, 0x704, 0x730};
        for (int k = 0; k < 7; k++) {
            union { float f; uint32_t u; } a = {nx}, b = {nz};
            st32(r + places[k], a.u);
            st32(r + places[k] + 8, b.u);
        }
        if (speed > 40.0f) { union { float f; uint32_t u; } v = {40.0f / 216.0f}; st32(r + 0xAAC, v.u); }
    }
}
