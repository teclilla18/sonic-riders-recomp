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
#include <string.h>

#define RACER(i) (0x81A0D740u + 0x1080u * (uint32_t)(i))
enum { SCENE_STEP = 0x8021BB64 };

static float guest_f32(uint32_t a) { union { uint32_t u; float f; } v = {ld32(a)}; return v.f; }

/* ---- Jumps. The game's ramp jumps come from one table (forward speed, its change, both again for the way down, rise, two
 * gravities, steps; five strengths for a ramp that throws forward). Zero Gravity's upper roads begin farther away than the
 * strongest of them reaches (about 130 units; Megalo Station's second jump needs 172): a converted course's mod.ini says
 * with jump_length = <percent> how much farther a full jump goes there; the next weaker one gets half of that. */
enum { JUMP_FORWARD = 0x819C58E0, JUMP_ROW = 0x20 };
int mods_stage_text(int n, const char* key, char* out, size_t size);
int mods_course_now(void);               /* mods.c: a course of the Zero Gravity menu lies over track 1 */
/* The ramp jump's numbers: five strengths of eight each (speed, its change a step, the speed from the highest point on, its
 * change, lift, gravity, gravity from the highest point on, steps). Riders has one table for every ramp of the game; Zero
 * Gravity one for each ramp: a converted stage brings them (mod.ini jumps; tools/zg_build_track.py ramp_jumps). The racers take
 * their steps one after another, so the table of the ramp a racer is on, or jumped off, is put there before his step. */
enum { JUMP_ALL = 40, RAMPS = 32 };
typedef struct { float at[3], half[3]; uint32_t row[JUMP_ALL]; } Ramp;
static Ramp g_ramp[RAMPS];
static uint32_t g_jump_own[JUMP_ALL];
static int g_jump_have, g_ramps, g_jump_now;     /* g_jump_now: whose table is there, 0 = the game's own, n = ramp n - 1's */
static int g_on_ramp[8];
int mods_stage_file(int n, const char* key, char* out, size_t size);
static void jumps_go(int which) {
    if (!g_jump_have || which == g_jump_now) return;
    static int full = -1;
    if (full < 0) full = getenv("SR_FULLJUMP") != NULL;          /* tests: every ramp jump is the strongest one */
    g_jump_now = which;
    const uint32_t* w = which ? g_ramp[which - 1].row : g_jump_own;
    for (uint32_t i = 0; i < JUMP_ALL; i++) st32(JUMP_FORWARD + 4 * i, w[full ? 32u + i % 8u : i]);
}
static void stage_jumps(void) {
    static int stage = -1;
    if (ld32(JUMP_FORWARD + 4 * JUMP_ROW + 0x10) != 0x3FD55555u && !g_jump_have) return;   /* the module is not there yet */
    if (!g_jump_have) {
        for (uint32_t i = 0; i < JUMP_ALL; i++) g_jump_own[i] = ld32(JUMP_FORWARD + 4 * i);
        g_jump_have = 1;
        if (getenv("SR_FULLJUMP")) { g_jump_now = -1; jumps_go(0); }
    }
    const int s = ld8(0x81A16CABu), which = s | mods_course_now() << 8;
    if (which == stage) return;
    stage = which;
    jumps_go(0);
    g_ramps = 0;
    memset(g_on_ramp, 0, sizeof g_on_ramp);
    char path[1024];
    FILE* f = mods_stage_file(s, "jumps", path, sizeof path) ? fopen(path, "r") : NULL;
    if (!f) return;
    for (; g_ramps < RAMPS; g_ramps++) {
        Ramp* r = &g_ramp[g_ramps];
        int ok = fscanf(f, "%f %f %f %f %f %f", r->at, r->at + 1, r->at + 2, r->half, r->half + 1, r->half + 2) == 6;
        for (int i = 0; ok && i < JUMP_ALL; i++) {
            float v;
            ok = fscanf(f, "%f", &v) == 1 && isfinite(v);
            if (i % 8 == 7) r->row[i] = (uint32_t)v;
            else memcpy(&r->row[i], &v, 4);
        }
        if (!ok) break;
    }
    fclose(f);
    rt_log("[stage] track %d: %d ramps with jumps of their own", s, g_ramps);
}
static void jumps_for(uint32_t r) {              /* before his state's own work, where a jump begins and goes on */
    const uint32_t k = (r - RACER(0)) / 0x1080u;
    if (!g_ramps || k >= 8) return;
    const uint32_t state = ld8(r + 0x1034);
    if (state < 8 || state > 10) {                               /* not in a ramp's jump: the ramp he is on, or was just now */
        const float p[3] = {guest_f32(r + 0x1E4), guest_f32(r + 0x1E8), guest_f32(r + 0x1EC)};
        float near = 12.0f;
        int is = 0;
        for (int q = 0; q < g_ramps; q++) {
            float far = 0;
            for (int j = 0; j < 3; j++) { const float d = fabsf(p[j] - g_ramp[q].at[j]) - g_ramp[q].half[j]; if (d > far) far = d; }
            if (far < near) { near = far; is = q + 1; }
        }
        g_on_ramp[k] = is;
    }
    jumps_go(g_on_ramp[k]);
}

/* The course map's frame: the game has one per track (28 bytes: A, B, C, D, width, height, 0; a place is drawn at
 * ((A - x) * 128 / B, (C - z) * 256 / D)); a stage of a mod brings its own (mod.ini map_frame = A B C D). */
