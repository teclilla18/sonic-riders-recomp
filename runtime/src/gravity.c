/* Zero Gravity's two gravity moves, for players on the stages converted from it only (extra_stages.c; user, 2026-12-27).
 *
 * As that game does them [read from its program and its own tutorial, 2026-12-27; km/h = its speeds x 216, as in Riders]:
 *   Gravity Dive, Z: costs 5 points. For 90 steps he gathers himself: down to 50 km/h, off the ground, while the things around
 *     float up. Then a dash, off 50 km/h by 5 km/h a step up to 200, by 1.7 up to 250, along the course, the stick steering up
 *     to 14 degrees off it. 0.267 points a step. It ends when the button is not held or the points are gone.
 *   Meteor burst: a floating thing met in a dive bursts and throws him on at 300 km/h, one after the other for more.
 *   Gravity turn, X: 5 points. He is slowed to 5 km/h within 20 steps and turns with the stick for as long as it is held (after a
 *     while 0.083 points a step); letting go he dashes off the way he faces, at 200 km/h and more the longer he held. What
 *     floats there is thrown apart and gives points. In mid-air beside a wall to ride on: he lands on the wall.
 * The points come from tricks, and here from rings and slowly by themselves too (Riders gives fewer tricks). The stage's music
 * changes with both moves (zg_song.c). Ours, not read there: how much a burst adds beyond 300 km/h and how it wears off.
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
    float start, ring, trick, wait;                  /* the points at GO; for a ring, a trick, a step of waiting */
    float needs, dive, drift, most;                  /* to begin either move; a dive's step; sideways a step at full stick, at most */
    float slow, quick, fast, up1, up2, burst, more, top, wear;   /* km/h: gathering, where up1 ends, a dive's speed; a burst, another, at most; worn off a step */
    float turn_kmh, turn_rad, hold, out_least, out_most;         /* a turn: how slow, radians a step, points a step of holding on; km/h it leaves with */
    uint32_t gather, brake, free, full, keep;        /* steps: gathering; until he is slow; held for nothing; for the whole dash; it lasts */
} k_g = {50.0f, 1.0f, 15.0f, 0.02f, 5.0f, 0.26667f, 0.30f, 13.0f, 50.0f, 200.0f, 250.0f, 5.0f, 1.6667f, 300.0f, 15.0f, 360.0f, 0.6f,
         5.0f, 0.052f, 0.08333f, 200.0f, 250.0f, 90u, 20u, 30u, 45u, 30u};

enum { R_POS = 0x1E4, R_YAW = 0x1F4, R_SPEED = 0xAAC, R_STATE = 0x1034, R_RINGS = 0xB98, R_RIDE = 0x1032, PAD_Z = 0x800 };
#define STEP 0x8021BB64u
typedef struct {
    float fuel, off[3], side, height;    /* off: from the line to where he was when the dive began, fading */
    int mode, held, spent, fresh, trick, dash, bursts;   /* mode 1 dive (dash: it has gathered itself), 2 turn */
    uint32_t last, since, rings, out, flash;
    float from, power;                   /* km/h when it began; how much of the field shows, 0-1 */
    float lean, bank;                    /* how far he lies, 0-1; the stick, eased */
    float out_speed, kmh;                /* kmh: the dive's speed now */
} Grav;
static Grav g_grav[8];
int zg_song_step(int hold, int let_go);  /* zg_song.c */
int zg_song_on(void);
int stage_float(float x, float y, float z, float reach);   /* extra_stages.c: the things that stand about */
int stage_burst(float x, float y, float z, float reach, float vx, float vz);
int stage_scatter(float x, float y, float z, float reach);
int gravity_wall_catch(Cpu* c, uint32_t racer);      /* gravity_wall.c */
void gravity_walk_place(uint32_t racer);

int extra_stages_converted(void);
int stage_fly(Cpu* c, uint32_t racer, float kmh);
void stage_fly_speed(uint32_t racer, float kmh);
void stage_fly_end(uint32_t racer);
int stage_flying(uint32_t racer);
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

/* the tests' hands: 0 = none (-1 = tests, but none now), 1 = Z, 2 = X with *stick = where to */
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
        if (step - t[i].from < t[i].n) { *stick = t[i].what == 'l' ? -1.0f : t[i].what == 'r' ? 1.0f : 0.0f; return t[i].what == 'd' ? 1 : 2; }
    return n ? -1 : 0;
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
    return now;
}

/* A diving racer is beside and above the course line. The ride puts him on the line (patches.txt 818E383C), and so does the
 * racer's own step before the camera looks at him: both places call this. +0x610 is where the line is now. */
