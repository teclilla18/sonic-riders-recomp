/* Zero Gravity's two gravity moves, for players on the stages converted from it only (extra_stages.c; user, 2026-12-27).
 *
 * As that game does them [read from its program, 2026-12-27 and, with its own table of numbers, 12-28; km/h = its speeds x 216,
 * as in Riders; a step = 1/60 s]:
 *   Gravity turn, X: 5 points, or what is left of them. He goes on the way he went, down to 80 km/h within 90 steps, and floats
 *     up a little (12 km/h for 60 steps), while the stick turns where he looks: 1.5 degrees a step at most, coming in slowly
 *     (the cube of the time held, full after a second), and up and down by 1 degree, 80 at most (the stick back is up, as in a
 *     plane; so in a dive). 0.083 points a step. At most 180 steps, without points 100. Letting go:
 *     he shoots off the way he looks, up or down too, from 80 to 162 km/h the longer it was held (all of it after 90 steps), for up to 30 steps.
 *     Let go within 10 steps: nothing. Without points: 80 km/h and no more. In mid-air too: he hangs there, then flies off level.
 *     In mid-air beside a wall to ride on: he lands on the wall, and that gives 30 points.
 *   Gravity Dive, Z: 5 points. For 90 steps he gathers himself: evenly down to 50 km/h, rising 5.8 up from the road, while the
 *     things around float up. Then a dash off 50 km/h by 5 km/h a step up to 200, by 1.7 up to 250, along the course; the stick
 *     steers 0.4 degrees a step, up to 14 off the course's way, and up and down. 0.267 points a step. It ends when the button is
 *     not held or the points are gone.
 *   Things around (extra_stages.c): both moves take hold of what is within 42 of him. His turn carries it along and throws it the way
 *     he looks; his dive draws it in front of him.
 *   Meteor burst: a thing met in a dive throws him on at 300 km/h for 10 steps, then 250 is the most again. Something big (a truck)
 *     he clings to first: he slides along it to its front, faster and faster, about 14 steps, 1, 1.5, then 2 points for each unit he moves.
 *   Points: none at the start; 20 to 60 for a trick by its rank; on a rail 0.10, 0.12, 0.15 and on the course's rides 0.07, 0.15,
 *     0.25 for each unit he moves, the more the more of them follow each other. Not for rings, not by waiting.
 * The stage's music changes with both moves (zg_song.c).
 * Those are its numbers, and ours since 2026-12-31 (user: exactly as the original). They are checked against the original game itself, run in an
 * emulator and logged step by step (.local/zg-ref: scen.py records a case there, SR_GRAVSCEN plays the same case here, cmp.py puts both side by
 * side). Measured there with Sonic on the Blue Star: a turn goes down to 75 km/h, not 80, and rises for 51 steps (2.83).
 *
 * Buttons (user, same day): on these stages Z does nothing else (emerald_form.c) and X does not boost (gravity_pad takes it out
 * of the input). The points are kept here, not in game memory: off in online rooms. SR_GRAVITY=0: off.
 * SR_GRAVTEST=d960+200,l1300+40 (tests): at step 960 player 1 holds Z for 200 steps, at 1300 X with the stick to the left
 * (l, r) for 40; also when the game drives him. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "gx.h"
#include "runtime.h"
#include "settings.h"
#include "voice_bank.h"

static const struct {
    float needs, dive, most;                         /* to begin; a dive's step; how far beside the course, at most */
    float slow, quick, fast, up1, up2, burst;        /* km/h: gathering, where up1 ends, a dive's speed; a burst */
    float lift, veer, veer_most, climb;              /* a gathering step's rise; radians a step off the course's way, at most; up and down a step */
    float turn_slow, turn_fast, turn_rad, tip_rad, tip_most, turn_lift, turn_cost, extra, fall;   /* a turn: km/h it goes down to, km/h it leaves with, ... radians the last push adds */
    uint32_t gather, turn_most, turn_empty, turn_full, turn_least, turn_ease, tip_ease, dash;     /* steps */
    float catch, trick[7], rail[3], ride[3];         /* points */
} k_g = {5.0f, 0.26667f, 13.0f, 50.0f, 200.0f, 250.0f, 5.0f, 1.6667f, 300.0f, 0.064815f, 0.0069813f, 0.2443f, 0.2f,
         75.0f, 162.0f, 0.02618f, 0.017453f, 1.3963f, 0.055556f, 0.083333f, 0.17453f, 0.032667f, 90u, 180u, 100u, 90u, 10u, 60u, 50u, 30u,
         30.0f, {20, 25, 30, 35, 40, 50, 60}, {0.10f, 0.12f, 0.15f}, {0.07f, 0.15f, 0.25f}};

enum { R_POS = 0x1E4, R_YAW = 0x1F4, R_SPEED = 0xAAC, R_STATE = 0x1034, R_RIDE = 0x1032, R_RANK = 0x9FF, R_LAPS = 0x102A, PAD_Z = 0x800 };
#define STEP 0x8021BB64u
typedef struct {
    float fuel, off[3], side, height, low, wide;     /* off: ahead of or behind the line when the dive began, fading */
    int mode, held, spent, fresh, trick, dash, bursts;   /* mode 1 dive (dash: it has gathered itself), 2 turn */
    uint32_t last, since, out, flash, chain, chain_at, rides;
    float from;                          /* km/h when it began */
    float lean, bank, veer;              /* how far he lies, 0-1; the stick, eased; radians off the course's way */
    float out_speed, kmh;                /* kmh: the speed now */
    int cling;                           /* the truck he clings to, 0 none */
    float hug, hug_to, slide, at[3], on[3];      /* how far he is turned over on it, now and at last; ...; where that puts him; where on it he is (1 = its half) */
    uint32_t rush;                       /* steps left of a burst */
    uint32_t ended;                      /* the step a dive ended */
    float rise;                          /* a dive's way up or down, eased */
    float tip, tip_ease;                 /* how far up he looks */
    float drift, aim, ease, used, lift, sink, hang;      /* a turn: the way he goes on; how far off it he looks; ...; steps paid for; off the road; the height he hangs at */
    int empty, air, let_go, grounded, push[4];
    uint32_t go, hit_at, hits, zoom;     /* the step of GO; the last thing hit in a dive and how many in a row; when he shot off */
    int laps;
    uint32_t bump;                       /* the step he last hit a wall in a dive */
    int shot;                            /* the last zoom was a turn's dash */
    uint32_t keep;                       /* the step that dash ended */
    int fly, fseg, fset;                 /* a dive along the stage's own dive line: on; its piece now, -1 none; fp is his place */
    float fp[3], fd[3];                  /* his place and the way he flies (a unit) */
} Grav;
static Grav g_grav[8];
int zg_song_step(int hold, int let_go);  /* zg_song.c */
int zg_song_on(void);
int stage_float(uint32_t racer, int dive);       /* extra_stages.c: the things that stand and drive about */
int stage_burst(float x, float y, float z, float vx, float vz, int* clings);
int stage_truck(int number, float p[3], float* yaw);
void stage_truck_go(int number, float vx, float vz);
void stage_truck_to(int number, const float p[3]);
int stage_throw(uint32_t racer, float yaw, float tip, float kmh);
int gravity_wall_catch(Cpu* c, uint32_t racer);      /* gravity_wall.c */
void gravity_walk_place(uint32_t racer);
int gravity_on_wall_air(uint32_t racer);
float gravity_floor(uint32_t racer, float reach);
int gravity_upright(uint32_t racer);
float gravity_room(uint32_t racer, float reach);
int gravity_open(uint32_t racer, float to_right);

int extra_stages_converted(void);
static const float k_hit[6] = {2.5f, 5.0f, 7.5f, 10.0f, 12.5f, 15.0f};      /* points for what he hits in a dive, one after another */
int stage_fly(Cpu* c, uint32_t racer, float kmh);
void stage_fly_speed(uint32_t racer, float kmh);
void stage_fly_end(uint32_t racer);
int stage_flying(uint32_t racer);
int stage_fly_better(uint32_t racer);
int mods_stage_text(int n, const char* key, char* out, size_t size);
int mods_stage_file(int n, const char* key, char* out, size_t size);
int shoes_race_started(void);
int netplay_in_session(void);
void f_818B6730(Cpu* c);                 /* empties a racer's animation queue (r3) */
void f_818B6704(Cpu* c);                 /* adds: r3 racer, r4 animation, r5 flags, f1 blend, f2 start */
void f_818B6688(Cpu* c);                 /* starts it (r3) */

int rs_racer_row(uint32_t racer);        /* >= 0: on Running Gear */
static float rf(uint32_t a) { return u32_as_f32(ld32(a)); }
static void wf(uint32_t a, float v) { uint32_t w; memcpy(&w, &v, 4); st32(a, w); }
static int on(void) {
    static int v = -1;
    if (v < 0) { const char* e = getenv("SR_GRAVITY"); v = !e || atoi(e) != 0; }
    return v && extra_stages_converted() && !netplay_in_session();
}
static int seat_of(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    return d < 8 * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? (int)(d / GAME_PLAYER_SIZE) : -1;
}

