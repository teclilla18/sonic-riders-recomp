/* Silver's telekinesis (docs/notes/silver-telekinesis.md): on his Running Gear the Power type acts at a distance.
 *
 * A racer with telekinesis (character.ini running_shoes_power = telekinesis, on its Running Gear) catches the
 * Power-type objects ahead of it. A caught object stands still (its task's update sees the game as paused) and is drawn with a
 * cyan rim; when the racer is near enough, the game's own collision pass is told the racer touches it, so the break
 * is the game's own, with its sounds and rewards. An object the racer passes is let go as it was. Everything is
 * decided from game memory, the same on every machine of a room. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "game_addrs.h"
#include "runtime.h"
#include "ppc.h"

#define TASK_LIST_HEAD 0x8021C30Cu  /* the game's task list: nodes linked through +0x08; +0x00 update function,
                                     * +0x10 work, +0x14 state (u8), +0x16 kind (u16) */
#define SCENE_STEP 0x8021BB64u      /* counts the scene's game steps */
#define R_POS      0x1E4u           /* racer position, three floats */
#define R_SPEED    0xAACu
#define R_STATE    0x1034u
#define R_COLL     0xA3Cu           /* the racer's collision object: +0x160 contacts, +0xA8 + 0x14 n the other's object (+0x8C its task) */
#define PASS_TABLE 0x819C7018u      /* the collision pass's numbers: +0x1E4 the least speed a Power type breaks things at */
#define GAME_PAUSED 0x8021BB88u     /* not 0: the stage's objects stand still (their tasks skip their movement) */

#define CATCH_DIST 38.0f   /* metres (200 km/h = 0.926 a step) */
#define REACH_DIST 14.0f
#define PASS_DIST  6.0f    /* let go once it is this far behind the racer */
#define LANE_DIST  9.0f   /* how far to the side of its way an object may be */
#define LEVEL_DIST 3.0f   /* how far above or below its line an object may be: its own road only */
#define HOLD_STEPS 300u
#define CARRY_DIST  26.0f  /* from here a held object comes to the racer and rides along ahead of it */
#define CARRY_AHEAD 10.0f
#define CARRY_MIN   8u     /* steps it rides along at least; a human racer lets go with its boost */
#define CARRY_CPU   50u    /* a computer racer lets go after this long */
#define CARRY_MAX   1200u  /* and anyone after 20 seconds */
#define R_ACTION    0xA28u /* bit 0x400: boosting */
#define HIT_DIST    4.5f   /* a thrown object this near a rival knocks it down */
#define FLY_STEPS   150u   /* ... for this long after the throw */
#define R_AIR       0x984u

/* kinds the racer's collision pass (fn 81888D3C) tests the Power bit for */
static int power_kind(unsigned k) {
    return k == 2080 || (k >= 5030 && k <= 5032) || k == 7020 || k == 7410 || k == 7420 || k == 12030 || k == 12520 ||
           (k >= 12560 && k <= 12565);
}
static int ram_ok(uint32_t a) { return a >= 0x80000000u && a < 0x81C00000u - 0x200u; }

typedef struct { uint32_t task, since, carry_since; float home[3]; uint8_t racer, tries, carried, target; } Held;
static struct { uint32_t task, step; } g_dud[8];  /* objects the game would not break when reached (not every one can be, at every moment): left alone for a while */
static unsigned g_ndud;
static Held g_held[32];
static struct { uint32_t task, step; uint8_t racer, live, target; float at[3]; } g_thrown[16];  /* target: the rival it flies at, 255 = none */  /* objects thrown a moment ago, on their way */
static int air_cost(void) {  /* SR_TK_COST=<air> (tests): what carrying one object costs; 2200 is 2 % of a full tank */
    static int cost = -1;
    if (cost < 0) { const char* e = getenv("SR_TK_COST"); cost = e ? atoi(e) : 2200; }
    return cost;
}
static int g_nheld;
static float g_pos[8][3], g_dir[8][3];  /* each racer's place a step ago and the way it moves */
static uint32_t g_pos_step[8];
static int g_paused;          /* a held object's update is running with GAME_PAUSED set */
static uint32_t g_pause_was;
static float g_nearest;  /* the nearest held object this step, metres (tests) */

