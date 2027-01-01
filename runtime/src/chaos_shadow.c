/* Running Gear Shadow's special ability Chaos Control (the user's idea, 2026-12-05; built 2026-12-28; docs/notes/chaos-control.md).
 * He carries a Chaos bar, empty at GO. Time fills it, and tricks by their rank (user, 2026-12-28: no hits). With a full bar Z takes him about two
 * seconds of riding ahead along the course; the rivals on that stretch are knocked down and lose rings. All numbers: k_cc.
 *
 * The way ahead is the game's own course line (what its computer racers steer by): 81A173B4 -> +0x08 points (3 floats each),
 * +0x0C links of 0x30 bytes (u16 from, u16 to, +0x20 length, +0x28 line << 16 | place), +0x20 their number; the racer's link is
 * racer +0x5E6. Point 0 is the start line: he never jumps over it, so no lap is missed. The place he comes out at must have
 * road under it (the stage's collision, 81A16FE4, triangles in lists and strips), else a nearer one is tried, and with none the bar is kept.
 *
 * Chaos Spear (user, 2026-12-28), an ability of its own as each of the three (same day). Half a bar; a bolt flies along the course to the nearest rival
 * ahead (a ring shows him) and knocks him down.
 *
 * Chaos Blast (user, 2026-12-28; Shadow the Hedgehog, 2005): A full bar; he gathers himself for 112 steps while he rolls on, then a
 * red wave goes out from him. Rivals it reaches lie charred on the road, as after Wave's level 3 attack, and it smashes what a Power type can.
 *
 * What a racer has is kept here, not in game memory: OFF in online rooms and replays for now, as Sonic's abilities.
 * On with SR_EMERALDS=1 and one of the three taken on the gear card (gear_ability.c). Tests: SR_CHAOS=1 player 1 has it without
 * the card, also while the game drives; SR_CHAOS_EVERY=<steps> uses it by itself, with a full bar; SR_CHAOS_FILL=1 full at GO; SR_CHAOS_SPEAR=1 is the spear, =2 the blast; SR_CHAOS_CHAR=<steps> chars player 1. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stddef.h>
#include "items.h"
#include "game_addrs.h"
#include "gear_ability.h"
#include "runtime.h"
#include "voice_bank.h"

static const struct {
    float seconds, least, most;     /* how far: seconds of riding at his speed, between these units */
    float step, trick, rank;        /* what fills the bar: a step of the race, a landed trick, and more for each rank of it (0 to 6) */
    float reach;                    /* a rival this close to the way is hit */
    uint32_t rings, hold, back;     /* rings a rival loses; camera: steps it stays, steps it takes to come after him */
    float spear, sight, wide, fast; /* Chaos Spear: its part of the bar; how far ahead it sees, how far beside the course; units a step */
    float blast; uint32_t wave;     /* Chaos Blast: how far its wave goes, in how many steps */
} k_cc = {2.0f, 90.0f, 160.0f, 1.0f / 1500.0f, 0.10f, 0.04f, 7.0f, 10u, 9u, 30u, 0.5f, 180.0f, 14.0f, 2.8f, 55.0f, 30u};

enum { R_POS = 0x1E4, R_YAW = 0x1F4, R_LINK = 0x5E6, R_BLOCKS = 0x8DC, R_SPEED = 0xAAC, R_RINGS = 0xB98, R_STATE = 0x1034,
       LINE = 0x81A173B4, MESH = 0x81A16FE4, STEP = 0x8021BB64, PAD_Z = 0x800, R_RANK = 0x9FF, WAY_POINTS = 96, RUNWAY = 12 };   /* RUNWAY: the road goes on for so many places (3 units each) after the one where he comes out */

int shadow_shoes_racer(uint32_t racer);
int shoes_race_started(void);
int netplay_in_session(void);
void f_818D1AAC(Cpu* c);            /* a racer's state: r3 racer, r4 state */

static struct {
    float bar;
    uint32_t last, was_state, jumped, used, tests, landing;
    int held, started, arrives;
    float from[3];
    int places;                     /* the way he took (g_way), for the camera */
    uint32_t hold, back;            /* steps it stays and comes after him */
} g_cc[8];
static float g_way[8][WAY_POINTS][3];
enum { MOVE_CONTROL, MOVE_SPEAR, MOVE_BLAST, MOVES, MOVE_SMASH = MOVES /* Silver's, never beside the others */, MOVE_DASH, MOVE_TORNADO /* Blaze's */, MOVE_MISSILES /* Tails' */, THROW_STEPS = 6 /* until it leaves his hand */,
       BLAST_AT = 112, BLAST_END = 184, AURA_STEPS = 15 };  /* the steps of his move and of its sound: the wave starts, it is over */
static int g_move[8];               /* the ability Z uses now */
/* Psycho Smash (Silver on his Running Gear; user, 2026-12-29: from Project '06): Z held = he rises and gathers, let go = the wave. The longer
 * he holds it the farther the wave goes and the more of the bar it takes. start, out: step + 1 of the hold and of the release, 0 = none. */
static const struct { float least, near, far; uint32_t hold, most, wave, end, tap; } k_ps = {0.35f, 17.0f, 46.0f, 80u, 150u, 22u, 78u, 14u};
static struct { uint32_t start, out, until; float power, had; uint8_t done, falls; int hits, things, held; } g_smash[8];
/* Teleport Dash (Silver as well; user, 2026-12-29: from Project '06): Z = he is gone and comes out a little ahead in his own lane, through whoever is
 * there and without hurting anybody. A third of the bar, so up to three in a row. far, least: units. The road must go on after it as
 * far as after Chaos Control: with 15 units he jumped over a launcher that carries one across a gap (track 1, 9 falls in 30 dashes; PC test). bend: places to look for a sharp one. */
static const struct { float cost, far, least; int bend; uint32_t again, hold, back, show; } k_td = {0.5f, 34.0f, 12.0f, 5, 16u, 1u, 13u, 26u};   /* balance, 2027-01-01: a third of the bar and 43 units made a race 15.6 s shorter than without an ability (PC, the game driving, track 1); the others are within 5 s. Now half the bar, 34 units */
static struct { uint32_t at, swap; float p[3]; } g_gone[8];     /* Chaos Control: where he was, for those he leaves behind (user, 2026-12-30: a green flash). at: step + 1, 0 = none */
enum { GONE_STEPS = 46 };
static struct { uint32_t start, later; int waits; float from[3], to[3]; } g_dash[8];   /* start: step + 1, 0 = none */
/* Axel Tornado (Blaze on her Running Gear; user, 2026-12-30, from BandicootG's Blaze: her pirouette in flames, a move of hers in Sonic Rush): Z with a full
 * bar = she whirls off ahead of the camera in a weaving line and leaves a trail of fire on it; the camera comes after her and finds her at the end of her spin.
 * Whoever is on that line is charred as by Chaos Blast, and what a Power type breaks breaks. far, least: how far along the course; weave: how far to each
 * side, one sweep there and back every `wave` units; go: the steps the whirl takes for the way; hold, back: the camera; steps: until her spin is over; fire: the trail. */
static const struct { float far, least, weave, wave, reach; uint32_t go, hold, back, steps, fire; } k_ax = {84.0f, 45.0f, 7.5f, 40.0f, 7.0f, 26u, 24u, 14u, 66u, 100u};   /* far: 96 until 2027-01-01 (balance) */
static struct { uint32_t start, trail; int waits, hits, things, places, seen; uint8_t done, falls; uint32_t until; float line[WAY_POINTS][3]; } g_axel[8];   /* start, trail: step + 1, 0 = none */
/* the missiles (user, 2026-12-30): two at a time for the whole bar, which fills slowly: about 28 s */
static const struct { float cost, slow; } k_mis = {1.0f, 1.0f};   /* slow: 0.90 until 2027-01-01 (balance: the missiles cost the Cyclone 8.6 s a race) */
static float smash_need(int move) { return move == MOVE_MISSILES ? k_mis.cost : move == MOVE_SMASH ? k_ps.least : move == MOVE_DASH ? k_td.cost : 1.0f; }
static uint8_t g_aura[8];           /* the aura that shows it can be used: 0 to AURA_STEPS */
/* the spear: from him along the course to a rival (target: seat + 1, 0 = none). seen: the rival it would go for. */
static struct {
    int target, places, seen;
    uint32_t start, hit, looked, thrown;
    int boost;                      /* thrown in a boost: another move */
    float steps, p[3], go[3], at[3];
} g_spear[8];
static float g_spear_way[8][WAY_POINTS][3];
static struct { uint32_t start; uint8_t done, falls; uint32_t until; int hits, things; } g_blast[8];  /* start: step + 1, 0 = none; done: rivals the wave reached; falls: those
                                      * of them still in the air or on a rail, who crash on the road until that step */

uint32_t chaos_aura(uint32_t racer);
static float rf(uint32_t a) { return u32_as_f32(ld32(a)); }
static void wf(uint32_t a, float v) { uint32_t w; memcpy(&w, &v, 4); st32(a, w); }
static void get3(uint32_t a, float o[3]) { for (uint32_t k = 0; k < 3; k++) o[k] = rf(a + 4 * k); }
static void put3(uint32_t a, const float v[3]) { for (uint32_t k = 0; k < 3; k++) wf(a + 4 * k, v[k]); }
static float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static int guest(uint32_t a) { return a >= 0x80000000u && a < 0x81800000u; }
static int env_int(const char* name) { const char* e = getenv(name); return e ? atoi(e) : 0; }
static int test_on(void) { static int v = -1; if (v < 0) v = env_int("SR_CHAOS"); return v; }
static int seat_of(uint32_t racer) {
    const uint32_t d = racer - GAME_PLAYERS;
    return d < 8u * GAME_PLAYER_SIZE && d % GAME_PLAYER_SIZE == 0 ? (int)(d / GAME_PLAYER_SIZE) : -1;
}
int chaos_has(uint32_t racer) {
    int extra_stages_converted(void);
    if (extra_stages_converted()) return 0;  /* there Z is the Gravity Dive */
    const int super = super_shadow_racer(racer);  /* on the Chaos Emerald he has all three, no choice on the card (user, 2026-12-29) */
    if (seat_of(racer) < 0 || netplay_in_session()) return 0;
    int registry_gear_has_ability(int gear);
    if (abilities_enabled() && ability_on_racer(racer) == ABILITY_MISSILES) return (!ld8(racer + 0xBCu) || (test_on() && racer == GAME_PLAYERS)) && registry_gear_has_ability((int)ld8(racer + 0xBBu));
    if (abilities_enabled() && (ability_on_racer(racer) >= ABILITY_PSYCHO_SMASH && ability_on_racer(racer) <= ABILITY_AXEL_TORNADO)) { int rs_racer_row(uint32_t r); return (!ld8(racer + 0xBCu) || (test_on() && racer == GAME_PLAYERS)) && rs_racer_row(racer) >= 0; }
    if (!super && !shadow_shoes_racer(racer)) return 0;
    if (test_on()) return racer == GAME_PLAYERS;
    const uint32_t pad = ld32(racer);
    if (!abilities_enabled() || ld8(racer + 0xBCu) || pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 4u * GAME_PAD_SIZE) return 0;
    if (super) return ld32(GAME_TOP_MODE) != 1u  /* Time Attack */;
    return ability_on_racer(racer) >= ABILITY_CHAOS_CONTROL && ability_on_racer(racer) <= ABILITY_CHAOS_BLAST;
}

/* Whoever carries an ability that hurts rivals does not hurt them by boosting into them as well (user, 2026-12-30): Shadow's three, Psycho Smash, Axel Tornado;
 * Excalibur has no other attack than his boost. Teleport Dash hurts nobody and keeps the boost's hit; so do the Super forms. */
