/* rr-anim: Riders Rebuilt's own character animation, drawn on top of the game (docs/notes/speed-shoes.md).
 *
 * Render-only. The game keeps computing its own pose in guest memory, untouched, so the online state checksum,
 * recordings and replays never see this module. At a racer's draw (the player draw tasks f_8180F738 1P and
 * f_8180ED78 split screen) we read the game's inputs, build our own bone matrices on the host, and the GX layer
 * (gx_fifo.c load_indexed) reads ours instead of the game's while that racer's model is drawn.
 *
 * The game's chain (Ninja Next, main.dol): nnCalcMatrixListTRSList 80070CD0 (per-node TRS -> world matrix list,
 * node 0x80 bytes: +0 flags, +4 palette index s16, +6 parent s16, +0x30 inverse bind 3x4; TRS 0x28 bytes:
 * translation, quaternion x y z w, scale), nnCalcMatrixPaletteMatrixList 80070BF0, the view multiply 80073610,
 * then nnDrawObjectExt 8004F4C8 / nnDrawObjectLtd 800501D4 (obj, palette, node status).
 *
 * Our palette entry for node i: F'[i] = X * M'[i] * IB[i], with X taken from the game's own result at one node
 * (X = F[n0] * inverse(M[n0] * IB[n0])), so the view / base transforms never have to be rebuilt.
 *
 * SR_RRANIM=1 turns it on (racer 0, any character, testing). SR_RRANIM_CHECK=1 logs how well our rebuild of the
 * game's own pose matches (the self-test). SR_RRANIM_DUMP=<file> writes racer 0's node table once (local use). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bike_gear.h"
#include "game_addrs.h"
#include "gear_icon.h"
#include "running_shoes.h"
#include "gx.h"
#include "gx_render.h"
#include "runtime.h"
#include "rr_anim.h"
#include "gear_ability.h"
#include "settings.h"

enum { RR_RACERS = 8 };

typedef RrMtx Mtx;

typedef struct {
    uint32_t matlist, obj, trs;  /* from the last nnCalcMatrixListTRSList call for this racer */
    uint32_t racer;              /* guest address */
    uint32_t frame;              /* draw counter when captured */
} Capture;

/* The Player Entry card's clock: online, game frames (the same on every machine; the card's pose ends up in game
 * memory, which the online checksum compares); offline, video fields as before. */
static uint32_t menu_fields(void) {
    int netplay_in_session(void);
    uint32_t vi_field_count(void), netplay_game_frame(void);
    return netplay_in_session() ? netplay_game_frame() : vi_field_count();
}
static Capture g_cap[RR_RACERS];
static uint32_t g_draws;
static int g_env = -1, g_check, g_dumped;

/* Armed overrides, one per racer: armed at the racer's draw call, disarmed when his draw task returns
 * (rr_anim_draw_end; the matrix buffer is shared with everything drawn later). Loads are matched by
 * content (the game's palette entry they equal) or, for indexed loads, by address [lo, hi). */
typedef struct {
    uint32_t lo, hi, step;
    int np;
    int by_palette_value;  /* 1 = rigid parts drawn with a copy of a palette entry (a re-fitted body): matched by value */
    uint32_t ov[RR_MAX_NODES * 12], pal[RR_MAX_NODES * 12];
    /* rigid parts (nodes without a palette entry, e.g. the shoes on the toe bones): the game builds view x node in
     * a scratch matrix and loads that, so they are matched by value (game's) and replaced by ours */
    int nr;
    float rg[RR_MAX_NODES][12];
    uint32_t ro[RR_MAX_NODES][12];
} Armed;
static Armed g_arm[RR_RACERS];
static void win_open(const Armed* A);  /* below: stream windows for indexed loads */
static void win_close(void);
static const uint32_t STEP_COUNTER = 0x8021BB64u;
static void arm_refresh(void) {
    uint32_t now = ld32(STEP_COUNTER);
    int any = 0;
    for (int r = 0; r < RR_RACERS; r++) {
        if (g_arm[r].np && now - g_arm[r].step > 4u) g_arm[r].np = 0;
        any |= g_arm[r].np != 0;
    }
    g_rr_override = any;
}
static uint32_t g_xf_hits, g_val_hits, g_ptr_hits, g_misses;
int g_rr_override;

static float ldf(uint32_t ea) {
    uint32_t v = ld32(ea);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

static void env_init(void) {
    if (g_env >= 0) return;
    const char* e = getenv("SR_RRANIM");
    g_env = e && *e && *e != '0';
    e = getenv("SR_RRANIM_CHECK");
    g_check = e && *e && *e != '0';
}

static int racer_index(uint32_t racer) {
    uint32_t d = racer - GAME_PLAYERS;
    if (d >= RR_RACERS * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return -1;
    return (int)(d / GAME_PLAYER_SIZE);
}

/* ---- 3x4 matrices (GameCube Mtx: rows, column vectors, last column = translation) ---- */
static void m_load(Mtx m, uint32_t ea) {
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 4; k++) m[r][k] = ldf(ea + 4u * (uint32_t)(r * 4 + k));
}
static void m_mul(Mtx o, const Mtx a, const Mtx b) {
    Mtx t;
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 4; k++)
            t[r][k] = a[r][0] * b[0][k] + a[r][1] * b[1][k] + a[r][2] * b[2][k] + (k == 3 ? a[r][3] : 0.0f);
    memcpy(o, t, sizeof t);
}
static int m_inv(Mtx o, const Mtx m) {
    float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1],
          i = m[2][2];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    float det = a * A + b * B + c * C;
    if (fabsf(det) < 1e-12f) return 0;
    float s = 1.0f / det;
    Mtx t;
    t[0][0] = A * s; t[0][1] = -(b * i - c * h) * s; t[0][2] = (b * f - c * e) * s;
    t[1][0] = B * s; t[1][1] = (a * i - c * g) * s;  t[1][2] = -(a * f - c * d) * s;
    t[2][0] = C * s; t[2][1] = -(a * h - b * g) * s; t[2][2] = (a * e - b * d) * s;
    for (int r = 0; r < 3; r++) t[r][3] = -(t[r][0] * m[0][3] + t[r][1] * m[1][3] + t[r][2] * m[2][3]);
    memcpy(o, t, sizeof t);
    return 1;
}
/* local = T(t) * R(q) * S(s) */
static void m_trs(Mtx o, const float t[3], const float q[4], const float s[3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float R[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
                     {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
                     {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}};
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) o[r][k] = R[r][k] * s[k];
        o[r][3] = t[r];
    }
}

/* ---- the node table and a pose (per node local TRS) ---- */
typedef struct {
    int n;
    uint32_t flags[RR_MAX_NODES];
    int16_t pal[RR_MAX_NODES], parent[RR_MAX_NODES];
    uint32_t node_ea[RR_MAX_NODES];
} Nodes;

typedef RrPose Pose;

static int read_nodes(Nodes* nd, uint32_t obj) {
    int n = (int)ld32(obj + 0x28u);
    uint32_t list = ld32(obj + 0x30u);
    if (n <= 0 || n > RR_MAX_NODES || !list) return 0;
    nd->n = n;
    for (int i = 0; i < n; i++) {
        uint32_t ea = list + 0x80u * (uint32_t)i;
        nd->node_ea[i] = ea;
        nd->flags[i] = ld32(ea);
        nd->pal[i] = (int16_t)ld16(ea + 4u);
        nd->parent[i] = (int16_t)ld16(ea + 6u);
    }
    return 1;
}

static uint32_t skeleton_signature(const Nodes* nodes) {
    uint32_t h = (2166136261u ^ (uint32_t)nodes->n) * 16777619u;
    for (int i = 0; i < nodes->n; i++) {
        h = (h ^ (uint16_t)nodes->parent[i]) * 16777619u;
        h = (h ^ nodes->flags[i]) * 16777619u;
        for (int j = 0; j < 12; j++) {
            uint32_t word = ld32(nodes->node_ea[i] + 0x30u + 4u * (uint32_t)j);
            h = (h ^ (word == 0x80000000u ? 0u : word)) * 16777619u;
        }
    }
    return h;
}

/* The signature the Shoes' clips are checked against. A character whose Running Shoes borrow Sonic's clips brings a
 * copy of its body on Sonic's skeleton (character.ini running_shoes_pack): the same joints, its own skin binding, so
 * the inverse bind matrices differ and the plain signature would refuse it. It counts as Sonic's. */
static uint32_t shoes_signature(uint32_t racer, const Nodes* nodes) {
    int shoes_like_sonic(uint32_t racer);
    if (nodes->n == RR_SKATE_NODES && ld8(racer + GAME_RACER_CHARACTER) != 0 && shoes_like_sonic(racer)) return 0x1D2D669Au;
    return skeleton_signature(nodes);
}

static void read_pose(Pose* p, uint32_t trs, int n) {
    for (int i = 0; i < n; i++) {
        uint32_t ea = trs + 0x28u * (uint32_t)i;
        for (int k = 0; k < 3; k++) p->t[i][k] = ldf(ea + 4u * (uint32_t)k);
        for (int k = 0; k < 4; k++) p->q[i][k] = ldf(ea + 0xCu + 4u * (uint32_t)k);
        for (int k = 0; k < 3; k++) p->s[i][k] = ldf(ea + 0x1Cu + 4u * (uint32_t)k);
    }
}

/* world matrices of a pose, as nnCalcMatrixListTRSList builds them: M = parent (or the root base) * T, then
 * flag 0x1000: the rotation part becomes the base's (keeps the root's orientation), else flags 0x40000 /
 * 0x80000 / 0x100000: columns 0 / 1 / 2 normalised (no inherited scale); then * R * S. Special nodes
 * (flags 0x1E000: billboards and the like) keep the game's matrix, moved with their parent. */
static void world(Mtx* out, const Nodes* nd, const Pose* p, const Mtx base, uint32_t game_matlist) {
    for (int i = 0; i < nd->n; i++) {
        int par = nd->parent[i];
        const float(*P)[4] = (par >= 0 && par < i) ? out[par] : base;
        uint32_t fl = nd->flags[i];
        if (!(fl & 0x1E000u)) {
            static const float one[3] = {1, 1, 1}, q0[4] = {0, 0, 0, 1};
            Mtx t, m, l;
            m_trs(t, p->t[i], q0, one);
            m_mul(m, P, t);
            if (fl & 0x1000u) {
                for (int r = 0; r < 3; r++)
                    for (int k = 0; k < 3; k++) m[r][k] = base[r][k];
            } else {
                for (int k = 0; k < 3; k++) {
                    if (!(fl & (0x40000u << k))) continue;
                    float len = sqrtf(m[0][k] * m[0][k] + m[1][k] * m[1][k] + m[2][k] * m[2][k]);
                    if (len > 1e-20f)
                        for (int r = 0; r < 3; r++) m[r][k] /= len;
                }
            }
            static const float t0[3] = {0, 0, 0};
            m_trs(l, t0, p->q[i], p->s[i]);
            m_mul(out[i], m, l);
            continue;
        }
        {
            Mtx g, gp, gpi;
            m_load(g, game_matlist + 0x30u * (uint32_t)i);
            if (par >= 0 && par < i) {
                m_load(gp, game_matlist + 0x30u * (uint32_t)par);
                if (m_inv(gpi, gp)) {
                    m_mul(g, gpi, g);
                    m_mul(out[i], P, g);
                    continue;
                }
            }
            memcpy(out[i], g, sizeof(Mtx));
            continue;
        }
        Mtx l;
        m_trs(l, p->t[i], p->q[i], p->s[i]);
        m_mul(out[i], P, l);
    }
}

/* ---- the pose source (rr_pose.c) ---- */
static Nodes g_nodes;
static Pose g_game_pose, g_pose;
static Mtx g_mw[RR_MAX_NODES], g_gw[RR_MAX_NODES];

static void dump_nodes(int racer, uint32_t obj) {
    const char* path = getenv("SR_RRANIM_DUMP");
    if (!path || g_dumped) return;
    FILE* f = fopen(path, "w");
    if (!f) return;
    g_dumped = 1;
    fprintf(f, "# racer %d obj %08X nodes %d palette %d (character %d gear %d)\n", racer, obj, g_nodes.n,
            (int)ld32(obj + 0x34u), (int)(int8_t)ld8(GAME_PLAYERS + GAME_PLAYER_SIZE * (uint32_t)racer + GAME_RACER_CHARACTER),
            ld8(GAME_PLAYERS + GAME_PLAYER_SIZE * (uint32_t)racer + GAME_RACER_GEAR));
    fprintf(f, "# i parent pal flags  t(x y z)  q(x y z w)  s  world-pos\n");
    for (int i = 0; i < g_nodes.n; i++)
        fprintf(f, "%3d %3d %3d %08X  %8.3f %8.3f %8.3f  %6.3f %6.3f %6.3f %6.3f  %5.2f  %8.2f %8.2f %8.2f\n", i,
                g_nodes.parent[i], g_nodes.pal[i], g_nodes.flags[i], g_game_pose.t[i][0], g_game_pose.t[i][1],
                g_game_pose.t[i][2], g_game_pose.q[i][0], g_game_pose.q[i][1], g_game_pose.q[i][2], g_game_pose.q[i][3],
                g_game_pose.s[i][0], g_gw[i][0][3], g_gw[i][1][3], g_gw[i][2][3]);
    fclose(f);
    rt_log("[rranim] node table of racer %d written to %s (%d nodes)", racer, path, g_nodes.n);
}

/* the running animation draws this racer: one on Sonic's Shoes (shoes_gear.c), or player 1 with the developer
 * variable SR_RRANIM=1 (the prototype's switch, any gear) */
int shoes_racer_on(uint32_t racer);
int shadow_shoes_racer(uint32_t racer);
int shoes_race_started(void);
int shoes_countdown_active(void);
static int shadow_board_hidden(uint32_t racer) {
    return super_shadow_racer(racer) && super_shadow_uses_default_model();
}

static void hide_shadow_board(Pose* pose, int nodes) {
    const int gear_bone = 2;
    if (nodes > gear_bone) memset(pose->s[gear_bone], 0, sizeof pose->s[gear_bone]);
}

/* Super Sonic on the Chaos Emerald: his own native pose, only the boost aura is drawn (gold) */
static int aura_only(uint32_t racer) {
    return ld8(racer + GAME_RACER_CHARACTER) == GAME_CHAR_SUPER_SONIC &&
           ld8(racer + GAME_RACER_GEAR) == GAME_GEAR_CHAOS_EMERALD;
}

/* Super Sonic with the flight option and the flight clips: drawn in our pose (rr_run.c rr_super_flight_apply). Alone the
 * option itself counts, as for Super Shadow; in a room or a recording, that one's value. */
int netplay_in_session(void);
static int super_sonic_flies(uint32_t racer) {
    static int on = -1;
    if (on < 0) { const char* e = getenv("SR_FLYCLIP"); on = e && e[0] == '1'; }  /* off in normal play (rr_run.c) */
    return on && aura_only(racer) && (settings_super_flight() || (!netplay_in_session() && settings_super_flight_setting())) &&
           rr_super_flight_ready();
}

int custom_racer_on(int racer);
const char* custom_gear_for(int ri);
int char_slots_attack_fx(int id);
/* an added character's psychic attack (character.ini attack_effect = psychic): 1 while this racer attacks with it
 * (state 0x15), 2 while it is being hit by such a racer (state 0x16, the attacker's pointer at +0xF38) */
static int g_hold_light;  /* the psychic light round a racer that floats, 1..130; 0 = the full light of a hold or a boost */
static int g_hold_fx;  /* the effect of the last psychic_hold answer: 1 psychic (cyan), 2 fire */
int registry_flight_form(int racer);  /* char_slots.c: 1 = the racer is in its flight figure now (512: a large flame) */
static int psychic_hold(uint32_t racer) {
    g_hold_light = 0;
    uint32_t custom_racer_state(uint32_t racer);
    const uint32_t st = custom_racer_state(racer);
    if (st == 0x15u && (g_hold_fx = char_slots_attack_fx(ld8(racer + GAME_RACER_CHARACTER))) != 0) {
        /* fire: from level 2 the flames are on the weapon (the blade, the ball: gx_charge_aura.h), not on the racer */
        if (g_hold_fx != 2) return 1;  /* nor at level 1: that move is a shout (user, 2026-12-24) */
    }
    if (st == 0x16u) {
        const uint32_t by = ld32(racer + 0xF38u);
        if (by >= GAME_PLAYERS && by < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE && !((by - GAME_PLAYERS) % GAME_PLAYER_SIZE))
            return (g_hold_fx = char_slots_attack_fx(ld8(by + GAME_RACER_CHARACTER))) != 0 ? 2 : 0;
    }
    {   /* boost_effect: a cone of flame while the racer boosts (3) */
        int char_slots_boost_fx(uint32_t racer);
        const int fx = st != 0x15u && st != 0x16u ? char_slots_boost_fx(racer) : 0;
        if (fx == 2) { g_hold_fx = 2; return 3; }
        if (fx == 1) { g_hold_fx = 1; if (rs_racer_row(racer) >= 0) g_hold_light = 191; return 1; }
        int char_slots_float_light(uint32_t racer);
        if (!fx && (g_hold_light = char_slots_float_light(racer)) != 0) { g_hold_fx = 1; return 1; }
    }
    return 0;
}
/* a Running Gear boost's shock ring (gx_render.c shock_ring), its run in the step word */
static void shock_ring_send(const Mtx X, const Mtx base, int ri, uint32_t racer) {
    void chaos_spear_send(uint32_t racer, const float at[3]);  /* chaos_shadow.c: his spear, in the view that is drawn now */
    chaos_spear_send(racer, (const float[3]){X[0][3], X[1][3], X[2][3]});
    uint32_t shoes_shock_age(uint32_t racer);
    const uint32_t age = shoes_shock_age(racer);
    if (age >= 30u) return;
    Mtx at;
    m_mul(at, X, base);
    gx_boost_aura(&at[0][0], age, (unsigned)ri, 0, 4096u);
}
/* a character of fire does its move before the countdown in flames, as in its own game (user, 2026-12-24): the start
 * charge's fire, rising and going out with the move (animation 86). Picture only. */
static void intro_fire(const Mtx X, const Mtx base, int ri, uint32_t racer) {
    int char_slots_fire_character(uint32_t racer);
    static uint32_t from[8], last[8];
    if (ri < 0 || ri >= 8 || shoes_race_started() || ld32(racer + 0x764u) != 86u) return;
    const uint32_t step = ld32(STEP_COUNTER);
    if (step == last[ri]) return;  /* once a step, whichever draw path comes first */
    if (step - last[ri] > 2u) from[ri] = step;
    last[ri] = step;
    const uint32_t t = step - from[ri];
    const int fire = char_slots_fire_character(racer);
    int rr_own_intro_on(uint32_t racer);                    /* rr_run.c: a psychic does his in the light of his hold */
    if (t >= 130u || (!fire && !(rr_own_intro_on(racer) && char_slots_attack_fx(ld8(racer + GAME_RACER_CHARACTER)) == 1))) return;
    Mtx aura;
    m_mul(aura, X, base);
    const float k = sinf(3.14159265f * (float)t / 130.0f);
    gx_boost_aura(&aura[0][0], (uint32_t)(255.0f * (k > 0.0f ? k : 0.0f)) | 1u << 10, (unsigned)ri, 0, fire ? 16u | 2048u : 16u | 4u);
}
/* On Running Gear a racer who stands or turns on the spot stays upright (user, 2026-12-26: "like his whole body is a bobble
 * head"). The game rocks and leans the whole figure there, as a rider on a board: its drawn matrix is racer +0xC4, the same
 * without the lean is +0x400 (rotation, along the ground) at +0x1E4. X = view * the drawn matrix. The lean comes back with the
 * speed. It goes into the base of our pose, never into X: some of the game's own parts are drawn with X and matched by it.
 * Picture only. */
static void stand_steady(Mtx base, int ri, uint32_t racer) {
    static float eased[8];
    static uint32_t last[8];
    int mech_racer(uint32_t racer);                          /* the Cyclone in the air too: out of a trick the drawn matrix keeps the trick's turn, and it flew upside down */
    const int mech = mech_racer(racer);
    if (ri < 0 || ri >= 8 || (rs_racer_row(racer) < 0 && !mech)) return;
    const float kmh = fabsf(ldf32(racer + 0xAACu)) * 216.0f;
    int astray = 0;                                          /* the machine always points the way it goes: a boarder stands across in a turbulence, and after a trick */
    if (mech && shoes_race_started()) {
        const unsigned st = ld8(racer + 0x1034u);
        float d = 0, l = 0;
        for (uint32_t r = 0; r < 3; r++) { const float x = ldf32(racer + 0xCCu + 16u * r), y = ldf32(racer + 0x408u + 16u * r); d += x * y; l += x * x; }
        astray = st == 6u || st == 7u || st == 16u || st == 25u ||  /* 25: out of air, on its feet: a trick's or a drift's turn stayed (user, 2026-12-30: "facing to the right a bit") */
                  (st == 5u && l > 0.0f && d < 0.88f * sqrtf(l));
    }
    const float want = mech ? (float)astray : ld8(racer + 0x1034u) == 5u && shoes_race_started() && isfinite(kmh) ? 1.0f - fminf(1.0f, fmaxf(0.0f, (kmh - 20.0f) / 50.0f)) : 0.0f;
    const uint32_t step = ld32(STEP_COUNTER);
    if (step - last[ri] > 60u) eased[ri] = want;
    else if (step != last[ri]) eased[ri] += (want - eased[ri]) * 0.15f;
    last[ri] = step;
    const float w = eased[ri];
    if (w < 0.004f) return;
    Mtx drawn, inv, to, turn, out;
    m_load(drawn, racer + 0xC4u);
    if (!m_inv(inv, drawn)) return;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) to[r][c] = drawn[r][c] + (ldf32(racer + 0x400u + 16u * (uint32_t)r + 4u * (uint32_t)c) - drawn[r][c]) * w;
        to[r][3] = drawn[r][3] + (ldf32(racer + 0x1E4u + 4u * (uint32_t)r) - drawn[r][3]) * w;
    }
    for (int c = 0; c < 3; c++) {  /* the mixed axes: square and of length one again */
        for (int k = 0; k < c; k++) {
            const float d = to[0][c] * to[0][k] + to[1][c] * to[1][k] + to[2][c] * to[2][k];
            for (int r = 0; r < 3; r++) to[r][c] -= d * to[r][k];
        }
        const float l = sqrtf(to[0][c] * to[0][c] + to[1][c] * to[1][c] + to[2][c] * to[2][c]);
        if (!(l > 0.2f)) return;
        for (int r = 0; r < 3; r++) to[r][c] /= l;
    }
    m_mul(turn, inv, to);
    m_mul(out, turn, base);
    memcpy(base, out, sizeof out);
}
void custom_racer_send(int ri, uint32_t racer, const float* board, const float* ground);
static BikeLook g_bike_look[8];     /* as the pose was built (rr_anim_draw places the bike by it) */
static int wants(int racer) {
    if (racer < 0 || racer >= RR_RACERS) return 0;
    if (custom_racer_on(racer)) return 1;  /* an added character: the game's model is hidden (custom_racer.c) */
    if (g_env) return racer == 0;
    uint32_t player = GAME_PLAYERS + (uint32_t)racer * GAME_PLAYER_SIZE;
    return shoes_racer_on(player) || shadow_shoes_racer(player) || super_shadow_racer(player) ||
           super_sonic_flies(player) || bike_gear_on(player);
}

/* The flight pose of a Gravity Dive, set after Zero Gravity's own (its animation 17, one for every kind of gear; user, 2026-12-28:
 * "copy how Zero Gravity does it as close as possible"): he lies on the air with his head up, the arms swept back, the legs behind
 * him; a board or a bike is held out to the side in the left hand, its nose outward and ahead; skates and shoes stay on. Every
 * racer's model has the same 71 joints and stands with spread arms as it was built, so one pose does for all. w 0-1. */
float gravity_dive_pose(uint32_t racer);
static void quat_of(const Mtx m, float q[4]) {
    const float t = m[0][0] + m[1][1] + m[2][2];
    if (t > 0) { const float s = 2.0f * sqrtf(t + 1.0f); q[3] = 0.25f * s; q[0] = (m[2][1] - m[1][2]) / s; q[1] = (m[0][2] - m[2][0]) / s; q[2] = (m[1][0] - m[0][1]) / s; return; }
    int i = m[1][1] > m[0][0] ? 1 : 0;
    if (m[2][2] > m[i][i]) i = 2;
    const int j = (i + 1) % 3, k = (i + 2) % 3;
    const float s = 2.0f * sqrtf(fmaxf(1e-9f, 1.0f + m[i][i] - m[j][j] - m[k][k]));
    q[i] = 0.25f * s; q[3] = (m[k][j] - m[j][k]) / s; q[j] = (m[j][i] + m[i][j]) / s; q[k] = (m[k][i] + m[i][k]) / s;
}
static void quat_to(float q[4], const float to[4], float w) {
    const float d = q[0] * to[0] + q[1] * to[1] + q[2] * to[2] + q[3] * to[3], s = d < 0 ? -1.0f : 1.0f;
    float l = 0;
    for (int k = 0; k < 4; k++) { q[k] += (to[k] * s - q[k]) * w; l += q[k] * q[k]; }
    l = sqrtf(l);
    for (int k = 0; k < 4 && l > 0.01f; k++) q[k] /= l;
}
static void dive_pose(const Nodes* nd, uint32_t racer, Pose* p, float w) {
    static const struct { uint8_t from, to; float q[4]; } k_part[] = {           /* joints; how they are turned from how they are built */
        {3, 3, {0, 0, 0, 1}}, {4, 5, {0.51f, 0, 0, 0.86f}}, {6, 6, {0.48f, 0, 0, 0.88f}}, {7, 8, {0.35f, 0, 0, 0.94f}}, {9, 9, {0.20f, 0, 0, 0.98f}},
        {30, 30, {0.42f, 0.18f, -0.08f, 0.88f}}, {31, 31, {0.49f, 0.36f, -0.17f, 0.77f}}, {32, 32, {0.46f, 0.22f, -0.25f, 0.82f}}, {33, 33, {0.09f, 0.25f, 0.14f, 0.95f}},
        {40, 40, {0.42f, -0.18f, 0.08f, 0.88f}}, {41, 41, {0.45f, -0.36f, 0.14f, 0.81f}}, {42, 42, {0.42f, -0.22f, 0.21f, 0.86f}}, {43, 43, {0.05f, -0.40f, -0.18f, 0.90f}},
        {60, 60, {0.53f, 0, 0.02f, 0.85f}}, {61, 61, {0.70f, 0, 0.02f, 0.71f}}, {62, 64, {0.86f, 0.06f, 0.04f, 0.51f}},
        {65, 65, {0.50f, 0, -0.02f, 0.86f}}, {66, 66, {0.73f, 0, -0.02f, 0.68f}}, {67, 69, {0.86f, -0.06f, -0.04f, 0.51f}}};
    static const float one[3] = {1, 1, 1}, none[3] = {0, 0, 0};
    static Mtx turn[RR_SKATE_NODES];
    static uint8_t set[RR_SKATE_NODES];
    if (nd->n != RR_SKATE_NODES) return;
    memset(set, 0, sizeof set);
    for (unsigned i = 0; i < sizeof k_part / sizeof k_part[0]; i++) {
        float q[4] = {0, 0, 0, 1};
        Mtx by;
        quat_to(q, k_part[i].q, 1.0f);
        m_trs(by, none, q, one);
        for (int j = k_part[i].from; j <= k_part[i].to; j++) {
            Mtx ib, rest;
            m_load(ib, nd->node_ea[j] + 0x30u);
            if (!m_inv(rest, ib)) return;
            for (int a = 0; a < 3; a++) rest[a][3] = 0;
            m_mul(turn[j], by, rest);
            set[j] = 1;
        }
    }
    for (int j = 3; j < RR_SKATE_NODES; j++) {
        if (!set[j]) continue;
        const int up = nd->parent[j];
        Mtx inv, l;
        float q[4];
        if (up >= 0 && set[up]) { if (!m_inv(inv, turn[up])) continue; m_mul(l, inv, turn[j]); }
        else memcpy(l, turn[j], sizeof l);
        quat_of(l, q);
        quat_to(p->q[j], q, w);
    }
    static const float k_place[2][3] = {{0, 0.33f, 0}, {0, 0.70f, 0.02f}};       /* joints 3 and 4: the hips */
    for (int j = 0; j < 2; j++) for (int k = 0; k < 3; k++) p->t[3 + j][k] += (k_place[j][k] - p->t[3 + j][k]) * w;
    if (ld8(racer + 0xBEu) != 1) {                               /* not skates: what he rides is in his left hand */
        const float q[4] = {0.01f, 0.41f, -0.17f, 0.90f}, t[3] = {0.55f, 0.83f, -0.28f};
        quat_to(p->q[2], q, w);
        for (int k = 0; k < 3; k++) { p->t[2][k] += (t[k] - p->t[2][k]) * w; p->s[2][k] *= 1.0f - 0.2f * w; }
    }
}
static struct { uint32_t trs; int n; uint8_t was[RR_SKATE_NODES * 0x28]; } g_dive_kept;   /* the game's own pose, put back after the draw */
static void dive_pose_end(void) {
    if (!g_dive_kept.trs) return;
    memcpy(mem_phys(g_dive_kept.trs), g_dive_kept.was, sizeof g_dive_kept.was);
    g_dive_kept.trs = 0;
}
static void dive_pose_begin(uint32_t racer, uint32_t obj, uint32_t trs) {
    dive_pose_end();
    const float w = gravity_dive_pose(racer);
    if (w < 0.004f || !read_nodes(&g_nodes, obj) || g_nodes.n != RR_SKATE_NODES) return;
    static Pose p;
    read_pose(&p, trs, RR_SKATE_NODES);
    memcpy(g_dive_kept.was, mem_phys(trs), sizeof g_dive_kept.was);
    g_dive_kept.trs = trs;
    dive_pose(&g_nodes, racer, &p, w);
    for (uint32_t i = 0; i < RR_SKATE_NODES; i++) {
        for (uint32_t k = 0; k < 3; k++) stf32r(trs + 0x28u * i + 4u * k, p.t[i][k]);
        for (uint32_t k = 0; k < 4; k++) stf32r(trs + 0x28u * i + 0xCu + 4u * k, p.q[i][k]);
        for (uint32_t k = 0; k < 3; k++) stf32r(trs + 0x28u * i + 0x1Cu + 4u * k, p.s[i][k]);
    }
}

/* patches.txt: just before nnCalcMatrixListTRSList in a player draw task (out, obj, trs, base) */
static void skin_close(void);
static void skin_detach(void);
void rr_anim_trs(uint32_t racer, uint32_t out, uint32_t obj, uint32_t trs) {
    env_init();
    skin_detach();  /* a racer's draw task starts: the last one's skinned copy stays readable (rr_anim_frame_copied) */
    int i = racer_index(racer);
    {   /* SR_SKELDUMP=1 (tests): the joints of each racer's model as it was built, once */
        static int on = -1;
        static uint8_t seen[8];
        if (on < 0) on = getenv("SR_SKELDUMP") != NULL;
        if (on && i >= 0 && !seen[i] && read_nodes(&g_nodes, obj)) {
            seen[i] = 1;
            for (int k = 0; k < g_nodes.n; k++) {
                Mtx ib, r;
                m_load(ib, g_nodes.node_ea[k] + 0x30u);
                const int ok = m_inv(r, ib);
                rt_log("[skel] %u n %d: %d parent %d flags %X pal %d rest %.3f %.3f %.3f trs %.3f %.3f %.3f", ld8(racer + GAME_RACER_CHARACTER), g_nodes.n, k, g_nodes.parent[k], g_nodes.flags[k],
                       g_nodes.pal[k], ok ? r[0][3] : -99.0f, ok ? r[1][3] : 0, ok ? r[2][3] : 0, ldf(trs + 0x28u * (uint32_t)k), ldf(trs + 0x28u * (uint32_t)k + 4u), ldf(trs + 0x28u * (uint32_t)k + 8u));
            }
        }
    }
    if (i >= 0) dive_pose_begin(racer, obj, trs); else dive_pose_end();
    int chaos_gone(void);
    if (i < 0 || !(wants(i) || aura_only(racer) || custom_gear_for(i) || chaos_gone())) return;
    g_cap[i].matlist = out;
    g_cap[i].obj = obj;
    g_cap[i].trs = trs;
    g_cap[i].racer = racer;
    g_cap[i].frame = g_draws;
}

/* SR_RRANIM_WHY=1: log each change of the reason racer 0's draw is or is not overridden (diagnostics) */
static void why(int code, uint32_t obj) {
    static int on = -1, last = -1;
    if (on < 0) on = getenv("SR_RRANIM_WHY") != NULL;
    if (!on || code == last) return;
    last = code;
    rt_log("[rranim] step %u: racer 0 draw %s (obj %08X, captured %08X)", ld32(STEP_COUNTER),
           code == 0 ? "overridden" : code == 1 ? "skipped: other object than the captured one"
           : code == 2 ? "skipped: no capture" : code == 3 ? "skipped: no X" : "skipped: other", obj, g_cap[0].obj);
}


/* The game's pose of a racer this frame and the root base (base = M_game[root] * local_game[root]^-1), read at the
 * racer's CPU skinning (hle_rr_skin) and again at its draw. 0 = read, else a why() code. */
static Mtx g_base;
/* 1 = the game draws this racer as a mirror image: the board stance of Wave, Shadow and others is the other foot first, and their whole figure is
 * reflected for it. What is made for Sonic (drifts, Super Sonic's flight) then turns to the other side (Blaze's drift, Burning Blaze; user, 2026-12-29) */
int rr_racer_mirrored(void) {
    const Mtx* m = (const Mtx*)&g_base;
    return (*m)[0][0] * ((*m)[1][1] * (*m)[2][2] - (*m)[1][2] * (*m)[2][1]) - (*m)[0][1] * ((*m)[1][0] * (*m)[2][2] - (*m)[1][2] * (*m)[2][0]) +
           (*m)[0][2] * ((*m)[1][0] * (*m)[2][1] - (*m)[1][1] * (*m)[2][0]) < 0.0f;
}
static uint32_t g_built_obj;  /* g_pose / g_mw were built at this object's skinning, earlier in this draw task */
static int g_built_ri = -1;
static int read_game(int ri, uint32_t obj) {
    Capture* cap = &g_cap[ri];
    if (cap->obj != obj || !cap->matlist || !read_nodes(&g_nodes, obj)) return cap->obj != obj ? 1 : !cap->matlist ? 2 : 4;
    int n = g_nodes.n;
    read_pose(&g_game_pose, cap->trs, n);
    for (int i = 0; i < n; i++) m_load(g_gw[i], cap->matlist + 0x30u * (uint32_t)i);
    int root = 0;
    while (root < n && g_nodes.parent[root] >= 0) root++;
    if (root >= n) return 4;
    Mtx l, li;
    m_trs(l, g_game_pose.t[root], g_game_pose.q[root], g_game_pose.s[root]);
    if (!m_inv(li, l)) return 4;
    m_mul(g_base, g_gw[root], li);
    if (ri >= 0 && ri < 8) stand_steady(g_base, ri, GAME_PLAYERS + (uint32_t)ri * GAME_PLAYER_SIZE);
    return 0;
}

/* our pose (g_pose) and its world matrices (g_mw), once per draw task */
/* Super Shadow on his own skates (user, 2026-12-06). The Chaos Emerald gear loads the board motions, so the skate
 * motions of Shadow's skates model (PD70) are sampled in memory from the player's own disc.
 * Legacy local shadow-skates-native.rrmot overrides can still be used. Each board clip plays the
 * skate clip with the same number, mapped by phase: how far the game's clock is through the board motion picks the
 * same point of the skate motion, so clips of different lengths no longer stall at their end (the choppy look).
 * Samples are interpolated, and the game's own blend between two clips (+0x77C) is kept. */
enum { SKATE_NODES = RR_SKATE_NODES, SKATE_CLIPS = RR_SKATE_CLIPS, SKATE_SIGNATURE = 3738174205u };
enum { MOTION_TABLE = 0x81A09224u, MOTION_BANK_SIZE = 0x800u };
static float* g_skate_clip[SKATE_CLIPS];
static unsigned g_skate_samples[SKATE_CLIPS];

static int g_skate_state;

static void clear_skates(void) {
    for (int i = 0; i < SKATE_CLIPS; i++) {
        free(g_skate_clip[i]);
        g_skate_clip[i] = NULL;
        g_skate_samples[i] = 0;
    }
}

static int load_skate_override(void) {
    FILE* f = fopen("shadow-skates-native.rrmot", "rb");
    if (!f) return 0;
    uint32_t hdr[4];
    int ok = fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == 0x31545352u && hdr[1] == SKATE_NODES &&
             hdr[2] == SKATE_CLIPS && hdr[3] == 60;
    for (int i = 0; ok && i < SKATE_CLIPS; ++i) {
        unsigned n;
        ok = fread(&n, sizeof n, 1, f) == 1 && n > 0 && n <= 601;
        if (!ok) break;
        g_skate_samples[i] = n;
        size_t bytes = (size_t)n * SKATE_NODES * 10 * sizeof(float);
        g_skate_clip[i] = malloc(bytes);
        ok = g_skate_clip[i] && fread(g_skate_clip[i], bytes, 1, f) == 1;
    }
    ok = ok && fgetc(f) == EOF;
    fclose(f);
    if (!ok) clear_skates();
    return ok;
}

int shadow_skates_ready(void) { return g_skate_state > 0; }

void shadow_skates_prepare(const Cpu* cpu) {
    if (g_skate_state) return;
    g_skate_state = -1;
    if (load_skate_override()) {
        g_skate_state = 1;
        rt_log("[skates] Super Shadow skate motions ready (local override)");
        return;
    }
    if (rr_skate_source(cpu, g_skate_clip, g_skate_samples)) {
        g_skate_state = 1;
        rt_log("[skates] Super Shadow skate motions ready (player disc)");
    } else {
        /* not for the whole session: tried again at later calls (a few times), then the board model stays */
        static int tries;
        clear_skates();
        if (++tries < 8) {
            g_skate_state = 0;
            rt_log("[skates] Could not load disc motions (try %d); trying again", tries);
        } else rt_log("[skates] Could not load disc motions; using the board model");
    }
}

int shadow_on_skates(uint32_t racer) {
    return (shadow_shoes_racer(racer) || (super_shadow_racer(racer) && super_shadow_uses_default_model())) && shadow_skates_ready();
}

/* sample position (0 .. samples-1) of `frame` in board clip `clip` of this racer, by phase */
static float skate_position(uint32_t racer, unsigned clip, float frame) {
    unsigned n = g_skate_samples[clip];
    if (!isfinite(frame)) return 0;
    unsigned slot = ld16(racer + 12u + 2u * clip);
    /* The native clock resolves slots in the racer's live bank (+0xBE). The baked skates are bank 1,
     * while the Chaos Emerald clock is normally bank 0. */
    unsigned bank = ld8(racer + 0xBEu);
    uint32_t motion = slot < MOTION_BANK_SIZE / 4u
        ? ld32(MOTION_TABLE + MOTION_BANK_SIZE * bank + 4u * slot) : 0;
    if (motion >= 0x80000000u && motion < 0x81800000u - 24) {
        float s = ldf32(motion + 4), e = ldf32(motion + 8);
        if (isfinite(s) && isfinite(e) && e > s) {
            float ph = (frame - s) / (e - s);
            ph = ph < 0 ? 0 : ph > 1 ? 1 : ph;
            return ph * (float)(n - 1);
        }
    }
    float t = frame * 2;
    return t < 0 ? 0 : t > (float)(n - 1) ? (float)(n - 1) : t;
}

