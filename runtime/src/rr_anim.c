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

#include "game_addrs.h"
#include "runtime.h"
#include "rr_anim.h"

enum { RR_RACERS = 8 };

typedef RrMtx Mtx;

typedef struct {
    uint32_t matlist, obj, trs;  /* from the last nnCalcMatrixListTRSList call for this racer */
    uint32_t frame;              /* draw counter when captured */
} Capture;

static Capture g_cap[RR_RACERS];
static uint32_t g_draws;
static int g_env = -1, g_check, g_dumped;

/* Armed overrides, one per racer: armed at the racer's draw call, disarmed when his draw task returns
 * (rr_anim_draw_end; the matrix buffer is shared with everything drawn later). Loads are matched by
 * content (the game's palette entry they equal) or, for indexed loads, by address [lo, hi). */
typedef struct {
    uint32_t lo, hi, step;
    int np;
    uint32_t ov[RR_MAX_NODES * 12], pal[RR_MAX_NODES * 12];
} Armed;
static Armed g_arm[RR_RACERS];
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

/* patches.txt: just before nnCalcMatrixListTRSList in a player draw task (out, obj, trs, base) */
int cam_presets_enabled(void);
void rr_anim_trs(uint32_t racer, uint32_t out, uint32_t obj, uint32_t trs) {
    env_init();
    int i = racer_index(racer);
    if ((!g_env && !(i == 0 && cam_presets_enabled())) || i < 0) return;
    g_cap[i].matlist = out;
    g_cap[i].obj = obj;
    g_cap[i].trs = trs;
    g_cap[i].frame = g_draws;
}

/* cam_presets.c: the first racer's body for the camera presets. Returns the node whose subtree is hidden in
 * first person (the head), or -1. Uses the game's matrices (g_gw), the model-to-view X and the racer base. */
int cam_presets_enabled(void);
int cam_presets_first_person(void);
void cam_presets_racer(const float body[3], const float head[3], const float up[3], const float fwd[3], float h,
                       uint32_t step);