int ability_boost_harmless(uint32_t racer) {
    return seat_of(racer) >= 0 && chaos_has(racer) && (super_shadow_racer(racer) || test_on() || ability_on_racer(racer) != ABILITY_TELEPORT_DASH);
}
/* shoes_gear.c, after his statistics are built */
void chaos_stats_built(uint32_t racer) {
    if (!chaos_has(racer) || super_shadow_racer(racer)) return;
    ability_cost_blocks(racer);              /* gear_ability.c */
    ability_cost_corner(racer);
}

#include "road_under.h"
/* The way along the course line from the racer: points about 3 units apart. */
typedef struct { float p[3], go[3]; uint32_t link; } Place;
static int g_way_on;                                       /* way_ahead: on over the start line (a missile's way; nobody is put there) */
static int way_ahead(uint32_t racer, float far, Place* out, int most) {
    const uint32_t line = ld32(LINE);
    if (!guest(line)) return 0;
    const uint32_t pts = ld32(line + 8), links = ld32(line + 0xC), count = ld32(line + 0x20);
    uint32_t at = ld16(racer + R_LINK);
    if (!guest(pts) || !guest(links) || !count || count > 4096u || at >= count) return 0;
    float me[3], a[3], b[3], done = 0;
    get3(racer + R_POS, me);
    int n = 0;
    float along = -1.0f;
    for (uint32_t turns = 0; turns < (g_way_on ? 200u : 64u); turns++) {
        const uint32_t l = links + 0x30u * at, to = ld16(l + 2);
        get3(pts + 12u * ld16(l), a);
        get3(pts + 12u * to, b);
        float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float len = sqrtf(dot3(d, d));
        if (len > 0.01f) {
            for (int k = 0; k < 3; k++) d[k] /= len;
            if (along < 0) {                                 /* beside his own place on his link */
                const float w[3] = {me[0] - a[0], me[1] - a[1], me[2] - a[2]};
                along = fminf(fmaxf(dot3(w, d), 0.0f), len);
            }
            for (; along <= len; along += 3.0f, done += 3.0f) {
                if (n == most || done > far) return n;
                for (int k = 0; k < 3; k++) out[n].p[k] = a[k] + along * d[k];
                memcpy(out[n].go, d, sizeof d);
                out[n++].link = at;
            }
            along -= len;
        } else if (along < 0) along = 0;
        if (to == 0 && !g_way_on) return n;                               /* the start line */
        uint32_t next = count;
        for (uint32_t k = 0; k < count; k++) {
            const uint32_t q = links + 0x30u * k;
            if (ld16(q) != to) continue;
            if (next == count) next = k;
            if (ld32(q + 0x28) >> 16 == ld32(l + 0x28) >> 16) { next = k; break; }
        }
        if (next == count) return n;
        at = next;
    }
    return n;
}

static void turn_back(const float q[4], const float v[3], float o[3]) {
    const float x = -q[0], y = -q[1], z = -q[2], w = q[3];
    const float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    o[0] = v[0] + w * tx + y * tz - z * ty;
    o[1] = v[1] + w * ty + z * tx - x * tz;
    o[2] = v[2] + w * tz + x * ty - y * tx;
}
/* He stands at p, on a surface that looks along n, and drives along go. */
static void stand(Cpu* c, uint32_t racer, const float p[3], const float n[3], const float go[3]) {
    static const uint16_t places[] = {0x1E4, 0x2D4, 0x310, 0x31C, 0x6AC, 0x6D8, 0x704, 0x730}, ups[] = {0x1B4, 0x440, 0x2C4, 0x500, 0x520},
                          yaws[] = {0x540, 0x560, 0x480, 0x490, 0x4A0}, headings[] = {0x1F4, 0x1FC, 0x434, 0x4F4};
    float q[4] = {n[2], 0, -n[0], 1.0f + n[1]}, at[3];       /* the turn from the world's up to n */
    const float len = sqrtf(q[0] * q[0] + q[2] * q[2] + q[3] * q[3]);
    for (int k = 0; k < 4; k++) q[k] /= len;
    turn_back(q, go, at);
    const float yaw = atan2f(at[0], at[2]), y[4] = {0, sinf(0.5f * yaw), 0, cosf(0.5f * yaw)};
    for (int k = 0; k < 8; k++) put3(racer + places[k], p);
    for (int k = 0; k < 5; k++) for (uint32_t i = 0; i < 4; i++) { wf(racer + ups[k] + 4 * i, q[i]); wf(racer + yaws[k] + 4 * i, y[i]); }
    for (int k = 0; k < 4; k++) wf(racer + headings[k], yaw);
    put3(racer + 0x34Cu, n);
    put3(racer + 0x2E0u, n);
    put3(racer + 0x358u, go);
    st32(racer + 0xBA8u, (ld32(racer + 0xBA8u) & ~0x830u) | 5u);
    st8(racer + 0x102Fu, 0);
    st32(racer + 0xBE8u, 0);
    st16(racer + 0x674u, 0xFFFFu);   /* the path he was beside: none, look for it anew (81816700: -1 = none);
                                      * kept, the game followed it from the new place and read outside its memory (PC test, track 4) */
    Cpu t = *c;
    t.r[1] -= 0x200u;
    t.r[3] = racer; t.r[4] = 5;
    f_818D1AAC(&t);
}

/* The game's own crash, as when somebody runs into a car in Metal City (user, 2026-12-28): state 23 with the two numbers every obstacle
 * gives it (81888D3C, e.g. at 8188BB60). A boost's pass-through knockdown let the rival ride on:
 * 172 to 169 km/h, this one 157 to 60 for a second (PC, Metal City). */
static void crash(Cpu* c, uint32_t v) {
    if (items_block(v, 0)) return;
    const uint32_t had = ld32(v + R_RINGS), least = had > k_cc.rings ? had - k_cc.rings : 0;
    st32(v + 0xD94u, ld32(0x819C7218u));
    st32(v + 0xD98u, ld32(0x819C7204u));
    Cpu t = *c;
    t.r[1] -= 0x200u;
    t.r[3] = v; t.r[4] = 23u;
    f_818D1AAC(&t);
    if (ld32(v + R_RINGS) > least) st32(v + R_RINGS, least);
    rt_log("[chaos] racer %d crashes: state %u, %.0f km/h, rings %u to %u", seat_of(v) + 1, ld8(v + R_STATE), rf(v + R_SPEED) * 216.0f, had, ld32(v + R_RINGS));
}
/* SR_CHAOS_TRACE=1: how a racer's speed goes after each crash or knockdown, whatever caused it */
static void trace_hits(uint32_t v) {
    static struct { uint32_t state, since; } w[8];
    const int s = seat_of(v);
    const uint32_t state = ld8(v + R_STATE), step = ld32(STEP);
    if (s == 0 && state != w[0].state && (state == 3u || state <= 13u || state == 18u))   /* his way in states: 3 = fallen off */
        rt_log("[chaosway] step %u: state %u to %u at %.0f %.0f %.0f, link %u, %.0f km/h", step, w[0].state, state, rf(v + R_POS), rf(v + R_POS + 4), rf(v + R_POS + 8), ld16(v + R_LINK), rf(v + R_SPEED) * 216.0f);
    if (state != w[s].state && (state == 22u || state == 23u)) { w[s].since = step; rt_log("[chaoshit] step %u: racer %d into state %u at %.0f km/h", step, s + 1, state, rf(v + R_SPEED) * 216.0f); }
    else if (w[s].since && (step - w[s].since) % 15u == 0) {
        rt_log("[chaoshit] racer %d +%u: state %u, %.0f km/h", s + 1, step - w[s].since, state, rf(v + R_SPEED) * 216.0f);
        if (step - w[s].since >= 90u) w[s].since = 0;
    }
    w[s].state = state;
}
/* w[k] moved over to his own side of the course: how far he is beside w[0] now, less where there is no road at the same height */
static int own_lane(uint32_t racer, const Place* w, int k, float hit[3], float normal[3]) {
    float me[3], mid[3], up[3];
    get3(racer + R_POS, me);
    if (!road(w[k].p, 10.0f, 14.0f, mid, up)) return 0;
    const float side = fmaxf(-12.0f, fminf(12.0f, (me[0] - w[0].p[0]) * w[0].go[2] - (me[2] - w[0].p[2]) * w[0].go[0]));
    for (float part = 1.0f; part > 0.1f; part -= 0.25f) {
        int ok = 1;                      /* a little farther out as well: not onto an edge */
        for (int i = 1; i >= 0 && ok; i--) {
            const float off = side * part + (i ? (side < 0 ? -1.2f : 1.2f) : 0.0f), p[3] = {w[k].p[0] + off * w[k].go[2], w[k].p[1], w[k].p[2] - off * w[k].go[0]};
            ok = road(p, 10.0f, 14.0f, hit, normal) && fabsf(hit[1] - mid[1]) < 0.4f + 0.7f * fabsf(off);
        }
        if (ok) return 1;
    }
    memcpy(hit, mid, sizeof mid);
    memcpy(normal, up, sizeof up);
    return 1;
}
/* dash: 0 Chaos Control, 1 Teleport Dash, 2 Axel Tornado */
static int chaos_control(Cpu* c, uint32_t racer, int s, int dash) {
    static Place way[WAY_POINTS];
    const uint32_t step = ld32(STEP);
    const float speed = rf(racer + R_SPEED), far = dash == 2 ? k_ax.far : dash ? k_td.far : fminf(fmaxf(speed * 60.0f * k_cc.seconds, k_cc.least), k_cc.most),
                least = dash == 2 ? k_ax.least : dash ? k_td.least : 0.5f * k_cc.least;
    const int bend = dash == 1 ? k_td.bend : RUNWAY, n = way_ahead(racer, far + 3.0f * RUNWAY, way, WAY_POINTS);
    float hit[3], normal[3];
    /* from the farthest place back: one with road under it that goes on, not a ledge he would run off */
    static uint8_t firm[WAY_POINTS];
    float h[3], up[3];
    float was = 0;
    for (int i = 0; i < n; i++) {
        firm[i] = (uint8_t)road(way[i].p, 10.0f, 14.0f, h, up);
        if (dash && i && firm[i - 1] != firm[i]) firm[i] = 0;                               /* the dash stays on one road: nothing beyond a gap ... */
        if (dash && i && firm[i] && fabsf(h[1] - was) > 3.6f) firm[i] = 0;                  /* ... or a drop (3 units on) */
        was = h[1];
    }
    static int trace = -1;
    if (trace < 0) trace = env_int("SR_CHAOS_TRACE");
    if (trace) {
        char m[WAY_POINTS + 1];
        for (int i = 0; i < n; i++) {
            const int deep = road(way[i].p, 25.0f, 60.0f, h, up);
            m[i] = firm[i] ? '#' : deep ? (h[1] > way[i].p[1] ? '^' : 'v') : '.';
        }
        m[n] = 0;
        rt_log("[chaos] road %s", m);
    }
    int k = (int)(far / 3.0f) < n - 1 ? (int)(far / 3.0f) : n - 1;
    for (; k > 0 && 3.0f * (float)k >= least; k--) {
        const int last = k + bend < n ? k + bend : n - 1;
        int ok = way[k].go[0] * way[last].go[0] + way[k].go[2] * way[last].go[2] > 0.5f;   /* not into a sharp bend at full speed */
        for (int i = k; i <= k + RUNWAY && i < n && ok; i++) ok = firm[i];
        if (ok && (dash == 1 ? own_lane(racer, way, k, hit, normal) : road(way[k].p, 10.0f, 14.0f, hit, normal))) break;
    }
    if (k <= 0 || 3.0f * (float)k < least) {
        rt_log("[chaos] step %u: player %d has no road ahead (%d places, link %u)", step, s + 1, n, ld16(racer + R_LINK));
        return 0;
    }
    get3(racer + R_POS, g_cc[s].from);
    const uint32_t link = ld16(racer + R_LINK);
    /* those on the way */
    int hits = 0;
    for (uint32_t v = GAME_PLAYERS; !dash && v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        if (v == racer || (uint32_t)seat_of(v) >= ld32(0x8021B8C0u) || ld8(v + R_STATE) != 5u) continue;
        float p[3];
        get3(v + R_POS, p);
        for (int i = 1; i <= k; i++) {
            const float d[3] = {p[0] - way[i].p[0], p[1] - way[i].p[1], p[2] - way[i].p[2]};
            if (dot3(d, d) > k_cc.reach * k_cc.reach) continue;
            crash(c, v);
            hits++;
            break;
        }
    }
    float go[3];                                             /* he looks a little ahead along the way */
    const int look = k + 4 < n ? k + 4 : n - 1;
    for (int i = 0; i < 3; i++) go[i] = way[look].p[i] - way[k].p[i];
    const float len = sqrtf(dot3(go, go));
    for (int i = 0; i < 3; i++) go[i] = len > 0.1f ? go[i] / len : way[k].go[i];
    stand(c, racer, hit, normal, go);
    st16(racer + R_LINK, (uint16_t)way[k].link);
    wf(racer + R_SPEED, speed);
    /* the camera's way: the course from beside him to where he came out, its ends moved onto his own places */
    for (int i = 0; i <= k; i++) {
        const float w = (float)i / (float)k;
        for (int q = 0; q < 3; q++) g_way[s][i][q] = way[i].p[q] + (1.0f - w) * (g_cc[s].from[q] - way[0].p[q]) + w * (hit[q] - way[k].p[q]);
    }
    g_cc[s].places = k + 1;
    g_cc[s].hold = dash == 2 ? k_ax.hold : dash ? k_td.hold : k_cc.hold;
    g_cc[s].back = dash == 2 ? k_ax.back : dash ? k_td.back : k_cc.back;
    memcpy(g_dash[s].from, g_cc[s].from, sizeof g_dash[s].from);
    memcpy(g_dash[s].to, hit, sizeof g_dash[s].to);
    g_cc[s].jumped = step ? step : 1u;
    rt_log("[chaos] step %u: player %d from %.0f %.0f %.0f (link %u) to %.0f %.0f %.0f (link %u), %d ahead, line %.1f over the road, %d hit", step, s + 1,
           g_cc[s].from[0], g_cc[s].from[1], g_cc[s].from[2], link, hit[0], hit[1], hit[2], way[k].link, 3 * k, way[k].p[1] - hit[1], hits);
    return 1;
}

