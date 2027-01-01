/* rr-anim running style: Sonic on foot, Modern Sonic posture (Riders Rebuilt, "Sonic's Running Shoes" prototype,
 * docs/notes/speed-shoes.md). Original work: a procedural rig, no motion data from any game.
 *
 * Render only (rr_anim.c): the pose is rebuilt every draw from the racer's state (speed, boost) and a stride
 * phase that advances with game steps; nothing is written to guest memory.
 *
 * How a pose is made: bones are posed by directions in Sonic's model space (+Y up, +Z forward, X sideways),
 * starting from his bind pose (the model's inverse bind matrices), so the rig does not depend on the bones'
 * local axes:
 *   - torso: pelvis lean and twist, extra chest lean, head counter-pitch (eyes stay on the road);
 *   - legs: a looping ankle path per leg (contact, push, high back kick, knee drive, reach), two-bone IK with the
 *     knee forward, toe pitch by phase, pelvis bob lowest at mid-stance;
 *   - arms: swept back behind the body, nearly straight, a small counter-swing;
 *   - the gear's bone (the board) is scaled away.
 *
 * Sonic's race model (71 nodes, ids found 2026-12-03 from the node tree): 3 body root, 4 pelvis, 5 pelvis frame,
 * 6-8 spine and chest, 9 head, 30-33 / 40-43 clavicle, shoulder, elbow, wrist (+ fingers 34-39 / 44-49),
 * 60-64 / 65-69 hip, knee, ankle, forefoot, toe tip, 50-59 back quills, 2 the gear.
 *
 * Testing: SR_RRANIM=1 (racer 0) uses this style; SR_RRRUN=0 shows the game's pose instead;
 * SR_RRRUN_SPEED=<km/h> forces the speed (stride / lean tests); SR_RRRUN_YAW=<degrees> turns him on the spot (side
 * views from the race camera); SR_RRRUN_LOG=1 logs the calibration once, =2 also every state / animation change of
 * racer 0 (air and trick timing). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "game_addrs.h"
#include "runtime.h"
#include "rr_anim.h"
#include "rr_mot.h"
#include "settings.h"
#include "running_shoes.h"

#define PI_F 3.14159265f
#define RAD(d) ((d) * (PI_F / 180.0f))

enum {
    N_GEAR = 2, N_BODY = 3, N_PELVIS = 4, N_SPINE1 = 6, N_SPINE2 = 7, N_CHEST = 8, N_HEAD = 9,
    N_ARM_A = 30, N_ARM_B = 40,  /* clavicle; +1 shoulder, +2 elbow, +3 wrist */
    N_LEG_A = 60, N_LEG_B = 65,  /* hip; +1 knee, +2 ankle, +3 forefoot, +4 toe tip */
    N_SONIC = 71,
};

static const uint32_t R_ACCELERATION = 0xAA8u, R_SPEED = 0xAACu, R_FLAGS = 0xA28u;
static const uint32_t F_BOOST = 0x400u, F_DRIFT_DASH = 0x4000u;
static const uint32_t STEP_COUNTER = 0x8021BB64u;  /* scene step counter (resets per scene) */

int rr_slash_runs(uint32_t racer);
typedef struct {
    float phase;       /* 0..1 stride cycle of leg A */
    uint32_t last_step;
    int started;
    float lean, sprint, boost; /* smoothed on game steps */
    float armback, ready, idle_t; /* arms held back (speed / boost), countdown ready stance, idle clock (s) */
    float authored_start;         /* 0..1, driven by the director's countdown phase */
    float launch;                 /* blast-off after the ready stance, 1 -> 0 */
    int ab_on;                    /* arms-back latch */
    uint32_t last_anim_log;       /* SR_FLYLOG: the animation at the last look */
    float gait_kmh;               /* speed the gaits follow: moves only when the speed leaves a +-spd_hyst band */
    int race_scene, scene_known;
    uint32_t last_anim_step;
    /* air: 1 while the game says the racer is in the air (states 6-13) */
    int air, trick_jump, trick, trick_n, hold, pending;
    uint32_t air_anim;
    float air_w, air_t, trick_t;
    float skate_pose_w;            /* blend between running and the native skate trick and landing pose */
    uint32_t last_anim, last_state;
    /* Shoes spin-ball jump: player 1 released A and left the ground within a few steps */
    int a_held, ball;
    int charge;                   /* start charge: the spin ball on the ground (countdown, launch) */
    float charge_w;               /* 0..1, how far the ball has taken over from the start stance */
    uint32_t a_release_age;
    float ball_t, unroll;
    /* drift: side 1 left / 2 right (0 none), phase 0 start / 1 loop / 2 end, clip time, blend weight */
    int drift_side, drift_phase;
    float drift_t, drift_w;
    float drift_xf;       /* 0..1 cross-fade from drift_from after a phase change made by the player */
    float drift_from[65]; /* one drift row (DRIFT_F floats) */
} RunState;

static const uint32_t R_STATE = 0x1034u, R_ANIM = 0x764u;

static RunState g_run[8];
static int g_env = -1, g_log, g_logged;
static float g_force_kmh = -1, g_yaw;
static int g_spin;

static float ldf(uint32_t ea) {
    uint32_t v = ld32(ea);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* Test keyframes "frame:value,frame:value,..." on presented frames (SR_RRRUN_SPEEDS linear, SR_RRRUN_YAWS held):
 * one scripted run sweeps the gaits and turns the model for front / side / rear / three-quarter views. */
unsigned long long gx_frames_presented(void);
static const char *g_speeds, *g_yaws;
static int g_menu_ready;
/* The Player Entry previews' clock. Online: game frames, the same on every machine (the posed matrices stay in game
 * memory, which the online checksum compares); offline: presented pictures, as before. */
static unsigned long long menu_clock(void) {
    int netplay_in_session(void);
    uint32_t netplay_game_frame(void);
    return netplay_in_session() ? netplay_game_frame() : gx_frames_presented();
}
static int key_eval(const char* s, int hold, float* out) {
    double f = (double)menu_clock();
    double pf = -1, pv = 0;
    while (s && *s) {
        char* e;
        double kf = strtod(s, &e);
        if (*e != ':') return 0;
        double kv = strtod(e + 1, &e);
        if (f < kf) {
            if (pf < 0) return 0;
            *out = (float)(hold ? pv : pv + (kv - pv) * (f - pf) / (kf - pf));
            return 1;
        }
        pf = kf;
        pv = kv;
        s = *e == ',' ? e + 1 : e;
    }
    if (pf < 0) return 0;
    *out = (float)pv;
    return 1;
}

static void env_init(void) {
    if (g_env >= 0) return;
    const char* e = getenv("SR_RRRUN");
    g_env = !(e && *e == '0');
    e = getenv("SR_RRRUN_LOG");
    g_log = e && *e ? atoi(e) : 0;
    e = getenv("SR_RRRUN_YAW");
    if (e && *e) g_yaw = (float)atof(e);
    e = getenv("SR_RRRUN_SPIN");
    g_spin = e && *e == '1';
    e = getenv("SR_RRRUN_SPEED");
    if (e && *e) g_force_kmh = (float)atof(e);
    g_speeds = getenv("SR_RRRUN_SPEEDS");
    g_yaws = getenv("SR_RRRUN_YAWS");
    e = getenv("SR_RRRUN_MENUREADY");
    g_menu_ready = e && *e == '1';
}

/* ---- Tuning: every number a player or animator may want to change, by name (2026-12-04, user: "regular people
 * like me and experienced animators should be able to adjust these themselves"). Saved in
 * saves/running-shoes.ini (written with the defaults on first use, read again whenever the file changes, so an
 * edit in a text editor shows in the running game). ---- */
typedef struct {
    const char *key, *group, *label;
    float min, max, def, v;
} RrTune;
static RrTune g_tune[] = {
    {"lean_stand", "Lean (degrees forward, whole body)", "Standing", -10, 40, 4},
    {"lean_run", "Lean (degrees forward, whole body)", "Running", 0, 70, 42},
    {"lean_sprint", "Lean (degrees forward, whole body)", "Sprinting (arms back)", 0, 80, 52},
    {"lean_boost", "Lean (degrees forward, whole body)", "Boosting", 0, 90, 74},
    {"start_lean", "Race start", "Start stance (countdown): body lean forward (extra degrees)", 0, 90, 82},
    {"head_up", "Lean (degrees forward, whole body)", "Head keeps eyes on the road (0-1)", 0, 1, 0.88f},
    {"spd_walk", "When each gait starts (km/h)", "Walking swing fully in", 1, 40, 6},
    {"spd_pump_start", "When each gait starts (km/h)", "Running arms (pumping) start", 0, 150, 30},
    {"spd_pump_end", "When each gait starts (km/h)", "Running arms fully in", 1, 200, 80},
    {"spd_run_full", "When each gait starts (km/h)", "Running body fully in", 10, 250, 115},
    {"spd_armsback_on", "When each gait starts (km/h)", "Arms go back above", 0, 300, 122},
    {"spd_armsback_off", "When each gait starts (km/h)", "Arms come forward again below", 0, 300, 106},
    {"spd_sprint_start", "When each gait starts (km/h)", "Sprint legs start", 0, 250, 110},
    {"spd_sprint_end", "When each gait starts (km/h)", "Sprint legs fully in", 1, 300, 165},
    {"spd_hyst", "When each gait starts (km/h)", "Speed wobble ignored by the gaits (km/h)", 0, 20, 6},
    {"spd_stride_show", "When each gait starts (km/h)", "Legs start striding", 1, 100, 30},
    {"hip_stand", "Hips and bounce", "Hip height standing (1 = straight legs)", 0.6f, 1.0f, 0.993f},
    {"hip_run", "Hips and bounce", "Hips lower when running", 0, 0.4f, 0.05f},
    {"hip_sprint", "Hips and bounce", "Hips lower when sprinting", 0, 0.4f, 0.09f},
    {"hip_boost", "Hips and bounce", "Hips lower when boosting", 0, 0.4f, 0.12f},
    {"start_hips", "Race start", "Start stance: hips lower (share of the leg)", 0, 0.7f, 0.14f},
    {"bounce_run", "Hips and bounce", "Bounce running (leg lengths)", 0, 0.3f, 0.10f},
    {"bounce_sprint", "Hips and bounce", "Bounce sprinting", 0, 0.3f, 0.04f},
    {"bounce_boost", "Hips and bounce", "Bounce boosting", 0, 0.3f, 0.03f},
    {"breath", "Hips and bounce", "Breathing when standing", 0, 0.05f, 0.006f},
    {"stride", "Legs", "Stride length walking", 0.2f, 2.0f, 0.70f},
    {"stride_run", "Legs", "Stride added running", 0, 1.5f, 0.40f},
    {"stride_sprint", "Legs", "Stride added sprinting", 0, 1.5f, 0.45f},
    {"stride_boost", "Legs", "Stride added boosting", 0, 1.5f, 0.30f},
    {"cadence", "Legs", "Steps per second walking (x2)", 0.3f, 5, 1.5f},
    {"cadence_run", "Legs", "Cadence added running", 0, 4, 1.05f},
    {"cadence_sprint", "Legs", "Cadence added sprinting", 0, 4, 0.75f},
    {"cadence_boost", "Legs", "Cadence added boosting", 0, 4, 0.55f},
    {"feet_stand", "Legs", "Feet forward (+) / back (-) standing", -0.5f, 0.5f, -0.03f},
    {"twist_run", "Body twist", "Chest counter-turn running (degrees)", 0, 40, 14},
    {"twist_sprint", "Body twist", "Twist kept when sprinting (0-1)", 0, 1, 0.35f},
    {"twist_boost", "Body twist", "Twist kept when boosting (0-1)", 0, 1, 0.40f},
    {"arm_stand_out", "Arms standing", "Hands out from the body", -0.5f, 1.5f, 0.50f},
    {"arm_stand_back", "Arms standing", "Hands behind (+) / in front (-)", -1, 1, 0.26f},
    {"arm_stand_elbow", "Arms standing", "Elbow bend", -0.5f, 1.5f, 0.30f},
    {"arm_walk_swing", "Arms walking and running", "Walking swing", 0, 1.5f, 0.55f},
    {"arm_run_swing", "Arms walking and running", "Running swing (pumping)", 0, 2.5f, 1.2f},
    {"arm_run_elbow", "Arms walking and running", "Running elbow bend (0-1)", 0, 1, 0.75f},
    {"arm_back", "Arms back (sprint and boost)", "How far back", 0, 2, 0.84f},
    {"arm_up", "Arms back (sprint and boost)", "How high (+ above the shoulders)", -1, 1, 0.08f},
    {"arm_out", "Arms back (sprint and boost)", "How far out (wings)", 0, 1.5f, 0.55f},
    {"arm_boost_back", "Arms back (sprint and boost)", "Boost: further back", -1, 1, 0.14f},
    {"arm_boost_up", "Arms back (sprint and boost)", "Boost: higher", -1, 1, 0.15f},
    {"arm_swing", "Arms back (sprint and boost)", "Swing (degrees)", 0, 30, 3},
    {"arm_fade", "Arms back (sprint and boost)", "Running swing has faded at this share of the change (0-1)", 0.05f, 1, 0.55f},
    {"arm_blend_time", "Arms back (sprint and boost)", "Change to arms back takes (seconds)", 0.05f, 2, 0.45f},
    {"ready_step", "Race start", "Ready stance starts (steps after the countdown starts; 60 = 1 s)", 0, 400, 180},
    {"start_front", "Race start", "Start stance: front foot ahead of the hips (leg lengths)", -0.5f, 1.5f, 0.27f},
    {"start_back", "Race start", "Start stance: back foot behind the hips (leg lengths)", 0, 1.5f, 0.92f},
    {"start_hands", "Race start", "Start stance: hands ahead of the shoulders (leg lengths)", -0.3f, 0.6f, 0.10f},
    {"start_hands_out", "Race start", "Start stance: hands out to the sides (leg lengths)", 0, 0.4f, 0.22f},
    {"launch_time", "Race start", "Blast-off pose lasts (seconds)", 0, 3, 1.0f},
    {"menu_jog_kmh", "Race start", "Player Entry: jogging speed shown once the shoes are confirmed (km/h)", 0, 250, 38},
    {"move_on", "Movement (offline only)", "Move only when the stick is pushed (1 = on)", 0, 1, 1},
    {"move_coast", "Movement (offline only)", "Slow-down with the stick let go (km/h per step)", 0, 10, 1.4f},
    {"move_brake", "Movement (offline only)", "Slow-down when braking", 0, 20, 4.0f},
    {"move_dead", "Movement (offline only)", "Stick dead zone (0-60)", 0, 60, 8},
};
enum { N_TUNE = (int)(sizeof g_tune / sizeof g_tune[0]) };
static struct {
    float lean_stand, lean_run, lean_sprint, lean_boost, start_lean, head_up, spd_walk, spd_pump_start, spd_pump_end,
        spd_run_full, spd_armsback_on, spd_armsback_off, spd_sprint_start, spd_sprint_end, spd_hyst, spd_stride_show,
        hip_stand, hip_run, hip_sprint, hip_boost, start_hips, bounce_run, bounce_sprint, bounce_boost, breath, stride,
        stride_run, stride_sprint, stride_boost, cadence, cadence_run, cadence_sprint, cadence_boost, feet_stand,
        twist_run, twist_sprint, twist_boost, arm_stand_out, arm_stand_back, arm_stand_elbow, arm_walk_swing,
        arm_run_swing, arm_run_elbow, arm_back, arm_up, arm_out, arm_boost_back, arm_boost_up, arm_swing, arm_fade, arm_blend_time,
        ready_step, start_front, start_back, start_hands, start_hands_out,
        launch_time, menu_jog_kmh, move_on, move_coast, move_brake, move_dead;
} T;  /* the same order as g_tune */
_Static_assert(sizeof T == sizeof(float) * N_TUNE, "g_tune and T must list the same values");

static const char* tune_path(void) { return "saves/running-shoes.ini"; }
static void tune_publish(void) {
    float* t = (float*)&T;
    for (int i = 0; i < N_TUNE; i++) t[i] = g_tune[i].v;
}
static int tune_save(void) {
    FILE* f = fopen(tune_path(), "w");
    if (!f) return 0;
    fprintf(f, "; Sonic's Running Shoes: animation and movement settings (Riders Rebuilt test build).\n"
               "; Change a number, save the file, and the game picks it up while it runs.\n"
               "; Delete a line (or the whole file) to get the default back.\n");
    const char* group = "";
    for (int i = 0; i < N_TUNE; i++) {
        if (strcmp(group, g_tune[i].group)) fprintf(f, "\n; ---- %s ----\n", group = g_tune[i].group);
        fprintf(f, "%s = %g    ; %s (%g to %g, default %g)\n", g_tune[i].key, g_tune[i].v, g_tune[i].label,
                g_tune[i].min, g_tune[i].max, g_tune[i].def);
    }
    fclose(f);
    return 1;
}
static void tune_load(void) {
    for (int i = 0; i < N_TUNE; i++) g_tune[i].v = g_tune[i].def;
    FILE* f = fopen(tune_path(), "r");
    if (!f) {
        tune_save();
        tune_publish();
        return;
    }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char key[64];
        float v;
        if (sscanf(line, " %63[a-z_0-9] = %f", key, &v) != 2) continue;
        for (int i = 0; i < N_TUNE; i++)
            if (!strcmp(key, g_tune[i].key)) g_tune[i].v = v < g_tune[i].min ? g_tune[i].min : v > g_tune[i].max ? g_tune[i].max : v;
    }
    fclose(f);
    tune_publish();
}
static void tune_poll(void) {  /* reload when the file changes (checked about twice a second) */
    static int calls = -1;
    static time_t seen;
    if (calls >= 0 && ++calls % 30) return;
    struct stat s;
    time_t m = stat(tune_path(), &s) == 0 ? s.st_mtime : 0;
    if (calls < 0 || m != seen) {
        tune_load();
        if (calls >= 0) rt_log("[rrrun] settings reloaded from %s", tune_path());
        stat(tune_path(), &s);
        seen = s.st_mtime;
        calls = 0;
    }
}
/* SR_RRANIM=1: the prototype's developer switch (player 1's Sonic on any gear) */
static int rr_dev_switch(void) {
    const char* e = getenv("SR_RRANIM");
    return e && *e && *e != '0';
}
int shoes_racer_on(uint32_t racer);  /* shoes_gear.c */
int shoes_race_started(void);
int shoes_countdown_active(void);
int shoes_charge_ball(uint32_t racer);  /* shoes_gear.c: A held in the countdown, or the spin dash after GO */
int rs_racer_row(uint32_t racer);
int shoes_refuelling(uint32_t racer);  /* rr_anim.c */

/* ---- the pose being built: world rotations / positions in model space, parents first ---- */
typedef struct {
    const RrSkel* sk;
    RrPose* p;
    float wq[RR_MAX_NODES][4], wp[RR_MAX_NODES][3];
    float rq[RR_MAX_NODES][4], rp[RR_MAX_NODES][3];  /* bind pose world rotation / position */
} Rig;

static void bind_pose(Rig* g) {
    const RrSkel* sk = g->sk;
    for (int i = 0; i < sk->n; i++) {
        if (sk->has_rest[i]) {
            rr_q_from_m(g->rq[i], sk->rest[i]);
            for (int k = 0; k < 3; k++) g->rp[i][k] = sk->rest[i][k][3];
        } else {
            g->rq[i][0] = g->rq[i][1] = g->rq[i][2] = 0;
            g->rq[i][3] = 1;
            memset(g->rp[i], 0, sizeof g->rp[i]);
        }
    }
}

static void bind_offsets(Rig* g) {
    const RrSkel* sk = g->sk;
    for (int i = N_BODY + 1; i < sk->n; i++) {
        int parent = sk->parent[i];
        if (parent < N_BODY || !sk->has_rest[i] || !sk->has_rest[parent] || (sk->flags[i] & 0x1E000u)) continue;
        float offset[3];
        for (int j = 0; j < 3; j++) offset[j] = g->rp[i][j] - g->rp[parent][j];
        const float inverse[4] = {-g->rq[parent][0], -g->rq[parent][1], -g->rq[parent][2], g->rq[parent][3]};
        rr_q_rotate(g->p->t[i], inverse, offset);
        g->p->s[i][0] = g->p->s[i][1] = g->p->s[i][2] = 1.0f;
    }
}

static void rest_local(const Rig* g, int i, float* q) {
    int par = g->sk->parent[i];
    if (par < 0) { memcpy(q, g->rq[i], 16); return; }
    float c[4] = {-g->rq[par][0], -g->rq[par][1], -g->rq[par][2], g->rq[par][3]};
    rr_q_mul(q, c, g->rq[i]);
    rr_q_norm(q);
}

/* set node i's local rotation and derive its world rotation / position */
static void place(Rig* g, int i, const float* local_q) {
    int par = g->sk->parent[i];
    memcpy(g->p->q[i], local_q, 16);
    if (par < 0) {
        memcpy(g->wq[i], local_q, 16);
        memcpy(g->wp[i], g->p->t[i], 12);
        return;
    }
    rr_q_mul(g->wq[i], g->wq[par], local_q);
    rr_q_norm(g->wq[i]);
    float off[3];
    rr_q_rotate(off, g->wq[par], g->p->t[i]);
    for (int k = 0; k < 3; k++) g->wp[i][k] = g->wp[par][k] + off[k];
}

