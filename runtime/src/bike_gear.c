/* Added bikes (gear/<Name>/gear.ini kind = bike; user, 2026-12-28: Shadow's motorcycle, model and riding animations by DHedge).
 * The gear is a copy of one of the game's bikes, with its statistics, rules, tricks and grinds. What is ours is picture and sound:
 *  - ride.rrbike (tools/bike_dark_rider.py): how the rider sits on it, leans, drifts, waits and lifts the front wheel, and where
 *    the bike is under him. Shown while he rides (state 5); in the air, on rails and in every other state the game's own motion.
 *  - parts.txt: the fork turns with the bend, the wheels with the speed.
 *  - engine.txt with its loops (bike_engine.h: six gears), start.wav, skid.wav (a long, even loop) and land.wav, in place of the gear's own
 *    humming: the starter runs over into the engine.
 * A machine (machine.rrmech, mech_pose.h: Tails' Cyclone) moves by itself and has its rider in a seat all the time: hum.wav instead of the engine, step.wav,
 *    start.wav = it folds onto its wheels, unfold.wav = back on its feet.
 * Nothing here changes game memory; speed = <factor> in gear.ini is char_slots.c's. */
#include "runtime.h"
#include "bike_gear.h"
#include "bike_engine.h"
#include "game_addrs.h"
#include "rr_math.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* + is to the right on the screen: stick, lean, trail and the fork */
/* the clips' left is the game's right (user, 2026-12-28: "Turning right leans him left"): the names here are what is seen */
enum { RIDE, GRIP_R, GRIP_L, DRIFT_R, DRIFT_L, WAIT, WHEELIE, BOOST, CLIPS };
enum { STEP = 0x8021BB64, R_YAW = 0x1F4, R_ACTION = 0xA28, R_SPEED = 0xAAC, R_STATE = 0x1034 };
int registry_gear_index(int gear);
int char_slots_gear_kind(int gear);
const char* registry_gear_name(int gear);
int custom_racer_dir(const char* kind, const char* name, char* out, size_t n);
int shoes_race_started(void);
int shoes_countdown_active(void);
int racer_drifts(uint32_t racer);  /* rr_anim.c */

typedef struct { float* s; int n; } Wav;
typedef struct {
    int gear, ok, n[CLIPS];
    float* d[CLIPS];
    float radius;
    BikeFit fit;
    EngineLoop engine[ENGINE_LOOPS];
    int loops;
    Wav start, skid, land, hum, unfold, step;   /* the last three: a machine's (start: it folds onto its wheels) */
} Bike;
static Bike g_bike[4];
static int g_nbikes;
static float rf(uint32_t a) { return u32_as_f32(ld32(a)); }
static float smooth(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }

