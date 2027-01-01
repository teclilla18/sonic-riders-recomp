/* Silver's telekinesis (docs/notes/silver-telekinesis.md): on his Running Gear the Power type acts at a distance.
 *
 * A racer with telekinesis (character.ini running_shoes_power = telekinesis, on its Running Gear) catches the
 * Power-type objects ahead of it. A caught object stands still (its task's update sees the game as paused) and is drawn with a
 * cyan rim; when the racer is near enough, the game's own collision pass is told the racer touches it, so the break
 * is the game's own, with its sounds and rewards. An object the racer passes is let go as it was. Everything is
 * decided from game memory, the same on every machine of a room. */
#include <stdint.h>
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

#define CATCH_DIST 55.0f   /* metres (200 km/h = 0.926 a step) */
#define REACH_DIST 14.0f
#define PASS_DIST  6.0f    /* let go once it is this far behind the racer */
#define LANE_DIST  12.0f  /* how far to the side of its way an object may be */
#define LEVEL_DIST 7.0f   /* how far above or below its line an object may be */
#define HOLD_STEPS 300u

/* kinds the racer's collision pass (fn 81888D3C) tests the Power bit for */
static int power_kind(unsigned k) {
    return k == 2080 || (k >= 5030 && k <= 5032) || k == 7020 || k == 7410 || k == 7420 || k == 12030 || k == 12520 ||
           (k >= 12560 && k <= 12565);
}
static int ram_ok(uint32_t a) { return a >= 0x80000000u && a < 0x81C00000u - 0x200u; }

typedef struct { uint32_t task, since; uint8_t racer, tries; } Held;
static struct { uint32_t task, step; } g_dud[8];  /* objects the game would not break when reached (not every one can be, at every moment): left alone for a while */
static unsigned g_ndud;
static Held g_held[32];
static int g_nheld;
static float g_pos[8][3], g_dir[8][3];  /* each racer's place a step ago and the way it moves */
static uint32_t g_pos_step[8];
static int g_paused;          /* a held object's update is running with GAME_PAUSED set */
static uint32_t g_pause_was;
static float g_nearest;  /* the nearest held object this step, metres (tests) */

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
static void let_go(Held* h, const char* why) {
    if (tk_log()) rt_log("[tk] step %u racer %u lets go of task %08X kind %u: %s", ld32(SCENE_STEP), h->racer, h->task, ld16(h->task + 0x16u), why);
    *h = g_held[--g_nheld];
}
int silver_tk_holding(void) { return g_nheld; }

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
        const float x = ldf32(w) - px, y = ldf32(w + 4u) - py, z = ldf32(w + 8u) - pz;
        if (x * x + y * y + z * z > REACH_DIST * REACH_DIST || !ram_ok(oco) || ld32(oco + 0x8Cu) != h->task) continue;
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
        h->tries++;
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
    if (getenv("SR_TK_ALL")) st32(GAME_PLAYERS + 0xBD0u, ld32(GAME_PLAYERS + 0xBD0u) | 4u);  /* tests: player 1 is a Power type too */
    g_nearest = 1e9f;
    for (int i = g_nheld - 1; i >= 0; i--) {  /* what is held: still there, still ahead? */
        Held* h = &g_held[i];
        const uint32_t racer = GAME_PLAYERS + h->racer * GAME_PLAYER_SIZE;
        if (!holdable(h->task)) { let_go(h, "broken or gone"); continue; }
        if (!tk_racer(racer, h->racer)) { let_go(h, "no telekinesis"); continue; }
        if (h->tries > 3u) { g_dud[g_ndud++ % 8u] = (typeof(g_dud[0])){h->task, step}; let_go(h, "the game does not break it now"); continue; }
        const uint32_t w = ld32(h->task + 0x10u);
        const float* v = g_dir[h->racer];
        const float x = ldf32(w) - g_pos[h->racer][0], y = ldf32(w + 4u) - g_pos[h->racer][1], z = ldf32(w + 8u) - g_pos[h->racer][2];
        if (x * x + y * y + z * z < g_nearest * g_nearest) g_nearest = sqrtf(x * x + y * y + z * z);
        if (x * v[0] + y * v[1] + z * v[2] < -PASS_DIST) let_go(h, "passed");
        else if (x * x + y * y + z * z > (CATCH_DIST + 15.0f) * (CATCH_DIST + 15.0f)) let_go(h, "too far");
        else if (step - h->since > HOLD_STEPS) let_go(h, "held long enough");
    }
    for (unsigned n = 0; n < 8u; n++) {  /* what comes into reach */
        const uint32_t racer = GAME_PLAYERS + n * GAME_PLAYER_SIZE;
        const float* v = g_dir[n];
        if ((v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f) || ld8(racer + R_STATE) < 5u || !tk_racer(racer, n)) continue;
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
            g_held[g_nheld++] = (Held){t, step, (uint8_t)n};
            if (tk_log()) rt_log("[tk] step %u racer %u catches task %08X kind %u at %.1f m", step, n, t, ld16(t + 0x16u), sqrtf(d2));
        }
    }
}

/* once a game step, at its end (frame_pacing.c) */
void silver_tk_frame(void) {
    static int dump = -1;
    if (dump < 0) { const char* e = getenv("SR_TKDUMP"); dump = e ? atoi(e) : 0; }
    tk_step();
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