/* shoes_gear.c shoes_lock_pad, for every reading of a controller: X belongs to the gravity turn in these races */
static uint8_t g_x[8];
void gravity_pad(int port, uint16_t* buttons) {
    enum { RAW_X = 0x0400 };
    if (port < 0 || port > 7) return;
    g_x[port] = 0;
    if (!on() || !shoes_race_started()) return;
    g_x[port] = (*buttons & RAW_X) != 0;
    *buttons &= (uint16_t)~RAW_X;
}

/* A half-pipe's kerb under a wall to ride on: X takes a player up the wall, the computer racers always go. */
int gravity_holds_wall(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || ld8(racer + 0xBCu) || !on()) return 1;
    return g_grav[s].held == 2;
}

static float g_test_up;
static int getenv_lean(void) { static int v = -1; if (v < 0) v = getenv("SR_GRAVLEAN") != NULL; return v; }     /* tests: the old way of lying */
/* the tests' hands (u = X with the stick back): 0 = none (-1 = tests, but none now), 1 = Z, 2 = X with *stick = where to */
static int test_hold(uint32_t step, float* stick) {
    static struct { char what; uint32_t from, n; } t[8];
    static int n = -1;
    if (n < 0) {
        const char* e = getenv("SR_GRAVTEST");
        for (n = 0; e && n < 8 && sscanf(e, "%c%u+%u", &t[n].what, &t[n].from, &t[n].n) == 3;) {
            n++;
            e = strchr(e, ',');
            if (e) e++;
        }
    }
    for (int i = 0; i < n; i++)
        if (step - t[i].from < t[i].n) { *stick = t[i].what == 'l' || t[i].what == 'e' ? -1.0f : t[i].what == 'r' || t[i].what == 'g' ? 1.0f : 0.0f; g_test_up = t[i].what == 'u' || t[i].what == 'f' ? 1.0f : 0.0f; return strchr("defg", t[i].what) ? 1 : 2;       /* e, g, f: a dive, steered left, right, up */ }
    return n ? -1 : 0;
}

/* ---- The Gravity Dive's own line. Zero Gravity's stages carry one (group 0x456; tools/zg_build_track.py dive_line, mod.ini diveline):
 * points about 17 above the road, joined by pieces that each have a width. A dive does not follow it like a rail: each step the way
 * he flies turns a little toward the direction of the piece he is beside (3.75 % of what is left, measured on the original, .local/zg-ref),
 * and his place just goes on along that way. So he keeps the height and the side he had, cuts corners, and can fly into a wall. */
int mods_course_now(void);
static struct { int stage, np, ns; float p[400][3]; struct { uint16_t a, b; float wide; } s[440]; } g_line = {-2, 0, 0, {{0}}, {{0}}};
static int dive_line(void) {
    const int s = ld8(0x81A16CABu), which = s | mods_course_now() << 8;
    if (which != g_line.stage) {
        char path[1024], kind;
        g_line.stage = which; g_line.np = g_line.ns = 0;
        FILE* f = mods_stage_file(s, "diveline", path, sizeof path) ? fopen(path, "r") : NULL;
        while (f && fscanf(f, " %c", &kind) == 1) {
            float v[3];
            if (fscanf(f, "%f %f %f", v, v + 1, v + 2) != 3) break;
            if (kind == 'p' && g_line.np < 400) { memcpy(g_line.p[g_line.np++], v, sizeof v); }
            else if (kind == 's' && g_line.ns < 440) { g_line.s[g_line.ns].a = (uint16_t)v[0]; g_line.s[g_line.ns].b = (uint16_t)v[1]; g_line.s[g_line.ns++].wide = v[2]; }
        }
        if (f) fclose(f);
        for (int i = 0; i < g_line.ns; i++) if (g_line.s[i].a >= g_line.np || g_line.s[i].b >= g_line.np) g_line.ns = 0;
        if (g_line.ns) rt_log("[gravity] the stage's dive line: %d points, %d pieces", g_line.np, g_line.ns);
    }
    return g_line.ns;
}
/* how far along piece i the place is (0-1 inside), and how far from it, squared */
static float piece_at(int i, const float p[3], float* far2) {
    const float* a = g_line.p[g_line.s[i].a]; const float* c = g_line.p[g_line.s[i].b];
    float t = 0, l = 0, d = 0;
    for (int k = 0; k < 3; k++) { t += (c[k] - a[k]) * (p[k] - a[k]); l += (c[k] - a[k]) * (c[k] - a[k]); }
    t = l > 0 ? t / l : 0;
    const float u = t < 0 ? 0 : t > 1.0f ? 1.0f : t;
    for (int k = 0; k < 3; k++) { const float v = p[k] - a[k] - (c[k] - a[k]) * u; d += v * v; }
    *far2 = d;
    return t;
}
static void piece_way(int i, float w[3]) {
    const float* a = g_line.p[g_line.s[i].a]; const float* c = g_line.p[g_line.s[i].b];
    float l = 0;
    for (int k = 0; k < 3; k++) { w[k] = c[k] - a[k]; l += w[k] * w[k]; }
    l = sqrtf(l);
    for (int k = 0; k < 3; k++) w[k] = l > 0 ? w[k] / l : 0;
}
/* how far from piece i he is, as a part of its width there (it goes over to the next piece's width along it); 9 = not beside it */
static float piece_off(int i, const float p[3], const float way[3]) {
    float far2, w[3], next = g_line.s[i].wide;
    const float t = piece_at(i, p, &far2);
    piece_way(i, w);
    if (t < 0 || t > 1.0f || w[0] * way[0] + w[2] * way[2] < 0.2f) return 9.0f;
    for (int k = 0; k < g_line.ns; k++) if (g_line.s[k].a == g_line.s[i].b) { next = g_line.s[k].wide; break; }
    const float wide = g_line.s[i].wide + (next - g_line.s[i].wide) * t;
    return wide > 0 ? sqrtf(far2) / wide : 9.0f;
}
/* the piece to fly beside: the one he is nearest to by that measure (as the original picks it: a lower branch takes over from the
 * upper one when he is nearer to it); the one he has stays unless another is clearly nearer */
static int piece_for(const float p[3], const float way[3], int now) {
    int best = now;
    float near = now >= 0 ? piece_off(now, p, way) - 0.03f : 4.0f;
    for (int i = 0; i < g_line.ns; i++) {
        const float off = i == now ? 9.0f : piece_off(i, p, way);
        if (off < near) { near = off; best = i; }
    }
    if (best < 0 || near > 8.0f) {                               /* past the end of his piece and beside none: the nearest that begins there */
        float d = 1e12f;
        for (int i = 0; now >= 0 && i < g_line.ns; i++) {
            float far2;
            if (g_line.s[i].a != g_line.s[now].b) continue;
            piece_at(i, p, &far2);
            if (far2 < d) { d = far2; best = i; }
        }
    }
    return best;
}
/* one step of such a dive: v = units a step, lift = up by itself (gathering), stick = up or down by the stick */
static void fly_step(uint32_t racer, Grav* g, float v, float lift, float stick, int turns) {
    for (int k = 0; k < 3; k++) wf(racer + R_POS + 4u * (uint32_t)k, g->fp[k]);      /* what looks for walls and the road looks from his place */
    wf(racer + R_YAW, atan2f(g->fd[0], g->fd[2]));
    if (turns) {
        g->fseg = piece_for(g->fp, g->fd, g->fseg);
        if (g->fseg >= 0) {
            float w[3], l = 0;
            piece_way(g->fseg, w);
            for (int k = 0; k < 3; k++) { g->fd[k] += (w[k] - g->fd[k]) * 0.0375f; l += g->fd[k] * g->fd[k]; }
            l = sqrtf(l);
            for (int k = 0; k < 3; k++) g->fd[k] = l > 0 ? g->fd[k] / l : w[k];
        }
    }
    const float flat = sqrtf(g->fd[0] * g->fd[0] + g->fd[2] * g->fd[2]);
    float right[3] = {flat > 0 ? -g->fd[2] / flat : -1.0f, 0, flat > 0 ? g->fd[0] / flat : 0};
    const float cv = cosf(g->veer), sv = sinf(g->veer);
    float to[3], lat = 0;
    for (int k = 0; k < 3; k++) to[k] = (g->fd[k] * (k == 1 ? 1.0f : cv) + right[k] * sv * flat) * v;
    for (int k = 0; k < 3; k++) lat += to[k] * right[k];
    if (fabsf(lat) > 0.002f && !gravity_open(racer, lat)) {      /* a wall beside him: he does not go through it, and it costs him speed */
        for (int k = 0; k < 3; k++) to[k] -= right[k] * lat;
        if (fabsf(g->veer) > 0.02f && ld32(STEP) - g->bump > 20u) {     /* measured: 250 -> 170, and he is thrown 30 degrees off it */
            g->kmh *= 0.7f; g->veer = g->veer > 0 ? -0.52f : 0.52f; g->bump = ld32(STEP);
        } else if (fabsf(g->veer) > 0.02f) g->veer *= 0.5f;
    }
    to[1] += lift;
    if (stick > 0 && gravity_room(racer, 3.0f + stick) < 3.0f) stick = 0;    /* a roof */
    to[1] += stick;
    const float floor = gravity_floor(racer, 60.0f);
    for (int k = 0; k < 3; k++) g->fp[k] += to[k];
    if (g->fp[1] < floor) g->fp[1] = floor;                      /* he skims the road */
}