/* items.c: a and b change places: spot, the way they look and their point of the course; each keeps his speed. The laps stay as they are */
void chaos_swap(Cpu* c, uint32_t a, uint32_t b) {
    const uint32_t r[2] = {a, b};
    float p[2][3], n[2][3], go[2][3], v[2];
    uint16_t link[2];
    for (int i = 0; i < 2; i++) { get3(r[i] + R_POS, p[i]); get3(r[i] + 0x34Cu, n[i]); get3(r[i] + 0x358u, go[i]); v[i] = rf(r[i] + R_SPEED); link[i] = ld16(r[i] + R_LINK); }
    for (int i = 0; i < 2; i++) {
        const int s = seat_of(r[i]), o = 1 - i;
        stand(c, r[i], p[o], n[o], go[o]);
        st16(r[i] + R_LINK, link[o]);
        wf(r[i] + R_SPEED, v[i]);
        const uint32_t w = ld32(r[i] + 0x820u), points = ld32(w + 8u), nodes = ld32(w + 0xCu), count = (ld32(w + 0x10u) - nodes) / 0x30u;   /* the computer driver aims for the next point from here (as cpu_racer_back_on_road) */
        float best = 1e30f;
        for (uint32_t k = 0; w && count <= 4096u && k < count; k++) {
            const uint32_t at = nodes + 0x30u * k;
            float q[3];
            if (ld16(at + 4u) || (ld16(at + 6u) & 0x800u)) continue;
            get3(points + 0xCu * ld16(at + 2u), q);
            for (int j = 0; j < 3; j++) q[j] -= p[o][j];
            const float d = q[0] * q[0] + 4.0f * q[1] * q[1] + q[2] * q[2];
            if (d < best && dot3(q, go[o]) > 0.0f) { best = d; st16(r[i] + 0x836u, (uint16_t)k); }
        }
        memcpy(g_gone[s].p, p[i], sizeof g_gone[s].p);
        g_gone[s].at = ld32(STEP) + 1u;
        g_gone[s].swap = 1u;
        memcpy(g_way[s][0], p[i], sizeof p[i]);
        memcpy(g_way[s][1], p[o], sizeof p[o]);
        g_cc[s].places = 2; g_cc[s].hold = 3; g_cc[s].back = 16; g_cc[s].jumped = ld32(STEP) ? ld32(STEP) : 1u;
        rt_log("[chaos] step %u: racer %d from %.0f %.0f %.0f (link %u) to %.0f %.0f %.0f (link %u), point %u", ld32(STEP), s + 1, p[i][0], p[i][1], p[i][2], link[i], p[o][0], p[o][1], p[o][2], link[o], ld16(r[i] + 0x836u));
    }
}

enum { SND_READY, SND_WARP, SND_ARRIVE, SND_FIRE, SND_HIT, SND_SWITCH, SND_BLAST, SND_VOICE, SND_TAKE_THIS, SNDS };
static int g_snd[SNDS];
static void sound(int s, int k) {
    static const struct { const char* name; float db; } k_snd[SNDS] = {{"ready", -11.0f}, {"warp", -5.0f}, {"arrive", -7.0f}, {"spear-fire", -5.0f}, {"spear-hit", -6.0f}, {"switch", -14.0f}, {"blast", -3.0f}, {"voice", -4.0f}, {"spear-voice", -4.0f}};
    static int tried;
    int* const h = g_snd;
    if (!tried) {
        tried = 1;
        int n = 0;
        for (int i = 0; i < SNDS; i++) {
            char path[64];
            snprintf(path, sizeof path, "chaos/%s.wav", k_snd[i].name);
            n += (h[i] = i >= SND_VOICE ? voice_bank_sound_load(path, k_snd[i].db) : voice_bank_effect_load(path, k_snd[i].db, 0, 0)) > 0;
        }
        rt_log("[chaos] %d of %d sounds loaded", n, SNDS);
    }
    if (h[k] > 0) voice_bank_sound(s, h[k], 1);
}
/* One Shadow speaks at a time (user, 2026-12-29: two of him over each other at Chaos Spear). While a line of an ability is heard the game's own
 * lines of his are left out; and when the game's has only just begun, the ability's is. */
static struct { uint32_t until, own; } g_talk[8];           /* steps: the ability's line is over; the game's own began (+ 1, 0 = none) */
static void say(int s, int k, uint32_t steps) {
    const uint32_t step = ld32(STEP);
    const int own = g_talk[s].own && step + 1u - g_talk[s].own < 90u;
    if (own && k != SND_BLAST) { rt_log("[chaos] step %u: player %d is speaking already", step, s + 1); return; }
    g_talk[s].until = step + steps;
    sound(s, k);
}
int chaos_speaks(uint32_t racer) {
    const int s = seat_of(racer);
    return s >= 0 && g_cc[s].started && (int32_t)(g_talk[s].until - ld32(STEP)) > 0;
}
/* His lines at a boost (4, 5: "Chaos ...") and at a hit (1F) go with the abilities' own and are never said while he has one: a spear is thrown in a
 * boost, and "Chaos" ran on into "Take this!" (user, 2026-12-29) */
int chaos_mutes_line(uint32_t racer, uint32_t line) {
    const int s = seat_of(racer);
    return s >= 0 && g_cc[s].started && (line == 4u || line == 5u || line == 0x1Fu);
}
void chaos_own_line(uint32_t racer) {                       /* voice_bank.c: the game lets him speak now */
    const int s = seat_of(racer);
    if (s >= 0) g_talk[s].own = ld32(STEP) + 1u;
}
static const char* const k_move[MOVES + 4] = {"Chaos Control", "Chaos Spear", "Chaos Blast", "Psycho Smash", "Teleport Dash", "Axel Tornado", "Homing Missiles"};
enum { PSY_READY, PSY_CHARGE, PSY_HOLD, PSY_SMASH, PSY_HIT, PSY_DASH, PSYS };
static void psy_sound(int s, int k, int on) {                /* on: 0 off, 1 from its start, 2 goes on as long as this is called */
    static const struct { const char* name; float db, to; } k_snd[PSYS] = {{"ready.wav", -13.0f, 0}, {"charge.wav", -7.0f, 0}, {"hold.wav", -15.0f, 4.0f}, {"smash.wav", -3.0f, 0}, {"hit.wav", -8.0f, 0}, {"dash.wav", -5.0f, 0}};
    static int h[PSYS], tried;
    const char* registry_smash_file(const char* file, char* out, size_t n);
    void voice_bank_sound_keep(int racer, int handle);
    if (!tried) {
        tried = 1;
        int n = 0;
        for (int i = 0; i < PSYS; i++) {
            char path[600];
            n += (h[i] = voice_bank_effect_load(registry_smash_file(k_snd[i].name, path, sizeof path), k_snd[i].db, k_snd[i].to > 0 ? 0.001f : 0.0f, k_snd[i].to)) > 0;
        }
        rt_log("[smash] %d of %d sounds loaded", n, PSYS);
    }
    if (h[k] <= 0) return;
    if (on == 2) voice_bank_sound_keep(s, h[k]); else voice_bank_sound(s, h[k], on);
}
enum { AX_READY, AX_SPIN, AX_HIT, AXS };
static void ax_sound(int s, int k, int on) {
    static const struct { const char* name; float db; } k_snd[AXS] = {{"ready.wav", -13.0f}, {"spin.wav", -5.0f}, {"hit.wav", -8.0f}};
    static int h[AXS], tried;
    const char* registry_tornado_file(const char* file, char* out, size_t n);
    if (!tried) {
        tried = 1;
        int n = 0;
        for (int i = 0; i < AXS; i++) { char path[600]; n += (h[i] = voice_bank_effect_load(registry_tornado_file(k_snd[i].name, path, sizeof path), k_snd[i].db, 0, 0)) > 0; }
        rt_log("[axel] %d of %d sounds loaded", n, AXS);
    }
    if (h[k] > 0) voice_bank_sound(s, h[k], on);
}
static void mis_sound(int s, int k);        /* homing_missiles.h */
static int riding(uint32_t racer);
static void fill(int s, float by) {
    const float was = g_cc[s].bar;
    if (g_move[s] == MOVE_MISSILES) by *= k_mis.slow;
    g_cc[s].bar = fminf(1.0f, was + by);
    const float need = g_move[s] == MOVE_SPEAR ? k_cc.spear : smash_need(g_move[s]);
    if (g_cc[s].bar < need || was >= need) return;
    if (g_move[s] == MOVE_MISSILES) mis_sound(s, 0); else if (g_move[s] == MOVE_TORNADO) ax_sound(s, AX_READY, 1); else if (g_move[s] >= MOVE_SMASH) psy_sound(s, PSY_READY, 1); else sound(s, SND_READY);
    rt_log("[chaos] step %u: player %d: enough for %s", ld32(STEP), s + 1, k_move[g_move[s]]);
}
/* Chaos Spear: the nearest rival ahead along the course (seat + 1, 0 = none), and the way to him */
static int spear_sight(uint32_t racer, int s, int keep) {
    static Place way[WAY_POINTS];
    const int n = way_ahead(racer, k_cc.sight, way, WAY_POINTS);
    int best = 0, at = n;
    for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        const uint32_t state = ld8(v + R_STATE);
        if (v == racer || (uint32_t)seat_of(v) >= ld32(0x8021B8C0u) || state < 5u || state == 22u) continue;
        float p[3], near = k_cc.wide * k_cc.wide;
        int k = -1;
        get3(v + R_POS, p);
        for (int i = 2; i < n; i++) {
            const float d[3] = {p[0] - way[i].p[0], 0.5f * (p[1] - way[i].p[1]), p[2] - way[i].p[2]}, far = dot3(d, d);
            if (far < near) { near = far; k = i; }
        }
        if (k >= 0 && k < at) { at = k; best = seat_of(v) + 1; }
    }
    if (best && keep) {
        for (int i = 0; i <= at; i++) memcpy(g_spear_way[s][i], way[i].p, 12);
        g_spear[s].places = at + 1;
    }
    return best;
}
static void rival_heart(int target, float o[3]) { get3(GAME_PLAYERS + (uint32_t)(target - 1) * GAME_PLAYER_SIZE + R_POS, o); o[1] += 0.9f; }
static int spear_throw(uint32_t racer, int s) {
    const int target = g_spear[s].target ? 0 : spear_sight(racer, s, 1);
    if (!target) return 0;
    float to[3];
    get3(racer + R_POS, g_spear[s].at);
    g_spear[s].at[1] += 1.1f;
    memcpy(g_spear[s].p, g_spear[s].at, 12);
    rival_heart(target, to);
    g_spear[s].target = target;
    g_spear[s].start = ld32(STEP) + THROW_STEPS;
    g_spear[s].thrown = ld32(STEP);
    g_spear[s].boost = (ld32(racer + 0xA28u) & 0x400u) != 0;
    g_spear[s].steps = fminf(fmaxf(3.0f * (float)g_spear[s].places / k_cc.fast, 14.0f), 60.0f);
    for (uint32_t k = 0; k < 3; k++) g_spear[s].go[k] = to[k] - g_spear[s].p[k];
    rt_log("[chaos] step %u: player %d throws the spear at racer %d, %d ahead, bar %.2f", ld32(STEP), s + 1, target, 3 * g_spear[s].places, g_cc[s].bar);
    return 1;
}
static void spear_step(Cpu* c, uint32_t racer, int s) {
    const uint32_t step = ld32(STEP);
    if (!g_spear[s].target) return;
    if ((int32_t)(step - g_spear[s].start) < 0) {        /* still in his hand */
        get3(racer + R_POS, g_spear[s].at);
        g_spear[s].at[1] += 0.9f;
        memcpy(g_spear[s].p, g_spear[s].at, 12);
        return;
    }
    const uint32_t v = GAME_PLAYERS + (uint32_t)(g_spear[s].target - 1) * GAME_PLAYER_SIZE;
    const float t = (float)(step - g_spear[s].start) / g_spear[s].steps;
    float to[3], was[3];
    rival_heart(g_spear[s].target, to);
    memcpy(was, g_spear[s].p, 12);
    if (t < 1.0f) {  /* along the course: its beginning moved to where he threw it, its end to where the rival is now */
        const int last = g_spear[s].places - 1;
        const float at = t * (float)last;
        const int i = (int)at < last ? (int)at : last > 0 ? last - 1 : 0;
        for (int k = 0; k < 3; k++) {
            const float *a = g_spear_way[s][i], *b = g_spear_way[s][last > 0 ? i + 1 : i], w = a[k] + (at - (float)i) * (b[k] - a[k]);
            g_spear[s].p[k] = w + (1.0f - t) * (g_spear[s].at[k] - g_spear_way[s][0][k]) + t * (to[k] - g_spear_way[s][last][k]);
        }
    } else memcpy(g_spear[s].p, to, 12);
    const float d[3] = {g_spear[s].p[0] - was[0], g_spear[s].p[1] - was[1], g_spear[s].p[2] - was[2]};
    if (dot3(d, d) > 0.01f) memcpy(g_spear[s].go, d, 12);
    if (t < 1.0f) return;
    const uint32_t state = ld8(v + R_STATE);
    const int late = t * g_spear[s].steps > g_spear[s].steps + 90.0f;
    if (state != 5u && !late && state > 4u) return;      /* in the air or on a rail: it stays on him until he is on the road */
    if (state == 5u) {
        crash(c, v);
        sound(s, SND_HIT);
    } else {  /* its part of the bar comes back */
        g_cc[s].bar = fminf(1.0f, g_cc[s].bar + k_cc.spear);
        rt_log("[chaos] step %u: the spear loses racer %d (state %u), bar %.2f", step, g_spear[s].target, state, g_cc[s].bar);
    }
    g_spear[s].hit = state == 5u ? step : 0;
    g_spear[s].target = 0;
}
/* Charred: the knockdown of Wave's level 3 attack (user, 2026-12-28). A victim's knockdown (state 22) goes by its attacker's kind and by the
 * attack's entry at +0xF40 (819E73E4 + kind x 0x9C + level x 0x34): Wave is 6, level 3 the third. What the attack routine (81896E54) sets on the
 * victim is set here; the hooks (patches.txt) name Wave's kind for him and let him believe the attack goes on until the bomb is due. */