uint32_t g_tk_threw;  /* the step of player 1's last throw (research) */
static int tk_log(void);
static uint32_t g_throw_step;  /* the step in which a racer's pass breaks an object for telekinesis */
static uint8_t g_throw_racer;
/* patches.txt: the game's break is running for an object thrown by telekinesis, not struck by the racer */
int silver_tk_throwing(uint32_t racer) {
    static int keep = -1;
    if (keep < 0) keep = getenv("SR_TK_FLASH") != NULL;
    const int on = g_throw_step == ld32(SCENE_STEP) && racer == GAME_PLAYERS + g_throw_racer * GAME_PLAYER_SIZE;
    if (on && tk_log()) rt_log("[tk] step %u the racer's own blow is left out (%s)", ld32(SCENE_STEP), keep ? "kept" : "skipped");
    return !keep && on;
}
static int tk_log(void) { static int on = -1; if (on < 0) on = getenv("SR_TKLOG") != NULL; return on; }
int char_slots_telekinesis(uint32_t racer);  /* char_slots.c */
static int tk_racer(uint32_t racer, unsigned n) {
    static int all = -1;
    if (all < 0) all = getenv("SR_TK_ALL") != NULL;  /* tests: player 1, whoever it is */
    return (all && n == 0) || char_slots_telekinesis(racer);
}
static int holdable(uint32_t task) {
    const uint32_t w = ld32(task + 0x10u);
    return power_kind(ld16(task + 0x16u)) && ld8(task + 0x14u) == 3u && ram_ok(w) && !ld8(w + 0x31u);
}
static Held* held_of(uint32_t task) {
    for (int i = 0; i < g_nheld; i++) if (g_held[i].task == task) return &g_held[i];
    return NULL;
}
static int carry_on(void) { static int on = -1; if (on < 0) { const char* e = getenv("SR_TK_CARRY"); on = e ? atoi(e) : 1; } return on; }
/* a carried object that was not broken after all goes back to where the game had it */
static void put_back(const Held* h) {
    const uint32_t w = ld32(h->task + 0x10u);
    if (!h->carried || !ram_ok(w)) return;
    for (unsigned a = 0; a < 3u; a++) stf32(w + 4u * a, h->home[a]);
}
static void let_go(Held* h, const char* why) {
    if (tk_log()) rt_log("[tk] step %u racer %u lets go of task %08X kind %u: %s", ld32(SCENE_STEP), h->racer, h->task, ld16(h->task + 0x16u), why);
    *h = g_held[--g_nheld];
}
int silver_tk_holding(void) { return g_nheld; }
/* shoes_gear.c (the racer's step): where thrown object k of racer me is, while it flies; -1 = no such object, 0 = not
 * flying (any more), 1 = at[] filled */
int silver_tk_thrown(unsigned me, unsigned k, float* at) {
    if (k >= 16u) return -1;
    if (!g_thrown[k].live || g_thrown[k].racer != me) return 0;
    const uint32_t t = g_thrown[k].task, w = ld32(t + 0x10u);
    if (ld32(SCENE_STEP) - g_thrown[k].step > FLY_STEPS || !ram_ok(w) || !power_kind(ld16(t + 0x16u)) || ld8(t + 0x14u) < 5u) {
        if (ld32(SCENE_STEP) - g_thrown[k].step > 3u) g_thrown[k].live = 0;  /* the break takes a step or two to show */
        return 0;
    }
    for (unsigned a = 0; a < 3u; a++) at[a] = ldf32(w + 4u * a);
    return 1;
}
void silver_tk_thrown_hit(unsigned k) {
    if (k < 16u) g_thrown[k].live = 0;
    if (tk_log()) rt_log("[tk] step %u a thrown object hits a rival", ld32(SCENE_STEP));
}
float silver_tk_hit_dist(void) { return HIT_DIST; }