/* node i takes world rotation wq (absolute) */
static void place_world(Rig* g, int i, const float* wq) {
    int par = g->sk->parent[i];
    float l[4];
    if (par < 0) memcpy(l, wq, 16);
    else {
        float c[4] = {-g->wq[par][0], -g->wq[par][1], -g->wq[par][2], g->wq[par][3]};
        rr_q_mul(l, c, wq);
        rr_q_norm(l);
    }
    place(g, i, l);
}

/* node i: its bind-pose local rotation under the (posed) parent, then swung so the direction towards its child
 * (local offset c) points along d; delta = an extra world rotation applied first (twist, lean) or NULL */
static void aim(Rig* g, int i, int child, const float* d, const float* delta) {
    int par = g->sk->parent[i];
    float l[4], w[4], cur[3], sw[4], out[4];
    rest_local(g, i, l);
    if (par >= 0) rr_q_mul(w, g->wq[par], l);
    else memcpy(w, l, 16);
    if (delta) {
        float t[4];
        rr_q_mul(t, delta, w);
        memcpy(w, t, 16);
    }
    rr_q_rotate(cur, w, g->p->t[child]);
    rr_q_from_to(sw, cur, d);
    rr_q_mul(out, sw, w);
    rr_q_norm(out);
    place_world(g, i, out);
}

/* rest pose under the posed parent, with an optional extra world rotation */
static void rest_with(Rig* g, int i, const float* delta) {
    float l[4];
    rest_local(g, i, l);
    if (!delta) { place(g, i, l); return; }
    int par = g->sk->parent[i];
    float w[4], t[4];
    if (par >= 0) rr_q_mul(w, g->wq[par], l);
    else memcpy(w, l, 16);
    rr_q_mul(t, delta, w);
    place_world(g, i, t);
}

static void keep_game(Rig* g, int i) { place(g, i, g->p->q[i]); }

/* ---- motion curves ---- */
typedef struct { float u, z, y, toe; } FootKey;  /* ankle path relative to the hip, in units of leg length */
/* One stride of leg A (u = 0 foot strike). The loaded ankle stays at sole height. */
/* 2026-12-04 (Claude): proportions checked against measured high-speed runs (local study, numbers only): a short
 * stance (~20 % of the cycle), a long trailing leg that stays far behind the hip while the heel rises, then the
 * heel tucked under the hip while the knee drives through, and a reach that pulls back just before the strike. */
static const FootKey k_foot[] = {
    {0.00f, 0.40f, 0.00f, 5.0f},    /* strike, ahead of the hip, toe level */
    {0.10f, 0.02f, 0.00f, 0.0f},    /* sole loaded beneath the runner */
    {0.20f, -0.36f, 0.02f, -12.0f}, /* push: the heel starts to leave the ground */
    {0.29f, -0.60f, 0.24f, -50.0f}, /* toe-off, leg long behind */
    {0.39f, -0.64f, 0.84f, -100.0f}, /* trailing leg, heel high and far back */
    {0.52f, -0.46f, 0.80f, -85.0f}, /* the thigh starts forward, the heel stays up */
    {0.66f, -0.18f, 0.60f, -40.0f}, /* knee drives through, heel tucked under the hip */
    {0.80f, 0.32f, 0.44f, 0.0f},    /* shin swings out */
    {0.92f, 0.60f, 0.22f, 12.0f},   /* full reach, then pulls back into the strike */
    {1.00f, 0.40f, 0.00f, 5.0f},
};
/* (2026-12-04: a first path lifted the foot to hip height; the folded leg made the knee flip between frames) */

static float cr(float p0, float p1, float p2, float p3, float t) {  /* Catmull-Rom */
    float t2 = t * t, t3 = t2 * t;
    return 0.5f * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 + (-p0 + 3 * p1 - 3 * p2 + p3) * t3);
}

static void foot_at(float u, float boost, float* z, float* y, float* toe) {
    const int n = (int)(sizeof k_foot / sizeof k_foot[0]) - 1;  /* last = first + 1 cycle */
    u -= floorf(u);
    /* Pass through toe-off earlier under boost and give the time to recovery.
     * The offset and its slope vanish at strike, keeping the loop continuous. */
    float wave = sinf(PI_F * u);
    u += 0.13f * boost * wave * wave;
    int i = 0;
    while (i < n - 1 && u >= k_foot[i + 1].u) i++;
    float t = (u - k_foot[i].u) / (k_foot[i + 1].u - k_foot[i].u);
    int a = (i + n - 1) % n, b = i, c = i + 1, d = (i + 2) % n;
    if (c == n) c = 0;
    *z = cr(k_foot[a].z, k_foot[b].z, k_foot[c].z, k_foot[d].z, t);
    *y = cr(k_foot[a].y, k_foot[b].y, k_foot[c].y, k_foot[d].y, t);
    *toe = cr(k_foot[a].toe, k_foot[b].toe, k_foot[c].toe, k_foot[d].toe, t);
}

/* two-bone IK: hip h, target a, lengths l1 l2, pole direction pole -> knee k */
static void ik_knee(const float* h, float* a, float l1, float l2, const float* pole, float* k) {
    float v[3] = {a[0] - h[0], a[1] - h[1], a[2] - h[2]};
    /* the leg never folds past half its length: near full fold the knee direction is unstable */
    float dist = rr_len3(v), maxd = (l1 + l2) * 0.999f, mind = (l1 + l2) * 0.5f;
    if (dist < 1e-6f) { v[1] = -1e-3f; dist = 1e-3f; }
    if (dist > maxd || dist < mind) {
        float d2 = dist > maxd ? maxd : mind;
        for (int i = 0; i < 3; i++) a[i] = h[i] + v[i] * (d2 / dist);
        for (int i = 0; i < 3; i++) v[i] *= d2 / dist;
        dist = d2;
    }
    float dir[3] = {v[0], v[1], v[2]};
    rr_norm3(dir);
    float ca = (l1 * l1 + dist * dist - l2 * l2) / (2 * l1 * dist);
    if (ca > 1) ca = 1;
    if (ca < -1) ca = -1;
    float sa = sqrtf(1 - ca * ca);
    float pp[3];  /* pole made perpendicular to dir */
    float pd = rr_dot(pole, dir);
    for (int i = 0; i < 3; i++) pp[i] = pole[i] - dir[i] * pd;
    rr_norm3(pp);
    for (int i = 0; i < 3; i++) k[i] = h[i] + l1 * (ca * dir[i] + sa * pp[i]);
}

/* ---- the air: original on-foot jumps and tricks (Colors / Generations-style: a spring launch off the ramp, then
 * flips and spins one after another, then a ready-to-land pose). Directions in Sonic's body frame (+Y up, +Z
 * forward, x > 0 = outward on that limb's side). ---- */
typedef struct {
    float au[3], af[3], bu[3], bf[3];          /* arm A / B: upper arm, forearm */
    float at[3], as[3], bt[3], bs[3];          /* leg A / B: thigh, shin */
    float lean, head;                           /* torso lean forward, head pitch (chin down) in radians */
} AirPose;

static const AirPose P_LAUNCH = {  /* springing up off the ramp: arms up and out, legs together */
    {0.45f, 0.85f, 0.10f}, {0.30f, 0.95f, 0.15f}, {0.45f, 0.85f, 0.10f}, {0.30f, 0.95f, 0.15f},
    {0.05f, -0.95f, 0.25f}, {0.0f, -0.90f, -0.40f}, {0.05f, -0.95f, 0.20f}, {0.0f, -0.90f, -0.45f}, -0.10f, -0.15f};
static const AirPose P_FALL = {    /* ready to land: arms back and out, one leg reaching, one trailing */
    {0.50f, -0.15f, -0.70f}, {0.35f, -0.20f, -0.90f}, {0.55f, -0.10f, -0.65f}, {0.40f, -0.15f, -0.85f},
    {0.05f, -0.60f, 0.80f}, {0.0f, -1.0f, -0.10f}, {0.05f, -0.90f, -0.35f}, {0.0f, -0.40f, -0.90f}, 0.25f, 0.0f};
static const AirPose P_BALL = {    /* spin ball: curled tight, knees to the chest, arms round the shins, head down */
    {0.30f, -0.35f, 0.90f}, {-0.55f, -0.55f, 0.60f}, {0.30f, -0.35f, 0.90f}, {-0.55f, -0.55f, 0.60f},
    {0.10f, 0.55f, 0.85f}, {0.0f, -0.85f, -0.50f}, {0.10f, 0.55f, 0.85f}, {0.0f, -0.85f, -0.50f}, 1.15f, 0.65f};
static const AirPose P_TUCK = {    /* tucked flip: knees to the chest, hands at the shins */
    {0.35f, -0.10f, 0.95f}, {-0.40f, -0.50f, 0.75f}, {0.35f, -0.10f, 0.95f}, {-0.40f, -0.50f, 0.75f},
    {0.10f, 0.35f, 0.95f}, {0.0f, -0.95f, -0.30f}, {0.10f, 0.35f, 0.95f}, {0.0f, -0.95f, -0.30f}, 0.50f, 0.35f};
static const AirPose P_STAR = {    /* stretched for a corkscrew */
    {1.0f, 0.25f, 0.0f}, {1.0f, 0.30f, 0.0f}, {1.0f, 0.25f, 0.0f}, {1.0f, 0.30f, 0.0f},
    {0.25f, -0.95f, 0.0f}, {0.20f, -1.0f, 0.0f}, {0.25f, -0.95f, 0.0f}, {0.20f, -1.0f, 0.0f}, 0.0f, 0.0f};
static const AirPose P_TWIST = {   /* tornado spin: one arm straight up, one across the chest, a figure-four leg */
    {0.15f, 1.0f, 0.0f}, {0.10f, 1.0f, 0.0f}, {-0.60f, -0.20f, 0.60f}, {-0.90f, 0.10f, 0.30f},
    {0.05f, -1.0f, 0.0f}, {0.0f, -1.0f, 0.05f}, {0.30f, -0.30f, 0.90f}, {-0.60f, -0.60f, -0.40f}, 0.0f, -0.10f};
static const AirPose P_SPLIT = {   /* back flip with the legs split */
    {0.90f, 0.40f, -0.10f}, {0.90f, 0.50f, -0.10f}, {0.90f, 0.40f, -0.10f}, {0.90f, 0.50f, -0.10f},
    {0.05f, -0.15f, 1.0f}, {0.0f, -0.10f, 1.0f}, {0.05f, -0.15f, -1.0f}, {0.0f, 0.10f, -1.0f}, -0.20f, -0.20f};

typedef struct { const AirPose* pose; int axis; float turns; } Trick;  /* axis: 0 side (flip), 1 up (spin), 2 forward */
static const Trick k_tricks[] = {
    {&P_TUCK, 0, 1.0f},   /* front flip */
    {&P_STAR, 2, 1.0f},   /* corkscrew */
    {&P_TWIST, 1, 1.0f},  /* tornado spin */
    {&P_SPLIT, 0, -1.0f}, /* back flip, legs split */
    {&P_STAR, 2, -1.0f},  /* corkscrew the other way */
};
enum { N_TRICKS = (int)(sizeof k_tricks / sizeof k_tricks[0]) };
static const uint32_t ANIM_TRICK = 73, ANIM_LANDING_SOON = 13;  /* the game's racer animations (+0x764) */
static const float TRICK_SECONDS = 0.55f, TRICK_HOLD = 0.10f, LAUNCH_SECONDS = 0.28f;

static float smooth01(float t);
/* direction d (model space, +y up, +z forward) moved toward t by sweep angle in the side plane and by spread */
static void arm_blend(float* d, const float* t, float sgn, float w) {
    if (w <= 0.0f) return;
    float sd = atan2f(-d[2], -d[1]), st = atan2f(-t[2], -t[1]);  /* 0 = hanging down, + = behind, - = in front */
    float od = d[0] * sgn, ot = t[0] * sgn;
    float s = sd + (st - sd) * w, o = od + (ot - od) * w;
    float r = sqrtf(fmaxf(1.0f - o * o, 0.0f));
    if (fabsf(o) > 0.95f) { o = o > 0 ? 0.95f : -0.95f; r = sqrtf(1.0f - o * o); }
    d[0] = o * sgn;
    d[1] = -cosf(s) * r;
    d[2] = -sinf(s) * r;
}
static float smooth01(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3 - 2 * t); }
static void v3lerp(float* o, const float* a, const float* b, float t) { for (int i = 0; i < 3; i++) o[i] = a[i] + (b[i] - a[i]) * t; }
static void pose_lerp(AirPose* o, const AirPose* a, const AirPose* b, float t) {
    const float* pa = &a->au[0]; const float* pb = &b->au[0]; float* po = &o->au[0];
    for (int i = 0; i < 24; i++) po[i] = pa[i] + (pb[i] - pa[i]) * t;
    o->lean = a->lean + (b->lean - a->lean) * t;
    o->head = a->head + (b->head - a->head) * t;
}

/* per game step: follow the racer's air state, start tricks */
static const float BALL_MAX_SECONDS = 1.3f, UNROLL_SECONDS = 0.22f;
static void air_step(RunState* st, uint32_t state, uint32_t anim, int experimental_tricks, int ball_ok) {
    int in_air = state >= 6 && state <= 13;
    int tj = state >= 8 && state <= 13;
    if (in_air && !st->air) {
        st->air_t = 0; st->trick = -1; st->hold = 0; st->trick_jump = 0; st->pending = 0;
        st->ball = ball_ok && !tj;
        st->ball_t = st->unroll = 0;
    }
    if (!in_air || tj) st->ball = 0;
    if (st->ball) {
        st->ball_t += 1.0f / 60.0f;
        if (anim == ANIM_LANDING_SOON || st->ball_t > BALL_MAX_SECONDS || st->unroll > 0.0f)
            st->unroll = fminf(1.0f, st->unroll + 1.0f / (60.0f * UNROLL_SECONDS));
    }
    st->air = in_air;
    st->air_w += ((in_air ? 1.0f : 0.0f) - st->air_w) * (in_air ? 0.30f : 0.28f);
    if (!in_air) { st->trick = -1; st->air_anim = anim; return; }
    if (tj) st->trick_jump = 1;
    st->air_t += 1.0f / 60.0f;
    if (!experimental_tricks) return;
    /* the game's trick animation (73) starts with the take-off and again with each trick input: one of ours each */
    if (tj && anim == ANIM_TRICK && st->air_anim != ANIM_TRICK && st->pending < 2) st->pending++;
    if (anim == ANIM_LANDING_SOON) st->pending = 0;
    st->air_anim = anim;
    if (st->trick >= 0) {
        st->trick_t += 1.0f / (60.0f * TRICK_SECONDS);
        if (st->trick_t >= 1.0f) { st->trick = -1; st->hold = (int)(TRICK_HOLD * 60); }
    } else if (st->hold > 0) st->hold--;
    /* the next trick: a pending input, or the game's trick still playing (a held trick keeps going) */
    if (st->trick < 0 && st->hold <= 0 && tj && st->air_t >= LAUNCH_SECONDS &&
        (st->pending > 0 || anim == ANIM_TRICK)) {
        if (st->pending > 0) st->pending--;
        st->trick = st->trick_n++ % N_TRICKS;
        st->trick_t = 0;
    }
}

/* the air pose, written over the run pose (the caller blends the two) */
static void air_pose(Rig* g, RunState* st, float pelvis_rest, float side_sign_a, float hip_sign_a) {
    RrPose* p = g->p;
    const float side[3] = {1, 0, 0}, up[3] = {0, 1, 0}, fwd[3] = {0, 0, 1};
    AirPose ap;
    /* base: launch, easing into the ready-to-land pose */
    pose_lerp(&ap, &P_LAUNCH, &P_FALL, smooth01((st->air_t - LAUNCH_SECONDS * 0.6f) / 0.35f));
    float qb[4] = {0, 0, 0, 1};
    if (st->ball) {  /* forward roll, about 2.5 turns a second; unrolls upright into the landing pose */
        const float u = smooth01(st->unroll), turns = st->charge ? 7.0f : 2.5f;  /* the spin charge whirls */
        float a = st->ball_t * turns * 2.0f * PI_F;
        if (u > 0.0f) {
            float whole = ceilf(a / (2.0f * PI_F)) * 2.0f * PI_F;  /* finish the turn, land upright */
            a += (whole - a) * u;
        }
        float in = smooth01(st->ball_t / 0.06f);
        AirPose b;
        pose_lerp(&b, &P_LAUNCH, &P_BALL, in);
        pose_lerp(&ap, &b, &P_FALL, u);
        rr_q_axis(qb, side, a);
    }
    if (st->trick >= 0) {
        const Trick* tk = &k_tricks[st->trick];
        float t = st->trick_t;
        float in = smooth01(t / 0.22f) * (1.0f - smooth01((t - 0.78f) / 0.22f));
        AirPose b = ap;
        pose_lerp(&ap, &b, tk->pose, in);
        /* the game turns the racer itself in a trick jump (its flips and spins, e.g. the F-F degrees on the HUD,
         * PC capture 2026-12-03): our own turn would double it, so a trick only shapes the body. SR_RRRUN_SPIN=1
         * adds our turn (tests). */
        if (g_spin) {
            const float* ax = tk->axis == 0 ? side : tk->axis == 1 ? up : fwd;
            rr_q_axis(qb, ax, tk->turns * 2.0f * PI_F * smooth01(t));
        }
    }
    /* body root: rotate round the pelvis */
    {
        float pv[3] = {0, pelvis_rest * 0.97f, 0}, off[3];
        rr_q_rotate(off, qb, p->t[N_PELVIS]);
        for (int k = 0; k < 3; k++) p->t[N_BODY][k] = pv[k] - off[k];
        place(g, N_BODY, qb);
    }
    float ql[4];
    rr_q_axis(ql, side, ap.lean * 0.5f);
    {
        float w[4], t[4];
        rr_q_mul(t, qb, ql);
        rr_q_mul(w, t, g->rq[N_PELVIS]);
        place_world(g, N_PELVIS, w);
    }
    rest_with(g, 5, NULL);
    {
        float q1[4], qw[4];
        rr_q_axis(q1, side, ap.lean * 0.25f);
        rr_q_mul(qw, qb, q1);
        float c[4] = {-qb[0], -qb[1], -qb[2], qb[3]}, d[4];  /* the lean in the body frame */
        rr_q_mul(d, qw, c);
        rest_with(g, N_SPINE1, d);
        rest_with(g, N_SPINE2, d);
        rest_with(g, N_CHEST, NULL);
        float qh[4], dh[4];
        rr_q_axis(qh, side, ap.head - ap.lean * 0.5f);
        rr_q_mul(qw, qb, qh);
        rr_q_mul(dh, qw, c);
        rest_with(g, N_HEAD, dh);
    }
    for (int a = 0; a < 2; a++) {
        int c0 = a ? N_ARM_B : N_ARM_A;
        float sgn = a ? -side_sign_a : side_sign_a;
        const float* u = a ? ap.bu : ap.au;
        const float* f = a ? ap.bf : ap.af;
        float du[3] = {u[0] * sgn, u[1], u[2]}, df[3] = {f[0] * sgn, f[1], f[2]};
        rr_q_rotate(du, qb, du);
        rr_q_rotate(df, qb, df);
        rest_with(g, c0, NULL);
        aim(g, c0 + 1, c0 + 2, du, NULL);
        aim(g, c0 + 2, c0 + 3, df, NULL);
        rest_with(g, c0 + 3, NULL);
        for (int k = c0 + 4; k <= c0 + 9; k++) rest_with(g, k, NULL);
    }
    for (int l = 0; l < 2; l++) {
        int h0 = l ? N_LEG_B : N_LEG_A;
        float sgn = l ? -hip_sign_a : hip_sign_a;
        const float* t = l ? ap.bt : ap.at;
        const float* s = l ? ap.bs : ap.as;
        float dt[3] = {t[0] * sgn, t[1], t[2]}, ds[3] = {s[0] * sgn, s[1], s[2]};
        rr_q_rotate(dt, qb, dt);
        rr_q_rotate(ds, qb, ds);
        aim(g, h0, h0 + 1, dt, NULL);
        aim(g, h0 + 1, h0 + 2, ds, NULL);
        rest_with(g, h0 + 2, NULL);  /* in the air the shoe follows the shin through the trick */
        rest_with(g, h0 + 3, NULL);
        rest_with(g, h0 + 4, NULL);
    }
}

/* ---- Drift (user, 2026-12-06): a supplied drift animation, played while the game says the racer drifts (racer
 * +0xA28 bit 0x1 = drifting left, 0x2 = right, whichever trigger; PC RAM samples 2026-12-06). The local file
 * sonic-drift.rrdrift (never in the repo) is made by a converter from an animation the player supplies: six clips
 * (left start / loop / end, right start / loop / end), per frame the hips position (in hip heights), eight world
 * rotations relative to the source rest pose (hips, spine, chest, head, shoulder and hand per side) and ten limb
 * directions (upper arm, forearm per side; thigh, shin, foot per side), model space +Y up, +Z forward, +X the
 * left side. Without the file nothing changes. ---- */