enum { TAILS = 1, WAVE = 6 };                                /* whose level 3 attack: Tails' electrifies, Wave's bomb chars */
static uint32_t attack_entry(int who) { return 0x819E73E4u + (uint32_t)who * 0x9Cu + 2u * 0x34u; }
static uint8_t g_burnt_as[8];
static uint32_t g_burnt[8], g_burnt_at[8];  /* who burnt him: that racer's address, 0 = nobody; the step */
int chaos_burnt(uint32_t v) {
    const int s = seat_of(v);
    return s >= 0 && g_burnt[s] && ld8(v + R_STATE) == 22u && ld32(v + 0xF38u) == g_burnt[s] ? g_burnt_as[s] : 0;   /* TAILS or WAVE */
}
uint32_t chaos_burnt_by_state(uint32_t v, uint32_t state) { return chaos_burnt(v) ? 21u : state; }   /* 818EC52C: the attacker still attacks */
uint32_t chaos_burnt_target(uint32_t v, uint32_t target) { return chaos_burnt(v) ? 0 : target; }     /* 818EC558, 818EC734: he is not carried along */
static void burn_as(Cpu* c, uint32_t v, uint32_t by, int who) {
    if (items_block(v, 0)) return;
    static const uint16_t words[] = {0xF3C, 0xAA8, 0xAAC, 0x894, 0x8C0, 0x8BC, 0x8C8, 0x84C, 0x850, 0x854}, bytes[] = {0x8D5, 0x8D6, 0x8D7, 0x8D8, 0x8D9, 0x8DA};
    const uint32_t had = ld32(v + R_RINGS), least = had > k_cc.rings ? had - k_cc.rings : 0;
    const float speed = rf(v + R_SPEED);
    st32(v + 0xF38u, by);
    st32(v + 0xF40u, attack_entry(who));
    for (int k = 0; k < 10; k++) st32(v + words[k], 0);
    for (int k = 0; k < 6; k++) st8(v + bytes[k], 0);
    for (uint32_t k = 0; k < 12; k += 4) wf(v + 0x340u + k, rf(v + R_POS + k) - rf(by + R_POS + k));
    Cpu t = *c;
    t.r[1] -= 0x200u;
    t.r[3] = v; t.r[4] = 22u;
    f_818D1AAC(&t);
    st32(v + 0xBA8u, ld32(v + 0xBA8u) & 0xFBFFFFFFu);
    if (who == WAVE) st8(v + 0x8D9u, ld8(attack_entry(WAVE) + 0x2Du));   /* the bomb is due now */
    g_burnt_as[seat_of(v)] = (uint8_t)who;
    g_burnt[seat_of(v)] = by;
    g_burnt_at[seat_of(v)] = ld32(STEP);
    if (ld32(v + R_RINGS) > least) st32(v + R_RINGS, least);
    rt_log("[chaos] racer %d %s: state %u, from %.0f km/h, rings %u to %u", seat_of(v) + 1, who == WAVE ? "charred" : "electrified", ld8(v + R_STATE), speed * 216.0f, had, ld32(v + R_RINGS));
}
static void burn(Cpu* c, uint32_t v, uint32_t by) { burn_as(c, v, by, WAVE); }
void chaos_shock(Cpu* c, uint32_t victim, uint32_t by) { burn_as(c, victim, by, TAILS); }
#include "missile_trail.h"
#include "homing_missiles.h"
void chaos_burn(Cpu* c, uint32_t victim, uint32_t by) { burn(c, victim, by); }
/* items.c: the place `far` units along the course ahead of him, and the way the course goes there */
int chaos_way_point(uint32_t racer, float far, float p[3], float go[3]) {
    static Place w[WAY_POINTS];
    const int n = way_ahead(racer, far, w, WAY_POINTS);
    if (n < 2) return 0;
    memcpy(p, w[n - 1].p, sizeof w[0].p); memcpy(go, w[n - 1].go, sizeof w[0].go);
    return 1;
}
void chaos_crash(Cpu* c, uint32_t victim) { crash(c, victim); }
/* With Wave the bomb takes 45 steps more after the blow (its clock +0x8C8 against 819CD980); here the blast itself is it: 5 steps */
static void burn_step(uint32_t v) {
    if (chaos_burnt(v) == WAVE && ld8(v + 0x1037u) == 2u && !ld8(v + 0x8D8u) && ld32(STEP) - g_burnt_at[seat_of(v)] >= 5u) wf(v + 0x8C8u, fmaxf(rf(v + 0x8C8u), rf(0x819CD980u)));
}
/* What a Power type breaks by driving into it, as the collision pass 81888D3C does it: 8188E60C turns the thing away from him, marks its work
 * (+0x30, +0x31) and pays him; some kinds want a little more. A thing = a task (list 8021C30C, next +0x08, work +0x10, state +0x14, kind +0x16). */