void gravity_ride_place(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    if (g_grav[s].mode != 1) { gravity_walk_place(racer); return; }
    Grav* g = &g_grav[s];
    float p[3];
    for (int k = 0; k < 3; k++) p[k] = rf(racer + 0x610u + 4u * (uint32_t)k);
    if (g->fresh) {
        g->fresh = 0;
        for (int k = 0; k < 3; k++) g->off[k] -= p[k];           /* it held where he was */
        const float d = g->off[0] * g->off[0] + g->off[1] * g->off[1] + g->off[2] * g->off[2];
        if (!(d < 60.0f * 60.0f)) g->off[0] = g->off[1] = g->off[2] = 0;
    }
    const float yaw = rf(racer + R_YAW), bob = 0.30f * sinf((float)(ld32(STEP) - g->since) * 0.06f);
    p[0] += g->off[0] - cosf(yaw) * g->side;                     /* side: + = to the right */
    p[1] += g->off[1] + g->height + bob;
    p[2] += g->off[2] + sinf(yaw) * g->side;
    for (int k = 0; k < 3; k++) wf(racer + R_POS + 4u * (uint32_t)k, p[k]);
}

/* patches.txt 8180FD20: the matrix he is drawn with (3 rows of 4, the draw's own copy on the stack). A diving racer lies on the
 * air: tipped forward, and into his curve. Also a moment after the dive, while he comes up. */
void gravity_draw_tilt(uint32_t racer, uint32_t matrix) {
    const int s = seat_of(racer);
    if (s < 0 || !on() || !g_grav[s].last) return;
    const Grav* g = &g_grav[s];
    const uint32_t age = ld32(STEP) - g->flash;                  /* the violet field round him, and a shock ring */
    if ((g->power > 0.02f || (g->flash && age < 30u)) && ld32(GAME_HUMAN_COUNT) < 2u) {     /* one view: which one is drawn is not known here */
        enum { CAM_VIEW = 0x81A0583Cu };                         /* cam_presets.c: the first view's matrix */
        float m[12], w[12], v[12];
        for (uint32_t k = 0; k < 12; k++) { w[k] = u32_as_f32(ld32r(matrix + 4u * k)); v[k] = rf(CAM_VIEW + 4u * k); }
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) m[4 * r + k] = v[4 * r] * w[k] + v[4 * r + 1] * w[4 + k] + v[4 * r + 2] * w[8 + k] + (k == 3 ? v[4 * r + 3] : 0.0f);
        if (g->power > 0.02f) gx_boost_aura(m, (uint32_t)(255.0f * g->power) | 1u << 8 | 1u << 10 | 40u << 12, (unsigned)s, 0, 2097152u);
        if (g->flash && age < 30u) gx_boost_aura(m, age, (unsigned)s, 0, 4096u);
    }
    if (g->lean < 0.002f) return;
    static float most = -1000.0f;
    if (most < -999.0f) { const char* e = getenv("SR_GRAVLEAN"); most = e ? (float)atof(e) : 0.0f; }
    const float ease = g->lean * g->lean * (3.0f - 2.0f * g->lean), a = (most != 0.0f ? most : rs_racer_row(racer) >= 0 ? 68.0f : 32.0f) * 3.14159265f / 180.0f * ease,   /* a board would hide him */
                 sa = sinf(a), ca = cosf(a);
    const float roll = -0.6f * g->bank * ease, sr = sinf(roll), cr = cosf(roll);
    for (uint32_t row = 0; row < 3; row++) {
        const uint32_t at = matrix + 16u * row;
        float m[3];
        for (uint32_t k = 0; k < 3; k++) m[k] = u32_as_f32(ld32r(at + 4u * k));
        const float x = m[0] * cr + m[1] * sr, y = m[1] * cr - m[0] * sr;             /* about his way, then forward */
        const float to[3] = {x, y * ca + m[2] * sa, m[2] * ca - y * sa};
        for (uint32_t k = 0; k < 3; k++) { uint32_t w; memcpy(&w, &to[k], 4); st32r(at + 4u * k, w); }
    }
}