enum { DRIFT_CLIPS = 6, DRIFT_F = 3 + 4 * 8 + 3 * 10 };
_Static_assert(DRIFT_F == 65, "RunState.drift_from holds one drift row");
static struct { int tried, ok, n[DRIFT_CLIPS]; float fps[DRIFT_CLIPS]; float* d[DRIFT_CLIPS]; } g_drift;
static void drift_load(void) {
    if (g_drift.tried) return;
    g_drift.tried = 1;
    FILE* f = rs_fopen(rs_row_of_character(0), "drift.rrdrift");
    if (!f) return;
    char magic[4];
    uint32_t clips = 0, per = 0;
    int ok = fread(magic, 1, 4, f) == 4 && !memcmp(magic, "RDR1", 4) && fread(&clips, 4, 1, f) == 1 &&
             fread(&per, 4, 1, f) == 1 && clips == DRIFT_CLIPS && per == DRIFT_F;
    for (int c = 0; ok && c < DRIFT_CLIPS; c++) {
        uint32_t n = 0;
        ok = fread(&n, 4, 1, f) == 1 && fread(&g_drift.fps[c], 4, 1, f) == 1 && n > 0 && n < 4096 &&
             g_drift.fps[c] > 1.0f && g_drift.fps[c] < 240.0f;
        if (!ok) break;
        g_drift.n[c] = (int)n;
        g_drift.d[c] = malloc(sizeof(float) * DRIFT_F * n);
        ok = g_drift.d[c] && fread(g_drift.d[c], sizeof(float) * DRIFT_F, n, f) == n;
    }
    fclose(f);
    g_drift.ok = ok;
    rt_log("[rrrun] drift animation %s", ok ? "loaded" : "not usable");
}
static float drift_len(int c) { return (float)g_drift.n[c] / g_drift.fps[c]; }
static void drift_row(const RunState* st, float* out);
/* per game step: side 1 left / 2 right, phase 0 start, 1 loop, 2 end.
 * The drift logic (user's note, 2026-12-09): the animation follows the triggers, not the stick. It starts on any
 * L or R press, even a light tap. Its side is chosen once, when it starts (the way the game says he is turning,
 * else the trigger pressed), and stays for that whole drift however the stick moves. On release it plays the
 * exit; a new press during the exit goes back into the loop from the pose shown at that moment (short cross-fade),
 * on the same side. Only when an exit has finished can the next drift pick a new side. */
static void drift_step(RunState* st, uint32_t state, int on, uint32_t flags, int trigger_side) {
    const float dt = 1.0f / 60.0f;
    on = on && state == 5 && !g_settings.shoes_plain_drift;
    if (st->drift_xf < 1.0f) st->drift_xf = fminf(1.0f, st->drift_xf + 1.0f / 8.0f);
    if (on && !st->drift_side) {
        uint32_t turning = flags & 3u;
        st->drift_side = turning == 1u ? 1 : turning == 2u ? 2 : trigger_side ? trigger_side : 1;
        st->drift_phase = 0;
        st->drift_t = 0;
        st->drift_xf = 1.0f;
    } else if (on && st->drift_phase == 2) {
        /* pressed again while leaving. Within the first fifth of a second, on the same side: the same drift goes
         * on, back into its loop. Later, or with the other trigger: a fresh drift that picks its side anew. Either
         * way it starts from the pose shown now (the exit clip runs well over half a second: waiting for its end
         * made an opposite drift come out on the old side, PC test 2026-12-10). */
        uint32_t turning = flags & 3u;
        int fresh_side = turning == 1u ? 1 : turning == 2u ? 2 : trigger_side ? trigger_side : st->drift_side;
        int resume = st->drift_t < 0.2f && (!trigger_side || trigger_side == st->drift_side);
        drift_row(st, st->drift_from);
        if (!resume) st->drift_side = fresh_side;
        st->drift_phase = resume ? 1 : 0;
        st->drift_t = 0;
        st->drift_xf = 0.0f;
    } else if (!on && st->drift_side && st->drift_phase != 2) {
        drift_row(st, st->drift_from);
        st->drift_phase = 2;
        st->drift_t = 0;
        st->drift_xf = 0.0f;
    } else if (st->drift_side) {
        st->drift_t += dt;
        int c = (st->drift_side - 1) * 3 + st->drift_phase;
        if (st->drift_phase == 0 && st->drift_t >= drift_len(c)) {
            st->drift_t -= drift_len(c);
            st->drift_phase = 1;
        } else if (st->drift_phase == 1) {
            st->drift_t = fmodf(st->drift_t, drift_len(c));
        } else if (st->drift_phase == 2 && st->drift_t >= drift_len(c)) {
            st->drift_side = 0;
            st->drift_xf = 1.0f;
        }
    }
    float target = 0.0f;
    if (st->drift_side) {
        int c = (st->drift_side - 1) * 3 + 2;
        target = st->drift_phase < 2 ? 1.0f : 1.0f - smooth01((st->drift_t - drift_len(c) * 0.6f) / (drift_len(c) * 0.4f));
    }
    st->drift_w += (target - st->drift_w) * (target > st->drift_w ? 0.35f : 0.25f);
    {   /* SR_DRIFTLOG=1: one line per change of the drift's side or phase */
        static int lg = -1, last = -1;
        if (lg < 0) lg = getenv("SR_DRIFTLOG") != NULL;
        int now = st->drift_side * 10 + st->drift_phase + (on ? 100 : 0);
        if (lg && st == &g_run[0] && now != last) {
            last = now;
            rt_log("[drift] step %u: held %d, side %d, phase %d, state %u, turning flags %u, trigger side %d", ld32(STEP_COUNTER), on,
                   st->drift_side, st->drift_phase, state, flags & 3u, trigger_side);
        }
    }
}
static void drift_row_raw(const RunState* st, float* out);
static void drift_row(const RunState* st, float* out) {
    drift_row_raw(st, out);
    if (st->drift_xf >= 1.0f) return;
    /* cross-fade from the pose shown when the phase changed by hand (release, or a press during the exit) */
    float u = smooth01(st->drift_xf);
    const float* a = st->drift_from;
    for (int k = 0; k < 3; k++) out[k] = a[k] + (out[k] - a[k]) * u;
    for (int q = 0; q < 8; q++) rr_q_slerp(out + 3 + 4 * q, a + 3 + 4 * q, out + 3 + 4 * q, u);
    for (int v = 0; v < 10; v++) {
        float* o = out + 35 + 3 * v;
        for (int k = 0; k < 3; k++) o[k] = a[35 + 3 * v + k] + (o[k] - a[35 + 3 * v + k]) * u;
        rr_norm3(o);
    }
}
static void drift_row_raw(const RunState* st, float* out) {
    int c = (st->drift_side ? st->drift_side - 1 : 0) * 3 + (st->drift_side ? st->drift_phase : 2);
    int n = g_drift.n[c];
    float x = (st->drift_side ? st->drift_t : drift_len(c)) * g_drift.fps[c];
    int i = (int)x;
    float u = x - (float)i;
    int j = i + 1;
    if (c % 3 == 1) { i %= n; j %= n; }
    else { if (i > n - 1) i = n - 1; if (j > n - 1) j = n - 1; }
    const float *a = g_drift.d[c] + DRIFT_F * i, *b = g_drift.d[c] + DRIFT_F * j;
    for (int k = 0; k < 3; k++) out[k] = a[k] + (b[k] - a[k]) * u;
    for (int q = 0; q < 8; q++) {
        const float *qa = a + 3 + 4 * q, *qb = b + 3 + 4 * q;
        float dot = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3], sg = dot < 0 ? -1.0f : 1.0f;
        float* o = out + 3 + 4 * q;
        for (int k = 0; k < 4; k++) o[k] = qa[k] + (sg * qb[k] - qa[k]) * u;
        rr_q_norm(o);
    }
    for (int v = 0; v < 10; v++) {
        const float *va = a + 35 + 3 * v, *vb = b + 35 + 3 * v;
        float* o = out + 35 + 3 * v;
        for (int k = 0; k < 3; k++) o[k] = va[k] + (vb[k] - va[k]) * u;
        rr_norm3(o);
    }
}
static void place_delta(Rig* g, int i, const float* d) {
    float w[4];
    rr_q_mul(w, d, g->rq[i]);
    rr_q_norm(w);
    place_world(g, i, w);
}
static void drift_pose(Rig* g, const float* r, float pelvis_rest, float side_sign_a, float hip_sign_a) {
    RrPose* p = g->p;
    const float *D = r + 3, *V = r + 35;
    static const float q0[4] = {0, 0, 0, 1};
    for (int k = 0; k < 3; k++) p->t[N_BODY][k] = r[k] * pelvis_rest - p->t[N_PELVIS][k];
    place(g, N_BODY, q0);
    place_delta(g, N_PELVIS, D);
    rest_with(g, 5, NULL);
    place_delta(g, N_SPINE1, D + 4);
    place_delta(g, N_SPINE2, D + 8);
    place_delta(g, N_CHEST, D + 8);
    place_delta(g, N_HEAD, D + 12);
    for (int a = 0; a < 2; a++) {
        int c0 = a ? N_ARM_B : N_ARM_A, left = (a == 0) == (side_sign_a > 0);
        place_delta(g, c0, D + (left ? 16 : 24));
        aim(g, c0 + 1, c0 + 2, V + (left ? 0 : 6), NULL);
        aim(g, c0 + 2, c0 + 3, V + (left ? 3 : 9), NULL);
        place_delta(g, c0 + 3, D + (left ? 20 : 28));
        for (int k = c0 + 4; k <= c0 + 9; k++) rest_with(g, k, NULL);
    }
    for (int l = 0; l < 2; l++) {
        int h0 = l ? N_LEG_B : N_LEG_A, left = (l == 0) == (hip_sign_a > 0);
        const float* v = V + (left ? 12 : 21);
        aim(g, h0, h0 + 1, v, NULL);
        aim(g, h0 + 1, h0 + 2, v + 3, NULL);
        aim(g, h0 + 2, h0 + 3, v + 6, NULL);
        rest_with(g, h0 + 3, NULL);
        rest_with(g, h0 + 4, NULL);
    }
}

/* ---- Running Shoes movement (offline prototype; user 2026-12-04: "he goes forward only when the stick points
 * up, like the modern games"). Player 1's Sonic, on the ground (state 5), not boosting, never in an online room.
 * The game still accelerates him up to its top speed; each game step this caps the speed at a target that follows
 * the stick: up = run (how far up = how fast), sideways = steer without losing speed, let go = slow to a stop,
 * down = brake, then walk backward on the Shoes in manual mode. Auto Accelerate uses L or R instead.
 * It changes game memory (racer +0xAAC),
 * so it runs on game steps (deterministic) and is off with
 * SR_RRMOVE=0. Controller struct (racer +0x0): +0x18 stick x, +0x19 stick y (s8, up > 0, about +-100)
 * [confirmed, PC log 2026-12-04]. ---- */
static int g_move = -1;
int shadow_shoes_racer(uint32_t racer);  /* shoes_gear.c */
void rr_move_step(uint32_t racer) {
    env_init();
    if (g_move < 0) {
        const char* e = getenv("SR_RRMOVE");
        g_move = g_env && !(e && e[0] == '0');
    }
    /* a racer on Sonic's Shoes (shoes_gear.c); the prototype switch SR_RRANIM=1 also takes player 1 on any gear */
    if (!g_move) return;
    int shadow = shadow_shoes_racer(racer);  /* Shadow's Shoes follow the same option (user, 2026-12-10) */
    int shoes = shoes_racer_on(racer) || shadow;
    if (!shoes && !(racer == GAME_PLAYERS && rr_dev_switch())) return;
    /* Shadow can race without Sonic's pose code ever loading the movement settings. */
    tune_poll();
    if (T.move_on < 0.5f) return;
    uint32_t pad = ld32(racer);
    if (pad < GAME_PAD_BASE || pad >= GAME_PAD_BASE + 4 * GAME_PAD_SIZE) return;
    if (g_log >= 3) {  /* controller struct dump, when it changes */
        static uint8_t prev[0x30];
        uint8_t cur[0x30];
        for (int i = 0; i < 0x30; i++) cur[i] = ld8(pad + (uint32_t)i);
        if (memcmp(cur, prev, sizeof cur)) {
            char line[200];
            int n = 0;
            for (int i = 0; i < 0x30; i++)
                n += snprintf(line + n, sizeof line - (size_t)n, "%02x%s", cur[i], (i & 3) == 3 ? " " : "");
            rt_log("[rrmove] step %u pad %s", ld32(STEP_COUNTER), line);
            memcpy(prev, cur, sizeof prev);
        }
    }
    /* Sonic, and Shadow on his Shoes. Online he keeps the game's own pace (accelerates by himself, like any gear): this stick pace
     * follows a local option and a local tuning file, which game memory may not follow in a session. */
    int shoes_like_sonic(uint32_t racer);
    if (netplay_in_session() || (!shoes_like_sonic(racer) && ld8(racer + GAME_RACER_CHARACTER) != 0 && !shadow)) return;
    const int auto_accel = g_settings.shoes_auto_accel;
    if (shoes && !shoes_race_started()) return;
    if (ld8(racer + R_STATE) != 5 || (ld32(racer + R_FLAGS) & (F_BOOST | F_DRIFT_DASH))) return;
    int sx = (int8_t)ld8(pad + 0x18), sy = (int8_t)ld8(pad + 0x19);
    float kmh = ldf(racer + R_SPEED) * 216.0f, top = ldf(racer + 0xAB4u) * 216.0f;
    if (!isfinite(kmh) || !(top > 0)) return;
    float dead = T.move_dead, up = sy > dead ? ((float)sy - dead) / (80.0f - dead) : 0.0f;
    if (up > 1) up = 1;
    const uint32_t brake_buttons = 0x0200u | 0x0400u;  /* L and R in the game's held button field */
    int triggers = (ld32(pad + 8) & brake_buttons) != 0;
    int steering = sx > T.move_dead || sx < -T.move_dead;
    if (triggers && steering) return;  /* give the native drift handler the entry frame too */
    const float reverse_max = 24.0f, reverse_entry = 40.0f;
    int reverse = shoes && !auto_accel && sy < -reverse_entry;
    if ((reverse && kmh <= T.move_brake) || kmh < 0.0f) {
        float target = reverse ? -reverse_max * fminf((-sy - reverse_entry) / (80.0f - reverse_entry), 1.0f) : 0.0f;
        float v = fminf(kmh + 1.0f, fmaxf(kmh - 1.0f, target));
        st32(racer + R_SPEED, f32_as_u32(v / 216.0f));
        st32(racer + R_ACCELERATION, 0);
        return;
    }
    int braking = sy < -40;
    if (auto_accel) {
        braking = triggers;
        up = braking ? 0.0f : 1.0f;
    }
    int shoes_momentum_kept(uint32_t racer);
    if (!braking && up > 0.0f && kmh > top && shoes_momentum_kept(racer)) return;  /* out of a boost: only the slow loss (shoes_gear.c) */
    float target = top * up;
    if (!braking && (sx > 40 || sx < -40) && sy > -24 && target < kmh) target = kmh;  /* steering keeps the pace */
    float decel = braking ? T.move_brake : T.move_coast;  /* km/h per step */
    if (target == 0.0f && kmh <= decel) {
        /* Clear the native acceleration at rest so the next step cannot creep forward. */
        st32(racer + R_SPEED, 0);
        st32(racer + R_ACCELERATION, 0);
        return;
    }
    if (kmh <= target) return;  /* the game accelerates as usual */
    float v = kmh - decel;
    if (v < target) v = target;
    st32(racer + R_SPEED, f32_as_u32(v / 216.0f));
}

/* Native steering can turn the whole body even when the Shoes are stopped. */
uint32_t rr_stationary_steering(uint32_t racer, uint32_t raw) {
    if (!shoes_racer_on(racer) || !shoes_race_started() ||
        ld8(racer + R_STATE) != 5 || (ld32(racer + R_FLAGS) & (F_BOOST | F_DRIFT_DASH)) ||
        !(fabsf(ldf(racer + R_SPEED)) < 1.0f / 216.0f)) return raw;
    const int dead = 25, full = 80;
    int stick = (int8_t)raw;
    int mag = abs(stick);
    if (mag <= dead) return 0;
    if (mag >= full) return raw;
    int scaled = (mag - dead) * full / (full - dead);
    return (uint8_t)(stick < 0 ? -scaled : scaled);
}

static int has_rider_rig(const RrSkel* sk) {
    return sk->n == N_SONIC && sk->parent[N_LEG_A + 4] == N_LEG_A + 3 && sk->parent[N_ARM_B + 3] == N_ARM_B + 2 &&
           sk->parent[N_HEAD] == N_CHEST;
}

/* ---- Super Sonic's flight clips (2026-12-26): five loops made from DHedge's "Flying Super Sonic" mod
 * (tools/super_flight/convert.py): straight ahead, turning left / right, drifting left / right. The optional file
 * super-sonic/flight.rrflight sits beside the game. Not shown in normal play yet (rr_super_flight_ready).
 * Rows as the drift's above. Picture only: game memory and the online checksum do not change. ---- */
enum { FLY_AHEAD, FLY_LEFT, FLY_RIGHT, FLY_DRIFT_L, FLY_DRIFT_R, FLY_RISE, FLY_LAUNCH, FLY_HOVER, FLY_CHANGE, FLY_CLIPS };  /* HOVER: Toei Sonic Fan's Super Sonic SADX (add_hover.py) */
static struct { int state, n[FLY_CLIPS]; float fps[FLY_CLIPS]; float* d[FLY_CLIPS]; } g_fly;
static int emerald_preview(void) {
    int party_active(void);                                 /* party.c */
    static int on = -1;
    if (on < 0) { const char* e = getenv("SR_EMERALDS"); on = e && atoi(e) == 2; }
    return on || party_active();
}
int rr_super_flight_ready(void) {
    if (g_fly.state) return g_fly.state > 0;
    g_fly.state = -1;
    /* Off on the Chaos Emerald (user, 2026-12-26: his board keeps popping up on some actions): the clips are for Running
     * Gear Sonic's coming emerald ability, which has no board. SR_FLYCLIP=1 shows them on Super Sonic (tests). */
    const char* e = getenv("SR_FLYCLIP");
    FILE* f = !(e && e[0] == '1') && !emerald_preview() ? NULL : fopen("super-sonic/flight.rrflight", "rb");
    if (!f) return 0;
    char magic[4];
    uint32_t clips = 0, per = 0;
    int ok = fread(magic, 1, 4, f) == 4 && !memcmp(magic, "RFL1", 4) && fread(&clips, 4, 1, f) == 1 &&
             fread(&per, 4, 1, f) == 1 && clips == FLY_CLIPS && per == DRIFT_F;
    for (int c = 0; ok && c < FLY_CLIPS; c++) {
        uint32_t n = 0;
        ok = fread(&n, 4, 1, f) == 1 && fread(&g_fly.fps[c], 4, 1, f) == 1 && n > 0 && n < 4096 &&
             g_fly.fps[c] > 1.0f && g_fly.fps[c] < 240.0f;
        if (!ok) break;
        g_fly.n[c] = (int)n;
        g_fly.d[c] = malloc(sizeof(float) * DRIFT_F * n);
        ok = g_fly.d[c] && fread(g_fly.d[c], sizeof(float) * DRIFT_F, n, f) == n;
        for (uint32_t k = 0; ok && k < DRIFT_F * n; k++) ok = isfinite(g_fly.d[c][k]);
    }
    fclose(f);
    g_fly.state = ok ? 1 : -1;
    rt_log("[flight] Super Sonic's flight clips %s", ok ? "loaded" : "not usable");
    return ok;
}
/* Excalibur Sonic's poses (Limitless Possibilites' "Black Knight Sonic", tools/super_flight/excalibur_flight.py): the sword trails at
 * his side as he flies and points ahead in a boost (user, 2026-12-27) */