static Wav wav(const char* dir, const char* name) {  /* 32 kHz, one channel, 16 bits: as the tool writes them */
    char p[600];
    uint8_t h[44];
    Wav w = {0};
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE* f = fopen(p, "rb");
    if (!f) return w;
    if (fread(h, 44, 1, f) == 1 && !memcmp(h, "RIFF", 4) && !memcmp(h + 36, "data", 4) && h[22] == 1 && h[34] == 16) {
        const uint32_t n = (h[40] | h[41] << 8 | h[42] << 16 | (uint32_t)h[43] << 24) / 2;
        int16_t* s = n && n < 32000u * 60u ? malloc(2 * n) : NULL;
        if (s && fread(s, 2, n, f) == n && (w.s = malloc(sizeof(float) * n)) != NULL) {
            for (uint32_t i = 0; i < n; i++) w.s[i] = (float)s[i] / 32768.0f;
            w.n = (int)n;
        }
        free(s);
    }
    fclose(f);
    return w;
}
static Bike* bike_of(int gear) {
    for (int i = 0; i < g_nbikes; i++) if (g_bike[i].gear == gear) return g_bike[i].ok ? &g_bike[i] : NULL;
    if (g_nbikes == 4 || char_slots_gear_kind(gear) != 2) return NULL;
    Bike* b = &g_bike[g_nbikes];
    char dir[512], p[600], magic[4], line[160];
    uint32_t h[2] = {0, 0};
    memset(b, 0, sizeof *b);
    b->gear = gear;
    b->radius = 0.26f;
    const char* name = registry_gear_name(gear);
    if (name && custom_racer_dir("gear", name, dir, sizeof dir)) {
        snprintf(p, sizeof p, "%s/ride.rrbike", dir);
        FILE* f = fopen(p, "rb");
        int ok = f && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RBK1", 4) && fread(h, 8, 1, f) == 1 && h[0] == CLIPS && h[1] == BIKE_ROW;
        for (int c = 0; ok && c < CLIPS; c++) {
            uint32_t n = 0;
            float fps = 0;
            ok = fread(&n, 4, 1, f) == 1 && fread(&fps, 4, 1, f) == 1 && n > 0 && n < 4096 && (b->d[c] = malloc(sizeof(float) * BIKE_ROW * n)) != NULL &&
                 fread(b->d[c], sizeof(float) * BIKE_ROW, n, f) == n;
            for (uint32_t k = 0; ok && k < BIKE_ROW * n; k++) ok = isfinite(b->d[c][k]);
            b->n[c] = (int)n;
        }
        if (f) fclose(f);
        snprintf(p, sizeof p, "%s/parts.txt", dir);
        if ((f = fopen(p, "r")) != NULL) {
            while (fgets(line, sizeof line, f)) {
                sscanf(line, "radius %f", &b->radius);
                sscanf(line, "fork %f %f %f %f %f %f", b->fit.fork, b->fit.fork + 1, b->fit.fork + 2, b->fit.fork + 3, b->fit.fork + 4, b->fit.fork + 5);
                sscanf(line, "rear %f %f %f", b->fit.rear, b->fit.rear + 1, b->fit.rear + 2);
                BikeFit* t = &b->fit;
                sscanf(line, "native %f %f %f", &t->native[0], &t->native[1], &t->native[2]);
                sscanf(line, "held %f %f %f", &t->held[0], &t->held[1], &t->held[2]);
                sscanf(line, "hold %f %f %f %f %f %f %f", &t->hold[0], &t->hold[1], &t->hold[2], &t->turn[0], &t->turn[1], &t->turn[2], &t->turn[3]);
                sscanf(line, "foot %f %f %f", &t->foot[0], &t->foot[1], &t->foot[2]);
                sscanf(line, "lift %f", &t->lift);
                sscanf(line, "pipe %f %f %f", &t->pipe[0], &t->pipe[1], &t->pipe[2]);
                sscanf(line, "hips %f %f %f", &t->hips[0], &t->hips[1], &t->hips[2]);
                sscanf(line, "rest %f %f %f", &t->rest[0], &t->rest[1], &t->rest[2]);
            }
            fclose(f);
        }
        snprintf(p, sizeof p, "%s/engine.txt", dir);
        if ((f = fopen(p, "r")) != NULL) {
            while (fgets(line, sizeof line, f) && b->loops < ENGINE_LOOPS) {
                char file[80];
                float rate;
                int turn;
                if (line[0] == '#' || sscanf(line, "%79s %f %d", file, &rate, &turn) != 3 || !(rate > 0) || turn < 16) continue;
                const Wav w = wav(dir, file);
                if (w.n >= 2 * turn) b->engine[b->loops++] = (EngineLoop){w.s, w.n - w.n % turn, turn, rate};
            }
            fclose(f);
        }
        b->fit.mech = mech_load(dir);
        b->start = wav(dir, "start.wav"); b->skid = wav(dir, "skid.wav"); b->land = wav(dir, "land.wav");
        if (b->fit.mech) { b->hum = wav(dir, "hum.wav"); b->unfold = wav(dir, "unfold.wav"); b->step = wav(dir, "step.wav"); }
        b->ok = ok;
        rt_log("[bike] %s: ride %s, engine %d loops", name, ok ? "loaded" : "not usable", b->loops);
    }
    g_nbikes++;
    return b->ok ? b : NULL;
}
static int seat_of(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    return d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? (int)(d / GAME_PLAYER_SIZE) : -1;
}
int bike_gear_on(uint32_t racer) {
    if (seat_of(racer) < 0) return 0;
    const int gear = (int)ld8(racer + 0xBBu);
    return registry_gear_index(gear) >= 0 && bike_of(gear) != NULL;
}
int mech_racer(uint32_t racer) { return bike_gear_on(racer) && bike_of((int)ld8(racer + 0xBBu))->fit.mech != NULL; }
const BikeFit* bike_fit(uint32_t racer) {
    const Bike* b = bike_of((int)ld8(racer + 0xBBu));
    return b ? &b->fit : NULL;
}