void f_8188E60C(Cpu* c);
static int smash(Cpu* c, uint32_t racer, const float me[3], float r) {
    static int trace = -1;
    if (trace < 0) trace = env_int("SR_CHAOS_TRACE") > 1;     /* 2: every thing in the wave that is left alone */
    int n = 0;
    uint32_t t = ld32(0x8021C30Cu);
    for (int k = 0; k < 4096 && guest(t); k++) {
        const uint32_t next = ld32(t + 8), kind = ld16(t + 0x16), w = ld32(t + 0x10);
        const int thrown = kind == 7020u || kind == 7420u || kind == 12520u || (kind >= 12560u && kind <= 12565u), stands = (kind >= 5030u && kind <= 5032u) || kind == 12101u, box = kind == 12030u, rock = kind == 2080u;
        if ((thrown || stands || box || rock) && guest(w) && !ld8(w + 0x31u) && !(rock && ld8(t + 0x14u) != 3u)) {
            float d[3];
            get3(w, d);
            for (int i = 0; i < 3; i++) d[i] -= me[i];
            if (dot3(d, d) <= r * r) {
                if (rock && ld8(w + 0x66u) == 2u) {          /* a piece of the stage's own road mesh: its number is marked, it breaks by itself (818D26FC) */
                    const uint32_t hit = ld32(0x81A075A4u), who = ld32(0x81A075A8u), i = ld8(w + 0x62u);
                    if (guest(hit) && guest(who) && i < 128u && !ld8(hit + i)) {
                        st8(hit + i, 1);
                        st8(who + i, ld8(racer + 0x1029u));
                        rt_log("[chaos] step %u: smashes piece %u of the stage, %.0f away", ld32(STEP), i, sqrtf(dot3(d, d)));
                        n++;
                    }
                    t = next;
                    continue;
                }
                if (rock) st8(w + 0x63u, ld8(racer + 0x1029u));
                Cpu call = *c;
                call.r[1] -= 0x200u;
                call.r[3] = racer; call.r[4] = t;
                f_8188E60C(&call);
                if (thrown) {
                    const uint32_t body = ld32(w + 0x24u);
                    st8(t + 0x14u, 0xBu);
                    if (guest(body)) st32(body + 0x88u, ld32(body + 0x88u) & ~1u);
                } else if (stands || box) wf(w + 0x10u, rf(0x819C7200u));
                if (box) st8(w + 0x5Au, ld8(racer + 0x1029u));
                rt_log("[chaos] step %u: smashes a thing of kind %u, %.0f away", ld32(STEP), kind, sqrtf(dot3(d, d)));
                n++;
            }
        }
        else if (trace && guest(w)) {
            float d[3];
            get3(w, d);
            for (int i = 0; i < 3; i++) d[i] -= me[i];
            if (dot3(d, d) <= r * r) rt_log("[chaosnear] kind %u state %u at %.0f", kind, ld8(t + 0x14u), sqrtf(dot3(d, d)));
        }
        t = next;
    }
    return n;
}
/* Chaos Blast. Falling, or knocked down before it breaks loose, he loses it and the bar comes back. */
static void blast_step(Cpu* c, uint32_t racer, int s) {
    const uint32_t step = ld32(STEP);
    for (uint32_t o = 0; g_blast[s].falls && o < 8u; o++) {
        const uint32_t v = GAME_PLAYERS + o * GAME_PLAYER_SIZE, state = ld8(v + R_STATE);
        if (!(g_blast[s].falls >> o & 1u)) continue;
        if (state == 5u) { burn(c, v, racer); g_blast[s].hits++; }
        if (state <= 5u || (int32_t)(step - g_blast[s].until) >= 0) g_blast[s].falls &= (uint8_t)~(1u << o);
    }
    if (!g_blast[s].start) return;
    const uint32_t n = step + 1u - g_blast[s].start, mine = ld8(racer + R_STATE);
    if (n < BLAST_AT) {
        if (mine >= 5u && mine != 22u && mine != 23u) return;
        void voice_bank_sound(int racer, int handle, int on);
        if (g_snd[SND_BLAST] > 0) voice_bank_sound(s, g_snd[SND_BLAST], 0);
        g_blast[s].start = 0;
        g_cc[s].bar = 1.0f;
        rt_log("[chaos] step %u: player %d loses the blast (state %u), the bar comes back", step, s + 1, mine);
        return;
    }
    if (n >= BLAST_END) {
        rt_log("[chaos] step %u: player %d's blast is over, %d hit, %d things smashed", step, s + 1, g_blast[s].hits, g_blast[s].things);
        g_blast[s].start = 0;
        return;
    }
    const uint32_t w = n - BLAST_AT;
    const float open = w < k_cc.wave ? 1.0f - (float)w / (float)k_cc.wave : 0.0f, r = k_cc.blast * (1.0f - open * open);  /* gx_chaos_blast.h: the same */
    float me[3], p[3];
    get3(racer + R_POS, me);
    if (w <= k_cc.wave) g_blast[s].things += smash(c, racer, me, r);
    for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        const int o = seat_of(v);
        if (v == racer || (uint32_t)o >= ld32(0x8021B8C0u) || g_blast[s].done >> o & 1u) continue;
        get3(v + R_POS, p);
        const float d[3] = {p[0] - me[0], 1.5f * (p[1] - me[1]), p[2] - me[2]};
        if (dot3(d, d) > r * r) continue;
        g_blast[s].done |= (uint8_t)(1u << o);
        g_blast[s].falls |= (uint8_t)(1u << o);              /* on the road: at the next step */
        g_blast[s].until = step + 180u;
    }
}
static int riding(uint32_t racer);
static float smash_reach(int s) { return k_ps.near + (k_ps.far - k_ps.near) * (g_smash[s].power - k_ps.least) / (1.0f - k_ps.least); }
static void smash_step(Cpu* c, uint32_t racer, int s, int z, int test) {
    const uint32_t step = ld32(STEP), mine = ld8(racer + R_STATE);
    for (uint32_t o = 0; g_smash[s].falls && o < 8u; o++) {  /* in the air or on a rail when it reached them: on the road */
        const uint32_t v = GAME_PLAYERS + o * GAME_PLAYER_SIZE, state = ld8(v + R_STATE);
        if (!(g_smash[s].falls >> o & 1u)) continue;
        if (state == 5u) { crash(c, v); g_smash[s].hits++; psy_sound(s, PSY_HIT, 1); }
        if (state <= 5u || (int32_t)(step - g_smash[s].until) >= 0) g_smash[s].falls &= (uint8_t)~(1u << o);
    }
    const int pressed = z && !g_smash[s].held;
    g_smash[s].held = z;
    if (!g_smash[s].start && !g_smash[s].out) {
        static uint8_t waits[8];         /* Z went down in the air or on a rail and is still held: he begins when he rides */
        if (pressed && g_cc[s].bar >= k_ps.least) {
            waits[s] = 1;
            if (!riding(racer)) rt_log("[smash] step %u: player %d has to wait (state %u)", step, s + 1, mine);
        }
        if (!z) waits[s] = 0;
        if (!riding(racer) || !(test || waits[s])) return;
        waits[s] = 0;
        g_smash[s].start = step + 1u;
        g_smash[s].had = test ? 1.0f : g_cc[s].bar;
        psy_sound(s, PSY_CHARGE, 1);
        rt_log("[smash] step %u: player %d gathers, bar %.2f, %.0f km/h", step, s + 1, g_cc[s].bar, rf(racer + R_SPEED) * 216.0f);
    }
    if (g_smash[s].start) {
        const uint32_t n = step + 1u - g_smash[s].start;
        g_smash[s].power = fminf(g_smash[s].had, k_ps.least + (1.0f - k_ps.least) * fminf(1.0f, (float)n / (float)k_ps.hold));
        if (mine < 5u || (mine >= 21u && mine <= 25u)) {     /* knocked over or out of air: nothing is lost but the moment */
            psy_sound(s, PSY_CHARGE, 0);
            g_smash[s].start = 0;
            rt_log("[smash] step %u: player %d loses it (state %u)", step, s + 1, mine);
            return;
        }
        if (n > 40u) psy_sound(s, PSY_HOLD, 2);
        if (n < k_ps.tap || (z && n < k_ps.most)) return;
        g_smash[s].start = 0;
        g_smash[s].out = step + 1u;
        g_smash[s].done = g_smash[s].falls = 0;
        g_smash[s].hits = g_smash[s].things = 0;
        g_cc[s].bar = fmaxf(0.0f, g_cc[s].bar - g_smash[s].power);
        psy_sound(s, PSY_CHARGE, 0);
        psy_sound(s, PSY_SMASH, 1);
        int voice_event_from_name(const char* name);
        void voice_bank_play(int racer, int event);
        voice_bank_play(s, voice_event_from_name("attack"));
        rt_log("[smash] step %u: player %d lets go after %u steps, power %.2f, %.0f units", step, s + 1, n, g_smash[s].power, smash_reach(s));
        return;
    }
    const uint32_t n = step + 1u - g_smash[s].out;
    if (n >= k_ps.end) {
        rt_log("[smash] step %u: over, %d hit, %d things smashed", step, g_smash[s].hits, g_smash[s].things);
        g_smash[s].out = 0;
        return;
    }
    if (n > k_ps.wave + 6u) return;
    const float open = n < k_ps.wave ? 1.0f - (float)n / (float)k_ps.wave : 0.0f, r = smash_reach(s) * (1.0f - open * open);  /* gx_psycho_smash.h: the same */
    float me[3], p[3];
    get3(racer + R_POS, me);
    if (g_smash[s].power > 0.95f) g_smash[s].things += smash(c, racer, me, r);  /* a full one breaks what a Power type breaks */
    for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        const int o = seat_of(v);
        if (v == racer || (uint32_t)o >= ld32(0x8021B8C0u) || g_smash[s].done >> o & 1u) continue;
        get3(v + R_POS, p);
        const float d[3] = {p[0] - me[0], 1.5f * (p[1] - me[1]), p[2] - me[2]};
        if (dot3(d, d) > r * r) continue;
        g_smash[s].done |= (uint8_t)(1u << o);
        g_smash[s].falls |= (uint8_t)(1u << o);
        g_smash[s].until = step + 180u;
    }
}
/* Her line: the course's, with a smooth weave to both sides that starts and ends on it; a sweep is made smaller where there is no road beside. */
static void axel_line(int s) {
    const int n = g_cc[s].places;
    float at = 0;
    g_axel[s].places = n;
    for (int i = 0; i < n; i++) {
        const float* p = g_way[s][i];
        const float *a = g_way[s][i ? i - 1 : 0], *b = g_way[s][i + 1 < n ? i + 1 : i], x = b[0] - a[0], z = b[2] - a[2], l = sqrtf(x * x + z * z);
        const float t = (float)i / (float)(n - 1), ends = fminf(1.0f, fminf(5.0f * t, 5.0f * (1.0f - t)));
        float* o = g_axel[s].line[i];
        at = k_ax.weave * ends * sinf(6.2831853f * 3.0f * (float)i / k_ax.wave);
        memcpy(o, p, 3 * sizeof(float));
        for (int k = 0; k < 4 && l > 0.01f; k++, at *= 0.6f) {
            const float q[3] = {p[0] + at * z / l, p[1], p[2] - at * x / l};
            float hit[3], normal[3];
            if (!road(q, 5.0f, 7.0f, hit, normal)) continue;
            memcpy(o, hit, sizeof hit);
            break;
        }
    }
}
/* gx_axel_tornado.h: the places of her line; which = its seat, NULL = none */
const float (*axel_trail(unsigned seat, int* n))[3] { *n = seat < 8u ? g_axel[seat].places : 0; return seat < 8u ? (const float (*)[3])g_axel[seat].line : NULL; }
static void axel_touch(Cpu* c, uint32_t racer, int s, const float at[3]) {
    g_axel[s].things += smash(c, racer, at, k_ax.reach);
    for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        const int o = seat_of(v);
        float p[3];
        if (v == racer || (uint32_t)o >= ld32(0x8021B8C0u) || g_axel[s].done >> o & 1u) continue;
        get3(v + R_POS, p);
        const float d[3] = {p[0] - at[0], p[1] - at[1], p[2] - at[2]};
        if (dot3(d, d) > k_ax.reach * k_ax.reach) continue;
        g_axel[s].done |= (uint8_t)(1u << o);
        g_axel[s].falls |= (uint8_t)(1u << o);               /* on the road: at the next step */
        g_axel[s].until = ld32(STEP) + 180u;
    }
}
static void axel_step(Cpu* c, uint32_t racer, int s, int go) {
    const uint32_t step = ld32(STEP), state = ld8(racer + R_STATE);
    for (uint32_t o = 0; g_axel[s].falls && o < 8u; o++) {   /* as Chaos Blast does it */
        const uint32_t v = GAME_PLAYERS + o * GAME_PLAYER_SIZE, st = ld8(v + R_STATE);
        if (!(g_axel[s].falls >> o & 1u)) continue;
        if (st == 5u) { burn(c, v, racer); g_axel[s].hits++; ax_sound(s, AX_HIT, 1); }
        if (st <= 5u || (int32_t)(step - g_axel[s].until) >= 0) g_axel[s].falls &= (uint8_t)~(1u << o);
    }
    if (!g_axel[s].start) {
        if (!go || !riding(racer) || !chaos_control(c, racer, s, 2)) return;   /* no safe place yet: she keeps the bar, held Z tries again */
        memset(&g_axel[s], 0, sizeof g_axel[s]);
        g_axel[s].start = g_axel[s].trail = step + 1u;
        axel_line(s);
        g_cc[s].used = step;
        g_cc[s].bar = 0;
        ax_sound(s, AX_SPIN, 1);
        rt_log("[axel] step %u: player %d whirls off at %.0f km/h, %d places", step, s + 1, rf(racer + R_SPEED) * 216.0f, g_axel[s].places);
        return;
    }
    const uint32_t n = step + 1u - g_axel[s].start;
    const int lost = state < 5u || (state >= 21u && state <= 25u);
    if (n >= k_ax.steps || lost) {
        if (lost) ax_sound(s, AX_SPIN, 0);
        rt_log("[axel] step %u: over%s, %d hit, %d things smashed", step, lost ? " (lost)" : "", g_axel[s].hits, g_axel[s].things);
        g_axel[s].start = 0;
        return;
    }
    const int end = g_axel[s].places - 1, front = n >= k_ax.go ? end : (int)((float)end * (float)n / (float)k_ax.go);
    for (; g_axel[s].seen <= front; g_axel[s].seen++) axel_touch(c, racer, s, g_axel[s].line[g_axel[s].seen]);
    if (n >= k_ax.go && n % 4u == 0) { float me[3]; get3(racer + R_POS, me); axel_touch(c, racer, s, me); }   /* she finishes her spin */
}
/* rr_run.c: steps since she began to whirl, -1 = not; out: how many are left */
int axel_tornado(uint32_t racer, int* left) {
    const int s = seat_of(racer);
    if (s < 0 || !g_cc[s].started || !g_axel[s].start) return -1;
    const uint32_t n = ld32(STEP) + 1u - g_axel[s].start;
    *left = (int)k_ax.steps - (int)n;
    return (int)n;
}
/* rr_run.c, his move: which clip (0 gathers, 1 holds, 2 lets go, 3 the dash), -1 = none; at: steps since he began it */
int psycho_smash_pose(uint32_t racer, int* at) {
    const int s = seat_of(racer);
    if (s < 0 || !g_cc[s].started || g_move[s] < MOVE_SMASH || g_move[s] > MOVE_DASH) return -1;
    const uint32_t now = ld32(STEP) + 1u;
    if (g_dash[s].start && now - g_dash[s].start < k_td.show) { *at = (int)(now - g_dash[s].start); return 3; }
    if (g_smash[s].start) { *at = (int)(now - g_smash[s].start); return *at < 55 ? 0 : 1; }
    if (g_smash[s].out) { *at = (int)(now - g_smash[s].out); return 2; }
    return -1;
}
/* rr_run.c, his move: steps since it began, -1 = none */
int chaos_blast(uint32_t racer) {
    const int s = seat_of(racer);
    return s >= 0 && g_cc[s].started && g_blast[s].start ? (int)(ld32(STEP) + 1u - g_blast[s].start) : -1;
}
/* The spear, its burst and the ring round the rival it would strike, drawn with his own body: at = where he is in the view that is drawn
 * now, which tells the view of a split screen. */