static void skate_sample(unsigned clip, float pos, int node, float t[3], float q[4], float s[3]) {
    unsigned i0 = (unsigned)pos, n = g_skate_samples[clip];
    unsigned i1 = i0 + 1 < n ? i0 + 1 : i0;
    float w = pos - (float)i0;
    const float* a = g_skate_clip[clip] + ((size_t)i0 * SKATE_NODES + (size_t)node) * 10;
    const float* b = g_skate_clip[clip] + ((size_t)i1 * SKATE_NODES + (size_t)node) * 10;
    for (int k = 0; k < 3; k++) {
        t[k] = a[k] + (b[k] - a[k]) * w;
        s[k] = a[7 + k] + (b[7 + k] - a[7 + k]) * w;
    }
    rr_q_slerp(q, a + 3, b + 3, w);
}

#define SHADOW_CARD_SIDE 0.08f  /* along the card's side axis: + is left on screen (PC captures qa-shc-*) */
#define SONIC_CARD_DROP 0.30f  /* set from PC captures (qa-soniccard) */
#define SS_CARD_YAW  0.0f   /* clip 1 is the card's own animation: no turn or lift needed (was -18 / 0.05 for clip 68) */
#define SS_CARD_LIFT 0.0f
static int skate_pose(const RrSkel* sk, int nodes, Pose* p) {
    static uint32_t sig_nodes_ea;
    static int sig_ok;
    enum { FADE_STEPS = 6 };
    static struct {
        uint32_t step, object;
        unsigned clip, from_clip, remaining;
        float pos, from_pos, native_blend;
        unsigned held_clip, held_steps;   /* the board clip whose clock stands still, and for how many steps */
        uint32_t held_since;
        float held_frame;
    } fade[RR_RACERS];
    uint32_t racer = sk->racer;
    if (nodes != SKATE_NODES || !shadow_on_skates(racer)) return 0;
    if (sig_nodes_ea != g_nodes.node_ea[0]) {
        sig_nodes_ea = g_nodes.node_ea[0];
        sig_ok = skeleton_signature(&g_nodes) == SKATE_SIGNATURE;
    }
    if (!sig_ok) return 0;
    unsigned clip = ld32(racer + 0x760u), next = ld32(racer + 0x764u);
    if (clip >= SKATE_CLIPS) return 0;
    float fa = ldf32(racer + 0x770u), fb = ldf32(racer + 0x774u);
    /* The game blends from (clip, frame A) to (next, frame B) by +0x77C. In a trick both are the same clip: it holds
     * a few key frames of clip 73 and blends from one to the next (default Shadow on his skates, PC log 2026-12-10:
     * frames 33 -> 1 -> 2, about 23 steps each). Leaving that blend out froze each pose, and playing the clip from
     * its start instead showed movements the game never shows there (user: "completely broken"). */
    float w = next >= SKATE_CLIPS || (next == clip && ldf32(racer + 0x774u) == ldf32(racer + 0x770u)) ? 0.0f : ldf32(racer + 0x77Cu);
    if (!isfinite(w)) w = 0;
    w = w < 0 ? 0 : w > 1 ? 1 : w;
    float pos = skate_position(racer, clip, fa);
    float next_pos = w > 0 ? skate_position(racer, next, fb) : 0;
    {
        /* jumps and tricks name exact key frames of the clip (33, 1, 2, ...): the same frame of the skate clip, two
         * samples a frame, not the board clip's phase (the board's clip has another length) */
        unsigned st = sk->menu ? 0 : ld8(racer + 0x1034u);
        if (st >= 6 && st <= 13 && clip == 73 && next == 73) {
            /* The game shows frame A (+0x770) moving to frame B (+0x774) by the fraction at +0x778, which climbs by
             * +0x780 a step (default Shadow on his skates, PC log 2026-12-10: 33 -> 1 over about 21 steps, then
             * 1 -> 2, ...). +0x77C stays 0 there. Following only frame A cut from pose to pose ("cuts in between
             * directional input", user). */
            #define SKATE_FRAME(c, f) fminf(fmaxf((f) * 2.0f, 0.0f), (float)(g_skate_samples[c] > 0 ? g_skate_samples[c] - 1 : 0))
            float t = ldf32(racer + 0x778u);
            pos = SKATE_FRAME(clip, fa);
            next_pos = SKATE_FRAME(next, fb);
            w = !isfinite(t) || t < 0 ? 0.0f : t > 1 ? 1.0f : t;
            #undef SKATE_FRAME
        }
    }
    if (sk->menu && g_skate_samples[clip] > 1) {
        /* Player Entry: the card's racer does not run its clock, so the clip is played here as a loop (Super
         * Shadow's card on his skates, user 2026-12-10). SR_SHADOWCARD_CLIP=<n> picks another clip (tests). */
        static int pick = -2;
        if (pick == -2) { const char* e = getenv("SR_SHADOWCARD_CLIP"); pick = e ? atoi(e) : -1; }
        /* Super Shadow's card is default Shadow's card with the gold fur: skate clip 1, one sample a field. Measured,
         * not guessed (SR_CARDMATCH=1 on default Shadow's own card, PC 2026-12-10: the game's pose is clip 1,
         * samples 18 -> 23 -> 30 -> 3 at 6-field steps; clip 68, an earlier pick by eye, is his run-up) */
        float rate = 0.5f;
        if (pick >= 0 && pick < SKATE_CLIPS && g_skate_samples[pick] > 1) clip = (unsigned)pick;
        else if (super_shadow_racer(racer) && g_skate_samples[1] > 1) { clip = 1; rate = 1.0f; }
        pos = fmodf((float)menu_fields() * rate, (float)(g_skate_samples[clip] - 1));
        w = 0;
    }

    {   /* SR_SKATELOG=1: player 1's clip, clocks and sample position every step (diagnostics) */
        static int lg = -1; static uint32_t last;
        if (lg < 0) lg = getenv("SR_SKATELOG") != NULL;
        if (lg && !sk->menu && sk->index == 0 && ld32(STEP_COUNTER) != last) {
            last = ld32(STEP_COUNTER);
            rt_log("[skate] step %u state %u clip %u/%u frame %.2f/%.2f blend %.2f (raw %.2f) pos %.2f of %u (slot %u)", last, ld8(racer + 0x1034u), clip, next,
                   fa, fb, w, (double)ldf32(racer + 0x77Cu), pos, g_skate_samples[clip], ld16(racer + 12u + 2u * clip));
        }
    }
    /* Only bridge cuts the native animation leaves unblended. Retain the previous sample in
     * local bone space so the current racer's position and course orientation still apply. */
    unsigned seat = (unsigned)sk->index;
    uint32_t step = ld32(STEP_COUNTER);
    uint32_t dt = step - fade[seat].step;
    uint32_t object = g_nodes.node_ea[0];
    if (!sk->menu && dt) {
        /* Air tricks on the board gear hold one frame of the board clip (its clock stands still, PC log 2026-12-10:
         * clip 73 at frame 33.00 for the whole trick) while the game turns the rider. Mapped by phase, the skate
         * clip stood still too: the "slideshow" tricks. While the board clock stands still in the air, the skate
         * clip runs on its own clock from its start (one sample a step, its natural speed) and holds its end. */
        unsigned state = ld8(racer + 0x1034u);
        if (clip != fade[seat].held_clip || fade[seat].object != object) {
            fade[seat].held_clip = clip;
            fade[seat].held_since = step;
            fade[seat].held_steps = 0;
        } else if (fa == fade[seat].held_frame) fade[seat].held_steps += dt;
        else fade[seat].held_steps = 0;
        fade[seat].held_frame = fa;
        /* out of rings he runs on foot (state 25): above ~80 km/h that clip's clock stood still as well and he
         * froze in one pose until he slowed (user report, 2026-12-06). A run is a loop: keep it turning. */
        if (fade[seat].held_steps >= 2 && state == 25 && g_skate_samples[clip] > 1)
            pos = fmodf((float)(step - fade[seat].held_since), (float)(g_skate_samples[clip] - 1));
    }
    if (fade[seat].object != object || dt > FADE_STEPS || w > 0 || fade[seat].native_blend > 0) {
        fade[seat].remaining = 0;
    } else if (clip != fade[seat].clip) {
        fade[seat].from_clip = fade[seat].clip;
        fade[seat].from_pos = fade[seat].pos;
        fade[seat].remaining = FADE_STEPS;
    } else {
        fade[seat].remaining -= dt < fade[seat].remaining ? dt : fade[seat].remaining;
    }
    fade[seat].object = object;
    fade[seat].step = step;
    fade[seat].clip = clip;
    fade[seat].pos = pos;
    fade[seat].native_blend = w;
    if (fade[seat].remaining) {
        next = fade[seat].from_clip;
        next_pos = fade[seat].from_pos;
        w = (float)fade[seat].remaining / (FADE_STEPS + 1);
    }

    for (int i = 0; i < nodes; i++) {
        float t[3], q[4], s[3];
        skate_sample(clip, pos, i, t, q, s);
        if (w > 0) {
            float t2[3], q2[4], s2[3];
            skate_sample(next, next_pos, i, t2, q2, s2);
            for (int k = 0; k < 3; k++) {
                t[k] += (t2[k] - t[k]) * w;
                s[k] += (s2[k] - s[k]) * w;
            }
            float qa[4] = {q[0], q[1], q[2], q[3]};
            rr_q_slerp(q, qa, q2, w);
        }
        memcpy(p->t[i], t, sizeof t);
        memcpy(p->q[i], q, sizeof q);
        memcpy(p->s[i], s, sizeof s);
    }
    return 1;
}

unsigned long long gx_frames_presented(void);

enum { AIR_IDLE, AIR_DASH, AIR_BOOST, AIR_LEFT, AIR_RIGHT, AIR_BRAKE, AIR_RELEASE,
       AIR_FALL, AIR_AERIAL, AIR_RUN, AIR_DASH_L, AIR_DASH_R, AIR_MODERN, AIR_CLIPS, AIR_BONES = 21 };
/* Two clip sets share the sampling code: 0 = Shadow's Shoes, 1 = Running Sonic (Sonic's Shoes). air_set_ready()
 * selects the set the helpers below read (game thread only). */
typedef struct { uint32_t frames; float fps; float* rotations; float* vertical; } AirClip;
enum { AIR_SET_CLIPS = 16 };
enum { AIR_SETS = 2 + 4 };  /* from 2: added characters with clips of their own (Blaze, 2026-12-29) */
static AirClip air_sets[AIR_SETS][AIR_SET_CLIPS];
static uint8_t air_bone_sets[AIR_SETS][AIR_BONES];
static char air_own_file[AIR_SETS][700];
static AirClip* air_clip = air_sets[0];
static uint8_t* air_bones = air_bone_sets[0];

static int air_set_ready(int set) {
    static int results[AIR_SETS];
    static const int characters[2] = {GAME_CHAR_SHADOW, 0};  /* running-shoes/<Shadow|Sonic>/skate.rrskate */
    static const uint32_t signatures[2] = {SKATE_SIGNATURE, 0x1D2D669Au};
    air_clip = air_sets[set];
    air_bones = air_bone_sets[set];
    if (results[set]) return results[set] > 0;
    results[set] = -1;
    FILE* file = set > 1 ? fopen(air_own_file[set], "rb") : rs_fopen(rs_row_of_character(characters[set]), "skate.rrskate");
    if (!file) return 0;
    uint32_t header[4];
    /* 9 clips: the first sidecars; 12: plus the SA2-style run and directional dash loops; 13: plus the user's modern
     * (Shadow Generations-style) dash as its own clip, all skating loops on one stride phase */
    int ok = fread(header, sizeof header, 1, file) == 1 && (header[0] == 0x314B5352u || header[0] == 0x324B5352u) &&
             header[1] == signatures[set ? 1 : 0] && header[2] == AIR_BONES &&
             (set ? (header[3] == 12 || header[3] == 14) : (header[3] == 9 || header[3] == 12 || header[3] == AIR_CLIPS)) &&
             fread(air_bones, AIR_BONES, 1, file) == 1;
    for (unsigned i = 0; ok && i < AIR_BONES; ++i)
        ok = air_bones[i] > 2 && air_bones[i] < SKATE_NODES &&
             (!i || air_bones[i] > air_bones[i - 1]);
    for (unsigned i = 0; ok && i < header[3]; ++i) {
        uint32_t frames;
        float fps;
        ok = fread(&frames, 4, 1, file) == 1 && fread(&fps, 4, 1, file) == 1 && frames <= 1200;
        if (!ok || !frames) continue;
        if (!(fps >= 1.0f && fps <= 240.0f)) { ok = 0; break; }
        size_t count = (size_t)frames * AIR_BONES * 4;
        float* rotations = malloc(count * sizeof(float));
        air_clip[i].rotations = rotations;
        air_clip[i].frames = frames;
        air_clip[i].fps = fps;
        ok = rotations && fread(rotations, sizeof(float), count, file) == count;
        for (size_t j = 0; ok && j < count; j += 4) {
            const float* q = rotations + j;
            float length = q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3];
            ok = length >= 0.98f && length <= 1.02f;
        }
        if (ok && header[0] == 0x324B5352u) {
            air_clip[i].vertical = malloc((size_t)frames * sizeof(float));
            float* vertical = air_clip[i].vertical;
            ok = vertical && fread(vertical, sizeof(float), frames, file) == frames;
            for (uint32_t j = 0; ok && j < frames; ++j)
                ok = isfinite(vertical[j]) && fabsf(vertical[j]) < 0.5f;
        }
    }
    if (ok && set && header[3] == 14) {
        /* Both new loops and their neighbors are one complete phase each. */
        for (int i = 0; i < 14; ++i)
            if ((i <= 3 || i >= 12) && air_clip[i].frames < 2) ok = 0;
    }
    ok = ok && fgetc(file) == EOF;
    fclose(file);
    if (!ok) {
        for (unsigned i = 0; i < AIR_SET_CLIPS; ++i) {
            free(air_clip[i].rotations);
            free(air_clip[i].vertical);
            air_clip[i].rotations = air_clip[i].vertical = NULL;
            air_clip[i].frames = 0;
        }
        rt_log("[shoes] %s skate.rrskate rejected", set > 1 ? air_own_file[set] : set ? "Sonic" : "Shadow");
        return 0;
    }
    results[set] = 1;
    rt_log("[shoes] %s animation sidecar loaded (%u clips)", set > 1 ? air_own_file[set] : set ? "Sonic" : "Shadow", header[3]);
    return 1;
}
static int air_clips_ready(void) { return air_set_ready(0); }
/* the running clips of a racer who runs as Sonic does: its own when it has them, else his */
static int run_set_ready(uint32_t racer) {
    int char_slots_own_clips(uint32_t racer, char* path, size_t n);
    const int own = char_slots_own_clips(racer, NULL, 0);
    if (own >= 0 && 2 + own < AIR_SETS) {
        if (!air_own_file[2 + own][0]) char_slots_own_clips(racer, air_own_file[2 + own], sizeof air_own_file[0]);
        if (air_set_ready(2 + own)) return 1;
    }
    return air_set_ready(1);
}

/* Super Shadow on his skates is drawn as Shadow's Shoes in gold (user, 2026-12-15: "literally just copy it over"):
 * the same custom skating, boost, release and idle clips, the boost fists, the worn Air Shoes, the jets and their
 * sounds. Needs his skates and the Shoes' clip file; without them he keeps the older look (the flight clip). */
static int shoes_look(uint32_t racer) {
    /* out of rings he is plain Shadow again: regular Shadow's skate animations (out-of-air run included) until a ring
     * transforms him back (user, 2026-12-15) */
    return shadow_shoes_racer(racer) ||
           (super_shadow_racer(racer) && ld32(racer + 0xB98u) > 0 && shadow_on_skates(racer) && air_clips_ready());
}
/* With the flight option, while he has rings, Super Shadow holds the Shoes' boost pose on the ground all the time
 * (not on rails, in turbulence, jumps or tricks: those keep the skate animations, as on Shadow's Shoes). */
/* The look follows the option itself: settings_super_flight() is off under the fixed clock (Time Attack uploads), and
 * this pose changes only the picture (user, 2026-12-15: the toggle did nothing with uploads on). */
static int shoes_flight_boost(uint32_t racer) {
    return super_shadow_racer(racer) && settings_super_flight_setting() && ld32(racer + 0xB98u) > 0 && shoes_look(racer);
}

/* Which animation Shadow's Shoes show (render only; guest state is only read).
 * NATIVE: the game's own Shadow skate animation (skate_pose) - the intro and run-up (state 1), the jump charge (hold
 * A), jumps, tricks and falls (6-13), spins, rails (18), turbulence and paths, damage (21/22), and the landing or
 * recovery clip the game plays when he comes back to the ground. The custom clips only replace ordinary skating on the
 * ground (state 5): RIDE (by speed: the SA2-style run, then the SA2-style dash, then the user's modern dash at normal
 * and high speed; the SA2 dash left/right lean is added on top by the stick), BOOST (the user's ground
 * boost, left/right by the stick), BRAKE (a real drift: L or R held), RELEASE (boost brake exit). */
enum { CAT_NATIVE = -1, CAT_IDLE, CAT_RIDE, CAT_BOOST, CAT_BRAKE, CAT_RELEASE };
enum { AIR_LAND_MAX = 50 };  /* steps the game's landing / recovery clip may keep the native pose at most */

typedef struct {
    uint32_t obj, last, start;
    int cat;
    float base_height;
    float stride, boost_phase, side, run;  /* stride / boost phases 0..1, smoothed stick side and run weight */
    float modern;                          /* smoothed weight of the modern dash (0 slow .. 1 normal and high speed) */
    int from_ground;
    unsigned prev_state, land_anim;
    uint32_t land_until;
    float from[AIR_BONES][4], previous[AIR_BONES][4];
} AirHist;

static int air_log(void) {  /* SR_SHADOWANIM_LOG=1: category changes of player 1 */
    static int on = -1;
    if (on < 0) on = getenv("SR_SHADOWANIM_LOG") != NULL;
    return on;
}

static float air_stick(uint32_t racer) {  /* stick X of this racer's controller, -1 (left) .. 1 (right) */
    uint32_t pad = ld32(racer);
    if (pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 4 * GAME_PAD_SIZE) return 0.0f;
    int sx = (int8_t)ld8(pad + 0x18);
    if (!shoes_race_started() && getenv("SR_SHADOWANIM_FORCE")) {  /* test aid: the game reads no stick before GO */
        GcPad gp;
        input_get_pad((int)((pad - GAME_PAD_BASE) / GAME_PAD_SIZE), &gp);
        sx = (int)gp.stick_x - 128;

    }
    /* the game's controller struct holds about -50 .. 50 at full tilt (PC RAM, 2026-12-09) */
    float v = sx > 0 ? (sx - 8) / 38.0f : sx < 0 ? (sx + 8) / 38.0f : 0.0f;
    if ((sx > 0) != (v > 0)) v = 0.0f;
    return fmaxf(-1.0f, fminf(1.0f, v));
}

int racer_drifts(uint32_t racer);
static int air_triggers(uint32_t racer) {  /* L or R held (the game's held bits; a drift, not just a turn) */
    uint32_t pad = ld32(racer);
    if (pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 4 * GAME_PAD_SIZE) return 0;
    return (ld32(pad + 8) & 0x0600u) != 0;
}

/* A drift as the player means it: the game sets the same two flags for any steering at speed, and the drift's full lean came with the
 * lightest touch of the stick (user, 2026-12-29). With a controller L or R has to be held; a racer the game drives has none. */
int racer_drifts(uint32_t racer) {
    const uint32_t pad = ld32(racer);
    return ld8(racer + 0x1034u) == 5u && (ld32(racer + 0xA28u) & 3u) &&
           (ld8(racer + 0xBCu) || pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 4 * GAME_PAD_SIZE || air_triggers(racer));
}

/* flying off a flight ramp (state 0x13). SR_WINGTEST=1 (tests): whenever he rides */
static int shadow_flying(uint32_t racer) {
    static int t = -1;
    if (t < 0) t = getenv("SR_WINGTEST") != NULL;
    const unsigned state = ld8(racer + 0x1034u);
    return state == 0x13u || (t && state == 5u && shoes_race_started());
}
/* his wings are out: flying, and in every boost with the wings chosen on his card (X; user, 2026-12-24), but not while he
 * leaves the start line as a spin ball (user: it looks weird) */
static int shadow_winged(uint32_t racer) {
    int rs_wings_selected(uint32_t racer, int seat), shoes_charge_ball(uint32_t racer);
    return shadow_shoes_racer(racer) && (shadow_flying(racer) || (ld8(racer + 0x1034u) == 5u && (ld32(racer + 0xA28u) & 0x400u) &&
           shoes_race_started() && !shoes_charge_ball(racer) && rs_wings_selected(racer, -1)));
}
static int air_category(const RrSkel* sk, AirHist* h, uint32_t step, int reset) {
    if (sk->menu) return CAT_RIDE;
    uint32_t racer = sk->racer;
    unsigned state = ld8(racer + 0x1034u), anim = ld32(racer + 0x764u);
    unsigned flags = ld32(racer + 0xA28u);
    unsigned prev = reset ? state : h->prev_state;
    h->prev_state = state;
    if (!shoes_race_started()) {
        /* the stage intro and countdown keep the game's own animation. SR_SHADOWANIM_FORCE=boost|ride (test aid):
         * show that custom pose here instead, steered by the stick, where the countdown camera is close */
        static const char* force = (const char*)1;
        if (force == (const char*)1) force = getenv("SR_SHADOWANIM_FORCE");
        if (force && !strcmp(force, "boost")) return CAT_BOOST;
        if (force && !strcmp(force, "ride")) return CAT_RIDE;
        return CAT_NATIVE;
    }
    /* flying off a flight ramp: his boost pose, under the wings (user, 2026-12-24) */
    if (shadow_flying(racer) && shadow_shoes_racer(racer) && air_clip[AIR_BOOST].frames) return CAT_BOOST;
    if (state != 5) return CAT_NATIVE;
    /* back on the ground from the air, a trick, a spin, a rail, turbulence or a hit: the game's landing / recovery
     * clip plays first (the animation it had when he touched down), then skating blends in */
    if (prev != 5 && prev != 1) {
        h->land_anim = anim;
        h->land_until = step + AIR_LAND_MAX;
    }
    if ((int32_t)(h->land_until - step) > 0) {
        if (anim == h->land_anim) return CAT_NATIVE;
        h->land_until = step;
    }
    if (flags & 0x1000u) return CAT_NATIVE;  /* jump charge (hold A) */
    {   /* L and R together = the tornado: the game's own skate animation (user, 2026-12-10) */
        uint32_t pad = ld32(racer);
        if (pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 4 * GAME_PAD_SIZE && (ld32(pad + 8) & 0x0600u) == 0x0600u)
            return CAT_NATIVE;
    }
    if (flags & 0x400u) return air_clip[AIR_BOOST].frames ? CAT_BOOST : CAT_NATIVE;
    /* a real drift (L or R held): the game's own skate drift, blended in and out like every native state
     * (user, 2026-12-10) */
    if ((flags & 3u) && air_triggers(racer)) return CAT_NATIVE;
    if (shoes_flight_boost(racer) && air_clip[AIR_BOOST].frames) return CAT_BOOST;
    if (h->cat == CAT_BOOST || h->cat == CAT_BRAKE) return air_clip[AIR_RELEASE].frames ? CAT_RELEASE : CAT_RIDE;
    if (h->cat == CAT_RELEASE && (step - h->start) * air_clip[AIR_RELEASE].fps / 60.0f < air_clip[AIR_RELEASE].frames)
        return CAT_RELEASE;
    return fabsf((float)ldf32(racer + 0xAACu)) * 216.0f > 8.0f ? CAT_RIDE : CAT_IDLE;
}

/* sample one bone of a clip at a phase 0..1 (looping) or a frame position (once) */
static void air_sample(float* out, int clip, unsigned bone, float position) {
    unsigned frames = air_clip[clip].frames;
    unsigned first = (unsigned)position % frames, next = (first + 1) % frames;
    const float* s = air_clip[clip].rotations;
    rr_q_slerp(out, s + (first * AIR_BONES + bone) * 4, s + (next * AIR_BONES + bone) * 4, position - floorf(position));
}
static float air_vertical(int clip, float position) {
    const float* v = air_clip[clip].vertical;
    if (!v) return 0.0f;
    unsigned frames = air_clip[clip].frames, first = (unsigned)position % frames, next = (first + 1) % frames;
    return v[first] + (position - floorf(position)) * (v[next] - v[first]);
}
static float air_loop_position(int clip, float phase) {  /* a loop's seam sample equals its first: period frames-1 */
    unsigned frames = air_clip[clip].frames;
    unsigned period = frames > 1 ? frames - 1 : 1;
    return phase * (float)period;
}

/* Off (-1) until the right shape is known: a PC test (2026-12-10, SR_SHADOW_FIST=cycle) showed that giving another
 * shape joint the shown one's size hides the hand instead: the game picks the drawn shape elsewhere (as on the
 * card, through its node status list), so the race draw needs that same switch. */
/* Hand shape 3 of the six is the closed fist (PC close-up of all six, 2026-12-10: 0 grabbing, 1 flat, 2 spread,
 * 3 fist, 4 open, 5 pointing). */
enum { AIR_FIST_SHAPE = -1, AIR_FIST_DRAWN = 3 };
static int air_fist_now;                   /* the pose just built wants closed fists */
static uint32_t air_fist_object[RR_RACERS]; /* per racer: its model object while fists are wanted, else 0 */
static uint8_t air_show[RR_MAX_NODES];  /* shape joints air_pose shows although the game hides them this frame */
int shoes_menu_confirmed(unsigned player);
/* Snapshot the existing stride once per game step. Both effects consume
 * this phase, including when the two dash clips are blended. */
typedef struct {
    uint32_t step;
    int ride;
    float phase, rate;
} JetStride;
static JetStride jet_stride[2][RR_RACERS];

static float jet_pulse(float phase, float mark, float width) {
    float d = fabsf(phase-mark);
    d = fminf(d, 1-d)/width;
    return d >= 1 ? 0 : 1-d*d*(3-2*d);
}

static unsigned jet_flags(int side, uint32_t tick, float power, float puff) {
    return JET_PROFILE | (unsigned)side | ((unsigned)(255*fminf(1, power)) << 8) |
           ((unsigned)(255*puff) << 16) | (tick << 24);
}

static unsigned jet_preview(unsigned seat, unsigned side) {
    const JetProfile* p = gear_jet_profile();
    if (!p || seat >= 4 || !shoes_menu_confirmed(seat)) return side;
    const JetStride* h = &jet_stride[1][seat];
    if (!h->ride || menu_fields()-h->step > 2) return side;
    return jet_flags(side, h->step, .31f + .29f*jet_pulse(h->phase,p->toe[side],.22f), 0);
}

static void air_pose(const RrSkel* sk, Pose* pose) {
    if (sk->n != SKATE_NODES || !air_clips_ready()) return;
    static AirHist history[2][RR_RACERS];
    static Pose card_stance[4];
    unsigned mode = sk->menu != 0, seat = (unsigned)sk->index;
    AirHist* h = &history[mode][seat];
    uint32_t obj = g_nodes.node_ea[0];
    uint32_t step = mode ? menu_fields() : ld32(STEP_COUNTER);
    uint32_t dsteps = step - h->last;
    int reset = obj != h->obj || dsteps > 12;
    if (reset) dsteps = 0;
    int cat = air_category(sk, h, step, reset);
    if (cat == CAT_RIDE && !air_clip[AIR_DASH].frames) cat = CAT_NATIVE;
    if (cat == CAT_IDLE && !air_clip[AIR_IDLE].frames) cat = CAT_NATIVE;
    float kmh = mode ? 160.0f : fabsf((float)ldf32(sk->racer + 0xAACu)) * 216.0f;
    if (!isfinite(kmh)) kmh = 0.0f;

    /* stick side and run weight, smoothed so a flick of the stick or a speed change never snaps the pose */
    float side = mode ? 0.0f : air_stick(sk->racer);
    /* Skating style by speed (user, 2026-12-09): the SA2-style run up to ~40 km/h, fading into the SA2-style dash
     * by ~85; the modern dash comes in from ~75 and is the whole pose from ~130 km/h (cruising is 120-165). The
     * loops share one stride phase (tools/align_shadow_skate.py), so the legs stay matched while the weights move,
     * both ways. Player Entry shows the modern dash alone. */
    /* The SA2-style run-up is not used any more: at the slow start before the line its side-to-side push read as a
     * wobble, at any cadence (user, twice). He pushes off in the SA2-style dash and is in the modern dash by 85. */
    float run_target = 0.0f;
    float modern_target = air_clip[AIR_MODERN].frames ? fminf(fmaxf((kmh - 30.0f) / 55.0f, 0.0f), 1.0f) : 0.0f;
    modern_target = modern_target * modern_target * (3.0f - 2.0f * modern_target);
    if (mode) { run_target = 0.0f; modern_target = air_clip[AIR_MODERN].frames ? 1.0f : 0.0f; }
    if (reset) { h->side = side; h->run = run_target; h->modern = modern_target; h->stride = 0; h->boost_phase = 0; }
    for (uint32_t s = 0; s < dsteps; ++s) {
        h->side += (side - h->side) * 0.14f;
        h->run += (run_target - h->run) * 0.06f;
        h->modern += (modern_target - h->modern) * 0.06f;
    }
    float w_modern = h->modern, w_run = (1.0f - w_modern) * h->run;
    /* Shadow's stride used to stay at 0.80x until 119 km/h. Let it build
     * gently from push-off, then use the steeper cruising curve with the same cap. */
    float push = 0.86f * expf(0.0006f * kmh);
    float cruise = 1.04f * expf(0.0055f * (kmh - 160.0f));
    float rate = fminf(fmaxf(push, cruise), 1.35f);
    rate += (fminf(1.0f + kmh / 300.0f, 1.2f) - rate) * w_run;
    if (mode) rate = 1.0f;
    float stride_delta;
    {
        float period_dash = (float)(air_clip[AIR_DASH].frames > 1 ? air_clip[AIR_DASH].frames - 1 : 1);
        float period_run = air_clip[AIR_RUN].frames > 1 ? (float)(air_clip[AIR_RUN].frames - 1) : period_dash;
        float period_modern = air_clip[AIR_MODERN].frames > 1 ? (float)(air_clip[AIR_MODERN].frames - 1) : period_dash;
        float period = period_dash + (period_run - period_dash) * w_run + (period_modern - period_dash) * w_modern;
        float fps = air_clip[AIR_DASH].fps > 0 ? air_clip[AIR_DASH].fps : 60.0f;
        stride_delta = rate * fps / 60.0f / period;
        h->stride = fmodf(h->stride + (float)dsteps * stride_delta, 1.0f);
        if (air_clip[AIR_BOOST].frames > 1)
            h->boost_phase = fmodf(h->boost_phase + (float)dsteps * air_clip[AIR_BOOST].fps / 60.0f /
                                   (float)(air_clip[AIR_BOOST].frames - 1), 1.0f);
    }

    {   /* SR_SHADOWANIM_PHASE=<0..1> (diagnostics): hold the skating stride at that phase (a still pose) */
        static float hold = -2.0f;
        if (hold == -2.0f) { const char* e = getenv("SR_SHADOWANIM_PHASE"); hold = e ? (float)atof(e) : -1.0f; }
        if (hold >= 0.0f) h->stride = hold;
    }
    if (reset || cat != h->cat) {
        h->from_ground = !reset && (h->cat == CAT_IDLE || h->cat == CAT_RIDE);
        h->base_height = pose->t[3][1];
        if (mode && seat < 4 && cat == CAT_RIDE) card_stance[seat] = *pose;
        h->obj = obj;
        h->start = step;
        if (mode && cat == CAT_RIDE) h->stride = 0;
        for (unsigned i = 0; i < AIR_BONES; ++i)
            memcpy(h->from[i], reset ? pose->q[air_bones[i]] : h->previous[i], 4 * sizeof(float));
        if (!mode && seat == 0 && air_log())
            rt_log("[shoes] Shadow animation: step %u category %d -> %d (state %u, anim %u, %.0f km/h)", step, h->cat,
                   cat, ld8(sk->racer + 0x1034u), ld32(sk->racer + 0x764u), kmh);
        h->cat = cat;
    }
    if (!mode && seat == 0 && air_log() && dsteps && step / 15u != h->last / 15u) {
        uint32_t pad = ld32(sk->racer);
        rt_log("[shoes] Shadow animation: step %u category %d state %u anim %u side %.2f (stick %d) run %.2f modern %.2f %.0f km/h rate %.2f", step,
               cat, ld8(sk->racer + 0x1034u), ld32(sk->racer + 0x764u), h->side, pad >= GAME_PAD_BASE && pad < GAME_PAD_BASE + 4 * GAME_PAD_SIZE ? (int8_t)ld8(pad + 0x18) : 999,
               h->run, h->modern, kmh, rate);
    }
    jet_stride[mode][seat] = (JetStride){step, cat == CAT_RIDE, h->stride, stride_delta};
    h->last = step;
    if (mode && seat < 4 && cat == CAT_RIDE) *pose = card_stance[seat];
    float elapsed = (float)(step - h->start);
    /* native -> custom blends a little longer (landing into skating), the rest 8 steps */
    float fade = fminf(elapsed / (cat == CAT_NATIVE ? 7.0f : 9.0f), 1.0f);
    fade = fade * fade * (3.0f - 2.0f * fade);

    /* Idle and the slow push share a stable body. The game's skate cycle
     * shifts the pelvis sideways on a different clock from the Shoes stride.
     * Keep the anchor through the idle/ride crossfade, then ease back to the
     * normal high-speed pose. Steering and stride still come from the clips. */
    if (!mode && (cat == CAT_IDLE || cat == CAT_RIDE)) {
        float anchor = fminf(fmaxf((120.0f - kmh) / 25.0f, 0.0f), 1.0f);
        anchor = anchor * anchor * (3.0f - 2.0f * anchor);
        if (!h->from_ground) anchor *= fade;
        for (int node = 3; anchor > 0.0f && node <= 5; ++node) {
            int parent = sk->parent[node];
            Mtx local, inverse;
            if (parent < 0 || !sk->has_rest[node] || !sk->has_rest[parent] || !rr_m_inv(inverse, sk->rest[parent])) continue;
            rr_m_mul(local, inverse, sk->rest[node]);
            for (int a = 0; a < 3; ++a) pose->t[node][a] += (local[a][3] - pose->t[node][a]) * anchor;
            if (node != 4) {
                float q[4];
                rr_q_from_m(q, local);
                rr_q_slerp(pose->q[node], pose->q[node], q, anchor);
            }
        }
    }
    if (cat == CAT_RIDE) {
        float vertical = air_vertical(AIR_DASH, air_loop_position(AIR_DASH, h->stride));
        if (air_clip[AIR_RUN].frames && air_clip[AIR_RUN].vertical)
            vertical += (air_vertical(AIR_RUN, air_loop_position(AIR_RUN, h->stride)) - vertical) * h->run;
        if (w_modern > 0.001f && air_clip[AIR_MODERN].vertical)
            vertical += (air_vertical(AIR_MODERN, air_loop_position(AIR_MODERN, h->stride)) - vertical) * w_modern;
        if (mode) {
            pose->t[3][0] = 0.0f;
            pose->t[3][1] = h->base_height;
            pose->t[3][2] = 0.0f;
        }
        pose->t[3][1] += vertical * fade;
        if (mode && getenv("SR_ENTRYRUN_TRACE") && h->stride * 80.0f < 1.0f && dsteps)
            rt_log("[shoes] Player Entry Shadow dash cycle: seat %u field %u phase %.2f", seat + 1, step, h->stride);
    }
    for (unsigned i = 0; i < AIR_BONES; ++i) {
        float* native = pose->q[air_bones[i]];
        float target[4], a[4], b[4];
        memcpy(target, native, sizeof target);
        switch (cat) {
        case CAT_RIDE: {
            air_sample(target, AIR_DASH, i, air_loop_position(AIR_DASH, h->stride));
            float dash[4];
            memcpy(dash, target, sizeof dash);
            if (h->run > 0.001f) {
                air_sample(a, AIR_RUN, i, air_loop_position(AIR_RUN, h->stride));
                rr_q_slerp(target, target, a, h->run);
            }
            /* steering. SA2 styles: towards the SA2-style dash left / right loop (same stride phase). Modern dash: its
             * own stride and arms stay; only the hips, spine, neck and head take the lean, as the difference between
             * the SA2 dash left / right and the SA2 dash (in the parent's frame). Adding that difference to the
             * modern arms and legs threw the arms up (PC side view, 2026-12-09). */
            int dir = h->side < 0 ? AIR_DASH_L : AIR_DASH_R;
            int steer = air_clip[dir].frames && fabsf(h->side) > 0.001f;
            if (steer) {
                air_sample(b, dir, i, air_loop_position(dir, h->stride));
                rr_q_slerp(target, target, b, fabsf(h->side) * 0.85f);
            }
            if (w_modern > 0.001f) {
                air_sample(a, AIR_MODERN, i, air_loop_position(AIR_MODERN, h->stride));
                if (steer && air_bones[i] <= 9) {
                    float inverse[4] = {-dash[0], -dash[1], -dash[2], dash[3]}, lean[4], leaned[4];
                    rr_q_mul(lean, b, inverse);
                    rr_q_mul(leaned, lean, a);
                    rr_q_norm(leaned);
                    rr_q_slerp(a, a, leaned, fabsf(h->side) * 0.85f);
                }
                rr_q_slerp(target, target, a, w_modern);
            }
            break;
        }
        case CAT_BOOST: {
            air_sample(target, AIR_BOOST, i, air_loop_position(AIR_BOOST, h->boost_phase));
            /* stick left shows the clip that looks and leans left in the game: the source's "Right" (user,
             * 2026-12-10: holding left he looked right, and the other way round) */
            int dir = h->side < 0 ? AIR_RIGHT : AIR_LEFT;
            if (air_clip[dir].frames && fabsf(h->side) > 0.001f) {
                air_sample(b, dir, i, air_loop_position(dir, h->boost_phase));
                rr_q_slerp(target, target, b, fabsf(h->side));
            }
            break;
        }
        case CAT_IDLE: {
            /* Plant the hips and feet. Only the upper body follows the breathing cycle. */
            unsigned node = air_bones[i];
            float phase = node == 4 || node >= 60 ? 0.0f :
                fmodf(elapsed * air_clip[AIR_IDLE].fps / 60.0f / (float)(air_clip[AIR_IDLE].frames > 1 ? air_clip[AIR_IDLE].frames - 1 : 1), 1.0f);
            air_sample(target, AIR_IDLE, i, air_loop_position(AIR_IDLE, phase));
            break;
        }
        case CAT_BRAKE:
            air_sample(a, AIR_BRAKE, i, fmodf(elapsed * air_clip[AIR_BRAKE].fps / 60.0f, (float)air_clip[AIR_BRAKE].frames));
            rr_q_slerp(target, native, a, 0.8f);
            break;
        case CAT_RELEASE:
            air_sample(a, AIR_RELEASE, i, fminf(elapsed * air_clip[AIR_RELEASE].fps / 60.0f,
                                                (float)(air_clip[AIR_RELEASE].frames - 1)));
            rr_q_slerp(target, native, a, 0.8f);
            break;
        default: break;
        }
        rr_q_slerp(native, h->from[i], target, fade);
        memcpy(h->previous[i], native, sizeof target);
    }
    /* Closed fists while the custom boost shows (user, 2026-12-10): asked for here, done at the draw
     * (rr_anim_race_hands), where the game's own list says which hand shape is drawn. */
    memset(air_show, 0, sizeof air_show);
    air_fist_now = !mode && cat == CAT_BOOST && fade > 0.5f;
}