void gx_tk_tag(unsigned on);  /* gx_fifo.c: the draws from here on belong to a held object */
/* patches.txt 800E2AA0: the update function the game is about to call for a task */
uint32_t silver_tk_update(uint32_t task, uint32_t fn) {
    if (!g_nheld) return fn;
    Held* h = held_of(task);
    if (!h) return fn;
    if (!holdable(task)) { let_go(h, "broken or gone"); return fn; }
    static int run = -1;
    if (run < 0) run = getenv("SR_TK_RUN") != NULL;  /* research: held objects keep moving */
    gx_tk_tag(1);
    if (!run && !g_paused) {  /* the object's own update sees the game as paused: it is drawn and can be hit, and does not move */
        g_paused = 1;
        g_pause_was = ld32(GAME_PAUSED);
        st32(GAME_PAUSED, 1u);
    }
    return fn;
}
/* patches.txt 800E2AA8: that call is over */
void silver_tk_updated(void) {
    gx_tk_tag(0);
    if (g_paused) { st32(GAME_PAUSED, g_pause_was); g_paused = 0; }
}

/* patches.txt 800E2AB4: the game's tasks have run. Where each held object is in every view's space goes to the renderer,
 * which finds the object's draws by it (gx_render.c tk_held_draw) */
#define CAM_VIEW 0x81A0583Cu  /* a view's matrix, three rows of four floats, 0x30 bytes each */
void gx_tk_point(unsigned slot, unsigned total, const float* at);  /* gx_fifo.c */
void silver_tk_views(void) {
    static int sent;
    if (!g_nheld) {
        if (sent) gx_tk_point(0, 0, NULL);
        sent = 0;
        return;
    }
    unsigned views = ld32(GAME_HUMAN_COUNT), n = 0;
    float at[16][6];
    static float rise = -1.0f;
    if (rise < 0.0f) { const char* e = getenv("SR_TK_RISE"); rise = e ? (float)atof(e) : 1.0f; }
    if (views < 1u || views > 4u) views = 1u;
    for (int i = 0; i < g_nheld && n + views <= 16u; i++) {
        const uint32_t w = ld32(g_held[i].task + 0x10u);
        if (!ram_ok(w)) continue;
        const float p[3] = {ldf32(w), ldf32(w + 4u), ldf32(w + 8u)};
        /* raised off the ground as in Silver's own games: up within a third of a second, then bobbing gently */
        const uint32_t age = ld32(SCENE_STEP) - g_held[i].since;
        const float in = age < 20u ? (float)age / 20.0f : 1.0f;
        const float up = rise * (in * in * (3.0f - 2.0f * in) + 0.12f * in * sinf((float)age * 0.09f + (float)i));
        for (unsigned v = 0; v < views; v++, n++)
            for (unsigned r = 0; r < 3u; r++) {
                const uint32_t row = CAM_VIEW + 0x30u * v + 0x10u * r;
                at[n][r] = ldf32(row) * p[0] + ldf32(row + 4u) * p[1] + ldf32(row + 8u) * p[2] + ldf32(row + 12u);
                at[n][3u + r] = ldf32(row + 4u) * up;
            }
    }
    for (unsigned k = 0; k < n; k++) gx_tk_point(k, n, at[k]);
    if (!n) gx_tk_point(0, 0, NULL);
    sent = 1;
}

/* shoes_gear.c (every racer's step): the air dash. In the air (jumping or falling), a press of jump throws a racer with
 * telekinesis forward: for a few steps it rides faster and does not fall. Once each time in the air; it costs air.
 * A computer racer does it by itself a moment into a fall. */