/* ---- how he looks ---- */
static void mix(float* a, const float* b, float u) {
    if (u <= 0.0f) return;
    for (int k = 0; k < BIKE_ROW; k++) {
        if ((k >= 3 && k < 35) || (k >= 68 && k < 72)) { if ((k - (k < 35 ? 3 : 68)) % 4 == 0) rr_q_slerp(a + k, a + k, b + k, u); }
        else a[k] += (b[k] - a[k]) * u;
    }
    for (int v = 35; v < 65; v += 3) {
        const float l = sqrtf(a[v] * a[v] + a[v + 1] * a[v + 1] + a[v + 2] * a[v + 2]);
        if (l > 1e-5f) for (int k = 0; k < 3; k++) a[v + k] /= l;
    }
}
static void frame(const Bike* b, int c, float x, int loop, float* out) {
    const int n = b->n[c];
    x = loop ? fmodf(x, (float)n) : fminf(x, (float)(n - 1));
    const int i = (int)x < n ? (int)x : n - 1, j = i + 1 < n ? i + 1 : loop ? 0 : n - 1;
    memcpy(out, b->d[c] + BIKE_ROW * i, sizeof(float) * BIKE_ROW);
    mix(out, b->d[c] + BIKE_ROW * j, x - (float)(int)x);
}
/* the engine as the sound thread wants it */
typedef struct { float turns, load, cut, gain, skid, slide; uint32_t starts, lands, unfolds, steps; uint64_t at; const Bike* bike; } Sound;
static volatile int g_any;
static Sound g_sound[8];
static struct {
    uint32_t step, state, charged, boost;
    float course, trail, lean, lean_v;
    float w, side, drift, up, wheelie, wait, dash, spin, kick;
    EngineState engine;
    float pipes, burns;  /* the fire: from the exhausts, on the road */
    int seen, was_boost, running;
    MechIn mech;
    uint32_t still;
    float was[2], ahead;            /* a machine on foot: where he was, 1 ahead .. -1 back */
    int feet;
    BikeLook look;
} g_ride[8];
static float ease(float v, float to, float up, float down) { return v < to ? fminf(to, v + up) : fmaxf(to, v - down); }
static float stick(uint32_t racer, uint32_t* held) {
    const uint32_t pad = ld32(racer);
    *held = 0;
    if (pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 4 * GAME_PAD_SIZE) return 0.0f;
    *held = ld32(pad + 8u);
    const int x = (int8_t)ld8(pad + 0x18u);
    return x > 8 ? fminf(1.0f, (float)(x - 8) / 38.0f) : x < -8 ? fmaxf(-1.0f, (float)(x + 8) / 38.0f) : 0.0f;
}
/* chaos_step, every racer once a step. Out of air he goes on on foot (state 25) and the game takes only 1 km/h a step from him when the stick is let go:
 * three to four seconds from a motorcycle's speed, "as if he is still on the bike" (user, 2026-12-29). Here about one second. Offline, people only. */