/* SR_GRAVSCEN="z=-221.654,kmh=120.917,x=-48;0:Z;120:Z,100,0;300:-" (tests): one case as it was recorded from the original game. When
 * player 1, on his board, passes that z he is put on that x, looking along +z, at that speed, and the computer lets go of him; from
 * then on the list is his controller (steps after that moment: Z dive, X turn, - nothing; then the stick, -100 to 100, up = forward).
 * Every step is written to the log as "[gs] ...". Returns -2 while there is no such case, else what he holds. */
static struct { int on, live, n; float at_z, kmh, x; uint32_t t0; struct { uint32_t k; int z; float sx, sy; } ev[16]; } g_scen = {-1};
static int scen_hold(uint32_t racer, uint32_t step, float* side, float* up) {
    if (g_scen.on < 0) {
        const char* e = getenv("SR_GRAVSCEN");
        g_scen.on = e && sscanf(e, "z=%f,kmh=%f,x=%f", &g_scen.at_z, &g_scen.kmh, &g_scen.x) == 3;
        for (e = g_scen.on ? strpbrk(e, ";|") : NULL; e && g_scen.n < 16; e = strpbrk(e, ";|")) {
            unsigned k; char what; int sx = 0, sy = 0;
            e++;
            if (sscanf(e, "%u:%c,%d,%d", &k, &what, &sx, &sy) < 2) break;
            g_scen.ev[g_scen.n].k = k; g_scen.ev[g_scen.n].z = what == 'Z' ? 1 : what == 'X' ? 2 : 0;
            g_scen.ev[g_scen.n].sx = (float)sx / 100.0f; g_scen.ev[g_scen.n].sy = (float)sy / 100.0f;
            g_scen.n++;
        }
    }
    if (!g_scen.on) return -2;
    if (!g_scen.live) {
        if (ld8(racer + R_STATE) != 5 || rf(racer + R_POS + 8u) < g_scen.at_z || !shoes_race_started()) return -2;
        g_scen.live = 1; g_scen.t0 = step;
        wf(racer + R_POS, g_scen.x); wf(racer + R_YAW, 0.0f); wf(racer + R_SPEED, g_scen.kmh / 216.0f);
    }
    const uint32_t k = step - g_scen.t0;
    int z = 0;
    st8(racer + 0xBCu, 0);
    *side = *up = 0;
    for (int i = 0; i < g_scen.n; i++) if (k >= g_scen.ev[i].k) { z = g_scen.ev[i].z; *side = g_scen.ev[i].sx; *up = -g_scen.ev[i].sy; }
    return z;
}
static void scen_log(uint32_t racer, uint32_t step, const Grav* g) {
    if (g_scen.on != 1 || !g_scen.live) return;
    rt_log("[gs] k %u st %u kmh %.3f pos %.3f %.3f %.3f yaw %.4f mode %d dash %d aim %.4f tip %.4f lift %.3f height %.3f side %.3f veer %.4f fuel %.3f out %u vy %.4f", step - g_scen.t0,
           ld8(racer + R_STATE), g->mode == 1 ? g->kmh : rf(racer + R_SPEED) * 216.0f, g->mode == 1 && g->fly ? g->fp[0] : rf(racer + R_POS), g->mode == 1 && g->fly ? g->fp[1] : rf(racer + R_POS + 4u),
           g->mode == 1 && g->fly ? g->fp[2] : rf(racer + R_POS + 8u), g->mode == 1 && g->fly ? atan2f(g->fd[0], g->fd[2]) : rf(racer + R_YAW), g->mode, g->dash, g->aim,
           g->tip, g->lift, g->height, g->side, g->veer, g->fuel, g->out, rf(racer + 0xAA4u));
}

static void animation(Cpu* c, uint32_t racer, uint32_t id) {   /* as shoes_gear.c charge_spin_anim */
    const double k = (double)ldf32(0x819C5690u), ride = (double)ldf32(0x819C569Cu);
    Cpu t = *c;
    t.r[1] -= 0x200u;
    t.r[3] = racer;
    f_818B6730(&t);
    t.r[3] = racer; t.r[4] = id; t.r[5] = id == 1u ? 0u : 8u;
    t.f[1].ps0 = t.f[1].ps1 = id == 1u ? ride : k;
    t.f[2].ps0 = t.f[2].ps1 = k;
    f_818B6704(&t);
    t.r[3] = racer;
    f_818B6688(&t);
}

void gravity_pose(Cpu* c, uint32_t racer, uint32_t id) { if (ld32(racer + 0x764u) != id) animation(c, racer, id); }
int gravity_steers(uint32_t racer) { const int s = seat_of(racer); return s >= 0 && g_grav[s].mode == 1; }
int gravity_busy(uint32_t racer) { const int s = seat_of(racer); return s >= 0 && g_grav[s].mode != 0; }
void gravity_points(uint32_t racer, float n) { const int s = seat_of(racer); if (s >= 0) g_grav[s].fuel = fminf(100.0f, g_grav[s].fuel + n); }

/* SR_GRAVANIM=<n>,<steps> (tests): the pose of the dive (65: the boost), the next one every so many steps */
static uint32_t dive_pose(uint32_t since) {
    static int first = -1, each;
    if (first < 0) { const char* e = getenv("SR_GRAVANIM"); first = 65; if (e) sscanf(e, "%d,%d", &first, &each); }
    return (uint32_t)first + (each ? since / (uint32_t)each : 0u);
}

/* audio_out.c, once a sound frame (5 ms): the game's own song is silent while one of Zero Gravity's plays here */
float gravity_music(void) {
    static float now = 1.0f;
    int zg_menu_song(void);                                       /* zg_menu.c */
    now += ((zg_menu_song() || zg_song_on() ? 0.0f : 1.0f) - now) * 0.08f;
    if (zg_song_on()) now = 0;                                    /* it stands in for the game's from the first moment */
    return now;
}

/* A diving racer is beside and above the course line. The ride puts him on the line (patches.txt 818E383C), and so does the
 * racer's own step before the camera looks at him: both places call this. +0x610 is where the line is now. */
void gravity_ride_place(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    if (g_grav[s].mode != 1) { gravity_walk_place(racer); return; }
    Grav* g = &g_grav[s];
    if (g->fly && !g->cling) {                                   /* along the stage's dive line: where his own flight has him */
        if (g->fset) {
            for (int k = 0; k < 3; k++) wf(racer + R_POS + 4u * (uint32_t)k, g->fp[k]);
            wf(racer + R_YAW, atan2f(g->fd[0], g->fd[2]));
        }
        g->fresh = 0;
        return;
    }
    float p[3];
    for (int k = 0; k < 3; k++) p[k] = rf(racer + 0x610u + 4u * (uint32_t)k);
    const float yaw = rf(racer + R_YAW), sy = sinf(yaw), cy = cosf(yaw);
    if (g->cling) {                                              /* on the truck; beside the line from there when he leaves it */
        const float d[3] = {g->at[0] - p[0], g->at[1] - p[1], g->at[2] - p[2]}, ahead = d[0] * sy + d[2] * cy;
        g->fresh = 0;
        g->side = d[2] * sy - d[0] * cy;
        g->low = 0;
        g->height = d[1];
        g->wide = fmaxf(k_g.most, fabsf(g->side));
        g->off[0] = ahead * sy; g->off[1] = 0; g->off[2] = ahead * cy;
        for (int k = 0; k < 3; k++) wf(racer + R_POS + 4u * (uint32_t)k, g->at[k]);
        return;
    }
    if (g->fresh) {                                              /* it held where he was: he stays that far beside and above the line */
        g->fresh = 0;
        for (int k = 0; k < 3; k++) g->off[k] -= p[k];
        const float d = g->off[0] * g->off[0] + g->off[1] * g->off[1] + g->off[2] * g->off[2];
        if (!(d < 60.0f * 60.0f)) g->off[0] = g->off[1] = g->off[2] = 0;
        g->side = g->off[2] * sy - g->off[0] * cy;
        g->low = g->off[1] - g->height;
        g->wide = fmaxf(k_g.most, fabsf(g->side));
        const float ahead = g->off[0] * sy + g->off[2] * cy;
        g->off[0] = ahead * sy; g->off[1] = 0; g->off[2] = ahead * cy;
    }
    p[0] += g->off[0] - cy * g->side;                            /* side: + = to the right */
    p[1] += g->low + g->height;
    p[2] += g->off[2] + sy * g->side;
    for (int k = 0; k < 3; k++) wf(racer + R_POS + 4u * (uint32_t)k, p[k]);
}