/* ---- Running Sonic (Sonic's Shoes): sampled animations from the local sonic-shoes.rrskate (tools/bake_shadow_shoes.py
 * --profile sonic). rr_run.c still builds his whole pose first (the start stance, the air, tricks, the drift, the
 * native skate poses on rails and paths); where that pose is its ordinary ground run, these clips take over:
 * walk -> run -> dash by speed on one stride phase, idle at rest, the boost with left / right, and a torso lean when
 * steering. Render only, per racer. SR_SONICANIM=off keeps the procedural run; SR_SONICANIM_LOG=1 logs player 1. */
enum { S_IDLE, S_WALK, S_RUN, S_DASH, S_BOOST, S_BOOST_L, S_BOOST_R, S_BRAKE, S_AIRBOOST, S_FALL, S_JUMP, S_LAND, S_FAST_WALK, S_JOG, S_COUNT };
float rr_run_ground_weight(int index);
typedef struct {
    uint32_t obj, last;
    float stride, idle_phase, side, kmh, boost, idle, gate;
    float rest_low;       /* lowest toe / ankle of the rest pose below the body joint */
    float clip_off[S_COUNT];   /* body height per clip that puts its lowest footfall of the cycle on the ground */
    int rest_ok;
} SonicHist;

static void sonic_chain(const Pose* pose, int node, const int16_t* parent, float q[4], float p[3]) {
    /* rotation and position of a joint relative to the body joint (node 3), from local rotations and offsets */
    int path[12], n = 0;
    for (int i = node; i > 3 && n < 12; i = parent[i]) path[n++] = i;
    float wq[4] = {0, 0, 0, 1}, wp[3] = {0, 0, 0};
    for (int k = n - 1; k >= 0; k--) {
        float o[3], nq[4];
        rr_q_rotate(o, wq, pose->t[path[k]]);
        for (int a = 0; a < 3; a++) wp[a] += o[a];
        rr_q_mul(nq, wq, pose->q[path[k]]);
        rr_q_norm(nq);
        memcpy(wq, nq, sizeof nq);
    }
    memcpy(q, wq, 4 * sizeof(float));
    memcpy(p, wp, 3 * sizeof(float));
}
static float sonic_lowest(const Pose* pose, const int16_t* parent) {  /* lowest of both ankles and toes, below node 3 */
    static const int feet[4] = {62, 63, 67, 68};
    float low = 1e9f, q[4], p[3], b[3];
    for (int k = 0; k < 4; k++) {
        sonic_chain(pose, feet[k], parent, q, p);
        rr_q_rotate(b, pose->q[3], p);
        if (b[1] < low) low = b[1];
    }
    return low;
}

static SonicHist sonic_hists[2][RR_RACERS];  /* [1] = the Player Entry card */
static void sonic_clip_pose(const RrSkel* sk, Pose* pose) {
    static int off = -1, logging;
    if (off < 0) {
        const char* e = getenv("SR_SONICANIM");
        off = e && !strcmp(e, "off");
        logging = getenv("SR_SONICANIM_LOG") != NULL;
    }
    /* menu 2 = the confirmed Player Entry card: the same dash clip the race shows, as a loop (no second animation) */
    const int card = sk->menu == 2;
    if (getenv("SR_SONICWHY")) { static int told2 = -99; int code = off * 1000 + sk->menu * 100 + (sk->n != SKATE_NODES) * 10 + (sk->index < 0); if (code != told2) { told2 = code; rt_log("[sonicwhy] entry: off %d menu %d nodes %d (skate %d) index %d", off, sk->menu, sk->n, SKATE_NODES, sk->index); } }
    if (off || (sk->menu && !card) || sk->n != SKATE_NODES || sk->index < 0 || sk->index >= RR_RACERS) return;
    SonicHist* const hist = sonic_hists[card];
    static uint32_t sig_obj;
    static int sig_ok;
    uint32_t obj = g_nodes.node_ea[0];
    if (obj != sig_obj) { sig_obj = obj; sig_ok = shoes_signature(sk->racer, &g_nodes) == 0x1D2D669Au; }
    if (getenv("SR_SONICWHY")) { static int told = -1; int code = sig_ok ? 1 : 0; if (code != told) { told = code; rt_log("[sonicwhy] sig_ok %d signature %08X nodes %d menu %d index %d", sig_ok, skeleton_signature(&g_nodes), sk->n, sk->menu, sk->index); } }
    if (!sig_ok || !run_set_ready(sk->racer) || !air_clip[S_RUN].frames || !air_clip[S_DASH].frames) return;
    /* on the card a character with clips of its own jogs: its dash may lie flat over the road (Blaze's does) */
    int char_slots_own_clips(uint32_t racer, char* path, size_t n);
    const float OWN_CARD_LOW = 0.0f, OWN_CARD_BACK = 0.0f;
    const int dash = card && air_clip[S_JOG].frames && char_slots_own_clips(sk->racer, NULL, 0) >= 0 ? S_JOG : S_DASH;
    SonicHist* h = &hist[sk->index];
    uint32_t racer = sk->racer, step = card ? menu_fields() : ld32(STEP_COUNTER), dsteps = step - h->last;
    int reset = obj != h->obj || dsteps > 12;
    if (reset) { dsteps = 0; h->obj = obj; h->rest_ok = 0; }
    h->last = step;
    unsigned state = card ? 5u : ld8(racer + 0x1034u), flags = card ? 0u : ld32(racer + 0xA28u);
    float kmh = card ? 150.0f : fabsf((float)ldf32(racer + 0xAACu)) * 216.0f;
    if (!isfinite(kmh)) kmh = 0.0f;
    int boosting = (flags & 0x400u) != 0 && air_clip[S_BOOST].frames;
    int rr_slash_runs(uint32_t racer);  /* his sword attack: the legs go on running under it (rr_run.c) */
    int ground = card || (shoes_race_started() && (state == 5 || (state == 21 && rr_slash_runs(racer))) && !(flags & 0x1000u));  /* not the jump charge (hold A) */
    float side = card ? 0.0f : air_stick(racer);
    if (reset) { h->side = side; h->kmh = kmh; h->boost = (float)boosting; h->gate = (float)ground; h->idle = kmh < 3.0f; }
    for (uint32_t i = 0; i < dsteps; i++) {
        h->side += (side - h->side) * 0.14f;
        h->kmh += (kmh - h->kmh) * 0.10f;
        h->boost += ((float)boosting - h->boost) * 0.14f;
        h->idle += ((kmh < 3.0f ? 1.0f : 0.0f) - h->idle) * 0.10f;
        h->gate += ground ? fminf(1.0f - h->gate, 0.12f) : -fminf(h->gate, 0.15f);
    }
    float W = card ? 1.0f : h->gate * rr_run_ground_weight(sk->index);
    if (getenv("SR_SONICWHY") && !card && step % 30u == 0)
        rt_log("[sonicwhy] step %u: gate %.2f, ground weight %.2f, state %u, flags %08X, started %d, %.0f km/h", step, h->gate,
               rr_run_ground_weight(sk->index), state, flags, shoes_race_started(), kmh);
    if (W <= 0.001f) return;
    W = W * W * (3.0f - 2.0f * W);
    /* gaits by (smoothed) speed: walking up to ~20 km/h, running from there, the dash from ~90, all of it by ~140 */
    float k = h->kmh;
    float w_run = fminf(fmaxf((k - 18.0f) / 27.0f, 0.0f), 1.0f), w_dash = fminf(fmaxf((k - 88.0f) / 52.0f, 0.0f), 1.0f);
    float from, to;                                          /* a glide in place of the dash: both feet leave the road at once, never running in the air (user, 2026-12-30) */
    int char_slots_glide(uint32_t racer, float* from, float* to);
    if (char_slots_glide(sk->racer, &from, &to)) w_dash = fminf(fmaxf((k - from) / (to - from), 0.0f), 1.0f);
    w_run = w_run * w_run * (3.0f - 2.0f * w_run);
    w_dash = w_dash * w_dash * (3.0f - 2.0f * w_dash);
    if (!air_clip[S_WALK].frames) w_run = 1.0f;
    /* Optional extended bank. Sample adjacent loops on the existing common phase,
     * including their vertical tracks. Keep the original 12-clip crossover unchanged. */
    int slow = S_WALK, fast = S_RUN;
    float mix = w_run;
    if (air_clip[S_FAST_WALK].frames && air_clip[S_JOG].frames && air_clip[S_WALK].frames) {
        if (k < 24) { fast = S_FAST_WALK; mix = (k - 10) / 14; }
        else if (k < 44) { slow = S_FAST_WALK; fast = S_JOG; mix = (k - 24) / 20; }
        else { slow = S_JOG; mix = (k - 44) / 24; }
        mix = fminf(fmaxf(mix, 0), 1);
        mix *= mix * (3 - 2 * mix);
    }
    /* the stride follows the real speed: slow steps walking, quicker running, quickest in the dash */
    /* (user, 2026-12-10: at the clips' own speed he ran in slow motion and the legs ignored the speed). The clip
     * is one stride pair in 1.33 s; his legs turn over about 1.3x a second walking and about 4x at full speed. */
    float rate = fminf(1.1f + k / 40.0f, 4.6f);
    rate += (5.8f - rate) * h->boost;  /* faster still in the boost (user, second round) */
    if (card) rate = 3.8f;  /* the card shows him at full speed */
    float period = (float)(air_clip[S_RUN].frames > 1 ? air_clip[S_RUN].frames - 1 : 1);
    const float stride_was = h->stride;
    h->stride = fmodf(h->stride + (float)dsteps * rate / period, 1.0f);
    if (!card && dsteps && h->gate > 0.6f && h->idle < 0.5f && h->boost < 0.5f) {  /* the clips share their phase: a foot comes down a quarter and three quarters in */
        void char_slots_step(uint32_t racer, float kmh);
        const float a = fmodf(stride_was + 0.72f, 0.5f), b = fmodf(h->stride + 0.72f, 0.5f);
        if (b < a) char_slots_step(racer, k);
    }
    if (air_clip[S_IDLE].frames > 1)
        h->idle_phase = fmodf(h->idle_phase + (float)dsteps / (float)(air_clip[S_IDLE].frames - 1), 1.0f);
    if (logging && sk->index == 0 && dsteps && step % 15u == 0)
        rt_log("[shoes] Sonic animation: step %u state %u W %.2f %.0f km/h run %.2f dash %.2f boost %.2f idle %.2f side %.2f rate %.2f",
               step, state, W, kmh, w_run, w_dash, h->boost, h->idle, h->side, rate);

    Pose target = *pose;
    const int dir = h->side < 0 ? S_BOOST_L : S_BOOST_R;
    const int steer = air_clip[dir].frames && fabsf(h->side) > 0.001f && air_clip[S_BOOST].frames;
    for (unsigned i = 0; i < AIR_BONES; i++) {
        float q[4], a[4], lean_from[4], lean_to[4];
        if (air_clip[S_WALK].frames) {
            air_sample(q, slow, i, air_loop_position(slow, h->stride));
            air_sample(a, fast, i, air_loop_position(fast, h->stride));
            rr_q_slerp(q, q, a, mix);
        } else air_sample(q, S_RUN, i, air_loop_position(S_RUN, h->stride));
        air_sample(a, dash, i, air_loop_position(dash, h->stride));
        rr_q_slerp(q, q, a, w_dash);
        if (steer) {
            air_sample(lean_from, S_BOOST, i, air_loop_position(S_BOOST, h->stride));
            air_sample(lean_to, dir, i, air_loop_position(dir, h->stride));
            /* ordinary steering: the run keeps its stride; hips, spine, neck and head take the lean of the boost
             * left / right (their difference from the straight boost, in the parent's frame) */
            if (air_bones[i] <= 9) {
                float inverse[4] = {-lean_from[0], -lean_from[1], -lean_from[2], lean_from[3]}, lean[4], leaned[4];
                rr_q_mul(lean, lean_to, inverse);
                rr_q_mul(leaned, lean, q);
                rr_q_norm(leaned);
                rr_q_slerp(q, q, leaned, fabsf(h->side) * 0.6f);
            }
        }
        if (h->idle > 0.001f && air_clip[S_IDLE].frames) {
            air_sample(a, S_IDLE, i, air_loop_position(S_IDLE, h->idle_phase));
            rr_q_slerp(q, q, a, h->idle);
        }
        if (h->boost > 0.001f) {
            air_sample(a, S_BOOST, i, air_loop_position(S_BOOST, h->stride));
            if (steer) rr_q_slerp(a, a, lean_to, fabsf(h->side));
            rr_q_slerp(q, q, a, h->boost);
        }
        memcpy(target.q[air_bones[i]], q, sizeof q);
    }
    /* the clips are whole-body poses on the rest skeleton: the joints around them go back to their rest offsets,
     * and the body is set so the lower foot stands where the rest pose's feet stand (no floating, no sinking) */
    for (int node = 3; node < sk->n; node++) {
        int clip_bone = node == 3 || node == 5;
        for (unsigned i = 0; i < AIR_BONES && !clip_bone; i++) clip_bone = air_bones[i] == node;
        if (!clip_bone) continue;
        int parent = sk->parent[node];
        Mtx local, inverse;
        if (parent < 0 || !sk->has_rest[node] || !sk->has_rest[parent] || !rr_m_inv(inverse, sk->rest[parent])) return;
        rr_m_mul(local, inverse, sk->rest[node]);
        for (int a = 0; a < 3; a++) target.t[node][a] = local[a][3];
        if (node == 3 || node == 5) rr_q_from_m(target.q[node], local);
    }
    if (!h->rest_ok) {
        Pose rest = target;
        for (unsigned i = 0; i < AIR_BONES; i++) {
            int node = air_bones[i], parent = sk->parent[node];
            Mtx local, inverse;
            if (parent < 0 || !rr_m_inv(inverse, sk->rest[parent])) return;
            rr_m_mul(local, inverse, sk->rest[node]);
            rr_q_from_m(rest.q[node], local);
        }
        int char_slots_own_clips(uint32_t racer, char* path, size_t n);
        const int own = char_slots_own_clips(sk->racer, NULL, 0) >= 0;
        h->rest_low = sonic_lowest(&rest, sk->parent);
        /* Each clip keeps its own rise and fall (the source's hip height over the stride); it is set once so the
         * lowest footfall of its cycle stands where the rest pose's feet stand. Pinning the lower foot every frame
         * instead made the body jump by a fifth of his height in the dash (Player Entry capture, 2026-12-10). */
        for (int c = 0; c < S_COUNT; c++) {
            h->clip_off[c] = 0.0f;
            if (!air_clip[c].frames) continue;
            float low = 1e9f;
            for (int ph = 0; ph < 16; ph++) {
                float pos = air_loop_position(c, (float)ph / 16.0f);
                for (unsigned i = 0; i < AIR_BONES; i++) air_sample(rest.q[air_bones[i]], c, i, pos);
                low = fminf(low, sonic_lowest(&rest, sk->parent) + air_vertical(c, pos));
            }
            h->clip_off[c] = own ? 0.0f : h->rest_low - low;  /* a set of its own brings its hips' height over the road (heels) */
        }
        if (getenv("SR_CLIPLOG")) rt_log("[clipoff] card %d racer %d rest low %.3f: idle %.3f walk %.3f run %.3f dash %.3f jog %.3f land %.3f", card, sk->index, h->rest_low, h->clip_off[S_IDLE], h->clip_off[S_WALK], h->clip_off[S_RUN], h->clip_off[S_DASH], h->clip_off[S_JOG], h->clip_off[S_LAND]);
        h->rest_ok = 1;
    }
    {
        float sp = h->stride;
        #define SONIC_Y(c, phase) (h->clip_off[c] + air_vertical(c, air_loop_position(c, phase)))
        float y = air_clip[S_WALK].frames ? SONIC_Y(slow, sp) + (SONIC_Y(fast, sp) - SONIC_Y(slow, sp)) * mix
                                          : SONIC_Y(S_RUN, sp);
        y += (SONIC_Y(dash, sp) - y) * w_dash;
        if (h->idle > 0.001f && air_clip[S_IDLE].frames) y += (SONIC_Y(S_IDLE, h->idle_phase) - y) * h->idle;
        if (h->boost > 0.001f) y += (SONIC_Y(S_BOOST, sp) - y) * h->boost;
        #undef SONIC_Y
        if (dash != S_DASH) {  /* the card's window is laid out for Sonic's deep stride */
            static float low = 1e9f, back;  /* SR_OWNCARD=<down>,<back> (tests) */
            if (low == 1e9f) { low = OWN_CARD_LOW; back = OWN_CARD_BACK; const char* e = getenv("SR_OWNCARD"); if (e) sscanf(e, "%f,%f", &low, &back); }
            y -= low;
            target.t[3][2] -= back;
        }
        target.t[3][1] += y;
    }
    if (card && getenv("SR_ENTRYRUN_TRACE") && h->stride * period < 1.0f && dsteps)
        rt_log("[shoes] Player Entry Sonic dash cycle: seat %d field %u", sk->index + 1, step);
    if (getenv("SR_SONICWHY") && !card && step % 30u == 0)
        rt_log("[sonicwhy] step %u: clips applied, W %.2f, arm q %.2f %.2f %.2f %.2f -> %.2f %.2f %.2f %.2f, spine -> %.2f %.2f %.2f %.2f", step, W, pose->q[31][0], pose->q[31][1],
               pose->q[31][2], pose->q[31][3], target.q[31][0], target.q[31][1], target.q[31][2], target.q[31][3], target.q[6][0], target.q[6][1], target.q[6][2], target.q[6][3]);
    for (int node = 3; node < sk->n; node++) {
        rr_q_slerp(pose->q[node], pose->q[node], target.q[node], W);
        for (int a = 0; a < 3; a++) pose->t[node][a] += (target.t[node][a] - pose->t[node][a]) * W;
    }
}

/* Running Sonic in the air and touching down: the jump loop while he rises, the fall loop on the way down, the
 * aerial boost while the boost is on, and the landing clip once over the first steps back on the ground. Only where
 * rr_run.c shows its plain air pose: the spin ball, tricks, rails and paths keep what they show. Render only. */
float rr_run_plain_air_weight(int index, float* free_layers);
static void sonic_air_pose(const RrSkel* sk, Pose* pose) {
    static int off = -1;
    if (off < 0) { const char* e = getenv("SR_SONICANIM"); off = e && (!strcmp(e, "off") || !strcmp(e, "noair")); }
    if (off || sk->menu || sk->n != SKATE_NODES || sk->index < 0 || sk->index >= RR_RACERS) return;
    static uint32_t sig_obj;
    static int sig_ok;
    uint32_t obj = g_nodes.node_ea[0];
    if (obj != sig_obj) { sig_obj = obj; sig_ok = shoes_signature(sk->racer, &g_nodes) == 0x1D2D669Au; }
    if (!sig_ok || !run_set_ready(sk->racer) || !air_clip[S_FALL].frames) return;
    static struct { uint32_t obj, last; float phase, rise, boost; int land, was_air; } hs[RR_RACERS];
    uint32_t racer = sk->racer, step = ld32(STEP_COUNTER), dsteps = step - hs[sk->index].last;
    if (obj != hs[sk->index].obj || dsteps > 12) {
        memset(&hs[sk->index], 0, sizeof hs[0]);
        hs[sk->index].obj = obj; hs[sk->index].land = -1; dsteps = 0;
    }
    hs[sk->index].last = step;
    unsigned state = ld8(racer + 0x1034u), flags = ld32(racer + 0xA28u);
    int air = shoes_race_started() && (state == 6 || state == 7);
    float free_layers = 0.0f, aw = rr_run_plain_air_weight(sk->index, &free_layers);
    for (uint32_t i = 0; i < dsteps; i++) {
        hs[sk->index].rise += ((state == 6 ? 1.0f : 0.0f) - hs[sk->index].rise) * 0.15f;
        hs[sk->index].boost += (((flags & 0x400u) && air_clip[S_AIRBOOST].frames ? 1.0f : 0.0f) - hs[sk->index].boost) * 0.14f;
        hs[sk->index].phase += 1.0f / 60.0f;
        if (hs[sk->index].land >= 0) hs[sk->index].land++;
    }
    if (dsteps) {
        /* touching down from a jump or a fall (also out of the spin ball) starts the landing; anything but the
         * ground run ends it. Trick jumps land through the skate gear's own landing. */
        if (!air && state == 5 && hs[sk->index].was_air && air_clip[S_LAND].frames) hs[sk->index].land = 0;
        hs[sk->index].was_air = air;
        if (state != 5) hs[sk->index].land = -1;
    }
    float land_w = 0.0f, land_pos = 0.0f;
    if (hs[sk->index].land >= 0) {
        unsigned frames = air_clip[S_LAND].frames;
        land_pos = (float)hs[sk->index].land;
        if (land_pos >= (float)(frames - 1)) hs[sk->index].land = -1;
        else {
            float out = (land_pos - (float)frames * 0.45f) / ((float)frames * 0.5f);
            out = out < 0.0f ? 0.0f : out > 1.0f ? 1.0f : out;
            land_w = (1.0f - out * out * (3.0f - 2.0f * out)) * free_layers;
            /* the clip lands standing; at speed it only shapes the first steps (full under 40 km/h, 45% from 120:
             * a full-weight landing stood him upright in the middle of a 160 km/h run, PC capture 2026-12-10) */
            float kmh = fabsf((float)ldf32(racer + 0xAACu)) * 216.0f, fast = (kmh - 40.0f) / 80.0f;
            fast = !isfinite(fast) || fast < 0.0f ? 0.0f : fast > 1.0f ? 1.0f : fast;
            land_w *= 1.0f - 0.55f * fast;
        }
    }
    if (!air) aw = 0.0f;
    if (aw <= 0.001f && land_w <= 0.001f) return;
    Pose target = *pose;
    const float t = hs[sk->index].phase;
    #define SONIC_LOOP(c) air_loop_position(c, fmodf(t * 60.0f / (float)(air_clip[c].frames > 1 ? air_clip[c].frames - 1 : 1), 1.0f))
    for (unsigned i = 0; i < AIR_BONES; i++) {
        float q[4], a[4];
        if (land_w > 0.001f) air_sample(q, S_LAND, i, land_pos);
        else {
            air_sample(q, S_FALL, i, SONIC_LOOP(S_FALL));
            if (air_clip[S_JUMP].frames && hs[sk->index].rise > 0.001f) {
                air_sample(a, S_JUMP, i, SONIC_LOOP(S_JUMP));
                rr_q_slerp(q, q, a, hs[sk->index].rise);
            }
            if (hs[sk->index].boost > 0.001f) {
                air_sample(a, S_AIRBOOST, i, SONIC_LOOP(S_AIRBOOST));
                rr_q_slerp(q, q, a, hs[sk->index].boost);
            }
        }
        memcpy(target.q[air_bones[i]], q, sizeof q);
    }
    #undef SONIC_LOOP
    for (int node = 3; node < sk->n; node++) {  /* the joints the clips cover go back to their rest offsets */
        int clip_bone = node == 5;
        for (unsigned i = 0; i < AIR_BONES && !clip_bone; i++) clip_bone = air_bones[i] == node;
        if (!clip_bone) continue;
        int parent = sk->parent[node];
        Mtx local, inverse;
        if (parent < 0 || !sk->has_rest[node] || !sk->has_rest[parent] || !rr_m_inv(inverse, sk->rest[parent])) return;
        rr_m_mul(local, inverse, sk->rest[node]);
        for (int a = 0; a < 3; a++) target.t[node][a] = local[a][3];
        if (node == 5) rr_q_from_m(target.q[node], local);
    }
    float W = land_w > 0.001f ? land_w : aw;
    if (land_w > 0.001f) {  /* the landing lowers the body with its crouch; in the air rr_run.c's body position stays */
        const SonicHist* h = &sonic_hists[0][sk->index];
        int parent = sk->parent[3];
        Mtx local, inverse;
        if (h->rest_ok && parent >= 0 && sk->has_rest[3] && sk->has_rest[parent] && rr_m_inv(inverse, sk->rest[parent])) {
            rr_m_mul(local, inverse, sk->rest[3]);
            target.t[3][1] = local[1][3] + h->clip_off[S_LAND] + air_vertical(S_LAND, land_pos);
        }
    }
    W = W * W * (3.0f - 2.0f * W);
    for (int node = 4; node < sk->n; node++) {
        rr_q_slerp(pose->q[node], pose->q[node], target.q[node], W);
        for (int a = 0; a < 3; a++) pose->t[node][a] += (target.t[node][a] - pose->t[node][a]) * W;
    }
    if (land_w > 0.001f) pose->t[3][1] += (target.t[3][1] - pose->t[3][1]) * W;
}

#include "rr_mot.h"

/* Shadow's Shoes: the same sprinter start stance Sonic's Shoes show through the countdown (user, 2026-12-09).
 * Both riders use the same 71-node rig layout, so Sonic's authored corrections (model-space turns of the rest pose)
 * are applied to Shadow's own rest pose: each tracked joint turns about Shadow's own joint, the hips also take the
 * authored drop. Render only. Blends in over 18 steps of the countdown and out over 14 after GO. */
/* In an air pit (user, 2026-12-10): Sonic's and Shadow's Shoes wait in their start stance while the air is refilled
 * and leave it when they drive out. The pit has no known state id, so it is read from what it does: the air value
 * rises step after step while the racer is slow. Render only; called from both riders' pose code. */
int shoes_refuelling(uint32_t racer) {
    static struct { uint32_t step, air; int score; } h[RR_RACERS];
    int ri = racer_index(racer);
    if (ri < 0 || ri >= RR_RACERS || !shoes_race_started()) return 0;
    uint32_t step = ld32(STEP_COUNTER), air = ld32(racer + 0x984u);
    if (step != h[ri].step) {
        if (step - h[ri].step > 12) h[ri].score = 0;
        else h[ri].score += (int32_t)(air - h[ri].air) > 0 ? 1 : -1;
        if (h[ri].score < 0) h[ri].score = 0;
        if (h[ri].score > 10) h[ri].score = 10;
        h[ri].step = step;
        h[ri].air = air;
    }
    float kmh = fabsf((float)ldf32(racer + 0xAACu)) * 216.0f;
    return h[ri].score >= 5 && kmh < 90.0f;
}

static void shadow_start_pose(const RrSkel* sk, Pose* pose) {
    (void)rr_mot_sonic_start;
    if (sk->menu || sk->n != SKATE_NODES || sk->index < 0 || sk->index >= RR_RACERS) return;
    static float weight[RR_RACERS];
    static uint32_t last[RR_RACERS];
    static int off = -1;
    if (off < 0) off = getenv("SR_SHADOWANIM_FORCE") != NULL || getenv("SR_SHADOWSTART_OFF") != NULL;
    if (off) return;
    int shoes_charge_ball(uint32_t racer);
    if (shoes_charge_ball(sk->racer)) { weight[sk->index] = 0.0f; return; }  /* the spin charge: the game's own pose */
    float* w = &weight[sk->index];
    uint32_t step = ld32(STEP_COUNTER), d = step - last[sk->index];
    last[sk->index] = step;
    if (d > 12) { d = 0; *w = 0.0f; }
    if ((shoes_countdown_active() && ld8(sk->racer + 0x1034u) == 1) || shoes_refuelling(sk->racer))
        *w = fminf(1.0f, *w + (float)d / 18.0f);
    else if (shoes_race_started()) *w = fmaxf(0.0f, *w - (float)d / 14.0f);
    else *w = 0.0f;
    if (*w <= 0.0f) return;
    float k = *w * *w * (3.0f - 2.0f * *w);
    unsigned track = 0;
    for (int node = 0; node < sk->n; node++) {
        int parent = sk->parent[node];
        if (!sk->has_rest[node] || (parent >= 0 && !sk->has_rest[parent])) return;
    }
    for (int node = 0; node < sk->n; node++) {
        int parent = sk->parent[node];
        Mtx model, local, rest_local;
        memcpy(model, sk->rest[node], sizeof model);
        int tracked = track < sizeof sonic_start_tracks / sizeof sonic_start_tracks[0] &&
                      sonic_start_tracks[track].node == (unsigned)node;
        if (tracked) rr_m_mul(model, sonic_start_tracks[track++].correction, model);
        if (parent >= 0) {
            Mtx inverse;
            if (!rr_m_inv(inverse, sk->rest[parent])) return;
            rr_m_mul(local, inverse, model);
            rr_m_mul(rest_local, inverse, sk->rest[node]);
        } else {
            memcpy(local, model, sizeof local);
            memcpy(rest_local, sk->rest[node], sizeof rest_local);
        }
        float t[3], q[4];
        /* the hips keep the authored drop; every other joint turns about Shadow's own joint (no stretched limbs) */
        for (int i = 0; i < 3; i++) t[i] = node == 4 ? local[i][3] : rest_local[i][3];
        if (node == 0) for (int i = 0; i < 3; i++) t[i] += sonic_start_root[i];
        rr_q_from_m(q, local);
        for (int i = 0; i < 3; i++) pose->t[node][i] += (t[i] - pose->t[node][i]) * k;
        rr_q_slerp(pose->q[node], pose->q[node], q, k);
    }
}

static Mtx air_shoe_skin[2];
static Mtx air_shoe_bend[2];  /* the shin's placement of the shoe's space, relative to the foot's (the cuff follows it) */
static int air_shoe_bend_on = -1;
static int air_shoe_show, soap_show;
/* Sonic's Shoes boost (user 2026-12-14): Shadow's Air Shoe flames under Sonic's feet, recoloured to the blue of his
 * boost aura (gold for Super Sonic). Flames only: Sonic's own shoes stay; only while boosting. */
static int sonic_jets;
static uint32_t soap_sub;

static int soap_model(uint32_t obj) {
    if (ld32(obj + 0x38u) != 3) return 0;
    uint32_t sub = ld32(obj + 0x3Cu);
    if ((sub & 0xC0000000u) != 0x80000000u || (sub & PPC_PHYS_MASK) > GUEST_RAM_SIZE - 60 ||
        ld32(sub + 4) != 26 || ld32(sub + 24) != 3) return 0;
    uint32_t rigid = ld32(sub + 8), skin = ld32(sub + 28);
    if ((rigid & 0xC0000000u) != 0x80000000u || (rigid & PPC_PHYS_MASK) > GUEST_RAM_SIZE - 26*36 ||
        (skin & 0xC0000000u) != 0x80000000u || (skin & PPC_PHYS_MASK) > GUEST_RAM_SIZE - 3*36) return 0;
    static const int pal[] = {30,31,34,35};
    for (int i = 0; i < 8; ++i) {
        uint32_t set = rigid + (18+i)*36;
        if (ld32(set+20) != pal[i%4] || ld32(set+24) != 2+i/4) return 0;
    }
    return ld32(skin+2*36+24) == 3;
}
static uint32_t air_shoe_racer;  /* the racer air_shoe_show was set for (#58) */
static uint32_t air_shoe_object;
static uint32_t air_shoe_mesh_counts, air_shoe_rigid, air_shoe_skinned;
static uint8_t air_shoe_saved_rigid[24 * 0x24], air_shoe_saved_skinned[4 * 0x24];
#define AIR_SHOE_HIDDEN_SETS ((1u << 18) | (1u << 19) | (1u << 20) | (1u << 21) | (1u << 22) | (1u << 23) | (1u << 27))

/* patches.txt, the racer's draw (r5 = the node status list, one word per joint, as on the card): each hand has six
 * shape joints (34-39 left, 44-49 right); the game marks one as drawn. While Shadow's custom boost shows, the
 * fist shape is marked instead and the list is put back after the draw (rr_anim_native_feet_end), so game memory
 * is unchanged afterwards. SR_SHADOW_FIST=<0..5> picks the shape, "cycle" steps through them (20 steps each). */
static uint32_t race_hands_status, race_hands_saved[16];
int char_slots_boost_fx(uint32_t racer);
static uint32_t race_hands_racer;  /* the racer of the draw under way (rr_anim_draw) */
/* which of the six hand shapes the game shows on each side: an added figure's fingers take the same (gx_custom_racer.h) */
static void race_hands_tell(uint32_t obj, uint32_t status) {
    void gx_custom_racer_hands(unsigned racer, int left, int right);
    const int ri = racer_index(race_hands_racer);
    if (ri < 0 || !custom_racer_on(ri) || (status & 0xC0000000u) != 0x80000000u || ld32(obj + 0x28u) != 71u) return;
    int shown[2] = {-1, -1};
    for (int side = 0; side < 2; side++) {
        uint32_t w[6];
        for (int k = 0; k < 6; k++) w[k] = ld32(status + 4u * (uint32_t)((side ? 44 : 34) + k));
        const uint32_t hide = w[0] == w[1] || w[0] == w[2] ? w[0] : w[1];
        for (int k = 0; k < 6; k++) if (w[k] != hide) shown[side] = k;
    }
    static int was[8][2];
    if (getenv("SR_HANDLOG") && (was[ri][0] != shown[0] + 1 || was[ri][1] != shown[1] + 1)) {
        was[ri][0] = shown[0] + 1; was[ri][1] = shown[1] + 1;
        rt_log("[hands] step %u racer %d shapes %d %d (animation %u)", ld32(STEP_COUNTER), ri, shown[0], shown[1], ld32(race_hands_racer + 0x764u));
    }
    gx_custom_racer_hands((unsigned)ri, shown[0], shown[1]);
}
/* In a boost at Lv. 2 and up the game shows two hand shapes on each arm, one steady and one flickering over it: its spin ball
 * hides them, our poses do not (user, 2026-12-26: "multiple hands overlayed"). Running Gear shows one: Super Sonic in flight his
 * fist, else the first the game shows. 0 in the list = shown. For the draw only (rr_anim_native_feet_end puts the list back). */
static int sword_floats(uint32_t racer);
static float g_two_hands[8];
static int one_hand_each(uint32_t obj, uint32_t status) {
    const uint32_t racer = race_hands_racer;
    const int bike = bike_gear_on(racer);
    if (racer_index(racer) < 0 || !(bike || shoes_racer_on(racer)) || (status & 0xC0000000u) != 0x80000000u || ld32(obj + 0x28u) != 71u) return 0;
    const uint32_t state = ld8(racer + 0x1034u);
    if (bike && getenv("SR_HANDLOG") && racer_index(racer) == 0) {
        static uint32_t was[37];
        int same = 1;
        for (int k = 34; k < 71; k++) if (was[k - 34] != ld32(status + 4u * (uint32_t)k)) { was[k - 34] = ld32(status + 4u * (uint32_t)k); same = 0; }
        if (!same) {
            char line[120]; int at = 0;
            for (int k = 34; k < 71; k++) at += snprintf(line + at, sizeof line - (size_t)at, "%X", was[k - 34] & 15u);
            rt_log("[bikeparts] step %u state %u flags %X list 34.. %s", ld32(STEP_COUNTER), state, ld32(racer + 0xA28u), line);
        }
    }
    /* on an added bike both fists are closed round the grips (the copied bike's boost is one raised hand with an energy ball) */
    const int fist = (bike && ((state == 1u && shoes_countdown_active()) || (state >= 5u && state <= 7u))) || rr_emerald_age(racer) >= (rr_excalibur_intro(racer) >= 0 ? EXCALIBUR_BURST - 12 : EMERALD_FLY) && ((state >= 5u && state <= 7u) || state == 0x13u);
    const int sword = excalibur_look(racer) != 0 && !sword_floats(racer);  /* his right fist closes round it */
    int keep[2], change = 0;
    for (int side = 0; side < 2; side++) {
        int shown = 0;
        keep[side] = -1;
        for (int k = 0; k < 6; k++) {
            const uint32_t w = ld32(status + 4u * (uint32_t)((side ? 44 : 34) + k));
            if (w > 1u) return 0;  /* not the list as known */
            if (!w) { if (!shown++) keep[side] = k; }
        }
        if (!shown) continue;
        if ((fist || (sword && (side || g_two_hands[racer_index(racer)] > 0.5f))) && !(shown == 1 && keep[side] == 3)) { keep[side] = 3; change = 1; }
        else if (shown > 1) change = 1;
    }
    if (!change) return 0;
    for (int k = 0; k < 16; k++) race_hands_saved[k] = ld32(status + 4u * (uint32_t)(34 + k));
    race_hands_status = status;
    for (int side = 0; side < 2; side++)
        for (int k = 0; k < 6 && keep[side] >= 0; k++) st32(status + 4u * (uint32_t)((side ? 44 : 34) + k), k == keep[side] ? 0u : 1u);
    return 1;
}
void rr_anim_race_hands(uint32_t obj, uint32_t status) {
    race_hands_tell(obj, status);
    static int fist = -2;
    if (fist == -2) {
        const char* e = getenv("SR_SHADOW_FIST");
        fist = !e ? AIR_FIST_DRAWN : !strcmp(e, "cycle") ? 99 : atoi(e);
    }
    race_hands_status = 0;
    if (one_hand_each(obj, status)) return;
    int wanted = 0;
    for (int r = 0; r < RR_RACERS; r++) wanted |= air_fist_object[r] && air_fist_object[r] == obj;
    if (!wanted || fist < 0 || (status & 0xC0000000u) != 0x80000000u || ld32(obj + 0x28u) != 71u) return;
    int pick = fist == 99 ? (int)((ld32(STEP_COUNTER) / 20u) % 6u) : fist;
    if (fist == 99) {
        static int logged = -1;
        if (pick != logged) { logged = pick; rt_log("[shoes] fist test: shape %d from step %u", pick, ld32(STEP_COUNTER)); }
    }
    static const int first[2] = {34, 44};
    for (int k = 0; k < 16; k++) race_hands_saved[k] = ld32(status + 4u * (uint32_t)(34 + k));
    race_hands_status = status;
    for (int side = 0; side < 2 && pick < 6; side++) {
        uint32_t w0 = ld32(status + 4u * (uint32_t)first[side]), w1 = ld32(status + 4u * (uint32_t)(first[side] + 1));
        uint32_t w2 = ld32(status + 4u * (uint32_t)(first[side] + 2));
        uint32_t hide_word = (w0 == w1 || w0 == w2) ? w0 : w1, show_word = hide_word;
        for (int k = 0; k < 6; k++) {
            uint32_t w = ld32(status + 4u * (uint32_t)(first[side] + k));
            if (w != hide_word) show_word = w;
        }
        if (show_word == hide_word) continue;
        for (int k = 0; k < 6; k++) st32(status + 4u * (uint32_t)(first[side] + k), k == pick ? show_word : hide_word);
    }
}