static void stop(Cpu* c, uint32_t racer, int s, Grav* g, const char* why) {
    const float x = rf(racer + R_POS), y = rf(racer + R_POS + 4u), z = rf(racer + R_POS + 8u);
    if (g->mode == 1) {
        if (stage_flying(racer)) stage_fly_end(racer);
        g->out_speed = fminf(g->kmh, k_g.fast);
        animation(c, racer, 1u);
    } else {
        const float held = fminf(1.0f, (float)(ld32(STEP) - g->since) / (float)k_g.full);
        g->out_speed = fmaxf(k_g.out_least + (k_g.out_most - k_g.out_least) * held, fminf(g->from, k_g.out_most));
        g->fuel += 3.0f * (float)stage_scatter(x, y, z, 55.0f);
        g->flash = ld32(STEP);
        animation(c, racer, 65u);                                /* off he goes, as in a boost */
    }
    g->out = k_g.keep;
    g->spent = why[4] != 'w';                                    /* "the way ends": he goes on over the start line */
    rt_log("[gravity] step %u: player %d's %s ends (%s) at %.0f km/h, %d bursts, meter %.0f", ld32(STEP), s + 1, g->mode == 1 ? "dive" : "turn", why,
           g->out_speed, g->bursts, g->fuel);
    g->mode = 0;
}

