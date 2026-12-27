/* Zero Gravity's two gravity moves, for players on the stages converted from it only (extra_stages.c; user, 2026-12-27).
 *
 * A meter of its own at the left of the screen and two buttons (user, same day):
 *   Gravity Dive, Z: the racer flies along the course above the road, steering from side to side, for as long as the button is
 *     held and the meter lasts. Its own song plays meanwhile. On these stages Z does nothing else (emerald_form.c).
 *   Gravity turn, X: he slows down and the stick turns him on the spot; letting go shoots him off that way. X does not boost on
 *     these stages (gravity_pad takes it out of the input; B boosts).
 * The meter fills with rings, tricks and, slowly, by itself. The numbers in k_g are ours, tuned for Riders' speeds: only the
 * meter's length (100) and the song are known from Zero Gravity.
 *
 * What he has in the meter is kept here, not in game memory: off in online rooms. SR_GRAVITY=0: off.
 * SR_GRAVTEST=d960+200,l1300+40 (tests): at step 960 player 1 holds Z for 200 steps, at 1300 X with the stick to the left
 * (l, r) for 40; also when the game drives him. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "runtime.h"
#include "settings.h"
#include "voice_bank.h"

static const struct {
    float start, ring, trick, wait;      /* the meter at GO; for a ring, a trick, a step of waiting */
    float dive_needs, dive, dive_kmh;    /* to begin; a step; the speed */
    float rise, side, side_most;         /* above the course line; sideways a step at full stick, at most */
    float turn_needs, turn, turn_rad;    /* to begin; a step; radians a step at full stick */
    float turn_kmh, out_kmh;             /* while turning, and the speed he leaves with (at least) */
    uint32_t turn_most, out;             /* steps a turn lasts at most; steps the speed is kept afterwards */
} k_g = {50.0f, 1.5f, 15.0f, 0.02f, 15.0f, 0.28f, 300.0f, 1.4f, 0.30f, 8.0f, 8.0f, 0.22f, 0.050f, 70.0f, 235.0f, 75u, 25u};

enum { R_POS = 0x1E4, R_YAW = 0x1F4, R_SPEED = 0xAAC, R_STATE = 0x1034, R_RINGS = 0xB98, R_RIDE = 0x1032, PAD_Z = 0x800 };
#define STEP 0x8021BB64u
typedef struct {
    float fuel, off[3], side, height;    /* off: from the line to where he was when the dive began, fading */
    int mode, held, spent, fresh, trick;       /* mode 1 dive, 2 turn */
    uint32_t last, since, rings, out;
    float lean, bank;                    /* how far he lies, 0-1; the stick, eased */
    float out_speed, kmh;                /* kmh: the dive's speed now */
} Grav;
static Grav g_grav[8];
static int g_song;                       /* its sound's number, 0 = none */
static volatile float g_song_level;      /* how far the stage's own song is turned down */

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

static void song(int s, int playing) {
    static int tried;
    if (!tried && playing) {
        char path[1024];
        tried = 1;
        char loop[64];
        float from = 0.0f, to = 1000.0f;
        const int stage = ld8(0x81A16CABu);
        if (mods_stage_text(stage, "gravity_loop", loop, sizeof loop)) sscanf(loop, "%f %f", &from, &to);
        g_song = mods_stage_file(stage, "gravity_song", path, sizeof path) ? voice_bank_effect_load(path, -1.0f, from, to) : 0;
        if (!g_song) rt_log("[gravity] no song for the dive");
    }
    if (g_song && playing) voice_bank_sound_keep(s, g_song);
}
/* audio_out.c, once a sound frame (5 ms): what the stage's song is turned down to during a dive */
float gravity_music(void) {
    static float now = 1.0f;
    int zg_menu_song(void);                                       /* zg_menu.c: its own song plays instead */
    now += ((zg_menu_song() ? 0.0f : 1.0f - g_song_level) - now) * 0.03f;
    return now;
}

/* A diving racer is beside and above the course line. The ride puts him on the line (patches.txt 818E383C), and so does the
 * racer's own step before the camera looks at him: both places call this. +0x610 is where the line is now. */
void gravity_ride_place(uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0 || g_grav[s].mode != 1) return;
    Grav* g = &g_grav[s];
    float p[3];
    for (int k = 0; k < 3; k++) p[k] = rf(racer + 0x610u + 4u * (uint32_t)k);
    if (g->fresh) {
        g->fresh = 0;
        for (int k = 0; k < 3; k++) g->off[k] -= p[k];           /* it held where he was */
        const float d = g->off[0] * g->off[0] + g->off[1] * g->off[1] + g->off[2] * g->off[2];
        if (!(d < 60.0f * 60.0f)) g->off[0] = g->off[1] = g->off[2] = 0;
    }
    const float yaw = rf(racer + R_YAW), bob = 0.35f * sinf((float)(ld32(STEP) - g->since) * 0.06f);
    p[0] += g->off[0] - cosf(yaw) * g->side;                     /* side: + = to the right */
    p[1] += g->off[1] + g->height + bob;
    p[2] += g->off[2] + sinf(yaw) * g->side;
    for (int k = 0; k < 3; k++) wf(racer + R_POS + 4u * (uint32_t)k, p[k]);
}

/* patches.txt 8180FD20: the matrix he is drawn with (3 rows of 4, the draw's own copy on the stack). A diving racer lies on the
 * air: tipped forward, and into his curve. Also a moment after the dive, while he comes up. */