/* Shadow's Air Shoes: on his Running Gear, and on an added bike (user, 2026-12-28) */
static int air_feet(uint32_t racer) {
    return shadow_shoes_racer(racer) || (bike_gear_on(racer) && ld8(racer + GAME_RACER_CHARACTER) == GAME_CHAR_SHADOW);
}
static int compatible_air_feet(uint32_t obj) {
    if (ld32(obj + 0x38u) != 3) return 0;
    uint32_t sub = ld32(obj + 0x3Cu);
    if ((sub & 0xC0000000u) != 0x80000000u || ld32(sub + 4) != 24 ||
        ld32(sub + 0x18u) != 4) return 0;
    /* PD70 shares this material between the lower legs and shoes. */
    uint32_t rigid = ld32(sub + 8), skinned = ld32(sub + 0x1Cu);
    if ((rigid & 0xC0000000u) != 0x80000000u || (skinned & 0xC0000000u) != 0x80000000u ||
        (rigid & PPC_PHYS_MASK) > GUEST_RAM_SIZE - 24 * 0x24u ||
        (skinned & PPC_PHYS_MASK) > GUEST_RAM_SIZE - 4 * 0x24u) return 0;
    for (int i = 18; i < 24; ++i)
        if (ld32(rigid + i * 0x24u + 0x18u) != 4) return 0;
    if (ld32(skinned + 3 * 0x24u + 0x18u) != 4) return 0;
    return 1;
}

/* An added character on one of the game's own gears (user, 2026-12-22: "the boards being invisible"): the base racer's
 * model is drawn after all, but only its mesh sets on the gear node (2); the body is ours (custom_racer.c). The set
 * lists are cut down for the draw and put back in rr_anim_native_feet_end. Gears that are not on the gear node
 * (skates: part of the legs) show nothing. */
enum { GO_SUBS = 8, GO_SETS = 96, GO_GEAR_NODE = 2 };
static int g_gear_only;  /* this draw's racer: 1 = keep only the gear */
static int g_go_node = GO_GEAR_NODE;  /* the node whose sets stay (the gear; 9 = the head under a body worn as a model) */
static uint32_t go_sub[GO_SUBS], go_count[GO_SUBS], go_ptr[GO_SUBS];
static uint8_t go_saved[GO_SUBS][GO_SETS * 0x24];
static int go_n;
static int go_keep(uint32_t rec);
static int go_keep_slot;
static int gear_only_begin(uint32_t obj) {
    if (go_n || (obj & 0xC0000000u) != 0x80000000u) return 0;
    go_keep_slot = g_go_node >= 0 && g_go_node < g_nodes.n ? g_nodes.pal[g_go_node] : -1;
    const uint32_t nsub = ld32(obj + 0x38u), psub = ld32(obj + 0x3Cu);
    if (!nsub || nsub > GO_SUBS || (psub & 0xC0000000u) != 0x80000000u) return 0;
    for (uint32_t k = 0; k < nsub; k++) {  /* check everything before changing anything */
        const uint32_t sub = psub + 0x14u * k, n = ld32(sub + 4), p = ld32(sub + 8);
        if (n > GO_SETS || (n && ((p & 0xC0000000u) != 0x80000000u || (p & PPC_PHYS_MASK) > GUEST_RAM_SIZE - n * 0x24u))) return 0;
    }
    for (uint32_t k = 0; k < nsub; k++) {
        const uint32_t sub = psub + 0x14u * k, n = ld32(sub + 4), p = ld32(sub + 8);
        uint32_t w = 0;
        go_sub[go_n] = sub; go_count[go_n] = n; go_ptr[go_n] = p;
        if (n) memcpy(go_saved[go_n], mem_phys(p), n * 0x24u);
        for (uint32_t i = 0; i < n; i++)
            if (go_keep(p + i * 0x24u)) {
                if (w != i) memmove(mem_phys(p + w * 0x24u), mem_phys(p + i * 0x24u), 0x24);
                w++;
            }
        st32(sub + 4, w);
        go_n++;
        {
            static int log = -1;
            static uint32_t seen;
            if (log < 0) log = getenv("SR_CR_GEARLOG") != NULL;
            if (log && seen != obj + k) {
                seen = obj + k;
                char nodes[200] = "";
                size_t at = 0;
                for (uint32_t i = 0; i < n && at + 6 < sizeof nodes; i++)
                    at += (size_t)snprintf(nodes + at, sizeof nodes - at, "%d/%d ", (int)(go_saved[go_n - 1][i * 0x24 + 0x13]), (int)(int8_t)(go_saved[go_n - 1][i * 0x24 + 0x17]));
                rt_log("[crgear] object %08X list %u: %u of %u sets kept (slot %d); set node/slot: %s", obj, k, w, n, go_keep_slot, nodes);
            }
        }
    }
    return 1;
}
/* a set stays when it hangs on the kept node; a re-fitted body's sets all hang on node 1 and name their part by its
 * matrix slot (+0x14), so there the kept node's slot decides (log, 2026-12-23) */
static int go_keep(uint32_t rec) {
    if ((int32_t)ld32(rec + 0x10u) == g_go_node) return 1;
    if (g_go_node == GO_GEAR_NODE || go_keep_slot < 0) return 0;
    const int32_t slot = (int32_t)ld32(rec + 0x14u);
    if (slot == go_keep_slot) return 1;
    {   /* SR_GO_KEEP=<slot>,<slot>... (research): further slots that stay */
        static int n = -1, more[16];
        if (n < 0) { n = 0; const char* e = getenv("SR_GO_KEEP"); while (e && *e && n < 16) { more[n++] = atoi(e); e = strchr(e, ','); if (e) e++; } }
        for (int i = 0; i < n; i++) if (more[i] == slot) return 1;
    }
    return 0;
}
static void gear_only_end(void) {
    for (int k = 0; k < go_n; k++) {
        if (go_count[k]) memcpy(mem_phys(go_ptr[k]), go_saved[k], go_count[k] * 0x24u);
        st32(go_sub[k] + 4, go_count[k]);
    }
    go_n = 0;
}

void rr_anim_native_feet_begin(uint32_t obj) {
    if (g_gear_only) { gear_only_begin(obj); return; }
    if (soap_show && air_shoe_show && obj == air_shoe_object && soap_model(obj)) {
        /* PS00 ends in two passes over ankle/toe pairs and one skinned overlay. */
        soap_sub = ld32(obj + 0x3Cu);
        st32(soap_sub + 4, 18);
        st32(soap_sub + 24, 2);
        return;
    }
    /* #58: air_shoe_show can stay set from a Shadow's Shoes draw; the Darkness skates use the same skate model (and
     * often the same object), so its stock shoes were hidden. Recheck the racer and fitted profile here. */
    if (!air_shoe_show || obj != air_shoe_object ||
        !(air_feet(air_shoe_racer) || (shadow_board_hidden(air_shoe_racer) && gear_jet_profile())) || !compatible_air_feet(obj)) return;
    uint32_t sub = ld32(obj + 0x3Cu);
    uint32_t rigid = ld32(sub + 8), skinned = ld32(sub + 0x1Cu);
    air_shoe_mesh_counts = sub;
    air_shoe_rigid = rigid;
    air_shoe_skinned = skinned;
    memcpy(air_shoe_saved_rigid, mem_phys(rigid), sizeof air_shoe_saved_rigid);
    memcpy(air_shoe_saved_skinned, mem_phys(skinned), sizeof air_shoe_saved_skinned);
    /* Stock mesh sets not drawn under the Air Shoes: bits 0-23 the rigid sets, 24-27 the skinned ones. The stock
     * shoes are rigid 19, 20, 22, 23 and skinned 3. Sets 18 and 21 were kept as "calves", but they are the stock
     * ankle cuffs (black, with the gold stud): they covered the Air Shoes' own cuffs, and the legs are whole without
     * them (PC close-up from behind, 2026-12-10; user report).
     * SR_SHADOW_HIDESETS="a,b,..." hides more (tests); "cycle" hides one more set at a time, 20 steps each, and
     * logs it (to find which set a part belongs to). */
    static uint32_t extra;
    static int mode = -1;
    if (mode < 0) {
        const char* e = getenv("SR_SHADOW_HIDESETS");
        mode = e && !strcmp(e, "cycle") ? 2 : e ? 1 : 0;
        for (const char* q = mode == 1 ? e : NULL; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) {
            int k = atoi(q);
            if (k >= 0 && k < 28) extra |= 1u << k;
        }
    }
    uint32_t hide = AIR_SHOE_HIDDEN_SETS | extra;
    if (mode == 2) {
        static uint32_t logged = ~0u;
        static int first = -1;  /* SR_SHADOW_HIDESETS_FIRST=<n>: the cycle starts at set n */
        if (first < 0) { const char* o = getenv("SR_SHADOW_HIDESETS_FIRST"); first = o ? atoi(o) : 0; }
        uint32_t k = (ld32(STEP_COUNTER) / 20u + (uint32_t)first) % 28u;
        hide |= 1u << k;
        if (k != logged) { logged = k; rt_log("[shoes] set test: %s set %u hidden from step %u", k < 24 ? "rigid" : "skinned", k < 24 ? k : k - 24, ld32(STEP_COUNTER)); }
    }
    uint32_t nr = 0, ns = 0;
    for (uint32_t k = 0; k < 24; k++)
        if (!(hide >> k & 1u)) memcpy(mem_phys(rigid + nr++ * 0x24u), air_shoe_saved_rigid + k * 0x24u, 0x24);
    for (uint32_t k = 0; k < 4; k++)
        if (!(hide >> (24 + k) & 1u)) memcpy(mem_phys(skinned + ns++ * 0x24u), air_shoe_saved_skinned + k * 0x24u, 0x24);
    st32(sub + 4, nr);
    st32(sub + 0x18u, ns);
}

void rr_anim_native_feet_end(void) {
    gear_only_end();
    if (soap_sub) {
        st32(soap_sub + 4, 26);
        st32(soap_sub + 24, 3);
        soap_sub = 0;
    }
    if (race_hands_status) {
        for (int k = 0; k < 16; k++) st32(race_hands_status + 4u * (uint32_t)(34 + k), race_hands_saved[k]);
        race_hands_status = 0;
    }
    if (!air_shoe_mesh_counts) return;
    memcpy(mem_phys(air_shoe_rigid), air_shoe_saved_rigid, sizeof air_shoe_saved_rigid);
    memcpy(mem_phys(air_shoe_skinned), air_shoe_saved_skinned, sizeof air_shoe_saved_skinned);
    st32(air_shoe_mesh_counts + 4, 24);
    st32(air_shoe_mesh_counts + 0x18u, 4);
    air_shoe_mesh_counts = 0;
}
static void fit_air_shoes(uint32_t racer, uint32_t obj, int seat) {
    air_shoe_racer = racer;
    soap_show = ld8(racer + GAME_RACER_CHARACTER) == 0 && shoes_racer_on(racer) &&
                !(excalibur_look(racer) == 2 && rr_emerald_age(racer) >= EMERALD_GOLD) &&  /* the armour has its own (user, 2026-12-27) */
                g_nodes.n == SKATE_NODES && skeleton_signature(&g_nodes) == 0x1D2D669Au &&
                soap_model(obj) ? rs_soap_selected(racer, seat) : 0;
    int super = shadow_board_hidden(racer) && !ld32(GAME_MENU_FLAG);
    air_shoe_show = (air_feet(racer) || super) && g_nodes.n == SKATE_NODES &&
                   (bike_gear_on(racer) || skeleton_signature(&g_nodes) == SKATE_SIGNATURE) && gear_air_shoes();
    if (super && air_shoe_show)
        air_shoe_show = gear_jet_profile() && compatible_air_feet(obj) && shadow_on_skates(racer);
    air_shoe_show |= soap_show != 0;
    sonic_jets = ld8(racer + GAME_RACER_CHARACTER) == 0 && shoes_racer_on(racer) && g_nodes.n == SKATE_NODES &&
                 skeleton_signature(&g_nodes) == 0x1D2D669Au && gear_air_shoes() && gear_jet_profile() &&
                 !(getenv("SR_SONIC_JETS") && getenv("SR_SONIC_JETS")[0] == '0');  /* tests: 0 = off */
    { static int said; if (!said && ld8(racer + GAME_RACER_CHARACTER) == 0 && shoes_racer_on(racer)) { said = 1;
        rt_log("[jets] Sonic's Shoes flames: nodes %d/%d signature %08X air shoes %d profile %d -> %d", g_nodes.n, SKATE_NODES,
               skeleton_signature(&g_nodes), gear_air_shoes() != NULL, gear_jet_profile() != NULL, sonic_jets); } }
    if (!air_shoe_show && !sonic_jets) return;
    air_shoe_object = obj;
    for (int side = 0; side < 2; ++side) {
        int ankle = 62 + 5 * side;
        Mtx inverse_bind;
        m_load(inverse_bind, g_nodes.node_ea[ankle] + 0x30u);
        m_mul(air_shoe_skin[side], g_mw[ankle], inverse_bind);
        /* the same space as the shin (the ankle's parent) places it; relative to the foot */
        int shin = g_nodes.parent[ankle];
        Mtx shin_bind, shin_skin, foot_inverse;
        static const Mtx identity = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
        memcpy(air_shoe_bend[side], identity, sizeof identity);
        if (air_shoe_bend_on < 0) { const char* e = getenv("SR_AIRSHOE_BEND"); air_shoe_bend_on = !(e && e[0] == '0'); }
        if (air_shoe_bend_on && shin >= 0 && m_inv(foot_inverse, air_shoe_skin[side])) {
            m_load(shin_bind, g_nodes.node_ea[shin] + 0x30u);
            m_mul(shin_skin, g_mw[shin], shin_bind);
            m_mul(air_shoe_bend[side], foot_inverse, shin_skin);
        }
    }
}

/* B held at the start: the energy blows Sonic's and Shadow's quills about (user, 2026-12-29; added characters: gx_custom_racer.h, "ruffle").
 * Head quills 11-26, back quills 50-59: each lifts from its root and whips at its own beat, its tip behind it. Drawing only. */
static void charge_ruffle(const RrSkel* sk, RrPose* p, int ri) {
    int shoes_charge_aura(uint32_t racer, uint32_t* packed);
    static float blown[RR_RACERS];
    static uint64_t last[RR_RACERS];
    const uint64_t t = platform_now_ns();
    float dt = last[ri] ? (float)((double)(t - last[ri]) / 1e9) : 1.0f;
    last[ri] = t;
    if (dt > 1.0f) dt = 1.0f;
    uint32_t packed = 0;
    const int held = !sk->menu && shoes_charge_aura(sk->racer, &packed) && ((packed >> 10) & 3u) == 1u;
    blown[ri] += ((held ? 0.55f + 0.45f * (float)(packed & 255u) / 255.0f : 0.0f) - blown[ri]) * (1.0f - expf(-dt * 7.0f));
    if (blown[ri] < 0.01f) return;
    const float s = (float)((double)(t % 3600000000000ull) / 1e9), a = blown[ri];
    for (int i = 11; i <= 59; i++) {
        if (i == 27) i = 50;
        int depth = 0;
        for (int k = sk->parent[i]; k >= 11 && (k <= 26 || (k >= 50 && k <= 59)) && depth < 4; k = sk->parent[k]) depth++;
        const float ph = (float)i * 1.9f - 1.1f * (float)depth, back = i >= 50 ? 0.6f : 1.0f;
        const float lift = 0.01745329f * (a * back * ((depth ? 3.0f : 9.0f) + 9.0f * sinf(s * 23.0f + ph) + 5.0f * sinf(s * 37.0f + ph * 1.7f)));
        const float side = 0.01745329f * (a * back * (6.0f * sinf(s * 19.0f + ph * 1.3f) + 3.0f * sinf(s * 31.0f + ph)));
        const float ax[3] = {sk->rest[i][0][0], sk->rest[i][0][1], sk->rest[i][0][2]}, az[3] = {sk->rest[i][2][0], sk->rest[i][2][1], sk->rest[i][2][2]};
        float x[4], z[4], q[4];
        rr_q_axis(x, ax, lift);
        rr_q_axis(z, az, side);
        rr_q_mul(q, p->q[i], x);
        rr_q_mul(p->q[i], q, z);
        rr_q_norm(p->q[i]);
    }
}

static Mtx g_mw_super[RR_MAX_NODES];
/* Sonic with the sword in his right fist (user, 2026-12-27: natural while he runs). As the mod's Sonic (Limitless Possibilites'
 * "Black Knight Sonic", measured from its run, walk and idle): the arm does not pump, it hangs low and back against his chest and
 * only a part of its swing stays; the blade points out to his side, back at speed and a little ahead when he stands, its broad
 * side turned to who follows him, follows with a lag as a heavy thing does, and its point stays off the ground. In tricks, rails and spins the arm
 * is the game's and the blade goes with his hand. */
static int g_ball_now;  /* the pose just built is the game's spin ball: no sword then */
static void sword_limb(const Mtx frame, int joint, int next, const float* dir, float w) {  /* turns joint..49 about joint */
    float cur[3], want[3], q[4], cl = 0;
    Mtx turn = {{0}};
    for (int r = 0; r < 3; r++) { cur[r] = g_mw[next][r][3] - g_mw[joint][r][3]; cl += cur[r] * cur[r]; }
    if (!(cl > 1e-8f)) return;
    rr_norm3(cur);
    for (int r = 0; r < 3; r++) want[r] = (frame[r][0] * dir[0] + frame[r][1] * dir[1] + frame[r][2] * dir[2]) * w + cur[r] * (1.0f - w);
    if (!(rr_len3(want) > 0.05f)) return;
    rr_norm3(want);
    rr_q_from_to(q, cur, want);
    for (int c = 0; c < 3; c++) {
        float e[3] = {c == 0, c == 1, c == 2}, o[3];
        rr_q_rotate(o, q, e);
        for (int r = 0; r < 3; r++) turn[r][c] = o[r];
    }
    for (int r = 0; r < 3; r++) turn[r][3] = g_mw[joint][r][3] - (turn[r][0] * g_mw[joint][0][3] + turn[r][1] * g_mw[joint][1][3] + turn[r][2] * g_mw[joint][2][3]);
    for (int i = joint; i <= 49; i++) { Mtx t; m_mul(t, turn, g_mw[i]); memcpy(g_mw[i], t, sizeof t); }
}
/* The sword's own matrix in place of the hand joint's (g_mw_super[43]): in regular Sonic's fist the handle lies a little nearer to the
 * wrist than in the armour's glove; before the countdown it floats round him instead, turning, as Shadow's gear does in his intro
 * (user, 2026-12-27). He keeps his own intro. */
static int sword_floats(uint32_t racer) { return excalibur_look(racer) == 1 && !shoes_race_started() && !shoes_countdown_active(); }
static void sword_place(uint32_t racer) {
    Mtx ib, inv, at = {{1, 0, 0, 0.046f}, {0, 1, 0, -0.014f}, {0, 0, 1, 0}}, t;
    m_load(ib, g_nodes.node_ea[43] + 0x30u);
    if (!m_inv(inv, ib)) return;
    if (!sword_floats(racer)) {  /* joint * bind * shift * bind^-1 */
        m_mul(t, g_mw[43], ib); m_mul(t, t, at); m_mul(g_mw_super[43], t, inv);
        return;
    }
    const float s = (float)(ld32(STEP_COUNTER) % 36000u) / 60.0f, a = s * 2.5f, roll = s * 3.1f;
    const float ring[3] = {0.98f * sinf(a), 0.66f + 0.13f * sinf(1.7f * s), 0.98f * cosf(a)};
    float z[3] = {0.80f * cosf(a), 0.60f, -0.80f * sinf(a)}, x[3] = {sinf(a), 0, cosf(a)}, y[3];  /* the point ahead on its way and up */
    y[0] = z[1] * x[2] - z[2] * x[1]; y[1] = z[2] * x[0] - z[0] * x[2]; y[2] = z[0] * x[1] - z[1] * x[0];
    static const float mid[3] = {-0.581f, 0.707f, 0.56f};  /* the middle of the sword as it is modelled */
    Mtx m;
    for (int r = 0; r < 3; r++) {
        const float xr = x[r] * cosf(roll) + y[r] * sinf(roll), yr = y[r] * cosf(roll) - x[r] * sinf(roll);
        m[r][0] = xr; m[r][1] = yr; m[r][2] = z[r];
        m[r][3] = ring[r] - (xr * mid[0] + yr * mid[1] + z[r] * mid[2]);
    }
    m_mul(t, g_base, m); m_mul(g_mw_super[43], t, inv);
}
/* The ground's upward direction among his joints: the game leans the whole racer in a turn (stand_steady above), so his own upright is
 * not the ground's. */
static void ground_up(uint32_t racer, float up[3]) {
    for (int c = 0; c < 3; c++) {
        up[c] = 0;
        for (uint32_t r = 0; r < 3; r++) up[c] += ldf32(racer + 0xC4u + 16u * r + 4u * (uint32_t)c) * ldf32(racer + 0x404u + 16u * r);
    }
    if (rr_len3(up) > 0.5f) rr_norm3(up);
    else { up[0] = up[2] = 0; up[1] = 1.0f; }
}
/* b: a direction, raised until it is at least `low` along up */
static void blade_above(float b[3], const float up[3], float low) {
    float flat[3];
    const float y = rr_dot(b, up);
    if (y >= low) return;
    for (int r = 0; r < 3; r++) flat[r] = b[r] - y * up[r];
    if (!(rr_len3(flat) > 1e-3f)) return;
    rr_norm3(flat);
    const float to = sqrtf(1.0f - low * low);
    for (int r = 0; r < 3; r++) b[r] = flat[r] * to + up[r] * low;
}
/* Excalibur Sonic boosting: the sword stays level with the ground in a turn too (user, 2026-12-27: it dipped and cut into it) */
static void sword_level(int ri, uint32_t racer) {
    const float w = rr_emerald_boost(ri);
    if (w <= 0.0f) return;
    Mtx ib, hand, turn = {{0}};
    float up[3], cur[3], to[3], q[4];
    m_load(ib, g_nodes.node_ea[43] + 0x30u);
    m_mul(hand, g_mw[43], ib);
    for (int r = 0; r < 3; r++) cur[r] = hand[r][2];
    rr_norm3(cur);
    memcpy(to, cur, sizeof to);
    ground_up(racer, up);
    blade_above(to, up, 0.05f);
    for (int r = 0; r < 3; r++) to[r] = cur[r] + (to[r] - cur[r]) * w;
    rr_norm3(to);
    rr_q_from_to(q, cur, to);
    for (int c = 0; c < 3; c++) {
        float e[3] = {c == 0, c == 1, c == 2}, o[3];
        rr_q_rotate(o, q, e);
        for (int r = 0; r < 3; r++) turn[r][c] = o[r];
    }
    for (int r = 0; r < 3; r++) turn[r][3] = g_mw[43][r][3] - (turn[r][0] * g_mw[43][0][3] + turn[r][1] * g_mw[43][1][3] + turn[r][2] * g_mw[43][2][3]);
    for (int i = 43; i <= 49; i++) { Mtx t; m_mul(t, turn, g_mw[i]); memcpy(g_mw[i], t, sizeof t); }
}
/* The hands round the handle. The armour's gloves are modelled open: their fingers hang on two spare joints a side (34 / 44 the knuckles,
 * 35 / 45 the next ones; tools/super_flight/excalibur.py) and close here: the right hand always, the left when its palm is on the handle
 * (user, 2026-12-27: "make sure hands grasp the sword"). Regular Sonic's left hand shows its fist then (one_hand_each). */
static float g_two_hands[8];
static void turn_z(Mtx o, const float at[3], float angle) {  /* a turn about the z axis through a point */
    const float c = cosf(angle), s = sinf(angle);
    const Mtx m = {{c, -s, 0, at[0] - c * at[0] + s * at[1]}, {s, c, 0, at[1] - s * at[0] - c * at[1]}, {0, 0, 1, 0}};
    memcpy(o, m, sizeof m);
}
static void hands_close(int ri) {
    Mtx ib, joint, sword, palm;
    if (ri < 0 || ri >= 8) return;
    m_load(ib, g_nodes.node_ea[43] + 0x30u);
    m_mul(sword, g_mw_super[43], ib);
    for (int side = 0; side < 2; side++) {  /* 0 left, 1 right */
        const int wrist = side ? 43 : 33, knuckle = side ? 44 : 34;
        const float out = side ? -1.0f : 1.0f;
        m_load(ib, g_nodes.node_ea[wrist] + 0x30u);
        if (!m_inv(joint, ib)) return;
        m_mul(palm, g_mw[wrist], ib);
        float w = 1.0f;
        if (!side) {
            const float p[3] = {joint[0][3] + 0.090f, joint[1][3] - 0.032f, joint[2][3]}, h[3] = {-0.581f, 0.707f, 0.0f};
            float to[3], z[3], along = 0, off = 0;
            for (int r = 0; r < 3; r++) {
                to[r] = palm[r][0] * p[0] + palm[r][1] * p[1] + palm[r][2] * p[2] + palm[r][3] - (sword[r][0] * h[0] + sword[r][1] * h[1] + sword[r][3]);
                z[r] = sword[r][2];
            }
            rr_norm3(z);
            along = rr_dot(to, z);
            for (int r = 0; r < 3; r++) { const float d = to[r] - along * z[r]; off += d * d; }
            off = sqrtf(off);
            w = along > 0.15f || along < -0.40f ? 0.0f : fminf(1.0f, fmaxf(0.0f, 1.0f - (off - 0.07f) / 0.06f));
            g_two_hands[ri] = w;
        }
        const float first[3] = {joint[0][3] + out * 0.134f, joint[1][3] + 0.012f, 0}, second[3] = {joint[0][3] + out * 0.201f, joint[1][3] + 0.012f, 0};
        Mtx a, b, two, inv, t;
        turn_z(a, first, -out * 1.25f * w);
        turn_z(b, second, -out * 1.65f * w);
        m_mul(two, a, b);
        for (int k = 0; k < 2; k++) {
            m_load(ib, g_nodes.node_ea[knuckle + k] + 0x30u);
            if (!m_inv(inv, ib)) continue;
            m_mul(t, palm, k ? two : a);
            m_mul(g_mw_super[knuckle + k], t, inv);
        }
    }
}
static void sword_hold(int ri, uint32_t racer) {
    static struct { uint32_t step; float arm, limb, fast, rail, boost; float blade[3], back[3]; int set; } h[8];
    if (ri < 0 || ri >= 8) return;
    Mtx ib, chest, hand;
    m_load(ib, g_nodes.node_ea[8] + 0x30u); m_mul(chest, g_mw[8], ib);
    const uint32_t step = ld32(STEP_COUNTER), state = ld8(racer + 0x1034u), dt = step - h[ri].step;
    const float kmh = fabsf(ldf32(racer + 0xAACu)) * 216.0f;
    const int gold = excalibur_look(racer) == 2 && rr_emerald_age(racer) >= EMERALD_GOLD;  /* his flight has the sword; only on a rail is it held here */
    const int riding = !gold && ((state >= 5 && state <= 7) || shoes_countdown_active());
    if (dt) {
        const float k = dt > 30u ? 1.0f : 0.12f;
        h[ri].arm += ((riding ? 1.0f : 0.0f) - h[ri].arm) * k;
        h[ri].limb += ((!gold && state >= 5 && state <= 7 ? 1.0f : 0.0f) - h[ri].limb) * k;  /* the start stance keeps its own arm */
        h[ri].boost += ((!gold && state == 5 && (ld32(racer + 0xA28u) & 0x400u) ? 1.0f : 0.0f) - h[ri].boost) * k;
        h[ri].rail += ((state == 0x12u ? 1.0f : 0.0f) - h[ri].rail) * k;  /* grinding */
        h[ri].fast += ((isfinite(kmh) ? fminf(1.0f, kmh / 90.0f) : 0.0f) - h[ri].fast) * k;
        if (dt > 30u) h[ri].set = 0;
    }
    /* running: the arm down and back; in a boost he lies flat, and it trails straight behind him with the sword in its line (user,
     * 2026-12-27: "back to an awkward angle while boosting") */
    const float bo = h[ri].boost, upper[3] = {-0.47f - 0.13f * bo, -0.73f - 0.02f * bo, -0.50f + 0.42f * bo}, fore[3] = {-0.50f + 0.12f * bo, -0.82f - 0.08f * bo, -0.25f + 0.21f * bo};
    const float slash = rr_slash_weight(ri);  /* in his attack the clip has the arm and the blade */
    sword_limb(chest, 41, 42, upper, (0.78f + 0.17f * bo) * h[ri].limb * (1.0f - slash));
    sword_limb(chest, 42, 43, fore, (0.78f + 0.17f * bo) * h[ri].limb * (1.0f - slash));
    m_load(ib, g_nodes.node_ea[43] + 0x30u); m_mul(hand, g_mw[43], ib);
    /* Where the blade (+z of the hand at rest) would like to go: out to his side, back at speed, a little ahead when he stands. A
     * straight wrist holds it square to the forearm; it leans towards that wish as far as a wrist can (user, 2026-12-27: "hand
     * angle looks awkward"). In tricks the hand is the game's. */
    const float f = h[ri].fast, a = h[ri].arm;
    float blade[3] = {-0.80f + 0.06f * f, -0.40f + 0.08f * f, 0.44f - 1.00f * f}, B[3], K[3], now[3], F[3];
    for (int r = 0; r < 3; r++) { now[r] = hand[r][2]; F[r] = g_mw[43][r][3] - g_mw[42][r][3]; }
    rr_norm3(now);
    rr_norm3(blade);
    rr_norm3(F);
    static const float raised[3] = {-0.22f, 0.62f, 0.75f};  /* on a rail: diagonally up and forward (user, 2026-12-27) */
    const float rail = h[ri].rail;
    static const float trailing[3] = {-0.42f, -0.02f, -0.90f};
    for (int r = 0; r < 3; r++) { blade[r] += (trailing[r] - blade[r]) * bo; blade[r] += (raised[r] - blade[r]) * rail; }
    for (int r = 0; r < 3; r++) B[r] = g_base[r][0] * blade[0] + g_base[r][1] * blade[1] + g_base[r][2] * blade[2];
    rr_norm3(B);
    {
        const float along = rr_dot(B, F), bend = 0.53f + 0.34f * rail + 0.30f * bo * (1.0f - rail);
        float sq[3];
        for (int r = 0; r < 3; r++) sq[r] = B[r] - along * F[r];
        if (rr_len3(sq) > 0.05f) {
            rr_norm3(sq);
            const float lean = along > bend ? bend : along < -bend ? -bend : along, up = sqrtf(1.0f - lean * lean);
            for (int r = 0; r < 3; r++) B[r] = sq[r] * up + F[r] * lean;
        }
    }
    const float own = 1.0f - fmaxf(a, rail) * (1.0f - slash);  /* how much the clip's or the game's hand decides */
    for (int r = 0; r < 3; r++) B[r] += (now[r] - B[r]) * own;
    rr_norm3(B);
    /* the back of the hand: the fingers go on along the forearm */
    float X0[3];
    for (int r = 0; r < 3; r++) X0[r] = -F[r];
    K[0] = B[1] * X0[2] - B[2] * X0[1]; K[1] = B[2] * X0[0] - B[0] * X0[2]; K[2] = B[0] * X0[1] - B[1] * X0[0];  /* y = z cross x */
    rr_norm3(K);
    for (int r = 0; r < 3; r++) K[r] += (hand[r][1] - K[r]) * own;
    /* the lag, kept in his upright frame so that the course's turns do not count */
    float lb[3], lk[3];
    for (int c = 0; c < 3; c++) { lb[c] = g_base[0][c] * B[0] + g_base[1][c] * B[1] + g_base[2][c] * B[2]; lk[c] = g_base[0][c] * K[0] + g_base[1][c] * K[1] + g_base[2][c] * K[2]; }
    const float quick = 0.35f + 0.65f * own;
    if (!h[ri].set) { memcpy(h[ri].blade, lb, sizeof lb); memcpy(h[ri].back, lk, sizeof lk); h[ri].set = 1; }
    else if (dt) for (int c = 0; c < 3; c++) { h[ri].blade[c] += (lb[c] - h[ri].blade[c]) * quick; h[ri].back[c] += (lk[c] - h[ri].back[c]) * quick; }
    h[ri].step = step;
    memcpy(lb, h[ri].blade, sizeof lb);
    rr_norm3(lb);
    for (int r = 0; r < 3; r++) { B[r] = g_base[r][0] * lb[0] + g_base[r][1] * lb[1] + g_base[r][2] * lb[2]; K[r] = g_base[r][0] * h[ri].back[0] + g_base[r][1] * h[ri].back[1] + g_base[r][2] * h[ri].back[2]; }
    if (riding && slash < 0.3f) {  /* the point off the ground: his soles are at the base's height */
        float up[3], high = 0;
        ground_up(racer, up);
        for (int r = 0; r < 3; r++) high += (g_mw[43][r][3] - g_base[r][3]) * up[r];
        const float low = (0.07f - high) / 1.35f;
        if (low < 0.5f) blade_above(B, up, low);
    }
    rr_norm3(B);
    float d = rr_dot(K, B), S[3];
    for (int r = 0; r < 3; r++) K[r] -= d * B[r];
    if (!(rr_len3(K) > 0.05f)) return;
    rr_norm3(K);
    S[0] = K[1] * B[2] - K[2] * B[1]; S[1] = K[2] * B[0] - K[0] * B[2]; S[2] = K[0] * B[1] - K[1] * B[0];  /* x = y cross z */
    Mtx to = {{0}}, inv, turn;
    for (int r = 0; r < 3; r++) { to[r][0] = S[r]; to[r][1] = K[r]; to[r][2] = B[r]; hand[r][3] = 0; }
    if (!m_inv(inv, hand)) return;
    m_mul(turn, to, inv);
    for (int r = 0; r < 3; r++) turn[r][3] = g_mw[43][r][3] - (turn[r][0] * g_mw[43][0][3] + turn[r][1] * g_mw[43][1][3] + turn[r][2] * g_mw[43][2][3]);
    for (int i = 43; i <= 49; i++) { Mtx t; m_mul(t, turn, g_mw[i]); memcpy(g_mw[i], t, sizeof t); }
}
/* Where the added bike is this draw: as his riding clips have it, or in the place of the bike it was copied from, or between. Where the
 * game's own motion has a hand on the copied bike's grip or a foot on its peg, the arm or the leg is bent anew to ours. */