void bike_on_foot(uint32_t racer) {
    int netplay_in_session(void);
    if (ld8(racer + R_STATE) != 25u || ld8(racer + 0xBCu) || netplay_in_session() || !bike_gear_on(racer)) return;
    const uint32_t pad = ld32(racer);
    if (pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 4 * GAME_PAD_SIZE) return;
    const int x = (int8_t)ld8(pad + 0x18u), y = (int8_t)ld8(pad + 0x19u);
    const float v = rf(racer + R_SPEED);
    if (x > 20 || x < -20 || y > 20 || !(v > 0.0f)) return;
    st32(racer + R_SPEED, f32_as_u32(fmaxf(0.0f, v - 2.2f / 216.0f)));
}
int bike_hands_full(uint32_t racer) { return ld8(racer + R_STATE) != 0x15u && bike_gear_on(racer); }
/* a machine: on its feet before the line, out of air and when it has stood a while, else on its wheels */
static void mech_step(int s, const Mech* m, float n, uint32_t state, float v, float kmh) {
    MechIn* k = &g_ride[s].mech;
    g_ride[s].still = kmh < 8.0f ? g_ride[s].still + (uint32_t)n : 0u;
    int cyclone_hops(uint32_t racer);                       /* cyclone_fly.h */
    const int feet = state <= 1u || state == 25u || cyclone_hops(GAME_PLAYERS + (uint32_t)s * GAME_PLAYER_SIZE) || (state == 5u && g_ride[s].still > 45u);
    const float before = k->phase;
    if (feet != g_ride[s].feet) { if (shoes_race_started()) { if (feet) g_sound[s].unfolds++; else g_sound[s].starts++; } g_ride[s].feet = feet; }
    k->fold = ease(k->fold, feet ? 0.0f : 1.0f, n / 42.0f, n / 34.0f);
    k->step = ease(k->step, kmh > 4.0f ? 1.0f : 0.0f, n / 12.0f, n / 12.0f);
    /* long heavy steps: about a second for two of them as it sets off, half of that at its fastest on foot; backwards when it goes backwards
     * (his speed has no sign: where he was a step ago has) */
    const uint32_t me = GAME_PLAYERS + (uint32_t)s * GAME_PLAYER_SIZE;
    const float yaw = rf(me + R_YAW), x = rf(me + 0x1E4u), z = rf(me + 0x1ECu), go = (x - g_ride[s].was[0]) * sinf(yaw) + (z - g_ride[s].was[1]) * cosf(yaw);
    g_ride[s].was[0] = x; g_ride[s].was[1] = z;
    if (kmh > 4.0f && isfinite(go) && fabsf(go) > 0.004f * n) g_ride[s].ahead = ease(g_ride[s].ahead, go < 0 ? -1.0f : 1.0f, n / 5.0f, n / 5.0f);
    k->phase = fmodf(k->phase + 1.0f + n * g_ride[s].ahead * (0.0150f + 0.0190f * smooth(kmh / 70.0f)) * k->step, 1.0f);
    if (k->fold < 0.4f && k->step > 0.5f && (int)(2.0f * before + 0.5f) != (int)(2.0f * k->phase + 0.5f)) g_sound[s].steps++;   /* a foot comes down */
    k->spin = fmodf(k->spin + n * fmaxf(-0.48f, fminf(0.48f, (isfinite(v) ? v : 0.0f) / m->radius)), 6.2831853f);
    const float want = fmaxf(-1.0f, fminf(1.0f, 0.5f * g_ride[s].lean / 0.40f + g_ride[s].drift));
    for (int i = 0; i < (int)n && i < 30; i++) { k->side_v += (want - k->side) * 0.0145f - k->side_v * 0.225f; k->side += k->side_v; }   /* a heavy machine: over half a second into a drift and out of it */
    k->kick = fmaxf(0.0f, k->kick - n / 30.0f);
}
void mech_kick(int seat) { if (seat >= 0 && seat < 8) g_ride[seat].mech.kick = 1.0f; }
/* where a point of it is, from its road place: part = MECH_BODY ...; at as in gear.glb */
int mech_point(uint32_t racer, int part, const float at[3], float out[3]) {
    const int s = seat_of(racer);
    if (s < 0 || !bike_gear_on(racer) || !bike_fit(racer)->mech || !g_ride[s].seen) return 0;
    const float* m = g_ride[s].look.part[part];
    for (int r = 0; r < 3; r++) out[r] = m[4 * r] * at[0] + m[4 * r + 1] * at[1] + m[4 * r + 2] * at[2] + m[4 * r + 3];
    return 1;
}
int cyclone_flying(uint32_t racer, float* pitch, float* bank);  /* cyclone_fly.h */
const BikeLook* bike_look(uint32_t racer) {
    const int s = seat_of(racer);
    const Bike* b = s < 0 ? NULL : bike_of((int)ld8(racer + 0xBBu));
    if (!b) return NULL;
    const uint32_t step = ld32(STEP), state = ld8(racer + R_STATE), action = ld32(racer + R_ACTION);
    const int started = shoes_race_started(), counting = shoes_countdown_active(), fresh = !g_ride[s].seen || step - g_ride[s].step > 30u;
    if (fresh) { memset(&g_ride[s], 0, sizeof g_ride[s]); g_ride[s].seen = 1; g_ride[s].step = step - 1u; g_ride[s].state = state; }
    const uint32_t dt = step - g_ride[s].step;
    if (dt) {
        uint32_t held;
        const float x = stick(racer, &held), v = rf(racer + R_SPEED), kmh = isfinite(v) ? fabsf(v) * 216.0f : 0.0f, n = (float)dt;
        const int riding = state == 5u, flies = b->fit.mech && cyclone_flying(racer, NULL, NULL), boost = (action & 0x400u) != 0 || flies, drifting = riding && racer_drifts(racer);
        g_ride[s].w = ease(g_ride[s].w, riding ? 1.0f : 0.0f,  /* before the start line he is on foot beside it, as the game has it (user, 2026-12-29) */
                            n / 10.0f, n / 7.0f);
        if (fresh) g_ride[s].w = riding;
        const float d = drifting ? (action & 1u ? -1.0f : 1.0f) : 0.0f;
        g_ride[s].side = ease(g_ride[s].side, drifting ? d : x, n / 9.0f, n / 9.0f);
        g_ride[s].drift = ease(g_ride[s].drift, d, n / 11.0f, n / 11.0f);
        g_ride[s].charged = riding && started && (held & 1u) ? g_ride[s].charged + dt : 0u;
        g_ride[s].wheelie = ease(g_ride[s].wheelie, g_ride[s].charged > 5u && !drifting ? 1.0f : 0.0f, n / 16.0f, n / 10.0f);
        g_ride[s].wait = ease(g_ride[s].wait, kmh < 12.0f ? 1.0f : 0.0f, n / 20.0f, n / 12.0f);
        if (boost && !g_ride[s].was_boost && riding) g_ride[s].boost = step;
        g_ride[s].was_boost = boost;
        const uint32_t since = step - g_ride[s].boost;
        g_ride[s].dash = ease(g_ride[s].dash, 0 && since < (uint32_t)b->n[BOOST] ? 1.0f : 0.0f, n / 6.0f, n / 12.0f);
        /* a boost starts with a wheelie of a second and a half (user, 2026-12-29); a little lower in a bend */
        enum { WHEELIE_STEPS = 90, WHEELIE_DOWN = 20 };  /* the front wheel is on the road again after WHEELIE_STEPS */
        g_ride[s].up = ease(g_ride[s].up, riding && boost && since < WHEELIE_STEPS - WHEELIE_DOWN ? (drifting ? 0.8f : 1.0f) : 0.0f, n / 14.0f, n / (float)WHEELIE_DOWN);
        g_ride[s].spin = fmodf(g_ride[s].spin + n * fmaxf(-0.48f, fminf(0.48f, v / b->radius)), 6.2831853f);
        if (!isfinite(g_ride[s].spin)) g_ride[s].spin = 0;
        /* a motorcycle in a bend (user, 2026-12-29: it turned about its middle like a hoverboard, upright, the front wheel straight): the
         * rear wheel runs on along the course of a moment ago, the front wheel shows the way, and bike and rider lie into it. The mod's
         * own clips turn it by 5 degrees only: the rest comes from the other game there. */
        const float yaw = rf(racer + R_YAW);
        if (fresh || !isfinite(g_ride[s].course)) g_ride[s].course = yaw;
        float off = isfinite(yaw) ? remainderf(yaw - g_ride[s].course, 6.2831853f) : 0.0f;
        if (fabsf(off) > 1.2f) off = 0.0f;                                 /* put back on the track, or turned round by the course */
        off *= powf(0.955f, n);
        off = fmaxf(-0.42f, fminf(0.42f, off));                             /* to the right his course falls */
        g_ride[s].course = yaw - off;
        g_ride[s].trail = riding ? -off * smooth(kmh / 40.0f) : g_ride[s].trail * powf(0.85f, n);
        const float bend = fmaxf(-1.0f, fminf(1.0f, 0.65f * x - 0.35f * off / 0.26f)), over = riding ? bend * smooth(kmh / 110.0f) * (drifting ? 0.20f : 0.50f) : 0.0f;
        for (uint32_t i = 0; i < dt && i < 30u; i++) {                     /* it falls into the lean and comes up again with some weight */
            g_ride[s].lean_v += (over - g_ride[s].lean) * 0.020f - g_ride[s].lean_v * 0.25f;
            g_ride[s].lean += g_ride[s].lean_v;
        }
        g_ride[s].pipes = ease(g_ride[s].pipes, boost && started ? 1.0f : 0.0f, n / 5.0f, n / 12.0f);
        g_ride[s].burns = ease(g_ride[s].burns, (riding || state == 16u) && started && (boost || (drifting && kmh > 40.0f)) ? 1.0f : 0.0f, n / 5.0f, n / 10.0f);
        if (b->fit.mech) mech_step(s, b->fit.mech, n, state, v, kmh);
        /* sound */
        const int air = state >= 6u && state <= 13u, rail = state == 18u;
        if (!started && counting) {                                        /* he plays with the throttle while he waits */
            g_ride[s].kick = fmaxf(0.0f, g_ride[s].kick - n / 26.0f);
            if (held & 3u) g_ride[s].kick = 1.0f;
        }
        Sound* o = &g_sound[s];
        static int all = -1;  /* SR_GRINDTEST (tests): a racer the game drives is heard too */
        if (all < 0) all = getenv("SR_GRINDTEST") != NULL;
        const int heard = (started || counting) && (all || !ld8(racer + 0xBCu)) && !race_phase_finished();
        if (heard && !g_ride[s].running) { if (!b->fit.mech) o->starts++; engine_start(&g_ride[s].engine, kmh); }
        const EngineInput in = {.kmh = kmh, .throttle = smooth(g_ride[s].kick), .boost = boost, .air = air, .drift = drifting && kmh > 40.0f,
                                .grid = !started && counting, .ride = riding || air || rail || state == 16u};
        engine_step(&g_ride[s].engine, &in, n);
        g_ride[s].running = heard;
        if (heard && started && state == 5u && g_ride[s].state >= 6u && g_ride[s].state <= 13u) o->lands++;
        o->bike = b;
        o->turns = g_ride[s].engine.turns;
        o->load = g_ride[s].engine.load;
        o->cut = g_ride[s].engine.cut;
        o->gain = !heard ? 0.0f : (0.46f + 0.16f * fminf(1.0f, kmh / 250.0f)) * (rail ? 0.55f : 1.0f);
        o->skid = heard && drifting && kmh > 40.0f ? 0.22f + 0.16f * fminf(1.0f, kmh / 200.0f) : 0.0f;
        if (b->fit.mech) o->skid = 0;                       /* no scream of tyres (user, 2026-12-30) */
        if (b->fit.mech) {                                  /* its engine: the pitch goes with the speed, the boost opens it */
            const float f = g_ride[s].mech.fold;
            o->turns = 0.58f + 0.12f * f + 0.42f * fminf(1.2f, kmh / 250.0f) + 0.14f * g_ride[s].pipes;
            o->gain = !heard ? 0.0f : (0.13f + f * (0.13f + 0.14f * fminf(1.0f, kmh / 220.0f)) + 0.22f * g_ride[s].pipes) * (rail ? 0.6f : 1.0f);
        }
        o->slide = 0.88f + 0.20f * fminf(1.0f, kmh / 220.0f) + 0.05f * fabsf(g_ride[s].side);  /* the faster, the higher it screams */
        o->at = platform_now_ns();
        g_any = 1;
        g_ride[s].state = state;
        g_ride[s].step = step;
    }
    BikeLook* k = &g_ride[s].look;
    float r[BIKE_ROW];
    k->w = smooth(g_ride[s].w);
    k->spin = g_ride[s].spin;
    const float t = (float)(step % 36000u), side = g_ride[s].side, dr = g_ride[s].drift;
    frame(b, RIDE, t, 1, k->row);
    if (g_ride[s].wait > 0.0f) { frame(b, WAIT, t, 1, r); mix(k->row, r, smooth(g_ride[s].wait)); }
    if (fabsf(side) > 0.01f) { frame(b, side < 0 ? GRIP_L : GRIP_R, t, 1, r); mix(k->row, r, smooth(fabsf(side)) * (1.0f - g_ride[s].wait)); }
    if (b->fit.mech) { const float m = g_ride[s].mech.side; frame(b, RIDE, t, 1, k->row); if (fabsf(m) > 0.01f) { frame(b, m < 0 ? DRIFT_L : DRIFT_R, t, 1, r); mix(k->row, r, fminf(1.0f, fabsf(m))); } }   /* he goes with his machine */
    if (g_ride[s].dash > 0.0f) { frame(b, BOOST, (float)(step - g_ride[s].boost), 0, r); mix(k->row, r, smooth(g_ride[s].dash)); }
    if (g_ride[s].wheelie > 0.0f) { frame(b, WHEELIE, t, 1, r); mix(k->row, r, 0.55f * smooth(g_ride[s].wheelie)); }
    if (!b->fit.mech && fabsf(dr) > 0.01f) { frame(b, dr < 0 ? DRIFT_L : DRIFT_R, t, 1, r); mix(k->row, r, smooth(fabsf(dr)) * (1.0f - 0.65f * smooth(g_ride[s].up))); }  /* a wheelie leans into the bend, it does not slide */
    if (b->fit.mech) {                                      /* he sits in it all the time; it leans by itself */
        k->w = 1.0f;
        k->mech = g_ride[s].mech;
        k->mech.time = t;
        mech_pose(b->fit.mech, &k->mech, k->part);
        k->lean = 0.35f * g_ride[s].lean * g_ride[s].mech.fold;
        k->trail = k->turn = 0;                             /* its own clips turn it into the bend; a motorcycle's tail would take the nose out again */
        k->rear_up = 0.30f * smooth(g_ride[s].up) * 0.44f;
        float pitch = 0, bank = 0;                          /* in the air it lies in its bends and shows the way up or down */
        cyclone_flying(racer, &pitch, &bank);
        k->rear_up += pitch; k->lean += 0.75f * bank;
        k->steer = 0;
        return k;
    }
    k->lean = g_ride[s].lean * k->w;
    k->trail = g_ride[s].trail * k->w;
    k->turn = 0.6f * k->trail;
    k->steer = (k->row[72] + 0.9f * k->trail + 0.10f * side * (1.0f - fabsf(dr))) * k->w;
    k->rear_up = smooth(g_ride[s].up) * (0.44f + 0.025f * sinf((float)(step % 6283u) * 0.13f)) * k->w;
    static float force = -1.0f;  /* SR_BIKEUP=<radians>: the wheelie held all the time (to look at it) */
    if (force < 0.0f) { const char* e = getenv("SR_BIKEUP"); force = e ? (float)atof(e) : 0.0f; }
    if (force > 0.0f) k->rear_up = force;
    return k;
}