enum { EX_AHEAD, EX_LEFT, EX_RIGHT, EX_BOOST, EX_BOOST_L, EX_BOOST_R, EX_HOVER, EX_CLIPS, SLASHES = 16 /* at most */ };
typedef struct { int state, clips, n[SLASHES]; float fps[SLASHES]; float* d[SLASHES]; } ExClips;
static ExClips g_ex, g_slash;
static int ex_load(ExClips* x, const char* path, uint32_t clips) {  /* clips 0: as many as it holds */
    if (x->state) return x->state > 0;
    x->state = -1;
    FILE* f = fopen(path, "rb");
    char magic[4];
    uint32_t h[2] = {0, 0};
    int ok = f && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RFL1", 4) && fread(h, 8, 1, f) == 1 && (clips ? h[0] == clips : h[0] && h[0] <= SLASHES) && h[1] == DRIFT_F;
    if (ok && !clips) clips = h[0];
    x->clips = (int)clips;
    for (uint32_t c = 0; ok && c < clips; c++) {
        uint32_t n = 0;
        ok = fread(&n, 4, 1, f) == 1 && fread(&x->fps[c], 4, 1, f) == 1 && n > 0 && n < 4096 && x->fps[c] > 1.0f && x->fps[c] < 240.0f;
        x->n[c] = (int)n;
        x->d[c] = ok ? malloc(sizeof(float) * DRIFT_F * n) : NULL;
        ok = x->d[c] && fread(x->d[c], sizeof(float) * DRIFT_F, n, f) == n;
        for (uint32_t k = 0; ok && k < DRIFT_F * n; k++) ok = isfinite(x->d[c][k]);
    }
    if (f) fclose(f);
    x->state = ok ? 1 : -1;
    rt_log("[excalibur] %s %s", path, ok ? "loaded" : "not usable");
    return ok;
}
int rr_excalibur_ready(void) {
    static int body = -1;
    if (body < 0) { FILE* f = fopen("excalibur/body.rrbody", "rb"); body = f != NULL; if (f) fclose(f); }
    return body && ex_load(&g_ex, "excalibur/flight.rrflight", EX_CLIPS);
}
static ExClips g_burst;
int rr_excalibur_burst(void) { return ex_load(&g_burst, "excalibur/burst.rrflight", 1); }
static void row_mix(float* a, const float* b, float u) {
    for (int k = 0; k < 3; k++) a[k] += (b[k] - a[k]) * u;
    for (int q = 0; q < 8; q++) rr_q_slerp(a + 3 + 4 * q, a + 3 + 4 * q, b + 3 + 4 * q, u);
    for (int v = 0; v < 10; v++) {
        float* o = a + 35 + 3 * v;
        for (int k = 0; k < 3; k++) o[k] += (b[35 + 3 * v + k] - o[k]) * u;
        rr_norm3(o);
    }
}
static void clip_row(const float* d, int n, float fps, uint32_t step, float* out) {
    float x = fmodf((float)(step % 36000u) / 60.0f * fps, (float)n);
    int i = (int)x % n;
    memcpy(out, d + DRIFT_F * i, sizeof(float) * DRIFT_F);
    row_mix(out, d + DRIFT_F * ((i + 1) % n), x - (float)(int)x);
}
static void fly_row(int c, uint32_t step, float* out) { clip_row(g_fly.d[c], g_fly.n[c], g_fly.fps[c], step, out); }
static void ex_row(int c, uint32_t step, float* out) { clip_row(g_ex.d[c], g_ex.n[c], g_ex.fps[c], step, out); }
/* The clips were made for wider hips and smaller shoes: here his feet met and the soles cut through each other (user,
 * 2026-12-26). Both legs turn outward, along his own hips, until the ankles are a shoe's width apart seen along the shins. */
static void fly_spread(float* row, const float* hip_a, const float* hip_b, float l1, float l2, int left_a) {
    static float need = -1.0f;
    if (need < 0) { const char* e = getenv("SR_FLYFEET"); need = e ? (float)atof(e) : 0.26f; }  /* tests: another width */
    float *va = row + 35 + (left_a ? 12 : 21), *vb = row + 35 + (left_a ? 21 : 12), out[3], along[3], gap[3];
    const float across[3] = {left_a ? 1.0f : -1.0f, 0, 0};
    rr_q_rotate(out, row + 3, across);  /* from leg B to leg A */
    for (int pass = 0; pass < 3; pass++) {
        for (int k = 0; k < 3; k++) {
            along[k] = va[3 + k] + vb[3 + k];
            gap[k] = hip_a[k] - hip_b[k] + (va[k] - vb[k]) * l1 + (va[3 + k] - vb[3 + k]) * l2;
        }
        rr_norm3(along);
        float d = gap[0] * along[0] + gap[1] * along[1] + gap[2] * along[2];
        for (int k = 0; k < 3; k++) gap[k] -= along[k] * d;
        float push = (need - rr_len3(gap)) / (2.0f * (l1 + l2));
        if (push <= 0.0f) return;
        for (int seg = 0; seg < 2; seg++) {
            for (int k = 0; k < 3; k++) {
                va[3 * seg + k] += out[k] * push;
                vb[3 * seg + k] -= out[k] * push;
            }
            rr_norm3(va + 3 * seg);
            rr_norm3(vb + 3 * seg);
        }
    }
}
static void fly_pose(const RrSkel* sk, RrPose* p, float* row, float weight, float upright, float hands);
/* The straight, turning and drifting clips mixed by the stick and the drift flags: one row. */
static void fly_mix(uint32_t step, float side, float dr, float* row) {
    float other[DRIFT_F];
    fly_row(FLY_AHEAD, step, row);
    if (fabsf(side) > 0.01f) {
        fly_row(side < 0 ? FLY_LEFT : FLY_RIGHT, step, other);
        row_mix(row, other, fabsf(side));
    }
    if (fabsf(dr) > 0.01f) {
        fly_row(dr < 0 ? FLY_DRIFT_L : FLY_DRIFT_R, step, other);
        row_mix(row, other, fabsf(dr));
    }
    row[1] += 1.15f + 0.03f * sinf((float)(step % 150u) * (2.0f * PI_F / 150.0f));  /* hips, in hip heights */
}

/* ---- Preview: Running Gear Sonic turns Super during a race (user's idea, 2026-12-26). Picture only: speed, rings and
 * rules stay as they are. He rises with his arms out while the emeralds close in (gx_emeralds.h), turns gold in the
 * flash, rolls forward out of it and flies until Z is pressed again or the race ends. ---- */
static struct { uint32_t eased; float w, side, drift, hover, boost; } g_emerald_pose[8];
float rr_emerald_boost(int ri) { return ri >= 0 && ri < 8 ? smooth01(g_emerald_pose[ri].boost) : 0.0f; }
static void ex_mix(uint32_t step, float side, float drift, float boost, float* row) {
    float other[DRIFT_F], b[DRIFT_F];
    side = fmaxf(-1.0f, fminf(1.0f, side + 0.7f * drift));
    ex_row(EX_AHEAD, step, row);
    if (fabsf(side) > 0.01f) { ex_row(side < 0 ? EX_LEFT : EX_RIGHT, step, other); row_mix(row, other, fabsf(side)); }
    if (boost > 0.01f) {
        ex_row(EX_BOOST, step, b);
        if (fabsf(side) > 0.01f) { ex_row(side < 0 ? EX_BOOST_L : EX_BOOST_R, step, other); row_mix(b, other, fabsf(side)); }
        row_mix(row, b, smooth01(boost));
    }
    row[1] += 1.15f + 0.03f * sinf((float)(step % 150u) * (2.0f * PI_F / 150.0f));
}
int rr_emerald_body(void) {
    static int there = -1;
    if (there < 0) { FILE* f = fopen("super-sonic/body.rrbody", "rb"); there = f != NULL; if (f) fclose(f); }
    return there;
}
/* Regular Sonic's sword attack when he hits somebody (rockymodsepik's "Black Knight Sonic"; a new one each time: user,
 * 2026-12-27): the whole body, out of his run and back into it */
static float g_slash_w[8];
int rr_slash_count(void);
/* The game's stopping attack (state 21) lasts 56 steps and its blow falls near the 26th. For a longer combo the scene waits, so that the blow
 * falls on the last strike (emerald_form.c excalibur_scene_step): how many steps before the blow, and after it */
int rr_slash_waits(int c, int after) {
    static const uint8_t k_blow[4] = {58, 68, 54, 53};  /* tools/super_flight/excalibur_attacks.py */
    if (c < 0 || c >= 4 || c >= rr_slash_count()) return 0;
    const int n = after ? g_slash.n[c] - k_blow[c] - 30 : k_blow[c] - 26;
    return n > 0 ? n : 0;
}
int rr_slash_count(void) { return ex_load(&g_slash, "excalibur/attack.rrflight", 0) ? g_slash.clips : 0; }
/* Shadow throws his Chaos Spear (tools/super_flight/chaos_throw.py: his own move, on the ride and in a boost): his back, head and arms
 * over whatever his legs do */
void rr_chaos_throw(const RrSkel* sk, RrPose* p) {
    int chaos_throw(uint32_t racer, int* boost);  /* chaos_shadow.c */
    static ExClips clips;
    static RrPose full;
    int boost = 0;
    if (sk->menu || !has_rider_rig(sk)) return;
    const int since = chaos_throw(sk->racer, &boost);
    if (since < 0 || !ex_load(&clips, "chaos/throw.rrflight", 2)) return;
    const float x = (float)since / 60.0f * clips.fps[boost], last = (float)(clips.n[boost] - 1);
    const float w = smooth01((x + 1.0f) / 4.0f) * (1.0f - smooth01((x - (last - 9.0f)) / 9.0f));
    if (w <= 0.0f) return;
    int i = (int)x;
    if (i > clips.n[boost] - 2) i = clips.n[boost] - 2;
    float row[DRIFT_F];
    memcpy(row, clips.d[boost] + DRIFT_F * i, sizeof row);
    row_mix(row, clips.d[boost] + DRIFT_F * (i + 1), fminf(x - (float)i, 1.0f));
    full = *p;
    fly_pose(sk, &full, row, 1.0f, 0.0f, 1.0f);
    for (int k = N_SPINE1; k < N_LEG_A; k++) rr_q_slerp(p->q[k], p->q[k], full.q[k], w);
}
/* A rider on an added bike (bike_gear.c): the whole body by the row, his hands and feet are already where the bike has them */
void rr_bike_pose(const RrSkel* sk, RrPose* p, float* row, float w) {
    static Rig g;
    static RrPose from;
    if (w <= 0.0f || sk->menu || !has_rider_rig(sk)) return;
    from = *p;
    g.sk = sk;
    g.p = p;
    bind_pose(&g);
    bind_offsets(&g);
    for (int i = 0; i < N_BODY; i++) keep_game(&g, i);
    drift_pose(&g, row, g.rp[N_PELVIS][1], g.rp[N_ARM_A + 1][0] - g.rp[N_CHEST][0] >= 0 ? 1.0f : -1.0f, g.rp[N_LEG_A][0] >= 0 ? 1.0f : -1.0f);
    for (int i = 0; i < sk->n; i++) {
        rr_q_slerp(p->q[i], from.q[i], p->q[i], w);
        v3lerp(p->t[i], from.t[i], p->t[i], w);
        memcpy(p->s[i], from.s[i], sizeof p->s[i]);
    }
}
/* His Chaos Blast (tools/super_flight/chaos_blast.py: his own move of 2005): the whole body, over his ride and back into it */
void rr_chaos_blast(const RrSkel* sk, RrPose* p) {
    int chaos_blast(uint32_t racer);  /* chaos_shadow.c */
    static ExClips clips;
    static RrPose full;
    static float shown[8];
    if (sk->menu || !has_rider_rig(sk) || sk->index < 0 || sk->index >= 8) return;
    const int n = chaos_blast(sk->racer), state = ld8(sk->racer + R_STATE);
    if (n < 0 || !ex_load(&clips, "chaos/blast.rrflight", 1)) { shown[sk->index] = 0.0f; return; }
    /* tricks and rails keep the game's own moves */
    const float want = state >= 5 && state <= 7 ? 1.0f : 0.0f;
    shown[sk->index] = n == 0 ? want : shown[sk->index] + fmaxf(-0.125f, fminf(0.125f, want - shown[sk->index]));
    const float w = smooth01(((float)n + 1.0f) / 10.0f) * (1.0f - smooth01(((float)n - 156.0f) / 26.0f)) * smooth01(shown[sk->index]);
    if (w <= 0.0f) return;
    float row[DRIFT_F];
    memcpy(row, clips.d[0] + DRIFT_F * (n < clips.n[0] ? n : clips.n[0] - 1), sizeof row);
    full = *p;
    fly_pose(sk, &full, row, 1.0f, 0.0f, 1.0f);
    for (int i = 0; i < sk->n; i++) {
        rr_q_slerp(p->q[i], p->q[i], full.q[i], w);
        v3lerp(p->t[i], p->t[i], full.t[i], w);
    }
}
/* Silver's Psycho Smash (tools/super_flight/psycho_smash.py: his own moves of Project '06): he rises and gathers, holds it, throws his arms wide */
void rr_psycho_smash(const RrSkel* sk, RrPose* p) {
    int psycho_smash_pose(uint32_t racer, int* at);  /* chaos_shadow.c */
    const char* registry_smash_file(const char* file, char* out, size_t n);
    static ExClips clips, fast;          /* fast: the Teleport Dash's one clip */
    static RrPose full;
    static struct { float w, row[DRIFT_F]; } was[8];
    static char path[600], dash[600];
    int at = 0;
    if (sk->menu || !has_rider_rig(sk) || sk->index < 0 || sk->index >= 8) return;
    const int c = psycho_smash_pose(sk->racer, &at), state = ld8(sk->racer + R_STATE);
    const float want = c >= 0 && state >= 5 && state <= 7 && (c < 2 || at < (c == 3 ? 15 : 58)) ? 1.0f : 0.0f;  /* tricks and rails keep the game's own moves */
    if (!path[0]) { registry_smash_file("smash.rrflight", path, sizeof path); registry_smash_file("dash.rrflight", dash, sizeof dash); }
    if (want > 0.0f && !(c == 3 ? ex_load(&fast, dash, 1) : ex_load(&clips, path, 3))) return;
    if (want > 0.0f && c == 3) memcpy(was[sk->index].row, fast.d[0] + DRIFT_F * (at % (fast.n[0] - 1)), sizeof was[0].row);
    else if (want > 0.0f) {
        const int n = c == 1 ? (at - 55) % (clips.n[1] - 1) : at < clips.n[c] ? at : clips.n[c] - 1;
        const float* to = clips.d[c] + DRIFT_F * n;
        if (was[sk->index].w < 0.02f || c != 2) memcpy(was[sk->index].row, to, sizeof was[0].row);
        else row_mix(was[sk->index].row, to, fminf(1.0f, 0.25f + 0.1f * (float)at));  /* out of the hold without a jump */
    }
    float* w = &was[sk->index].w;
    *w += fmaxf(-0.06f, fminf(c == 3 ? 0.5f : 0.14f, want - *w));
    if (*w <= 0.0f) return;
    float row[DRIFT_F];
    memcpy(row, was[sk->index].row, sizeof row);
    static float up[8];                  /* off the road while he gathers, down again after the burst */
    up[sk->index] += ((c == 0 || c == 1 || (c == 2 && at < 34) ? 0.85f : 0.0f) - up[sk->index]) * 0.09f;
    row[1] += up[sk->index];
    full = *p;
    fly_pose(sk, &full, row, 1.0f, 0.0f, 1.0f);
    const float k = smooth01(*w);
    for (int i = 0; i < sk->n; i++) {
        rr_q_slerp(p->q[i], p->q[i], full.q[i], k);
        v3lerp(p->t[i], p->t[i], full.t[i], k);
    }
}
/* A character's own move before the countdown (intro.rrflight beside its running clips; the game's animation 86), in place of its base racer's.
 * User, 2026-12-30: Silver did Shadow's. */
int voice_bank_effect_load(const char* path, float gain_db, float loop_from, float loop_to);
void voice_bank_sound(int racer, int handle, int on);
static struct { uint32_t from, last; int on; } g_enter[8];
int rr_own_intro_on(uint32_t racer) { const uint32_t s = (racer - GAME_PLAYERS) / GAME_PLAYER_SIZE; return s < 8u && g_enter[s].on; }
void rr_own_intro(const RrSkel* sk, RrPose* p) {
    int char_slots_own_intro(uint32_t racer, const char* file, char* path, size_t n);
    int shoes_race_started(void);
    static ExClips clips[4];
    static int sound[4];
    static RrPose full;
    if (sk->menu || !has_rider_rig(sk) || sk->index < 0 || sk->index >= 8) return;
    const int s = sk->index;
    g_enter[s].on = 0;
    if (ld32(sk->racer + 0x764u) != 86u || shoes_race_started() || !shoes_racer_on(sk->racer)) return;
    char path[700];
    int char_slots_own_moves(uint32_t racer, char* path, size_t n);
    const int who = char_slots_own_moves(sk->racer, NULL, 0);
    if (who < 0 || who >= 4 || !char_slots_own_intro(sk->racer, "intro.rrflight", path, sizeof path) || !ex_load(&clips[who], path, 1)) return;
    const uint32_t step = ld32(STEP_COUNTER);
    if (step - g_enter[s].last > 2u) {
        g_enter[s].from = step;
        if (!sound[who]) { char wav[700]; sound[who] = char_slots_own_intro(sk->racer, "intro.wav", wav, sizeof wav) ? voice_bank_effect_load(wav, -8.0f, 0, 0) : -1; }
        if (sound[who] > 0 && !ld8(sk->racer + 0xBCu)) voice_bank_sound(s, sound[who], 1);
    }
    g_enter[s].last = step;
    g_enter[s].on = 1;
    const uint32_t t = step - g_enter[s].from;
    float row[DRIFT_F];
    memcpy(row, clips[who].d[0] + DRIFT_F * (t < (uint32_t)clips[who].n[0] ? t : (uint32_t)clips[who].n[0] - 1u), sizeof row);
    full = *p;
    fly_pose(sk, &full, row, 1.0f, 0.0f, 1.0f);
    for (int i = 0; i < sk->n; i++) { memcpy(p->q[i], full.q[i], sizeof p->q[i]); memcpy(p->t[i], full.t[i], sizeof p->t[i]); }
}
/* A character's own whole-body moves (moves.rrflight beside its running clips, tools/blaze_pk.py): on a rail, on a rail in a boost, her pirouette (Axel Tornado). */
void rr_own_moves(const RrSkel* sk, RrPose* p) {
    int char_slots_own_moves(uint32_t racer, char* path, size_t n), axel_tornado(uint32_t racer, int* left);
    enum { RAIL, RAIL_BOOST, WHIRL, OWN_MOVES };
    static ExClips clips[4];                 /* by character */
    static char path[4][700];
    static RrPose full;
    static struct { float w, boost, turn, row[DRIFT_F]; uint32_t step; } was[8];
    if (sk->menu || !has_rider_rig(sk) || sk->index < 0 || sk->index >= 8) return;
    const int s = sk->index, who = char_slots_own_moves(sk->racer, NULL, 0), state = ld8(sk->racer + R_STATE);
    if (who < 0 || who >= 4 || !shoes_racer_on(sk->racer)) return;
    if (!path[who][0]) char_slots_own_moves(sk->racer, path[who], sizeof path[0]);
    int left = 0;
    const int whirl = axel_tornado(sk->racer, &left), rail = state == 18;
    const uint32_t step = ld32(STEP_COUNTER), dt = step - was[s].step;
    const float want = whirl >= 0 && state >= 5 && state <= 13 && left > 8 ? 1.0f : rail ? 1.0f : 0.0f;
    if (want > 0.0f && !ex_load(&clips[who], path[who], OWN_MOVES)) return;
    was[s].step = step;
    if (dt > 30u) was[s].w = was[s].boost = 0.0f;
    if (want > 0.0f) {
        float to[DRIFT_F];
        if (whirl >= 0) memcpy(to, clips[who].d[WHIRL] + DRIFT_F * (step % (uint32_t)(clips[who].n[WHIRL] - 1)), sizeof to);
        else {
            was[s].boost += ((ld32(sk->racer + 0xA28u) & 0x400u ? 1.0f : 0.0f) - was[s].boost) * 0.12f;
            memcpy(to, clips[who].d[RAIL] + DRIFT_F * (step % (uint32_t)(clips[who].n[RAIL] - 1)), sizeof to);
            row_mix(to, clips[who].d[RAIL_BOOST] + DRIFT_F * (step % (uint32_t)(clips[who].n[RAIL_BOOST] - 1)), smooth01(was[s].boost));
        }
        static float on_rail[3] = {9.0f};    /* her feet on it, in hip heights; SR_OWNRAIL=<side>,<up>,<ahead> (tests) */
        if (on_rail[0] > 8.0f) { const char* e = getenv("SR_OWNRAIL"); on_rail[0] = 0.42f; on_rail[1] = 0.68f; on_rail[2] = 0.0f; if (e) sscanf(e, "%f,%f,%f", on_rail, on_rail + 1, on_rail + 2); }
        if (whirl < 0) for (int i = 0; i < 3; i++) to[i] += on_rail[i];
        memcpy(was[s].row, to, sizeof to);
    }
    if (dt && dt <= 30u) was[s].w += fmaxf(-0.12f, fminf(0.16f, want - was[s].w));
    if (was[s].w <= 0.0f) return;
    float row[DRIFT_F];
    memcpy(row, was[s].row, sizeof row);
    full = *p;
    fly_pose(sk, &full, row, 1.0f, 0.0f, 1.0f);
    const float k = smooth01(was[s].w);
    for (int i = 0; i < sk->n; i++) {
        rr_q_slerp(p->q[i], p->q[i], full.q[i], k);
        v3lerp(p->t[i], p->t[i], full.t[i], k);
    }
}
/* 1 = blue Sonic is in one of his sword attacks (his race speed goes on through it) */
int rr_slash_runs(uint32_t racer) { uint32_t since; return excalibur_slash(racer, &since) >= 0 && rr_slash_count() > 0; }
float rr_slash_weight(int ri) { return ri >= 0 && ri < 8 ? g_slash_w[ri] : 0.0f; }
/* Where the rival he has just knocked down is, as an angle from straight ahead (the game holds the two side by side) */
static float slash_side(uint32_t racer) {
    float best = 12.0f * 12.0f, at = 0.0f;
    for (uint32_t v = GAME_PLAYERS; v < GAME_PLAYERS + 8u * GAME_PLAYER_SIZE; v += GAME_PLAYER_SIZE) {
        if (v == racer || ld8(v + R_STATE) != 0x16) continue;
        const float x = ldf(v + 0x1E4u) - ldf(racer + 0x1E4u), z = ldf(v + 0x1ECu) - ldf(racer + 0x1ECu), d = x * x + z * z;
        if (!(d < best) || d < 0.01f) continue;
        best = d;
        at = remainderf(atan2f(x, z) - ldf(racer + 0x1F4u), 2.0f * PI_F);
    }
    return fmaxf(-1.7f, fminf(1.7f, at));
}
/* The attacks were posed standing, and he hits at full speed: his feet stood still while he slid along (user, 2026-12-30; he must not stop for it).
 * Where the pose has a foot on the road his hips and legs are those of his run, and from the waist up he keeps the attack, turned as it was in the
 * world but never farther from his way than a waist turns. Where the pose is in the air (a leap, the whirl) it is the whole attack. */