static Mtx g_bike_at[8];
static void turned(int from, int to, const float at[3], const Mtx r, const float move[3]) {
    for (int i = from; i <= to; i++) {
        Mtx o;
        for (int a = 0; a < 3; a++) {
            for (int c = 0; c < 3; c++) o[a][c] = r[a][0] * g_mw[i][0][c] + r[a][1] * g_mw[i][1][c] + r[a][2] * g_mw[i][2][c];
            o[a][3] = at[a] + move[a];
            for (int c = 0; c < 3; c++) o[a][3] += r[a][c] * (g_mw[i][c][3] - at[c]);
        }
        memcpy(g_mw[i], o, sizeof o);
    }
}
static void between(Mtx r, const float a[3], const float b[3]) {  /* the shortest turn from a to b, along the same lengths */
    float x[3] = {a[0], a[1], a[2]}, y[3] = {b[0], b[1], b[2]}, q[4];
    static const float t0[3] = {0, 0, 0}, one[3] = {1, 1, 1};
    rr_norm3(x); rr_norm3(y);
    rr_q_from_to(q, x, y);
    m_trs(r, t0, q, one);
}
static void reach(int top, int end, const float want[3]) {  /* joints top, top + 1, top + 2 (with everything to `end`): the third to `want` */
    float s[3], e[3], h[3], d[3], u[3], p[3], el[3], no[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) { s[k] = g_mw[top][k][3]; e[k] = g_mw[top + 1][k][3]; h[k] = g_mw[top + 2][k][3]; d[k] = want[k] - s[k]; p[k] = e[k] - s[k]; el[k] = h[k] - e[k]; }
    const float l1 = rr_len3(p), l2 = rr_len3(el), l = fminf(rr_len3(d), 0.998f * (l1 + l2));
    if (!(l > 0.02f) || !(l1 > 0.01f) || !(l2 > 0.01f)) return;
    memcpy(u, d, sizeof u);
    rr_norm3(u);
    const float x = (l1 * l1 - l2 * l2 + l * l) / (2.0f * l), y = sqrtf(fmaxf(0.0f, l1 * l1 - x * x)), al = rr_dot(p, u);
    for (int k = 0; k < 3; k++) p[k] -= al * u[k];
    if (!(rr_len3(p) > 1e-4f)) return;
    rr_norm3(p);
    float to[3], was[3];
    Mtx r;
    for (int k = 0; k < 3; k++) { to[k] = x * u[k] + y * p[k]; was[k] = e[k] - s[k]; }
    between(r, was, to);
    turned(top, end, s, r, no);
    for (int k = 0; k < 3; k++) { e[k] = g_mw[top + 1][k][3]; was[k] = g_mw[top + 2][k][3] - e[k]; to[k] = s[k] + l * u[k] - e[k]; }
    between(r, was, to);
    turned(top + 1, end, e, r, no);
}
static float ease01(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
#define BIKE_WALK bike_walk()
static float k_bike_seat[3] = {0.05f, 0.56f, -0.36f};          /* his wrist over the saddle, against gear.glb */
static float bike_walk(void) {                                 /* SR_BIKEWALK=<z>,<seat x>,<y>,<z> (tests) */
    static float v = 9.0f;
    if (v > 8.0f) { const char* e = getenv("SR_BIKEWALK"); v = -0.13f; if (e) sscanf(e, "%f,%f,%f,%f", &v, k_bike_seat, k_bike_seat + 1, k_bike_seat + 2); }
    return v;
}
/* Tails' two tails in a machine's seat (user, 2026-12-30: they went out through the hull). As the machine's own game has them, measured from its
 * clips: straight down and a little ahead, through the seat, so they are in the hollow hull and nobody sees them. The ones here are longer and
 * thicker: made smaller. `frame` is the seat's. Nodes 54-56 and 57-59 (on every other rider: quills). */
static void tails_in_hull(uint32_t racer, const Mtx frame) {
    if (ld8(racer + 0xBAu) != 1u) return;
    for (int side = 0; side < 2; side++) {
        const int root = side ? 57 : 54;
        Mtx ib, bind[3], f, g, x;
        float along[3], q[4], at[3], n[3];
        const float down[3] = {side ? -0.16f : 0.16f, -0.86f, 0.48f}, small = 0.62f;
        int ok = 1;
        for (int i = 0; i < 3; i++) { m_load(ib, g_nodes.node_ea[root + i] + 0x30u); ok = ok && m_inv(bind[i], ib); }
        if (!ok) return;
        for (int r = 0; r < 3; r++) { along[r] = bind[2][r][3] - bind[0][r][3]; n[r] = down[r]; at[r] = g_mw[4][r][3]; }
        if (!(rr_len3(along) > 0.05f)) return;
        rr_norm3(along); rr_norm3(n);
        rr_q_from_to(q, along, n);
        const float none[3] = {0, 0, 0}, scale[3] = {small, small, small};
        m_trs(x, none, q, scale);
        memcpy(f, frame, sizeof f);
        for (int r = 0; r < 3; r++) f[r][3] = 0;
        m_mul(g, f, x);
        for (int r = 0; r < 3; r++) g[r][3] = at[r] - (g[r][0] * bind[0][0][3] + g[r][1] * bind[0][1][3] + g[r][2] * bind[0][2][3]);
        for (int i = 0; i < 3; i++) m_mul(g_mw[root + i], g, bind[i]);
    }
}
/* A machine with a seat (Tails' Cyclone, mech_pose.h): it stands on the racer's own place, or, in tricks and on rails, where the game's motion has
 * the copied bike, and carries him: his pose was made for the seat as it is while it drives. */
static void mech_build(int ri, uint32_t racer, const BikeFit* fit, BikeLook* k, int card) {
    static struct { float air; uint32_t step; } was[8];
    static const float one[3] = {1, 1, 1}, zero[3] = {0, 0, 0}, z[3] = {0, 0, 1}, y[3] = {0, 1, 0};
    Mtx game, inv, to, d, seat, m;
    memcpy(game, g_gw[2], sizeof game);
    for (int r = 0; r < 3; r++) game[r][3] -= game[r][0] * fit->rest[0] + game[r][1] * fit->rest[1] + game[r][2] * fit->rest[2];
    if (card) {                                             /* Player Entry: smaller, on its wheels; the game's sitting pose goes into the seat */
        const float size = 0.60f, *h = fit->hips;
        memset(&k->mech, 0, sizeof k->mech);
        k->mech.fold = 1.0f;
        mech_pose(fit->mech, &k->mech, k->part);
        if (!m_inv(inv, game)) return;
        float at[3];
        for (int r = 0; r < 3; r++) at[r] = inv[r][0] * g_mw[4][0][3] + inv[r][1] * g_mw[4][1][3] + inv[r][2] * g_mw[4][2][3] + inv[r][3];
        for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) d[r][c] = r == c ? size : c == 3 ? size * (h[r] - at[r]) : 0.0f;
        m_mul(m, game, d);
        m_mul(to, m, inv);
        for (int i = 3; i < g_nodes.n; i++) { m_mul(m, to, g_mw[i]); memcpy(g_mw[i], m, sizeof m); }
        for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) g_bike_at[ri][r][c] = size * game[r][c]; g_bike_at[ri][r][3] = game[r][3]; }
        tails_in_hull(racer, game);
        return;
    }
    const uint32_t state = ld8(racer + 0x1034u), step = ld32(STEP_COUNTER), dt = step - was[ri].step;
    const float want = (state >= 8u && state <= 13u) || (state >= 17u && state <= 24u && state != 19u) ? 1.0f : 0.0f;  /* 19, off a flight ramp: level, the copied bike's own pose there has its nose up (user, 2026-12-30) */
    was[ri].air = dt > 30u ? want : was[ri].air + fmaxf(-0.09f * (float)dt, fminf(0.09f * (float)dt, want - was[ri].air));
    was[ri].step = step;
    memcpy(to, g_base, sizeof to);
    if (was[ri].air > 0.0f) {
        float a[4], b[4], t[3];
        const float w = ease01(was[ri].air);
        quat_of(g_base, a); quat_of(game, b); rr_q_norm(a); rr_q_norm(b);
        rr_q_slerp(a, a, b, w); rr_q_norm(a);
        for (int r = 0; r < 3; r++) t[r] = g_base[r][3] + (game[r][3] - g_base[r][3]) * w;
        m_trs(to, t, a, one);
    }
    float qy[4], qz[4], qx[4], q[4], p[4];                 /* into the bend and its tail out; a boost lifts its nose */
    static const float x[3] = {1, 0, 0};
    rr_q_axis(qy, y, k->trail); rr_q_axis(qz, z, k->lean); rr_q_axis(qx, x, -k->rear_up);
    rr_q_mul(p, qy, qz); rr_q_mul(q, p, qx);
    m_trs(d, zero, q, one);
    m_mul(m, to, d);
    memcpy(to, m, sizeof to);
    if (!m_inv(inv, g_base)) return;
    memcpy(seat, k->part[MECH_SEAT], sizeof seat);
    m_mul(d, to, seat);
    m_mul(m, d, inv);
    for (int i = 3; i < g_nodes.n; i++) { Mtx o; m_mul(o, m, g_mw[i]); memcpy(g_mw[i], o, sizeof o); }
    m_mul(m, to, seat);
    tails_in_hull(racer, m);
    memcpy(g_bike_at[ri], to, sizeof to);
}
static void bike_build(int ri, uint32_t racer, int card) {
    const BikeLook* k = &g_bike_look[ri];
    const BikeFit* fit = bike_fit(racer);
    if (fit && fit->mech && g_nodes.n == SKATE_NODES) { mech_build(ri, racer, fit, &g_bike_look[ri], card); return; }
    static struct { float up, hold, beside; uint32_t step; int line; } ride[8];
    static const float one[3] = {1, 1, 1};
    Mtx ib, game, inv, m, at;
    if (!fit || g_nodes.n != SKATE_NODES) return;
    /* the motion moves the gear's joint of the copied bike's own file: his place against that one's rest */
    memcpy(game, g_gw[2], sizeof game);
    for (int r = 0; r < 3; r++) game[r][3] -= game[r][0] * fit->rest[0] + game[r][1] * fit->rest[1] + game[r][2] * fit->rest[2];
    {   /* SR_BIKELOG=1 (research): his wrists, hips and ankles against the copied bike's place, in the game's own motion */
        static int lg = -1;
        static uint32_t last;
        if (lg < 0) lg = getenv("SR_BIKELOG") != NULL;
        Mtx gi;
        if (lg && ri == 0 && ld32(STEP_COUNTER) - last >= 5u && m_inv(gi, game)) {
            static const int j[] = {33, 43, 4, 62, 67};
            float p[5][3];
            last = ld32(STEP_COUNTER);
            for (int i = 0; i < 5; i++) for (int r = 0; r < 3; r++) p[i][r] = gi[r][0] * g_gw[j[i]][0][3] + gi[r][1] * g_gw[j[i]][1][3] + gi[r][2] * g_gw[j[i]][2][3] + gi[r][3];
            Mtx hl, hr;
            m_mul(hl, gi, g_gw[33]); m_mul(hr, gi, g_gw[43]);
            rt_log("[bikelog] state %u w %.2f wrists %.3f %.3f %.3f | %.3f %.3f %.3f hips %.3f %.3f %.3f ankles %.3f %.3f %.3f | %.3f %.3f %.3f hand x %.2f %.2f %.2f | %.2f %.2f %.2f", ld8(racer + 0x1034u), k->w,
                   p[0][0], p[0][1], p[0][2], p[1][0], p[1][1], p[1][2], p[2][0], p[2][1], p[2][2], p[3][0], p[3][1], p[3][2], p[4][0], p[4][1], p[4][2], hl[0][0], hl[1][0], hl[2][0], hr[0][0], hr[1][0], hr[2][0]);
        }
    }
    /* his hands and feet in the game's motion, against the copied bike */
    float on[4] = {0, 0, 0, 0}, hips = 0;
    const int whole = m_inv(inv, game);
    if (whole) for (int r = 0; r < 3; r++) hips += inv[0][r] * g_gw[4][r][3];
    if (whole) hips += inv[0][3];                            /* how far beside the bike he is: 0.35 as he pushes it, 0 in the saddle */
    if (whole) for (int i = 0; i < 4; i++) {
        static const int joint[4] = {33, 43, 62, 67};
        static const float peg[3] = {0.150f, 0.245f, 0.090f};
        const float side = i & 1 ? -1.0f : 1.0f, *rest = i < 2 ? fit->held : peg, tight = i < 2 ? 0.09f : 0.08f;
        float d = 0;
        for (int r = 0; r < 3; r++) {
            const float v = inv[r][0] * g_gw[joint[i]][0][3] + inv[r][1] * g_gw[joint[i]][1][3] + inv[r][2] * g_gw[joint[i]][2][3] + inv[r][3] - (r ? 1.0f : side) * rest[r];
            d += v * v;
        }
        on[i] = 1.0f - ease01((sqrtf(d) - tight) / 0.10f);
    }
    for (int r = 0; r < 3; r++) game[r][3] += game[r][0] * fit->native[0] + game[r][1] * fit->native[1] + game[r][2] * fit->native[2];
    /* our seat is higher: in the air and on a rail he is lifted onto it */
    const uint32_t state = ld8(racer + 0x1034u), step = ld32(STEP_COUNTER), dt = step - ride[ri].step;
    const float want = card || (state >= 6u && state <= 13u) || (state >= 18u && state != 25u) ? 1.0f : 0.0f;  /* 25: out of air, he runs beside it on the road */
    ride[ri].up = card || dt > 30u ? want : ride[ri].up + fmaxf(-0.12f * (float)dt, fminf(0.12f * (float)dt, want - ride[ri].up));
    /* on foot he pushes it, one hand on the bar, the other on the seat, as the game has it on the copied bike. Our bars reach much further back:
     * he walks that much further back too (user, 2026-12-30: his arms were misplaced, both hands were pulled to the bars) */
    /* before the countdown he performs beside the bike: his hands are the motion's own there, only where they touch it they are on it (user, 2026-12-31) */
    const int line = shoes_countdown_active() || shoes_race_started(), cut = line != ride[ri].line;   /* the picture cuts from the one to the other */
    ride[ri].line = line;
    const float next_to = !card && whole && line && (state == 1u || state == 25u) ? ease01((fabsf(hips) - 0.12f) / 0.14f) : 0.0f, near_side = hips < 0 ? -1.0f : 1.0f;
    ride[ri].beside = card || cut || dt > 30u ? next_to : ride[ri].beside + fmaxf(-0.12f * (float)dt, fminf(0.12f * (float)dt, next_to - ride[ri].beside));
    ride[ri].step = step;
    const float walk = BIKE_WALK * ride[ri].beside;
    if (walk != 0.0f) for (int i = 3; i < g_nodes.n; i++) for (int r = 0; r < 3; r++) g_mw[i][r][3] += game[r][2] * walk;
    const float lift = fit->lift * ride[ri].up * (1.0f - k->w);
    if (lift > 0.0f) for (int i = 3; i < g_nodes.n; i++) for (int r = 0; r < 3; r++) g_mw[i][r][3] += game[r][1] * lift;
    if (k->w > 0.0f && m_inv(inv, g_base)) {
        float q[4], t[3];
        m_mul(m, inv, game);  /* against the racer's own place */
        quat_of(m, q);
        rr_q_norm(q);
        rr_q_slerp(q, q, k->row + 68, k->w);
        rr_q_norm(q);
        for (int r = 0; r < 3; r++) t[r] = m[r][3] + (k->row[65 + r] - m[r][3]) * k->w;
        m_trs(at, t, q, one);
        m_mul(game, g_base, at);
    }
    if (fabsf(k->lean) + fabsf(k->trail) > 0.001f) {  /* a bend: about the line the tyres stand on, and about the rear wheel, which trails (bike_gear.c) */
        static const float zero[3] = {0, 0, 0}, y[3] = {0, 1, 0}, z[3] = {0, 0, 1};
        float foot[3], to[3], qy[4], qz[4], q[4], level[4];
        for (int a = 0; a < 3; a++) foot[a] = game[a][0] * fit->rear[0] + game[a][1] * (fit->rear[1] - 0.262f) + game[a][2] * fit->rear[2] + game[a][3];
        rr_q_axis(qy, y, k->trail);
        rr_q_rotate(to, qy, foot);
        to[1] += 0.055f * fabsf(k->lean) / 0.5f;  /* the tyres are round */
        rr_q_axis(qy, y, k->turn);
        rr_q_axis(qz, z, k->lean);
        rr_q_mul(q, qy, qz);
        Mtx r, g2;
        m_trs(r, zero, q, one);
        turned(3, g_nodes.n - 1, foot, r, zero);
        for (int i = 3; i < g_nodes.n; i++) for (int a = 0; a < 3; a++) g_mw[i][a][3] += to[a] - foot[a];
        for (int a = 0; a < 3; a++) game[a][3] -= foot[a];
        m_mul(g2, r, game);
        memcpy(game, g2, sizeof game);
        for (int a = 0; a < 3; a++) game[a][3] += to[a];
        for (int a = 0; a < 3; a++) foot[a] = g_mw[9][a][3];
        rr_q_axis(level, z, -0.55f * k->lean);    /* his head stays with the horizon */
        m_trs(r, zero, level, one);
        turned(9, 29, foot, r, zero);
    }
    if (k->rear_up > 0.001f) {  /* the bike and he with it, about the place its rear wheel stands on, so a lean stays a lean */
        float up[3], back[3], at0[3], qt[4];
        const float ground[3] = {fit->rear[0], fit->rear[1] - 0.262f, fit->rear[2]}, stay[3] = {0, 0, 0};
        Mtx r, g2;
        for (int a = 0; a < 3; a++) { up[a] = game[a][0]; at0[a] = game[a][0] * ground[0] + game[a][1] * ground[1] + game[a][2] * ground[2] + game[a][3]; }
        rr_norm3(up);
        rr_q_axis(qt, up, k->rear_up);  /* the front up (the world is mirrored) */
        m_trs(r, stay, qt, one);
        turned(3, g_nodes.n - 1, at0, r, stay);
        for (int a = 0; a < 3; a++) game[a][3] -= at0[a];
        m_mul(g2, r, game);
        memcpy(game, g2, sizeof game);
        for (int a = 0; a < 3; a++) { game[a][3] += at0[a]; back[a] = g_mw[9][a][3]; }
        rr_q_axis(qt, up, -0.6f * k->rear_up);  /* he keeps his eyes on the road */
        m_trs(r, stay, qt, one);
        turned(9, 29, back, r, stay);
    }
    const int grip = (state == 1u && line && next_to < 0.5f) || (state >= 5u && state <= 7u);  /* riding and in a plain jump he never lets go */
    ride[ri].hold = card ? 0.0f : cut || dt > 30u ? (float)grip : ride[ri].hold + fmaxf(-0.15f * (float)dt, fminf(0.15f * (float)dt, (float)grip - ride[ri].hold));
    float hold[2][3], bar[4];
    rr_q_axis(bar, fit->fork + 3, k->steer);
    for (int i = 0; i < 2; i++) {  /* the grips turn with the handlebar */
        float v[3];
        for (int r = 0; r < 3; r++) v[r] = (r || !i ? 1.0f : -1.0f) * fit->hold[r] - fit->fork[r];
        rr_q_rotate(hold[i], bar, v);
        for (int r = 0; r < 3; r++) hold[i][r] += fit->fork[r];
    }
    memcpy(g_bike_at[ri], game, sizeof game);
    float clip_off[2] = {0, 0};
    for (int i = 0; i < 2; i++) {
        for (int r = 0; r < 3; r++) { const float v = game[r][0] * hold[i][0] + game[r][1] * hold[i][1] + game[r][2] * hold[i][2] + game[r][3] - g_mw[i ? 43 : 33][r][3]; clip_off[i] += v * v; }
        clip_off[i] = sqrtf(clip_off[i]);
    }
    /* on our grips and pegs: all the way while the clips have him (they are made so), else as the game's motion holds the copied bike */
    for (int i = 0; i < 4; i++) {
        const int top = i == 0 ? 31 : i == 1 ? 41 : i == 2 ? 60 : 65, end = i == 0 ? 39 : i == 1 ? 49 : i == 2 ? 64 : 69;
        const float side = i & 1 ? -1.0f : 1.0f;
        float w = i < 2 ? fmaxf(ride[ri].hold, on[i] * (1.0f - k->w)) : on[i] * (1.0f - k->w);
        const float seat[3] = {near_side * k_bike_seat[0], k_bike_seat[1], k_bike_seat[2]};
        const int far_hand = i < 2 && ride[ri].beside > 0.01f && (i == 0) == (near_side < 0);   /* the one on the seat */
        const float near_bar[3] = {hold[i & 1][0], hold[i & 1][1] + 0.04f * ride[ri].beside, hold[i & 1][2] + 0.06f * ride[ri].beside};  /* from the side his fist closes that much shorter */
        const float *p = far_hand ? seat : i < 2 ? near_bar : fit->foot, sx = i < 2 ? 1.0f : side;
        if (i < 2 && ride[ri].beside > 0.01f) w = fmaxf(ride[ri].beside, far_hand ? 0.0f : w);
        if (w <= 0.01f) continue;
        float to[3], now[3];
        for (int r = 0; r < 3; r++) {
            now[r] = g_mw[top + 2][r][3];
            to[r] = now[r] + (game[r][0] * sx * p[0] + game[r][1] * p[1] + game[r][2] * p[2] + game[r][3] - now[r]) * w;
        }
        reach(top, end, to);
        if (i >= 2 || far_hand) continue;
        /* the hand turned round the grip: from its rest by fit->turn, mirrored on the right */
        const float none[3] = {0, 0, 0}, q[4] = {fit->turn[0], side * fit->turn[1], side * fit->turn[2], fit->turn[3]};
        Mtx hand, rest, r, back, half;
        float a[4], b[4], c[4];
        m_load(ib, g_nodes.node_ea[top + 2] + 0x30u);
        m_mul(hand, g_mw[top + 2], ib);                                    /* its turn from the rest, now */
        m_trs(r, none, q, one);
        m_mul(rest, game, r);
        quat_of(hand, a);
        quat_of(rest, b);
        rr_q_norm(a);
        rr_q_norm(b);
        rr_q_slerp(c, a, b, fmaxf(on[i], ride[ri].beside) * (1.0f - k->w));  /* (the clips turn his hands themselves) */
        rr_q_norm(c);
        m_trs(half, none, c, one);
        m_trs(r, none, a, one);
        if (!m_inv(back, r)) continue;
        m_mul(r, half, back);
        for (int n = 0; n < 3; n++) now[n] = g_mw[top + 2][n][3];
        turned(top + 2, end, now, r, none);
    }
    {   /* SR_BIKELOG=1: how far each hand is from its grip in the end */
        static int lg = -1;
        static uint32_t last;
        if (lg < 0) lg = getenv("SR_BIKELOG") != NULL;
        if (lg && ri == 0 && !card && ld32(STEP_COUNTER) - last >= 3u && m_inv(inv, game)) {
            float d[2] = {0, 0};
            last = ld32(STEP_COUNTER);
            for (int i = 0; i < 2; i++) {
                for (int r = 0; r < 3; r++) {
                    const float v = inv[r][0] * g_mw[i ? 43 : 33][0][3] + inv[r][1] * g_mw[i ? 43 : 33][1][3] + inv[r][2] * g_mw[i ? 43 : 33][2][3] + inv[r][3] - hold[i][r];
                    d[i] += v * v;
                }
                d[i] = sqrtf(d[i]);
            }
            rt_log("[bikehand] state %u flags %X w %.2f hands off by %.3f %.3f (holding %.2f %.2f) up %.2f nose %.2f | Y %.2f det %.2f steer %.2f clip off %.3f %.3f", state, ld32(racer + 0xA28u), k->w, d[0], d[1], on[0], on[1], k->rear_up, game[1][2], game[1][1], game[0][0] * (game[1][1] * game[2][2] - game[1][2] * game[2][1]) - game[0][1] * (game[1][0] * game[2][2] - game[1][2] * game[2][0]) + game[0][2] * (game[1][0] * game[2][1] - game[1][1] * game[2][0]), k->steer, clip_off[0], clip_off[1]);
        }
    }
}
static void build_pose(int ri) {
    int n = g_nodes.n;
    g_ball_now = 0;
    g_pose = g_game_pose;
    static RrSkel sk;
    sk.n = n;
    sk.racer = g_cap[ri].racer;
    sk.index = ri;
    sk.menu = 0;
    sk.signature = shoes_racer_on(sk.racer) ? shoes_signature(sk.racer, &g_nodes) : 0;
    const float* char_slots_shoes_rest(uint32_t racer);
    int shoes_like_sonic(uint32_t racer);
    const float* borrowed_rest = shoes_like_sonic(sk.racer) ? char_slots_shoes_rest(sk.racer) : NULL;
    for (int i = 0; i < n; i++) {
        Mtx ib;
        sk.flags[i] = g_nodes.flags[i];
        sk.pal[i] = g_nodes.pal[i];
        sk.parent[i] = g_nodes.parent[i];
        m_load(ib, g_nodes.node_ea[i] + 0x30u);
        if (borrowed_rest && i < RR_SKATE_NODES) memcpy(ib, borrowed_rest + 12 * i, sizeof ib);
        sk.has_rest[i] = m_inv(sk.rest[i], ib);
        memcpy(sk.game[i], g_gw[i], sizeof(Mtx));
    }
    if (super_shadow_racer(sk.racer) || shadow_shoes_racer(sk.racer)) {
        /* Shadow's Shoes are a skate gear: the game already plays his skate animations, so its own pose is used
         * as it is (as Sonic's Shoes do for ramp tricks). The baked copy of those animations (skate_pose) is for
         * Super Shadow on the Chaos Emerald; resampled, the tricks looked like a slideshow (user, 2026-12-10).
         * SR_SHADOW_BAKEDPOSE=1 = the baked copy again (comparison). */
        static int baked = -1;
        if (baked < 0) baked = getenv("SR_SHADOW_BAKEDPOSE") != NULL;
        /* Super Shadow: the same, once the game itself plays his skate motions (racer motion bank +0xBE = 1, the
         * skate gear's bank; set by game_mods.c super_shadow_skate_bank) */
        int own_pose = !baked && n == SKATE_NODES && skeleton_signature(&g_nodes) == SKATE_SIGNATURE &&
                       (shadow_shoes_racer(sk.racer) || (super_shadow_racer(sk.racer) && ld8(sk.racer + 0xBEu) == 1));
        int skates = own_pose ? 1 : skate_pose(&sk, n, &g_pose);
        const int look = shoes_look(sk.racer);
        /* the sprinter start at the countdown is Shadow's Shoes' own; Super Shadow keeps his (user, 2026-12-15) */
        if (skates && look) { air_pose(&sk, &g_pose); if (shadow_shoes_racer(sk.racer)) shadow_start_pose(&sk, &g_pose); }
        if (skates) {
            void rr_chaos_throw(const RrSkel* sk, RrPose* p);  /* rr_run.c: he throws the Chaos Spear */
            rr_chaos_throw(&sk, &g_pose);
            void rr_chaos_blast(const RrSkel* sk, RrPose* p);  /* and his Chaos Blast */
            rr_chaos_blast(&sk, &g_pose);
        }
        {   /* the start charge: Shadow's skate attack is a kick, so he gets the curled roll of his own body */
            int shoes_charge_ball(uint32_t racer);
            if (shadow_shoes_racer(sk.racer) && shoes_charge_ball(sk.racer)) rr_run_apply(&sk, &g_pose);
        }
        if (ri >= 0 && ri < RR_RACERS) air_fist_object[ri] = skates && look && air_fist_now ? g_cap[ri].obj : 0;
        if (super_shadow_racer(sk.racer) && !(skates && look)) rr_shadow_flight_apply(&sk, &g_pose);
        /* parts the game hides this frame (spare hand shapes, the small sphere) stay hidden on skates and in flight */
        if (skates)
            for (int i = 0; i < n; i++)
                if (fabsf(g_game_pose.s[i][0]) + fabsf(g_game_pose.s[i][1]) + fabsf(g_game_pose.s[i][2]) < 1e-4f &&
                    !(air_show[i] && look))
                    memset(g_pose.s[i], 0, sizeof g_pose.s[i]);
        if (skates && look && (ld32(sk.racer + 0xA28u) & 0x400u))
            memset(g_pose.s[70], 0, sizeof g_pose.s[70]);  /* the skate rig's auxiliary attack mesh */
        if (!skates && (shadow_board_hidden(sk.racer) || shadow_shoes_racer(sk.racer))) hide_shadow_board(&g_pose, n);
    } else if (bike_gear_on(sk.racer)) {
        void rr_bike_pose(const RrSkel* sk, RrPose* p, float* row, float w);
        const BikeLook* k = bike_look(sk.racer);
        if (k && ri >= 0 && ri < 8) { g_bike_look[ri] = *k; rr_bike_pose(&sk, &g_pose, g_bike_look[ri].row, k->w); }
        if (n > 70) memset(g_pose.s[70], 0, sizeof g_pose.s[70]);  /* his body is the skate gear's: its attack mesh is a white ball */
    } else if (super_sonic_flies(sk.racer)) {
        rr_super_flight_apply(&sk, &g_pose, air_stick(sk.racer));
    } else {
        /* Sonic's Shoes, a boost at Lv. 2 on the ground: the game's own animation for it, his spin ball, is shown as
         * it is (user, 2026-12-10: "use his default spinball animation that he does when boosting at level 2").
         * Level byte +0x102E: 1 = Lv. 2. SR_SONICANIM=noball: our boost run at every level (comparison). */
        static int noball = -1;
        if (noball < 0) { const char* e = getenv("SR_SONICANIM"); noball = e && !strcmp(e, "noball"); }
        int shoes_charge_ball(uint32_t racer);
        int shoes_like_sonic(uint32_t racer);
        /* (Sonic only: a character that borrows his run keeps running through every boost) */
        int char_slots_no_spinball(uint32_t racer);
        int own_ball = !noball && !char_slots_no_spinball(sk.racer) && shoes_like_sonic(sk.racer) && ld8(sk.racer + GAME_RACER_CHARACTER) == 0 &&
                       ld8(sk.racer + 0x102Eu) == 1 && ld8(sk.racer + 0x1034u) == 5 && (ld32(sk.racer + 0xA28u) & 0x400u) &&
                       !shoes_charge_ball(sk.racer);  /* the start charge draws its own ball (rr_run.c) */
        {   /* The spin attack belongs to a boost that BEGAN at Lv. 2. A boost begun at Lv. 1 that reaches Lv. 2 on the
             * way is still the plain boost in the game (log: animation 65 -> 2 at the level-up, no attack), and showing
             * the game's pose then put Sonic in the skate stance for the rest of it (user, 2026-12-18). */
            static uint8_t was[8], began[8];
            unsigned seat = (unsigned)ri & 7u;
            int boosting = (ld32(sk.racer + 0xA28u) & 0x400u) != 0;
            if (boosting && !was[seat]) began[seat] = ld8(sk.racer + 0x102Eu);
            was[seat] = (uint8_t)boosting;
            if (began[seat] != 1) own_ball = 0;
        }
        g_ball_now = own_ball || (shoes_charge_ball(sk.racer) && !char_slots_no_spinball(sk.racer));
        if (!own_ball) {
            rr_run_apply(&sk, &g_pose);
            if (shoes_like_sonic(sk.racer)) { sonic_clip_pose(&sk, &g_pose); sonic_air_pose(&sk, &g_pose); }
        }
        if (shoes_racer_on(sk.racer)) rr_emerald_apply(&sk, &g_pose, air_stick(sk.racer));
    }
    {   /* a Gravity Dive on Running Gear: over whatever his own animations made of it */
        const float dive = gravity_dive_pose(sk.racer);
        if (dive > 0.004f) {
            dive_pose(&g_nodes, sk.racer, &g_pose, dive);
        }
    }
    { void rr_psycho_smash(const RrSkel* sk, RrPose* p); rr_psycho_smash(&sk, &g_pose); void rr_own_moves(const RrSkel* sk, RrPose* p); rr_own_moves(&sk, &g_pose); void rr_own_intro(const RrSkel* sk, RrPose* p); rr_own_intro(&sk, &g_pose); }  /* rr_run.c */
    if (ri >= 0 && ri < RR_RACERS && n == SKATE_NODES) charge_ruffle(&sk, &g_pose, ri);
    rr_pose_apply(ri, &g_pose.t[0][0], &g_pose.q[0][0], &g_pose.s[0][0], n, g_nodes.parent);
    {   /* diagnostics (render only). SR_RRANIM_HIDE=<node>: that node's subtree drawn at zero size (what stays was drawn
         * from somewhere else). SR_RRANIM_GAMENODES=a-b,c[:tqs]: those nodes take the game's local translation /
         * rotation / scale, to find which part of our pose causes a defect (how the 2026-12-05 head seam was found). */
        static int on = -1, hide = -1;
        static const char* gn;
        if (on < 0) {
            const char* e = getenv("SR_RRANIM_HIDE");
            hide = e && *e ? atoi(e) : -1;
            gn = getenv("SR_RRANIM_GAMENODES");
            on = hide >= 0 || (gn && *gn);
        }
        if (on && hide >= 0 && hide < n) g_pose.s[hide][0] = g_pose.s[hide][1] = g_pose.s[hide][2] = 0.0f;
        if (on && gn && *gn) {
            char buf[128];
            snprintf(buf, sizeof buf, "%s", gn);
            char* colon = strchr(buf, ':');
            const char* what = colon ? colon + 1 : "tqs";
            if (colon) *colon = 0;
            for (char* tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
                int a = atoi(tok), b = strchr(tok, '-') ? atoi(strchr(tok, '-') + 1) : a;
                for (int i = a < 0 ? 0 : a; i <= b && i < n; i++) {
                    if (strchr(what, 't')) memcpy(g_pose.t[i], g_game_pose.t[i], 12);
                    if (strchr(what, 'q')) memcpy(g_pose.q[i], g_game_pose.q[i], 16);
                    if (strchr(what, 's')) memcpy(g_pose.s[i], g_game_pose.s[i], 12);
                }
            }
        }
    }
    world(g_mw, &g_nodes, &g_pose, g_base, g_cap[ri].matlist);
    if (ri >= 0 && ri < 8 && bike_gear_on(sk.racer)) bike_build(ri, sk.racer, 0);
    fit_air_shoes(sk.racer, g_cap[ri].obj, -1);
    const int look = excalibur_look(sk.racer);
    if (look && n == SKATE_NODES && !sword_floats(sk.racer)) sword_hold(ri, sk.racer);
    if (look == 2 && n == SKATE_NODES && rr_emerald_age(sk.racer) >= rr_emerald_fly(sk.racer) && rr_excalibur_ready()) sword_level(ri, sk.racer);
    if (look && n == SKATE_NODES) {
        memcpy(g_mw_super, g_mw, sizeof g_mw[0] * (size_t)n);
        if (!(look == 2 && rr_emerald_age(sk.racer) >= EMERALD_GOLD)) sword_place(sk.racer);
        hands_close(ri);
    }
    if (look == 2 && rr_emerald_age(sk.racer) >= EMERALD_GOLD && rr_excalibur_ready() && n == SKATE_NODES) {
        /* Excalibur Sonic is drawn whole (excalibur/body.rrbody): all of the game's figure shrinks to a point inside him */
        for (int i = 4; i < n - 1; i++) {
            memset(g_mw[i], 0, sizeof g_mw[i]);
            for (int r = 0; r < 3; r++) g_mw[i][r][3] = g_mw_super[5][r][3];
        }
    } else if (rr_emerald_age(sk.racer) >= EMERALD_GOLD && !emerald_own(sk.racer) && rr_emerald_body() && n == SKATE_NODES) {
        /* Super Sonic's own head, hair, body and arms are drawn in this pose (super_body_send); the game's shrink to a
         * point inside him. The gloves, the legs and the shoes of the player's choice stay the game's. */
        memcpy(g_mw_super, g_mw, sizeof g_mw[0] * (size_t)n);
        for (int i = 4; i < 60; i++) {
            if ((i >= 33 && i <= 39) || (i >= 43 && i <= 49)) continue;
            memset(g_mw[i], 0, sizeof g_mw[i]);
            for (int r = 0; r < 3; r++) g_mw[i][r][3] = g_mw_super[5][r][3];
        }
    }
}

/* The Player Entry preview (f_81941020, after its motion has filled the node matrices at 819413CC, before the
 * palette is built from them): with Sonic's Shoes on this player, the matrices are rewritten in place with our
 * running style (rr_run.c, menu mode: standing while the shoes are highlighted, the full-speed arms-back run once
 * they are confirmed) instead of the gear type's motion (the skating preview). A menu model is drawn only here, so
 * writing guest RAM is safe; never in an online session. The game's local pose is recovered from its matrices. */
/* Player Entry camera (2026-12-05): the card draws the model with matrices V * node * inverse bind, written straight
 * to the GPU (gx_fifo.c collects them while GX_XR_ENTRY_PREVIEW is on). V (the card's view and placement; the game's
 * node 0 is the identity) is the one matrix that explains them from the node matrices we wrote the frame before.
 * Measured once per card and re-checked every second; the game thread reads what the GPU side collected. */
extern uint32_t g_ep_mtx[4][32][12];
extern _Atomic int g_ep_n[4];
static Mtx g_entry_prev[4][RR_MAX_NODES], g_entry_view[4];
static int g_entry_prev_n[4], g_entry_view_ok[4];
static void entry_view_measure(unsigned player, int n) {
    static unsigned frames[4];
    int nm = g_ep_n[player];
    if (nm > 32) nm = 32;
    if (g_entry_prev_n[player] != n || nm < 4 || (g_entry_view_ok[player] && frames[player]++ % 60)) {
        g_ep_n[player] = 0;
        return;
    }
    static Mtx M[32], W[RR_MAX_NODES];
    static int wv[RR_MAX_NODES];
    for (int a = 0; a < nm; a++) memcpy(M[a], g_ep_mtx[player][a], sizeof(Mtx));
    g_ep_n[player] = 0;
    for (int i = 0; i < n; i++) {
        wv[i] = 0;
        if (g_nodes.pal[i] < 0) continue;
        Mtx ib;
        m_load(ib, g_nodes.node_ea[i] + 0x30u);
        if (g_nodes.flags[i] & 8u) memcpy(W[i], g_entry_prev[player][i], sizeof(Mtx));
        else m_mul(W[i], g_entry_prev[player][i], ib);
        wv[i] = 1;
    }
    int bestc = 0;
    Mtx best;
    for (int a0 = 0; a0 < nm && bestc < nm / 2; a0++) {  /* anchor: a GPU matrix (hidden nodes are scaled to zero) */
        for (int i = 0; i < n; i++) {
            if (!wv[i]) continue;
            Mtx wi, V;
            if (!m_inv(wi, W[i])) continue;
            m_mul(V, M[a0], wi);
            int cnt = 0;
            for (int a = 0; a < nm; a++) {
                if (a == a0) continue;
                for (int j = 0; j < n; j++) {
                    if (!wv[j]) continue;
                    Mtx f;
                    m_mul(f, V, W[j]);
                    float e = 0;
                    for (int r = 0; r < 3; r++)
                        for (int k = 0; k < 4; k++) e = fmaxf(e, fabsf(f[r][k] - M[a][r][k]));
                    if (e < 2e-3f * (1.0f + fabsf(M[a][2][3]))) { cnt++; break; }
                }
            }
            if (cnt > bestc) { bestc = cnt; memcpy(best, V, sizeof best); }
        }
    }
    if (bestc * 2 >= nm - 1 && bestc >= 3 && fabsf(best[0][0] * best[0][0] + best[1][0] * best[1][0] + best[2][0] * best[2][0] - 1.0f) < 0.35f) {  /* (a card may draw its model a little larger: an added character's was 1.05 and was refused) */
        memcpy(g_entry_view[player], best, sizeof best);
        if (!g_entry_view_ok[player] || getenv("SR_ENTRYCAM"))
            rt_log("[entrycam] P%u card view: %d of %d matrices; model x(%.3f %.3f %.3f) y(%.3f %.3f %.3f) z(%.3f %.3f %.3f) at (%.3f %.3f %.3f)",
                   player + 1, bestc, nm - 1, best[0][0], best[1][0], best[2][0], best[0][1], best[1][1], best[2][1], best[0][2],
                   best[1][2], best[2][2], best[0][3], best[1][3], best[2][3]);
        g_entry_view_ok[player] = 1;
    } else if (getenv("SR_ENTRYCAM")) {
        static int left = 6;
        if (left-- > 0) rt_log("[entrycam] P%u card view not found: %d of %d matrices fit, scale %.3f", player + 1, bestc, nm - 1,
                               bestc ? best[0][0] * best[0][0] + best[1][0] * best[1][0] + best[2][0] * best[2][0] : 0.0f);
    }
}

/* The built-in loop combines authored deltas with the live PS00 bind pose.
 * Keep support for an optional local preview exported by the Blender tool. */
enum { ENTRY_NODES = 71, ENTRY_MAX_TICKS = 240 };
enum { ENTRY_SIGNATURE = 489514650u };
#include "rr_entry_preview.h"
enum { ENTRY_TICKS = sizeof shoes_preview_delta / sizeof shoes_preview_delta[0] };
static struct {
    int status;
    uint32_t signature, ticks;
    Mtx camera;
    Mtx pose[ENTRY_MAX_TICKS][ENTRY_NODES];
} entry_run;

static int entry_word(FILE* file, uint32_t* value) {
    uint8_t b[4];
    if (fread(b, sizeof b, 1, file) != 1) return 0;
    *value = b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    return 1;
}

static int entry_matrix(FILE* file, Mtx m) {
    for (int row = 0; row < 3; row++)
        for (int col = 0; col < 4; col++) {
            uint32_t bits;
            if (!entry_word(file, &bits)) return 0;
            memcpy(&m[row][col], &bits, sizeof bits);
            if (!isfinite(m[row][col]) || fabsf(m[row][col]) > 1000.0f) return 0;
        }
    return 1;
}

static int entry_load_run(void) {
    if (entry_run.status) return entry_run.status > 0;
    entry_run.status = -1;
    FILE* mot = rs_fopen(rs_row_of_character(0), "entry.rrmot");
    if (!mot) return 0;
    uint32_t magic, nodes, hz;
    int valid = entry_word(mot, &magic) && magic == 0x31504D52u &&
        entry_word(mot, &entry_run.signature) && entry_word(mot, &nodes) && nodes == ENTRY_NODES &&
        entry_word(mot, &hz) && hz == 60 &&
        entry_word(mot, &entry_run.ticks) && entry_run.ticks > 1 && entry_run.ticks <= ENTRY_MAX_TICKS;
    for (unsigned tick = 0; valid && tick < entry_run.ticks; tick++)
        for (unsigned node = 0; valid && node < ENTRY_NODES; node++)
            valid = entry_matrix(mot, entry_run.pose[tick][node]);
    valid = valid && fgetc(mot) == EOF;
    fclose(mot);
    if (!valid) return 0;

    FILE* profile = rs_fopen(rs_row_of_character(0), "entry.rrprofile");
    if (!profile) return 0;
    Mtx camera_inverse;
    valid = entry_word(profile, &magic) && magic == 0x31504652u &&
        entry_matrix(profile, entry_run.camera) && fgetc(profile) == EOF &&
        m_inv(camera_inverse, entry_run.camera);
    fclose(profile);
    if (!valid) return 0;
    entry_run.status = 1;
    rt_log("[rrmot] Player Entry loaded %u native Shoes samples at 60 Hz", entry_run.ticks);
    return 1;
}