/* ---- his fire (gx_bike_fire.h draws it) ---- */
static BikeTrail g_trail[8];
const BikeTrail* bike_trail(int seat) { return &g_trail[seat & 7]; }
void gx_boost_aura(const float* transform, uint32_t step, unsigned racer, int gold, unsigned flags);
void bike_fire_send(uint32_t racer, const float at[12], const float bike[12]) {
    enum { CAM_VIEW = 0x81A0583C, R_POS = 0x1E4, FIRE = 2097152 };  /* a view's matrix, 0x30 bytes each (cam_presets.c) */
    const int s = seat_of(racer);
    const BikeFit* fit = bike_fit(racer);
    static int lg = -1;  /* SR_BIKEFIRE (tests): 0 = no fire, 1 = log lines */
    if (lg < 0) { const char* e = getenv("SR_BIKEFIRE"); lg = !e ? 0 : atoi(e) ? 1 : 2; }
    if (s < 0 || !fit || lg == 2) return;
    const uint32_t step = ld32(STEP), word = (step & 0xFFFFu) | 1u << 19 | (uint32_t)s << 21, views = ld32(GAME_HUMAN_COUNT);
    if (fit->mech) {                                        /* the Cyclone's one jet, out of the middle of its back: all the time while it drives, long in a boost */
        const float *b = g_ride[s].look.part[MECH_BODY], *z = fit->pipe, on = fminf(1.0f, 0.26f * g_ride[s].mech.fold * smooth(fabsf(rf(racer + R_SPEED)) * 216.0f / 120.0f) + g_ride[s].pipes);
        float at3[3], m[12];
        for (int r = 0; r < 3; r++) at3[r] = b[4 * r] * z[0] + b[4 * r + 1] * z[1] + b[4 * r + 2] * z[2] + b[4 * r + 3];
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) m[4 * r + c] = 1.9f * (bike[4 * r] * b[c] + bike[4 * r + 1] * b[4 + c] + bike[4 * r + 2] * b[8 + c]);
            m[4 * r + 3] = bike[4 * r] * at3[0] + bike[4 * r + 1] * at3[1] + bike[4 * r + 2] * at3[2] + bike[4 * r + 3];
        }
        if (on > 0.02f && g_ride[s].running) gx_boost_aura(m, word | 1u << 18 | (uint32_t)(255.0f * on) << 24, (unsigned)s, 0, FIRE);
        return;
    }
    if (g_ride[s].pipes > 0.01f && fit->pipe[0] > 0.0f)
        for (int side = -1; side <= 1; side += 2) {
            float m[12];
            memcpy(m, bike, sizeof m);
            for (int r = 0; r < 3; r++) m[4 * r + 3] += (float)side * m[4 * r] * fit->pipe[0] + m[4 * r + 1] * fit->pipe[1] + m[4 * r + 2] * fit->pipe[2];
            gx_boost_aura(m, word | (uint32_t)(255.0f * smooth(g_ride[s].pipes)) << 24, (unsigned)s, 0, FIRE);
        }
    BikeTrail* T = &g_trail[s];
    const BikeTrailPoint* last = &T->at[(T->head - 1u) % BIKE_TRAIL_POINTS];
    if (T->head && last->step > step) { memset(T, 0, sizeof *T); last = &T->at[BIKE_TRAIL_POINTS - 1]; }  /* another race */
    const int burns = g_ride[s].burns > 0.0f && (g_ride[s].state == 5u || g_ride[s].state == 16u);  /* 16: a stretch that steers itself */
    if (!burns && (!T->head || step - last->step >= BIKE_TRAIL_STEPS)) return;
    /* the view that is drawn now: the one that puts the racer where he is drawn (a split screen has several, a reflection none) */
    RrMtx view, inv;
    float me[3], near = 1e30f;
    for (int a = 0; a < 3; a++) me[a] = rf(racer + R_POS + 4u * (uint32_t)a);
    for (uint32_t v = 0; v < views && v < 4u; v++) {
        RrMtx m;
        float far = 0;
        for (uint32_t k = 0; k < 12; k++) m[k / 4][k % 4] = rf(CAM_VIEW + 0x30u * v + 4u * k);
        for (int r = 0; r < 3; r++) { const float d = m[r][0] * me[0] + m[r][1] * me[1] + m[r][2] * me[2] + m[r][3] - at[4 * r + 3]; far += d * d; }
        if (far < near) { near = far; memcpy(view, m, sizeof view); }
    }
    if (lg == 1 && s == 0 && step % 20u == 0) rt_log("[bikefire] step %u pipes %.2f burns %.2f points %u off the view by %.3f", step, g_ride[s].pipes, g_ride[s].burns, T->head, sqrtf(near));
    if (!(near < 1.0f)) return;
    if (burns && step != last->step && rr_m_inv(inv, view)) {
        float v[3], u[3];
        const float foot[3] = {fit->rear[0], fit->rear[1] - 0.262f, fit->rear[2]};
        BikeTrailPoint* p = &T->at[T->head % BIKE_TRAIL_POINTS];
        for (int r = 0; r < 3; r++) { v[r] = bike[4 * r] * foot[0] + bike[4 * r + 1] * foot[1] + bike[4 * r + 2] * foot[2] + bike[4 * r + 3]; u[r] = at[4 * r + 1]; }
        for (int r = 0; r < 3; r++) {
            p->p[r] = inv[r][0] * v[0] + inv[r][1] * v[1] + inv[r][2] * v[2] + inv[r][3];
            p->up[r] = inv[r][0] * u[0] + inv[r][1] * u[1] + inv[r][2] * u[2];
        }
        rr_norm3(p->up);
        p->first = !T->head || step - last->step > 8u;
        p->k = smooth(g_ride[s].burns);
        p->step = step;
        T->head++;
    }
    gx_boost_aura(&view[0][0], word | 1u << 20 | 255u << 24, (unsigned)s, 0, FIRE);
}