/* The racer has been moved (gravity_wall.c gravity_moved). In a turn he went the way he went before; now he looks where the
 * stick has turned him: the camera and the drawing see that. In mid-air he hangs. */
void gravity_turned(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    Grav* g = &g_grav[s];
    if (g->mode == 2) {
        float by = rf(racer + R_YAW) - g->drift;
        while (by > 3.14159f) by -= 6.28318f;
        while (by < -3.14159f) by += 6.28318f;
        if (fabsf(by) > 0.12f) g->drift += by;                   /* a wall turned him */
        wf(racer + R_YAW, g->drift + g->aim);
    }
    const uint32_t state = ld8(racer + R_STATE);
    if (g->air && g->mode != 2 && !g->out) {                     /* then he falls anew: the game would go on where its own fall is by now */
        g->sink += k_g.fall;
        g->hang -= g->sink;
        if ((state != 6 && state != 7 && ld32(STEP) - g->ended > 6u) || g->sink > 2.5f) g->air = 0;
    }
    if (g->air && g->mode != 2) {
        const float rise = g->out && fabsf(g->tip) > 0.02f ? sinf(g->tip) * g->out_speed / 216.0f : 0;
        if (rise <= 0 || gravity_room(racer, 3.0f + rise) >= 3.0f) g->hang += rise;
        const float floor = gravity_floor(racer, 6.0f);
        if (g->hang < floor) { g->hang = floor; g->air = 0; g->out = 0; }
        if (!g->out) g->tip = 0;
    }
    if (g->air) {
        wf(racer + R_POS + 4u, g->hang);
        wf(racer + 0x314u, g->hang);
        wf(racer + 0x320u, g->hang);
    }
}

/* gravity_wall.c gravity_camera: how far off the road he floats and how far up he looks, for the view */
void gravity_look(uint32_t racer, float* lift, float* tip) {
    const int s = seat_of(racer);
    *lift = *tip = 0;
    if (s < 0 || !on() || !g_grav[s].last) return;
    *lift = g_grav[s].lift;
    *tip = g_grav[s].tip;
}

/* ... and which way: 1 while he turns. The game has him go the old way then, its own view and drawing know nothing of it. */
int gravity_look_yaw(uint32_t racer, float* yaw) {
    const int s = seat_of(racer);
    *yaw = rf(racer + R_YAW);
    if (s < 0 || !on() || !g_grav[s].last || g_grav[s].mode != 2) return 0;
    *yaw = g_grav[s].drift + g_grav[s].aim;
    return 1;
}
/* ... in a dive (gravity_camera): the way he heads, up or down; steps since it began, since it dashed off or burst last (or
 * -1), does he cling to a truck? */
/* A dive's first step: the ride has put him on its line, some units ahead; until gravity_ride_place has measured how far off it he
 * is he stays where he was (before the view and the drawing look). */
void gravity_stays(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || g_grav[s].mode != 1 || !g_grav[s].fresh) return;
    for (int k = 0; k < 3; k++) wf(racer + R_POS + 4u * (uint32_t)k, g_grav[s].off[k]);
}
int gravity_dive_view(uint32_t racer, float* yaw, float* climb, int* rush, int* clings) {
    const int s = seat_of(racer);
    if (s < 0 || !on() || !g_grav[s].last || g_grav[s].mode != 1) return 0;
    const Grav* g = &g_grav[s];
    *yaw = rf(racer + R_YAW) - g->veer;
    *climb = g->rise / fmaxf(0.4f, g->kmh / 216.0f);
    *rush = g->dash ? (int)(ld32(STEP) - g->zoom) : -1;
    *clings = g->cling != 0;
    return 1;
}
/* The flight pose (rr_anim.c dive_pose), 0-1 */
float gravity_dive_pose(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || !on() || !g_grav[s].last || ld8(racer + 0xBEu) > 2u || getenv_lean()) return 0;
    const float l = g_grav[s].lean;
    return l * l * (3.0f - 2.0f * l);
}

/* patches.txt 8180FD20: the matrix he is drawn with (3 rows of 4, the draw's own copy on the stack). A diving racer lies on the
 * air: tipped forward, and into his curve. Also a moment after the dive, while he comes up. */
void gravity_draw_tilt(uint32_t racer, uint32_t matrix) {
    const int s = seat_of(racer);
    if (s < 0 || !on() || !g_grav[s].last) return;
    const Grav* g = &g_grav[s];
    const float faces = g->mode == 2 ? g->aim : g->mode == 1 ? -g->veer : 0;
    if (fabsf(faces) > 0.001f) {                                 /* he faces the way he will shoot off, or steers to */
        const float sa = sinf(faces), ca = cosf(faces);
        for (uint32_t row = 0; row < 3; row++) {
            const uint32_t at = matrix + 16u * row;
            const float a = u32_as_f32(ld32r(at)), b = u32_as_f32(ld32r(at + 8u)), to[2] = {a * ca - b * sa, a * sa + b * ca};
            for (uint32_t k = 0; k < 2; k++) { uint32_t w; memcpy(&w, &to[k], 4); st32r(at + 8u * k, w); }
        }
    }
    if (g->lift > 0.01f) {                                       /* off the road in a turn: by his own up */
        float up[3];
        for (uint32_t k = 0; k < 3; k++) up[k] = u32_as_f32(ld32r(matrix + 16u * k + 4u));
        const float l = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        for (uint32_t k = 0; k < 3 && l > 0.1f; k++) {
            const float v = u32_as_f32(ld32r(matrix + 16u * k + 12u)) + up[k] / l * g->lift;
            uint32_t w; memcpy(&w, &v, 4); st32r(matrix + 16u * k + 12u, w);
        }
    }
    if (fabsf(g->tip) > 0.01f) {                                 /* he looks up or down */
        const float st = sinf(g->tip), ct = cosf(g->tip);
        for (uint32_t row = 0; row < 3; row++) {
            const uint32_t at = matrix + 16u * row;
            const float y = u32_as_f32(ld32r(at + 4u)), z = u32_as_f32(ld32r(at + 8u)), to[2] = {y * ct - z * st, z * ct + y * st};
            for (uint32_t k = 0; k < 2; k++) { uint32_t w; memcpy(&w, &to[k], 4); st32r(at + 4u + 4u * k, w); }
        }
    }
    const uint32_t age = ld32(STEP) - g->flash;                  /* a shock ring where he lands on a wall */
    if (g->flash && age < 30u && ld32(GAME_HUMAN_COUNT) < 2u) {  /* one view: which one is drawn is not known here */
        enum { CAM_VIEW = 0x81A0583Cu };                         /* cam_presets.c: the first view's matrix */
        float m[12], w[12], v[12];
        for (uint32_t k = 0; k < 12; k++) { w[k] = u32_as_f32(ld32r(matrix + 4u * k)); v[k] = rf(CAM_VIEW + 4u * k); }
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) m[4 * r + k] = v[4 * r] * w[k] + v[4 * r + 1] * w[4 + k] + v[4 * r + 2] * w[8 + k] + (k == 3 ? v[4 * r + 3] : 0.0f);
        gx_boost_aura(m, age, (unsigned)s, 0, 4096u);
    }
    if (g->lean < 0.002f) return;
    static float most = -1000.0f;
    if (most < -999.0f) { const char* e = getenv("SR_GRAVLEAN"); most = e ? (float)atof(e) : 0.0f; }
    const float ease = g->lean * g->lean * (3.0f - 2.0f * g->lean), a = (most != 0.0f ? most : rs_racer_row(racer) >= 0 ? 68.0f : 32.0f) * 3.14159265f / 180.0f * (gravity_dive_pose(racer) > 0 ? 0 : ease) - (g->mode == 1 ? g->rise * 0.9f * ease : 0),   /* a board would hide him */
                 sa = sinf(a), ca = cosf(a);
    const float roll = -0.6f * g->bank * ease + g->hug, sr = sinf(roll), cr = cosf(roll);
    for (uint32_t row = 0; row < 3; row++) {
        const uint32_t at = matrix + 16u * row;
        float m[3];
        for (uint32_t k = 0; k < 3; k++) m[k] = u32_as_f32(ld32r(at + 4u * k));
        const float x = m[0] * cr + m[1] * sr, y = m[1] * cr - m[0] * sr;             /* about his way, then forward */
        const float to[3] = {x, y * ca + m[2] * sa, m[2] * ca - y * sa};
        for (uint32_t k = 0; k < 3; k++) { uint32_t w; memcpy(&w, &to[k], 4); st32r(at + 4u * k, w); }
    }
}