static int entry_run_matrices(const RrSkel* sk, unsigned player) {
    if (sk->n != ENTRY_NODES || !sk->has_view) return 0;
    int local = entry_load_run() && sk->signature == entry_run.signature;
    if (!local && sk->signature != ENTRY_SIGNATURE) return 0;
    Mtx inverse, presentation;
    if (!m_inv(inverse, sk->view)) return 0;
    m_mul(presentation, inverse, local ? entry_run.camera : shoes_preview_camera);
    if (!local) {
        for (int node = 0; node < sk->n; node++)
            if (!sk->has_rest[node]) return 0;
        static int logged;
        if (!logged) {
            logged = 1;
            rt_log("[rrmot] Player Entry bound authored Shoes preview to PS00");
        }
    }
    static uint32_t start[4], last[4];
    static int initialized[4];
    uint32_t now = vi_field_count();
    if (!initialized[player] || now - last[player] > 6) start[player] = now;
    initialized[player] = 1;
    last[player] = now;
    unsigned ticks = local ? entry_run.ticks : ENTRY_TICKS;
    unsigned tick = (now - start[player]) % ticks;
    for (int node = 0; node < sk->n; node++) {
        if (local) {
            m_mul(g_mw[node], presentation, entry_run.pose[tick][node]);
        } else {
            Mtx pose;
            m_mul(pose, shoes_preview_delta[tick][node], sk->rest[node]);
            m_mul(g_mw[node], presentation, pose);
        }
    }
    if (getenv("SR_ENTRYRUN_TRACE"))
        rt_log("[entryrun] P%u field %u tick %u/%u", player + 1, now, tick, ticks);
    return 1;
}


/* patches.txt 81941434 / 8194144C (the card's draw, r5 = node status list, one word per joint): the motion shows one
 * hand shape joint per hand and hides the others. For Super Shadow's authored stance the chosen shapes are shown
 * instead, with the words the game itself uses for a shown and a hidden shape. */
int rr_shadow_card_hand(int side);
static int g_card_hands;
static uint32_t g_menu_obj;  /* the card whose draw gets our pose (render-only), until its draw ends */
static int g_menu_slot;
static uint32_t g_menu_skin, g_menu_skin_at;  /* the card whose skinned parts follow our pose, and the field it was posed in */
static uint32_t g_menu_custom_obj;  /* an added character's confirmed card: our renderer draws it, the game's model is hidden */
static int g_menu_custom_seat, g_menu_custom_on;  /* on: 1 an added character (the game's draws hidden), 2 only an added gear */
static int g_menu_custom_mode;
static const char* g_menu_custom_gear;
static Mtx g_menu_custom_b, g_menu_custom_g;  /* view matrices for the card's end (the card's projection is set by then) */
static Mtx g_menu_custom_gw[160];  /* the card's node world matrices (its skeleton has at most a few dozen) */
void custom_racer_card(int seat, const float* board, const float* ground);
const char* custom_gear_for(int ri);
void custom_gear_send(int ri, const char* gear, const float* view);
void rr_anim_menu_hands(uint32_t obj, uint32_t status) {
    if (!g_card_hands) return;
    g_card_hands = 0;
    if ((status & 0xC0000000u) != 0x80000000u || ld32(obj + 0x28u) != 71u) return;
    static const int first[2] = {34, 44};
    for (int side = 0; side < 2; side++) {
        int want = rr_shadow_card_hand(side);
        if (want < first[side] || want >= first[side] + 6) continue;
        /* the odd one out is the shown shape */
        uint32_t w0 = ld32(status + 4u * (uint32_t)first[side]), w1 = ld32(status + 4u * (uint32_t)(first[side] + 1));
        uint32_t w2 = ld32(status + 4u * (uint32_t)(first[side] + 2));
        uint32_t hide_word = (w0 == w1 || w0 == w2) ? w0 : w1;
        uint32_t show_word = hide_word;
        for (int k = 0; k < 6; k++) {
            uint32_t w = ld32(status + 4u * (uint32_t)(first[side] + k));
            if (w != hide_word) show_word = w;
        }
        if (show_word == hide_word) continue;  /* all alike: nothing to tell shown from hidden */
        static int logged[2];
        if (!logged[side]++) rt_log("[card] hand %d: shown word %08X, hidden %08X, joint %d shown", side, show_word, hide_word, want);
        if (!race_hands_status) {  /* put back when the draw ends (rr_anim_native_feet_end): render-only */
            for (int k = 0; k < 16; k++) race_hands_saved[k] = ld32(status + 4u * (uint32_t)(34 + k));
            race_hands_status = status;
        }
        for (int k = 0; k < 6; k++)
            st32(status + 4u * (uint32_t)(first[side] + k), first[side] + k == want ? show_word : hide_word);
    }
}


void gx_entry_preview(unsigned active);
/* SR_CLIPLOG=1: player 1's state and animation clips on every change, any character and gear (which clips does a
 * gear play in Player Entry and in tricks?). base = the racer in a race, the card's object in Player Entry. */
static void clip_log(uint32_t base, uint32_t racer, int menu) {
    static int lg = -1; static uint32_t lc = ~0u, ln = ~0u, ls = ~0u;
    if (lg < 0) lg = getenv("SR_CLIPLOG") != NULL;
    if (!lg || !base) return;
    uint32_t c0 = ld32(base + 0x760u), c1 = ld32(base + 0x764u), st = (racer ? ld8(racer + 0x1034u) : 0) | (uint32_t)menu << 8;
    static uint32_t lf;
    static uint32_t lstep;
    int air = !menu && (st & 0xFF) >= 6 && (st & 0xFF) <= 13 && ld32(STEP_COUNTER) != lstep;  /* every step of a jump or trick */
    lstep = ld32(STEP_COUNTER);
    if (!air && c0 == lc && c1 == ln && st == ls && (!menu || vi_field_count() - lf < 20)) return;
    lc = c0; ln = c1; ls = st; lf = vi_field_count();
    rt_log("[clip] step %u field %u menu %d state %u gear %u clip %u/%u frame %.1f/%.1f blend %.2f", ld32(STEP_COUNTER), vi_field_count(), menu,
           st & 0xFF, racer ? ld8(racer + 0xBBu) : 0, c0, c1, (double)ldf32(base + 0x770u), (double)ldf32(base + 0x774u), (double)ldf32(base + 0x77Cu));
    if (air && getenv("SR_CLIPLOG")[0] == '2') {  /* SR_CLIPLOG=2: the words around the clip fields, to find what drives a blend */
        char line[400]; int k = 0;
        for (uint32_t o = 0x740u; o < 0x7D0u && k < 380; o += 4) {
            uint32_t w = ld32(base + o); float f = ldf32(base + o);
            if (w == 0) continue;
            if (isfinite(f) && fabsf(f) > 1e-4f && fabsf(f) < 1e5f) k += snprintf(line + k, sizeof line - (size_t)k, " %03X=%.3f", o, (double)f);
            else k += snprintf(line + k, sizeof line - (size_t)k, " %03X=#%X", o, w);
        }
        rt_log("[clipw]%s", line);
    }
}

static const char* g_card_model;  /* the confirmed card shows this model of ours instead of the game's figure */
static Mtx g_card_view;
void rr_anim_menu(uint32_t player_offset, uint32_t matlist, uint32_t obj) {
    air_shoe_show = sonic_jets = 0;
    env_init();
    if (player_offset == 0) clip_log(obj, GAME_PLAYERS, 1);
    /* 819411C8 has already multiplied the seat by the card table's 16-byte stride. */
    unsigned player = player_offset / 16u;
    /* Online too. Since v0.14.4 the pose is render-only, like the race: the game's matrices stay as the game made
     * them, and the card's draw (rr_anim_menu_draw) swaps in ours on the way to the GPU. v0.14.3 wrote them into game
     * memory, and devices whose maths differ (a Steam Deck against Windows) desynced at Player Entry. */
    if (player_offset % 16u || player >= 4) return;
    const int confirmed = shoes_menu_confirmed(player);

    uint32_t racer = GAME_PLAYERS + player * GAME_PLAYER_SIZE;
    if (custom_racer_on((int)player)) {  /* render = gltf: the card's 3D model (the game draws it once the pick is confirmed) is ours */
        if (!read_nodes(&g_nodes, obj)) return;
        for (int i = 0; i < g_nodes.n && i < 160; i++) m_load(g_menu_custom_gw[i], matlist + 0x30u * (uint32_t)i);
        if (g_nodes.n < 2) memcpy(g_menu_custom_gw[1], g_menu_custom_gw[0], sizeof(Mtx));
        if (g_nodes.n > 160) return;
        g_menu_custom_obj = obj;
        g_menu_custom_seat = (int)player;
        g_menu_custom_mode = 1;
        return;
    }
    /* a game-drawn character on an added gear that has its own model: the card gets the gear too (its pack has none) */
    g_menu_custom_gear = player < 4 ? custom_gear_for((int)player) : NULL;
    if (g_menu_custom_gear && read_nodes(&g_nodes, obj) && g_nodes.n > 2 && g_nodes.n <= 160) {
        for (int i = 0; i < g_nodes.n; i++) m_load(g_menu_custom_gw[i], matlist + 0x30u * (uint32_t)i);
        g_menu_custom_obj = obj;
        g_menu_custom_seat = (int)player;
        g_menu_custom_mode = 2;
        if (g_nodes.n == SKATE_NODES && bike_gear_on(racer)) {  /* the game's sitting pose, his hands and feet moved to our grips and pegs */
            for (int i = 0; i < g_nodes.n; i++) memcpy(g_gw[i], g_menu_custom_gw[i], sizeof(Mtx));
            memcpy(g_mw, g_gw, sizeof g_mw[0] * (size_t)g_nodes.n);
            memcpy(g_base, g_gw[0], sizeof g_base);
            memset(&g_bike_look[player], 0, sizeof g_bike_look[player]);
            bike_build((int)player, racer, 1);
            fit_air_shoes(racer, obj, (int)player);
            g_menu_obj = g_menu_skin = obj;       /* his skinned parts follow too (hle_rr_skin) */
            g_menu_skin_at = vi_field_count();
            g_menu_slot = (int)player;
        }
        return;  /* (a Running Shoes gear is never an added gear: nothing of the Shoes path is skipped) */
    }
    const int air_shoes = shadow_shoes_racer(racer);
    if (player != 0 && !confirmed && !air_shoes) return;
    const int shadow = player == 0 && super_shadow_racer(racer);
    const int hide_board = shadow && shadow_board_hidden(racer) && !shadow_on_skates(racer);
    const int gold = shadow && shadow_board_hidden(racer);
    static int stance_env = -1;
    if (stance_env < 0) stance_env = getenv("SR_SHADOWCARD_STANCE") != NULL;
    const int shadow_native_card = shadow && !stance_env;
    g_card_hands = shadow && !shadow_native_card && rr_shadow_card_hand(0) + rr_shadow_card_hand(1) > -2;
    gx_shadow_colors(gold ? obj : 0);
    /* SR_CARDMATCH=1 (tests): for player 1's card of any racer on the skate rig, log which skate clip and sample
     * the game's own card pose is closest to (which animation does default Shadow's card play?) */
    static int cardmatch = -1;
    if (cardmatch < 0) cardmatch = getenv("SR_CARDMATCH") != NULL;
    if (cardmatch && !g_skate_state && load_skate_override()) g_skate_state = 1;
    const int matching = cardmatch && player == 0 && !shadow && !air_shoes && shadow_skates_ready();
    if ((!matching && !shadow && !air_shoes && !confirmed && !shoes_racer_on(racer)) || !read_nodes(&g_nodes, obj)) return;
    unsigned seat_tag = (player + 1) << GX_ENTRY_PREVIEW_SEAT_SHIFT;
    if (!shadow) gx_entry_preview(seat_tag | 1u | (air_shoes ? GX_ENTRY_PREVIEW_AIR_SHOES : 0u));
    int n = g_nodes.n;
    for (int i = 0; i < n; i++) m_load(g_gw[i], matlist + 0x30u * (uint32_t)i);
    Mtx base;
    memcpy(base, g_gw[0], sizeof base);
    for (int i = 0; i < n; i++) {  /* local TRS of the game's pose (node 0 is the base) */
        int par = g_nodes.parent[i];
        Mtx l, pi;
        if (i == 0 || par < 0 || par >= i || !m_inv(pi, g_gw[par])) {
            static const float t0[3] = {0, 0, 0}, q0[4] = {0, 0, 0, 1}, s1[3] = {1, 1, 1};
            if (i == 0) {
                memcpy(g_game_pose.t[i], t0, 12); memcpy(g_game_pose.q[i], q0, 16); memcpy(g_game_pose.s[i], s1, 12);
                continue;
            }
            Mtx bi;
            if (!m_inv(bi, base)) return;
            m_mul(l, bi, g_gw[i]);
        } else
            m_mul(l, pi, g_gw[i]);
        for (int k = 0; k < 3; k++) {
            g_game_pose.t[i][k] = l[k][3];
            g_game_pose.s[i][k] = sqrtf(l[0][k] * l[0][k] + l[1][k] * l[1][k] + l[2][k] * l[2][k]);
        }
        rr_q_from_m(g_game_pose.q[i], l);
    }
    {
        static int lg = -1; static unsigned cnt;
        if (lg < 0) lg = getenv("SR_SKINLOG") != NULL;
        if (lg && cnt++ < 4000) rt_log("[skinlog] menu obj %08X matlist %08X field %u", obj, matlist, vi_field_count());
    }
    if (matching) {
        if (g_nodes.n == SKATE_NODES && vi_field_count() % 6u == 0) {
            float best[3] = {1e9f, 1e9f, 1e9f}, bpos[3] = {0, 0, 0};
            int bclip[3] = {-1, -1, -1};
            for (int c = 0; c < SKATE_CLIPS; c++) {
                if (g_skate_samples[c] < 2) continue;
                float cb = 1e9f, cp = 0;
                for (unsigned j = 0; j < g_skate_samples[c]; j++) {
                    float e = 0;
                    for (int i = 4; i < SKATE_NODES; i++) {
                        float t[3], q[4], sc[3];
                        skate_sample((unsigned)c, (float)j, i, t, q, sc);
                        const float* g = g_game_pose.q[i];
                        e += 1.0f - fabsf(q[0] * g[0] + q[1] * g[1] + q[2] * g[2] + q[3] * g[3]);
                    }
                    if (e < cb) { cb = e; cp = (float)j; }
                }
                for (int k = 0; k < 3; k++)
                    if (cb < best[k]) {
                        for (int m = 2; m > k; m--) { best[m] = best[m - 1]; bclip[m] = bclip[m - 1]; bpos[m] = bpos[m - 1]; }
                        best[k] = cb; bclip[k] = c; bpos[k] = cp;
                        break;
                    }
            }
            rt_log("[cardmatch] field %u gear %u: clip %d sample %.0f of %u (error %.4f); next clip %d sample %.0f (%.4f), clip %d (%.4f)",
                   vi_field_count(), ld8(racer + 0xBBu), bclip[0], bpos[0], bclip[0] >= 0 ? g_skate_samples[bclip[0]] : 0, best[0], bclip[1], bpos[1], best[1], bclip[2], best[2]);
        }
        return;
    }
    static RrSkel sk;
    sk.n = n;
    sk.racer = racer;
    sk.index = (int)player;
    sk.menu = !shadow && confirmed ? 2 : 1;
    sk.signature = sk.menu == 2 ? shoes_signature(racer, &g_nodes) : 0;  /* (a borrowed run counts as Sonic's: his set position) */
    const float* char_slots_shoes_rest(uint32_t racer);
    int shoes_like_sonic(uint32_t racer);
    const float* borrowed_rest = shoes_like_sonic(sk.racer) ? char_slots_shoes_rest(sk.racer) : NULL;
    for (int i = 0; i < n; i++) {
        Mtx ib;
        sk.flags[i] = g_nodes.flags[i];
        sk.pal[i] = g_nodes.pal[i];
        sk.parent[i] = g_nodes.parent[i];
        m_load(ib, g_nodes.node_ea[i] + 0x30u);
        if (borrowed_rest && i < RR_SKATE_NODES) memcpy(ib, borrowed_rest + 12 * i, sizeof ib);
        sk.has_rest[i] = m_inv(sk.rest[i], ib);
        memcpy(sk.game[i], g_gw[i], sizeof(Mtx));
    }
    if (!shadow && player < 4) {
        /* The card's view belongs to the racer and gear it was measured on. Another pick (or a card that comes back) is
         * measured afresh: Sonic picked after Shadow stood outside his box for up to a second (user, 2026-12-24). */
        static struct { uint32_t obj, field; uint16_t who; } view_of[4];
        const uint16_t who = (uint16_t)(ld8(racer + GAME_RACER_CHARACTER) << 8 | ld8(racer + 0xBBu));
        const uint32_t field = vi_field_count();
        if (view_of[player].obj != obj || view_of[player].who != who || field - view_of[player].field > 8u) {
            view_of[player].obj = obj;
            view_of[player].who = who;
            g_entry_view_ok[player] = 0;
            g_entry_prev_n[player] = 0;
        }
        view_of[player].field = field;
    }
    if (!shadow && (!air_shoes || !g_entry_view_ok[player])) entry_view_measure(player, n);
    sk.has_view = !shadow && g_entry_view_ok[player];
    if (sk.has_view) memcpy(sk.view, g_entry_view[player], sizeof sk.view);
    /* A character that borrows Sonic's run stands on its base's card, whose model the game places its own way (turned,
     * a little larger): the run is laid out for Sonic's card view (player 1's, measured 2026-12-23) and then carried
     * over into this card's own, so it shows where and how Sonic's does. */
    static const float CARD_FIX_RIGHT = -0.60f, CARD_FIX_UP = 0.12f;  /* by pictures beside Sonic's card */
    enum { CARD_FIX_YAW = 90 };  /* found by pictures beside Sonic's card: 0 showed her back, 180 her front, 270 the other side */
    static const Mtx k_sonic_card = {{0.654f, -0.232f, 0.720f, -0.704f}, {0.000f, 0.952f, 0.306f, -0.241f}, {-0.756f, -0.201f, 0.623f, -4.500f}};
    Mtx card_fix, card_inv;
    int card_fixed = 0;
    /* a character with a model of its own for the Shoes (char_slots.c): that model on the card too, just where Sonic
     * runs on his: posed in his card's view, and the base's mirroring of its card (Wave's is a mirror image) undone */
    const char* registry_card_shoes_model(int racer);
    const char* card_model = !shadow && !air_shoes && sk.menu == 2 && shoes_like_sonic(racer) ? registry_card_shoes_model((int)player) : NULL;
    g_card_model = NULL;
    if (card_model) { memcpy(sk.view, k_sonic_card, sizeof sk.view); sk.has_view = 1; }
    if (!card_model && sk.has_view && player == 0 && ld8(racer + GAME_RACER_CHARACTER) != 0 && shoes_like_sonic(racer)) {
        Mtx inv;
        if (m_inv(inv, sk.view)) {
            m_mul(card_fix, inv, k_sonic_card);
            memcpy(card_inv, inv, sizeof inv);
            memcpy(sk.view, k_sonic_card, sizeof sk.view);
            card_fixed = 1;
        }
    }
    /* Sonic's Shoes, confirmed: the shared dash clip when the local sidecar is there, else the older private loop */
    int shoes_like_sonic(uint32_t racer);
    const int shared_run = !shadow && !air_shoes && sk.menu == 2 && (ld8(racer + GAME_RACER_CHARACTER) == 0 || shoes_like_sonic(racer)) &&
                           n == SKATE_NODES && run_set_ready(racer) && air_clip[S_DASH].frames && !getenv("SR_SONICCARD_OLD");
    int framed_run = !air_shoes && sk.menu == 2 && !shared_run && entry_run_matrices(&sk, player);
    if (!framed_run) {
        g_pose = g_game_pose;
        if (shadow && shadow_native_card) {
            /* Super Shadow's card (user, 2026-12-10): his ordinary skate preview on his default skates, with the
             * gold fur; the authored stance is no longer used (SR_SHADOWCARD_STANCE=1 shows it again) */
            if (!skate_pose(&sk, n, &g_pose)) hide_shadow_board(&g_pose, n);
        } else if (shadow) {
            rr_shadow_flight_apply(&sk, &g_pose);
            if (hide_board) hide_shadow_board(&g_pose, n);
        } else if (air_shoes) {
            if (!skate_pose(&sk, n, &g_pose)) hide_shadow_board(&g_pose, n);
            if (n == SKATE_NODES && skeleton_signature(&g_nodes) == SKATE_SIGNATURE)
                air_pose(&sk, &g_pose);
        } else if (!rr_run_apply(&sk, &g_pose)) {
            memcpy(g_entry_prev[player], g_gw, sizeof(Mtx) * (size_t)n);
            g_entry_prev_n[player] = n;
            return;
        }
        if (shared_run) sonic_clip_pose(&sk, &g_pose);
        world(g_mw, &g_nodes, &g_pose, base, matlist);
        Mtx plain;
        if (card_model && m_inv(plain, base)) {
            for (int i = 0; i < n; i++) { Mtx t; m_mul(t, plain, g_mw[i]); memcpy(g_mw[i], t, sizeof t); }
            g_card_model = card_model;
            memcpy(g_card_view, k_sonic_card, sizeof g_card_view);
        }
        if (card_fixed) {
            /* first a quarter turn about her own up axis where she stands (it brings her to Sonic's side-on view;
             * turning about the model's origin instead swung the card's placement round with her), then the carry */
            static float yaw = 1e9f;
            if (yaw == 1e9f) { const char* e = getenv("SR_CARDFIX_YAW"); yaw = e ? (float)atof(e) : CARD_FIX_YAW; }
            const float a = yaw * 3.14159265f / 180.0f, cs = cosf(a), sn = sinf(a);
            const float cx = g_mw[0][0][3], cz = g_mw[0][2][3];
            const Mtx turn = {{cs, 0, sn, cx - (cs * cx + sn * cz)}, {0, 1, 0, 0}, {-sn, 0, cs, cz - (-sn * cx + cs * cz)}};
            /* and where the card shows her: her card's own view puts her to the right of the box (the fitted view is
             * not exact: the quarter turn above has the same cause), so she is moved across in the card's picture
             * plane. SR_CARDFIX_SHIFT=<right>,<up> tests it. */
            static float sx = 1e9f, sy;
            if (sx == 1e9f) { sx = CARD_FIX_RIGHT; sy = CARD_FIX_UP; const char* e = getenv("SR_CARDFIX_SHIFT"); if (e) sscanf(e, "%f,%f", &sx, &sy); }
            Mtx shifted, carry;
            memcpy(shifted, k_sonic_card, sizeof shifted);
            shifted[0][3] += sx;
            shifted[1][3] += sy;
            m_mul(carry, card_inv, shifted);
            Mtx all;
            m_mul(all, carry, turn);
            for (int i = 0; i < n; i++) { Mtx t; m_mul(t, all, g_mw[i]); memcpy(g_mw[i], t, sizeof t); }
        }
        if (shadow_native_card && n == SKATE_NODES) {
            /* Super Shadow's card: the game's own framing (from the knees up), turned and lifted to where default
             * Shadow's card shows him (side on, running left). SR_SSCARD=<yaw degrees>,<lift> for tests. */
            static float yaw = 1e9f, lift;
            if (yaw == 1e9f) {
                yaw = SS_CARD_YAW; lift = SS_CARD_LIFT;
                const char* e = getenv("SR_SSCARD");
                if (e) sscanf(e, "%f,%f", &yaw, &lift);
            }
            float up[3] = {base[0][1], base[1][1], base[2][1]}, c[3] = {g_mw[0][0][3], g_mw[0][1][3], g_mw[0][2][3]};
            float ul = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
            if (ul > 1e-6f) {
                float ax[3] = {up[0] / ul, up[1] / ul, up[2] / ul}, a = yaw * 3.14159265f / 180.0f, cs = cosf(a), sn = sinf(a);
                float R[3][3];
                for (int r = 0; r < 3; r++)
                    for (int k = 0; k < 3; k++)
                        R[r][k] = cs * (r == k) + (1 - cs) * ax[r] * ax[k] +
                                  sn * ((r == 0 && k == 1) ? -ax[2] : (r == 0 && k == 2) ? ax[1] : (r == 1 && k == 0) ? ax[2] :
                                        (r == 1 && k == 2) ? -ax[0] : (r == 2 && k == 0) ? -ax[1] : (r == 2 && k == 1) ? ax[0] : 0.0f);
                for (int i = 0; i < n; i++) {
                    float m[3][4];
                    for (int r = 0; r < 3; r++) {
                        for (int k = 0; k < 3; k++) m[r][k] = R[r][0] * g_mw[i][0][k] + R[r][1] * g_mw[i][1][k] + R[r][2] * g_mw[i][2][k];
                        float d[3] = {g_mw[i][0][3] - c[0], g_mw[i][1][3] - c[1], g_mw[i][2][3] - c[2]};
                        m[r][3] = c[r] + R[r][0] * d[0] + R[r][1] * d[1] + R[r][2] * d[2] + up[r] * lift;
                    }
                    memcpy(g_mw[i], m, sizeof m);
                }
            }
        }
        if (air_shoes && confirmed && n == SKATE_NODES) {
            /* Confirmed Shadow's Shoes card: the whole skater in view through the stride (user, 2026-12-09). The
             * card's own camera frames a standing rider from the knees up, and the modern dash crouches low, so
             * the finished model is made smaller around its root and lifted along the card's up axis. The Air
             * Shoes follow: the game builds their palette entries from these matrices. */
            static float card_scale = 0.0f, card_lift, card_side;
            if (card_scale == 0.0f) {
                card_scale = 0.82f; card_lift = 0.42f;
                card_side = SHADOW_CARD_SIDE;  /* user, 2026-12-10: "just a tad bit to the left" */
                const char* e = getenv("SR_SHADOWCARD");
                if (e) sscanf(e, "%f,%f,%f", &card_scale, &card_lift, &card_side);
            }
            float up[3] = {base[0][1], base[1][1], base[2][1]}, c[3] = {g_mw[0][0][3], g_mw[0][1][3], g_mw[0][2][3]};
            static int told;
            if (!told++ && getenv("SR_SHADOWCARD_LOG")) {
                float head = 0, foot = 0, ul = up[0] * up[0] + up[1] * up[1] + up[2] * up[2];
                for (int r = 0; r < 3; r++) {
                    head += (g_mw[9][r][3] - c[r]) * up[r] / ul;
                    foot += (g_mw[62][r][3] - c[r]) * up[r] / ul;
                }
                rt_log("[shoes] Shadow card: head %.3f, ankle %.3f above the root (model units), scale %.2f lift %.2f",
                       head, foot, card_scale, card_lift);
            }
            for (int i = 0; i < n; i++)
                for (int r = 0; r < 3; r++) {
                    for (int k = 0; k < 3; k++) g_mw[i][r][k] *= card_scale;
                    g_mw[i][r][3] = c[r] + (g_mw[i][r][3] - c[r]) * card_scale + up[r] * card_lift + base[r][0] * card_side;
                }
        }
    }
    if (framed_run) {
        gx_entry_preview(seat_tag | GX_ENTRY_PREVIEW_ORTHO);
    } else if (!air_shoes && sk.menu == 2) {
        /* Scale the rendered object around its root after hierarchy evaluation.
         * The native no-inherited-scale flags must not change body proportions. */
        /* Leave space for the longer stride and the ready banner. */
        float card_scale = shared_run && air_clip[S_JOG].frames ? .64f : RR_SHOES_ENTRY_SCALE;
        for (int i = 0; i < n; i++)
            for (int r = 0; r < 3; r++) {
                for (int k = 0; k < 3; k++) g_mw[i][r][k] *= card_scale;
                float center = g_mw[0][r][3];
                g_mw[i][r][3] = center + (g_mw[i][r][3] - center) * card_scale;
            }
        if (shared_run) {
            /* Running Sonic's dash on the confirmed card sat near the top of his box (user, 2026-12-10: "move
             * Sonic down more to the middle"): lowered along the card's up axis. SR_SONICCARD=<drop> for tests. */
            static float drop = -1.0f;
            if (drop < 0.0f) { const char* e = getenv("SR_SONICCARD"); drop = e ? (float)atof(e) : SONIC_CARD_DROP; }
            for (int i = 0; i < n; i++)
                for (int r = 0; r < 3; r++) g_mw[i][r][3] -= base[r][1] * (air_clip[S_JOG].frames ? drop - .24f : drop);
        }
        gx_entry_preview(seat_tag | GX_ENTRY_PREVIEW_PLACED);
    }
    if (shadow && !shadow_native_card) {
        /* the card turn, applied to the finished model as one rigid piece around its root: turning inside the
         * card's placement (not scaled evenly) squeezed him (user, 2026-12-06) */
        float rr_shadow_card_yaw(void);
        float yaw = rr_shadow_card_yaw();
        float up[3] = {base[0][1], base[1][1], base[2][1]}, c[3] = {g_mw[0][0][3], g_mw[0][1][3], g_mw[0][2][3]};
        float len = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        if (yaw != 0 && len > 1e-6f) {
            float q[4];
            for (int k = 0; k < 3; k++) up[k] /= len;
            rr_q_axis(q, up, yaw);
            Mtx R;
            for (int k = 0; k < 3; k++) {
                float e[3] = {k == 0, k == 1, k == 2}, r[3];
                rr_q_rotate(r, q, e);
                for (int j = 0; j < 3; j++) R[j][k] = r[j];
            }
            for (int j = 0; j < 3; j++) R[j][3] = c[j] - (R[j][0] * c[0] + R[j][1] * c[1] + R[j][2] * c[2]);
            for (int i = 0; i < n; i++) {
                Mtx m;
                m_mul(m, R, g_mw[i]);
                memcpy(g_mw[i], m, sizeof m);
            }
        }
    }
    if (shadow && !shadow_native_card) {
        /* the card is centred on his body: his authored stance leans and steps aside, so his body is moved
         * (sideways only, along the floor) to where the game's own pose puts it (user, 2026-12-06: too far right) */
        static const int body[] = {3, 4, 6, 7, 8, 9};
        float up[3] = {base[0][1], base[1][1], base[2][1]}, d[3] = {0, 0, 0};
        float len = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        int cnt = 0;
        for (int b = 0; b < 6; b++)
            if (body[b] < n) {
                for (int k = 0; k < 3; k++) d[k] += g_gw[body[b]][k][3] - g_mw[body[b]][k][3];
                cnt++;
            }
        if (cnt && len > 1e-6f) {
            float dot = 0;
            for (int k = 0; k < 3; k++) d[k] /= (float)cnt, up[k] /= len, dot += d[k] * up[k];
            for (int k = 0; k < 3; k++) d[k] -= dot * up[k];
            for (int i = 0; i < n; i++)
                for (int k = 0; k < 3; k++) g_mw[i][k][3] += d[k];
        }
    }
    if (shadow && n == 71) {
        /* Hand shape joints stay on the wrist exactly as in the model's rest pose (the user's stance keeps them
         * there): following the game's card motion made the glove turn away from the cuff (user, 2026-12-06). */
        static const int shown[2] = {36, 46};
        for (int side = 0; side < 2; side++) {
            int dd = shown[side], par = g_nodes.parent[dd];
            if (par < 0 || (g_nodes.flags[par] & 8u)) continue;
            Mtx ibp;
            m_load(ibp, g_nodes.node_ea[par] + 0x30u);
            for (int i = dd - 2; i <= dd + 3; i++) {
                if (g_nodes.parent[i] != par || (g_nodes.flags[i] & 8u)) continue;
                Mtx ibi, bi, rel;
                m_load(ibi, g_nodes.node_ea[i] + 0x30u);
                if (!m_inv(bi, ibi)) continue;
                m_mul(rel, ibp, bi);
                m_mul(g_mw[i], g_mw[par], rel);
            }
        }
    }
    if (air_shoes && confirmed) {
        // Keep the stock view and shrink around the native root to fit the
        // arm and shoe extents of the shared skating cycle in the card.
        const float scale = 0.84f;
        Mtx native_root;
        memcpy(native_root, g_mw[0], sizeof native_root);
        for (int i = 0; i < n; ++i)
            for (int row = 0; row < 3; ++row) {
                for (int col = 0; col < 3; ++col) g_mw[i][row][col] *= scale;
                g_mw[i][row][3] = native_root[row][3] +
                    (g_mw[i][row][3] - native_root[row][3]) * scale + native_root[row][1] * 0.12f;
            }
    }
    if (air_shoes || shared_run) fit_air_shoes(racer, obj, (int)player);
    else air_shoe_show = sonic_jets = 0;
    memcpy(g_entry_prev[player], g_mw, sizeof(Mtx) * (size_t)n);
    g_entry_prev_n[player] = n;
    static int write_env = -1;  /* SR_CARD_WRITE=1 (tests): the old way, our matrices written into game memory */
    if (write_env < 0) write_env = getenv("SR_CARD_WRITE") != NULL;
    if (write_env && !netplay_in_session()) {
        for (int i = 0; i < n; i++)
            for (int r = 0; r < 3; r++)
                for (int k = 0; k < 4; k++) {
                    uint32_t u;
                    memcpy(&u, &g_mw[i][r][k], 4);
                    st32(matlist + 0x30u * (uint32_t)i + 4u * (uint32_t)(r * 4 + k), u);
                }
    } else {
        g_menu_obj = g_menu_skin = obj;  /* rr_anim_menu_draw arms the swap for this card's draw (g_gw, g_mw, g_nodes stay set) */
        g_menu_skin_at = vi_field_count();
        g_menu_slot = (int)player;
    }
    static int logged[4];
    if (!shadow && !logged[player]++) rt_log("[rranim] Player Entry preview of P%u drawn in the running style", player + 1);
}

/* The shared boost effect keeps being drawn for a moment after a boost ends, so it fades instead of vanishing.
 * 0 = boosting, 1 = just ended (still fading), -1 = nothing to draw. Per racer; render only. */
int shoes_grind_boosting(uint32_t racer);  /* shoes_gear.c: Sonic boosting on a rail */
static int boost_fx_ended(int ri, int boosting, uint32_t step) {
    static uint32_t last[RR_RACERS];
    static uint8_t seen[RR_RACERS];
    if (ri < 0 || ri >= RR_RACERS) return -1;
    if (boosting) { last[ri] = step; seen[ri] = 1; return 0; }
    if (seen[ri] && step - last[ri] <= 14) return 1;
    seen[ri] = 0;
    return -1;
}

/* the light of a racer with emeralds (emerald_form.c): they circle, the change, the glow and the sparks of the form */
static void emerald_effects(const Mtx X, const Mtx base, int ri, uint32_t racer, int emerald, int sword) {
    const unsigned own = emerald_own(racer) ? 4194304u : 0u;  /* an added character's own gems, in the colours of fire */
    const int turned_back = emerald_left_age(racer);
    if (turned_back >= 0) {
        Mtx show;
        m_mul(show, X, base);
        gx_boost_aura(&show[0][0], (uint32_t)turned_back, (unsigned)ri, 0, 4096u);
    }
    const int circle = emerald_circle(racer);
    if (circle >= 0) {  /* he carries them: round him until the countdown */
        Mtx show;
        m_mul(show, X, base);
        gx_boost_aura(&show[0][0], (ld32(STEP_COUNTER) & 0xFFFFu) | (uint32_t)circle << 16, (unsigned)ri, 0, 8192u | 65536u | own);
    }
    if (emerald >= 0) {  /* the emeralds, the flash, then his golden light */
        Mtx show;
        m_mul(show, X, base);
        const float kmh = fabsf((float)ldf32(racer + 0xAACu)) * 216.0f;  /* age, speed and a boost in one word */
        const uint32_t v = isfinite(kmh) ? (uint32_t)fminf(kmh, 511.0f) : 0u;
        gx_boost_aura(&show[0][0], (uint32_t)(emerald > 0xFFFF ? 0xFFFF : emerald) | v << 16 | ((ld32(racer + 0xA28u) & 0x400u) ? 1u << 28 : 0u), (unsigned)ri, 0, 8192u | (sword ? 131072u : 0u) | own);
    }
    if (emerald >= 0 && emerald < EMERALD_FLY) {  /* the shock ring and a rising golden flame, lifted with him */
        Mtx show, up = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
        const float k = fminf(1.0f, (float)emerald / 24.0f), down = fminf(1.0f, fmaxf(0.0f, (float)(emerald - EMERALD_GOLD) / 20.0f));
        up[1][3] = 0.45f * k * k * (3.0f - 2.0f * k) * (1.0f - down);
        Mtx lifted;
        m_mul(lifted, base, up);
        m_mul(show, X, lifted);
        if (emerald >= EMERALD_GOLD) gx_boost_aura(&show[0][0], (uint32_t)(emerald - EMERALD_GOLD), (unsigned)ri, 0, 4096u);
        const uint32_t level = emerald < EMERALD_GOLD ? 255u * (uint32_t)emerald / EMERALD_GOLD : 255u;
        gx_boost_aura(&show[0][0], emerald < EMERALD_GOLD ? level | 1u << 8 | 1u << 10
                                                          : level | 1u << 8 | 2u << 10 | (uint32_t)(emerald - EMERALD_GOLD) << 12,
                      (unsigned)ri, 0, own ? 5u | 16u : 3u | 16u);
    }
}
/* patches.txt: just before the racer's nnDrawObjectExt / Ltd (obj, palette) */
static void arm_clear(void);
/* Both supported models use the fitted shoe transform. A custom PD18 or a different rig opts out. */
static void race_jets(const Mtx view, int ri, uint32_t racer, uint32_t obj) {
    int super = shadow_board_hidden(racer);
    if ((!air_shoe_show && !sonic_jets) || air_shoe_object != obj || air_shoe_racer != racer) return;
    if (sonic_jets) {
        unsigned flags = ld32(racer + 0xA28u), state = ld8(racer + 0x1034u);
        int active = shoes_race_started() && ld32(GAME_MENU_FLAG) == 0 && (!race_phase_finished() || online_own_still_racing());
        int boost = active && (((flags & 0x400u) && (state == 5 || (state >= 6 && state <= 13))) || shoes_grind_boosting(racer));
        unsigned gold = racer_uses_super_tuning(racer) || rr_emerald_age(racer) >= EMERALD_GOLD ? JET_GOLD : 0;
        for (unsigned side = 0; boost && side < 2; ++side) {
            Mtx transform;
            m_mul(transform, view, air_shoe_skin[side]);
            gx_air_shoe(&transform[0][0], jet_flags((int)side, ld32(STEP_COUNTER), .97f, 0) | JET_ONLY | gold, NULL);
        }
        if (!soap_show) return;
    }
    if (soap_show) {
        for (unsigned side = 0; side < 2; ++side) {
            Mtx transform;
            m_mul(transform, view, air_shoe_skin[side]);
            gx_air_shoe_lit(&transform[0][0], SHOE_SOAP | (soap_show == 2 ? SHOE_USUAL : 0) | side, &air_shoe_bend[side][0][0], (unsigned)ri);
        }
        return;
    }
    if (bike_gear_on(racer)) {  /* on the pegs of a bike: no flames */
        for (unsigned side = 0; side < 2; ++side) {
            Mtx transform;
            m_mul(transform, view, air_shoe_skin[side]);
            gx_air_shoe_lit(&transform[0][0], side, &air_shoe_bend[side][0][0], (unsigned)ri);
        }
        return;
    }
    const JetProfile* p = gear_jet_profile();
    unsigned flags = ld32(racer + 0xA28u), state = ld8(racer + 0x1034u);
    uint32_t step = ld32(STEP_COUNTER);
    float speed = fabsf((float)ldf32(racer + 0xAACu))*216;
    if (!isfinite(speed)) speed = 0;
    int active = shoes_race_started() && ld32(GAME_MENU_FLAG) == 0 && (!race_phase_finished() || online_own_still_racing());
    int air = state >= 6 && state <= 13, rail = state == 18 || state == 17;
    int flight = super && active && settings_super_flight() && ld32(racer + 0xB98u) &&
                 super_flight_uses_clip(state, ld32(racer + 0x764u));
    int boost = active && (flags & 0x400u) && (state == 5 || air || flight);
    const int look = shoes_look(racer);
    if (look && active && state == 5 && shoes_flight_boost(racer)) boost = 1;  /* flight: the boost pose, full jets */
    if (look) flight = 0;
    JetStride h = jet_stride[0][ri];
    if (super && !look) {
        /* Native skates use their own sample position, not the retargeted dash clock. */
        unsigned clip = ld32(racer + 0x760u);
        unsigned count = clip < SKATE_CLIPS ? g_skate_samples[clip] : 0;
        h.ride = count > 1 && state == 5 && !flight && !boost &&
                 (clip == 1 || clip == 2 || clip == 3 || clip == 5) && !(flags & 0x1003u);
        h.phase = h.ride ? skate_position(racer, clip, ldf32(racer + 0x770u))/(count-1) : 0;
        /* Track progress of the native clock, including slow playback. */
        JetStride prev = jet_stride[0][ri];
        float delta = h.phase - prev.phase;
        if (delta < -.5f) delta += 1;
        h.rate = h.ride && prev.ride && step - prev.step == 1 && delta >= 0 && delta < .1f
                   ? prev.rate + .2f*(delta - prev.rate) : (h.ride ? 1.f/(count-1) : 0);
        if (prev.step == step) h.rate = prev.rate;
        h.step = step;
        jet_stride[0][ri] = h;
    }
    int skate = active && state == 5 && !flight && !boost && speed > 8 && h.ride && h.step == step;
    float pace = fminf(speed/160, 1), start = fminf(1, fmaxf(0,(speed-8)/25));
    float gain = start*(.42f+.58f*pace);
    if (!ri && air_log() && !(step % 30))
        rt_log("[jets] step %u state %u anim %u phase %.3f speed %.0f skate %d boost %d flight %d",
               step, state, ld32(racer+0x764u), h.phase, speed, skate, boost, flight);
    if (p) jet_audio_step(ri, step, h.phase, h.rate, gain, skate, boost);
    for (unsigned side = 0; side < 2; ++side) {
        Mtx transform;
        unsigned mode = side;
        m_mul(transform, view, air_shoe_skin[side]);
        if (p) {
            float puff = 0, power = 0;
            if (boost) power = .97f;
            else if (flight) power = .30f+.32f*pace;
            else if (skate) {
                /* The foot marker starts the push. The toe event peaks a few samples later. */
                float thrust = jet_pulse(h.phase, p->toe[side], .22f);
                power = gain*(.47f+.39f*thrust);
                puff = gain*jet_pulse(h.phase, p->toe[side], .085f);
            } else if (active && (air || rail)) power = gain*(air ? .24f : .14f);
            else if (active && state == 5) power = gain*.12f;
            mode = jet_flags(side, step, power, puff) |
                   (super && ld32(racer + 0xB98u) ? JET_GOLD : 0);
        } else mode |= flags & 0x400u ? 2u : shoes_race_started() && speed > 15 ? 4u : 0;
        gx_air_shoe_lit(&transform[0][0], mode, &air_shoe_bend[side][0][0], (unsigned)ri);
    }
}