enum { MAP_FRAMES = 0x819C2904, MAP_FRAME = 28 };
static int g_converted;                  /* the running stage came from tools/zg_build_track.py */
static void stage_map(void) {
    static uint32_t own[4];
    static int changed;                  /* the track whose entry is the mod's now */
    static int stage = -1;
    const int s = ld8(0x81A16CABu), which = s | mods_course_now() << 8;
    if (which == stage || ld32(MAP_FRAMES + 16) != 128u) return;
    stage = which;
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
    const int s = ld8(0x81A16CABu), which = s | mods_course_now() << 8;
    if (which == stage || ld32(MAP_FRAMES + 16) != 128u) return;
    stage = which;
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
    DIVE_MARK = 0x44495645,             /* 'DIVE': +0x24 = 2 a path of the stage for the Gravity Dive, 1 a side way of the course */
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

/* The race's own scene lines everybody up 43 before the start line, whatever the stage's start places are. A converted stage has
 * Zero Gravity's grid (mod.ini grid = x y z of eight): there they stand, from the first step they wait. */
static void on_the_grid(uint32_t racer) {
    static float grid[24];
    static int stage = -1, have;
    static uint32_t since[8];
    const uint32_t i = (racer - RACER(0)) / 0x1080u, now = ld32(SCENE_STEP);
    const int which = ld8(0x81A16CABu) | mods_course_now() << 8;
    if (i > 7) return;
    if (ld8(racer + 0x1034) != 1 || !g_converted || now < since[i]) since[i] = 0;
    if (ld8(racer + 0x1034) != 1 || !g_converted || since[i]) return;
    if (which != stage) {
        char v[256];
        stage = which;
        have = mods_stage_text(which & 255, "grid", v, sizeof v) != 0;
        const char* p = v;
        for (int k = 0; k < 24 && have; k++) { char* e; grid[k] = strtof(p, &e); have = e != p; p = e; }
        if (have) rt_log("[stage] its own start grid");
    }
    since[i] = now ? now : 1u;
    if (have) put(racer, grid[3 * i], grid[3 * i + 1], grid[3 * i + 2]);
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

/* The course line as a ride of its own (gravity.c's Gravity Dive): from the point just ahead of him to the start line. */
int extra_stages_converted(void) { return g_converted; }
static uint32_t course_line(uint32_t* paths, uint32_t* number) {
    *paths = ld32(OBJECT_PATHS);
    if (!g_converted || *paths < 0x80000000u || *paths >= 0x81800000u || ld32(*paths) != 0x01024743u) return 0;
    const uint32_t count = ld32(*paths + 8), p = count && count <= 64u ? ld32(*paths + 8 + 4 * count) : 0;
    *number = count - 1;
    return p < 0x80000000u || p >= 0x81800000u || ld32(p + 0x20) != LINE_MARK ? 0 : p;
}
static uint32_t start_ride(Cpu* c, uint32_t racer, uint32_t paths, uint32_t number, uint32_t pts, uint32_t from);
static uint32_t g_fell[8];
int stage_flying(uint32_t racer) { const uint32_t i = (racer - RACER(0)) / 0x1080u; return i < 8 && g_wall_work[i] != 0; }
void stage_fly_end(uint32_t racer) {
    const uint32_t i = (racer - RACER(0)) / 0x1080u;
    if (ld8(racer + 0x1032) == 2) st16(racer + 0x624u, 3);       /* the way is over: the ride lets him go by itself */
    if (i < 8) g_fell[i] = ld32(SCENE_STEP);                     /* above a ride's empty middle: that ride takes him up */
}
void stage_fly_speed(uint32_t racer, float kmh) {
    const uint32_t i = (racer - RACER(0)) / 0x1080u;
    if (i < 8 && g_wall_work[i]) g_wall_speed[i] = (g_wall_speed[i] < 0 ? -kmh : kmh) / 216.0f;
}
/* gravity_wall.c: over a gap, from a point of a ride, at a speed */
uint32_t stage_ride_from(Cpu* c, uint32_t racer, uint32_t number, uint32_t from, float kmh) {
    const uint32_t paths = ld32(OBJECT_PATHS), who = (racer - RACER(0)) / 0x1080u;
    g_wall_work[who] = start_ride(c, racer, paths, number, ld32(ld32(paths + 12 + 4 * number) + 4), from);
    g_wall_speed[who] = -kmh / 216.0f;                           /* below 0: not begun */
    return g_wall_work[who];
}
/* The way a Gravity Dive takes from here: a path the stage has for it, when he is close enough to one of its pieces (each says how
 * close) and looks along it; or the nearest road of the course. [read from Zero Gravity's program, 2026-12-28] */
static uint32_t dive_way(uint32_t racer, uint32_t* number, uint32_t* from, int own_only) {
    uint32_t paths, line;
    if (!course_line(&paths, &line)) return 0;
    const float me[3] = {guest_f32(racer + 0x1E4), guest_f32(racer + 0x1E8), guest_f32(racer + 0x1EC)}, yaw = guest_f32(racer + 0x1F4);
    float near = 1e9f, road = 60.0f * 60.0f;
    uint32_t own = 0, any = 0, own_at = 0, any_at = 0;
    for (uint32_t i = 0; i <= line; i++) {
        const uint32_t p = ld32(paths + 12 + 4 * i), mark = p >= 0x80000000u && p < 0x81800000u ? ld32(p + 0x20) : 0;
        if (mark != LINE_MARK && mark != DIVE_MARK) continue;
        const int its = mark == DIVE_MARK && ld32(p + 0x24) == 2u;
        const uint32_t segs = ld32(p), pts = ld32(p + 4), n = ld16(p + 0x1C);
        if (!its && own_only) continue;
        for (uint32_t k = 0; k + 1 < n; k++) {
            float a[3], ab[3], am[3], t = 0, l = 0, d = 0;
            for (uint32_t j = 0; j < 3; j++) { a[j] = guest_f32(pts + 12 * k + 4 * j); ab[j] = guest_f32(pts + 12 * k + 12 + 4 * j) - a[j]; am[j] = me[j] - a[j]; }
            for (int j = 0; j < 3; j++) { t += ab[j] * am[j]; l += ab[j] * ab[j]; }
            t = l > 0 ? t / l : 0;
            if (its && (t < 0 || t > 1.0f || ab[0] * sinf(yaw) + ab[2] * cosf(yaw) < 0)) continue;
            t = t < 0 ? 0 : t > 1.0f ? 1.0f : t;
            for (int j = 0; j < 3; j++) { const float v = am[j] - ab[j] * t; d += v * v * (!its && j == 1 ? 2.0f : 1.0f); }  /* the road he is on, not one above it */
            const float wide = its ? guest_f32(segs + 28 * k + 24) : 0;
            if (its && d <= wide * wide && d < near && k + 3 < n) { near = d; own = i + 1; own_at = k + 1; }
            if (!its && d < road && k + (i == line ? 6 : 3) < n) { road = d; any = i + 1; any_at = k + 1; }
        }
    }
    *number = (own ? own : any) - 1;
    *from = own ? own_at : any_at;
    return own ? 2 : any ? 1 : 0;
}
static uint32_t g_dive_on[8];                                    /* 2: on one of the stage's own paths */
int stage_fly(Cpu* c, uint32_t racer, float kmh) {
    uint32_t number, from;
    const uint32_t i = (racer - RACER(0)) / 0x1080u, is = i > 7 ? 0 : dive_way(racer, &number, &from, 0);
    if (!is) return 0;
    const uint32_t paths = ld32(OBJECT_PATHS);
    g_dive_on[i] = is;
    g_wall_work[i] = start_ride(c, racer, paths, number, ld32(ld32(paths + 12 + 4 * number) + 4), from);
    g_wall_speed[i] = -kmh / 216.0f;                             /* below 0: not begun */
    rt_log("[gravity] racer %u's dive follows %s (%u) from point %u", i + 1, is == 2 ? "a path of the stage" : "the course", number, from);
    return 1;
}
/* On the way: is one of the stage's own paths beside him now? He goes over to it. */
int stage_fly_better(uint32_t racer) {
    uint32_t number, from;
    const uint32_t i = (racer - RACER(0)) / 0x1080u;
    return i < 8 && g_wall_work[i] && g_dive_on[i] == 1 && dive_way(racer, &number, &from, 1) == 2;
}

/* A racer who fell off a ride half way (or was put back there) has no road below: the ride takes him up again where he is.
 * The point of the ride to go on from, or 0. */
static uint32_t ride_again(uint32_t racer, uint32_t path, float x, float y, float z) {
    const uint32_t i = (racer - RACER(0)) / 0x1080u, now = ld32(SCENE_STEP), state = ld8(racer + 0x1034);
    if (i > 7) return 0;
    if (state == 3 || g_fell[i] > now) g_fell[i] = now;
    if (state != 7 || !g_fell[i] || now - g_fell[i] > 150u) return 0;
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

/* ---- What is moved as a whole (table 'ACTR' behind the 'LINE' path, zg_build_track.py actor_table): signs, barriers and pots
 * that fly away when somebody drives into them, and what carries a racer along a route (a taxi, a canoe, a hook): the ride
 * takes the racer, the thing goes with him. All of them are joints of one map model with a motion file of six values each. */
enum { ACTORS = 128, KNOCK = 1, CARRY = 2, TRUCK = 3 };
static uint8_t g_carried[8];             /* the thing that carries a racer + 1 */
static void actor_put(uint32_t at, const float p[3], const float turn[3]) {
    for (uint32_t k = 0; k < 6; k++) {
        union { float f; uint32_t u; } v;
        if (k < 3) v.f = p[k];
        else v.u = (uint32_t)(int32_t)(turn[k - 3] * 32768.0f / 3.14159265f);
        st32(at + 16 * k, v.u);
        st32(at + 16 * k + 8, v.u);
    }
}
/* state: 0 stands, 1 flies away, 2 gone, 3 floats (a racer's gravity move has it), 4 drives in a convoy, 5 a racer clings to it
 * What floats belongs to one racer and goes with him [read from Zero Gravity's program, 2026-12-28]: his turn lifts it by 6 to 16
 * within 60 steps, then it goes along at half his speed; letting go throws it the way he looks, up to 200 km/h by how long he held.
 * His dive lifts it a little, then draws it within 40 steps to a place 50 in front of him, where it flies ahead at 60 km/h. */
static struct {
    float p[3], v[3], turn[3], spin[3], dist;
    uint32_t since, straight;                /* straight: steps it flies on before it falls */
    uint8_t state, knock, owner, dive, phase, convoy;   /* phase: 0 lifted, 1 kept or drawn, 2 ahead of a diver */
} now[ACTORS];
enum { STANDS, THROWN, GONE, FLOATS, DRIVES, HELD };
static float chance(uint32_t i, uint32_t k) { return (float)((i * 2654435761u + k * 40503u + ld32(SCENE_STEP) * 7919u) >> 16 & 1023u) / 1023.0f; }
static void spins(uint32_t i, float degrees) {
    for (uint32_t k = 0; k < 3; k++) now[i].spin[k] = (1.0f - 2.0f * chance(i, 11u + k)) * degrees * 3.14159265f / 180.0f;
}
static void thrown(uint32_t i, float x, float y, float z, uint32_t straight) {
    now[i].state = THROWN;
    now[i].since = ld32(SCENE_STEP);
    now[i].straight = straight;
    now[i].v[0] = x; now[i].v[1] = y; now[i].v[2] = z;
}
#define GRAVITY_REACH 42.4f                  /* the ball round a racer that takes hold of things: 30 x 1.414, for both moves */
static struct { uint32_t count, at, points, first; float speed, wait, length; uint32_t lift, began; float off; uint8_t state; } g_convoy[9];   /* from 1; state 1 drives, 2 taken apart; lift: racers get on (the number of its LIFT path) */
static uint8_t g_on[8];                      /* the truck a racer rides on + 1 */
static void on_route(uint32_t c, float d, float p[3], float* yaw) {
    const uint32_t q = g_convoy[c].at + 40u;
    for (uint32_t k = 0; k + 1 < g_convoy[c].points; k++) {
        float a[3], b[3], l = 0;
        for (uint32_t j = 0; j < 3; j++) { a[j] = guest_f32(q + 12 * k + 4 * j); b[j] = guest_f32(q + 12 * k + 12 + 4 * j) - a[j]; l += b[j] * b[j]; }
        l = sqrtf(l) + 0.001f;
        if (d <= l || k + 2 == g_convoy[c].points) {
            const float f = d / l;
            for (uint32_t j = 0; j < 3; j++) p[j] = a[j] + b[j] * f;
            p[1] += 2.6f;
            *yaw = atan2f(b[0], b[2]);
            return;
        }
        d -= l;
    }
}
/* where a point is in the box of a convoy's place: 1 = its whole width, height, length */
static void in_box(uint32_t c, const float p[3], float ahead, float to[3]) {
    const uint32_t e = g_convoy[c].at;
    const float yaw = guest_f32(e + 28) * 3.14159265f / 180.0f, sn = sinf(yaw), cs = cosf(yaw);
    const float x = p[0] - guest_f32(e + 4) - sn * ahead, y = p[1] - guest_f32(e + 8), z = p[2] - guest_f32(e + 12) - cs * ahead;
    to[0] = (x * cs - z * sn) / guest_f32(e + 16);
    to[1] = y / guest_f32(e + 20);
    to[2] = (x * sn + z * cs) / guest_f32(e + 24);
}
/* A racer's gravity move takes hold of what is near him, once a step while it lasts. A convoy is taken apart as a whole: what is
 * within its place floats, the rest is gone. */
int stage_float(uint32_t racer, int dive) {
    const uint32_t s = (racer - RACER(0)) / 0x1080u, step = ld32(SCENE_STEP);
    const float me[3] = {guest_f32(racer + 0x1E4), guest_f32(racer + 0x1E8), guest_f32(racer + 0x1EC)};
    int n = 0;
    for (uint32_t c = 1; c < 9 && s < 8; c++) {
        float b[3];
        if (g_convoy[c].state != 1 || g_convoy[c].lift) continue;
        in_box(c, me, 0, b);
        if (b[0] * b[0] >= 0.75f || fabsf(b[1]) >= 1.3f || b[2] * b[2] >= 0.75f) continue;      /* his feet; the road is just below the box */
        g_convoy[c].state = 2;
        int took = 0;
        for (uint32_t i = 0; i < ACTORS; i++) {
            if (now[i].convoy != c || now[i].state != DRIVES) continue;
            in_box(c, now[i].p, 0, b);
            const int in = b[0] * b[0] < 0.75f && b[1] * b[1] < 1.0f && b[2] * b[2] < 0.75f;
            now[i].state = in ? FLOATS : GONE;
            if (!in) { now[i].p[1] = -9000.0f; continue; }
            now[i].since = step; now[i].phase = 0; now[i].owner = (uint8_t)s; now[i].dive = (uint8_t)dive;
            now[i].v[1] = dive ? (7.0f + 6.0f * chance(i, 1)) / 90.0f : (6.0f + 10.0f * chance(i, 1)) / 60.0f;
            now[i].v[0] = now[i].v[2] = 0;
            spins(i, 1.0f);
            took++;
        }
        rt_log("[stage] step %u: racer %u's %s takes convoy %u apart, %d trucks float", step, s, dive ? "dive" : "turn", c, took);
        n += took;
    }
    for (uint32_t i = 0; i < ACTORS && s < 8; i++) {
        if (!now[i].knock || now[i].state != STANDS) continue;
        const float dx = now[i].p[0] - me[0], dy = now[i].p[1] - me[1], dz = now[i].p[2] - me[2];
        if (dx * dx + dy * dy + dz * dz > GRAVITY_REACH * GRAVITY_REACH) continue;
        now[i].state = FLOATS;
        now[i].since = step; now[i].phase = 0; now[i].owner = (uint8_t)s; now[i].dive = (uint8_t)dive;
        now[i].v[1] = dive ? (7.0f + 6.0f * chance(i, 1)) / 90.0f : (6.0f + 10.0f * chance(i, 1)) / 60.0f;
        now[i].v[0] = now[i].v[2] = 0;
        spins(i, 1.0f);
        n++;
    }
    return n;
}
/* What a diving racer runs into: its number + 1; *clings: it is big enough to be ridden along (a truck), else it has burst away. */
int stage_burst(float x, float y, float z, float vx, float vz, int* clings) {
    *clings = 0;
    for (uint32_t i = 0; i < ACTORS; i++) {
        const int truck = now[i].convoy != 0;
        if (truck && g_convoy[now[i].convoy].lift) continue;
        if ((!now[i].knock && !truck) || (now[i].state != STANDS && now[i].state != FLOATS && now[i].state != DRIVES)) continue;
        const float dx = now[i].p[0] - x, dy = now[i].p[1] - y, dz = now[i].p[2] - z, reach = truck ? 9.0f : 6.5f;
        const float sn = sinf(now[i].turn[1]), cs = cosf(now[i].turn[1]), along = truck ? dx * sn + dz * cs : 0;     /* a truck is long */
        const float in = fmaxf(-11.0f, fminf(11.0f, along)), ax = dx - sn * in * (float)truck, az = dz - cs * in * (float)truck;
        if (ax * ax + az * az > reach * reach || dy < -9.0f || dy > 10.0f) continue;
        if (truck) {
            const float own = now[i].state == DRIVES ? g_convoy[now[i].convoy].speed : 0.2778f;
            *clings = 1;
            now[i].state = HELD;
            now[i].since = ld32(SCENE_STEP);
            const float go = sqrtf(vx * vx + vz * vz) + 0.001f;
            now[i].spin[1] = atan2f(vx, vz);                              /* his way */
            now[i].v[0] = vx / go * fminf(own, 0.5f); now[i].v[1] = 0; now[i].v[2] = vz / go * fminf(own, 0.5f);
        }
        else thrown(i, vx * 1.5f + ((i & 1) ? 0.5f : -0.5f), 0.5f, vz * 1.5f + ((i & 2) ? 0.5f : -0.5f), 0);
        return (int)i + 1;
    }
    return 0;
}
/* the truck a racer clings to: where it is, which way it looks */
int stage_truck(int number, float p[3], float* yaw) {
    if (number < 1 || number > ACTORS || now[number - 1].state != HELD) return 0;
    memcpy(p, now[number - 1].p, sizeof now[0].p);
    *yaw = now[number - 1].spin[1];
    return 1;
}
void stage_truck_to(int number, const float p[3]) {
    if (number < 1 || number > ACTORS || now[number - 1].state != HELD) return;
    for (int k = 0; k < 3; k++) now[number - 1].p[k] += (p[k] - now[number - 1].p[k]) * 0.45f;
}
void stage_truck_go(int number, float vx, float vz) {
    if (number < 1 || number > ACTORS || now[number - 1].state != HELD) return;
    spins((uint32_t)number - 1u, 10.0f);
    thrown((uint32_t)number - 1u, vx, 0.12f, vz, 0);
}
/* The move is over: letting go of a turn throws all he holds the way he looks (speed in km/h; 0 = it just falls). */
int stage_throw(uint32_t racer, float yaw, float tip, float kmh) {
    const uint32_t s = (racer - RACER(0)) / 0x1080u;
    int n = 0;
    for (uint32_t i = 0; i < ACTORS; i++) {
        if (now[i].state != FLOATS || now[i].owner != s) continue;
        const float v = kmh / 216.0f;
        if (v > 0) spins(i, 10.0f);
        thrown(i, sinf(yaw) * cosf(tip) * v, sinf(tip) * v, cosf(yaw) * cosf(tip) * v, v > 0 ? 60u + (uint32_t)(30.0f * chance(i, 5)) : 0);
        n++;
    }
    if (n) rt_log("[stage] step %u: racer %u lets go of %d things at %.0f km/h", ld32(SCENE_STEP), s, n, kmh);
    return n;
}
/* Zero Gravity's convoys (object 0x2BC0): the trucks stand hidden on the first part of their route, one 26 behind the other. A racer who
 * comes by the place in front starts them: at 350 km/h, slower from a third of the way on (1 % a step, to 80 km/h) so that he
 * meets them, fast again at the end. Not again for 300 steps. In the file: how many; place and size of the box; its angle; how
 * far in front of it a racer starts them; the route. */
static void convoys(uint32_t table, uint32_t things, int fresh, uint32_t racers) {
    uint32_t at = table + 8 + 48 * things;
    if (at >= 0x817FFF00u || ld32(at) != 0x434F4E56u) return;                                      /* 'CONV' */
    const uint32_t n = ld32(at + 4);
    at += 8;
    for (uint32_t c = 1; c <= n && c < 9; c++) {
        const uint32_t points = ld32(at + 36u);
        if (fresh) {
            memset(&g_convoy[c], 0, sizeof g_convoy[c]);
            g_convoy[c].count = ld32(at) & 0xFFFFu;
            g_convoy[c].lift = ld32(at) >> 16;
            g_convoy[c].points = points;
            g_convoy[c].at = at;
            for (uint32_t k = 0; k + 1 < points; k++) {
                float l = 0;
                for (uint32_t j = 0; j < 3; j++) { const float d = guest_f32(at + 52u + 12 * k + 4 * j) - guest_f32(at + 40u + 12 * k + 4 * j); l += d * d; }
                g_convoy[c].length += sqrtf(l);
            }
        }
        at += 40u + 12u * points;
        if (g_convoy[c].wait > 0) g_convoy[c].wait -= 1.0f;
        uint32_t last = ACTORS;
        int left = 0;
        for (uint32_t i = 0; i < things && i < ACTORS; i++) {
            if (now[i].convoy != c) continue;
            if (now[i].state != GONE) left++;
            if (last == ACTORS || now[i].dist > now[last].dist) last = i;
        }
        if (last == ACTORS) continue;
        if (!left && g_convoy[c].state) g_convoy[c].state = 0;
        for (uint32_t k = 0; k < racers && k < 8 && !g_convoy[c].state && g_convoy[c].wait <= 0; k++) {
            const uint32_t r = RACER(k);
            const float p[3] = {guest_f32(r + 0x1E4), guest_f32(r + 0x1E8), guest_f32(r + 0x1EC)};
            float b[3];
            const uint32_t lift = g_convoy[c].lift;
            in_box(c, p, lift ? 0.0f : guest_f32(g_convoy[c].at + 32u), b);
            if (lift ? ld8(r + 0xBC) && !getenv("SR_LIFTAI") : 0) continue;                      /* for players only */
            if (fabsf(b[0]) > (lift ? 0.5f : 1.0f) || fabsf(b[1]) > 1.5f || fabsf(b[2] * guest_f32(g_convoy[c].at + 24u)) > (lift ? 12.0f : 4.0f)) continue;
            g_convoy[c].state = 1;
            for (uint32_t q = 1; q < 9; q++) if (q == c || (lift && g_convoy[q].lift == lift)) g_convoy[q].wait = 300.0f;    /* the next group: later */
            g_convoy[c].speed = lift ? 0.11574f : 1.6204f;
            g_convoy[c].began = ld32(SCENE_STEP);
            uint32_t number = 0;
            for (uint32_t i = 0; i < things && i < ACTORS; i++)
                if (now[i].convoy == c) { now[i].state = DRIVES; now[i].dist = 26.0f * (float)number++; for (int j = 0; j < 3; j++) now[i].turn[j] = 0; }
            rt_log("[stage] step %u: racer %u starts convoy %u, %u trucks", ld32(SCENE_STEP), k, c, number);
        }
        if (g_convoy[c].state != 1) continue;
        const float far = now[last].dist / g_convoy[c].length;
        if (g_convoy[c].lift) g_convoy[c].speed = (float)(ld32(SCENE_STEP) - g_convoy[c].began) < guest_f32(g_convoy[c].at + 32u) ? 0.11574f : 1.3889f;
        else if (far > 0.9f) g_convoy[c].speed = fminf(1.6204f, g_convoy[c].speed * 1.01f);
        else if (far > 0.35f) g_convoy[c].speed = fmaxf(0.37037f, g_convoy[c].speed * 0.99f);
        for (uint32_t i = 0; i < things && i < ACTORS; i++) {
            if (now[i].convoy != c || now[i].state != DRIVES) continue;
            now[i].dist += g_convoy[c].speed;
            if (now[i].dist >= g_convoy[c].length) { now[i].state = GONE; now[i].p[1] = -9000.0f; continue; }
            float yaw = 0;
            on_route(c, now[i].dist, now[i].p, &yaw);
            float by = yaw - now[i].turn[1];
            while (by > 3.14159f) by -= 6.28318f;
            while (by < -3.14159f) by += 6.28318f;
            now[i].turn[1] += fabsf(by) > 1.5f ? by : by * 0.1f;
        }
    }
}
void f_8188D8DC(Cpu* c);                     /* a push on a racer: r3 racer + 0x5B8, r4 where to in his own frame, f1, f2 */
void f_8188D838(Cpu* c);                     /* the animation of a bump: r3 racer, r4 animation, r5 flags, f1 */
void f_8188D79C(Cpu* c);                     /* its sound: r3 */
int gravity_busy(uint32_t racer);            /* gravity.c */
void gravity_points(uint32_t racer, float n);
void gravity_pose(Cpu* c, uint32_t racer, uint32_t id);
/* a truck in his way [read from Zero Gravity's program, 2026-12-28]: he is pushed off it, staggers, and loses 50 km/h and some more, 40 are left at least */
static void bumped(Cpu* c, uint32_t racer, float dx, float dz) {
    const float yaw = guest_f32(racer + 0x1F4), l = sqrtf(dx * dx + dz * dz) + 0.001f, x = dx / l, z = dz / l;
    const float kmh = guest_f32(racer + 0xAAC) * 216.0f, sn = sinf(yaw), cs = cosf(yaw), front = fabsf(x * sn + z * cs);
    float to = kmh >= 100.0f ? kmh - 50.0f : fminf(kmh, 50.0f);
    to = fmaxf(fminf(kmh, 40.0f), to - 30.0f * front);
    union { float f; uint32_t u; } w = {to / 216.0f};
    st32(racer + 0xAAC, w.u);
    Cpu t = *c;
    t.r[1] -= 0x200u;
    const uint32_t vec = (t.r[1] - 0x40u) & ~15u, k = 0x819C7018u;      /* the numbers of the game's own bump between racers */
    t.r[1] = vec - 0x40u;
    const float own[3] = {x * cs - z * sn, 0, x * sn + z * cs};
    for (uint32_t j = 0; j < 3; j++) { w.f = own[j]; st32(vec + 4 * j, w.u); }
    t.r[3] = racer + 0x5B8u; t.r[4] = vec;
    t.f[1].ps0 = t.f[1].ps1 = ldf32(k + 0x1BCu); t.f[2].ps0 = t.f[2].ps1 = ldf32(k + 0x1C0u);
    f_8188D8DC(&t);
    t.r[3] = racer; t.r[4] = 0x10u; t.r[5] = 0;
    t.f[1].ps0 = t.f[1].ps1 = ldf32(k + 0x19Cu);
    f_8188D838(&t);
    t.r[3] = 0xA9011A00u;
    f_8188D79C(&t);
}
static float route_at(uint32_t c, const float p[3]) {            /* how far along a convoy's route a place is */
    const uint32_t q = g_convoy[c].at + 40u;
    float best = 1e12f, at = 0, sum = 0;
    for (uint32_t k = 0; k + 1 < g_convoy[c].points; k++) {
        float a[3], b[3], l = 0, f = 0, d = 0;
        for (uint32_t j = 0; j < 3; j++) { a[j] = guest_f32(q + 12 * k + 4 * j); b[j] = guest_f32(q + 12 * k + 12 + 4 * j) - a[j]; l += b[j] * b[j]; f += b[j] * (p[j] - a[j]); }
        f = l > 0 ? fmaxf(0, fminf(1.0f, f / l)) : 0;
        for (uint32_t j = 0; j < 3; j++) { const float e = p[j] - a[j] - b[j] * f; d += e * e; }
        l = sqrtf(l);
        if (d < best) { best = d; at = sum + l * f; }
        sum += l;
    }
    return at;
}
static uint32_t start_ride(Cpu* c, uint32_t racer, uint32_t paths, uint32_t number, uint32_t pts, uint32_t from);
/* A racer in mid-air who touches a truck of the fast convoys over the road gets on it; its route takes him along until its end, or
 * until he jumps off (A). */
static int gets_on(Cpu* c, uint32_t racer, uint32_t who, uint32_t i) {
    const uint32_t paths = ld32(OBJECT_PATHS), n = ld32(paths + 8);
    uint32_t left = g_convoy[now[i].convoy].lift;
    for (uint32_t k = 0; k < n && k < 64u; k++) {
        const uint32_t p = ld32(paths + 12 + 4 * k);
        if (p < 0x80000000u || p >= 0x81800000u || ld32(p + 0x20) != 0x4C494654u || --left) continue;     /* 'LIFT' */
        const uint32_t pts = ld32(p + 4), count = ld16(p + 0x1C);
        uint32_t from = 0;
        float near = 1e12f;
        for (uint32_t j = 0; j < count; j++) {
            const float a = guest_f32(pts + 12 * j) - now[i].p[0], b = guest_f32(pts + 12 * j + 8) - now[i].p[2], d = a * a + b * b;
            if (d < near) { near = d; from = j; }
        }
        if (from + 3 >= count || now[i].dist > guest_f32(p + 0x28) - 45.0f) return 0;      /* no road below any more */
        g_wall_work[who] = start_ride(c, racer, paths, k, pts, from);
        g_wall_speed[who] = -g_convoy[now[i].convoy].speed;
        g_on[who] = (uint8_t)(i + 1);
        g_convoy[now[i].convoy].off = guest_f32(p + 0x28);       /* where there is road below for the last time */
        rt_log("[stage] step %u: racer %u gets on truck %u, point %u of %u", ld32(SCENE_STEP), who, i, from, count);
        return 1;
    }
    return 0;
}
static void truck_touch(Cpu* c, uint32_t racer) {
    static uint32_t last[8];
    const uint32_t who = (racer - RACER(0)) / 0x1080u, step = ld32(SCENE_STEP), state = ld8(racer + 0x1034);
    if (who > 7 || !g_converted) return;
    if (step < 30u) { g_on[who] = 0; last[who] = 0; return; }
    if (g_on[who]) {
        const uint32_t i = g_on[who] - 1u, cv = now[i].convoy, pad = ld32(racer);
        static uint8_t held[8];
        const int jump = !ld8(racer + 0xBC) && pad >= 0x80000000u && pad < 0x81800000u && (ld32(pad + 8) & 1u) != 0, press = jump && !held[who];
        held[who] = (uint8_t)jump;
        if (!g_wall_work[who] || now[i].state != DRIVES || !cv || state == 3) {
            rt_log("[stage] step %u: racer %u is off truck %u at %.0f %.0f %.0f", step, who, i, guest_f32(racer + 0x1E4), guest_f32(racer + 0x1E8), guest_f32(racer + 0x1EC));
            if (state != 3 && cv) {                              /* he goes on as fast, and comes down on the road, not beside it */
                union { float f; uint32_t u; } v = {g_convoy[cv].speed};
                st32(racer + 0xAACu, v.u);
                uint32_t paths, number;
                const uint32_t line = course_line(&paths, &number), n = line ? ld16(line + 0x1C) : 0, pts = line ? ld32(line + 4) : 0;
                const float x = guest_f32(racer + 0x1E4), z = guest_f32(racer + 0x1EC), yaw = now[i].turn[1];
                float best = 40.0f;
                for (uint32_t k = 0; k < n; k++) {               /* the point of the course that is as far as he falls ahead */
                    const float a = guest_f32(pts + 12 * k) - x, b = guest_f32(pts + 12 * k + 8) - z, l = sqrtf(a * a + b * b) + 0.01f;
                    if (fabsf(l - 80.0f) >= best || a * sinf(yaw) + b * cosf(yaw) < 0.8f * l) continue;
                    best = fabsf(l - 80.0f);
                    v.f = atan2f(a, b);
                    st32(racer + 0x1F4u, v.u);
                }
            }
            g_on[who] = 0;
            last[who] = step;
            return;
        }
        const float p[3] = {guest_f32(racer + 0x1E4), guest_f32(racer + 0x1E8), guest_f32(racer + 0x1EC)};
        now[i].dist = route_at(cv, p);
        stage_fly_speed(racer, g_convoy[cv].speed * 216.0f);
        gravity_pose(c, racer, 1u);
        if (press || now[i].dist > g_convoy[cv].off - 30.0f) stage_fly_end(racer);
        return;
    }
    if (state < 5u || state > 13u || ld8(racer + 0x1032) || gravity_busy(racer) || (last[who] && step - last[who] < 50u)) return;
    const float x = guest_f32(racer + 0x1E4), y = guest_f32(racer + 0x1E8) + 1.5f, z = guest_f32(racer + 0x1EC), kmh = guest_f32(racer + 0xAAC) * 216.0f;
    for (uint32_t i = 0; i < ACTORS; i++) {
        const int truck = now[i].convoy != 0;
        if (truck ? now[i].state != DRIVES && now[i].state != FLOATS && now[i].state != THROWN : !(now[i].state == THROWN && now[i].straight)) continue;
        if (now[i].state != DRIVES && now[i].owner == who && (now[i].state == FLOATS || step - now[i].since < 40u)) continue;     /* his own */
        const float d[3] = {x - now[i].p[0], y - now[i].p[1] - (truck ? 1.8f : 0), z - now[i].p[2]};
        const float sn = sinf(now[i].turn[1]), cs = cosf(now[i].turn[1]), side = d[0] * cs - d[2] * sn, along = d[0] * sn + d[2] * cs;
        const int lift = truck && g_convoy[now[i].convoy].lift != 0;
        float px = d[0], pz = d[2];
        if (truck && now[i].state == DRIVES) {
            if (fabsf(side) > (lift ? 9.5f : 6.3f) || fabsf(along) > 14.6f || fabsf(d[1]) > (lift ? 10.0f : 5.7f)) continue;     /* a jump off the wall beside them reaches one */
            if (lift) {                                          /* it passes close by the wall he drives on: only in mid-air */
                /* a player who jumps, or falls on it from above */
                if (state >= 6u && (state != 7u || ld8(racer + 0xBC) || d[1] > 1.0f) && gets_on(c, racer, who, i)) return;
                continue;
            }
            if (6.3f - fabsf(side) < 14.6f - fabsf(along)) { const float s = side < 0 ? -1.0f : 1.0f; px = cs * s; pz = -sn * s; }
            else { const float s = along < 0 ? -1.0f : 1.0f; px = sn * s; pz = cs * s; }
        } else if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > (truck ? 81.0f : 20.0f)) continue;
        last[who] = step;
        const float yaw = guest_f32(racer + 0x1F4);
        if ((shoes_obstacle_types(racer, ld32(racer + 0xBD0), 0x818D26FCu) & 4u) && kmh >= 60.0f && now[i].state != DRIVES) {
            thrown(i, sinf(yaw) * kmh / 140.0f, 0.5f, cosf(yaw) * kmh / 140.0f, 0);      /* a Power type smashes it */
            now[i].owner = (uint8_t)who;
            gravity_points(racer, 2.5f);
            rt_log("[stage] step %u: racer %u smashes thing %u", step, who, i);
            return;
        }
        bumped(c, racer, px, pz);
        rt_log("[stage] step %u: racer %u is hit by thing %u (%s): %.0f to %.0f km/h", step, who, i,
               now[i].state == DRIVES ? "driving" : now[i].state == FLOATS ? "floating" : "thrown", kmh, guest_f32(racer + 0xAAC) * 216.0f);
        return;
    }
}

/* it comes to lie level and along a way */
static void lies(uint32_t i, float yaw, float f) {
    float by = yaw - now[i].turn[1];
    while (by > 1.5708f) by -= 3.14159f;
    while (by < -1.5708f) by += 3.14159f;
    now[i].turn[1] += by * f;
    for (int k = 0; k < 3; k += 2) now[i].turn[k] += (6.28318f * floorf(now[i].turn[k] / 6.28318f + 0.5f) - now[i].turn[k]) * f;
}
/* what floats goes with its racer */
int gravity_holds(uint32_t racer, int dive, float* yaw);         /* gravity.c: 1 he gathers himself or turns, 2 he dives, 0 neither */
static void floats(uint32_t i) {
    const uint32_t r = RACER(now[i].owner), t = ld32(SCENE_STEP) - now[i].since;
    float yaw = 0, to[3];
    const int holds = gravity_holds(r, now[i].dive, &yaw);
    if (!holds) { thrown(i, 0, 0, 0, 0); return; }
    const float speed = guest_f32(r + 0xAAC);
    if (!now[i].dive) {
        if (!now[i].phase && t >= 60u) { now[i].phase = 1; now[i].v[1] = 0; }
        if (now[i].phase) { now[i].v[0] = sinf(yaw) * speed * 0.5f; now[i].v[2] = cosf(yaw) * speed * 0.5f; }
    } else if (holds == 2) {
        if (!now[i].phase) { now[i].phase = 1; now[i].since = ld32(SCENE_STEP); return; }
        if (now[i].convoy) { lies(i, yaw, 0.05f); memset(now[i].spin, 0, sizeof now[i].spin); }
        const float left = 40.0f - (float)t;
        const float d[3] = {now[i].p[0] - guest_f32(r + 0x1E4), now[i].p[1] - guest_f32(r + 0x1E8), now[i].p[2] - guest_f32(r + 0x1EC)};
        const float ahead = d[0] * sinf(yaw) + d[2] * cosf(yaw), far = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (now[i].phase == 1 && left > 0) {
            float far_off = 50.0f;                                 /* the next one behind it: here they do not push each other apart */
            for (uint32_t k = 0; k < i; k++) if (now[k].state == FLOATS && now[k].owner == now[i].owner && now[k].convoy) far_off += 30.0f;
            const float want[3] = {guest_f32(r + 0x1E4) + sinf(yaw) * far_off, guest_f32(r + 0x1E8) + 3.0f * chance(i, 4), guest_f32(r + 0x1EC) + cosf(yaw) * far_off};
            for (int k = 0; k < 3; k++) now[i].v[k] = (want[k] - now[i].p[k]) / left;
        } else {
            now[i].phase = 2;
            now[i].v[0] = sinf(yaw) * 0.2778f; now[i].v[1] = ahead > 0 ? fmaxf(-0.25f, fminf(0.25f, -d[1] * 0.06f)) : 0;      /* it stays as high as he flies */ now[i].v[2] = cosf(yaw) * 0.2778f;
            if ((ahead < 0 && far > 900.0f) || far > 100.0f * 100.0f) { thrown(i, now[i].v[0], 0, now[i].v[2], 0); return; }     /* he is past it */
        }
    }
    for (int k = 0; k < 3; k++) { to[k] = now[i].p[k] + now[i].v[k]; now[i].p[k] = to[k]; now[i].turn[k] += now[i].spin[k]; }
}
static void moved_things(void) {
    static uint32_t last_step, last_table;
    const uint32_t paths = ld32(OBJECT_PATHS), step = ld32(SCENE_STEP), racers = ld32(0x8021B8C0u);
    if (!g_converted || paths < 0x80000000u || paths >= 0x81800000u || ld32(paths) != 0x01024743u) return;
    const uint32_t count = ld32(paths + 8), line = count && count <= 64u ? ld32(paths + 8 + 4 * count) : 0;
    if (line < 0x80000000u || line >= 0x81800000u || ld32(line + 0x20) != LINE_MARK || !ld32(line + 0x28)) return;
    const uint32_t table = paths + ld32(line + 0x28);
    if (table >= 0x81800000u || ld32(table) != 0x41435452u) return;                                /* 'ACTR' */
    const int fresh = table != last_table || step < last_step;
    last_table = table;
    last_step = step;
    const uint32_t things = ld32(table + 4);
    if (fresh) { memset(g_carried, 0, sizeof g_carried); memset(now, 0, sizeof now); }
    for (uint32_t i = 0; i < things && i < ACTORS; i++) {
        const uint32_t e = table + 8 + 48 * i, kind = ld32(e), out = paths + ld32(e + 28);
        if (out < 0x80000000u || out >= 0x81800000u) continue;
        const float home[3] = {guest_f32(e + 4), guest_f32(e + 8), guest_f32(e + 12)};
        const float wide = guest_f32(e + 16), high = guest_f32(e + 20);
        if (fresh) {
            memset(&now[i], 0, sizeof now[i]);
            memcpy(now[i].p, home, sizeof home);
            now[i].knock = kind == KNOCK;
            if (kind == TRUCK) { now[i].convoy = (uint8_t)ld32(e + 36); now[i].state = GONE; now[i].dist = 26.0f * (float)ld32(e + 40); }
        }
        if (kind == CARRY) {
            uint32_t r = 0;
            for (uint32_t k = 0; k < 8 && !r; k++) if (g_carried[k] == i + 1) { if (g_wall_work[k]) r = RACER(k); else g_carried[k] = 0; }
            if (r) {
                const float p[3] = {guest_f32(r + 0x1E4), guest_f32(r + 0x1E8) - high, guest_f32(r + 0x1EC)};
                const float dx = p[0] - now[i].p[0], dz = p[2] - now[i].p[2];
                if (dx * dx + dz * dz > 0.01f) now[i].turn[1] = atan2f(dx, dz) - guest_f32(e + 24) * 3.14159265f / 180.0f;
                /* the picture shows him some steps farther than this place: the thing under him has to be there too */
                static float ahead = -1;
                if (ahead < 0) { const char* q = getenv("SR_CARRYLEAD"); ahead = q ? (float)atof(q) : 6.0f; }
                const float way[3] = {dx * dx + dz * dz < 25.0f ? dx : 0, p[1] - now[i].v[1], dx * dx + dz * dz < 25.0f ? dz : 0};
                const float shown[3] = {p[0] + way[0] * ahead, p[1], p[2] + way[2] * ahead};
                memcpy(now[i].p, p, sizeof p);
                now[i].v[1] = p[1];
                now[i].since = step;
                now[i].state = 1;
                actor_put(out, shown, now[i].turn);
                continue;
            } else if (now[i].state && step - now[i].since > 120u) {     /* back to where it waits */
                now[i].state = 0;
                now[i].turn[1] = 0;
                memcpy(now[i].p, home, sizeof home);
            } else continue;
            actor_put(out, now[i].p, now[i].turn);
            continue;
        }
        if (now[i].state == 0) {                                          /* stands there */
            for (uint32_t k = 0; k < racers && k < 8; k++) {
                const uint32_t r = RACER(k);
                const float dx = guest_f32(r + 0x1E4) - home[0], dy = guest_f32(r + 0x1E8) - home[1], dz = guest_f32(r + 0x1EC) - home[2];
                const float speed = guest_f32(r + 0xAAC) * 216.0f;
                if (dx * dx + dz * dz > wide * wide || dy < -3.0f || dy > high + 2.0f || speed < 30.0f || ld8(r + 0x1032)) continue;
                const float yaw = guest_f32(r + 0x1F4), go = (speed / 216.0f) * 1.35f;                /* a step's way, a little faster */
                now[i].state = 1;
                now[i].since = step;
                now[i].v[0] = sinf(yaw) * go;
                now[i].v[1] = 0.45f + 0.35f * go;
                now[i].v[2] = cosf(yaw) * go;
                now[i].straight = 0;
                now[i].spin[0] = (i & 1) ? 0.16f : -0.13f;
                now[i].spin[1] = now[i].spin[0] * 0.6f;
                static int said;
                if (said < 20) { said++; rt_log("[stage] step %u: racer %u knocks thing %u over", step, k, i); }
                break;
            }
            if (!now[i].state && !fresh) continue;
        } else if (now[i].state == THROWN) {
            const uint32_t age = step - now[i].since;
            for (int k = 0; k < 3; k++) { now[i].p[k] += now[i].v[k]; now[i].turn[k] += now[i].spin[k]; }
            if (age >= now[i].straight) now[i].v[1] -= 0.02f;
            if (age > now[i].straight + 110u) { now[i].state = GONE; now[i].p[1] = -9000.0f; }
        } else if (now[i].state == FLOATS) {
            floats(i);
        } else if (now[i].state == DRIVES || now[i].state == HELD) {
            if (now[i].state == HELD) {                                   /* it comes to lie along his way */
                lies(i, now[i].spin[1], 0.35f);
                for (int k = 0; k < 3; k += 2) now[i].p[k] += now[i].v[k];
            }
            if (now[i].state == HELD && step - now[i].since > 600u) thrown(i, 0, 0, 0, 0);
        } else if (kind == TRUCK) {                                       /* on its way again with its convoy */
            if (now[i].p[1] > -8000.0f) now[i].p[1] = -9000.0f;
        } else {                                                          /* gone: there again when nobody can see it */
            if (step - now[i].since < 1500u) continue;
            int seen = 0;
            for (uint32_t k = 0; k < racers && k < 8; k++) {
                const float dx = guest_f32(RACER(k) + 0x1E4) - home[0], dz = guest_f32(RACER(k) + 0x1EC) - home[2];
                if (dx * dx + dz * dz < 250.0f * 250.0f) seen = 1;
            }
            if (seen) continue;
            memset(&now[i], 0, sizeof now[i]);
            memcpy(now[i].p, home, sizeof home);
            now[i].knock = 1;
        }
        actor_put(out, now[i].p, now[i].turn);
    }
    convoys(table, things, fresh, racers);
}

/* once a step for each racer (patches.txt 818160CC) */
/* gives him to the game's ride routine on that path, from its beginning or from a point of it: its work memory */
static uint32_t start_ride(Cpu* c, uint32_t racer, uint32_t paths, uint32_t number, uint32_t pts, uint32_t from) {
    Cpu t = *c;
    t.r[1] -= 0x200u;
    t.r[3] = racer + 0x5ECu; t.r[4] = paths; t.r[5] = number; t.r[6] = 1;
    f_81865FF4(&t);
    if (from) {                                                  /* how far along: a part of the whole, by points */
        const union { float f; uint32_t u; } part = {(float)from / (float)(ld16(ld32(paths + 12 + 4 * number) + 0x1Cu) - 1)};
        st32(racer + 0x5ECu + 0x40u, part.u);
        st16(racer + 0x5ECu + 0x3Au, (uint16_t)from);
        for (uint32_t k = 0; k < 12u; k += 4) st32(racer + 0x5ECu + 0x24u + k, ld32(pts + 12 * from + k));
    }
    t.r[3] = RIDE_TASK; t.r[4] = RIDE_PRIORITY; t.r[5] = 1;
    f_800E2724(&t);
    const uint32_t work = ld32(t.r[3] + 0x10);
    for (uint32_t k = 0; k < 0x18u; k += 4) st32(work + k, 0);
    st32(work, racer);
    st32(work + 0x10, number);
    return work;
}

/* A half-pipe's jump (racer state 11) goes straight on from where it began. Where a lip ends at a hole the converter bends its
 * path (group 0xCB) in over the road: this leads the racer in with it, never out. */
static void pipe_follow(uint32_t racer) {
    const uint32_t paths = ld32(OBJECT_PATHS + 8u);
    if (ld8(racer + 0x1034) != 11u || paths < 0x80000000u || paths >= 0x81800000u || ld32(paths) != 0x01024743u) return;
    const uint32_t n = ld32(paths + 8);
    const float x = guest_f32(racer + 0x1E4), y = guest_f32(racer + 0x1E8), z = guest_f32(racer + 0x1EC);
    float best = 40.0f * 40.0f, in = 0, ux = 0, uz = 0;
    for (uint32_t i = 0; i < n && i < 32u; i++) {
        const uint32_t p = ld32(paths + 12 + 4 * i);
        if (p < 0x80000000u || p >= 0x81800000u || ld32(p + 0x20) != 0x50495045u) return;     /* "PIPE" */
        const uint32_t pts = ld32(p + 4), ups = ld32(p + 8), count = ld16(p + 0x1C);
        for (uint32_t k = 0; k + 1 < count; k++) {
            const float ax = guest_f32(pts + 12 * k), ay = guest_f32(pts + 12 * k + 4), az = guest_f32(pts + 12 * k + 8);
            const float bx = guest_f32(pts + 12 * k + 12) - ax, bz = guest_f32(pts + 12 * k + 20) - az;
            float f = ((x - ax) * bx + (z - az) * bz) / (bx * bx + bz * bz + 0.001f);
            f = f < 0 ? 0 : f > 1 ? 1 : f;
            const float dx = ax + bx * f - x, dz = az + bz * f - z, dy = ay - y;
            if (fabsf(dy) > 60.0f || dx * dx + dz * dz >= best) continue;
            const float vx = guest_f32(ups + 12 * k), vz = guest_f32(ups + 12 * k + 8), len = sqrtf(vx * vx + vz * vz);
            if (len < 0.3f) continue;
            best = dx * dx + dz * dz; ux = vx / len; uz = vz / len; in = dx * ux + dz * uz;
        }
    }
    if (in <= 0.05f) return;
    if (in > 0.6f) in = 0.6f;
    put(racer, x + ux * in, y, z + uz * in);
}

void gravity_step(Cpu* c, uint32_t racer);                       /* gravity.c */
int gravity_holds_wall(uint32_t racer);
void gravity_wall_step(Cpu* c, uint32_t racer);                  /* gravity_wall.c */
int gravity_walks(uint32_t racer);
int gravity_ride_begins(uint32_t racer, uint32_t number);
float gravity_ride_reach(uint32_t racer, uint32_t number);
void gravity_ride_begun(uint32_t racer, uint32_t number, uint32_t from, int over);
void extra_stages_ride(Cpu* c, uint32_t racer) {
    jumps_for(racer);
    if (racer == RACER(0)) { waiting_things(); moved_things(); }
    truck_touch(c, racer);
    on_the_grid(racer);
    test_place(racer);
    free_stuck(racer);
    wall_ride_step(racer);
    pipe_follow(racer);
    gravity_wall_step(c, racer);
    gravity_step(c, racer);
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
        const float reach = tail ? (float)(tail & 0xFFFFu) : gravity_ride_reach(racer, i);
        const uint32_t again = tail ? 0 : ride_again(racer, p, x, y, z);
        if (!again && dx * dx + dy * dy + dz * dz > reach * reach) continue;
        const float bx = guest_f32(pts + 12) - ax, by = guest_f32(pts + 16) - ay, bz = guest_f32(pts + 20) - az;
        if (!tail && !again && dx * bx + dy * by + dz * bz < 0.0f && dx * bx + dz * bz <= 0.5f * sqrtf(bx * bx + bz * bz)) continue;   /* not at the beginning yet, nor below it */
        if (tail & 0x10000u) {
            const float yaw = guest_f32(racer + 0x1F4), len = sqrtf(bx * bx + bz * bz);
            if ((sinf(yaw) * bx + cosf(yaw) * bz) < 0.2f * len || guest_f32(racer + 0xAAC) * 216.0f < 60.0f) continue;
        }
        if ((tail & 0x40000u) && !gravity_holds_wall(racer)) continue;       /* the kerb is a half-pipe: that first */
        if (!again && !gravity_ride_begins(racer, i)) continue;              /* a player drives there himself */
        const uint32_t work = start_ride(c, racer, paths, i, pts, again);
        gravity_ride_begun(racer, i, again, again != 0);
        if (tail >> 16 || (gravity_walks(racer) && ld32(p + 0x2C))) {
            const uint32_t who = (racer - RACER(0)) / 0x1080u;
            float v = guest_f32(racer + 0xAAC) * 216.0f;
            v = v < 160.0f ? 160.0f : v > 220.0f ? 220.0f : v;
            if (tail & 0x20000u) {                     /* a carrier: its own speed; it goes with the first who gets on */
                v = (float)(tail >> 20);
                int taken = 0;
                for (int k = 0; k < 8; k++) taken |= g_carried[k] == (uint8_t)(ld32(p + 0x28) + 1);
                g_carried[who] = taken ? 0 : (uint8_t)(ld32(p + 0x28) + 1);
            }
            g_wall_work[who] = work;
            g_wall_speed[who] = -v / 216.0f;           /* below 0: not begun */
        }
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