static float slash_on_road(const float* row) {
    const float *V = row + 35, a = row[1] + 0.42f * V[13] + 0.45f * V[16], b = row[1] + 0.42f * V[22] + 0.45f * V[25];  /* the ankles, in hip heights */
    return 1.0f - smooth01((fminf(a, b) - 0.24f) / 0.16f);
}
static void slash_world(const RrSkel* sk, const RrPose* p, int joint, float out[4]) {
    float q[4];
    memcpy(out, p->q[joint], 16);
    for (int i = sk->parent[joint]; i >= 0; i = sk->parent[i]) { rr_q_mul(q, p->q[i], out); memcpy(out, q, sizeof q); }
}
static void slash_run(const RrSkel* sk, const RrPose* run, RrPose* p, float road) {
    float world[4], under[4], q[4], turn[4], flat;
    const float up[3] = {0, 1, 0}, ahead[3] = {0, 0, 1}, limit = RAD(58.0f);
    if (road <= 0.0f) return;
    slash_world(sk, p, N_SPINE1, world);
    for (int i = 0; i <= 5; i++) { rr_q_slerp(p->q[i], p->q[i], run->q[i], road); v3lerp(p->t[i], p->t[i], run->t[i], road); }
    for (int l = 0; l < 2; l++) for (int i = 0; i < 5; i++) { const int j = (l ? N_LEG_B : N_LEG_A) + i; rr_q_slerp(p->q[j], p->q[j], run->q[j], road); }
    slash_world(sk, p, 5, under);
    float w0[4], f0[3];                      /* how far the chest looks away from where he runs, against his own stance */
    rr_q_mul(q, under, run->q[N_SPINE1]);
    memcpy(w0, q, sizeof w0);
    const float back0[4] = {-w0[0], -w0[1], -w0[2], w0[3]};
    rr_q_mul(q, world, back0);
    rr_q_rotate(f0, q, ahead);
    flat = atan2f(f0[0], f0[2]);
    if (fabsf(flat) > limit) {
        rr_q_axis(turn, up, ((flat > 0 ? limit : -limit) - flat) * road);
        rr_q_mul(q, turn, world);
        memcpy(world, q, sizeof q);
    }
    const float back[4] = {-under[0], -under[1], -under[2], under[3]};
    rr_q_mul(p->q[N_SPINE1], back, world);
    rr_q_norm(p->q[N_SPINE1]);
}
static void slash_apply(const RrSkel* sk, RrPose* p) {
    static RrPose run, full;
    static int stops[8];
    uint32_t since = 0;
    if (sk->menu || sk->index < 0 || sk->index >= 8) return;
    g_slash_w[sk->index] = 0.0f;
    const int c = excalibur_slash(sk->racer, &since);
    if (c < 0 || c >= rr_slash_count() || !has_rider_rig(sk)) return;
    const float play = (float)g_slash.n[c] / g_slash.fps[c] * 60.0f;  /* its own length in steps */
    if (since <= 1u) stops[sk->index] = ld8(sk->racer + R_STATE) == 0x15;
    const float t = (float)since, w = fminf(smooth01((t + 1.0f) / 4.0f), 1.0f - smooth01((t - play) / 10.0f));
    if (w <= 0.0f) return;
    float x = t / 60.0f * g_slash.fps[c], row[DRIFT_F];
    if (x > (float)(g_slash.n[c] - 1)) x = (float)(g_slash.n[c] - 1);
    int i = (int)x;
    if (i > g_slash.n[c] - 2) i = g_slash.n[c] - 2;
    memcpy(row, g_slash.d[c] + DRIFT_F * i, sizeof row);
    row_mix(row, g_slash.d[c] + DRIFT_F * (i + 1), x - (float)i);
    run = *p;
    fly_pose(sk, p, row, 1.0f, 0.0f, 1.0f);
    if (stops[sk->index]) {  /* he turns to the rival for the blow */
        static float turn[8];
        const float up[3] = {0, 1, 0}, to = slash_side(sk->racer), t0[3] = {p->t[0][0], p->t[0][1], p->t[0][2]};
        float q[4], q0[4];
        turn[sk->index] = since <= 1u ? 0.0f : turn[sk->index] + (to - turn[sk->index]) * 0.15f;
        rr_q_axis(q, up, turn[sk->index]);
        memcpy(q0, p->q[0], sizeof q0);
        rr_q_mul(p->q[0], q, q0);
        rr_q_rotate(p->t[0], q, t0);
    }
    const unsigned now = ld8(sk->racer + R_STATE);
    slash_run(sk, &run, p, now >= 6 && now <= 13 ? 0.0f : now == 18 ? 1.0f : slash_on_road(row));
    full = *p;
    for (int i = 0; i < sk->n; i++) {
        rr_q_slerp(p->q[i], run.q[i], full.q[i], w);
        v3lerp(p->t[i], run.t[i], full.t[i], w);
    }
    for (int k = 0; k < 3; k++) p->s[N_GEAR][k] = run.s[N_GEAR][k] * (1.0f - w);
    g_slash_w[sk->index] = w;
}
int rr_emerald_apply(const RrSkel* sk, RrPose* p, float stick) {
    slash_apply(sk, p);
    if (!sk->menu) excalibur_intro_tick(sk->racer);
    const int age = rr_emerald_age(sk->racer), excalibur = excalibur_look(sk->racer) == 2 && rr_excalibur_ready();
    if (sk->menu || !has_rider_rig(sk) || sk->index < 0 || sk->index >= 8) return 0;
    const uint32_t state = ld8(sk->racer + R_STATE), step = ld32(STEP_COUNTER), flags = ld32(sk->racer + R_FLAGS);
    if (step != g_emerald_pose[sk->index].eased) {
        if (step - g_emerald_pose[sk->index].eased > 60u) g_emerald_pose[sk->index].w = g_emerald_pose[sk->index].hover = age > EMERALD_FLY ? 1.0f : 0.0f;  /* another scene */
        int racer_drifts(uint32_t racer);
        const float turned = rr_racer_mirrored() ? -1.0f : 1.0f, drift = racer_drifts(sk->racer) ? (flags & 1u ? -turned : turned) : 0.0f;
        stick *= turned;
        int emerald_own(uint32_t racer);
        if (emerald_own(sk->racer)) stick *= 0.65f * sqrtf(fabsf(stick));  /* Burning Blaze: less than Super Sonic's, above all for a light touch (user, 2026-12-30) */
        int shoes_charge_ball(uint32_t racer);
        /* tricks, rails and spins keep the game's moves, and so does the start charge's ball */
        const int ramp = state == 0x13;  /* off a flight ramp he flies as he does over the road (user, 2026-12-26) */
        const int on = age >= 0 && (state == 1 || (state >= 5 && state <= 7) || ramp) && !shoes_charge_ball(sk->racer);
        /* standing or slow, and before GO: he floats upright */
        const float kmh = fabsf(ldf(sk->racer + R_SPEED)) * 216.0f;
        const float slow = ramp ? 0.0f : shoes_race_started() ? 1.0f - smooth01((kmh - 20.0f) / 70.0f) : 1.0f;
        g_emerald_pose[sk->index].hover += (slow - g_emerald_pose[sk->index].hover) * (age >= 0 && age < EMERALD_GOLD ? 1.0f : 0.08f);
        g_emerald_pose[sk->index].w = fminf(1.0f, fmaxf(0.0f, g_emerald_pose[sk->index].w + (on ? 0.1f : -0.1f)));
        g_emerald_pose[sk->index].side += (stick - g_emerald_pose[sk->index].side) * 0.12f;
        g_emerald_pose[sk->index].drift += (drift - g_emerald_pose[sk->index].drift) * 0.16f;
        g_emerald_pose[sk->index].boost = fminf(1.0f, fmaxf(0.0f, g_emerald_pose[sk->index].boost + ((flags & F_BOOST) || (excalibur && ramp) ? 0.14f : -0.07f)));  /* the sword comes up at once and sinks slowly */
        g_emerald_pose[sk->index].eased = step;
        if (sk->index == 0 && getenv("SR_LEANLOG")) rt_log("[superlean] state %u stick %.2f flags %X lean %.2f drift %.2f (the flags alone: %d)", state, stick, flags & 0xFFFu, g_emerald_pose[0].side, g_emerald_pose[0].drift, state == 5 && (flags & 3u) != 0);
    }
    if (g_emerald_pose[sk->index].w > 0.0f) {
        float row[DRIFT_F], other[DRIFT_F];
        if (excalibur) ex_mix(step, g_emerald_pose[sk->index].side, g_emerald_pose[sk->index].drift, g_emerald_pose[sk->index].boost, row);
        else fly_mix(step, g_emerald_pose[sk->index].side, g_emerald_pose[sk->index].drift, row);
        if (g_emerald_pose[sk->index].hover > 0.01f) {
            if (excalibur) ex_row(EX_HOVER, step, other);
            else fly_row(FLY_HOVER, step, other);
            other[1] += 1.25f;
            row_mix(row, other, smooth01(g_emerald_pose[sk->index].hover));
        }
        const int enters = excalibur && rr_excalibur_intro(sk->racer) >= 0;
        if (enters && age >= EMERALD_GOLD) {  /* he lands and swings the sword out, and holds it so (user, 2026-12-27) */
            int i = age - EMERALD_GOLD;
            if (i > g_burst.n[0] - 1) i = g_burst.n[0] - 1;
            memcpy(other, g_burst.d[0] + DRIFT_F * i, sizeof other);
            memcpy(row, other, sizeof row);
        }
        if (age >= 0 && age < EMERALD_FLY) {
            const float roll = (float)(age - EMERALD_LAUNCH) / (float)(EMERALD_FLY - EMERALD_LAUNCH);
            if (!enters && age >= EMERALD_LAUNCH && g_emerald_pose[sk->index].hover < 0.5f) {  /* from a stand he stays upright instead of rolling off */
                float x = roll * (float)(g_fly.n[FLY_LAUNCH] - 1);
                int i = (int)x;
                memcpy(other, g_fly.d[FLY_LAUNCH] + DRIFT_F * i, sizeof other);
                row_mix(other, g_fly.d[FLY_LAUNCH] + DRIFT_F * (i + 1 < g_fly.n[FLY_LAUNCH] ? i + 1 : i), x - (float)i);
                other[1] += 1.35f;
                row_mix(row, other, 1.0f - smooth01((roll - 0.75f) / 0.25f));
            }
            const int opens = enters ? EMERALD_GOLD : EMERALD_LAUNCH;  /* he leaves the curl */
            if (age < opens + 8) {
                /* MysticOtaku's change: he curls up in the air, holds it while the emeralds close in, and bursts open in the
                 * flash (the clip's seconds against ours) */
                static const float key[5][2] = {{0, 0}, {12, 0.16f}, {44, 0.50f}, {EMERALD_GOLD + 3, 0.667f}, {EMERALD_FLY, 0.667f}};
                int k = 0;
                while (k < 3 && (float)age > key[k + 1][0]) k++;
                float x = (key[k][1] + (key[k + 1][1] - key[k][1]) * ((float)age - key[k][0]) / (key[k + 1][0] - key[k][0])) * g_fly.fps[FLY_CHANGE];
                int i = (int)x;
                if (i > g_fly.n[FLY_CHANGE] - 2) { i = g_fly.n[FLY_CHANGE] - 2; x = (float)(i + 1); }
                memcpy(other, g_fly.d[FLY_CHANGE] + DRIFT_F * i, sizeof other);
                row_mix(other, g_fly.d[FLY_CHANGE] + DRIFT_F * (i + 1), x - (float)i);
                other[1] += 1.05f + 0.75f * smooth01((float)age / 24.0f);
                row_mix(row, other, 1.0f - smooth01((float)(age - opens) / 8.0f));
            }
        }
        fly_pose(sk, p, row, smooth01(g_emerald_pose[sk->index].w), age >= rr_emerald_fly(sk->racer) ? smooth01(g_emerald_pose[sk->index].hover) : 0.0f, excalibur ? 1.0f : 0.0f);
    }
    int emerald_own(uint32_t racer);
    if (excalibur || emerald_own(sk->racer)) return 1;  /* the rest is Sonic's quills */
    if (age >= EMERALD_GOLD && rr_emerald_body()) {
        /* his hair hangs on the back quill's joints and is modelled fanned out: kept at its rest, stirred by the wind */
        const float wind = 0.4f + 0.6f * fminf(1.0f, fabsf(ldf(sk->racer + R_SPEED)) * 216.0f / 220.0f), tm = (float)(step % 36000u) / 60.0f;
        static Rig q;
        q.sk = sk;
        q.p = p;
        bind_pose(&q);
        for (int i = 11; i <= 13; i++) {
            const float ax[3] = {sk->rest[i][0][0], sk->rest[i][0][1], sk->rest[i][0][2]}, ay[3] = {sk->rest[i][1][0], sk->rest[i][1][1], sk->rest[i][1][2]};
            float l[4], a[4], c[4], t[4];
            rest_local(&q, i, l);
            const float ph = tm * 2.0f * PI_F * 2.4f - 0.9f * (float)(i - 11);
            rr_q_axis(a, ax, RAD((i == 11 ? 6.0f : 2.0f) + 3.2f * wind * sinf(ph)));
            rr_q_axis(c, ay, RAD(1.6f * wind * sinf(ph * 0.63f + 1.0f)));
            rr_q_mul(t, l, a);
            rr_q_mul(p->q[i], t, c);
            rr_q_norm(p->q[i]);
        }
    } else if (age >= EMERALD_GOLD) {  /* Super: the quills stand up. Turned about the body's side axis, in each root's bind frame */
        static float head = 60.0f, sides = 40.0f;
        static int read;
        if (!read) { const char* e = getenv("SR_EMERALDQUILL"); read = 1; if (e) sscanf(e, "%f,%f", &head, &sides); }
        const float k = smooth01((float)(age - EMERALD_GOLD) / 6.0f);
        static const int root[5] = {11, 14, 17, 21, 24};
        for (int r = 0; r < 5; r++) {
            const int i = root[r];
            const float ax[3] = {sk->rest[i][0][0], sk->rest[i][0][1], sk->rest[i][0][2]};
            float turn[4], q[4];
            rr_q_axis(turn, ax, RAD(k * (r < 3 ? head : sides)));
            rr_q_mul(q, p->q[i], turn);
            memcpy(p->q[i], q, sizeof q);
            rr_q_norm(p->q[i]);
        }
    }
    return 1;
}
/* stick: -1 left .. 1 right (0 for a computer racer). The game's pose p becomes the flight pose, eased in and out. */
void rr_super_flight_apply(const RrSkel* sk, RrPose* p, float stick) {
    static struct { uint32_t step; float w, side, drift; } fly[8];
    if (sk->menu || sk->index < 0 || sk->index >= 8 || !has_rider_rig(sk) || !rr_super_flight_ready()) return;
    uint32_t state = ld8(sk->racer + R_STATE), step = ld32(STEP_COUNTER), flags = ld32(sk->racer + R_FLAGS);
    int on = shoes_race_started() && super_flight_uses_clip(state, ld32(sk->racer + R_ANIM));
    uint32_t dt = step - fly[sk->index].step;
    if (dt > 6) {
        memset(&fly[sk->index], 0, sizeof fly[0]);
        dt = 1;
    }
    fly[sk->index].step = step;
    int racer_drifts(uint32_t racer);
    float drift = racer_drifts(sk->racer) ? (flags & 1u ? -1.0f : 1.0f) : 0.0f;
    for (uint32_t s = 0; s < dt; s++) {
        float w = fly[sk->index].w + (on ? 0.1f : -0.1f);
        fly[sk->index].w = fminf(1.0f, fmaxf(0.0f, w));
        fly[sk->index].side += (stick - fly[sk->index].side) * 0.12f;
        fly[sk->index].drift += (drift - fly[sk->index].drift) * 0.16f;
    }
    float weight = smooth01(fly[sk->index].w);
    if (weight <= 0.0f) return;

    float row[DRIFT_F];
    fly_mix(step, fly[sk->index].side, fly[sk->index].drift, row);
    fly_pose(sk, p, row, weight, 0.0f, 0.0f);
}
/* upright: 0..1, he floats on the spot. There the shoes hang level beside each other (user, 2026-12-26: "awkwardly angled"): the
 * direction found from the clip leaves each one rolled over about its own length. */
static void fly_shoe(Rig* g, int foot, const float* dir, float k) {
    float d[3] = {dir[0] * (1.0f - 0.6f * k), dir[1], dir[2] + 0.22f * k}, side[3], inv[4], w[4], sw[4], out[4];
    static const float across[3] = {1, 0, 0};
    rr_norm3(d);
    aim(g, foot, foot + 1, d, NULL);
    for (int q = 0; q < 4; q++) inv[q] = q < 3 ? -g->rq[foot][q] : g->rq[foot][q];
    float own[3];
    rr_q_rotate(own, inv, across);         /* the shoe's own side axis */
    memcpy(w, g->wq[foot], sizeof w);
    rr_q_rotate(side, w, own);
    float want[3], a = rr_dot(side, d), b = rr_dot(across, d);
    for (int q = 0; q < 3; q++) { side[q] -= a * d[q]; want[q] = across[q] - b * d[q]; }
    rr_norm3(side);
    rr_norm3(want);
    for (int q = 0; q < 3; q++) want[q] = side[q] + (want[q] - side[q]) * k;
    rr_norm3(want);
    rr_q_from_to(sw, side, want);
    rr_q_mul(out, sw, w);
    rr_q_norm(out);
    place_world(g, foot, out);
    rest_with(g, foot + 1, NULL);
    rest_with(g, foot + 2, NULL);
}
static void fly_pose(const RrSkel* sk, RrPose* p, float* row, float weight, float upright, float hands) {
    static Rig g;
    static RrPose from;
    from = *p;
    g.sk = sk;
    g.p = p;
    bind_pose(&g);
    bind_offsets(&g);
    for (int i = 0; i < N_BODY; i++) keep_game(&g, i);
    float sa = g.rp[N_ARM_A + 1][0] - g.rp[N_CHEST][0] >= 0 ? 1.0f : -1.0f;
    float sh = g.rp[N_LEG_A][0] >= 0 ? 1.0f : -1.0f;
    {   /* the hips as the pose turns them */
        float ha[3], hb[3];
        rr_q_rotate(ha, row + 3, g.rp[N_LEG_A]);
        rr_q_rotate(hb, row + 3, g.rp[N_LEG_B]);
        fly_spread(row, ha, hb, rr_len3(p->t[N_LEG_A + 1]), rr_len3(p->t[N_LEG_A + 2]), sh > 0);
    }
    drift_pose(&g, row, g.rp[N_PELVIS][1], sa, sh);
    if (upright > 0.01f)
        for (int l = 0; l < 2; l++) fly_shoe(&g, (l ? N_LEG_B : N_LEG_A) + 2, row + 35 + ((l == 0) == (sh > 0) ? 18 : 27), upright);
    if (hands < 0.5f) for (int a = 0; a < 2; a++)  /* the mod does not say how the hands turn: they follow the forearm */
        for (int k = 3; k <= 9; k++) rest_with(&g, (a ? N_ARM_B : N_ARM_A) + k, NULL);
    for (int i = 0; i < sk->n; i++) {
        rr_q_slerp(p->q[i], from.q[i], p->q[i], weight);
        v3lerp(p->t[i], from.t[i], p->t[i], weight);
        memcpy(p->s[i], from.s[i], sizeof p->s[i]);  /* parts the game hides stay hidden */
    }
    for (int k = 0; k < 3; k++) p->s[N_GEAR][k] *= 1.0f - weight;  /* off his board */
}