void gx_boost_aura(const float* transform, uint32_t step, unsigned racer, int gold, unsigned flags);
static void spear_send(const float view[12], int s, const float p[3], const float go[3], uint32_t word) {
    float z[3] = {go[0], go[1], go[2]}, x[3], y[3], m[12];
    const float l = sqrtf(dot3(z, z));
    for (int k = 0; k < 3; k++) z[k] = l > 0.001f ? z[k] / l : k == 2;
    x[0] = z[2]; x[1] = 0; x[2] = -z[0];
    const float w = sqrtf(dot3(x, x));
    if (w > 0.001f) { x[0] /= w; x[2] /= w; } else { x[0] = 1; x[2] = 0; }
    y[0] = z[1] * x[2] - z[2] * x[1]; y[1] = z[2] * x[0] - z[0] * x[2]; y[2] = z[0] * x[1] - z[1] * x[0];
    /* larger the farther away it is, so it is still seen a hundred units ahead */
    const float big = (word >> 20 & 7u) == 6u && !(word >> 18 & 1u) ? fminf(fmaxf(-(dot3(view + 8, p) + view[11]) / 14.0f, 1.0f), 5.0f) :   /* the flash he leaves: for those far behind as well */
                      (word >> 20 & 15u) == 12u ? fminf(fmaxf(-(dot3(view + 8, p) + view[11]) / 13.0f, 1.0f), 6.0f) :   /* the missiles' sight */
                      word >> 16 >= 3u ? 1.0f : (word >> 16 == 2u ? 0.8f : 1.3f) * fminf(fmaxf(-(dot3(view + 8, p) + view[11]) / 13.0f, 1.0f), 6.0f);
    for (int r = 0; r < 3; r++) {
        const float* v = view + 4 * r;
        m[4 * r] = big * dot3(v, x); m[4 * r + 1] = big * dot3(v, y); m[4 * r + 2] = big * dot3(v, z); m[4 * r + 3] = dot3(v, p) + v[3];
    }
    gx_boost_aura(m, word, (unsigned)s, 0, 2097152u);
}
void chaos_spear_send(uint32_t racer, const float at[3]) {
    enum { CAM_VIEW = 0x81A0583Cu };         /* cam_presets.c: a view's matrix, 0x30 bytes each */
    const int s = seat_of(racer);
    if (s < 0) return;
    const int shell = g_shell[s];
    if (!g_cc[s].started && !shell) return;
    const uint32_t step = ld32(STEP), views = ld32(GAME_HUMAN_COUNT);
    const int burst = g_spear[s].hit && step - g_spear[s].hit < 22u, lock = !g_spear[s].target && g_spear[s].seen;
    const int blast = chaos_blast(racer);
    const uint32_t aura = chaos_aura(racer);
    const int aims = g_move[s] == MOVE_MISSILES && g_mis[s].seen[0];
    const int psy = g_move[s] == MOVE_SMASH && (g_smash[s].start || g_smash[s].out);
    const int dash = g_dash[s].start && ld32(STEP) + 1u - g_dash[s].start < k_td.show;
    if (!aura && !g_spear[s].target && !burst && !lock && blast < 0 && !psy && !dash && !aims && !shell && !g_axel[s].start) return;
    float view[12] = {0}, me[3], near = 1e30f;
    get3(racer + R_POS, me);
    for (uint32_t v = 0; v < views && v < 4u; v++) {
        float m[12], far = 0;
        for (uint32_t k = 0; k < 12; k++) m[k] = rf(CAM_VIEW + 0x30u * v + 4u * k);
        for (int r = 0; r < 3; r++) { const float d = dot3(m + 4 * r, me) + m[4 * r + 3] - at[r]; far += d * d; }
        if (far < near) { near = far; memcpy(view, m, sizeof m); }
    }
    if (!(near < 100.0f)) return;
    me[1] += 0.55f;
    if (aura) {
        const float yaw = rf(racer + R_YAW), heart[3] = {me[0], me[1] + 0.22f, me[2]};
        spear_send(view, s, heart, (const float[3]){sinf(yaw), 0, cosf(yaw)}, (step & 0xFFFFu) | 1u << 18 | (aura >> 4 & 7u) << 20 | (aura >> 8) << 24);
    }
    if (psy) {  /* gx_psycho_smash.h: bit 20, bit 21 let go, 24-31 how strong */
        const uint32_t n = ld32(STEP) + 1u - (g_smash[s].start ? g_smash[s].start : g_smash[s].out);
        spear_send(view, s, me, (const float[3]){0, 0, 1}, (n & 0xFFFFu) | 1u << 20 | (g_smash[s].out ? 1u << 21 : 0u) | (uint32_t)(g_smash[s].power * 255.0f) << 24);
    }
    if (g_axel[s].start && ld32(STEP) + 1u - g_axel[s].start >= k_ax.go) {  /* gx_axel_tornado.h: bits 20 to 22, 24-31 how much of her time is left */
        const uint32_t n = ld32(STEP) + 1u - g_axel[s].start;
        spear_send(view, s, me, (const float[3]){0, 0, 1}, (n & 0xFFFFu) | 7u << 20 | (uint32_t)(255.0f * fmaxf(0.0f, 1.0f - (float)n / (float)k_ax.steps)) << 24);
    }
    if (dash) {  /* gx_psycho_smash.h: bits 20 and 22, 24-31 how long the way was; it stays where he went, he rides on */
        const float p[3] = {g_dash[s].to[0], g_dash[s].to[1] + 0.75f, g_dash[s].to[2]}, d[3] = {g_dash[s].from[0] - g_dash[s].to[0], g_dash[s].from[1] - g_dash[s].to[1], g_dash[s].from[2] - g_dash[s].to[2]};
        spear_send(view, s, p, d, ((ld32(STEP) + 1u - g_dash[s].start) & 0xFFFFu) | 5u << 20 | (uint32_t)fminf(255.0f, 4.0f * sqrtf(dot3(d, d))) << 24);
    }
    if (blast >= 0) {
        spear_send(view, s, me, (const float[3]){0, 0, 1}, (uint32_t)blast | 3u << 16);
    }
    if (g_spear[s].target && (int32_t)(step - g_spear[s].start) >= 0) spear_send(view, s, g_spear[s].p, g_spear[s].go, (step - g_spear[s].start) & 0xFFFFu);
    if (burst) spear_send(view, s, g_spear[s].p, g_spear[s].go, (step - g_spear[s].hit) | 1u << 16);
    if (aims || shell) for (int k = 0; k < 3; k++) if (k == 2 ? shell : aims && g_mis[s].seen[k]) {
        float p[3];
        rival_heart(k == 2 ? shell : g_mis[s].seen[k], p);
        spear_send(view, s, p, (const float[3]){0, 0, 1}, (step & 0xFFFFu) | 2u << 16 | 12u << 20);
    }
    if (lock) {
        float p[3];
        rival_heart(g_spear[s].seen, p);
        spear_send(view, s, p, (const float[3]){0, 0, 1}, (step & 0xFFFFu) | 2u << 16);
    }
}
/* gx_items.h item_fx_show 4 / 5: the wisp of his power at his right shoulder, looking where he goes; bits 28-31: it comes (first steps) and goes (last) */
static void wisp_send(const float view[12], uint32_t r, uint32_t what, uint32_t left, uint32_t all) {
    const float yaw = rf(r + R_YAW), go[3] = {sinf(yaw), 0, cosf(yaw)};
    float p[3];
    get3(r + R_POS, p);
    p[0] += 0.85f * go[2]; p[2] -= 0.85f * go[0]; p[1] += 0.95f;
    const uint32_t gone = all - left, a = gone < 10u ? gone / 2u + 1u : left < 20u ? left / 4u + 1u : 15u;
    spear_send(view, seat_of(r), p, (const float[3]){-go[0], 0, -go[2]}, (ld32(STEP) & 0xFFFFu) | 11u << 20 | what << 24 | (a > 15u ? 15u : a) << 28);   /* it looks back at who watches */
}
/* gx_items.h item_fx_show 6 / 7: what the wisp's power turns him into (items_form), in his place, its nose the way he travels */
static void form_send(const float view[12], uint32_t r, uint32_t what, uint32_t left, uint32_t all, float out[3], float way[3]) {
    static float was[8][3], dir[8][3];
    static uint32_t at[8];
    const int s = seat_of(r) & 7;
    const uint32_t step = ld32(STEP);
    const float yaw = rf(r + R_YAW);
    float p[3];
    get3(r + R_POS, p);
    if (step != at[s]) {
        float d[3] = {p[0] - was[s][0], p[1] - was[s][1], p[2] - was[s][2]};
        const float l = sqrtf(dot3(d, d));
        if (step - at[s] > 3u || l < 0.02f || l > 4.0f) { dir[s][0] = sinf(yaw); dir[s][1] = 0; dir[s][2] = cosf(yaw); }
        else for (int k = 0; k < 3; k++) dir[s][k] += 0.25f * (d[k] / l - dir[s][k]);   /* eased: no jitter from step to step */
        memcpy(was[s], p, sizeof p); at[s] = step;
    }
    p[1] += 0.85f;
    const uint32_t gone = all - left, a = gone < 12u ? gone + 1u : left < 16u ? left / 2u + 1u : 15u;
    spear_send(view, s, p, dir[s], (step & 0xFFFFu) | 11u << 20 | what << 24 | (a > 15u ? 15u : a) << 28);
    memcpy(out, p, sizeof p); memcpy(way, dir[s], sizeof dir[s]);
}
/* The flash he leaves is not on his body, which may be far away or not drawn at all: the first racer drawn in a view brings it along (rr_anim.c). */
int chaos_gone(void) {
    if (items_seen() || mis_shown()) return 1;
    const uint32_t now = ld32(STEP) + 1u;
    for (int s = 0; s < 8; s++) if ((g_gone[s].at && now - g_gone[s].at < GONE_STEPS) || (g_axel[s].trail && now - g_axel[s].trail < k_ax.fire)) return 1;
    return 0;
}
void chaos_gone_send(uint32_t racer, const float at[3]) {
    extern unsigned long long g_game_frames_done;
    static unsigned long long sent[4];       /* by view: once a picture is enough */
    const uint32_t now = ld32(STEP) + 1u;
    if (!chaos_gone()) return;
    float view[12] = {0}, me[3], near = 1e30f;
    uint32_t is = 9;
    get3(racer + R_POS, me);
    for (uint32_t w = 0; w < 4u && w < ld32(GAME_HUMAN_COUNT); w++) {
        float m[12], off = 0;
        for (uint32_t k = 0; k < 12; k++) m[k] = rf(0x81A0583Cu + 0x30u * w + 4u * k);
        for (int r = 0; r < 3; r++) { const float d = dot3(m + 4 * r, me) + m[4 * r + 3] - at[r]; off += d * d; }
        if (off < near) { near = off; is = w; memcpy(view, m, sizeof m); }
    }
    if (is >= 4u || !(near < 100.0f) || sent[is] == g_game_frames_done + 1u) return;
    sent[is] = g_game_frames_done + 1u;
    for (uint32_t r = GAME_PLAYERS; r < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; r += GAME_PLAYER_SIZE) {   /* the items' shields (gx_items.h: bits 20 to 23 = 8, 24-25 which, 26-31 its time, 16 it breaks) */
        uint32_t left, burst;
        const int kind = items_shield(r, &left, &burst);
        if (!kind) continue;
        float p[3];
        get3(r + R_POS, p);
        p[1] += 0.62f;
        const uint32_t which = kind == ITEM_GHOST ? 0u : (uint32_t)kind;   /* two bits: 0 = the Jade Ghost's haze */
        if (kind == ITEM_GHOST && items_form(r) == 2) { float q[3], w[3]; form_send(view, r, 7u, left * 480u / 600u, 480u, q, w); continue; }   /* the ghost itself, no haze round it */
        if (kind == ITEM_GHOST) wisp_send(view, r, 5u, left * 480u / 600u, 480u);
        spear_send(view, seat_of(r), p, (const float[3]){0, 0, 1}, burst != ~0u ? burst | 1u << 16 | 8u << 20 | which << 24 : (ld32(STEP) & 0xFFFFu) | 8u << 20 | which << 24 | (left >= 600u ? 63u : left * 63u / 600u) << 26);
    }
    for (uint32_t r = GAME_PLAYERS; r < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; r += GAME_PLAYER_SIZE) {   /* gx_items.h item_fx_show: bits 20 to 23 = 11, 24-27 what: 0 a bolt of lightning, 1 the rocket's flame */
        uint32_t bolt, rocket;
        if (!items_fx(r, &bolt, &rocket)) continue;
        float p[3];
        get3(r + R_POS, p);
        if (bolt != ~0u) spear_send(view, seat_of(r), p, (const float[3]){0, 0, 1}, bolt | 11u << 20);
        if (rocket && items_form(r) == 1) {                 /* the rocket itself, its flame out of its tail */
            float q[3], w[3];
            form_send(view, r, 6u, rocket, items_rocket_all(r), q, w);
            for (int k = 0; k < 3; k++) q[k] -= 0.95f * w[k];
            spear_send(view, seat_of(r), q, w, (ld32(STEP) & 0xFFFFu) | 11u << 20 | 8u << 24 | (rocket < 30u ? rocket / 2u : 15u) << 28);
            continue;
        }
        if (rocket) wisp_send(view, r, 4u, rocket, items_rocket_all(r));
        if (rocket) { const float yaw = rf(r + 0x1F4u); p[1] += 0.55f; spear_send(view, seat_of(r), p, (const float[3]){sinf(yaw), 0, cosf(yaw)}, (ld32(STEP) & 0xFFFFu) | 11u << 20 | 1u << 24 | (rocket < 30u ? rocket / 2u : 15u) << 28); }
    }
    for (int s = 0; s < 8; s++) for (int k = 0; k < MISSILES; k++) {   /* gx_missiles.h: bits 20 to 23 = 4, the view as it is: the points are the world's */
        const MissileTrail* t = &g_mtrail[s][k];
        if (t->head && ld32(STEP) - t->at[(t->head - 1u) % MISSILE_POINTS].step < MISSILE_SMOKE) gx_boost_aura(view, (ld32(STEP) & 0xFFFFu) | (uint32_t)k << 16 | 4u << 20, (unsigned)s, 0, 2097152u);
    }
    for (int i = 0; i < ITEM_TRAPS; i++) {  /* spikes and springs on the road (gx_items.h: 9 = spikes, 10 = spring; 0-15 steps since it was driven into, 24-31 how far it has come up) */
        const ItemTrap* t = items_trap(i);
        if (!t) continue;
        const float *y = t->up, *z = t->go, x[3] = {y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0]};
        const float deep = -(dot3(view + 8, t->at) + view[11]);
        if (deep < -4.0f || deep > 260.0f) continue;
        float m[12];
        for (int r = 0; r < 3; r++) { const float* v = view + 4 * r; m[4 * r] = dot3(v, x); m[4 * r + 1] = dot3(v, y); m[4 * r + 2] = dot3(v, z); m[4 * r + 3] = dot3(v, t->at) + v[3]; }
        const uint32_t age = ld32(STEP) - t->born, since = t->hit ? ld32(STEP) + 1u - t->hit : 0xFFFFu;
        if (t->kind >= ITEM_EGGMAN) gx_boost_aura(m, (since > 0xFFFFu ? 0xFFFFu : since) | 11u << 20 | (t->kind == ITEM_EGGMAN ? 2u : 3u) << 24 | (age < 15u ? age : 15u) << 28, (unsigned)seat_of(racer), 0, 2097152u);   /* a monitor, a bomb */
        else gx_boost_aura(m, (since > 0xFFFFu ? 0xFFFFu : since) | (t->kind == ITEM_SPIKES ? 9u : 10u) << 20 | (age < 12u ? 1u + age * 21u : 255u) << 24, (unsigned)seat_of(racer), 0, 2097152u);
    }
    for (int s = 0; s < 8; s++) {          /* Blaze's fire on the road, and the whirl that runs along it (gx_axel_tornado.h: bits 20 to 23) */
        const uint32_t n = now - g_axel[s].trail;
        if (!g_axel[s].trail || n >= k_ax.fire || g_axel[s].places < 2) continue;
        spear_send(view, s, g_axel[s].line[0], (const float[3]){0, 0, 1}, (n & 0xFFFFu) | 0xFu << 20 | (uint32_t)(255.0f * fminf(1.0f, (float)n / (float)k_ax.go)) << 24);
    }
    for (int s = 0; s < 8; s++) {
        if (!g_gone[s].at || now - g_gone[s].at >= GONE_STEPS) continue;
        float p[3] = {g_gone[s].p[0], g_gone[s].p[1] + 0.8f, g_gone[s].p[2]};
        static int by = -1;                  /* SR_CHAOS_GONE=<units> (tests): the flash so far ahead of whoever looks */
        if (by < 0) by = env_int("SR_CHAOS_GONE");
        if (by) { static Place w[WAY_POINTS]; const int n = way_ahead(racer, (float)by, w, WAY_POINTS); if (n > 1) { memcpy(p, w[n - 1].p, sizeof p); p[1] += 0.8f; } }
        spear_send(view, s, p, (const float[3]){0, 0, 1}, ((now - g_gone[s].at) & 0xFFFFu) | 6u << 20 | g_gone[s].swap << 24);
    }
}
/* rr_run.c: his throw: steps since it began, -1 = none */
int chaos_throw(uint32_t racer, int* boost) {
    const int s = seat_of(racer);
    if (s < 0 || !g_cc[s].started || !g_spear[s].thrown) return -1;
    const uint32_t n = ld32(STEP) - g_spear[s].thrown;
    *boost = g_spear[s].boost;
    return n < 60u ? (int)n : -1;
}
static int riding(uint32_t racer) { return ld8(racer + R_STATE) == 5u && !ld8(racer + 0x1032u) && !ld8(racer + 0xBDu); }