static int cam_frame(const Mtx X, const Mtx base, int n) {
    Mtx xb, v[RR_MAX_NODES];
    m_mul(xb, X, base);
    float up[3] = {xb[0][1], xb[1][1], xb[2][1]}, fwd[3] = {xb[0][2], xb[1][2], xb[2][2]};
    rr_norm3(up);
    rr_norm3(fwd);
    int root = 0;
    while (root < n && g_nodes.parent[root] >= 0) root++;
    if (root >= n) return -1;
    float h = 0;
    int top = root;
    for (int i = 0; i < n; i++) {
        m_mul(v[i], X, g_gw[i]);
        float d[3] = {v[i][0][3] - v[root][0][3], v[i][1][3] - v[root][1][3], v[i][2][3] - v[root][2][3]};
        float y = rr_dot(d, up);
        if (y > h) { h = y; top = i; }
    }
    /* the head: walk up from the top node while still above three quarters of the height */
    int head = top;
    for (;;) {
        int p = g_nodes.parent[head];
        if (p < 0) break;
        float d[3] = {v[p][0][3] - v[root][0][3], v[p][1][3] - v[root][1][3], v[p][2][3] - v[root][2][3]};
        if (rr_dot(d, up) < 0.75f * h) break;
        head = p;
    }
    float body[3], hp[3];
    for (int i = 0; i < 3; i++) {
        body[i] = v[root][i][3] + up[i] * 0.5f * h;
        hp[i] = v[head][i][3];
    }
    cam_presets_racer(body, hp, up, fwd, h, ld32(STEP_COUNTER));
    return cam_presets_first_person() && head != root ? head : -1;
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

static int wants(int racer) {
    return g_env && racer == 0;
}

/* patches.txt: just before the racer's nnDrawObjectExt / Ltd (obj, palette) */
void rr_anim_draw_end(void);
void rr_anim_draw(uint32_t racer, uint32_t obj, uint32_t palette) {
    env_init();
    g_draws++;
    int ri = racer_index(racer);
    rr_anim_draw_end();  /* nothing armed from an earlier draw may reach this one (shared palette buffer) */
    arm_refresh();
    int cam = ri == 0 && cam_presets_enabled();
    if (ri < 0 || (!wants(ri) && !cam)) return;
    Armed* A = &g_arm[ri];
    Capture* cap = &g_cap[ri];
    if (cap->obj != obj || !cap->matlist || !read_nodes(&g_nodes, obj)) {
        if (ri == 0) why(cap->obj != obj ? 1 : !cap->matlist ? 2 : 4, obj);
        return;
    }
    int n = g_nodes.n;
    read_pose(&g_game_pose, cap->trs, n);
    for (int i = 0; i < n; i++) m_load(g_gw[i], cap->matlist + 0x30u * (uint32_t)i);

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
    if (ri == 0) why(0, obj);

    /* the root base: base = M_game[root] * local_game[root]^-1 (any root node will do) */
    Mtx base;
    {
        int root = 0;
        while (root < n && g_nodes.parent[root] >= 0) root++;
        if (root >= n) return;
        Mtx l, li;
        m_trs(l, g_game_pose.t[root], g_game_pose.q[root], g_game_pose.s[root]);
        if (!m_inv(li, l)) return;
        m_mul(base, g_gw[root], li);
    }

    int anim = wants(ri), hide_from = cam ? cam_frame(X, base, n) : -1;
    if (!anim && hide_from < 0) return;
    g_pose = g_game_pose;
    if (anim) {   /* the running style (rr_run.c) */
        static RrSkel sk;
        sk.n = n;
        sk.racer = racer;
        sk.index = ri;
        for (int i = 0; i < n; i++) {
            Mtx ib;
            sk.flags[i] = g_nodes.flags[i];
            sk.pal[i] = g_nodes.pal[i];
            sk.parent[i] = g_nodes.parent[i];
            m_load(ib, g_nodes.node_ea[i] + 0x30u);
            sk.has_rest[i] = m_inv(sk.rest[i], ib);
            memcpy(sk.game[i], g_gw[i], sizeof(Mtx));
        }
        rr_run_apply(&sk, &g_pose);
    }
    if (anim) rr_pose_apply(ri, &g_pose.t[0][0], &g_pose.q[0][0], &g_pose.s[0][0], n, g_nodes.parent);
    if (hide_from >= 0) {  /* first person: the head is not drawn (our pose, render only) */
        g_pose.s[hide_from][0] = g_pose.s[hide_from][1] = g_pose.s[hide_from][2] = 0.0f;
    }
    world(g_mw, &g_nodes, &g_pose, base, cap->matlist);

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

    /* the palette */
    int np = (int)ld32(obj + 0x34u);
    if (np <= 0 || np > RR_MAX_NODES) return;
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
    A->lo = palette & 0x3FFFFFFFu;
    A->hi = A->lo + 0x30u * (uint32_t)np;
    A->step = ld32(STEP_COUNTER);
    A->np = np;
    g_rr_override = 1;
}

/* patches.txt: right after the racer's draw call, and at its draw task's return. The override ends here: the matrix buffer is shared, and objects
 * drawn later (the stage, other racers, gimmicks) load their own matrices from the same addresses (2026-12-03: left
 * armed until the racer's next draw, they took Sonic's bones: floors, sky and objects drawn in the wrong places). */
static const uint32_t* g_last;
static int g_sub_state;
int g_rr_pipe;
void rr_anim_draw_end(void) {
    for (int r = 0; r < RR_RACERS; r++) g_arm[r].np = 0;
    g_rr_override = 0;
    g_last = NULL;
    g_sub_state = 0;
    g_rr_pipe = 0;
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
    g_misses++;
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

/* gx_fifo.c: a GP read of guest memory [pa, pa + 4) while a racer is drawn; 1 = *w replaced */
int rr_anim_read(uint32_t pa, uint32_t* w) {
    static uint32_t hits;
    pa &= 0x3FFFFFFFu;
    int r = 0;
    while (r < RR_RACERS && !(g_arm[r].np && pa >= g_arm[r].lo && pa < g_arm[r].hi)) r++;
    if (r == RR_RACERS) return 0;
    *w = g_arm[r].ov[(pa - g_arm[r].lo) >> 2];
    if (hits++ == 0) rt_log("[rranim] the GPU reads the racer's matrices through indexed loads (override active)");
    return 1;
}