/* ---- the sound thread: engine and tyres on top of the game's frame (32 kHz) ---- */
static float loop_at(const Wav* w, double* at, double by) {
    int i = (int)*at;
    if (i >= w->n) { *at = 0; i = 0; }
    const float a = w->s[i], b = w->s[i + 1 < w->n ? i + 1 : 0], v = a + (b - a) * (float)(*at - i);
    *at += by;
    while (*at >= w->n) *at -= w->n;
    return v;
}
int bike_sound_mix(int16_t* lr, unsigned frames, float volume) {
    static struct { double skid, start, land, hum, unfold, step; float gain, tyre, rate; uint32_t starts, lands, unfolds, steps; EngineVoice engine; const Bike* is; } v[8];
    if (!g_any) return 0;
    int any = 0;
    const uint64_t now = platform_now_ns();
    for (int s = 0; s < 8; s++) {
        const Sound o = g_sound[s];
        if (!o.bike || !(o.bike->loops || o.bike->hum.n)) continue;
        const Bike* b = o.bike;
        if (v[s].is != b) { v[s].is = b; if (b->hum.n) { v[s].start = v[s].unfold = v[s].step = v[s].land = 1e9; v[s].starts = o.starts; v[s].unfolds = o.unfolds; v[s].steps = o.steps; v[s].lands = o.lands; } }  /* a machine: nothing is heard just because it is new */
        const int still = now - o.at > 120000000ull;                      /* paused, or another scene */
        const float gain = still ? 0.0f : o.gain, tyre = still ? 0.0f : o.skid;
        if (o.starts != v[s].starts) { v[s].starts = o.starts; v[s].start = 0; v[s].engine.turns = o.turns; v[s].engine.seed += 7u * (uint32_t)s + 1u; }
        if (o.unfolds != v[s].unfolds) { v[s].unfolds = o.unfolds; v[s].unfold = 0; }
        if (o.steps != v[s].steps) { v[s].steps = o.steps; v[s].step = 0; }
        if (o.lands != v[s].lands) { v[s].lands = o.lands; v[s].land = 0; }
        if (gain <= 0 && v[s].gain < 0.0005f && v[s].tyre < 0.0005f) { v[s].gain = 0; v[s].start = v[s].unfold = v[s].step = 1e9; continue; }
        any = 1;
        for (unsigned k = 0; k < frames; k++) {
            v[s].gain += (gain - v[s].gain) * 0.0015f;
            v[s].tyre += (tyre - v[s].tyre) * 0.002f;
            float in = 1.0f, x = 0.0f;
            if (b->hum.n) {                                                 /* a machine */
                v[s].rate += (o.turns - v[s].rate) * 0.0004f;
                x = loop_at(&b->hum, &v[s].hum, v[s].rate) * v[s].gain;
                const float one = gain > 0 ? 1.0f : 0.0f;
                if (v[s].start < b->start.n) { x += b->start.s[(int)v[s].start] * 0.34f * one; v[s].start += 1; }
                if (v[s].unfold < b->unfold.n) { x += b->unfold.s[(int)v[s].unfold] * 0.34f * one; v[s].unfold += 1; }
                if (v[s].step < b->step.n) { x += b->step.s[(int)v[s].step] * 0.30f * one; v[s].step += 1; }
            } else {
            if (v[s].start < b->start.n) {                                 /* the starter, and the engine comes up as it ends */
                x = b->start.s[(int)v[s].start] * 1.4f;
                in = smooth(1.0f - (float)(b->start.n - v[s].start) / 11000.0f);
                v[s].start += 1;
            }
            x += engine_sample(b->engine, b->loops, &v[s].engine, o.turns, o.load, o.cut) * in;
            x *= v[s].gain;
            }
            if (b->skid.n && v[s].tyre > 0.0005f) x += loop_at(&b->skid, &v[s].skid, o.slide) * v[s].tyre;
            if (v[s].land < b->land.n) { x += b->land.s[(int)v[s].land] * (gain > 0 ? 0.45f : 0.0f); v[s].land += 1; }
            x *= volume * 32767.0f;
            for (int c = 0; c < 2; c++) {
                float y = (float)lr[2 * k + c] + x;
                const float over = fabsf(y) - 28000.0f;
                if (over > 0) y = copysignf(28000.0f + 4767.0f * over / (4767.0f + over), y);
                lr[2 * k + c] = (int16_t)y;
            }
        }
    }
    return any;
}