/* extra_stages.c: does what floats still belong to him? 1 he gathers himself or turns, 2 he dives; yaw: the way he looks */
int gravity_holds(uint32_t racer, int dive, float* yaw) {
    const int s = seat_of(racer);
    if (s < 0) return 0;
    const Grav* g = &g_grav[s];
    if (g->mode != (dive ? 1 : 2) || ld32(STEP) - g->last > 2u) return 0;
    *yaw = g->mode == 2 ? g->drift + g->aim : rf(racer + R_YAW);
    return g->mode == 1 && g->dash ? 2 : 1;
}

static void burst(uint32_t racer, int s, Grav* g, uint32_t step, const char* what) {
    g->bursts++;
    g->kmh = k_g.burst;
    g->rush = 10;
    if (step - g->zoom > 30u) g->zoom = step;
    (void)racer;
    rt_log("[gravity] step %u: player %d's meteor burst %d (%s), %.0f km/h, meter %.0f", step, s + 1, g->bursts, what, g->kmh, g->fuel);
}

/* A truck: how wide, high and long it is from its middle, and where that is above its place */
static const float k_truck[3] = {5.1f, 4.5f, 13.4f}, k_truck_up = 1.8f;
static void cling_begins(uint32_t racer, Grav* g, int number) {
    float p[3], yaw;
    if (!stage_truck(number, p, &yaw)) return;
    const float d[3] = {rf(racer + R_POS) - p[0], rf(racer + R_POS + 4u) - p[1] - k_truck_up, rf(racer + R_POS + 8u) - p[2]}, sy = sinf(yaw), cy = cosf(yaw);
    float x = (d[2] * sy - d[0] * cy) / k_truck[0], y = d[1] / k_truck[1];
    x = x < 0 ? -1.0f : 1.0f;                                    /* along its side, as in the original: over it the view would be inside it */
    y = fmaxf(-0.35f, fminf(0.35f, y));
    g->cling = number;
    g->slide = 0;
    g->on[0] = 1.2f * x; g->on[1] = 1.2f * y;
    g->on[2] = fmaxf(-1.3f, fminf(0.8f, (d[0] * sy + d[2] * cy) / k_truck[2]));
    g->hug_to = atan2f(x, y);
    for (int k = 0; k < 3; k++) g->at[k] = rf(racer + R_POS + 4u * (uint32_t)k);
}
/* a step on it; 0 = he is off its front */
static int cling_on(Grav* g) {
    float p[3], yaw;
    if (!stage_truck(g->cling, p, &yaw)) return 0;
    const float sy = sinf(yaw), cy = cosf(yaw), x = g->on[0] * k_truck[0];
    const float by = ((p[0] - g->at[0]) * sy + (p[2] - g->at[2]) * cy + g->on[2] * k_truck[2]) * (g->slide < 0.25f ? 0.4f : 1.0f);
    float way = by * by;                                         /* he stays on his line; it comes beside him */
    g->at[0] += sy * by; g->at[2] += cy * by;
    const float z = (p[0] - g->at[0]) * sy + (p[2] - g->at[2]) * cy;
    const float to[3] = {g->at[0] + cy * x + sy * z, g->at[1] - k_truck_up - g->on[1] * k_truck[1], g->at[2] - sy * x + cy * z};
    stage_truck_to(g->cling, to);
    way = sqrtf(way);
    g->fuel = fminf(100.0f, g->fuel + way * (g->hits == 0 ? 1.0f : g->hits == 1 ? 1.5f : 2.0f));
    g->kmh = fmaxf(k_g.slow, fminf(k_g.burst, way * 216.0f));
    g->slide = fminf(1.0f, g->slide + 0.05f);
    g->on[2] += 0.92593f * g->slide * g->slide;
    return g->on[2] <= 1.0f;
}

static void stop(Cpu* c, uint32_t racer, int s, Grav* g, const char* why) {
    const float y = rf(racer + R_POS + 4u);
    const uint32_t t = ld32(STEP) - g->since;
    int song = 0;                                                /* the stage's next version, or the same again */
    g->out = 0;
    if (g->mode == 1) {
        if (g->cling) { stage_truck_go(g->cling, 0, 0); g->cling = 0; }
        if (stage_flying(racer)) stage_fly_end(racer);
        if (g->fly && g->fset) for (uint32_t k = 0; k < 3; k++) {    /* he comes down from where his flight had him, not from the ride that held him */
            wf(racer + R_POS + 4u * k, g->fp[k]);
        }
        g->out_speed = g->empty ? 0.0f : fminf(g->kmh, k_g.fast);
        g->out = g->empty ? 40 : 8;                              /* nothing came of it: he drops where he is, without speed */
        if (g->empty) stage_fly_speed(racer, 0.0f);
        g->air = 1;                                              /* from where he is he sinks to the road; the game would put him on it at once */
        g->hang = y;
        g->sink = 0;
        g->ended = ld32(STEP);
        animation(c, racer, 1u);
    } else if (t < k_g.turn_least || why[0] == 'o') {            /* a tap: nothing */
        g->aim = g->tip = 0;
        g->out_speed = g->kmh;
        stage_throw(racer, 0, 0, 0);
    } else {
        const float full = g->empty == 1 ? 0 : fminf(1.0f, g->used / (float)k_g.turn_full);
        int same = 1;
        for (int k = 1; k < 4; k++) if (!g->push[k] || g->push[k] != g->push[0]) same = 0;
        if (same) g->aim -= k_g.extra * (float)g->push[0];
        g->out_speed = k_g.turn_slow + (k_g.turn_fast - k_g.turn_slow) * full;
        g->out = (uint32_t)((float)k_g.dash * full);
        song = !g->empty;
        stage_throw(racer, g->drift + g->aim, g->tip, 200.0f * full);
        g->zoom = ld32(STEP);
        g->shot = g->out != 0;
        if (g->out) animation(c, racer, 65u);                    /* off he goes, as in a boost */
        if (g->out && !g->air && g->lift > 0.5f && gravity_upright(racer)) {     /* he floats: off the road for good */
            g->hang = y + g->lift;
            g->lift = 0;
            g->air = 1;
        }
        if (!g->air) g->tip = 0;
        wf(racer + R_SPEED, g->out_speed / 216.0f);
    }
    if (g->mode == 2) {
        wf(racer + R_YAW, g->drift + g->aim);
        g->sink = 0;
    }
    g->spent = why[4] != 'w';                                    /* "the way ends": he goes on over the start line */
    rt_log("[gravity] step %u: player %d's %s ends (%s) after %u steps at %.0f km/h, turned %.0f, up %.0f degrees, %d bursts, meter %.0f", ld32(STEP), s + 1,
           g->mode == 1 ? "dive" : "turn", why, t, g->out_speed, g->mode == 2 ? -g->aim * 57.29578f : 0.0f, g->tip * 57.29578f, g->bursts, g->fuel);
    g->mode = 0;
    g->let_go = song;
}

/* He crosses the start line. Zero Gravity: from 101 km/h on and at most 133 ms after GO, 231 km/h and all the points; else, from
 * 56 km/h and within 2.5 seconds, a little of both by his speed there and the time. */
static void start_bonus(uint32_t racer, int s, Grav* g, uint32_t steps) {
    static const float k_time[11] = {0, 0, 0, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 2.5f};
    static const float k_points[10] = {10, 15, 20, 25, 30, 35, 40, 45, 50, 55};
    static const float k_more[10] = {55, 60, 65, 70, 75, 80, 85, 90, 95, 100};      /* km/h */
    const float now = rf(racer + R_SPEED) * 216.0f, kmh = now * 1.067f;     /* a straight run-up is 104 km/h here, 111 there */
    const uint32_t ms = steps * 1000u / 60u;
    float to = now, points = 0;
    if (kmh >= 101.0f && ms <= 133u) { to = 231.0f; points = 100.0f; }
    else if (kmh >= 56.0f && ms <= 2500u) {
        const int k = kmh > 101.0f ? 9 : (int)((kmh - 56.0f) / 5.0f);
        const float f = k_time[(2500u - ms) / 250u];
        to = now + k_more[k < 9 ? k : 9] * f;
        points = k_points[k < 9 ? k : 9] * f;
    }
    g->fuel = fminf(100.0f, g->fuel + points);
    if (to > now) wf(racer + R_SPEED, to / 216.0f);
    rt_log("[gravity] player %d crosses the start line %u ms after GO at %.0f km/h: %.0f km/h, meter %.0f", s + 1, ms, now, to, g->fuel);
}

/* Zero Gravity's rails come in pairs, one starting 11 or 12 behind the other's end, and he goes over from one to the next by himself.
 * Riders drops him at the end: he fell short of every second one (user, 2026-12-28: "half the grinds work"). */