#define DASH_STEPS 36u     /* 0.6 s */
#define DASH_SPEED 0.45f   /* added to the racer's speed at the dash's height: 97 km/h; about 12 m further than without */
#define DASH_AIR   1650    /* 1.5 % of a full tank */
#define DASH_WAIT  10u     /* steps in the air before it can start (not with the jump's own press) */
static struct { uint8_t used, left, down, air, flew; float gave; } g_dash[8];
int silver_tk_floating(unsigned n) { return n < 8u && g_dash[n].left; }
void boost_hold_fly(uint32_t racer);  /* boost_hold.c: the view opens, picture only */
void silver_tk_float(uint32_t racer, unsigned n) {
    if (n >= 8u) return;
    static int force = -1;
    if (force < 0) force = getenv("SR_TK_DASH_ALL") != NULL;  /* tests: every racer with telekinesis dashes as a computer racer does */
    typeof(g_dash[0])* s = &g_dash[n];
    const unsigned st = ld8(racer + R_STATE);
    const uint32_t pad = ld32(racer);
    const int cpu = ld8(racer + 0xBCu) != 0 || force, down = !cpu && ram_ok(pad) && (ld32(pad + 8u) & 1u);
    const int press = down && !s->down;
    s->down = (uint8_t)down;
    if (s->left) {
        /* the added speed comes in over 6 steps, stays, and goes over the last 12; the racer does not fall meanwhile
         * (its fall eases away, and comes back gently at the end); the view opens as in a flight */
        const unsigned t = DASH_STEPS - s->left;
        const int over = st != 6u && st != 7u;
        float want = over ? 0.0f : t < 6u ? (float)(t + 1u) / 6.0f : s->left <= 12u ? (float)(s->left - 1u) / 12.0f : 1.0f;
        want *= DASH_SPEED;
        const float v = ldf32(racer + R_SPEED) + want - s->gave, vy = ldf32(racer + 0xAA4u), floor = s->left <= 12u ? -0.03f : 0.0f;
        stf32(racer + R_SPEED, v > 0.0f ? v : 0.0f);
        s->gave = want;
        if (!over && vy < floor) stf32(racer + 0xAA4u, vy + (floor - vy) * 0.4f);
        if (!over) boost_hold_fly(racer);
        s->left = over ? 0 : (uint8_t)(s->left - 1u);
        if (!s->left) s->gave = 0.0f;
        return;
    }
    /* a flight (states 0x12, 0x13) is its own way through the air: no dash in that time in the air */
    if (st == 0x12u || st == 0x13u) s->flew = 1;
    if (st != 6u && st != 7u) { if (st == 5u || st == 1u) { s->used = 0; s->flew = 0; } if (st != 0x12u && st != 0x13u) s->air = 0; return; }
    if (s->air < 255u) s->air++;
    if (s->used || s->flew || s->air < DASH_WAIT || !tk_racer(racer, n) || !(cpu ? st == 7u && s->air == 20u : press)) return;
    const int32_t air = (int32_t)ld32(racer + R_AIR);
    if (air < DASH_AIR) return;
    st32(racer + R_AIR, (uint32_t)(air - DASH_AIR));
    s->used = 1;
    s->left = DASH_STEPS;
    s->gave = 0.0f;
    if (tk_log()) rt_log("[tk] step %u racer %u air dash at %.0f km/h", ld32(SCENE_STEP), n, ldf32(racer + R_SPEED) * 216.0f);
}

/* patches.txt 8181626C: a racer's step looks whether anything touches it (and runs its collision pass, fn 81888D3C, if so):
 * the objects it holds within reach count as touched */