/* Render-only hover. The game continues to run Shadow's native motion, events and physics. */
static void shadow_supplied_flight(const RrSkel* sk, RrPose* p) {
    unsigned action = ld8(sk->racer + 0x1034u);
    if (!sk->menu && action >= 8 && action <= 13) return;  /* keep the airborne trick choreography */

    float speed = sk->menu ? 0 : fabsf(ldf(sk->racer + R_SPEED)) * 216.0f;
    float moving = smooth01(speed / 170.0f);
    uint32_t step = sk->menu ? (uint32_t)menu_clock() : ld32(STEP_COUNTER);
    float bob = sinf((float)(step % 156u) * (2.0f * PI_F / 156.0f)) * (0.035f - 0.026f * moving);
    if (!has_rider_rig(sk) || !sk->has_rest[N_HEAD]) {
        p->t[0][1] += 0.10f + bob;
        return;
    }

    static Rig g;
    g.sk = sk;
    g.p = p;
    bind_pose(&g);
    bind_offsets(&g);
    keep_game(&g, 0);
    p->t[N_BODY][1] = (sk->menu ? p->t[N_BODY][1] + 0.035f : 0.15f) + bob;
    static const float side[3] = {1, 0, 0};
    float lean[4], gaze[4], toe[4];
    rr_q_axis(lean, side, RAD(24.0f * moving));
    rr_q_axis(gaze, side, RAD(-19.0f * moving + 2.0f));
    rr_q_axis(toe, side, RAD(5.0f + 12.0f * moving));
    rest_with(&g, N_BODY, lean);
    for (int bone = N_PELVIS; bone <= N_HEAD; bone++)
        rest_with(&g, bone, bone == N_HEAD ? gaze : NULL);

    for (int limb = 0; limb < 2; limb++) {
        int shoulder = (limb ? N_ARM_B : N_ARM_A) + 1;
        float outward = g.rp[shoulder][0] < 0 ? -1.0f : 1.0f;
        float upper_arm[3] = {outward * 0.16f, -1.0f + 0.62f * moving, -0.12f - 0.84f * moving};
        float forearm[3] = {outward * 0.10f, -1.0f + 0.78f * moving, 0.16f - 1.16f * moving};
        rest_with(&g, shoulder - 1, NULL);
        aim(&g, shoulder, shoulder + 1, upper_arm, NULL);
        aim(&g, shoulder + 1, shoulder + 2, forearm, NULL);
        rest_with(&g, shoulder + 2, NULL);

        int hip = limb ? N_LEG_B : N_LEG_A;
        float thigh[3] = {outward * 0.14f, -1.0f, (limb ? 0.04f : 0.13f) - 0.48f * moving};
        float shin[3] = {outward * 0.06f, -1.0f, (limb ? -0.34f : -0.20f) - 0.55f * moving};
        aim(&g, hip, hip + 1, thigh, NULL);
        aim(&g, hip + 1, hip + 2, shin, NULL);
        float foot[4];
        rr_q_mul(foot, toe, g.rq[hip + 2]);
        place_world(&g, hip + 2, foot);
    }
}

typedef struct {
    uint32_t step;
    float speed, travel, drive, boost;
} ShadowFlight;

static ShadowFlight shadow_flight_state(const RrSkel* sk, uint32_t step) {
    static ShadowFlight states[8];
    if (sk->menu || sk->index < 0 || sk->index >= 8) return (ShadowFlight){0};
    ShadowFlight* pose = &states[sk->index];
    uint32_t elapsed = step - pose->step;
    if (elapsed == 0) return *pose;

    float speed = fabsf(ldf(sk->racer + R_SPEED)) * 216.0f;
    int boosting = (ld32(sk->racer + R_FLAGS) & F_BOOST) != 0;
    if (elapsed > 6) {
        *pose = (ShadowFlight){.speed = speed};
        elapsed = 1;
    }
    float dt = (float)elapsed;
    float drive = smooth01((speed - pose->speed) / (1.0f * dt));
    pose->step = step;
    pose->speed = speed;
    pose->travel += (smooth01(speed / 125.0f) - pose->travel) * fminf(1, 0.16f * dt);
    pose->drive += (drive - pose->drive) * fminf(1, 0.18f * dt);
    pose->boost = fminf(1, fmaxf(0, pose->boost + (boosting ? 0.20f : -0.115f) * dt));
    return *pose;
}

/* Super Shadow's Player Entry stance, authored in Blender by the user (2026-12-06; tools/blender_shadow_card.py writes
 * the local file super-shadow-card.rrpose). Per joint: the rotation away from the rest pose (model space) and any
 * extra movement. Applied to the model the card draws, with that model's own bone lengths; the root keeps the game's
 * card placement, so he has the size and framing of his other gears. Joint 2 (the gear) keeps the game's pose. */
static struct {
    int state, n, hand[2];
    float q[RR_MAX_NODES][4], e[RR_MAX_NODES][3];
} g_card;

static int card_load(void) {
    if (g_card.state) return g_card.state > 0;
    g_card.state = -1;
    FILE* f = fopen("super-shadow-card.rrpose", "rb");
    if (!f) return 0;
    char magic[4];
    int32_t head[3];
    int ok = fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RSC1", 4) && fread(head, sizeof head, 1, f) == 1 &&
             head[0] > 0 && head[0] <= RR_MAX_NODES;
    for (int i = 0; ok && i < head[0]; i++) {
        float v[7];
        ok = fread(v, sizeof v, 1, f) == 1;
        for (int k = 0; ok && k < 7; k++) ok = isfinite(v[k]);
        if (!ok) break;
        memcpy(g_card.q[i], v, sizeof g_card.q[i]);
        memcpy(g_card.e[i], v + 4, sizeof g_card.e[i]);
        rr_q_norm(g_card.q[i]);
    }
    fclose(f);
    if (!ok) {
        rt_log("[card] super-shadow-card.rrpose unreadable, the floating stance is kept");
        return 0;
    }
    /* Joint 0's own turn is not used (the card turn is fixed, rr_shadow_card_yaw): take it out of every joint */
    {
        const float inv0[4] = {-g_card.q[0][0], -g_card.q[0][1], -g_card.q[0][2], g_card.q[0][3]};
        for (int i = 0; i < head[0]; i++) {
            float q[4], e[3];
            rr_q_mul(q, inv0, g_card.q[i]);
            rr_q_norm(q);
            memcpy(g_card.q[i], q, sizeof q);
            rr_q_rotate(e, inv0, g_card.e[i]);
            memcpy(g_card.e[i], e, sizeof e);
        }
    }
    g_card.n = head[0];
    g_card.hand[0] = head[1];
    g_card.hand[1] = head[2];
    g_card.state = 1;
    rt_log("[card] Super Shadow's authored stance loaded (%d joints, hands %d / %d)", g_card.n, head[1], head[2]);
    return 1;
}

/* The card turn (user, 2026-12-06: -20 degrees about the vertical, picked from captures; Blender's front view is not
 * the game's card camera, so Joint 0's rotation in the .blend is not used). SR_CARD_YAW=<degrees> for testing. */
float rr_shadow_card_yaw(void) {
    if (!card_load()) return 0;
    const char* yaw = getenv("SR_CARD_YAW");
    return (yaw ? (float)atof(yaw) : 20.0f) * (PI_F / 180.0f);  /* world turn; the card placement is mirrored */
}

/* the hand shape joints the stance shows (side 0 left, 1 right), -1 = the game's */
int rr_shadow_card_hand(int side) {
    return card_load() && side >= 0 && side < 2 ? g_card.hand[side] : -1;
}

static int shadow_card_pose(const RrSkel* sk, RrPose* p) {
    if (!card_load() || sk->n != g_card.n) return 0;
    static float T[RR_MAX_NODES][4], P[RR_MAX_NODES][3];
    for (int i = 0; i < sk->n; i++)
        if (!sk->has_rest[i] || sk->parent[i] >= i) return 0;
    for (int i = 0; i < sk->n; i++) {
        int par = sk->parent[i];
        float rq[4];
        rr_q_from_m(rq, sk->rest[i]);
        rr_q_mul(T[i], g_card.q[i], rq);
        rr_q_norm(T[i]);
        if (par < 0) {
            for (int k = 0; k < 3; k++) P[i][k] = sk->rest[i][k][3] + g_card.e[i][k];
            /* the root (Joint 0) is the presentation handle: turning or moving it in Blender turns or moves him on
             * the card around the game's own placement */
            /* game root G * rest R0 = its local now; the authored turn D0 is applied inside it: G * D0 * R0
             * (local = q_game * R0^-1 * D0 * R0), so the card's own tilt keeps its axis */
            float r0[4], r0i[4], a[4], b[4], q[4], g[4], e[3];
            rr_q_from_m(r0, sk->rest[i]);
            memcpy(r0i, (float[4]){-r0[0], -r0[1], -r0[2], r0[3]}, sizeof r0i);
            /* the root keeps the game's card placement; only the authored extra movement is added (the card turn is
             * applied to the finished model in rr_anim.c, rr_shadow_card_yaw) */
            for (int k = 0; k < 3; k++) p->t[i][k] += g_card.e[i][k];
            {
                float qr[4];
                rr_q_from_m(qr, sk->rest[i]);
                memcpy(T[i], qr, sizeof qr);  /* children are placed relative to the rest root */
            }
            continue;
        }
        float d[3], r[3];
        for (int k = 0; k < 3; k++) d[k] = sk->rest[i][k][3] - sk->rest[par][k][3];
        rr_q_rotate(r, g_card.q[par], d);
        for (int k = 0; k < 3; k++) P[i][k] = P[par][k] + r[k] + g_card.e[i][k];
        if (i == N_GEAR) continue;
        const float inv[4] = {-T[par][0], -T[par][1], -T[par][2], T[par][3]};
        float rel[3];
        for (int k = 0; k < 3; k++) rel[k] = P[i][k] - P[par][k];
        rr_q_mul(p->q[i], inv, T[i]);
        rr_q_rotate(p->t[i], inv, rel);
    }
    return 1;
}

/* Fixed bind lengths and model-space directions keep the limbs out of the torso as it pitches. */
void rr_shadow_flight_apply(const RrSkel* sk, RrPose* p) {
    if (!sk->menu) {
        static struct {
            uint32_t step, elapsed, tick;
            int active;
        } blend[8];
        if (!shoes_race_started() && !shoes_countdown_active()) {
            memset(&blend[sk->index], 0, sizeof blend[0]);
            return;
        }
        uint32_t state = ld8(sk->racer + R_STATE);
        uint32_t anim = ld32(sk->racer + R_ANIM);
        int active = super_flight_uses_clip(state, anim);
        /* on skates: he flies only with the flight option, like Super Sonic, and only while he has rings */
        const int skates = shadow_on_skates(sk->racer);
        if (skates) active = active && settings_super_flight() && ld32(sk->racer + 0xB98u) > 0;
        uint32_t step = ld32(STEP_COUNTER);
        unsigned seat = (unsigned)sk->index;
        uint32_t dt = step - blend[seat].step;
        if (dt > 6) {
            memset(&blend[seat], 0, sizeof blend[0]);
            dt = 1;
        }
        blend[seat].step = step;
        if (active && !blend[seat].active) blend[seat].tick = 0;
        else if (blend[seat].elapsed) blend[seat].tick += dt;
        blend[seat].active = active;
        enum { FLIGHT_BLEND_STEPS = 10 };
        if (active) {
            blend[seat].elapsed += dt;
            if (blend[seat].elapsed > FLIGHT_BLEND_STEPS) blend[seat].elapsed = FLIGHT_BLEND_STEPS;
        } else {
            blend[seat].elapsed -= dt < blend[seat].elapsed ? dt : blend[seat].elapsed;
        }
        if (!blend[seat].elapsed) return;
        float weight = smooth01((float)blend[seat].elapsed / FLIGHT_BLEND_STEPS);
        if (rr_flight_retarget(sk, p, blend[seat].tick, weight) || skates) return;
    }
    if (sk->menu && shadow_card_pose(sk, p)) {
        /* Presentation only: the authored pose already floats (raised hips), so no extra hover lift; lowered a little
         * so his raised hand stays inside the portrait like his other gears' cards, plus the slow float. */
        float cycle = sinf((float)(menu_clock() % 168u) * (2.0f * PI_F / 168.0f));
        p->t[N_BODY][1] += -0.08f + cycle * 0.020f;
        return;
    }
    if (!super_shadow_uses_default_model()) {
        shadow_supplied_flight(sk, p);
        return;
    }
    if (!sk->menu && !shoes_countdown_active() && !shoes_race_started()) return;
    unsigned action = ld8(sk->racer + R_STATE);
    uint32_t step = sk->menu ? (uint32_t)menu_clock() : ld32(STEP_COUNTER);
    ShadowFlight flight = shadow_flight_state(sk, step);
    if (!sk->menu && action >= 8 && action <= 13) return;

    /* 2026-12-05 (user): one body pose driven by speed and acceleration only. Full-speed flight and boost share it;
     * boost changes only the aura, trail and sparks (gx/rr_anim). Limb directions are written in the torso's own
     * frame (x out, y towards the head, z forward) and turned with it, so the limbs can't swing into the body. */
    float thrust = flight.drive * (1.0f - flight.travel);
    float travel = flight.travel;
    float cycle = sinf((float)(step % 168u) * (2.0f * PI_F / 168.0f));
    float bob = cycle * (0.020f - 0.016f * travel);
    if (!has_rider_rig(sk) || !sk->has_rest[N_HEAD]) {
        p->t[0][1] += 0.10f + bob;
        return;
    }

    static Rig g;
    g.sk = sk;
    g.p = p;
    bind_pose(&g);
    bind_offsets(&g);
    for (int bone = 0; bone < N_BODY; bone++) keep_game(&g, bone);
    /* Lift the body as the idle toes point down, then settle towards the track at speed. */
    float hover_clearance = 0.06f * (1.0f - travel);
    p->t[N_BODY][1] = (sk->menu ? p->t[N_BODY][1] + 0.04f : 0.15f) + hover_clearance + bob;
    static const float side[3] = {1, 0, 0};
    /* Hover: chest up and slightly back (imposing). Flight: a long forward lean with the face kept on the road. */
    float pitch = -7.0f + 52.0f * travel + 12.0f * thrust;
    float lean[4], gaze[4], toe[4];
    rr_q_axis(lean, side, RAD(pitch));
    rr_q_axis(gaze, side, RAD(9.0f - 0.80f * (pitch + 7.0f) - 4.0f * thrust));
    rr_q_axis(toe, side, RAD(32.0f - 4.0f * travel));
    rest_with(&g, N_BODY, lean);
    for (int bone = N_PELVIS; bone <= N_HEAD; bone++)
        rest_with(&g, bone, bone == N_HEAD ? gaze : NULL);

    /* body-frame direction: hover a, flight b, extra while accelerating c; then turned with the torso */
#define SHADOW_DIR(out_v, ax, ay, az, bx, by, bz, cz) do {                                              float d_[3] = {(ax) + ((bx) - (ax)) * travel, (ay) + ((by) - (ay)) * travel,                                      (az) + ((bz) - (az)) * travel + (cz) * thrust};                                     rr_q_rotate(out_v, lean, d_);                                                                  } while (0)

    for (int limb = 0; limb < 2; limb++) {
        int clavicle = limb ? N_ARM_B : N_ARM_A;
        int shoulder = clavicle + 1;
        float out = g.rp[shoulder][0] < g.rp[N_CHEST][0] ? -1.0f : 1.0f;
        /* Hover: elbows held wide and a little back, gloves beside the hips, clear of the torso and face.
         * Flight: arms swept back along the sides, hands open behind the hips. Acceleration leads the sweep. */
        float upper[3], fore[3];
        SHADOW_DIR(upper, out * 0.62f, -0.78f, -0.22f, out * 0.34f, -0.86f, -0.40f, -0.35f);
        SHADOW_DIR(fore, out * 0.30f, -0.80f, 0.42f, out * 0.26f, -0.80f, -0.52f, -0.60f);
        rest_with(&g, clavicle, NULL);
        aim(&g, shoulder, shoulder + 1, upper, NULL);
        aim(&g, shoulder + 1, shoulder + 2, fore, NULL);
        for (int bone = shoulder + 2; bone <= clavicle + 9; bone++)
            rest_with(&g, bone, NULL);

        int hip = limb ? N_LEG_B : N_LEG_A;
        out = g.rp[hip][0] < g.rp[N_PELVIS][0] ? -1.0f : 1.0f;
        /* Hover: one leg nearly straight, the other knee eased forward, toes pointed down.
         * Flight: leg A low and long, leg B bent with the skate lifted behind (the fast silhouette). */
        float thigh[3], shin[3];
        if (limb) {
            SHADOW_DIR(thigh, out * 0.16f, -1.0f, 0.22f, out * 0.14f, -0.92f, 0.18f, 0.0f);
            SHADOW_DIR(shin, out * 0.06f, -1.0f, -0.20f, out * 0.06f, -0.62f, -0.78f, 0.0f);
        } else {
            SHADOW_DIR(thigh, out * 0.20f, -1.0f, 0.02f, out * 0.12f, -1.0f, -0.10f, 0.0f);
            SHADOW_DIR(shin, out * 0.07f, -1.0f, -0.06f, out * 0.05f, -0.96f, -0.34f, 0.0f);
        }
        aim(&g, hip, hip + 1, thigh, NULL);
        aim(&g, hip + 1, hip + 2, shin, NULL);
        float foot[4];
        rr_q_mul(foot, toe, g.rq[hip + 2]);
        float turned[4];
        rr_q_mul(turned, lean, foot);
        rr_q_norm(turned);
        place_world(&g, hip + 2, turned);
        rest_with(&g, hip + 3, NULL);
        rest_with(&g, hip + 4, NULL);
    }
#undef SHADOW_DIR
}

/* Player Entry (2026-12-05, user: the Shoes preview faced away and stood too low): the stock card shows the racer
 * standing on his board, chest turned three quarters towards the viewer. Our pose faces the board's direction on the
 * ground, so the whole pose is turned (node 0) until the chest faces where the game's own preview chest faces, and
 * lifted so the lower ankle is as high as the game's (he stands where the stock racer stands). Model space, before
 * the base; the game's matrices relative to node 0 (the base) give its pose. */
static void menu_fit(const RrSkel* sk, RrPose* p) {
    int n = sk->n;
    if (n <= N_LEG_B + 2 || n > RR_MAX_NODES) return;
    static float wq[RR_MAX_NODES][4], wp[RR_MAX_NODES][3];
    for (int i = 0; i < n; i++) {
        int par = sk->parent[i];
        if (par < 0 || par >= i) {
            memcpy(wq[i], p->q[i], 16);
            memcpy(wp[i], p->t[i], 12);
            continue;
        }
        float o[3];
        rr_q_mul(wq[i], wq[par], p->q[i]);
        rr_q_norm(wq[i]);
        rr_q_rotate(o, wq[par], p->t[i]);
        for (int k = 0; k < 3; k++) wp[i][k] = wp[par][k] + o[k];
    }
    RrMtx b0i, sa, sb, ankle;
    if (!rr_m_inv(b0i, sk->game[0])) return;
    /* the facing: the line between the shoulders, seen from above (the same two bones in both poses) */
    static const float upv[3] = {0, 1, 0};
    rr_m_mul(sa, b0i, sk->game[N_ARM_A + 1]);
    rr_m_mul(sb, b0i, sk->game[N_ARM_B + 1]);
    float ours[3], game[3];
    for (int k = 0; k < 3; k++) {
        ours[k] = wp[N_ARM_A + 1][k] - wp[N_ARM_B + 1][k];
        game[k] = sa[k][3] - sb[k][3];
    }
    if (game[0] * game[0] + game[2] * game[2] < 1e-8f || ours[0] * ours[0] + ours[2] * ours[2] < 1e-8f) return;
    float yaw = atan2f(game[0], game[2]) - atan2f(ours[0], ours[2]);
    static int mlog = -1;
    if (mlog < 0) mlog = getenv("SR_RRRUN_MENULOG") != NULL;
    if (mlog) {
        static unsigned k;
        if (k++ % 30 == 0) {
            rt_log("[menufit] shoulders ours %.2f %.2f %.2f game %.2f %.2f %.2f yaw %.0f", ours[0], ours[1], ours[2],
                   game[0], game[1], game[2], yaw * 57.3f);
        }
    }
    float qy[4], q0[4];
    rr_q_axis(qy, upv, yaw);
    rr_q_mul(q0, qy, p->q[0]);
    rr_q_norm(q0);
    memcpy(p->q[0], q0, 16);
    /* height: the lower ankle where the game's lower ankle is (rotation about y keeps heights) */
    float game_low = 1e9f, ours_low = 1e9f;
    for (int s = 0; s < 2; s++) {
        int i = (s ? N_LEG_B : N_LEG_A) + 2;
        rr_m_mul(ankle, b0i, sk->game[i]);
        if (ankle[1][3] < game_low) game_low = ankle[1][3];
        if (wp[i][1] < ours_low) ours_low = wp[i][1];
    }
    if (game_low < 1e8f && ours_low < 1e8f) p->t[0][1] += game_low - ours_low;
    /* across the card: the hips where the game's hips are (node 0 turns about its own position) */
    RrMtx hp;
    rr_m_mul(hp, b0i, sk->game[N_PELVIS]);
    float rel[3], rot[3];
    for (int k = 0; k < 3; k++) rel[k] = wp[N_PELVIS][k] - p->t[0][k];
    rr_q_rotate(rot, qy, rel);
    p->t[0][0] += hp[0][3] - (p->t[0][0] + rot[0]);
    p->t[0][2] += hp[2][3] - (p->t[0][2] + rot[2]);
}

/* The camera orbit and card lift are presentation only. The visual root channel is
 * rotated along with the authored pose, before adding the card's placement. */