static void rail_over(uint32_t racer, int s, uint32_t step, uint32_t state) {
    extern uint8_t g_rail_ask[8];                                /* one_tap_grind.c */
    static struct { float from[3], to[3], yaw, v; uint32_t at, n, last; uint8_t was; } o[8];
    if (step - o[s].last > 2u) memset(&o[s], 0, sizeof o[s]);
    o[s].last = step;
    const uint8_t was = o[s].was;
    o[s].was = (uint8_t)state;
    if (state == 18u || state < 5u || state > 7u) { o[s].n = 0; g_rail_ask[s] = 0; return; }
    if (was == 18u && state != 6u) {
        const uint32_t list = ld32(0x81A17088u), count = list >= 0x80000000u && list < 0x81800000u ? ld32(list + 8u) : 0;
        const float yaw = rf(racer + R_YAW), sy = sinf(yaw), cy = cosf(yaw);
        float best = 22.0f;
        for (uint32_t i = 0; i < count && i < 64u; i++) {
            const uint32_t r = ld32(list + 0xCu + 4u * i), p = ld32(r + 4u);
            if (ld16(r + 0x1Cu) < 3u) continue;
            float d[3];
            for (uint32_t k = 0; k < 3; k++) d[k] = ldf32(p + 4u * k) - rf(racer + R_POS + 4u * k);
            const float l = sqrtf(d[0] * d[0] + d[2] * d[2]);
            if (l > best || l < 2.0f || fabsf(d[1]) > 8.0f || d[0] * sy + d[2] * cy < 0.7f * l) continue;
            best = l;
            for (uint32_t k = 0; k < 3; k++) {                   /* a little way along it */
                const float a = ldf32(p + 12u + 4u * k), b = ldf32(p + 24u + 4u * k);
                o[s].from[k] = rf(racer + R_POS + 4u * k);
                o[s].to[k] = a + (b - a) * 0.5f + (k == 1 ? 1.2f : 0.0f);
            }
            o[s].v = fmaxf(rf(racer + R_SPEED), 0.55f);
            o[s].n = (uint32_t)(l / o[s].v) + 3u;
            o[s].at = step;
            o[s].yaw = atan2f(o[s].to[0] - o[s].from[0], o[s].to[2] - o[s].from[2]);
        }
        if (o[s].n) rt_log("[rail] step %u: racer %d goes over to the next rail, %.0f away, in %u steps", step, s, best, o[s].n);
    }
    if (!o[s].n) return;
    const uint32_t t = step - o[s].at;
    if (t > o[s].n + 12u) { o[s].n = 0; g_rail_ask[s] = 0; return; }
    g_rail_ask[s] = 1;
    st8(racer + R_STATE, 6);
    wf(racer + 0xAA4u, -0.05f);
    wf(racer + R_SPEED, o[s].v);
    if (t > o[s].n) return;                                      /* from above it he falls onto it */
    const float f = (float)t / (float)o[s].n;
    wf(racer + R_YAW, o[s].yaw);
    for (uint32_t k = 0; k < 3; k++) {
        const float at = o[s].from[k] + (o[s].to[k] - o[s].from[k]) * f + (k == 1 ? 6.0f * f * (1.0f - f) : 0.0f);
        wf(racer + R_POS + 4u * k, at); wf(racer + 0x310u + 4u * k, at); wf(racer + 0x31Cu + 4u * k, at);
    }
}

/* SR_RAILTEST=<step> (tests): from that step on the first racer is dropped on every rail of the stage in turn, at a fifth, half and
 * four fifths of it, from 4 above: which of them catch him? */
static void rail_test(uint32_t racer, uint32_t step) {           /* ...,<rail>: only that one, near its end; what then? */
    extern int g_rail_test;                                      /* one_tap_grind.c: he always asks for a rail */
    static int from = -1, rail, place, hits, tries, caught, only = -1;
    if (from < 0) { const char* e = getenv("SR_RAILTEST"); from = e ? atoi(e) : 0; if (e && strchr(e, ',')) only = atoi(strchr(e, ',') + 1); }
    if (!from || step < (uint32_t)from || racer != GAME_PLAYERS) return;
    g_rail_test = 1;
    const uint32_t list = ld32(0x81A17088u), t = (step - (uint32_t)from) % 45u;
    if (only >= 0) {
        g_rail_test = step - (uint32_t)from < 45u && ld8(racer + R_STATE) != 18u;
        if (step - (uint32_t)from > 5u) return;
        rail = only; place = 2;
    }
    if (list < 0x80000000u || list >= 0x81800000u || rail >= (int)ld32(list + 8u)) return;
    if (t && ld8(racer + R_STATE) == 18u) caught = 1;
    if (t == 44u) {
        const uint32_t p = ld32(ld32(list + 0xCu + 4u * (uint32_t)rail) + 4u);
        hits += caught; tries++;
        if (!caught) rt_log("[railtest] rail %d missed at place %d: he is at %.0f %.0f %.0f, state %u", rail, place, rf(racer + R_POS), rf(racer + R_POS + 4u), rf(racer + R_POS + 8u), ld8(racer + R_STATE));
        if (++place > 2) {
            rt_log("[railtest] rail %d (%.0f %.0f %.0f): %d of %d", rail, ldf32(p), ldf32(p + 4u), ldf32(p + 8u), hits, tries);
            place = hits = tries = 0; rail++;
        }
        caught = 0;
    }
    if (t > 5u) return;                                          /* held over it a moment, then he falls onto it */
    const uint32_t r = ld32(list + 0xCu + 4u * (uint32_t)rail), n = ld16(r + 0x1Cu), k = (n - 1u) * (2u + 3u * (uint32_t)place) / 10u;
    if (n < 2u) return;
    float a[3], b[3];
    for (uint32_t j = 0; j < 3; j++) { a[j] = ldf32(ld32(r + 4u) + 12u * k + 4u * j); b[j] = ldf32(ld32(r + 4u) + 12u * k + 12u + 4u * j) - a[j]; }
    a[1] += 2.0f;
    if (ld8(racer + R_STATE) == 18u) return;
    st8(racer + R_STATE, 6);
    wf(racer + 0xAA4u, -0.05f);
    for (uint32_t j = 0; j < 3; j++) { wf(racer + R_POS + 4u * j, a[j]); wf(racer + 0x310u + 4u * j, a[j]); wf(racer + 0x31Cu + 4u * j, a[j]); }
    wf(racer + R_YAW, atan2f(b[0], b[2]));
    wf(racer + R_SPEED, 0.7f);
    st32(racer + 0x674u, 0xFFFFFFFFu);
}