void silver_tk_reach(uint32_t racer) {
    if (!g_nheld) return;
    const uint32_t d = racer - GAME_PLAYERS;
    if (d >= 8u * GAME_PLAYER_SIZE || d % GAME_PLAYER_SIZE) return;
    const unsigned n = d / GAME_PLAYER_SIZE;
    const uint32_t co = ld32(racer + R_COLL);
    /* only what the game itself would break: a Power type at the speed the game asks for */
    if (tk_log() && ld32(SCENE_STEP) % 30u == 0) rt_log("[tk] step %u racer %u pass: state %u types %X speed %.0f of %.0f km/h", ld32(SCENE_STEP), n, ld8(racer + R_STATE), ld32(racer + 0xBD0u), ldf32(racer + R_SPEED) * 216.0f, ldf32(PASS_TABLE + 0x1E4u) * 216.0f);
    if (!ram_ok(co) || ld8(racer + R_STATE) == 3u || !(ld32(racer + 0xBD0u) & 4u) || !(ldf32(racer + R_SPEED) >= ldf32(PASS_TABLE + 0x1E4u))) return;
    const float px = ldf32(racer + R_POS), py = ldf32(racer + R_POS + 4u), pz = ldf32(racer + R_POS + 8u);
    for (int i = 0; i < g_nheld; i++) {
        Held* h = &g_held[i];
        if (h->racer != n || !holdable(h->task)) continue;
        const uint32_t w = ld32(h->task + 0x10u), oco = ld32(w + 0x24u);
        float x = ldf32(w) - px, y = ldf32(w + 4u) - py, z = ldf32(w + 8u) - pz;
        if (!ram_ok(oco) || ld32(oco + 0x8Cu) != h->task) continue;
        if (h->carried) {
            /* it rides along until the racer boosts (a computer racer: for a moment), then it is thrown */
            const uint32_t age = ld32(SCENE_STEP) - h->carry_since;
            static int human = -1;
            if (human < 0) human = getenv("SR_TK_HUMAN") != NULL;  /* tests: a racer the AI drives lets go as a player does, with its boost */
            const int cpu = ld8(racer + 0xBCu) != 0 && !human, boost = (ld32(racer + R_ACTION) & 0x400u) != 0;
            if (!(cpu ? age >= CARRY_CPU : (boost && age >= CARRY_MIN) || age >= CARRY_MAX)) continue;
            /* the game throws an object away from the racer, along the line from the racer to it: so each is put at a
             * place of its own round the racer (from its task and the step, the same on every machine of a room) and
             * flies off that way. A rival in its way is knocked down; none is aimed at. */
            if (!h->tries) {
                const uint32_t r = (h->task * 2654435761u) ^ (ld32(SCENE_STEP) * 40503u);
                const float turn = (float)(r >> 8 & 0xFFFFu) / 65536.0f * 6.2831853f, up = 0.1f + (float)(r >> 24 & 0xFFu) / 255.0f * 0.5f, out = 7.0f;
                x = cosf(turn) * out; y = up * out + 1.0f; z = sinf(turn) * out;
                stf32(w, px + x); stf32(w + 4u, py + y); stf32(w + 8u, pz + z);
            }
        } else if (x * x + y * y + z * z > REACH_DIST * REACH_DIST) continue;
        /* +0x88 bit 2: something touches the racer this step, and only then does the game run the pass and is the list this step's */
        const uint32_t flags = ld32(co + 0x88u), count = flags & 2u ? ld32(co + 0x160u) : 0u;
        uint32_t k = 0;
        while (k < count && ld32(co + 0xA8u + 0x14u * k) != oco) k++;
        if (tk_log()) rt_log("[tk] step %u racer %u reaches task %08X kind %u at %.1f m: speed %.0f of %.0f km/h, %u contacts%s", ld32(SCENE_STEP), n, h->task,
                             ld16(h->task + 0x16u), sqrtf(x * x + y * y + z * z), ldf32(racer + R_SPEED) * 216.0f, ldf32(PASS_TABLE + 0x1E4u) * 216.0f, count, k < count ? ", touching" : "");
        if (k < count || count >= 8u) continue;  /* it really touches it, or the list is full */
        for (uint32_t a = 0; a < 0x14u; a += 4u) st32(co + 0xA8u + 0x14u * count + a, a ? 0u : oco);
        st32(co + 0x160u, count + 1u);
        st32(co + 0x88u, flags | 2u);
        if (!h->tries++) {
            static unsigned next;
            if (n == 0) g_tk_threw = ld32(SCENE_STEP);
            g_throw_step = ld32(SCENE_STEP); g_throw_racer = (uint8_t)n;
            g_thrown[next++ % 16u] = (typeof(g_thrown[0])){h->task, ld32(SCENE_STEP), (uint8_t)n, 1, 255, {ldf32(w), ldf32(w + 4u), ldf32(w + 8u)}};
        }
        if (tk_log()) rt_log("[tk] step %u racer %u throws task %08X kind %u at %.1f m", ld32(SCENE_STEP), n, h->task, ld16(h->task + 0x16u), sqrtf(x * x + y * y + z * z));
    }
}