void rr_anim_menu_air_shoes(uint32_t racer, uint32_t palette, uint32_t view_address) {
    if (!air_shoe_show || racer != air_shoe_racer || (!soap_show && !air_feet(racer))) return;
    for (unsigned side = 0; side < 2; ++side) {
        int slot = g_nodes.pal[62 + 5 * side];
        if (slot < 0) continue;
        Mtx shoe;
        const Armed* A = g_menu_obj ? &g_arm[g_menu_slot] : NULL;
        if (A && A->np > slot && A->lo == (palette & 0x3FFFFFFFu)) memcpy(shoe, &A->ov[slot * 12], sizeof shoe);
        else m_load(shoe, palette + 0x30u * (uint32_t)slot);
        gx_air_shoe(&shoe[0][0], soap_show ? SHOE_SOAP | (soap_show == 2 ? SHOE_USUAL : 0) | side : bike_gear_on(racer) ? side : (unsigned)jet_preview((racer - GAME_PLAYERS)/GAME_PLAYER_SIZE, side), &air_shoe_bend[side][0][0]);
        if (getenv("SR_AIR_SHOE_DIAG")) {
            Mtx view, computed, joint, native;
            m_load(view, view_address);
            m_mul(computed, view, air_shoe_skin[side]);
            float error = 0;
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 4; ++col)
                    error = fmaxf(error, fabsf(computed[row][col] - shoe[row][col]));
            int ankle = 62 + 5 * (int)side;
            Mtx inverse_bind, bind;
            m_load(inverse_bind, g_nodes.node_ea[ankle] + 0x30u);
            if (m_inv(bind, inverse_bind)) {
                m_mul(joint, shoe, bind);
                gx_air_shoe(&joint[0][0], 11, NULL);
                m_mul(native, view, g_gw[ankle]);
                gx_air_shoe(&native[0][0], 8, NULL);
                m_mul(joint, view, g_mw[ankle]);
                gx_air_shoe(&joint[0][0], 9, NULL);
            }
            for (int node = ankle + 1; node <= ankle + 2; ++node) {
                m_mul(joint, view, g_mw[node]);
                gx_air_shoe(&joint[0][0], 10, NULL);
            }
            const float (*jets)[3] = gear_air_jets(side);
            if (jets) {
                memcpy(joint, shoe, sizeof joint);
                for (int row = 0; row < 3; ++row)
                    for (int col = 0; col < 3; ++col)
                        joint[row][3] += shoe[row][col] * jets[0][col];
                gx_air_shoe(&joint[0][0], 11, NULL);
            }
            if (vi_field_count() % 10 == 0)
                rt_log("[airshoe-diag] VI %u side %u ankle %d slot %d palette vs view*pose*bind %.7g shoe view-space translation (%.4f %.4f %.4f)",
                       vi_field_count(), side, ankle, slot, error, shoe[0][3], shoe[1][3], shoe[2][3]);
        }
    }
    air_shoe_show = sonic_jets = 0;
}

static void win_open(const Armed* A);
/* Our pose (g_mw against the game's g_gw, model matrix X) armed for one draw of obj: its palette entries and rigid nodes are
 * swapped on the way to the GPU (rr_anim_gx_pos, rr_anim_read). Guest memory is not touched. */
/* 1 = this racer's body hangs rigid parts on joints that also have a palette entry (a re-fitted body: an added
 * character on Running Shoes), so the loads of those joints' matrices are replaced too */
static int g_arm_all_nodes;
static int arm_pose(Armed* A, uint32_t obj, uint32_t palette, Mtx X) {
    int n = g_nodes.n;
    /* the palette */
    int np = (int)ld32(obj + 0x34u);
    if (np <= 0 || np > RR_MAX_NODES) return 0;
    A->by_palette_value = g_arm_all_nodes;
    if (getenv("SR_SONICWHY") && A == &g_arm[0] && ld32(STEP_COUNTER) % 30u == 0 && n > 32) {
        Mtx gi, rel4, rel31;  /* our joints against the game's root: the same for every body on this skeleton */
        if (m_inv(gi, g_mw[3])) {
            m_mul(rel4, gi, g_mw[4]);
            m_mul(rel31, gi, g_mw[31]);
            {
                Mtx r32, r33, r41, r42;
                m_mul(r32, gi, g_mw[32]); m_mul(r33, gi, g_mw[33]); m_mul(r41, gi, g_mw[41]); m_mul(r42, gi, g_mw[42]);
                rt_log("[sonicwhy] step %u arms: L upper %.2f %.2f %.2f fore %.2f %.2f %.2f hand at %.2f %.2f %.2f; R upper %.2f %.2f %.2f fore %.2f %.2f %.2f", ld32(STEP_COUNTER),
                       rel31[0][0], rel31[1][0], rel31[2][0], r32[0][0], r32[1][0], r32[2][0], r33[0][3], r33[1][3], r33[2][3],
                       r41[0][0], r41[1][0], r41[2][0], r42[0][0], r42[1][0], r42[2][0]);
            }
            {
                rt_log("[sonicwhy] step %u game pose: node0 q %.2f %.2f %.2f %.2f, node1 q %.2f %.2f %.2f %.2f, node3 q %.2f %.2f %.2f %.2f, animation %u, state %u", ld32(STEP_COUNTER),
                       g_game_pose.q[0][0], g_game_pose.q[0][1], g_game_pose.q[0][2], g_game_pose.q[0][3], g_game_pose.q[1][0], g_game_pose.q[1][1], g_game_pose.q[1][2], g_game_pose.q[1][3],
                       g_game_pose.q[3][0], g_game_pose.q[3][1], g_game_pose.q[3][2], g_game_pose.q[3][3], ld32(GAME_PLAYERS + 0x764u), ld8(GAME_PLAYERS + 0x1034u));
                Mtx g0, o3, q3, o4, q4;  /* against the skeleton's root (node 0): ours and the game's body and hips */
                if (m_inv(g0, g_gw[0])) {
                    m_mul(o3, g0, g_mw[3]); m_mul(q3, g0, g_gw[3]); m_mul(o4, g0, g_mw[4]); m_mul(q4, g0, g_gw[4]);
                    rt_log("[sonicwhy] step %u roots: body ours x %.2f %.2f %.2f z %.2f %.2f %.2f, game x %.2f %.2f %.2f z %.2f %.2f %.2f; hips ours x %.2f %.2f %.2f z %.2f %.2f %.2f, game z %.2f %.2f %.2f", ld32(STEP_COUNTER),
                           o3[0][0], o3[1][0], o3[2][0], o3[0][2], o3[1][2], o3[2][2], q3[0][0], q3[1][0], q3[2][0], q3[0][2], q3[1][2], q3[2][2],
                           o4[0][0], o4[1][0], o4[2][0], o4[0][2], o4[1][2], o4[2][2], q4[0][2], q4[1][2], q4[2][2]);
                }
            }
            rt_log("[sonicwhy] step %u armed: hips x %.2f %.2f %.2f y %.2f %.2f %.2f; arm x %.2f %.2f %.2f at %.2f %.2f %.2f; game arm x %.2f %.2f %.2f", ld32(STEP_COUNTER),
                   rel4[0][0], rel4[1][0], rel4[2][0], rel4[0][1], rel4[1][1], rel4[2][1], rel31[0][0], rel31[1][0], rel31[2][0], rel31[0][3], rel31[1][3], rel31[2][3],
                   g_gw[31][0][0], g_gw[31][1][0], g_gw[31][2][0]);
        }
    }
    for (int k = 0; k < np * 12; k++) A->ov[k] = A->pal[k] = ld32(palette + 4u * (uint32_t)k);
    for (int i = 0; i < n; i++) {
        int pi = g_nodes.pal[i];
        if (pi < 0 || pi >= np) continue;
        Mtx f, ib;
        if (g_nodes.flags[i] & 8u) m_mul(f, X, g_mw[i]);
        else {
            m_load(ib, g_nodes.node_ea[i] + 0x30u);
            m_mul(f, X, g_mw[i]);
            m_mul(f, f, ib);
        }
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) memcpy(&A->ov[pi * 12 + r * 4 + k], &f[r][k], 4);
    }
    if (getenv("SR_RRANIM_PALCHECK")) {  /* our palette formula on the game's own pose must give the game's palette */
        static uint32_t done_obj; static int done;
        if (obj != done_obj && done++ < 4) {
            done_obj = obj;
            rt_log("[palcheck] object %08X, %d nodes, %d palette entries, menu flag %u", obj, n, np, ld32(GAME_MENU_FLAG));
            for (int i = 0; i < n; i++) {
                int pi = g_nodes.pal[i];
                if (pi < 0 || pi >= np) continue;
                Mtx f, ib;
                if (g_nodes.flags[i] & 8u) m_mul(f, X, g_gw[i]);
                else { m_load(ib, g_nodes.node_ea[i] + 0x30u); m_mul(f, X, g_gw[i]); m_mul(f, f, ib); }
                float err = 0;
                for (int r = 0; r < 3; r++)
                    for (int k = 0; k < 4; k++) {
                        float gv;
                        memcpy(&gv, &A->pal[pi * 12 + r * 4 + k], 4);
                        float e = fabsf(gv - f[r][k]);
                        if (e > err) err = e;
                    }
                rt_log("[palcheck] node %d palette %d flags %08X err %.5f", i, pi, g_nodes.flags[i], err);
            }
            int used[RR_MAX_NODES] = {0};
            for (int i = 0; i < n; i++) if (g_nodes.pal[i] >= 0 && g_nodes.pal[i] < np) used[g_nodes.pal[i]]++;
            for (int k = 0; k < np; k++) if (used[k] != 1) rt_log("[palcheck] palette %d is used by %d nodes", k, used[k]);
        }
    }
    A->nr = 0;
    for (int i = 0; i < n && A->nr < RR_MAX_NODES; i++) {
        if (g_nodes.pal[i] >= 0 && !g_arm_all_nodes) continue;
        Mtx gv, ov;
        m_mul(gv, X, g_gw[i]);
        m_mul(ov, X, g_mw[i]);
        int same = 1;  /* a node our pose leaves where the game has it needs no entry */
        for (int r = 0; r < 3 && same; r++)
            for (int k = 0; k < 4; k++)
                if (fabsf(gv[r][k] - ov[r][k]) > 1e-5f * (1.0f + fabsf(gv[r][k]))) { same = 0; break; }
        if (same) continue;
        /* Ambiguous: the game's matrix of this node equals the model's own matrix (X) or that of a node our pose leaves
         * where the game has it. A load of that value may be either; the meshes the game skins on the CPU are drawn
         * with the model's matrix, and the root (node 3, the game's identity) matched it, so those meshes were moved
         * twice: the back quills dropped away from the head (2026-12-05). Such loads keep the game's matrix. */
        int amb = 1;
        for (int r = 0; r < 3 && amb; r++)
            for (int k = 0; k < 4; k++)
                if (fabsf(gv[r][k] - X[r][k]) > 1e-4f * (1.0f + fabsf(X[r][k]))) { amb = 0; break; }
        for (int j = 0; j < n && !amb; j++) {
            if (j == i) continue;
            int eq = 1, un = 1;
            for (int r = 0; r < 3 && (eq || un); r++)
                for (int k = 0; k < 4; k++) {
                    if (fabsf(g_gw[j][r][k] - g_gw[i][r][k]) > 1e-4f * (1.0f + fabsf(g_gw[i][r][k]))) eq = 0;
                    if (fabsf(g_gw[j][r][k] - g_mw[j][r][k]) > 1e-5f * (1.0f + fabsf(g_gw[j][r][k]))) un = 0;
                }
            amb = eq && un;
        }
        if (amb) continue;
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) {
                A->rg[A->nr][r * 4 + k] = gv[r][k];
                memcpy(&A->ro[A->nr][r * 4 + k], &ov[r][k], 4);
            }
        A->nr++;
    }
    A->lo = palette & 0x3FFFFFFFu;
    A->hi = A->lo + 0x30u * (uint32_t)np;
    A->step = ld32(STEP_COUNTER);
    A->np = np;
    g_rr_override = 1;
    win_open(A);
    return 1;
}

/* Shadow's Shoes, flying off a flight ramp or boosting with the wings chosen: the wings (running-shoes/Shadow/wings/
 * character.glb, brought by the player) on his chest joint, opening in a fifth of a second, held still while they are out and
 * folding away after (user, 2026-12-24) */
static void shadow_wings(const Mtx X, int ri, int out) {
    void gx_custom_racer_set(unsigned racer, const char* character, const char* gear);
    void gx_custom_racer(const float* board, const float* ground, unsigned racer, int anim_id, float time);
    static uint32_t last[8], from[8];
    static float amount[8];
    static uint8_t boost[8];
    const uint32_t step = ld32(STEP_COUNTER);
    if (ri < 0 || ri >= 8 || g_nodes.n <= 8) return;
    if (out) boost[ri] = !shadow_flying(GAME_PLAYERS + (uint32_t)ri * GAME_PLAYER_SIZE);
    if (step - last[ri] > 8u) amount[ri] = 0.0f;  /* not seen for a while, another race */
    if (out && amount[ri] <= 0.0f) { from[ri] = step; gx_custom_racer_set((unsigned)ri, "running-shoes/Shadow/wings", ""); }
    if (step != last[ri]) amount[ri] += out ? 1.0f / 12.0f : -1.0f / 9.0f;
    last[ri] = step;
    amount[ri] = amount[ri] < 0.0f ? 0.0f : amount[ri] > 1.0f ? 1.0f : amount[ri];
    if (amount[ri] <= 0.0f) return;
    float k = amount[ri];
    k = k * k * (3.0f - 2.0f * k);
    Mtx ib, at, m;
    m_load(ib, g_nodes.node_ea[8] + 0x30u);
    for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) ib[r][c] *= k;  /* about the joint */
    m_mul(at, X, g_mw[8]);
    m_mul(m, at, ib);
    /* motion-map.ini: 0 = held wide open in flight, 1 = held closer and further back in a boost */
    gx_custom_racer(&m[0][0], &m[0][0], (unsigned)ri, boost[ri], (float)(step - from[ri]) / 60.0f);
}
/* An added bike under its rider (placed by bike_build) */
static void bike_send(const Mtx X, int ri, uint32_t racer) {
    void custom_bike_send(int ri, const char* gear, const float* view, float spin, float steer);
    const char* gear = custom_gear_for(ri);
    Mtx m;
    if (!gear || g_nodes.n <= 2) return;
    m_mul(m, X, g_bike_at[ri]);
    const BikeFit* fit = bike_fit(racer);
    if (fit && fit->mech) { void custom_mech_send(int ri, const char* gear, const float* view, const float* in, int n); custom_mech_send(ri, gear, &m[0][0], (const float*)&g_bike_look[ri].mech, sizeof(MechIn) / 4); }
    else custom_bike_send(ri, gear, &m[0][0], g_bike_look[ri].spin, g_bike_look[ri].steer);
    bike_fire_send(racer, &X[0][0], &m[0][0]);
}
static Mtx g_mw_pose[RR_MAX_NODES];  /* g_mw before an added character's game model is collapsed */
void rr_anim_draw(uint32_t racer, uint32_t obj, uint32_t palette) {
    race_hands_racer = racer;
    if (air_shoe_racer != racer || air_shoe_object != obj) air_shoe_show = sonic_jets = 0;
    env_init();
    {   /* 2: an added character, the game's model is hidden; on one of the game's own gears only its body is */
        const char* registry_gear_model(int racer);
        const int idx = racer_index(racer), custom = custom_racer_on(idx);
        static int off = -1;
        if (off < 0) off = getenv("SR_CR_NOGEAR") != NULL;
        int registry_shoes_model_over(int racer);
        const int over = custom && registry_shoes_model_over(idx);  /* a model only worn: the game's body stays */
        int registry_shoes_model_keep(int racer);
        const int keep = over ? registry_shoes_model_keep(idx) : 0;  /* of the game's body under a worn model only this node's parts show */
        g_go_node = keep > 0 ? keep : GO_GEAR_NODE;
        g_gear_only = keep > 0 || (custom && !over && !off && !registry_gear_model(idx) && !ld32(GAME_MENU_FLAG));
        /* 3: its outline drawn round it as a thin dark aura (gx_render.c racer_outline): Shadow's Shoes in flight */
        /* 4: the thin coloured aura of a Chaos ability that can be used (chaos_shadow.c) */
        uint32_t chaos_aura(uint32_t racer);
        const uint32_t aura = chaos_aura(racer);
        gx_racer_tag(custom && !over && !g_gear_only ? 2u : aura ? 4u | aura : shadow_winged(racer) ? 3u : 1u);
    }
    int items_form(uint32_t racer);
    const int form = !ld32(GAME_MENU_FLAG) && items_form(racer);   /* a wisp's power has turned him into something else (items.c): neither he nor his gear is drawn, chaos_shadow.c sends the form */
    if (form) { g_gear_only = 0; gx_racer_tag(2u); }
    if (racer == GAME_PLAYERS) clip_log(racer, racer, 0);
    g_draws++;
    int ri = racer_index(racer);
    /* gold while he has rings; out of rings he is plain black Shadow until he collects more */
    gx_shadow_colors(ri >= 0 && shadow_board_hidden(racer) &&
                     (!shoes_race_started() || ld32(racer + 0xB98u) > 0) ? obj
                     : ri >= 0 && rr_emerald_age(racer) >= EMERALD_GOLD && !emerald_own(racer) ? 1u : 0);
    arm_clear();  /* nothing armed from an earlier draw may reach this one (shared palette buffer) */
    arm_refresh();
    const int psychic = ri >= 0 ? psychic_hold(racer) : 0;
    {   static int fxlog = -1; static int fxn;
        if (fxlog < 0) fxlog = getenv("SR_FXLOG") != NULL;
        if (fxlog && ri == 0 && (ld32(racer + 0xA28u) & 0x400u) && fxn++ < 6)
            rt_log("[fx] racer 0 boosting: effect %d (character %u), pose read %d", psychic, ld8(racer + GAME_RACER_CHARACTER), read_game(ri, obj));
    }
    const int psychic_only = psychic && !(wants(ri) || aura_only(racer) || custom_gear_for(ri));
    int chaos_gone(void);
    const int gone = chaos_gone();       /* a flash of Chaos Control to be seen: it comes into a player's view with his own racer */
    if (ri < 0 || !(wants(ri) || aura_only(racer) || custom_gear_for(ri) || psychic || gone)) return;
    Armed* A = &g_arm[ri];
    Capture* cap = &g_cap[ri];
    int rc = read_game(ri, obj);
    if (rc) {
        if (ri == 0) why(rc, obj);
        return;
    }
    int n = g_nodes.n;
    {   /* SR_ANIMREC=<file> (research, the animation comparison tool): once per game step, racer 0's animation id
         * (+0x764), state word (+0x1034) and the game's own local pose of every node. Record: "RRAR" header once
         * (node count, parents), then per step u32 step, anim, state, then n x (t3 q4 s3) floats. */
        static FILE* rec;
        static int tried;
        static uint32_t last_step = 0xFFFFFFFFu;
        if (!tried) { tried = 1; const char* p = getenv("SR_ANIMREC"); if (p) rec = fopen(p, "wb"); }
        uint32_t st = ld32(STEP_COUNTER);
        if (rec && ri == 0 && st != last_step) {
            if (last_step == 0xFFFFFFFFu) {
                uint32_t h[2] = {0x52414152u, (uint32_t)n};
                fwrite(h, 4, 2, rec);
                for (int i = 0; i < n; i++) { int32_t pa = g_nodes.parent[i]; fwrite(&pa, 4, 1, rec); }
            }
            last_step = st;
            uint32_t w[3] = {st, ld32(racer + 0x764u), ld32(racer + 0x1034u)};
            fwrite(w, 4, 3, rec);
            for (int i = 0; i < n; i++) {
                fwrite(g_game_pose.t[i], 4, 3, rec);
                fwrite(g_game_pose.q[i], 4, 4, rec);
                fwrite(g_game_pose.s[i], 4, 3, rec);
            }
            fflush(rec);
        }
    }

    /* X from the first node that has a palette entry and an invertible matrix */
    Mtx X;
    int have_x = 0;
    for (int i = 0; i < n && !have_x; i++) {
        int pi = g_nodes.pal[i];
        if (pi < 0) continue;
        Mtx ib, mib, inv, f;
        m_load(ib, g_nodes.node_ea[i] + 0x30u);
        if (g_nodes.flags[i] & 8u) memcpy(mib, g_gw[i], sizeof(Mtx));
        else m_mul(mib, g_gw[i], ib);
        if (!m_inv(inv, mib)) continue;
        m_load(f, palette + 0x30u * (uint32_t)pi);
        m_mul(X, f, inv);
        have_x = 1;
    }
    if (!have_x) { if (ri == 0) why(3, obj); return; }
    {   /* SR_FXLOG (research): racer 0's joints in view space, for gx_charge_aura.h's burning-prop log */
        extern float g_fx_dbg_nodes[80][3];
        extern int g_fx_dbg_n;
        static int fxlog = -1;
        if (fxlog < 0) fxlog = getenv("SR_FXLOG") != NULL;
        if (fxlog && ri == 0) {
            g_fx_dbg_n = n < 80 ? n : 80;
            for (int i = 0; i < g_fx_dbg_n; i++) {
                Mtx v;
                m_mul(v, X, g_gw[i]);
                for (int a = 0; a < 3; a++) g_fx_dbg_nodes[i][a] = v[a][3];
            }
        }
    }
    if (ri == 0) why(0, obj);
    if (gone) { void chaos_gone_send(uint32_t racer, const float at[3]); chaos_gone_send(racer, (const float[3]){X[0][3], X[1][3], X[2][3]}); }
    if (form || !(wants(ri) || aura_only(racer) || custom_gear_for(ri) || psychic)) return;
    Mtx base;
    memcpy(base, g_base, sizeof base);

    int built = g_built_obj == obj && g_built_ri == ri;
    g_built_obj = 0;
    if (!wants(ri)) {  /* aura only: the game's own pose stays */
        /* an added gear with its own model under a game-drawn racer: ours at the game's gear node (node 2) */
        const char* own_gear = n > 2 ? custom_gear_for(ri) : NULL;
        if (own_gear) {
            Mtx gv;
            m_mul(gv, X, g_gw[2]);
            custom_gear_send(ri, own_gear, &gv[0][0]);
        } else custom_gear_send(ri, NULL, NULL);
        {   /* an added gear whose boost is a Running Gear boost (gear.ini boost = running-gear): the shared boost
             * effect and the shock ring, as the Running Gear draws them below (2 = Shadow's colours) */
            int char_slots_gear_boost(uint32_t racer);
            const int look = char_slots_gear_boost(racer);
            if (look) {
                const int boosting = (ld32(racer + 0xA28u) & 0x400u) != 0;
                const int over = boost_fx_ended(ri, boosting, ld32(STEP_COUNTER));
                shock_ring_send(X, base, ri, racer);
                if (look == 2 || over >= 0) {
                    Mtx aura;
                    m_mul(aura, X, base);
                    gx_boost_aura(&aura[0][0], ld32(STEP_COUNTER), (unsigned)ri, look == 2 ? (boosting ? 2 : 3) : 0,
                                  (look == 2 ? 2u : 0u) | (over > 0 ? 8u : 0u));
                }
            }
        }
        intro_fire(X, base, ri, racer);
        if (psychic) {  /* an added character the game draws itself: its own effect (not Super Sonic's gold) */
            Mtx aura;
            m_mul(aura, X, base);
            gx_boost_aura(&aura[0][0], g_hold_light ? (uint32_t)g_hold_light : ld32(STEP_COUNTER), (unsigned)ri, 0, psychic == 3 ? (128u | (registry_flight_form(ri) ? 512u : rs_racer_row(racer) < 0 ? 0u : ld8(racer + 0x102Eu) >= 2 && rr_emerald_age(racer) < EMERALD_GOLD ? 256u | 1024u : 1024u)) : g_hold_fx == 2 ? 64u : g_hold_light ? 32u | 8388608u : 32u);  /* 256: on its Running Shoes at level 3 the boost flame is blue */
        }
        int ended = aura_only(racer) ? boost_fx_ended(ri, (ld32(racer + 0xA28u) & 0x400u) != 0, ld32(STEP_COUNTER)) : -1;
        if (ended >= 0) {  /* Super Sonic: boosting, or the shared effect is still fading out */
            Mtx aura;
            m_mul(aura, X, base);
            gx_boost_aura(&aura[0][0], ld32(STEP_COUNTER), (unsigned)ri, 1, 3u | (ended ? 8u : 0u));
        }
        return;
    }
    if (!built) build_pose(ri);
    const int custom = custom_racer_on(ri);
    int registry_shoes_model_over(int racer);
    const int worn = custom && registry_shoes_model_over(ri);
    {   /* SR_LEANLOG=1: how far a racer's joints lean forward from its own up, and its lowest toe over its own ground */
        static int lg = -1;
        static uint32_t last;
        if (lg < 0) lg = getenv("SR_LEANLOG") != NULL;
        Mtx bi, l;
        if (lg && ri == 0 && n > 68 && ld32(STEP_COUNTER) - last >= 3u && m_inv(bi, g_base)) {
            float a[6], low = 1e9f;
            static const int j[6] = {0, 1, 3, 4, 8, 9};
            last = ld32(STEP_COUNTER);
            for (int i = 0; i < 6; i++) { Mtx ib, s; m_load(ib, g_nodes.node_ea[j[i]] + 0x30u); m_mul(l, bi, g_mw[j[i]]); m_mul(s, l, ib); a[i] = atan2f(s[2][1], s[1][1]) * 57.29578f; }
            for (int i = 62; i < 69; i++) if (i != 65 && i != 66) { m_mul(l, bi, g_mw[i]); low = fminf(low, l[1][3]); }
            rt_log("[stick] %.2f pad %d %d %d %d held %X", air_stick(racer), (int8_t)ld8(ld32(racer) + 0x18), (int8_t)ld8(ld32(racer) + 0x19), (int8_t)ld8(ld32(racer) + 0x1A), (int8_t)ld8(ld32(racer) + 0x1B), ld32(ld32(racer) + 8));
            rt_log("[lean] step %u state %u flags %X kmh %.0f lean n0 %.0f n1 %.0f n3 %.0f hips %.0f chest %.0f head %.0f lowest %.3f", last, ld8(racer + 0x1034u), ld32(racer + 0xA28u), fabsf(ldf(racer + 0xAACu)) * 216.0f, a[0], a[1], a[2], a[3], a[4], a[5], low);
        }
    }
    if (custom && worn) memcpy(g_mw_pose, g_mw, sizeof g_mw[0] * (size_t)n);
    else if (custom) {
        const char* registry_gear_model(int racer);
        memcpy(g_mw_pose, g_mw, sizeof g_mw[0] * (size_t)n);  /* our pose, for a model that follows it (the Shoes) */
        memset(g_mw, 0, sizeof g_mw[0] * (size_t)n);  /* the game's model collapses to a point */
        /* on one of the game's own gears the gear node keeps the game's pose: its meshes are drawn (gear_only_begin) */
        if (n > GO_GEAR_NODE && !registry_gear_model(ri)) memcpy(g_mw[GO_GEAR_NODE], g_gw[GO_GEAR_NODE], sizeof g_mw[0]);
    }
    if (!custom || worn) race_jets(X, ri, racer, obj);
    if (!custom && bike_gear_on(racer)) bike_send(X, ri, racer);
    if (getenv("SR_RRANIM_FEET") && n > 68) {  /* diagnostics: ankles and toes, model space relative to the root base */
        Mtx bi, a1, a2, t1, t2;
        if (m_inv(bi, base)) {
            m_mul(a1, bi, g_mw[62]); m_mul(a2, bi, g_mw[67]); m_mul(t1, bi, g_mw[64]); m_mul(t2, bi, g_mw[69]);
            rt_log("[feet] step %u A ankle %.2f %.2f %.2f toe %.2f %.2f %.2f | B ankle %.2f %.2f %.2f toe %.2f %.2f %.2f",
                   ld32(STEP_COUNTER), a1[0][3], a1[1][3], a1[2][3], t1[0][3], t1[1][3], t1[2][3], a2[0][3], a2[1][3],
                   a2[2][3], t2[0][3], t2[1][3], t2[2][3]);
            {   /* heights of ankle, toe joint and toe end of both legs, and how far each toe joint's bone leans */
                Mtx j1, j2;
                m_mul(j1, bi, g_mw[63]); m_mul(j2, bi, g_mw[68]);
                rt_log("[feet] heights A %.3f %.3f %.3f B %.3f %.3f %.3f; ankle bone A %.2f %.2f %.2f toe bone A %.2f %.2f %.2f; ankle bone B %.2f %.2f %.2f toe bone B %.2f %.2f %.2f",
                       a1[1][3], j1[1][3], t1[1][3], a2[1][3], j2[1][3], t2[1][3], a1[0][0], a1[1][0], a1[2][0], j1[0][0], j1[1][0], j1[2][0],
                       a2[0][0], a2[1][0], a2[2][0], j2[0][0], j2[1][0], j2[2][0]);
            }
        }
    }

    if (g_check) {  /* the self-test: our rebuild of the game's own pose against the game's matrices */
        static Mtx chk[RR_MAX_NODES];
        static uint32_t logged;
        world(chk, &g_nodes, &g_game_pose, base, cap->matlist);
        float err = 0.0f;
        int worst = -1;
        for (int i = 0; i < n; i++)
            for (int r = 0; r < 3; r++)
                for (int k = 0; k < 4; k++) {
                    float d = fabsf(chk[i][r][k] - g_gw[i][r][k]);
                    if (d > err) { err = d; worst = i; }
                }
        if (logged++ % 120 == 0) rt_log("[rranim] self-test: %d nodes, largest difference %.5f (node %d)", n, err, worst);
    }
    dump_nodes(ri, obj);
    if (getenv("SR_RRANIM_STATS")) {
        static uint32_t k;
        if (k++ % 200 == 10) {
            static const int show[] = {4, 9, 33, 43, 63, 68};
            for (int j = 0; j < 6; j++) {
                int i = show[j];
                rt_log("[rranim] node %d game (%.3f %.3f %.3f) ours (%.3f %.3f %.3f)", i, g_gw[i][0][3], g_gw[i][1][3],
                       g_gw[i][2][3], g_mw[i][0][3], g_mw[i][1][3], g_mw[i][2][3]);
            }
            rt_log("[rranim] %u bone matrices replaced since the last report (pointer %u, value %u, other %u)",
                   g_xf_hits, g_ptr_hits, g_val_hits, g_misses);
            g_xf_hits = g_ptr_hits = g_val_hits = g_misses = 0;
        }
    }

    {   /* the start charge: a round, moving aura around the spinning character, made from the boost effect's own
         * pieces (gx_boost_fx.h, flag 16), in that character's effect colours */
        int shoes_charge_aura(uint32_t racer, uint32_t* packed);
        uint32_t charge;
        if (shoes_charge_aura(racer, &charge)) {  /* while charging, and briefly after GO (it disperses or goes out) */
            Mtx aura;
            m_mul(aura, X, base);
            /* 2048: the staged colours for everybody (user, 2026-12-24, first Blaze's, then "everyone's"): orange, blue in the
             * green area, all colours over it */
            gx_boost_aura(&aura[0][0], charge, (unsigned)ri, 0, (shadow_shoes_racer(racer) ? 2u : 0u) | 16u | 2048u);
        } else intro_fire(X, base, ri, racer);
    }
    if (psychic) {  /* the cyan hold around the attacker and around the racer it has caught */
        Mtx aura;
        m_mul(aura, X, base);
        gx_boost_aura(&aura[0][0], g_hold_light ? (uint32_t)g_hold_light : ld32(STEP_COUNTER), (unsigned)ri, 0, psychic == 3 ? (128u | (registry_flight_form(ri) ? 512u : rs_racer_row(racer) < 0 ? 0u : ld8(racer + 0x102Eu) >= 2 && rr_emerald_age(racer) < EMERALD_GOLD ? 256u | 1024u : 1024u)) : g_hold_fx == 2 ? 64u : g_hold_light ? 32u | 8388608u : 32u);  /* 256: on its Running Shoes at level 3 the boost flame is blue */
        static int shots = -1;
        static uint32_t last_shot;
        if (shots < 0) shots = getenv("SR_ATKSHOT") != NULL;  /* tests: pictures while a psychic attack is on */
        if (shots && ld32(STEP_COUNTER) - last_shot > 12u) {
            void overlay_request_screenshot(void);
            last_shot = ld32(STEP_COUNTER);
            overlay_request_screenshot();
            rt_log("[psychic] racer %d %s at step %u", ri, psychic == 1 ? "attacks" : "is held", last_shot);
        }
    }
    if (psychic_only) return;
    {
        const float* char_slots_shoes_rest(uint32_t racer);
        g_arm_all_nodes = 0;  /* not needed so far: a re-fitted body's parts load their palette entries by address */
        (void)char_slots_shoes_rest;
        if (getenv("SR_SONICWHY")) { static int told = -1; if (told != g_arm_all_nodes) { told = g_arm_all_nodes; rt_log("[sonicwhy] all joints replaced: %d (racer %d)", told, ri); } }
    }
    if (!arm_pose(A, obj, palette, X)) return;
    if (custom) {
        /* the added character stands on the game's board: its origin goes to node 1 of the racer skeleton (the
         * board's base: height and tilt; node 2 under it is the gear itself, which the intro moves to the hand) */
        Mtx m, g;
        /* the ground under the racer (on-foot clips): the skeleton's root, node 0. Its own turn counts: in the
         * intro before the countdown the game stands the racer up with it (the plain base left him lying flat) */
        if (n > 0) m_mul(g, X, g_gw[0]);
        else m_mul(g, X, base);
        if (n > 2) m_mul(m, X, g_gw[1]);
        else memcpy(m, g, sizeof m);
        {   /* the base racer's skeleton as posed this frame, relative to node 0, with each node's inverse bind
             * matrix: a character whose motion map says "follow" is drawn on it (gx_custom_racer.h) */
            void gx_custom_racer_pose(unsigned racer, unsigned nodes, const float* rel, const float* inv_bind);
            static float rel[160][12], ibm[160][12];
            Mtx r0;
            /* on its Running Shoes the model follows the pose the Shoes build (ours), read against the borrowed
             * skeleton's own joints; else the game's pose */
            int registry_shoes_model(int racer);
            const float* char_slots_shoes_rest(uint32_t racer);
            const int ours = registry_shoes_model(ri) && rs_racer_row(racer) >= 0;
            const float* own_ib = ours ? char_slots_shoes_rest(racer) : NULL;
            float char_slots_shoes_size(uint32_t racer);
            const float size = ours ? char_slots_shoes_size(racer) : 1.0f;
            if (size != 1.0f) for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) g[r][k] *= size;  /* from the ground under him */
            const Mtx* pose = ours ? g_mw_pose : g_gw;
            if (n > 0 && n <= 160 && m_inv(r0, pose[0])) {
                for (int i = 0; i < n; i++) {
                    Mtx t, ib;
                    m_mul(t, r0, pose[i]);
                    memcpy(rel[i], t, sizeof t);
                    if (g_nodes.flags[i] & 8u) { memset(ib, 0, sizeof ib); ib[0][0] = ib[1][1] = ib[2][2] = 1.0f; }
                    else m_load(ib, g_nodes.node_ea[i] + 0x30u);
                    if (own_ib && i < RR_SKATE_NODES && !(g_nodes.flags[i] & 8u)) memcpy(ib, own_ib + 12 * i, sizeof ib);
                    memcpy(ibm[i], ib, sizeof ib);
                }
                gx_custom_racer_pose((unsigned)ri, (unsigned)n, &rel[0][0], &ibm[0][0]);
            }
        }
        {   /* the figure's hair and skirt are blown about by its aura: the start charge (more with the needle), a boost */
            void gx_custom_racer_ruffle(unsigned racer, float amount);
            int shoes_charge_aura(uint32_t racer, uint32_t* packed);
            uint32_t packed = 0;
            float blow = 0;
            if (rs_racer_row(racer) >= 0 && shoes_charge_aura(racer, &packed) && ((packed >> 10) & 3u) == 1u) blow = 2.2f + 1.4f * (float)(packed & 255u) / 255.0f;  /* user, 2026-12-29: they have to flap */
            else if ((ld32(racer + 0xA28u) & 0x400u) && char_slots_boost_fx(racer)) blow = 0.45f;
            gx_custom_racer_ruffle((unsigned)ri, blow);
        }
        custom_racer_send(ri, racer, &m[0][0], &g[0][0]);
        if (!worn) {
            shock_ring_send(X, base, ri, racer);
            if (rs_racer_row(racer) >= 0) emerald_effects(X, base, ri, racer, rr_emerald_age(racer), 0);
            return;
        }
    }
    shock_ring_send(X, base, ri, racer);
    const int emerald = rr_emerald_age(racer), sword = n == SKATE_NODES ? excalibur_look(racer) : 0;
    const int armour = sword == 2 && emerald >= EMERALD_GOLD && rr_excalibur_ready();
    if (sword || (emerald >= EMERALD_GOLD && !emerald_own(racer) && rr_emerald_body() && n == SKATE_NODES)) {
        void gx_custom_racer_pose(unsigned racer, unsigned nodes, const float* rel, const float* inv_bind);
        static float rel[RR_MAX_NODES][12], ibm[RR_MAX_NODES][12];
        Mtx r0, at;
        if (m_inv(r0, g_mw_super[0])) {
            for (int i = 0; i < n; i++) {
                Mtx t, ib;
                m_mul(t, r0, g_mw_super[i]);
                memcpy(rel[i], t, sizeof t);
                m_load(ib, g_nodes.node_ea[i] + 0x30u);
                memcpy(ibm[i], ib, sizeof ib);
            }
            gx_custom_racer_pose((unsigned)ri, (unsigned)n, &rel[0][0], &ibm[0][0]);
            m_mul(at, X, g_mw_super[0]);
            if (armour || (!sword)) gx_boost_aura(&at[0][0], 0, (unsigned)ri, 0, 16384u | (armour ? 131072u : 0u));
            if (sword && (armour || !g_ball_now)) gx_boost_aura(&at[0][0], 0, (unsigned)ri, 0, 16384u | 262144u);
            if (armour && emerald < EXCALIBUR_FLY && rr_excalibur_intro(racer) >= 0) {  /* the sword's burst of light, flames behind his shoes */
                Mtx ib, w;
                m_load(ib, g_nodes.node_ea[43] + 0x30u);
                m_mul(w, g_mw_super[43], ib);
                m_mul(at, X, w);
                gx_boost_aura(&at[0][0], (uint32_t)emerald, (unsigned)ri, 0, 524288u);
                for (int side = 0; side < 2; side++) {
                    memcpy(w, base, sizeof w);
                    for (int r = 0; r < 3; r++) w[r][3] = g_mw_super[side ? 67 : 62][r][3];
                    m_mul(at, X, w);
                    gx_boost_aura(&at[0][0], (uint32_t)emerald | (uint32_t)side << 16, (unsigned)ri, 0, 524288u | 1048576u);
                }
            }
        }
    }
    emerald_effects(X, base, ri, racer, emerald, sword);
    const int shadow_aura = (super_shadow_racer(racer) && super_shadow_uses_default_model()) || emerald >= EMERALD_GOLD;
    const int air_shoes = shadow_shoes_racer(racer);
    const int boosting = (ld32(racer + 0xA28u) & 0x400u) != 0 || shoes_grind_boosting(racer);
    int char_slots_own_boost_fx(uint32_t racer);
    if (air_shoes) shadow_wings(X, ri, shadow_winged(racer));
    const int fx_user = air_shoes || (shoes_racer_on(racer) && !char_slots_own_boost_fx(racer)) || shadow_aura ||
                        aura_only(racer);
    const int ended = fx_user ? boost_fx_ended(ri, boosting, A->step) : -1;
    if (air_shoes || ended >= 0) {
        Mtx aura;
        m_mul(aura, X, base);
        /* the effect profile: 0 Sonic's Shoes (blue), 1 Super Shadow (gold), 2 Shadow's Shoes (its own colours) */
        gx_boost_aura(&aura[0][0], A->step, (unsigned)ri, air_shoes ? (boosting ? 2 : 3) : shadow_aura || aura_only(racer),
                      (air_shoes ? 2u : shadow_aura ? 1u : aura_only(racer) ? 3u : 0u) | (ended > 0 ? 8u : 0u));
    }
}