/* once a step for each racer (extra_stages.c extra_stages_ride) */
void gravity_step(Cpu* c, uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    Grav* g = &g_grav[s];
    const uint32_t step = ld32(STEP), state = ld8(racer + R_STATE);
    rail_test(racer, step);
    if (on()) rail_over(racer, s, step, state);
    float side = 0, push_up = 0;
    int test = s == 0 ? test_hold(step, &side) : 0;
    float scen_side = 0, scen_up = 0;
    const int scen = s == 0 && on() ? scen_hold(racer, step, &scen_side, &scen_up) : -2;
    if (scen >= 0) test = 0;
    const int alone = s == 0 && on() && (ld8(GAME_PLAYERS + GAME_PLAYER_SIZE + 0xBCu) || ld32(0x8021B8C0u) < 2u);   /* one player: Zero Gravity's music in versions */
    if (!on() || (ld8(racer + 0xBCu) && !test)) {
        if (alone) zg_song_step(0, 0);
        g->mode = 0; g->last = 0;
        return;
    }
    if (!g->last || step - g->last > 60u || step < g->last) {    /* another race */
        memset(g, 0, sizeof *g);
        const char* e = getenv("SR_GRAVFUEL");                   /* tests: points at the start */
        if (e) g->fuel = (float)atof(e);
        g->laps = ld8(racer + R_LAPS);
    }
    g->last = step;
    if (!shoes_race_started()) { if (alone) zg_song_step(0, 0); g->laps = ld8(racer + R_LAPS); return; }
    if (!g->go) g->go = step;
    if (!g->laps && ld8(racer + R_LAPS)) { g->laps = 1; start_bonus(racer, s, g, step - g->go); }
    if (g->mode != 1) g->hug *= 0.75f;
    g->lean = g->mode == 1 && g->dash ? fminf(1.0f, g->lean + 0.075f) : fmaxf(0.0f, g->lean - 0.06f);
    const int trick = state >= 8 && state <= 13, ride = ld8(racer + R_RIDE);
    const float kmh = rf(racer + R_SPEED) * 216.0f;
    if (g->trick && !trick && state != 3) {
        const uint32_t rank = ld8(racer + R_RANK);
        g->fuel += k_g.trick[rank < 7u ? rank : 0u];
        rt_log("[gravity] step %u: player %d's trick, rank %u: meter %.0f", step, s + 1, rank, g->fuel);
    }
    g->trick = trick;
    const uint32_t on_it = state == 18u ? 1u : ride && !g->mode ? 2u : 0u;       /* a rail; one of the course's rides */
    if (on_it) {
        if (on_it != g->rides) g->chain = step - g->chain_at < 60u && g->chain_at ? g->chain + 1u : 0u;
        g->chain_at = step;
        const uint32_t k = g->chain < 2u ? g->chain : 2u;
        g->fuel += (on_it == 1u ? k_g.rail[k] : k_g.ride[k]) * kmh / 216.0f;
    }
    g->rides = on_it;
    if (g->fuel > 100.0f) g->fuel = 100.0f;

    const uint32_t pad = ld32(racer);
    const uint32_t port = (pad - GAME_PAD_BASE) / GAME_PAD_SIZE;
    int z = (ld32(pad + 8u) & PAD_Z) != 0 ? 1 : port < 8u && g_x[port] ? 2 : 0;
    if (test) { z = test > 0 ? test : 0; push_up = g_test_up; }
    else {
        side = fmaxf(-1.0f, fminf(1.0f, (float)(int8_t)ld8(pad + 0x18u) / 72.0f));
        push_up = -fmaxf(-1.0f, fminf(1.0f, (float)(int8_t)ld8(pad + 0x19u) / 72.0f));
    }
    if (scen >= 0) { z = scen; side = scen_side; push_up = scen_up; scen_log(racer, step, g); }
    if (s == 0 && step % 15u == 0 && getenv("SR_PADLOG")) {       /* tests: what a step sees of the controller */
        char t[120]; int n = 0;
        for (uint32_t k = 0; k < 0x30u; k += 4u) n += snprintf(t + n, sizeof t - (size_t)n, " %08X", ld32(pad + k));
        rt_log("[pad] step %u mode %d at %08X:%s | side %.2f up %.2f, veer %.2f, %.1f beside, %.1f high", step, g->mode, pad, t, side, push_up, g->veer, g->side, g->height);
    }
    if (z != g->held) g->spent = 0;                              /* a button counts from when it is possible, until it is let go */
    g->held = z;
    const float x = rf(racer + R_POS), y = rf(racer + R_POS + 4u), zz = rf(racer + R_POS + 8u);
    if (z && !g->spent && !g->mode && !ld8(racer + R_RIDE) && (z == 2 || g->fuel >= k_g.needs)) {
        if (z == 2 && state >= 6 && state <= 13 && gravity_wall_catch(c, racer)) {
            g->fuel = fminf(100.0f, g->fuel + k_g.catch);
            g->flash = step;
            g->spent = 1;
            rt_log("[gravity] step %u: player %d lands on a wall, meter %.0f", step, s + 1, g->fuel);
        } else if (z == 2 && state >= 5 && state <= 7 && !gravity_on_wall_air(racer)) {
            g->mode = 2;
            g->bank = g->aim = g->ease = g->used = g->tip = g->tip_ease = 0;
            g->drift = rf(racer + R_YAW);
            g->air = state != 5;
            g->hang = y;
            if (!g->out) g->lift = 0;
            g->empty = g->fuel <= 0.0f;                          /* 1: without points, 2: they ran out */
            g->push[0] = side > 0.2f ? 1 : side < -0.2f ? -1 : 0;
            g->push[1] = g->push[2] = g->push[3] = 0;
            animation(c, racer, 1u);
            rt_log("[gravity] step %u: player %d turns%s, meter %.0f", step, s + 1, g->air ? " in mid-air" : "", g->fuel);
        } else if (z == 1 && state >= 5 && state <= 7) {
            for (int k = 0; k < 3; k++) g->off[k] = rf(racer + R_POS + 4u * (uint32_t)k);
            if (stage_fly(c, racer, g->kmh = fmaxf(k_g.slow, kmh))) {
                g->mode = 1;
                g->fresh = 1;
                g->side = g->height = g->low = g->bank = g->veer = g->rise = 0;
                g->air = 0;
                g->fly = dive_line() > 0 && !getenv("SR_OLDDIVE");
                g->fseg = -1; g->fset = 1; g->empty = 0;
                g->fp[0] = x; g->fp[1] = y; g->fp[2] = zz;
                g->fd[0] = sinf(rf(racer + R_YAW)); g->fd[1] = 0; g->fd[2] = cosf(rf(racer + R_YAW));
                rt_log("[gravity] step %u: player %d dives at %.0f %.0f %.0f, meter %.0f", step, s + 1, g->off[0], g->off[1], g->off[2], g->fuel);
            }
        }
        if (g->mode) {
            g->since = step;
            g->fuel = fmaxf(0.0f, g->fuel - k_g.needs);
            g->from = g->kmh = kmh;
            g->dash = g->bursts = 0;
            g->cling = 0; g->rush = 0; g->hug = 0;
            g->out = 0;
        }
    }
    if (g->mode == 1) {
        const uint32_t t = step - g->since;
        if (!g->dash) {                                          /* he gathers himself, the things around him float up */
            const float f = fminf(1.0f, (float)t / (float)k_g.gather);
            g->kmh = g->from + (k_g.slow - g->from) * f;
            g->height += k_g.lift;
            stage_float(racer, 1);
            if (z != 1) g->empty = 1;                            /* let go while he gathers himself: it ends with nothing (measured) */
            if (t >= k_g.gather + 2u) { g->dash = 1; g->kmh = k_g.slow; g->zoom = step; g->shot = 0; g->let_go = 1; }
        } else {
            const float yaw = rf(racer + R_YAW), v = g->kmh / 216.0f;
            int clings = 0, what = 0;
            stage_float(racer, 1);
            if (g->cling) {
                if (!cling_on(g)) {
                    stage_truck_go(g->cling, sinf(yaw) * 0.25f, cosf(yaw) * 0.25f);
                    g->cling = 0;
                    burst(racer, s, g, step, "off a truck");
                }
            } else {
                g->fuel -= k_g.dive;
                if (g->rush) { g->rush--; g->kmh = k_g.burst; }
                else if (g->kmh < k_g.quick) g->kmh += k_g.up1;
                else if (g->kmh < k_g.fast) g->kmh = fminf(k_g.fast, g->kmh + k_g.up2);
                else g->kmh = fmaxf(k_g.fast, g->kmh - k_g.up1);
                what = stage_burst(x + sinf(yaw) * v * 2.0f, y, zz + cosf(yaw) * v * 2.0f, sinf(yaw) * v, cosf(yaw) * v, &clings);
            }
            if (what) {
                g->hits = g->hit_at && step - g->hit_at <= 60u ? g->hits + 1u : 0u;
                g->hit_at = step;
                if (clings) {
                    cling_begins(racer, g, what);
                    rt_log("[gravity] step %u: player %d clings to truck %d, %u hits before, meter %.0f", step, s + 1, what, g->hits, g->fuel);
                } else {
                    g->fuel = fminf(100.0f, g->fuel + k_hit[g->hits < 5u ? g->hits : 5u]);
                    burst(racer, s, g, step, "through a thing");
                }
            }
        }
        g->hug += ((g->cling ? g->hug_to : 0.0f) - g->hug) * 0.25f;
        if (g->cling) g->hit_at = step;
        if (!g->dash) side = push_up = 0;                        /* while he gathers himself the stick does nothing (measured) */
        if (fabsf(side) > 0.1f) g->veer = fmaxf(-k_g.veer_most, fminf(k_g.veer_most, g->veer * (g->veer * side < 0 ? 0.88f : 1.0f) + side * k_g.veer));
        else g->veer *= 0.9f;
        g->rise += ((fabsf(push_up) > 0.15f && !g->cling ? push_up * k_g.climb : 0) - g->rise) * 0.15f;
        if (g->fly) {
            if (g->cling) g->fset = 0;                           /* on a truck: from where it leaves him */
            else {
                if (!g->fset) { g->fset = 1; g->fseg = -1; for (int k = 0; k < 3; k++) g->fp[k] = rf(racer + R_POS + 4u * (uint32_t)k); }
                fly_step(racer, g, g->kmh / 216.0f, g->dash ? 0.0f : k_g.lift, g->dash && fabsf(push_up) > 0.15f ? push_up * k_g.climb : 0.0f, g->dash);
                g->height = g->fp[1] - gravity_floor(racer, 60.0f);
            }
        } else if (!g->cling) {
            g->height = fmaxf(0.0f, fminf(24.0f, g->height + g->rise));
            const float by = sinf(g->veer) * fmaxf(g->kmh, 130.0f) / 216.0f;                    /* also while he gathers himself */
            if (fabsf(by) > 0.001f && (fabsf(g->side + by) < fabsf(g->side) || (fabsf(g->side + by) < fmaxf(k_g.most, g->wide) && gravity_open(racer, by)))) g->side += by;
        }
        if (!g->fly && gravity_room(racer, 3.0f + k_g.climb) < 3.0f) g->height = fmaxf(0.8f, g->height - 2.0f * k_g.climb);    /* a low roof */
        g->bank += (side - g->bank) * 0.08f;
        for (int k = 0; k < 3; k++) if (!g->fresh) g->off[k] *= 0.975f;
        if (!g->fresh && stage_flying(racer)) gravity_ride_place(racer);
        stage_fly_speed(racer, g->kmh);
        const uint32_t pose = g->dash ? dive_pose(t) : 1u;
        if (t > 2u && ld32(racer + 0x764u) != pose) animation(c, racer, pose);     /* the ride began with its own */
        if (g->fuel <= 0.0f && !g->cling) { g->fuel = 0; stop(c, racer, s, g, "meter empty"); }
        else if (g->dash && z != 1 && !g->cling) stop(c, racer, s, g, "let go");
        else if (stage_flying(racer)) {
            if (g->dash && !g->fresh && t % 4u == 0 && stage_fly_better(racer)) stage_fly_end(racer);    /* lets go; next step: the other */
        } else if (t > 3u) {                                     /* this way is over: the next one goes on where he is */
            for (int k = 0; k < 3; k++) g->off[k] = rf(racer + R_POS + 4u * (uint32_t)k);
            if (stage_fly(c, racer, g->kmh)) g->fresh = 1;
            else stop(c, racer, s, g, "the way ends");
        }
    } else if (g->mode == 2) {
        const uint32_t t = step - g->since;
        const int now = side > 0.2f ? 1 : side < -0.2f ? -1 : 0;
        if (t == k_g.turn_least) g->push[1] = now;
        if (t == k_g.turn_ease) g->push[2] = now;
        if (!g->empty) {
            g->used += 1.0f;
            g->fuel -= k_g.turn_cost;
            if (g->fuel <= 0.0f) { g->fuel = 0; g->empty = 2; }
        }
        g->ease = !now || now * g->bank < 0 ? g->ease * 0.8f : fminf(1.0f, g->ease + 1.0f / (float)k_g.turn_ease);
        g->bank += (side - g->bank) * 0.16f;
        g->aim -= side * k_g.turn_rad * g->ease * g->ease * g->ease;
        const float level = gravity_upright(racer) ? push_up : 0;
        g->tip_ease = fabsf(level) < 0.2f || level * g->tip < -0.05f ? g->tip_ease * 0.8f : fminf(1.0f, g->tip_ease + 1.0f / (float)k_g.tip_ease);
        g->tip = fmaxf(-k_g.tip_most, fminf(k_g.tip_most, g->tip + level * k_g.tip_rad * g->tip_ease * g->tip_ease * g->tip_ease));
        if (g->from > k_g.turn_slow) g->kmh = g->from + (k_g.turn_slow - g->from) * fminf(1.0f, (float)t / (float)k_g.turn_full);
        if (t < 51u) *(g->air ? &g->hang : &g->lift) += k_g.turn_lift;
        wf(racer + R_YAW, g->drift);                             /* he moves the old way; gravity_turned: then he looks the new one */
        wf(racer + R_SPEED, g->kmh / 216.0f);
        if (state == 5 && g->air && t > 2u) { g->air = 0; g->lift = 0; }
        if (t > 1u && ld32(racer + 0x764u) != 1u) animation(c, racer, 1u);
        stage_float(racer, 0);
        if (state != 5 && !(state >= 6 && state <= 7)) stop(c, racer, s, g, "off the road");
        else if (z != 2 || t >= (g->empty == 1 ? k_g.turn_empty : k_g.turn_most)) { g->push[3] = now; stop(c, racer, s, g, z != 2 ? "let go" : "its time is over"); }
    } else if (g->out) {                                         /* he shoots off, or comes down with speed */
        g->out--;
        const float flat = g->air ? g->out_speed * fmaxf(0.05f, cosf(g->tip)) : g->out_speed;
        if (state >= 5 && state <= 7 && (kmh < flat || g->air)) wf(racer + R_SPEED, flat / 216.0f);
        if (g->out_speed == 0.0f && state >= 5 && state <= 7) wf(racer + R_SPEED, 0.0f);
        if (g->out_speed == 0.0f && state == 5) g->out = 0;      /* he is down: from a standstill */
        if (state == 5) g->grounded++; else g->grounded = 0;
        if (state < 5 || g->grounded > 4) { g->air = 0; g->tip = 0; }
        if (!g->out && g->air) wf(racer + R_SPEED, g->out_speed / 216.0f);
        if (state < 5 && g->out_speed != 0.0f) g->out = 0;
        if (!g->out && g->shot) g->keep = step;
    }
    /* After a dash across the road the original rides up the side wall and comes back at 100 km/h and more (measured). Here that wall stops
     * him dead: for a second he keeps at least that. */
    if (!g->mode && !g->out && g->shot && g->keep && step - g->keep < 60u && state == 5 && g->out_speed > 100.0f && kmh < 100.0f) wf(racer + R_SPEED, 100.0f / 216.0f);
    if (g->mode != 2 && !g->out && !g->air && g->lift > 0) { g->sink += k_g.fall; g->lift = fmaxf(0.0f, g->lift - g->sink); }
    const int holds = g->mode == 2 || (g->mode == 1 && !g->dash);
    if (alone) zg_song_step(holds, g->let_go);
    g->let_go = 0;
}