static void tk_step(void) {
    const uint32_t step = ld32(SCENE_STEP), head = ld32(TASK_LIST_HEAD);
    if (!ram_ok(head)) { g_nheld = 0; return; }
    for (unsigned n = 0; n < 8u; n++) {  /* the way each racer moves */
        const uint32_t racer = GAME_PLAYERS + n * GAME_PLAYER_SIZE;
        const float p[3] = {ldf32(racer + R_POS), ldf32(racer + R_POS + 4u), ldf32(racer + R_POS + 8u)};
        const float h[3] = {p[0] - g_pos[n][0], p[1] - g_pos[n][1], p[2] - g_pos[n][2]};
        const float len = sqrtf(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
        if (g_pos_step[n] + 1u == step && len > 0.05f && len < 5.0f) for (int a = 0; a < 3; a++) g_dir[n][a] = h[a] / len;
        else memset(g_dir[n], 0, sizeof g_dir[n]);
        memcpy(g_pos[n], p, sizeof p);
        g_pos_step[n] = step;
    }
    for (unsigned k = 0; k < 16u; k++) {  /* a thrown object follows the rival it was thrown at, a little faster than the rival rides */
        typeof(g_thrown[0])* t = &g_thrown[k];
        const uint32_t w = ld32(t->task + 0x10u), o = GAME_PLAYERS + t->target * GAME_PLAYER_SIZE;
        /* flying after the break: state 5 (the common obstacle) or 6 (the cars) */
        if (!t->live || t->target > 7u || !ram_ok(w) || ld8(t->task + 0x14u) < 5u || step - t->step > FLY_STEPS) continue;
        const float to[3] = {ldf32(o + R_POS) - t->at[0], ldf32(o + R_POS + 4u) + 0.8f - t->at[1], ldf32(o + R_POS + 8u) - t->at[2]};
        const float len = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]), go = ldf32(o + R_SPEED) + 1.3f;
        for (unsigned a = 0; a < 3u; a++) {
            if (len > 0.01f) t->at[a] += to[a] / len * (go < len ? go : len);
            stf32(w + 4u * a, t->at[a]);
        }
    }
    if (getenv("SR_TK_ALL")) st32(GAME_PLAYERS + 0xBD0u, ld32(GAME_PLAYERS + 0xBD0u) | 4u);  /* tests: player 1 is a Power type too */
    g_nearest = 1e9f;
    for (int i = g_nheld - 1; i >= 0; i--) {  /* what is held: still there, still ahead? */
        Held* h = &g_held[i];
        const uint32_t racer = GAME_PLAYERS + h->racer * GAME_PLAYER_SIZE;
        if (!holdable(h->task)) { let_go(h, "broken or gone"); continue; }
        if (!tk_racer(racer, h->racer)) { put_back(h); let_go(h, "no telekinesis"); continue; }
        if (h->tries > 3u) { g_dud[g_ndud++ % 8u] = (typeof(g_dud[0])){h->task, step}; put_back(h); let_go(h, "the game does not break it now"); continue; }
        const uint32_t w = ld32(h->task + 0x10u);
        const float* v = g_dir[h->racer];
        const float x = ldf32(w) - g_pos[h->racer][0], y = ldf32(w + 4u) - g_pos[h->racer][1], z = ldf32(w + 8u) - g_pos[h->racer][2];
        if (x * x + y * y + z * z < g_nearest * g_nearest) g_nearest = sqrtf(x * x + y * y + z * z);
        if (x * v[0] + y * v[1] + z * v[2] < -PASS_DIST) { put_back(h); let_go(h, "passed"); continue; }
        else if (x * x + y * y + z * z > (CATCH_DIST + 15.0f) * (CATCH_DIST + 15.0f)) { put_back(h); let_go(h, "too far"); continue; }
        else if (!h->carried && step - h->since > HOLD_STEPS) { put_back(h); let_go(h, "held long enough"); continue; }
        /* near enough, and the racer could break it: it comes to the racer and rides along ahead of it, each in a
         * place of its own (three abreast), until it is thrown (silver_tk_reach) */
        const int can = ld8(racer + R_STATE) != 3u && (ld32(racer + 0xBD0u) & 4u) && ldf32(racer + R_SPEED) >= ldf32(PASS_TABLE + 0x1E4u);
        if (carry_on() && !h->carried && can && x * x + y * y + z * z < CARRY_DIST * CARRY_DIST && fabsf(y) < LEVEL_DIST + 2.0f && (v[0] != 0.0f || v[2] != 0.0f)) {
            /* it costs a little air; with none left the object stays where it is and is left alone */
            const int32_t air = (int32_t)ld32(racer + R_AIR);
            if (air < air_cost()) { g_dud[g_ndud++ % 8u] = (typeof(g_dud[0])){h->task, step}; let_go(h, "no air for it"); continue; }
            st32(racer + R_AIR, (uint32_t)(air - air_cost()));
            h->carried = 1;
            h->carry_since = step;
            for (unsigned a = 0; a < 3u; a++) h->home[a] = ldf32(w + 4u * a);
            if (tk_log()) rt_log("[tk] step %u racer %u carries task %08X kind %u", step, h->racer, h->task, ld16(h->task + 0x16u));
        }
        if (h->carried) {
            const float flat = sqrtf(v[0] * v[0] + v[2] * v[2]), sx = flat > 0.01f ? v[2] / flat : 0.0f, sz = flat > 0.01f ? -v[0] / flat : 0.0f;
            /* to the left and right of the racer's line, never in the middle of its view */
            const float side = (i % 2 ? 5.0f : -5.0f) * (1.0f + (float)(i / 2 % 2) * 0.7f), ahead = CARRY_AHEAD + (float)(i / 4 % 2) * 4.0f;
            const float to[3] = {g_pos[h->racer][0] + v[0] * ahead + sx * side, g_pos[h->racer][1] + v[1] * ahead + 1.5f, g_pos[h->racer][2] + v[2] * ahead + sz * side};
            for (unsigned a = 0; a < 3u; a++) { const float now = ldf32(w + 4u * a); stf32(w + 4u * a, now + (to[a] - now) * 0.3f); }
        }
    }
    for (unsigned n = 0; n < 8u; n++) {  /* what comes into reach */
        const uint32_t racer = GAME_PLAYERS + n * GAME_PLAYER_SIZE;
        const float* v = g_dir[n];
        /* only while it rides on the ground: in a jump or a fall its line crosses the roads above and below */
        if ((v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f) || ld8(racer + R_STATE) != 5u || !tk_racer(racer, n)) continue;
        uint32_t t = ld32(head + 8u);
        for (int i = 0; i < 4096 && t != head && ram_ok(t) && g_nheld < 32; i++, t = ld32(t + 8u)) {
            if (!holdable(t) || held_of(t)) continue;
            int dud = 0;
            for (unsigned k = 0; k < 8u; k++) dud |= g_dud[k].task == t && step - g_dud[k].step < 300u;
            if (dud) continue;
            const uint32_t w = ld32(t + 0x10u);
            const float x = ldf32(w) - g_pos[n][0], y = ldf32(w + 4u) - g_pos[n][1], z = ldf32(w + 8u) - g_pos[n][2];
            const float d2 = x * x + y * y + z * z, along = x * v[0] + y * v[1] + z * v[2];
            /* ahead, in a lane along its way, and on its own level (not the cars of a road beside, above or below) */
            if (d2 > CATCH_DIST * CATCH_DIST || along < 0.0f || d2 - along * along > LANE_DIST * LANE_DIST || fabsf(y - v[1] * along) > LEVEL_DIST) continue;
            g_held[g_nheld++] = (Held){.task = t, .since = step, .racer = (uint8_t)n};
            if (tk_log()) rt_log("[tk] step %u racer %u catches task %08X kind %u at %.1f m", step, n, t, ld16(t + 0x16u), sqrtf(d2));
        }
    }
}