/* patches.txt: the racer's draw task returns (rr_anim_draw also calls it first: the next racer). The override ends: the matrix buffer is shared, and objects
 * drawn later (the stage, other racers, gimmicks) load their own matrices from the same addresses (2026-12-03: left
 * armed until the racer's next draw, they took Sonic's bones: floors, sky and objects drawn in the wrong places). */
static const uint32_t* g_last;
static int g_sub_state;
int g_rr_pipe;
static void arm_clear(void) {
    win_close();
    for (int r = 0; r < RR_RACERS; r++) g_arm[r].np = 0;
    g_rr_override = 0;
    g_last = NULL;
    g_sub_state = 0;
    g_rr_pipe = 0;
}
/* patches.txt: just before the Player Entry card's draws (81941434, 8194144C: obj r3, palette r4). The card's pose
 * (rr_anim_menu) is swapped in on the way to the GPU, like a racer's; the card's draw end puts it away. */
static Mtx g_menu_gems;
static int g_menu_gems_on;
void rr_anim_menu_draw(uint32_t obj, uint32_t palette) {
    static int ignored;
    if (!ignored++) {  /* the game's draw state: its cache of the last set GX state (801D2B30-801D2C88: counts, texture
                        * ids) and temporary draw matrices (801D2C88-801D2E10, incl. the inverse-transpose at 801D2D80).
                        * What the last drawn mesh left there depends on which meshes a device drew (Shadow's Air Shoes
                        * hide his stock shoes only where the file is present). Draw-only: left out of the checksums. */
        void ram_hash_ignore(uint32_t lo, uint32_t hi);
        ram_hash_ignore(0x801D2B30u, 0x801D2E10u);
    }
    if (g_menu_custom_obj && !((g_menu_custom_obj ^ obj) & 0x3FFFFFFFu)) {
        /* an added character's card: the model-to-view of the card root from the first skinned node (palette =
         * view * world * inverse bind), then our model on node 1 (the board base) and the game's draws hidden */
        g_menu_custom_obj = 0;
        for (int i = 0; i < g_nodes.n; i++) {
            int pi = g_nodes.pal[i];
            if (pi < 0) continue;
            Mtx ib, mib, inv, f, X, b, g;
            m_load(ib, g_nodes.node_ea[i] + 0x30u);
            if (g_nodes.flags[i] & 8u) memcpy(mib, g_menu_custom_gw[i], sizeof(Mtx));
            else m_mul(mib, g_menu_custom_gw[i], ib);
            if (!m_inv(inv, mib)) continue;
            m_load(f, palette + 0x30u * (uint32_t)pi);
            m_mul(X, f, inv);
            m_mul(b, X, g_menu_custom_gw[g_menu_custom_mode == 2 ? 2 : 1]);  /* the gear node / the board base */
            const int bike = g_menu_custom_mode == 2 && g_nodes.n == SKATE_NODES && bike_gear_on(GAME_PLAYERS + (uint32_t)g_menu_custom_seat * GAME_PLAYER_SIZE);
            if (bike) m_mul(b, X, g_bike_at[g_menu_custom_seat]);
            m_mul(g, X, g_menu_custom_gw[0]);  /* the card figure's root: where a standing character is put */
            memcpy(g_menu_custom_b, b, sizeof b);
            memcpy(g_menu_custom_g, g, sizeof g);
            if (g_menu_custom_mode == 1) gx_racer_tag(2u);
            g_menu_custom_on = g_menu_custom_mode;
            if (bike) {
                win_close();
                for (int r = 0; r < RR_RACERS; r++) g_arm[r].np = 0;
                if (arm_pose(&g_arm[g_menu_custom_seat], obj, palette, X)) g_menu_custom_on = 4;
            }
            break;
        }
        return;
    }
    if (!g_menu_obj || ((g_menu_obj ^ obj) & 0x3FFFFFFFu)) return;
    int n = g_nodes.n, have_x = 0;
    Mtx X;
    for (int i = 0; i < n && !have_x; i++) {
        int pi = g_nodes.pal[i];
        if (pi < 0) continue;
        Mtx ib, mib, inv, f;
        m_load(ib, g_nodes.node_ea[i] + 0x30u);
        if (g_nodes.flags[i] & 8u) memcpy(mib, g_gw[i], sizeof(Mtx));
        else m_mul(mib, g_gw[i], ib);
        if (!m_inv(inv, mib)) continue;
        m_load(f, palette + 0x30u * (uint32_t)pi);
        m_mul(X, f, inv);
        have_x = 1;
    }
    if (have_x && g_card_model && n > 0 && n <= 160) {
        /* our model follows the pose; the game's own figure is not drawn */
        void gx_custom_racer_pose(unsigned racer, unsigned nodes, const float* rel, const float* inv_bind);
        const float* char_slots_shoes_rest(uint32_t racer);
        const float* own_ib = char_slots_shoes_rest(GAME_PLAYERS + (uint32_t)g_menu_slot * GAME_PLAYER_SIZE);
        static float rel[160][12], ibm[160][12];
        Mtx r0, at;
        if (own_ib && m_inv(r0, g_mw[0])) {
            for (int i = 0; i < n; i++) {
                Mtx t, ib;
                m_mul(t, r0, g_mw[i]);
                memcpy(rel[i], t, sizeof t);
                if (g_nodes.flags[i] & 8u) { memset(ib, 0, sizeof ib); ib[0][0] = ib[1][1] = ib[2][2] = 1.0f; }
                else if (i < RR_SKATE_NODES) memcpy(ib, own_ib + 12 * i, sizeof ib);
                else m_load(ib, g_nodes.node_ea[i] + 0x30u);
                memcpy(ibm[i], ib, sizeof ib);
            }
            /* the other players' cards lie as far from the first as the game puts its own figure */
            memcpy(at, g_card_view, sizeof at);
            if (g_menu_slot > 0) { at[0][3] += X[0][3] + 0.904f; at[1][3] += X[1][3] + 0.241f; at[2][3] += X[2][3] + 4.5f; }
            m_mul(g_menu_custom_g, at, g_mw[0]);
            memcpy(g_menu_custom_b, g_menu_custom_g, sizeof g_menu_custom_b);
            gx_custom_racer_pose((unsigned)g_menu_slot, (unsigned)n, &rel[0][0], &ibm[0][0]);
            g_menu_custom_seat = g_menu_slot;
            g_menu_custom_on = 3;
            if (ability_on(g_menu_slot) == ABILITY_OWN_EMERALDS) { memcpy(g_menu_gems, g_menu_custom_g, sizeof g_menu_gems); g_menu_gems_on = 3; }
            gx_racer_tag(2u);
            return;
        }
    }
    win_close();
    for (int r = 0; r < RR_RACERS; r++) g_arm[r].np = 0;
    if (!have_x || !arm_pose(&g_arm[g_menu_slot], obj, palette, X)) return;
    static int logged;
    if (!logged++) rt_log("[rranim] Player Entry card pose drawn render-only (game memory untouched)");
    if (n == SKATE_NODES && ability_on(g_menu_slot) == ABILITY_EXCALIBUR) {  /* the sword in his hand */
        void gx_custom_racer_pose(unsigned racer, unsigned nodes, const float* rel, const float* inv_bind);
        static float rel[RR_MAX_NODES][12], ibm[RR_MAX_NODES][12];
        Mtx r0;
        if (m_inv(r0, g_mw[0])) {
            for (int i = 0; i < n; i++) {
                Mtx t, ib;
                m_mul(t, r0, g_mw[i]);
                memcpy(rel[i], t, sizeof t);
                m_load(ib, g_nodes.node_ea[i] + 0x30u);
                memcpy(ibm[i], ib, sizeof ib);
            }
            gx_custom_racer_pose((unsigned)g_menu_slot, (unsigned)n, &rel[0][0], &ibm[0][0]);
            m_mul(g_menu_gems, X, g_mw[0]);
            g_menu_gems_on = 2;
        }
    }
    if (n > 0 && ability_on(g_menu_slot) == ABILITY_EMERALDS) {  /* he carries the emeralds: they circle him on his card */
        m_mul(g_menu_gems, X, g_mw[0]);
        g_menu_gems_on = 1;  /* after the figure: the game sets the card's projection in between */
    }
}
void rr_anim_menu_draw_end(void) {
    if (g_menu_custom_on) {
        const int mode = g_menu_custom_on;
        g_menu_custom_on = 0;
        if (mode == 3) {
            gx_racer_tag(0);
            void custom_racer_card_model(int seat, const char* model, const float* place);
            custom_racer_card_model(g_menu_custom_seat, g_card_model, &g_menu_custom_g[0][0]);
        } else if (mode == 2 || mode == 4) {
            custom_gear_send(g_menu_custom_seat, g_menu_custom_gear, &g_menu_custom_b[0][0]);
        }
        else {
            gx_racer_tag(0);
            custom_racer_card(g_menu_custom_seat, &g_menu_custom_b[0][0], &g_menu_custom_g[0][0]);
        }
    }
    if (!g_menu_obj) return;
    if (g_menu_gems_on == 2) gx_boost_aura(&g_menu_gems[0][0], 0, (unsigned)g_menu_slot, 0, 16384u | 262144u | 32768u);
    else if (g_menu_gems_on) gx_boost_aura(&g_menu_gems[0][0], (uint32_t)(ability_age(g_menu_slot) & 0xFFFF), (unsigned)g_menu_slot, 0, 8192u | 32768u | (g_menu_gems_on == 3 ? 4194304u : 0u));
    g_menu_gems_on = 0;
    g_menu_obj = 0;
    arm_clear();
    skin_close();
}
void rr_anim_draw_end(void) {
    /* this racer's only: the Player Entry card asks for it too, and after a race whose last racer was an added character on one of the
     * game's own gears every figure on the cards lost its body (user, 2026-12-29: "Silver invisible", Excalibur Sonic too) */
    g_gear_only = 0;
    dive_pose_end();
    gx_shadow_colors(0);
    gx_racer_tag(0);
    arm_clear();
    skin_detach();
}

/* The game's matrix cache (func_800526D8) loads a palette entry with GXLoadPosMtxImm(src, slot) 80034320, then
 * its inverse-transpose, built in a temp at 801D2D80, with GXLoadNrmMtxImm 80034370 (and GXLoadTexMtxImm
 * 800343F4 for environment maps). patches.txt calls these hooks at those entries; the XF write that follows
 * takes ours. */


/* The substitution happens as the game thread writes the command into the write-gather pipe (the GP parses
 * the FIFO later, on its own thread, long after the next hook): XF load byte 0x10, a header word
 * ((n - 1) << 16 | address), then n data words. g_sub holds the words to send instead. */
/* g_rr_pipe (above): gx_fifo.c calls rr_anim_pipe for every pipe write */
static uint32_t g_sub[12];
static uint32_t g_sub_keep;       /* bit k: send the game's word k (a texture matrix keeps its translation) */
static int g_sub_k, g_sub_n;
static uint32_t g_sub_want;       /* the number of words the load must carry */
static void sub_arm(uint32_t want) {
    g_sub_state = 1;
    g_sub_want = want;
    g_rr_pipe = 1;
}
int rr_anim_pipe(uint32_t* v, int size) {
    switch (g_sub_state) {
    case 1:  /* the XF load command byte */
        if (size == 1 && (*v & 0xFF) == 0x10) { g_sub_state = 2; return 0; }
        break;
    case 2:  /* the header */
        if (size == 4) {
            g_sub_n = (int)((*v >> 16) & 0xF) + 1;
            if ((uint32_t)g_sub_n == g_sub_want || (g_sub_want == 12 && g_sub_keep && g_sub_n == 8)) {
                g_sub_state = 3;
                g_sub_k = 0;
                return 0;
            }
        }
        break;
    case 3:  /* the data */
        if (size != 4) break;
        if (!(g_sub_keep >> g_sub_k & 1)) *v = g_sub[g_sub_k];
        if (++g_sub_k < g_sub_n) return 1;
        if (g_sub_want == 12 && !g_sub_keep) g_xf_hits++;
        g_sub_state = 0;
        g_rr_pipe = 0;
        return 1;
    }
    g_sub_state = 0;  /* anything else: the load did not come as expected, send the game's */
    g_rr_pipe = 0;
    return 0;
}

/* g_last (above): our entry of the last position load, for its normal matrix */
static const uint32_t TEMP_IT = 0x801D2D80u;

void rr_anim_gx_pos(uint32_t src) {
    g_last = NULL;
    g_sub_state = 0;
    g_rr_pipe = 0;
    if (!g_rr_override) return;
    src &= 0x3FFFFFFFu;
    for (int r = 0; r < RR_RACERS; r++) {
        Armed* A = &g_arm[r];
        if (!A->np || src < A->lo || src >= A->hi || (src - A->lo) % 0x30u) continue;
        g_last = &A->ov[(src - A->lo) / 4u];
        memcpy(g_sub, g_last, 48);
        g_sub_keep = 0;
        sub_arm(12);
        g_ptr_hits++;
        return;
    }
    for (int r = 0; r < RR_RACERS; r++) {  /* a rigid part: the scratch matrix equals the game's view x node */
        Armed* A = &g_arm[r];
        if (!A->np || !A->nr) continue;
        float m[12];
        for (int k = 0; k < 12; k++) {
            uint32_t w = ld32(0x80000000u | (src + 4u * (uint32_t)k));
            memcpy(&m[k], &w, 4);
        }
        for (int j = 0; j < A->nr; j++) {
            int k = 0;
            while (k < 12 && fabsf(m[k] - A->rg[j][k]) <= 1e-3f * (1.0f + fabsf(A->rg[j][k]))) k++;
            if (k < 12) continue;
            g_last = A->ro[j];
            memcpy(g_sub, g_last, 48);
            g_sub_keep = 0;
            sub_arm(12);
            g_val_hits++;
            return;
        }
    }
    for (int r = 0; r < RR_RACERS; r++) {
        /* a re-fitted body's rigid parts keep their points in the model's space, so the game draws them with the same
         * matrix as that joint's palette entry, built in the scratch matrix: its value is one of the game's entries */
        Armed* A = &g_arm[r];
        if (!A->np || !A->by_palette_value) continue;
        float m[12];
        for (int k = 0; k < 12; k++) {
            uint32_t w = ld32(0x80000000u | (src + 4u * (uint32_t)k));
            memcpy(&m[k], &w, 4);
        }
        for (int j = 0; j < A->np; j++) {
            int k = 0;
            for (; k < 12; k++) {
                float g;
                memcpy(&g, &A->pal[j * 12 + k], 4);
                if (!(fabsf(m[k] - g) <= 1e-3f * (1.0f + fabsf(g)))) break;
            }
            if (k < 12) continue;
            g_last = &A->ov[j * 12];
            memcpy(g_sub, g_last, 48);
            g_sub_keep = 0;
            sub_arm(12);
            g_val_hits++;
            return;
        }
    }
    g_misses++;
    {   /* SR_RRANIM_WHY: the first loads during an armed draw that are not palette entries */
        static int on = -1, n;
        if (on < 0) on = getenv("SR_RRANIM_WHY") != NULL;
        if (on) {  /* SR_RRANIM_WHY=2: every distinct value once, with the hits so far */
            static float seen[64][3]; static int nseen;
            float t3[3];
            for (int k = 0; k < 3; k++) { uint32_t w = ld32(0x80000000u | (src + 4u * (uint32_t)(4 * k + 3))); memcpy(&t3[k], &w, 4); }
            int known = 0;
            for (int j = 0; j < nseen; j++) known |= fabsf(seen[j][0] - t3[0]) + fabsf(seen[j][1] - t3[1]) + fabsf(seen[j][2] - t3[2]) < 1e-4f;
            if (!known && nseen < 64 && ld32(STEP_COUNTER) > 500) {
                memcpy(seen[nseen++], t3, sizeof t3);
                rt_log("[rranim] miss %d at step %u: src %08X t %.3f %.3f %.3f (hits: pointer %u, value %u)", nseen, ld32(STEP_COUNTER), src, t3[0], t3[1], t3[2], g_ptr_hits, g_val_hits);
            }
        }
        if (on && n < 40) {
            n++;
            uint32_t ml = g_cap[0].matlist & 0x3FFFFFFFu;
            rt_log("[rranim] miss: src %08X (palette %08X-%08X, matrix list %08X, list node %d)", src, g_arm[0].lo,
                   g_arm[0].hi, ml, src >= ml && (src - ml) % 0x30u == 0 ? (int)((src - ml) / 0x30u) : -1);
            float m[12];
            for (int k = 0; k < 12; k++) { uint32_t w = ld32(0x80000000u | (src + 4u * (uint32_t)k)); memcpy(&m[k], &w, 4); }
            rt_log("[rranim]   scratch t %.3f %.3f %.3f  row0 %.3f %.3f %.3f", m[3], m[7], m[11], m[0], m[1], m[2]);
            for (int j = 0; j < g_arm[0].nr && j < 6; j++)
                rt_log("[rranim]   rigid %d game t %.3f %.3f %.3f  row0 %.3f %.3f %.3f", j, g_arm[0].rg[j][3],
                       g_arm[0].rg[j][7], g_arm[0].rg[j][11], g_arm[0].rg[j][0], g_arm[0].rg[j][1], g_arm[0].rg[j][2]);
        }
    }
}

/* the normal (or environment texture) matrix that follows: the inverse-transpose of ours */
static void pend_it(uint32_t src, int tex) {
    g_sub_state = 0;
    g_rr_pipe = 0;
    if (!g_last || (src & 0x3FFFFFFFu) != (TEMP_IT & 0x3FFFFFFFu)) return;
    Mtx m, inv;
    memcpy(m, g_last, 48);
    if (!m_inv(inv, m)) return;
    float it[3][3];
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 3; k++) it[r][k] = inv[k][r];  /* transpose */
    if (tex) {
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) memcpy(&g_sub[r * 4 + k], k < 3 ? &it[r][k] : &it[r][0], 4);
        g_sub_keep = 0x888;  /* words 3, 7, 11: the game's translation */
        sub_arm(12);
    } else {
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 3; k++) memcpy(&g_sub[r * 3 + k], &it[r][k], 4);
        g_sub_keep = 0;
        sub_arm(9);
    }
}
void rr_anim_gx_nrm(uint32_t src) { pend_it(src, 0); }
void rr_anim_gx_tex(uint32_t src) { pend_it(src, 1); }

/* Indexed loads: the GP reads the palette from guest RAM when it parses the command, later than the game thread
 * wrote it, so they are matched by stream position: a window [start, end) per armed draw (the bytes written while
 * it was armed) with a copy of the matrices. 16 windows: the GP is never that many racer draws behind. */
#include <stdatomic.h>
typedef struct {
    _Atomic uint64_t start, end;
    uint32_t lo, hi;
    uint32_t ov[RR_MAX_NODES * 12];
} Window;
static Window g_win[16];
static unsigned g_win_next;
static Window* g_win_open;
static void win_open(const Armed* A) {
    Window* W = &g_win[g_win_next++ & 15u];
    atomic_store_explicit(&W->end, 0, memory_order_release);  /* closed while it is rewritten */
    W->lo = A->lo;
    W->hi = A->hi;
    memcpy(W->ov, A->ov, sizeof(uint32_t) * 12u * (A->hi - A->lo) / 0x30u);
    atomic_store_explicit(&W->start, gx_stream_pos(), memory_order_relaxed);
    atomic_store_explicit(&W->end, UINT64_MAX, memory_order_release);
    g_win_open = W;
}
static void win_close(void) {
    if (!g_win_open) return;
    atomic_store_explicit(&g_win_open->end, gx_stream_pos(), memory_order_release);
    g_win_open = NULL;
}

/* gx_fifo.c (GP thread) */
int rr_anim_read(uint64_t pos, uint32_t pa, uint32_t* w) {
    static int logged;
    pa &= 0x3FFFFFFFu;
    for (int k = 0; k < 16; k++) {
        Window* W = &g_win[k];
        uint64_t end = atomic_load_explicit(&W->end, memory_order_acquire);
        if (pos >= end || pos < atomic_load_explicit(&W->start, memory_order_relaxed)) continue;
        if (pa < W->lo || pa >= W->hi) continue;
        *w = W->ov[(pa - W->lo) >> 2];
        if (!logged) { logged = 1; rt_log("[rranim] the GPU reads the racer's matrices through indexed loads too"); }
        return 1;
    }
    return 0;
}

/* ---- CPU skinning (hle.txt 8004EBCC). The game skins a model's multi-bone meshes on the CPU (called from the draw
 * task at 8180FC0C, before the draw) into a scratch arena (bump allocator: current pointer at r13-0x7728) and draws
 * them with one plain matrix, so the GPU palette override never reaches them. r4 = the object, r5 = a model-space
 * palette: one entry per palette index, world x inverse bind (world alone for flag-8 nodes).
 *
 * Render only: for an overridden racer the skinning runs twice. First with our palette; the arena bytes it wrote
 * are copied to a host buffer (a SkinWin). Then every input is put back (palette, arena bytes, the stack below r1,
 * the arena pointer, the registers) and the game's own skinning runs, so guest RAM ends byte-identical to the
 * game's. The GP's vertex fetch (gx_render.c) reads our copy for array bases inside a copied range, only for
 * commands between the skinning and the end of that racer's draw task (stream positions, like the matrix Windows). */
typedef struct {
    _Atomic uint64_t start, end;
    _Atomic int nseg;
    uint32_t lo[8], hi[8], off[8];  /* physical ranges, offset in data */
    uint8_t* data;
    uint32_t used;
} SkinWin;
enum { SW_N = 16, SW_BYTES = 192u << 10, SK_SNAP = 192u << 10, SK_STACK = 0x2000 };
static SkinWin g_sw[SW_N];
static unsigned g_sw_next;
static SkinWin* g_sw_open;
static uint32_t g_sw_obj;
_Atomic int g_rr_skin_any;

static void skin_close(void) {
    if (!g_sw_open) return;
    atomic_store_explicit(&g_sw_open->end, gx_stream_pos(), memory_order_release);
    g_sw_open = NULL;
}

/* A racer's skinned copy stays readable after his draw task: split screen (and online rooms, which run every view)
 * skins a racer once per frame and draws him once per view, and the second view read the game's own skinning: the
 * skating legs drawn with the Running Shoes body (user, 2026-12-19, "second screen"). The GP ends each copy at the
 * frame's picture copy (rr_anim_frame_copied), so the next frame, menus and other models never read it. */
static void skin_detach(void) { g_sw_open = NULL; }
void rr_anim_frame_copied(uint64_t pos) {  /* gx_render.c, GP thread: an EFB copy to the picture at stream pos */
    for (int k = 0; k < SW_N; k++) {
        SkinWin* W = &g_sw[k];
        uint64_t end = UINT64_MAX;
        if (atomic_load_explicit(&W->start, memory_order_relaxed) < pos)
            atomic_compare_exchange_strong_explicit(&W->end, &end, pos, memory_order_release, memory_order_relaxed);
    }
}

static SkinWin* skin_win(uint32_t obj) {
    if (g_sw_open && g_sw_obj == obj) return g_sw_open;
    skin_detach();  /* another model: the last one's copy stays readable until the picture copy */
    SkinWin* W = &g_sw[g_sw_next % SW_N];
    if (!W->data && !(W->data = malloc(SW_BYTES + 64))) return NULL;
    g_sw_next++;
    atomic_store_explicit(&W->end, 0, memory_order_release);  /* closed while it is rewritten */
    atomic_store_explicit(&W->nseg, 0, memory_order_relaxed);
    W->used = 0;
    atomic_store_explicit(&W->start, gx_stream_pos(), memory_order_relaxed);
    atomic_store_explicit(&W->end, UINT64_MAX, memory_order_release);
    g_sw_open = W;
    g_sw_obj = obj;
    atomic_store_explicit(&g_rr_skin_any, 1, memory_order_release);
    return W;
}

/* gx_render.c (GP thread, once per draw): an array at physical base, drawn by the command at stream position pos.
 * Returns our copy of base's bytes and the bytes left in that range (*len), or NULL: read guest RAM. */
const uint8_t* rr_anim_skin_map(uint64_t pos, uint32_t base, uint32_t* len) {
    for (int k = 0; k < SW_N; k++) {
        SkinWin* W = &g_sw[k];
        uint64_t end = atomic_load_explicit(&W->end, memory_order_acquire);
        if (pos >= end || pos < atomic_load_explicit(&W->start, memory_order_relaxed)) continue;
        int ns = atomic_load_explicit(&W->nseg, memory_order_acquire);
        for (int s = 0; s < ns; s++) {
            if (base < W->lo[s] || base >= W->hi[s]) continue;
            *len = W->hi[s] - base;
            return W->data + W->off[s] + (base - W->lo[s]);
        }
    }
    return NULL;
}

void f_8004EBCC_orig(Cpu* c);
/* Sonic's usual shoes have a lower, tighter cuff than the Soap Shoes: the red tongue of his Riders shoes, which his skin draws with the
 * shin, looked out of it (user, 2026-12-27). Every skin point of the shoe and its tongue in his rest pose is drawn in to the ankle, in
 * our copy of the skin. Its list of points: (u16 1, u16 count, address) in the arena's first words, three floats each. */
enum { TUCK_MAX = 2048 };
#define TUCK_BELOW 0.345f  /* the tongue ends here; the legs' next ring is at 0.39 */
#define TUCK_KEEP 0.35f   /* of its way from the ankle, so the leg stays round inside the cuff */
static uint8_t g_tuck[TUCK_MAX];  /* 1, 2 = to the ankle of node 62, 67 */
static uint32_t g_tuck_n;
static uint32_t tuck_points(uint32_t a0, uint32_t len, uint32_t* n) {
    a0 |= 0x80000000u;
    for (uint32_t o = 0; o + 8u <= len && o < 0x200u; o += 4u) {
        const uint32_t h = ld32(a0 + o), at = ld32(a0 + o + 4u);
        if (h >> 16 != 1u || (h & 0xFFFFu) < 200u || at < a0 || at + (h & 0xFFFFu) * 12u > a0 + len) continue;
        *n = h & 0xFFFFu;
        return at;
    }
    return 0;
}
static void tuck_find(uint32_t a0, uint32_t len) {
    uint32_t n = 0, at = tuck_points(a0, len, &n), k = 0;
    Mtx ib, b;
    g_tuck_n = 1;  /* asked */
    m_load(ib, g_nodes.node_ea[62] + 0x30u);
    if (!at || n > TUCK_MAX || !m_inv(b, ib)) { rt_log("[shoes] usual shoes: his skin's points not found"); return; }
    for (uint32_t i = 0; i < n; i++) {
        const float x = ldf32(at + 12u * i), y = ldf32(at + 12u * i + 4u);
        g_tuck[i] = y < TUCK_BELOW ? (x * b[0][3] > 0.0f ? 1 : 2) : 0;
        k += g_tuck[i] != 0;
    }
    g_tuck_n = n;
    rt_log("[shoes] usual shoes: %u of %u skin points tucked in", k, n);
}
static void tuck_in(uint32_t a0, uint32_t len) {
    uint32_t n = 0;
    const uint32_t at = tuck_points(a0, len, &n);
    if (!at || n != g_tuck_n) return;
    for (uint32_t i = 0; i < n; i++)
        if (g_tuck[i]) for (int r = 0; r < 3; r++) {
            const uint32_t p = at + 12u * i + 4u * (uint32_t)r;
            const float a = g_mw[g_tuck[i] == 1 ? 62 : 67][r][3];
            stf32(p, a + (ldf32(p) - a) * TUCK_KEEP);
        }
}
void hle_rr_skin(Cpu* c) {
    env_init();
    uint32_t obj = c->r[4];
    int ri = -1;
    for (int r = 0; r < RR_RACERS && ri < 0; r++)  /* a racer we animate, inside his draw task (captured since his last draw) */
        if (wants(r) && g_cap[r].obj && g_cap[r].frame == g_draws && ((g_cap[r].obj ^ obj) & 0x3FFFFFFFu) == 0) ri = r;
    {
        static int lg = -1; static unsigned cnt;
        if (lg < 0) lg = getenv("SR_SKINLOG") != NULL;
        if (lg && cnt++ < 4000)
            rt_log("[skinlog] skin obj %08X palette %08X lr %08X field %u ri %d", obj, c->r[5], (uint32_t)c->lr, vi_field_count(), ri);
    }
    /* A card posed in this very field (g_mw is set), never an old one: leaving the screen with START skips
     * the card's draw end, and the next figure loaded at that address was skinned with the old card's joints: Silver and
     * Excalibur Sonic were invisible (user, 2026-12-29). */
    const int card = ri < 0 && g_menu_skin && ((g_menu_skin ^ obj) & 0x3FFFFFFFu) == 0 && ld32(GAME_MENU_FLAG) && vi_field_count() - g_menu_skin_at <= 1u;
    if (ri < 0 && !card && g_menu_obj && ((g_menu_obj ^ obj) & 0x3FFFFFFFu) == 0 && getenv("SR_SKINLOG")) {
        static uint32_t said;
        if (said != obj) { said = obj; rt_log("[skinlog] obj %08X was a card's before (menu %u): the game skins it", obj, ld32(GAME_MENU_FLAG)); }
    }
    if (ri < 0 && !card) { f_8004EBCC_orig(c); return; }
    if (!card && super_shadow_racer(g_cap[ri].racer)) rr_flight_prepare(c);
    if (!card && (g_built_obj != obj || g_built_ri != ri)) {  /* our pose, before the game's skinning uses it */
        if (read_game(ri, obj)) { f_8004EBCC_orig(c); return; }
        build_pose(ri);
        g_built_obj = obj;
        g_built_ri = ri;
    }
    static uint32_t ours[RR_MAX_NODES * 12], save[RR_MAX_NODES * 12];
    static uint8_t snap[SK_SNAP], stk[SK_STACK];
    static int warned;
    uint32_t pal = 0x80000000u | c->r[5], np = 0;
    for (int i = 0; i < g_nodes.n; i++)
        if (g_nodes.pal[i] >= 0 && (uint32_t)g_nodes.pal[i] + 1u > np) np = (uint32_t)g_nodes.pal[i] + 1u;
    uint32_t ap = c->r[13] - 0x7728u, p0 = ld32(ap);
    uint32_t a0 = p0 & 0x03FFFFFFu, sp = c->r[1] & 0x03FFFFFFu, pp = c->r[5] & 0x03FFFFFFu;
    if (!np || a0 + SK_SNAP > GUEST_RAM_SIZE || sp < SK_STACK || sp > GUEST_RAM_SIZE || pp + 0x30u * np > GUEST_RAM_SIZE) {
        f_8004EBCC_orig(c);
        return;
    }
    for (uint32_t k = 0; k < np * 12u; k++) save[k] = ld32(pal + 4u * k);
    memcpy(ours, save, 0x30u * np);
    for (int i = 0; i < g_nodes.n; i++) {
        int pi = g_nodes.pal[i];
        if (pi < 0) continue;
        Mtx ib, m;
        m_load(ib, g_nodes.node_ea[i] + 0x30u);
        if (g_nodes.flags[i] & 8u) memcpy(m, g_mw[i], sizeof m);
        else m_mul(m, g_mw[i], ib);
        /* PS00's skinned body includes shoe panels. Fold only the foot influences
         * into the ankle inside the new cuff, in the temporary skin copy. */
        if (soap_show && air_shoe_show && obj == air_shoe_object &&
            (i == 62 || i == 63 || i == 67 || i == 68)) {
            int ankle = i < 65 ? 62 : 67;
            for (int r = 0; r < 3; ++r) {
                for (int j = 0; j < 3; ++j) m[r][j] *= .04f;
                m[r][3] = g_mw[ankle][r][3];
            }
        }
        memcpy(&ours[pi * 12], m, 48);
    }
    memcpy(snap, mem_phys(a0), SK_SNAP);
    memcpy(stk, mem_phys(sp - SK_STACK), SK_STACK);
    Cpu in = *c;
    uint64_t s0 = gx_stream_pos();

    const int tuck = soap_show == 2 && air_shoe_show && obj == air_shoe_object;
    if (tuck && !g_tuck_n) {  /* once: the skin in his rest pose, to know the points by their place */
        for (int i = 0; i < g_nodes.n; i++) {
            const int q = g_nodes.pal[i];
            Mtx b, v;
            if (q < 0) continue;
            m_load(b, g_nodes.node_ea[i] + 0x30u);
            if (!(g_nodes.flags[i] & 8u)) { memset(v, 0, sizeof v); v[0][0] = v[1][1] = v[2][2] = 1.0f; }
            else if (!m_inv(v, b)) memcpy(v, b, sizeof v);
            for (int k = 0; k < 12; k++) stf32(pal + 4u * (uint32_t)(q * 12 + k), v[k / 4][k % 4]);
        }
        f_8004EBCC_orig(c);
        tuck_find(a0, ld32(ap) - p0);
        memcpy(mem_phys(a0), snap, SK_SNAP); memcpy(mem_phys(sp - SK_STACK), stk, SK_STACK); st32(ap, p0); *c = in;
    }
    for (uint32_t k = 0; k < np * 12u; k++) st32(pal + 4u * k, ours[k]);
    f_8004EBCC_orig(c);  /* 1: our pose */
    uint32_t p1 = ld32(ap), len = p1 - p0;
    int ok = p1 >= p0 && len <= SK_SNAP && gx_stream_pos() == s0;
    if (ok && tuck) tuck_in(a0, len);
    if (ok && len) {
        SkinWin* W = skin_win(obj);
        int ns = W ? atomic_load_explicit(&W->nseg, memory_order_relaxed) : 8;
        if (ns < 8 && W->used + len <= SW_BYTES) {
            memcpy(W->data + W->used, mem_phys(a0), len);
            W->lo[ns] = a0;
            W->hi[ns] = a0 + len;
            W->off[ns] = W->used;
            W->used += (len + 63u) & ~63u;
            atomic_store_explicit(&W->nseg, ns + 1, memory_order_release);
        }
    }

    /* everything back as it was, then 2: the game's own skinning (guest RAM byte-identical) */
    for (uint32_t k = 0; k < np * 12u; k++) st32(pal + 4u * k, save[k]);
    memcpy(mem_phys(a0), snap, SK_SNAP);
    memcpy(mem_phys(sp - SK_STACK), stk, SK_STACK);
    st32(ap, p0);
    *c = in;
    f_8004EBCC_orig(c);
    if ((!ok || ld32(ap) != p1) && !warned) {
        warned = 1;
        rt_log("[rranim] skinning: unexpected (arena %08X -> %08X then %08X, GX bytes %d): the body keeps the game's pose",
               p0, p1, ld32(ap), (int)(gx_stream_pos() != s0));
    }
}