static void shoes_entry_placement(const RrSkel* sk, RrPose* p) {
    const float (*V)[4] = sk->view;
    float d[3] = {-V[0][3], -V[1][3], -V[2][3]};
    rr_norm3(d);
    const float cu[3] = {0, 1, 0};
    float u0[3], k = rr_dot(cu, d);
    for (int i = 0; i < 3; i++) u0[i] = cu[i] - k * d[i];
    rr_norm3(u0);

    /* Saved Blender Layout view: camera on Sonic's left, 74 degrees away from front
     * and 1.2 degrees below level. The forward vector points left on the card. */
    float az = -74.0f, el = -1.2f;
    const char* orbit = getenv("SR_ENTRYCAM_ORBIT");
    if (orbit) sscanf(orbit, "%f,%f", &az, &el);
    const float e = RAD(el);
    float f[3], u[3], x[3], yaw[4];
    for (int i = 0; i < 3; i++) {
        f[i] = cosf(e) * d[i] - sinf(e) * u0[i];
        u[i] = sinf(e) * d[i] + cosf(e) * u0[i];
    }
    rr_q_axis(yaw, u, RAD(az));
    rr_q_rotate(f, yaw, f);
    rr_cross(x, u, f);
    RrMtx rotation = {{0}};
    for (int r = 0; r < 3; r++) {
        rotation[r][0] = V[0][r] * x[0] + V[1][r] * x[1] + V[2][r] * x[2];
        rotation[r][1] = V[0][r] * u[0] + V[1][r] * u[1] + V[2][r] * u[2];
        rotation[r][2] = V[0][r] * f[0] + V[1][r] * f[1] + V[2][r] * f[2];
    }
    float placement[4];
    rr_q_from_m(placement, rotation);
    rr_q_mul(p->q[0], placement, p->q[0]);
    for (int i = 0; i < 3; i++) p->t[0][i] *= RR_SHOES_ENTRY_SCALE;
    rr_q_rotate(p->t[0], placement, p->t[0]);
    /* The stock right camera is aimed off-center. The lower row sits under the START banner. */
    float shift = (sk->index & 1) ? -0.18f : 0.0f;
    float lift = sk->index < 2 ? 0.54f : 0.35f;
    /* In the middle of the card's picture box and a little larger (user, 2026-12-23: he sat on the box's upper edge):
     * lower, a touch to the right, and nearer to the card's camera. SR_ENTRYCARD=<down>,<right>,<nearer> for tests. */
    static float down = 0.17f, right = 0.06f, nearer = 0.60f;
    static int tuned;
    if (!tuned) { tuned = 1; const char* e = getenv("SR_ENTRYCARD"); if (e) sscanf(e, "%f,%f,%f", &down, &right, &nearer); }
    lift -= down;
    shift += right;
    for (int i = 0; i < 3; i++)
        p->t[0][i] += (V[0][i] * u0[0] + V[1][i] * u0[1] + V[2][i] * u0[2]) * lift + V[0][i] * shift +
                      (V[0][i] * d[0] + V[1][i] * d[1] + V[2][i] * d[2]) * nearer;
}

static int blend_authored_start(const RrSkel* sk, RrPose* p, float weight) {
    RrPose target;
    if (!rr_mot_sonic_start(sk, &target)) return 0;
    if (weight >= 1.0f) {
        memcpy(p->t, target.t, (size_t)sk->n * sizeof p->t[0]);
        memcpy(p->q, target.q, (size_t)sk->n * sizeof p->q[0]);
        memcpy(p->s, target.s, (size_t)sk->n * sizeof p->s[0]);
    } else {
        for (int i = 0; i < sk->n; i++) {
            v3lerp(p->t[i], p->t[i], target.t[i], weight);
            rr_q_slerp(p->q[i], p->q[i], target.q[i], weight);
            v3lerp(p->s[i], p->s[i], target.s[i], weight);
        }
        memcpy(p->s[N_GEAR], target.s[N_GEAR], sizeof p->s[N_GEAR]);
    }
    return 1;
}

/* 0..1: how much of this racer's pose is the ordinary ground run (1), as opposed to the air, a trick or the ball,
 * a drift, the native skate pose (rails, paths, landings) or the start stance. rr_anim.c lays Running Sonic's
 * sampled clips over the pose by this weight, so every other state keeps what it shows today. */
float rr_run_ground_weight(int index) {
    if (index < 0 || index >= 8) return 0.0f;
    const RunState* st = &g_run[index];
    if (st->ball) return 0.0f;
    float w = (1.0f - smooth01(st->air_w)) * (1.0f - smooth01(st->drift_w)) * (1.0f - st->skate_pose_w) *
              (1.0f - smooth01(st->authored_start));
    return w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w;
}

/* 0..1: how much of this racer's pose is the plain air pose (no spin ball, no trick shape). free_layers gets how
 * much is left by the drift, the native skate pose and the start stance. For Running Sonic's air and landing clips. */
float rr_run_plain_air_weight(int index, float* free_layers) {
    if (free_layers) *free_layers = 0.0f;
    if (index < 0 || index >= 8) return 0.0f;
    const RunState* st = &g_run[index];
    float f = (1.0f - smooth01(st->drift_w)) * (1.0f - st->skate_pose_w) * (1.0f - smooth01(st->authored_start));
    f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
    if (free_layers) *free_layers = f;
    float w = f * smooth01(st->air_w);
    if (st->ball) w *= smooth01(st->unroll);
    if (st->trick >= 0) w *= 1.0f - smooth01(st->trick_t / 0.22f) * (1.0f - smooth01((st->trick_t - 0.78f) / 0.22f));
    return w;
}