/* once a game step, at its end (frame_pacing.c) */
void silver_tk_frame(void) {
    static int dump = -1;
    if (dump < 0) { const char* e = getenv("SR_TKDUMP"); dump = e ? atoi(e) : 0; }
    tk_step();
    {   /* The game lights a racer up red for a second when it breaks something with Power (a timer, racer +0xD90,
         * set to 60). A throw by telekinesis is not a blow of the racer's own: no flash. SR_TK_FLASH=1 keeps it. */
        static int keep = -1, shots = -1;
        if (keep < 0) { keep = getenv("SR_TK_FLASH") != NULL; const char* e = getenv("SR_TKSHOT2"); shots = e ? atoi(e) : 0; }
        for (unsigned k = 0; k < 16u; k++) {
            const uint32_t age = ld32(SCENE_STEP) - g_thrown[k].step;
            if (!g_thrown[k].live || age > 4u) continue;
            if (shots > 0 && age == (uint32_t)(getenv("SR_TKSHOTAGE") ? atoi(getenv("SR_TKSHOTAGE")) : 4) && g_thrown[k].racer == 0) { void overlay_request_screenshot(void); shots--; overlay_request_screenshot(); }
        }
    }
    {   /* SR_TKSHOT=<n> (tests): up to n pictures while something is held, 20 steps apart */
        static int shots = -1;
        static uint32_t last;
        if (shots < 0) { const char* e = getenv("SR_TKSHOT"); shots = e ? atoi(e) : 0; }
        if (shots > 0 && g_nheld && g_nearest < 32.0f && ld32(SCENE_STEP) - last > 8u) {
            void overlay_request_screenshot(void);
            last = ld32(SCENE_STEP);
            shots--;
            overlay_request_screenshot();
            rt_log("[tk] picture at step %u, %d held, the nearest at %.1f m", last, g_nheld, g_nearest);
        }
    }
    if (dump <= 0) return;  /* SR_TKDUMP=<steps> (research): every Power-type object, that often */
    const uint32_t step = ld32(SCENE_STEP), head = ld32(TASK_LIST_HEAD);
    if (step % (uint32_t)dump || !ram_ok(head)) return;
    const uint32_t racer = GAME_PLAYERS;
    const float px = ldf32(racer + R_POS), py = ldf32(racer + R_POS + 4u), pz = ldf32(racer + R_POS + 8u);
    uint32_t n = ld32(head + 8u);
    for (int i = 0; i < 4096 && n != head && ram_ok(n); i++, n = ld32(n + 8u)) {
        const unsigned kind = ld16(n + 0x16u);
        const uint32_t w = ld32(n + 0x10u);
        if (!power_kind(kind) || !ram_ok(w)) continue;
        const float x = ldf32(w), y = ldf32(w + 4u), z = ldf32(w + 8u);
        const uint32_t co = ld32(w + 0x24u);
        rt_log("[tk] step %u task %08X fn %08X kind %u state %u hit %u%u pos %.1f %.1f %.1f vel %.2f %.2f %.2f dist %.1f object %s", step, n, ld32(n),
               kind, ld8(n + 0x14u), ld8(w + 0x30u), ld8(w + 0x31u), x, y, z, ldf32(w + 0xCu), ldf32(w + 0x10u), ldf32(w + 0x14u),
               sqrtf((x - px) * (x - px) + (y - py) * (y - py) + (z - pz) * (z - pz)), ram_ok(co) && ld32(co + 0x8Cu) == n ? "ok" : "other");
    }
}