/* patches.txt 81889804: a speed panel has set a racer's speed. A converted stage's panels carry 1000 and Zero Gravity's own number:
 * so many km/h more than his top speed, for 30 steps (the small ones at a start: 5). */
void gravity_panel(uint32_t racer) {
    const int s = seat_of(racer);
    const float v = rf(racer + R_SPEED) * 216.0f;
    if (s < 0 || !(v > 900.0f) || !extra_stages_converted()) return;
    const float kmh = rf(racer + 0xAB4u) * 216.0f + v - 1000.0f;
    wf(racer + R_SPEED, kmh / 216.0f);
    if (ld8(racer + 0xBCu)) return;
    Grav* g = &g_grav[s];
    if (g->mode) return;
    g->out_speed = kmh;
    g->out = v > 1020.0f ? 30u : 5u;
    if (getenv("SR_WALLLOG")) rt_log("[gravity] step %u: player %d's speed panel, %.0f km/h", ld32(STEP), s + 1, kmh);
}

/* What a player's view shows of the moves (gx_gravity_hud.h): while one is held the picture turns over (*held steps so far, or -1); when
 * he shoots off it rushes past (*rush steps ago, or -1). */
/* The picture's angle in a gravity move, as a factor of the usual one (gx_render.c; one view only). Measured on the original (.local/zg-ref):
 * usually 68.5 degrees at 120 km/h. A turn: 75 after a second; when he shoots off 119 within 12 steps, then 0.6 a step back. A dive: 60 while he
 * gathers himself, 116 within 25 steps of the dash, then a third of a degree a step down to 90, which stays; afterwards 0.6 a step back. */
float gravity_fov(void) {
    static float a = 68.5f;
    static uint32_t last;
    const Grav* g = &g_grav[0];
    const uint32_t step = ld32(STEP);
    if (!on() || !g->last || step - g->last > 4u || ld32(GAME_HUMAN_COUNT) > 1u) { a = 68.5f; return 1.0f; }
    if (step != last) {
        const uint32_t t = step - g->since, z = step - g->zoom;
        float to = 68.5f, by = 0.6f;
        if (g->mode == 2) { to = 68.0f + 7.0f * fmaxf(0.0f, fminf(1.0f, ((float)t - 30.0f) / 38.0f)); by = 0.25f; }
        else if (g->mode == 1 && !g->dash) { to = 60.0f; by = 0.35f; }
        else if (g->mode == 1) { to = z < 25u ? 116.0f : fmaxf(90.0f, 116.0f - 0.3333f * (float)(z - 25u)); by = z < 25u ? 2.3f : 0.34f; }
        else if (g->zoom && g->shot && z < 12u) { to = 119.0f; by = 3.7f; }
        a += fmaxf(-by, fminf(by, to - a));
        last = step;
    }
    return tanf(a * 0.0087266f) / 0.68087f;
}
int gravity_look_view(unsigned seat, int* held, int* rush) {
    *held = *rush = -1;
    if (seat >= 8 || !on() || !g_grav[seat].last || ld32(STEP) - g_grav[seat].last > 4u) return 0;
    const Grav* g = &g_grav[seat];
    if (g->mode == 2 || (g->mode == 1 && !g->dash)) *held = (int)(ld32(STEP) - g->since);
    else if (g->zoom && ld32(STEP) - g->zoom < 24u) *rush = (int)(ld32(STEP) - g->zoom);
    return *held >= 0 || *rush >= 0;
}

/* the meter (gx_gravity_hud.h): 0 = none to show */
int gravity_meter(unsigned seat, float* fill, int* busy, int* ready) {
    if (seat >= 8 || !on() || !g_grav[seat].last || !shoes_race_started()) return 0;
    const Grav* g = &g_grav[seat];
    if (ld32(STEP) - g->last > 4u) return 0;
    *fill = g->fuel / 100.0f;
    *busy = g->mode;
    *ready = g->fuel >= k_g.needs;
    return 1;
}