int rr_run_apply(const RrSkel* sk, RrPose* p) {
    env_init();
    tune_poll();
    if (!g_env || !has_rider_rig(sk) || sk->index < 0 || sk->index >= 8) return 0;
    if (sk->menu == 2) {  /* confirmed in Player Entry: the dedicated set position */
        if (!rr_mot_sonic_start(sk, p)) {
            static uint32_t rejected;
            if (sk->signature != rejected) {
                rejected = sk->signature;
                rt_log("[rrmot] Player Entry uses native pose: model signature %08x (%d nodes)", rejected, sk->n);
            }
            return 0;
        }
        if (!sk->has_view) return 0;
        shoes_entry_placement(sk, p);
        return 1;
    }
    static Rig g;
    g.sk = sk;
    g.p = p;
    bind_pose(&g);

    /* ---- state: speed, boost, stride phase (advances per game step) ---- */
    RunState* st = &g_run[sk->index];
    float kmh = ldf(sk->racer + R_SPEED) * 216.0f;
    int reversing = !sk->menu && shoes_racer_on(sk->racer) && kmh < 0.0f;
    if (reversing) kmh = -kmh;
    if (sk->menu) kmh = 0.0f;  /* Player Entry: standing, then the start stance once confirmed (user, 2026-12-05) */
    if (g_force_kmh >= 0) kmh = g_force_kmh;
    if (g_speeds) key_eval(g_speeds, 0, &kmh);
    if (!(kmh >= 0)) kmh = 0;
    int boosting = !sk->menu && (ld32(sk->racer + R_FLAGS) & F_BOOST) != 0;
    /* the menu has no race steps: one step per presented frame */
    uint32_t step = sk->menu ? (uint32_t)menu_clock() : ld32(STEP_COUNTER);
    uint32_t dsteps = st->started ? step - st->last_step : 0;
    if (st->started && step < st->last_step) {
        *st = (RunState){0};  /* a new scene starts with its own stride and air state */
        dsteps = 0;
    }
    if (dsteps > 6) dsteps = 1;
    st->last_step = step;
    float sp = kmh / 200.0f;  /* 0 standing .. 1 = 200 km/h */
    if (sp > 1.4f) sp = 1.4f;
    /* the gait changes (sprint legs, arms back) follow a speed that ignores small wobbles: near a threshold a
     * fluctuating speed no longer pumps the arms back and forth (backlash filter, +-spd_hyst km/h) */
    if (!st->started) st->gait_kmh = kmh;
    if (kmh > st->gait_kmh + T.spd_hyst) st->gait_kmh = kmh - T.spd_hyst;
    if (kmh < st->gait_kmh - T.spd_hyst) st->gait_kmh = kmh + T.spd_hyst;
    float gk = kmh < T.spd_hyst ? kmh : st->gait_kmh;
    float run = smooth01(kmh / T.spd_run_full);
    float sprint_target = smooth01((gk - T.spd_sprint_start) / fmaxf(T.spd_sprint_end - T.spd_sprint_start, 1.0f));
    /* arms back is a latch with two thresholds: a speed wobbling between them never swings the arms back and forth
     * (each change is one steady arm_blend_time move, gait-coordinated through the shared phase) */
    int arms_were_back = st->ab_on;
    if (gk > T.spd_armsback_on) st->ab_on = 1;
    else if (gk < fminf(T.spd_armsback_off, T.spd_armsback_on)) st->ab_on = 0;
    if (g_log >= 2 && sk->index == 0 && !sk->menu && arms_were_back != st->ab_on)
        rt_log("[rrrun] frame %llu: arms-back latch %s at %.1f km/h (filtered %.1f)",
               gx_frames_presented(), st->ab_on ? "on" : "off", kmh, gk);
    float ab_target = fmaxf((float)st->ab_on, (float)boosting);
    if (!st->started) {
        st->sprint = sprint_target;
        st->boost = (float)boosting;
        st->armback = ab_target;
        st->started = 1;
    }
    uint32_t rstate = sk->menu ? 5u : ld8(sk->racer + R_STATE), anim = sk->menu ? 0u : ld32(sk->racer + R_ANIM);
    int shoes = shoes_racer_on(sk->racer);
    int authored = shoes && !sk->menu;
    int countdown = authored && (shoes_countdown_active() || shoes_refuelling(sk->racer));  /* air pit: same stance */
    float old_start = st->authored_start;
    if (countdown) {
        st->authored_start = fminf(1.0f, old_start + (float)dsteps / 18.0f);
    } else if (old_start > 0.0f) {
        if (!authored || !shoes_race_started()) st->authored_start = 0.0f;
        else {
            if (old_start == 1.0f && dsteps) st->launch = 1.0f;
            st->authored_start = fmaxf(0.0f, old_start - (float)dsteps / 14.0f);
        }
    }
    if (g_log >= 2 && sk->index == 0 &&
        ((old_start == 0.0f) != (st->authored_start == 0.0f) ||
         (old_start == 1.0f) != (st->authored_start == 1.0f)))
        rt_log("[rrmot] step %u field %u countdown %d blend %.3f", step, vi_field_count(),
               countdown, st->authored_start);
    /* Match the auto-spin state/flag check, including stages that use state 0. */
    /* also: A held on the ground, the grind stance asked for in place of the jump crouch (super_flight.c) */
    int on_skate_course = shoes && !sk->menu && (rstate == 18 || racer_on_auto_trail(sk->racer) ||
                                                 (rstate == 5 && (anim == 27 || anim == 28)));
    /* every state past the ordinary ground run, jump and fall shows the skate gear's own animation: ramp tricks
     * (8-13), and turbulence, hits and the rest (14 and up; user, 2026-12-10: turbulence like the jumps). 25 = on
     * foot out of air stays the run. */
    int native_skate_pose = on_skate_course ||
                            (shoes && !sk->menu && ((rstate >= 8 && rstate <= 13) || (rstate >= 14 && rstate != 25)));
    /* hold A on the ground: the skate gear's grind stance, asked for in place of the jump crouch (super_flight.c) */
    if (shoes && !sk->menu && rstate == 5 && (anim == 27 || anim == 28)) native_skate_pose = 1;
    /* his sword attack on the road: his legs go on running under it (slash_apply) */
    if (shoes && !sk->menu && rstate == 21 && rr_slash_runs(sk->racer)) native_skate_pose = 0;
    /* walking backwards (stick pulled back at a standstill, as on skates out of air): the skate gear's own animation 23
     * (user, 2026-12-18; log: state 5, animation 1 -> 23 while the stick is back, 23 -> 1 on release) */
    /* Only at a standstill or moving backwards: the game asks for the same animation 23 when he brakes at speed, and
     * on skates that one is the look over the shoulder, so he dropped out of his run into the skating pose for a
     * moment (user, 2026-12-22: remove the look back altogether). At speed he keeps running. */
    if (shoes && !sk->menu && rstate == 5 && anim == 23 && (reversing || kmh < 20.0f)) native_skate_pose = 1;
    if (shoes && !sk->menu && rstate == 5 && anim == 23 && sk->index == 0 && getenv("SR_FLYLOG") &&
        st->last_anim_log != 23)
        rt_log("[rrmot] step %u animation 23 at %.0f km/h, skating pose %d", step, kmh, native_skate_pose);
    if (sk->index == 0) st->last_anim_log = anim;
    if (!st->scene_known) {  /* the race scene opens on animation 86 (the intro scene does not) [likely] */
        st->race_scene = anim == 86;
        st->scene_known = 1;
    }
    /* The intro scene (the stage shots, then each racer's own intro, PC log 2026-12-05: state 1, animations 66 then
     * 86 at step ~365): the Shoes keep Sonic's normal intro motion (user, 2026-12-05), with the gear hidden. */
    if (shoes && !sk->menu && !st->race_scene && rstate == 1) native_skate_pose = 1;
    if (g_log >= 2 && sk->index == 0 && (rstate != st->last_state || anim != st->last_anim))
        rt_log("[rrrun] step %u (VI field %u): state %u -> %u, animation %u -> %u, %.0f km/h%s", step, vi_field_count(),
               st->last_state, rstate, st->last_anim, anim, kmh, native_skate_pose ? " (native skate pose)" : "");
    drift_load();
    /* the drift pose needs L or R held (any pressure), not only a turn: the game's left/right bits (+0xA28 0x1/0x2)
     * are also set by steering alone */
    int drift_trigger = 0, drift_side_hint = 0;
    if (!sk->menu && sk->index >= 0 && sk->index < 4) {
        GcPad dp;
        input_get_pad((int)sk->index, &dp);
        drift_trigger = (dp.buttons & 0x60) != 0 || dp.trig_l > 10 || dp.trig_r > 10;
        drift_side_hint = ((dp.buttons & 0x40) || dp.trig_l > 10) ? 1 : ((dp.buttons & 0x20) || dp.trig_r > 10) ? 2 : 0;
        /* User, 2026-12-10: L or R alone only slows him down (run, walk, stop) and shows no drift. The drift pose
         * starts when a direction is added at speed, and ends when he gets slow. */
        {
            const float start_kmh = 60.0f, keep_kmh = 30.0f;
            float kmh = ldf(sk->racer + R_SPEED) * 216.0f;
            int drifting = st->drift_side && st->drift_phase != 2;
            int sx = (int)dp.stick_x - 0x80;  /* 0x80 = centre */
            if (dp.buttons & 0x1) sx = -100;
            if (dp.buttons & 0x2) sx = 100;
            int steering = sx > 28 || sx < -28;
            if (drifting ? kmh < keep_kmh : (!steering || kmh < start_kmh)) drift_trigger = 0;
            else if (!drifting && steering) drift_side_hint = sx < 0 ? 1 : 2;
        }
        /* L and R together = the tornado: the skate gear's own animation (user, 2026-12-10), not the drift pose */
        if (shoes && (((dp.buttons & 0x60) == 0x60) || (dp.trig_l > 10 && dp.trig_r > 10))) {
            native_skate_pose = 1;
            drift_trigger = 0;
        }
    }
    int ball_ok = 0;
    if (shoes && !sk->menu && sk->index == 0 && dsteps) {  /* A released (the jump) just now */
        GcPad pad;
        input_get_pad(0, &pad);
        int held = (pad.buttons & 0x100) != 0;
        if (st->a_held && !held) st->a_release_age = 0;
        else if (st->a_release_age < 1000) st->a_release_age += dsteps;
        st->a_held = held;
        ball_ok = st->a_release_age <= 8;
    }
    for (uint32_t s = 0; s < dsteps; s++) {
        int char_slots_no_spinball(uint32_t racer);
        air_step(st, rstate, anim, !shoes, (ball_ok) && !char_slots_no_spinball(sk->racer));
        if (!sk->menu && g_drift.ok) {
            /* a racer drawn as a mirror image takes the drift clips of the other side */
            uint32_t dflags = ld32(sk->racer + R_FLAGS);
            int hint = drift_side_hint;
            if (rr_racer_mirrored()) {
                dflags = (dflags & ~3u) | ((dflags & 1u) << 1) | ((dflags & 2u) >> 1);
                hint = hint ? 3 - hint : 0;
            }
            drift_step(st, rstate, drift_trigger, dflags, hint);
        }
        st->skate_pose_w = native_skate_pose ? fminf(st->skate_pose_w + 0.20f, 1.0f) :
                                               fmaxf(st->skate_pose_w - 0.125f, 0.0f);
        st->sprint += (sprint_target - st->sprint) * 0.12f;
        st->boost += ((float)boosting - st->boost) * 0.16f;
        /* arms: by his sides standing, swinging walking, pumping running, then held back from ~100-145 km/h */
        /* blast-off: the on-foot start run (animation 67) after the ready stance: arms back, extra lean */
        if (st->ready > 0.3f && (shoes ? st->last_state == 1 && rstate == 5 : anim == 67 && st->last_anim_step != 67))
            st->launch = 1.0f;
        st->last_anim_step = anim;
        if (st->launch > 0) st->launch -= T.launch_time > 0.01f ? 1.0f / (60.0f * T.launch_time) : 1.0f;
        if (st->launch < 0) st->launch = 0;
        float ab = fmaxf(ab_target, smooth01(st->launch * 2.0f));
        {   /* a steady rate (not a lag that rushes the start): the whole change takes arm_blend_time */
            float rate = 1.0f / (60.0f * fmaxf(T.arm_blend_time, 0.05f)), d = ab - st->armback;
            st->armback += d > rate ? rate : d < -rate ? -rate : d;
        }
        /* Race start (PC log 2026-12-04): state 1 with animation 66 = standing at the line through the countdown
         * (4..0, START at about step 305) and until the player pushes off; 67 = the on-foot start run; 68 = the
         * jump onto the gear. Ready stance from T.ready_step until the start run. */
        float rd = rstate == 1 && anim == 66 &&
                   (shoes ? shoes_countdown_active() : st->race_scene && (float)step >= T.ready_step) ? 1.0f : 0.0f;
        if (sk->menu && g_menu_ready) rd = 1.0f;  /* SR_RRRUN_MENUREADY=1: the countdown stance in Player Entry (tests) */
        st->ready += (rd - st->ready) * (rd > st->ready ? 0.10f : 0.30f);
        st->idle_t += 1.0f / 60.0f;
        if (st->idle_t > 1000.0f) st->idle_t -= 1000.0f;
        float hz = (T.cadence + T.cadence_run * run + T.cadence_sprint * st->sprint + T.cadence_boost * st->boost) *
                   smooth01(kmh / 12.0f);
        st->phase += (reversing ? -hz : hz) / 60.0f;
        st->phase -= floorf(st->phase);
        /* torso lean (whole spine): ~40 deg running, ~50 sprinting, ~70 boosting */
        float target = RAD(T.lean_stand + (T.lean_run - T.lean_stand) * run + (T.lean_sprint - T.lean_run) * st->sprint +
                           (T.lean_boost - T.lean_sprint) * st->boost + T.start_lean * (authored ? 0.0f : st->ready) +
                           12.0f * st->launch);
        st->lean += (target - st->lean) * 0.10f;
    }
    st->last_state = rstate;
    st->last_anim = anim;
    {   /* start charge: the same curled roll as the Shoes' jump, held on the ground */
        /* The spin ball of the start charge: the character's own body curled up and whirled at the speed of the
         * skate gear's Lv. 2 spin attack (measured from captures), so the ball has that character's colours. */
        int char_slots_no_spinball(uint32_t racer);  /* it charges standing, in its start stance (user, 2026-12-24) */
        int charge = !sk->menu && rs_racer_row(sk->racer) >= 0 && shoes_charge_ball(sk->racer) && !char_slots_no_spinball(sk->racer);
        if (charge) {
            if (!st->charge) st->ball_t = 0.0f;
            st->ball = 1;
            st->unroll = 0.0f;
            st->ball_t += (float)dsteps / 60.0f;
            st->air_t = 1.0f;
            st->skate_pose_w = 0.0f;
            st->air_w = 1.0f;
        }
        if (g_log && charge != st->charge) rt_log("[rrrun] step %u: start charge ball %d (air weight %.2f, state %u)", step, charge, st->air_w, rstate);
        st->charge = charge;
        st->charge_w = charge ? fminf(1.0f, st->charge_w + (float)dsteps / 5.0f) : fmaxf(0.0f, st->charge_w - (float)dsteps / 8.0f);
    }
    if (countdown && !st->charge && st->charge_w <= 0.0f) {
        int applied = blend_authored_start(sk, p, smooth01(st->authored_start));
        if (!applied && g_log >= 2 && old_start == 0.0f && st->authored_start > 0.0f)
            rt_log("[rrmot] race P%d uses native pose: model signature %08x (%d nodes)",
                   sk->index + 1, sk->signature, sk->n);
        return applied;
    }
    if (on_skate_course) {
        /* Keep the native skate movement, including its joint offsets and scaling. */
        st->skate_pose_w = 1.0f;
        memset(p->s[N_GEAR], 0, sizeof p->s[N_GEAR]);
        return 1;
    }
    float ph = st->phase, lean = st->lean, sprint = st->sprint, bst = st->boost;
    float rdy = authored ? 0.0f : smooth01(st->ready);
    if (g_log >= 2 && sk->index == 0 && !sk->menu && step % 30 == 0)
        rt_log("[rrrun] step %u: race scene %d, start stance %.2f, lean %.0f deg, native pose %.2f, countdown %d", step,
               st->race_scene, rdy, lean * 57.3f, st->skate_pose_w, shoes_countdown_active());
    float armback = smooth01(st->armback);
    float skate_weight = smooth01(st->skate_pose_w);
    float skate_q[N_SONIC][4], skate_body[3];
    if (skate_weight > 0.0f) {
        memcpy(skate_q, p->q, sizeof skate_q);
        memcpy(skate_body, p->t[N_BODY], sizeof skate_body);
    }

    /* ---- calibration from the bind pose ---- */
    /* The skate animation drives offsets and scale. Use the model's bind proportions for procedural poses. */
    if (!sk->menu && shoes) bind_offsets(&g);
    const float up[3] = {0, 1, 0};
    float leg_l1 = rr_len3(p->t[N_LEG_A + 1]), leg_l2 = rr_len3(p->t[N_LEG_A + 2]);
    float leg = leg_l1 + leg_l2;
    float ankle_h = g.rp[N_LEG_A + 2][1];       /* standing ankle height above the soles */
    float pelvis_rest = g.rp[N_PELVIS][1];
    if (g_log && !g_logged) {
        g_logged = 1;
        rt_log("[rrrun] bind pose: pelvis y %.3f, hip A (%.3f %.3f %.3f), ankle A y %.3f, toe A (%.3f %.3f %.3f), "
               "shoulder A x %.3f, head y %.3f; leg %.3f + %.3f",
               pelvis_rest, g.rp[N_LEG_A][0], g.rp[N_LEG_A][1], g.rp[N_LEG_A][2], ankle_h,
               g.rp[N_LEG_A + 4][0], g.rp[N_LEG_A + 4][1], g.rp[N_LEG_A + 4][2], g.rp[N_ARM_A + 1][0],
               g.rp[N_HEAD][1], leg_l1, leg_l2);
    }

    /* ---- root, body height and bob ---- */
    float stance_a = 0, stance_b = 0;
    {
        float z, y, toe;
        foot_at(ph, bst, &z, &y, &toe);
        stance_a = y;
        foot_at(ph + 0.5f, bst, &z, &y, &toe);
        stance_b = y;
    }
    /* lowest at mid-stance (one foot loaded), highest in flight */
    float load = 1.0f - smooth01(fminf(stance_a, stance_b) / 0.08f);
    /* amp: how much of the stride shows (0 standing .. 1 from ~30 km/h): standing still, he stands ready */
    float amp = smooth01(kmh / T.spd_stride_show);
    /* a bouncy run, a flat sprint and boost; hips lower with speed (boost runs deep in the knees) */
    float bob = (T.bounce_run + (T.bounce_sprint - T.bounce_run) * sprint + (T.bounce_boost - T.bounce_sprint) * bst) *
                (0.5f - load) * leg * amp;
    float crouch = T.hip_stand - T.hip_run * run - T.hip_sprint * sprint - T.hip_boost * bst - T.start_hips * rdy;
    /* standing: legs straight, a slow breath */
    bob += sinf(2 * PI_F * st->idle_t / 2.6f) * T.breath * leg * (1.0f - amp) * (1.0f - rdy);
    {
        static const float q0[4] = {0, 0, 0, 1};
        place(&g, 0, q0);
        place(&g, 1, q0);
        keep_game(&g, N_GEAR);
        p->s[N_GEAR][0] = p->s[N_GEAR][1] = p->s[N_GEAR][2] = 0.0f;  /* no gear */
        /* body root: the pelvis ends up at the running height above the ground (model y = 0) */
        p->t[N_BODY][0] = 0;
        p->t[N_BODY][2] = 0;
        p->t[N_BODY][1] = pelvis_rest * crouch + bob - p->t[N_PELVIS][1];
        place(&g, N_BODY, q0);
    }

    /* ---- torso ---- */
    /* the chest counter-turns a lot in the ordinary run, little once the arms are held back */
    float twist = RAD(T.twist_run * (0.5f + 0.5f * run) * (1.0f - (1.0f - T.twist_sprint) * sprint) *
                      (1.0f - (1.0f - T.twist_boost) * bst) + 2.0f * sp) * sinf(2 * PI_F * (ph + 0.14f)) * amp;  /* chest turns against the legs */
    float side[3] = {1, 0, 0};
    float qlean[4], qtw[4], qp[4];
    rr_q_axis(qlean, side, lean * 0.6f);
    rr_q_axis(qtw, up, -twist * 0.5f);
    rr_q_mul(qp, qlean, qtw);
    {
        float l[4], w[4];
        rest_local(&g, N_PELVIS, l);
        rr_q_mul(w, qp, g.rq[N_PELVIS]);
        (void)l;
        place_world(&g, N_PELVIS, w);
    }
    rest_with(&g, 5, NULL);
    {
        float q1[4], q2[4], qt[4], qa[4];
        rr_q_axis(q1, side, lean * 0.15f);
        rest_with(&g, N_SPINE1, q1);
        rr_q_axis(q2, side, lean * 0.2f);
        rr_q_axis(qt, up, twist * 0.6f);
        rr_q_mul(qa, q2, qt);
        rest_with(&g, N_SPINE2, qa);
        rr_q_axis(qt, up, twist * 0.6f);
        rest_with(&g, N_CHEST, qt);
    }
    /* head: eyes on the road (undo most of the lean and twist), a slight chin-down for the aggressive look */
    {
        float qh[4], qht[4], qq[4];
        rr_q_axis(qh, side, -lean * T.head_up + RAD(3.0f));
        rr_q_axis(qht, up, -twist * 0.8f);
        rr_q_mul(qq, qh, qht);
        rest_with(&g, N_HEAD, qq);
    }

    /* ---- arms. Four poses blended by speed (proportions from the local measurement study, 2026-12-04):
     * standing = hands by the sides, a little out and back, elbows soft; walking = a relaxed swing; running = a
     * pumping swing, elbow bent ~90 deg in front and nearly straight behind; arms back (sprint / boost) = straight,
     * back and out like wings at shoulder height. The countdown ready stance puts one arm forward, one back. ---- */
    float walk_w = smooth01(kmh / T.spd_walk),
          pump_w = smooth01((kmh - T.spd_pump_start) / fmaxf(T.spd_pump_end - T.spd_pump_start, 1.0f));
    for (int a = 0; a < 2; a++) {
        int c0 = a ? N_ARM_B : N_ARM_A;
        float sx = g.rp[c0 + 1][0] - g.rp[N_CHEST][0];
        float sgn = sx >= 0 ? 1.0f : -1.0f;
        rest_with(&g, c0, NULL);
        /* s > 0: this arm forward (it swings against the leg on its own side: leg A strikes at ph = 0) */
        float s = -cosf(2 * PI_F * (ph + (a ? 0.5f : 0.0f) - 0.04f)) * walk_w;
        s *= 1.0f - smooth01(armback / T.arm_fade);  /* going to arms back, the pumping swing dies down first */
        float sf = s > 0 ? s : 0.0f;
        float idle_u[3] = {sgn * T.arm_stand_out, -1.0f, -T.arm_stand_back};
        float idle_f[3] = {sgn * T.arm_stand_out * 0.7f, -1.0f, -T.arm_stand_back + T.arm_stand_elbow + 0.12f};
        float walk_u[3] = {sgn * 0.40f, -1.0f, T.arm_walk_swing * s - 0.05f};
        float walk_f[3] = {sgn * 0.32f, -0.85f, T.arm_walk_swing * s + 0.45f + 0.25f * sf};
        float pump_u[3] = {sgn * 0.30f, -1.0f, T.arm_run_swing * s - 0.2f};
        float bent[3] = {-sgn * 0.25f * sf, 0.35f, 1.0f};
        float e = (1.0f - T.arm_run_elbow) + T.arm_run_elbow * (0.5f + 0.5f * s / (walk_w > 0.01f ? walk_w : 1.0f));
        float pump_f[3], du[3], df[3];
        rr_norm3(pump_u);
        rr_norm3(bent);
        for (int i = 0; i < 3; i++) pump_f[i] = pump_u[i] * (1.0f - e) + bent[i] * e;
        rr_norm3(idle_u); rr_norm3(idle_f); rr_norm3(walk_u); rr_norm3(walk_f); rr_norm3(pump_f);
        for (int i = 0; i < 3; i++) {
            float wu = idle_u[i] + (walk_u[i] - idle_u[i]) * walk_w, wf = idle_f[i] + (walk_f[i] - idle_f[i]) * walk_w;
            du[i] = wu + (pump_u[i] - wu) * pump_w;
            df[i] = wf + (pump_f[i] - wf) * pump_w;
        }
        /* arms back: straight, back and out at shoulder height (boost: further back, above the shoulders) */
        float swing = sinf(2 * PI_F * (ph + (a ? 0.5f : 0.0f))) * RAD(T.arm_swing) * (1.0f - 0.9f * bst) * amp;
        float back = T.arm_back + T.arm_boost_back * bst;
        float down = -T.arm_up - T.arm_boost_up * bst;
        float bu[3] = {sgn * (T.arm_out - 0.05f * bst), -down, -back}, qs[4];
        rr_q_axis(qs, side, swing);
        rr_q_rotate(bu, qs, bu);
        rr_norm3(bu);
        rr_norm3(du);
        rr_norm3(df);
        float bf[3];
        for (int i = 0; i < 3; i++) bf[i] = bu[i];
        bf[1] += 0.03f;  /* a hint of give at the elbow */
        rr_norm3(bf);
        /* Into arms back by angle, not by mixing vectors: an arm swung forward and the arms-back pose point almost
         * opposite ways, and their straight mix passes near zero, where its direction flips (the "flailing"
         * seen at ~120 km/h, 2026-12-04). Each segment's sweep (down = 0, back > 0) and spread are blended, so the
         * arm travels down past the hip and back; the upper arm leads and the elbow straightens behind it. */
        arm_blend(du, bu, sgn, smooth01(fminf(armback * 1.25f, 1.0f)));
        arm_blend(df, bf, sgn, armback);
        if (rdy > 0.001f) {  /* start stance (sprinter's crouch, user pictures 2026-12-05): both hands flat on the
                              * ground just ahead of the shoulders, a little apart; the elbows give outward */
            float off[3], sh[3], hand[3], elbow[3];
            rr_q_rotate(off, g.wq[c0], p->t[c0 + 1]);
            for (int i = 0; i < 3; i++) sh[i] = g.wp[c0][i] + off[i];
            float l1 = rr_len3(p->t[c0 + 2]), l2 = rr_len3(p->t[c0 + 3]);
            hand[0] = sh[0] + sgn * T.start_hands_out * leg;
            hand[1] = 0.035f * leg;  /* the wrist just above the palm on the ground (model y = 0) */
            hand[2] = sh[2] + T.start_hands * leg;
            float pole[3] = {sgn, 0.0f, -0.4f};
            ik_knee(sh, hand, l1, l2, pole, elbow);
            float ru[3], rf[3];
            for (int i = 0; i < 3; i++) {
                ru[i] = elbow[i] - sh[i];
                rf[i] = hand[i] - elbow[i];
            }
            rr_norm3(ru);
            rr_norm3(rf);
            for (int i = 0; i < 3; i++) {
                du[i] += (ru[i] - du[i]) * rdy;
                df[i] += (rf[i] - df[i]) * rdy;
            }
        }
        aim(&g, c0 + 1, c0 + 2, du, NULL);
        aim(&g, c0 + 2, c0 + 3, df, NULL);
        rest_with(&g, c0 + 3, NULL);
        if (rdy > 0.001f) {  /* start stance (user picture 2026-12-05): each glove flat on the track, fingers spread
                              * forward and outward, outside the shoes; turns the bind-pose fingers (wrist to the
                              * middle of its finger joints) onto that direction */
            /* the glove runs along the wrist's own x axis, like the arm chain (nodes c0+4..9 are hand shapes that sit
             * on the wrist, not finger joints) */
            static const float xaxis[3] = {1, 0, 0};
            float fd[3];
            rr_q_rotate(fd, g.rq[c0 + 3], xaxis);
            if (rr_len3(fd) > 1e-6f) {
                rr_norm3(fd);
                float want[3] = {sgn * 0.45f, -0.08f, 0.89f}, sw[4], flat[4], mix[4];
                rr_norm3(want);
                rr_q_from_to(sw, fd, want);
                rr_q_mul(flat, sw, g.rq[c0 + 3]);
                /* no roll about the glove line: the bind glove's palm side then faces the track (a half turn showed
                 * the palm up: top-down renders put the thumb on the outside) */
                float dot = 0;
                for (int i = 0; i < 4; i++) dot += flat[i] * g.wq[c0 + 3][i];
                for (int i = 0; i < 4; i++)
                    mix[i] = g.wq[c0 + 3][i] + ((dot < 0 ? -flat[i] : flat[i]) - g.wq[c0 + 3][i]) * rdy;
                rr_q_norm(mix);
                place_world(&g, c0 + 3, mix);
            }
        }
        for (int f = c0 + 4; f <= c0 + 9; f++) rest_with(&g, f, NULL);  /* open hands */
    }

    /* ---- legs ---- */
    for (int l = 0; l < 2; l++) {
        int h0 = l ? N_LEG_B : N_LEG_A;
        float u = ph + (l ? 0.5f : 0.0f);
        float z, y, toe;
        foot_at(u, bst, &z, &y, &toe);
        {   /* standing: feet flat on the ground, leg A a little forward, leg B a little back */
            float sz = T.feet_stand;  /* both feet level, just behind the hips (2026-12-04: no stagger) */
            z = sz + (z - sz) * amp;
            /* Keep stance planted while the sprint lifts the heel higher;
             * boost drives it farther behind the hip during recovery. */
            float lift = fmaxf(y, 0.0f);
            z -= lift * (0.16f * sprint + 0.36f * bst) * amp;
            y = lift * (0.78f + 0.22f * sprint + 0.09f * bst) * amp;
            toe *= amp;
            if (rdy > 0.001f) {  /* start stance: leg A forward, foot flat; leg B far back on its toes */
                float st_z = (l ? -T.start_back : T.start_front) / fmaxf(T.stride, 0.2f);
                z += (st_z - z) * rdy;
                y += ((l ? 0.06f : 0.0f) - y) * rdy;
                toe += ((l ? -40.0f : 0.0f) - toe) * rdy;
            }
        }
        float stride = T.stride + T.stride_run * run + T.stride_sprint * sprint + T.stride_boost * bst;
        /* The two shoes point outward in the bind pose. Turn each sole toward the
         * track in model space so swinging the shin cannot roll it onto its edge. */
        int ankle = h0 + 2, toe_node = h0 + 4;
        float toe_x = g.rp[toe_node][0] - g.rp[ankle][0];
        float toe_y = g.rp[toe_node][1] - g.rp[ankle][1];
        float toe_z = g.rp[toe_node][2] - g.rp[ankle][2];
        float pitch = -RAD(toe);
        float toe_clearance = hypotf(toe_x, toe_z) * sinf(pitch) + toe_y * (1.0f - cosf(pitch));
        rest_with(&g, h0, NULL);  /* find the hip under the posed pelvis before aiming the thigh */
        float hip[3] = {g.wp[h0][0], g.wp[h0][1], g.wp[h0][2]};
        float target[3] = {g.rp[ankle][0] * (0.98f - 0.16f * sprint),
                           ankle_h + fmaxf(y * leg, toe_clearance), hip[2] + z * leg * stride};
        float knee[3], pole[3] = {0.0f, target[2] - hip[2], hip[1] - target[1]};
        {   /* Standing, the knee points where Sonic's own bind pose points it (over the toes, a little out), not
             * straight ahead as the running solve wants (2026-12-04: the standing knees looked twisted). */
            float rk[3], ra[3], rd[3];
            for (int i = 0; i < 3; i++) {
                rk[i] = g.rp[h0 + 1][i] - g.rp[h0][i];
                ra[i] = g.rp[ankle][i] - g.rp[h0][i];
            }
            float la = rr_len3(ra);
            if (la > 1e-5f) {
                float t = rr_dot(rk, ra) / (la * la);
                for (int i = 0; i < 3; i++) rd[i] = rk[i] - ra[i] * t;
                if (rr_len3(rd) > 0.02f * la && rd[2] > 0.0f) {
                    rr_norm3(rd);
                    rr_norm3(pole);
                    float w = 1.0f - amp;
                    for (int i = 0; i < 3; i++) pole[i] += (rd[i] - pole[i]) * w;
                }
            }
        }
        if (rdy > 0.001f) {  /* start stance: both knees forward and down (the back foot is far behind the hips) */
            float kp[3] = {0.0f, -0.35f, 1.0f};
            rr_norm3(kp);
            rr_norm3(pole);
            for (int i = 0; i < 3; i++) pole[i] += (kp[i] - pole[i]) * rdy;
        }
        ik_knee(hip, target, leg_l1, leg_l2, pole, knee);
        float d1[3] = {knee[0] - hip[0], knee[1] - hip[1], knee[2] - hip[2]};
        aim(&g, h0, h0 + 1, d1, NULL);
        float d2[3] = {target[0] - g.wp[h0 + 1][0], target[1] - g.wp[h0 + 1][1], target[2] - g.wp[h0 + 1][2]};
        aim(&g, h0 + 1, ankle, d2, NULL);
        float yaw_q[4], pitch_q[4], flat[4], shoe[4];
        rr_q_axis(yaw_q, up, -atan2f(toe_x, toe_z));
        rr_q_mul(flat, yaw_q, g.rq[ankle]);
        rr_q_axis(pitch_q, side, pitch);
        rr_q_mul(shoe, pitch_q, flat);
        place_world(&g, ankle, shoe);
        rest_with(&g, h0 + 3, NULL);
        rest_with(&g, toe_node, NULL);
    }
    if (g_log && st->charge && dsteps && step % 10 == 0)
        rt_log("[rrrun] step %u charge: ball %d t %.2f unroll %.2f air_w %.2f skate %.2f state %u", step, st->ball,
               st->ball_t, st->unroll, st->air_w, st->skate_pose_w, rstate);
    /* ---- the air layer, blended over the run (take-off and landing ease in a few frames) ---- */
    if (st->air_w > 0.002f) {
        static float rq[RR_MAX_NODES][4], bt[3];
        memcpy(rq, p->q, sizeof(float) * 4 * sk->n);
        memcpy(bt, p->t[N_BODY], 12);
        float sa = g.rp[N_ARM_A + 1][0] - g.rp[N_CHEST][0] >= 0 ? 1.0f : -1.0f;
        float sh = g.rp[N_LEG_A][0] >= 0 ? 1.0f : -1.0f;
        air_pose(&g, st, pelvis_rest, sa, sh);
        float w = smooth01(st->air_w);
        for (int i = 0; i < sk->n; i++) rr_q_slerp(p->q[i], rq[i], p->q[i], w);
        v3lerp(p->t[N_BODY], bt, p->t[N_BODY], w);
        p->s[N_GEAR][0] = p->s[N_GEAR][1] = p->s[N_GEAR][2] = 0.0f;
    }
    if (!sk->menu && g_drift.ok && st->drift_w > 0.002f) {
        static float rq[RR_MAX_NODES][4], bt[3];
        float row[DRIFT_F];
        memcpy(rq, p->q, sizeof(float) * 4 * sk->n);
        memcpy(bt, p->t[N_BODY], 12);
        float sa = g.rp[N_ARM_A + 1][0] - g.rp[N_CHEST][0] >= 0 ? 1.0f : -1.0f;
        float sh = g.rp[N_LEG_A][0] >= 0 ? 1.0f : -1.0f;
        drift_row(st, row);
        drift_pose(&g, row, pelvis_rest, sa, sh);
        float w = smooth01(st->drift_w);
        for (int i = 0; i < sk->n; i++) rr_q_slerp(p->q[i], rq[i], p->q[i], w);
        v3lerp(p->t[N_BODY], bt, p->t[N_BODY], w);
        p->s[N_GEAR][0] = p->s[N_GEAR][1] = p->s[N_GEAR][2] = 0.0f;
    }
    if (skate_weight > 0.0f) {
        /* Preserve the native choreography with the Shoes rig's bind proportions and hidden gear. */
        for (int i = 0; i < sk->n; i++) rr_q_slerp(p->q[i], p->q[i], skate_q[i], skate_weight);
        v3lerp(p->t[N_BODY], p->t[N_BODY], skate_body, skate_weight);
    }
    if (st->authored_start > 0.0f && st->charge_w < 1.0f)  /* the ball replaces the start stance while it is held */
        blend_authored_start(sk, p, smooth01(st->authored_start) * (1.0f - smooth01(st->charge_w)));
    if (sk->menu) menu_fit(sk, p);
    float yaw = g_yaw;
    if (g_yaws) key_eval(g_yaws, 1, &yaw);
    if (yaw != 0.0f) rr_q_axis(p->q[0], up, RAD(yaw));  /* SR_RRRUN_YAW: the finished pose turned (tests) */
    return 1;
}