void gravity_draw_tilt(uint32_t racer, uint32_t matrix) {
    const int s = seat_of(racer);
    if (s < 0 || g_grav[s].lean < 0.002f || !on()) return;
    const Grav* g = &g_grav[s];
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
    if (g->mode == 1) {
        if (stage_flying(racer)) stage_fly_end(racer);
        g->out_speed = fminf(g->kmh, 250.0f);
        animation(c, racer, 1u);
        g_song_level = 0.0f;
    } else g->out_speed = fmaxf(k_g.out_kmh, g->out_speed);
    g->out = k_g.out;
    g->spent = why[4] != 'w';                                    /* "the way ends": he goes on over the start line */
    rt_log("[gravity] step %u: player %d's %s ends (%s), meter %.0f", ld32(STEP), s + 1, g->mode == 1 ? "dive" : "turn", why, g->fuel);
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
    if (!on() || (ld8(racer + 0xBCu) && !test)) { if (g->mode == 1) g_song_level = 0.0f; g->mode = 0; g->last = 0; return; }
    if (!g->last || step - g->last > 60u) {                      /* another race */
        memset(g, 0, sizeof *g);
        g->fuel = k_g.start;
        g->rings = rings;
        if (s == 0) g_song_level = 0.0f;
    }
    g->last = step;
    if (!shoes_race_started()) return;
    g->lean = g->mode == 1 ? fminf(1.0f, g->lean + 0.035f) : fmaxf(0.0f, g->lean - 0.06f);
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
    const int pressed = z && !g->spent;
    if (pressed && !g->mode && !ld8(racer + R_RIDE)) {
        if (z == 2) {
            if (state != 5 || g->fuel < k_g.turn_needs) goto on;
            g->mode = 2;
            g->since = step;
            g->out_speed = rf(racer + R_SPEED) * 216.0f;
            rt_log("[gravity] step %u: player %d turns, meter %.0f", step, s + 1, g->fuel);
        } else if (state >= 5 && state <= 7 && g->fuel >= k_g.dive_needs) {
            for (int k = 0; k < 3; k++) g->off[k] = rf(racer + R_POS + 4u * (uint32_t)k);
            const float kmh = rf(racer + R_SPEED) * 216.0f;
            if (stage_fly(c, racer, g->kmh = fmaxf(120.0f, fminf(kmh, k_g.dive_kmh)))) {
                g->mode = 1;
                g->since = step;
                g->fresh = 1;
                g->side = g->height = g->bank = 0;
                g->out = 0;
                rt_log("[gravity] step %u: player %d dives at %.0f %.0f %.0f, meter %.0f", step, s + 1, g->off[0], g->off[1], g->off[2], g->fuel);
            }
        }
    }
on:
    if (g->mode == 1) {
        g->fuel -= k_g.dive;
        g->side = fmaxf(-k_g.side_most, fminf(k_g.side_most, g->side + side * k_g.side));
        g->bank += (side - g->bank) * 0.08f;
        g->height += (k_g.rise - g->height) * 0.06f;
        for (int k = 0; k < 3; k++) if (!g->fresh) g->off[k] *= 0.965f;
        if (!g->fresh && stage_flying(racer)) gravity_ride_place(racer);
        g->kmh += (k_g.dive_kmh - g->kmh) * 0.035f;
        stage_fly_speed(racer, g->kmh);
        if (step - g->since > 2u && ld32(racer + 0x764u) != dive_pose(step - g->since)) animation(c, racer, dive_pose(step - g->since));    /* the ride began with its own */
        song(s, 1);
        g_song_level = g_song ? 1.0f : 0.0f;
        if (g->fuel <= 0.0f) { g->fuel = 0; stop(c, racer, s, g, "meter empty"); }
        else if (z != 1 && step - g->since > 20u) stop(c, racer, s, g, "let go");
        else if (step - g->since > 3u && !stage_flying(racer)) stop(c, racer, s, g, "the way ends");
    } else if (g->mode == 2) {
        g->fuel -= k_g.turn;
        const float v = rf(racer + R_SPEED) * 216.0f, yaw = rf(racer + R_YAW) - side * k_g.turn_rad;
        wf(racer + R_YAW, yaw);
        wf(racer + 0x1FCu, yaw);
        if (v > k_g.turn_kmh) wf(racer + R_SPEED, fmaxf(k_g.turn_kmh, v * 0.93f) / 216.0f);
        if (g->fuel <= 0.0f || z != 2 || state != 5 || step - g->since > k_g.turn_most) {
            if (g->fuel < 0) g->fuel = 0;
            stop(c, racer, s, g, state != 5 ? "off the road" : z != 2 ? "let go" : "time or meter");
        }
    } else if (g->out) {                                         /* he shoots off, or comes down with speed */
        g->out--;
        if (state >= 5 && state <= 7 && rf(racer + R_SPEED) * 216.0f < g->out_speed) wf(racer + R_SPEED, g->out_speed / 216.0f);
        if (state < 5) g->out = 0;
    }
}

/* the meter (gx_gravity_hud.h): 0 = none to show */
int gravity_meter(unsigned seat, float* fill, int* busy, int* ready) {
    if (seat >= 8 || !on() || !g_grav[seat].last || !shoes_race_started()) return 0;
    const Grav* g = &g_grav[seat];
    if (ld32(STEP) - g->last > 4u) return 0;
    *fill = g->fuel / 100.0f;
    *busy = g->mode;
    *ready = g->fuel >= k_g.dive_needs;
    return 1;
}