/* On the Chaos Emerald left / right on the D-pad change between the three; the game does not get them then. */
void chaos_pad(int port, GcPad* p) {
    static uint16_t was[4];
    if (port < 0 || port >= 4 || !p) return;
    const uint16_t now = p->buttons & 3u, press = (uint16_t)(now & ~was[port]);
    was[port] = now;
    for (int s = 0; s < 8; s++) {
        const uint32_t racer = GAME_PLAYERS + (uint32_t)s * GAME_PLAYER_SIZE;
        if (!g_cc[s].started || ld32(racer) != GAME_PAD_BASE + (uint32_t)port * GAME_PAD_SIZE || !super_shadow_racer(racer) || !shoes_race_started()) continue;
        p->buttons &= (uint16_t)~3u;
        if (!press || g_blast[s].start) continue;
        g_move[s] = (g_move[s] + (press & 2u ? 1 : MOVES - 1)) % MOVES;
        g_spear[s].seen = 0;
        g_aura[s] = 0;
        sound(s, SND_SWITCH);
        rt_log("[chaos] player %d changes to %s", s + 1, k_move[g_move[s]]);
    }
}

/* patches.txt 818160CC: every racer once a step */
void chaos_step(Cpu* c, uint32_t racer) {
    const int s = seat_of(racer);
    if (s < 0) return;
    const uint32_t step = ld32(STEP), state = ld8(racer + R_STATE);
    static int trace = -1;
    if (trace < 0) trace = env_int("SR_CHAOS_TRACE");
    if (trace && shoes_race_started()) trace_hits(racer);
    if (trace > 1 && s == 0 && shoes_race_started() && step % (trace > 2 ? 4u : 20u) == 0)   /* SR_CHAOS_TRACE=2: his state, speed, air and stick */
        rt_log("[ride] step %u: top %.1f, boost %.1f, grip %.3f; gear %u state %u, %.0f km/h, air %.0f, stick %d %d", step, rf(racer + R_BLOCKS + 8) * 216.0f, rf(racer + R_BLOCKS + 0x34) * 216.0f, rf(racer + 0x998u), ld8(racer + 0xBBu), state, rf(racer + R_SPEED) * 216.0f, rf(racer + 0x984u), (int8_t)ld8(ld32(racer) + 0x18u), (int8_t)ld8(ld32(racer) + 0x19u));
    burn_step(racer);
    void bike_on_foot(uint32_t r);
    bike_on_foot(racer);
    if (s == 0 && shoes_race_started()) {                    /* SR_CHAOS_CHAR=<steps>: player 1 himself is charred by racer 2, every so many steps */
        static int each = -1;
        static uint32_t from;
        if (each < 0) each = env_int("SR_CHAOS_CHAR");
        if (each > 0 && !from) from = step;
        if (each > 0 && step - from >= (uint32_t)each && state == 5u) { from = step; burn(c, racer, GAME_PLAYERS + GAME_PLAYER_SIZE); }
    }
    if (!chaos_has(racer) || !shoes_race_started()) {
        g_cc[s].bar = 0;
        g_cc[s].jumped = g_cc[s].used = 0;
        g_cc[s].started = 0;
        g_talk[s].until = g_talk[s].own = 0;
        g_aura[s] = 0;
        g_spear[s].target = g_spear[s].seen = 0;
        g_spear[s].hit = g_spear[s].thrown = 0;
        g_blast[s].start = 0;
        g_blast[s].falls = 0;
        memset(&g_smash[s], 0, sizeof g_smash[s]);
        memset(&g_dash[s], 0, sizeof g_dash[s]);
        g_gone[s].at = 0;
        g_axel[s].start = g_axel[s].trail = 0;
        g_axel[s].falls = 0;
        if (!shoes_race_started()) { memset(&g_mis[s], 0, sizeof g_mis[s]); memset(g_mtrail[s], 0, sizeof g_mtrail[s]); }
        return;
    }
    static int every = -1, full;
    if (every < 0) { every = env_int("SR_CHAOS_EVERY"); full = env_int("SR_CHAOS_FILL"); }
    if (!g_cc[s].started) {
        g_cc[s].started = 1;
        g_cc[s].bar = full ? 1.0f : 0.0f;
        g_cc[s].tests = step;
        const int m = env_int("SR_CHAOS_SPEAR"), taken = ability_on_racer(racer) - ABILITY_CHAOS_CONTROL;
        if (m || !super_shadow_racer(racer))                 /* on the Chaos Emerald the one he used last */
        g_move[s] = m ? (m == 2 ? MOVE_BLAST : MOVE_SPEAR) : taken >= 0 && taken <= MOVE_MISSILES ? taken : MOVE_CONTROL;
    }
    if (!g_blast[s].start && !g_smash[s].start && !g_axel[s].start) fill(s, k_cc.step);
    if (g_cc[s].bar >= (g_move[s] == MOVE_SPEAR ? k_cc.spear : smash_need(g_move[s]))) g_aura[s] += g_aura[s] < AURA_STEPS;
    else g_aura[s] -= g_aura[s] > 0;
    spear_step(c, racer, s);
    blast_step(c, racer, s);
    /* a trick: from a jump's trick states back to the road */
    if (state == 5u && g_cc[s].was_state >= 8u && g_cc[s].was_state <= 13u) {
        const uint32_t rank = ld8(racer + R_RANK);
        fill(s, k_cc.trick + k_cc.rank * (float)(rank < 7u ? rank : 0u));
        rt_log("[chaos] step %u: player %d lands a trick, rank %u: bar %.2f", step, s + 1, rank, g_cc[s].bar);
    }
    if (g_cc[s].arrives && step - g_cc[s].used >= k_cc.hold + k_cc.back / 2u) {  /* the camera reaches him */
        g_cc[s].arrives = 0;
        sound(s, SND_ARRIVE);
    }
    if (g_cc[s].was_state != state && state == 3u && g_cc[s].used && step - g_cc[s].used < 240u)
        rt_log("[chaos] step %u: player %d FELL %u steps after the jump", step, s + 1, step - g_cc[s].used);
    g_cc[s].was_state = state;
    const int z = (ld32(ld32(racer) + 8u) & PAD_Z) != 0, pressed = z && !g_cc[s].held;
    g_cc[s].held = z;
    const int test = every > 0 && step - g_cc[s].tests >= (uint32_t)every;
    if (g_move[s] == MOVE_SMASH) {
        if (test && !g_smash[s].start && !g_smash[s].out && riding(racer)) g_cc[s].tests = step;
        smash_step(c, racer, s, z || (every > 0 && step - g_cc[s].tests < k_ps.hold + 5u), test);
        return;
    }
    if (g_move[s] == MOVE_TORNADO) {
        if (pressed && g_cc[s].bar >= 1.0f) g_axel[s].waits = 1;   /* held in the air: when she rides */
        if (!z) g_axel[s].waits = 0;
        const int go = test || g_axel[s].waits;
        if (go && !g_axel[s].start && riding(racer)) { g_cc[s].tests = step; g_axel[s].waits = 0; }
        axel_step(c, racer, s, go);
        return;
    }
    if (g_move[s] == MOVE_MISSILES) {
        if (test) g_cc[s].bar = 1.0f;
        g_mis[s].used = 1;
        mis_step(c, racer, s);
        if (pressed && g_cc[s].bar >= k_mis.cost) g_mis[s].waits = 1;        /* in the air, or nobody in sight, and still held: as soon as it can */
        if (!z) g_mis[s].waits = 0;
        mis_move(c, racer, s, test || g_mis[s].waits);
        return;
    }
    if (g_move[s] == MOVE_DASH) {
        if (trace && g_dash[s].start && (step + 1u - g_dash[s].start) % 10u == 0 && step - g_dash[s].start < 45u) {   /* does he come out along the course? */
            static Place w[8];
            const int n = way_ahead(racer, 12.0f, w, 8);
            if (n > 1) rt_log("[dashway] +%u: he looks %.0f degrees, the course goes %.0f, he is %.1f beside it", step + 1u - g_dash[s].start, rf(racer + R_YAW) * 57.3f,
                              atan2f(w[n - 1].p[0] - w[0].p[0], w[n - 1].p[2] - w[0].p[2]) * 57.3f, (rf(racer + R_POS) - w[0].p[0]) * w[0].go[2] - (rf(racer + R_POS + 8) - w[0].p[2]) * w[0].go[0]);
        }
        if (pressed && g_cc[s].bar >= k_td.cost) {
            g_dash[s].waits = 1;         /* pressed in the air or on a rail and still held: when he rides */
            if (!riding(racer)) rt_log("[dash] step %u: player %d has to wait (state %u, %u, %u)", step, s + 1, state, ld8(racer + 0x1032u), ld8(racer + 0xBDu));
        }
        if (!z) g_dash[s].waits = 0;
        if (!riding(racer) || !(test || g_dash[s].waits) || (int32_t)(step - g_dash[s].later) < 0 || (g_dash[s].start && step + 1u - g_dash[s].start < k_td.again)) return;
        if (!chaos_control(c, racer, s, 1)) { g_dash[s].later = step + 8u; return; }   /* no safe place yet: he keeps the bar, held Z tries again */
        if (test) g_cc[s].tests = step;
        g_dash[s].waits = 0;
        g_dash[s].start = step + 1u;
        g_cc[s].used = step;
        g_cc[s].bar = fmaxf(0.0f, g_cc[s].bar - k_td.cost);
        psy_sound(s, PSY_DASH, 1);
        return;
    }
    if (g_move[s] == MOVE_SPEAR) {
        const int can = riding(racer) && !g_spear[s].target && (test || g_cc[s].bar >= k_cc.spear);
        if (!can) g_spear[s].seen = 0;
        else if (step - g_spear[s].looked >= 6u) { g_spear[s].looked = step; g_spear[s].seen = spear_sight(racer, s, 0); }
        if (!can || !(test || pressed) || !spear_throw(racer, s)) return;
        g_cc[s].tests = step;
        g_cc[s].bar = fmaxf(0.0f, g_cc[s].bar - k_cc.spear);
        g_spear[s].seen = 0;
        sound(s, SND_FIRE);
        say(s, SND_TAKE_THIS, 70);
        return;
    }
    if (g_blast[s].start || !riding(racer) || !(test || (pressed && g_cc[s].bar >= 1.0f))) return;
    if (test) g_cc[s].tests = step;
    if (g_move[s] == MOVE_BLAST) {
        g_blast[s].start = step + 1u;
        g_blast[s].done = g_blast[s].falls = 0;
        g_blast[s].hits = g_blast[s].things = 0;
        g_cc[s].bar = 0;
        say(s, SND_BLAST, BLAST_END);
        rt_log("[chaos] step %u: player %d begins the blast at %.0f km/h", step, s + 1, rf(racer + R_SPEED) * 216.0f);
        return;
    }
    if (chaos_control(c, racer, s, 0)) {
        memcpy(g_gone[s].p, g_cc[s].from, sizeof g_gone[s].p);
        g_gone[s].at = step + 1u;
        g_gone[s].swap = 0;
        g_cc[s].used = step;
        g_cc[s].bar = 0;
        g_cc[s].arrives = 1;
        sound(s, SND_WARP);
        say(s, SND_VOICE, 110);
    }
}
float chaos_bar(unsigned seat) {    /* the HUD: 0..1, -1 = no bar */
    return seat < 8u && g_cc[seat].started ? g_cc[seat].bar : -1.0f;
}
/* rr_anim.c, gx_render.c racer_outline: the ability in bits 4-5, how strong in 8-15; 0 = no aura */
uint32_t chaos_aura(uint32_t racer) {
    const int s = seat_of(racer);
    return s >= 0 && g_cc[s].started && g_aura[s] && g_move[s] != MOVE_MISSILES ? (uint32_t)(g_move[s] < MOVE_SMASH ? g_move[s] : g_move[s] == MOVE_TORNADO ? 4 : 3) << 4 | (uint32_t)g_aura[s] * (g_move[s] == MOVE_TORNADO ? 80u /* orange over purple turns her pink */ : 255u) / AURA_STEPS << 8 : 0u;
}
int chaos_move(unsigned seat) { return seat < 8u ? g_move[seat] : 0; }  /* 0 Chaos Control, 1 Chaos Spear, 2 Chaos Blast, 3 Psycho Smash, 4 Teleport Dash, 5 Axel Tornado */
float chaos_flash(unsigned seat) {  /* the light as he goes: 1 falling to 0; Chaos Blast's: below 0 */
    if (seat < 8u && g_cc[seat].started && g_blast[seat].start) {
        const int w = (int)(ld32(STEP) + 1u - g_blast[seat].start) - BLAST_AT;
        return w >= 0 && w < 16 ? (float)w / 16.0f - 1.0f : 0.0f;
    }
    if (seat >= 8u || !g_cc[seat].started || !g_cc[seat].used) return 0.0f;
    const uint32_t n = ld32(STEP) - g_cc[seat].used;
    if (g_move[seat] == MOVE_TORNADO || g_move[seat] == MOVE_MISSILES) return 0.0f;
    if (g_move[seat] == MOVE_DASH) return n < 6u ? 0.45f - (float)n * 0.075f : 0.0f;   /* three in a row: only a blink */
    return n < 12u ? 1.0f - (float)n / 12.0f : 0.0f;
}
int chaos_prompt(unsigned seat) {   /* the Z button is shown */
    if (seat < 8u && g_cc[seat].started && g_move[seat] == MOVE_SPEAR) return g_spear[seat].seen != 0;
    if (seat < 8u && g_cc[seat].started && g_move[seat] == MOVE_MISSILES) return g_mis[seat].seen[0] != 0;
    if (seat < 8u && g_cc[seat].started && g_move[seat] == MOVE_SMASH) return !g_smash[seat].start && !g_smash[seat].out && g_cc[seat].bar >= k_ps.least && riding(GAME_PLAYERS + seat * GAME_PLAYER_SIZE);
    if (seat < 8u && g_cc[seat].started && g_move[seat] == MOVE_TORNADO) return !g_axel[seat].start && g_cc[seat].bar >= 1.0f && riding(GAME_PLAYERS + seat * GAME_PLAYER_SIZE);
    if (seat < 8u && g_cc[seat].started && g_move[seat] == MOVE_DASH) return g_cc[seat].bar >= k_td.cost && riding(GAME_PLAYERS + seat * GAME_PLAYER_SIZE);
    return seat < 8u && g_cc[seat].started && !g_blast[seat].start && g_cc[seat].bar >= 1.0f && riding(GAME_PLAYERS + seat * GAME_PLAYER_SIZE);
}
/* The camera's way after him (cam_presets.c): 0 while it stays, up to 1 when it has him, -1 = no jump. start and end of the
 * way, and where along it the camera is now. */