/* once a step for each racer (extra_stages.c extra_stages_ride) */
void gravity_step(Cpu* c, uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    Grav* g = &g_grav[s];
    const uint32_t step = ld32(STEP), state = ld8(racer + R_STATE), rings = ld32(racer + R_RINGS);
    float side = 0;
    const int test = s == 0 ? test_hold(step, &side) : 0;
    const int alone = s == 0 && on() && (ld8(GAME_PLAYERS + GAME_PLAYER_SIZE + 0xBCu) || ld32(0x8021B8C0u) < 2u);   /* one player: Zero Gravity's music in versions */
    if (!on() || (ld8(racer + 0xBCu) && !test)) {
        if (alone) zg_song_step(0, 0);
        g->mode = 0; g->last = 0; g->power = 0;
        return;
    }
    if (!g->last || step - g->last > 60u || step < g->last) {    /* another race */
        memset(g, 0, sizeof *g);
        g->fuel = k_g.start;
        g->rings = rings;
    }
    g->last = step;
    const int was = g->mode == 2 || (g->mode == 1 && !g->dash);
    if (!shoes_race_started()) { if (alone) zg_song_step(0, 0); return; }
    g->lean = g->mode == 1 && g->dash ? fminf(1.0f, g->lean + 0.05f) : fmaxf(0.0f, g->lean - 0.06f);
    if (rings > g->rings) g->fuel += k_g.ring * (float)(rings - g->rings);
    g->rings = rings;
    const int trick = state >= 8 && state <= 13;
    if (g->trick && !trick && state != 3) g->fuel += k_g.trick;
    g->trick = trick;
    if (!g->mode) g->fuel += k_g.wait;
    if (g->fuel > 100.0f) g->fuel = 100.0f;

    const uint32_t pad = ld32(racer);
    const uint32_t port = (pad - GAME_PAD_BASE) / GAME_PAD_SIZE;
    int z = (ld32(pad + 8u) & PAD_Z) != 0 ? 1 : port < 8u && g_x[port] ? 2 : 0;
    if (test) z = test > 0 ? test : 0;
    else side = fmaxf(-1.0f, fminf(1.0f, (float)(int8_t)ld8(pad + 0x18u) / 72.0f));
    if (z != g->held) g->spent = 0;                              /* a button counts from when it is possible, until it is let go */
    g->held = z;
    const float kmh = rf(racer + R_SPEED) * 216.0f, x = rf(racer + R_POS), y = rf(racer + R_POS + 4u), zz = rf(racer + R_POS + 8u);
    if (z && !g->spent && !g->mode && !ld8(racer + R_RIDE) && g->fuel >= k_g.needs) {
        if (z == 2 && state == 5) {
            g->mode = 2;
            g->bank = 0;
            animation(c, racer, 1u);
            rt_log("[gravity] step %u: player %d turns, meter %.0f", step, s + 1, g->fuel);
        } else if (z == 2 && state >= 6 && state <= 13 && gravity_wall_catch(c, racer)) {
            g->fuel -= k_g.needs;
            g->flash = step;
            g->spent = 1;
            rt_log("[gravity] step %u: player %d lands on a wall, meter %.0f", step, s + 1, g->fuel);
        } else if (z == 1 && state >= 5 && state <= 7) {
            for (int k = 0; k < 3; k++) g->off[k] = rf(racer + R_POS + 4u * (uint32_t)k);
            if (stage_fly(c, racer, g->kmh = fmaxf(k_g.slow, kmh))) {
                g->mode = 1;
                g->fresh = 1;
                g->side = g->height = g->bank = 0;
                rt_log("[gravity] step %u: player %d dives at %.0f %.0f %.0f, meter %.0f", step, s + 1, g->off[0], g->off[1], g->off[2], g->fuel);
            }
        }
        if (g->mode) {
            g->since = step;
            g->fuel -= k_g.needs;
            g->from = kmh;
            g->dash = g->bursts = 0;
            g->out = 0;
        }
    }
    if (g->mode == 1) {
        const uint32_t t = step - g->since;
        if (!g->dash) {                                          /* he gathers himself, the things around him float up */
            const float f = (float)t / (float)k_g.gather;
            g->kmh = fmaxf(k_g.slow, g->from + (k_g.slow - g->from) * fminf(1.0f, 1.6f * f));
            g->height += (3.2f - g->height) * 0.05f;
            stage_float(x, y, zz, 130.0f);
            if (t >= k_g.gather) { g->dash = 1; g->kmh = k_g.slow; g->flash = step; }
        } else {
            g->fuel -= k_g.dive;
            if (g->kmh < k_g.quick) g->kmh += k_g.up1;
            else if (g->kmh < k_g.fast) g->kmh = fminf(k_g.fast, g->kmh + k_g.up2);
            else g->kmh = fmaxf(k_g.fast, g->kmh - k_g.wear);
            g->height += (1.8f - g->height) * 0.06f;
            stage_float(x, y, zz, 170.0f);                       /* it pulls in what lies ahead */
            const float yaw = rf(racer + R_YAW), v = g->kmh / 216.0f;
            if (stage_burst(x + sinf(yaw) * v * 2.0f, y, zz + cosf(yaw) * v * 2.0f, 6.5f, sinf(yaw) * v, cosf(yaw) * v)) {
                g->bursts++;
                g->kmh = fminf(k_g.top, fmaxf(k_g.burst, g->kmh + k_g.more));
                g->fuel = fminf(100.0f, g->fuel + 4.0f);
                g->flash = step;
                rt_log("[gravity] step %u: player %d's meteor burst %d, %.0f km/h", step, s + 1, g->bursts, g->kmh);
            }
        }
        const float drift = k_g.drift * fminf(1.0f, g->kmh / k_g.fast);
        g->side = fmaxf(-k_g.most, fminf(k_g.most, g->side + side * drift));
        g->bank += (side - g->bank) * 0.08f;
        for (int k = 0; k < 3; k++) if (!g->fresh) g->off[k] *= 0.975f;
        if (!g->fresh && stage_flying(racer)) gravity_ride_place(racer);
        stage_fly_speed(racer, g->kmh);
        const uint32_t pose = g->dash ? dive_pose(t) : 1u;
        if (t > 2u && ld32(racer + 0x764u) != pose) animation(c, racer, pose);     /* the ride began with its own */
        if (g->fuel <= 0.0f) { g->fuel = 0; stop(c, racer, s, g, "meter empty"); }
        else if (g->dash && z != 1 && t > k_g.gather + 15u) stop(c, racer, s, g, "let go");
        else if (t > 3u && !stage_flying(racer)) stop(c, racer, s, g, "the way ends");
    } else if (g->mode == 2) {
        const uint32_t t = step - g->since;
        if (t > k_g.free) g->fuel -= k_g.hold;
        g->bank += (side - g->bank) * 0.16f;                     /* the turn comes in softly */
        const float yaw = rf(racer + R_YAW) - g->bank * k_g.turn_rad, slow = fmaxf(k_g.turn_kmh, g->from * (1.0f - (float)t / (float)k_g.brake));
        wf(racer + R_YAW, yaw);
        wf(racer + 0x1FCu, yaw);
        if (kmh > slow) wf(racer + R_SPEED, slow / 216.0f);
        stage_float(x, y, zz, 55.0f);
        if (g->fuel <= 0.0f || z != 2 || state != 5) {
            if (g->fuel < 0) g->fuel = 0;
            stop(c, racer, s, g, state != 5 ? "off the road" : z != 2 ? "let go" : "meter empty");
        }
    } else if (g->out) {                                         /* he shoots off, or comes down with speed */
        g->out--;
        if (state >= 5 && state <= 7 && kmh < g->out_speed) wf(racer + R_SPEED, g->out_speed / 216.0f);
        if (state < 5) g->out = 0;
    }
    const int holds = g->mode == 2 || (g->mode == 1 && !g->dash);
    g->power += ((holds ? 1.0f : g->mode == 1 ? 0.22f : 0.0f) - g->power) * 0.12f;
    if (alone) zg_song_step(holds, was && !holds);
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