float chaos_camera(uint32_t racer, float start[3], float now[3], float end[3]) {
    const int s = seat_of(racer);
    if (s < 0 || !g_cc[s].jumped || !g_cc[s].places) return -1.0f;
    const uint32_t n = ld32(STEP) - g_cc[s].jumped;
    if (n >= g_cc[s].hold + g_cc[s].back) { g_cc[s].jumped = 0; return -1.0f; }
    float t = n < g_cc[s].hold ? 0.0f : (float)(n - g_cc[s].hold) / (float)g_cc[s].back;
    t = t * t * (3.0f - 2.0f * t);
    const float at = t * (float)(g_cc[s].places - 1);
    const int i = (int)at < g_cc[s].places - 1 ? (int)at : g_cc[s].places - 2;
    for (int k = 0; k < 3; k++) {
        const float a = g_way[s][i][k], b = g_way[s][i + 1][k];
        start[k] = g_way[s][0][k];
        now[k] = a + (at - (float)i) * (b - a);
        end[k] = g_way[s][g_cc[s].places - 1][k];
    }
    if (g_axel[s].start) {                   /* a little higher, so the weave of her fire is seen */
        const float up = fminf(1.0f, (float)n / 9.0f);
        now[1] += 3.2f * up * up * (3.0f - 2.0f * up) * (1.0f - t);
    }
    return t;
}
