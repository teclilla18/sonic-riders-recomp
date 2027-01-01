/* The items' pictures (items.c), part of gx_render.c: a shield round its racer and how it breaks; the slot on the screen. */
#include "items.h"
#include "gx_fire.h"
/* 0 = his heart, the world's axes. kind ITEM_FLAME .. ITEM_AQUA; left 1..0 = its time; burst: it has just taken a hit, tick = steps since */
static void item_shield_show(const uint32_t* transform, uint32_t tick, int kind, float left, int burst) {
    enum { AROUND = 28, UP = 16, RAYS = 24 };
    static const float body[4][3] = {{0.95f, 0.20f, 0.03f}, {0.26f, 0.20f, 1.0f}, {0.06f, 0.36f, 0.95f}, {0.03f, 0.62f, 0.36f}}, light[4][3] = {{1.0f, 0.66f, 0.14f}, {1.0f, 0.96f, 0.45f}, {0.62f, 0.92f, 1.0f}, {0.62f, 1.0f, 0.80f}};
    const int k = kind ? kind - ITEM_FLAME : 3;            /* 3: the Jade Ghost's haze (kind 0) */
    if (k < 0 || k > 3) return;
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int i = 0; i < 3; i++) { right[i] = m[i]; up[i] = m[4 + i]; eye[i] = m[8 + i]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, AROUND * UP + 2 * RAYS * 4 + 8 * EM_GLOW_SIDES);
    uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float t = (float)tick, open = burst ? 1.0f + 1.1f * em_ease(t / 22.0f) : 1.0f, warn = left < 0.12f && !burst ? 0.45f + 0.55f * sinf(0.55f * t) : 1.0f,
                on = burst ? 1.0f - em_ease(t / 24.0f) : fmaxf(0.15f, warn), R = 1.06f * open;
    if (k == 0) { fire_shield(f, transform, right, up, eye, t, on, open); first = f->nidx; }
#define SHELL(u, v, p, al, c) do { const float an_ = 6.2831853f * (u), la_ = 3.1415927f * (v), n_[3] = {sinf(la_) * cosf(an_), cosf(la_), sinf(la_) * sinf(an_)}; \
        const float face_ = fabsf(n_[0] * eye[0] + n_[1] * eye[1] + n_[2] * eye[2]), rim_ = powf(1.0f - fminf(1.0f, face_), 2.2f); \
        const float wave_ = k == 1 ? powf(fabsf(sinf(2.5f * an_ + 0.31f * t + 1.7f * sinf(5.0f * la_ - 0.4f * t))), 14.0f) : \
                            0.5f + 0.5f * sinf(5.0f * n_[1] + 3.0f * n_[0] + 0.13f * t); \
        const float r_ = R * (1.0f + (k == 2 ? 0.035f * sinf(4.0f * n_[1] + 0.16f * t) : 0.0f)); \
        for (int q_ = 0; q_ < 3; q_++) { (p)[q_] = r_ * n_[q_]; (c)[q_] = body[k][q_] + (light[k][q_] - body[k][q_]) * fminf(1.0f, 0.75f * rim_ + 0.55f * wave_ * (k == 1)); } \
        (al) = 0.62f * on * (0.10f + 0.90f * rim_ + (k == 1 ? 0.75f : 0.10f) * wave_); } while (0)
    for (int j = 0; j < UP && k; j++)
        for (int i = 0; i < AROUND; i++) {
            const uint32_t v0 = f->nverts;
            const float u0 = (float)i / AROUND, u1 = (float)(i + 1) / AROUND, v0f = (float)j / UP, v1f = (float)(j + 1) / UP, uu[4] = {u0, u1, u1, u0}, vv[4] = {v0f, v0f, v1f, v1f};
            for (int q = 0; q < 4; q++) { float p[3], c[3], al; SHELL(uu[q], vv[q], p, al, c); aura_put(&a, p, c, al); }
            aura_quad(&a, v0);
        }
#undef SHELL
    if (f->nidx > first) aura_submit(f, transform, first, -1, 2);   /* over the picture: its colour holds on a bright road; the rest is light */
    first = f->nidx;
    if (k == 1) for (uint32_t i = 0; i < 9; i++) {         /* arcs that jump over it, new ones every four steps */
        const uint32_t seed = (tick / 4u) * 97u + i * 31u;
        float an = 6.2831853f * aura_hash(seed), la = 0.4f + 2.3f * aura_hash(seed + 3u), p[3] = {R * sinf(la) * cosf(an), R * cosf(la), R * sinf(la) * sinf(an)};
        for (uint32_t j = 0; j < 4; j++) {
            an += 0.75f * (aura_hash(seed + 7u * j + 11u) - 0.4f); la += 0.55f * (aura_hash(seed + 5u * j + 17u) - 0.5f);
            const float r = R * (1.0f + 0.12f * aura_hash(seed + j)), q[3] = {r * sinf(la) * cosf(an), r * cosf(la), r * sinf(la) * sinf(an)};
            em_ray(&a, p, q, eye, 0.030f, 0.020f, light[1], body[1], 0.75f * on, 0.6f * on);
            memcpy(p, q, sizeof q);
        }
    }
    if (k == 2) {                                          /* two lights on the bubble, small ones rising in it */
        const float h[3] = {-0.42f * right[0] * R + 0.52f * up[0] * R + 0.6f * eye[0], -0.42f * right[1] * R + 0.52f * up[1] * R + 0.6f * eye[1], -0.42f * right[2] * R + 0.52f * up[2] * R + 0.6f * eye[2]};
        em_glow(&a, h, right, up, 0.20f, light[2], 0.85f * on);
    }
    if (k == 2 || k == 3) {
        for (uint32_t i = 0; i < 6; i++) {
            const float cycle = 50.0f + 30.0f * aura_hash(i), x = fmodf(t + 90.0f * aura_hash(i + 40u), cycle) / cycle, an = 6.2831853f * aura_hash(i + 7u) + 0.02f * t, r = 0.55f * R * (0.4f + aura_hash(i + 77u));
            const float c[3] = {r * cosf(an), (-0.8f + 1.5f * x) * R, r * sinf(an)};
            em_glow(&a, c, right, up, (k == 3 ? 0.16f : 0.05f) + 0.04f * aura_hash(i + 3u), light[k], (k == 3 ? 0.45f : 0.7f) * on * sinf(3.1415927f * x));
        }
    }
    if (burst) {
        const float c[3] = {0, 0, 0};
        em_glow(&a, c, right, up, 1.3f * open, light[k], 0.8f * on * on);
        for (uint32_t i = 0; i < 24; i++) {                /* pieces fly off */
            const float an = 6.2831853f * aura_hash(i + 5u), la = 3.1415927f * aura_hash(i + 50u), n[3] = {sinf(la) * cosf(an), cosf(la), sinf(la) * sinf(an)}, r0 = R * (1.0f + 0.05f * t * aura_hash(i + 90u)), r1 = r0 + 0.35f;
            const float p[3] = {r0 * n[0], r0 * n[1], r0 * n[2]}, q[3] = {r1 * n[0], r1 * n[1], r1 * n[2]};
            em_ray(&a, p, q, eye, 0.05f, 0.015f, light[k], body[k], on, 0.0f);
        }
    }
    aura_submit(f, transform, first, -1, 0);
}
/* ---- spikes and spring on the road: solid, in the stage's light. 0 = the road, +y away from it. since: steps since somebody drove into it (0xFFFF: nobody) */
enum { TRAP_POINTS = 3600, TRAP_IDX = 7200 };
static float g_tr_pos[TRAP_POINTS][3], g_tr_nrm[TRAP_POINTS][3], g_tr_uv[TRAP_POINTS][2];
static uint32_t g_tr_idx[TRAP_IDX], g_tr_np, g_tr_ni;
static uint32_t tr_point(float x, float y, float z, float nx, float ny, float nz) {
    const uint32_t i = g_tr_np < TRAP_POINTS ? g_tr_np++ : TRAP_POINTS - 1u;
    g_tr_pos[i][0] = x; g_tr_pos[i][1] = y; g_tr_pos[i][2] = z;
    g_tr_nrm[i][0] = nx; g_tr_nrm[i][1] = ny; g_tr_nrm[i][2] = nz;
    return i;
}
static void tr_quad(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    if (g_tr_ni + 6u > TRAP_IDX) return;
    const uint32_t q[6] = {a, b, c, a, c, d};
    memcpy(g_tr_idx + g_tr_ni, q, sizeof q);
    g_tr_ni += 6u;
}
/* a ring of the same middle: from radius r0 at y0 to r1 at y1 */
static void tr_turned(float x, float z, float r0, float y0, float r1, float y1, int round) {
    const float dy = y1 - y0, dr = r0 - r1, l = sqrtf(dy * dy + dr * dr), nr = l > 0 ? dy / l : 0, ny = l > 0 ? dr / l : 1;
    const uint32_t v = g_tr_np;
    for (int i = 0; i <= round; i++) {
        const float an = 6.2831853f * (float)i / (float)round, c = cosf(an), s = sinf(an);
        tr_point(x + r0 * c, y0, z + r0 * s, nr * c, ny, nr * s);
        tr_point(x + r1 * c, y1, z + r1 * s, nr * c, ny, nr * s);
    }
    for (uint32_t i = 0; i < (uint32_t)round; i++) tr_quad(v + 2 * i, v + 2 * i + 1, v + 2 * i + 3, v + 2 * i + 2);
}
static void tr_box(float w, float h, float d) {
    for (int k = 0; k < 5; k++) {
        const float a = 1.5707963f * (float)k, c = cosf(a), s = sinf(a);
        uint32_t v;
        if (k == 4) { v = tr_point(-w, h, -d, 0, 1, 0); tr_point(-w, h, d, 0, 1, 0); tr_point(w, h, d, 0, 1, 0); tr_point(w, h, -d, 0, 1, 0); }
        else {
            v = tr_point((c - s) * w, 0, (s + c) * d, c, 0, s); tr_point((c - s) * w, h, (s + c) * d, c, 0, s);
            tr_point((c + s) * w, h, (s - c) * d, c, 0, s); tr_point((c + s) * w, 0, (s - c) * d, c, 0, s);
        }
        tr_quad(v, v + 1, v + 2, v + 3);
    }
}
static void tr_part(CrPrim* p, uint32_t first, float r, float g, float b, int metal) {
    memset(p, 0, sizeof *p);
    p->first = first; p->count = g_tr_ni - first; p->texture = -1; p->metal = metal;
    p->color[0] = r; p->color[1] = g; p->color[2] = b; p->color[3] = 1;
}
static void item_trap_show(const uint32_t* transform, uint32_t since, int spikes, float out, unsigned seat) {
    CrPrim p[5];
    int n = 0;
    const float t = (float)since, hit = since < 60u ? 1.0f : 0.0f, grown = em_ease(out);
    static const float dark[3] = {0, 0, 0}, spark[3] = {1.0f, 0.93f, 0.70f};
    g_tr_np = g_tr_ni = 0;
    GxFrame* f = frame();
    psy_room(f, 32 + 20);
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    uint32_t first = f->nidx;
    for (int i = 0; i < 24; i++) {                         /* its shadow */
        const uint32_t v = f->nverts;
        for (int j = 0; j < 4; j++) { const float an = 6.2831853f * (float)(i + (j == 1 || j == 2)) / 24.0f, r = j < 2 ? 0.55f : 1.45f, q[3] = {r * cosf(an), 0.03f, r * (spikes ? 0.75f : 0.85f) * sinf(an)}; aura_put(&a, q, dark, j < 2 ? 0.45f * grown : 0.0f); }
        aura_quad(&a, v);
    }
    aura_submit(f, transform, first, -1, 2);
    if (spikes && !hit) {                                  /* a red rim, as wide on the screen from afar as from near: seen in time to steer round them (user, 2026-12-30) */
        static const float rim[3] = {1.0f, 0.07f, 0.04f}, warm[3] = {1.0f, 0.42f, 0.10f};
        float m[12], eye[3], side[3];
        memcpy(m, transform, sizeof m);
        for (int i = 0; i < 3; i++) eye[i] = -(m[i] * m[3] + m[4 + i] * m[7] + m[8 + i] * m[11]);   /* towards the eye */
        const float away = rr_len3(eye), wide = fminf(0.30f, 0.045f + 0.0042f * away), beat = 0.75f + 0.25f * sinf((float)(race_clock_ns() / 1000000ull % 600ull) * (6.2831853f / 600.0f));
        rr_norm3(eye);
        side[0] = eye[2]; side[1] = 0; side[2] = -eye[0];
        rr_norm3(side);
        psy_room(f, 8 * 2 + 4 + 28);
        first = f->nidx;
        const float h = 1.25f * grown + 0.02f;
        for (int i = 0; i < 8; i++) {
            const float x = -0.81f + 0.54f * (float)(i & 3), z = i < 4 ? 0.30f : -0.30f, k = (i & 1) ^ (i > 3) ? 0.88f : 1.0f, tip[3] = {x, 0.10f + h * k + 0.5f * wide, z};
            for (int j = -1; j < 2; j += 2) { const float b[3] = {x + (float)j * 0.27f * side[0], 0.06f, z + (float)j * 0.27f * side[2]}; em_ray(&a, b, tip, eye, wide, wide, rim, rim, 1.0f, 1.0f); }
        }
        for (int i = 0; i < 4; i++) {                      /* its plate */
            static const float at[5][2] = {{-1.16f, -0.66f}, {1.16f, -0.66f}, {1.16f, 0.66f}, {-1.16f, 0.66f}, {-1.16f, -0.66f}};
            em_ray(&a, (const float[3]){at[i][0], 0.07f, at[i][1]}, (const float[3]){at[i + 1][0], 0.07f, at[i + 1][1]}, eye, wide, wide, rim, rim, 1.0f, 1.0f);
        }
        for (int i = 0; i < 28; i++) {                     /* a ring on the road that beats */
            const uint32_t v = f->nverts;
            for (int j = 0; j < 4; j++) { const float an = 6.2831853f * (float)(i + (j == 1 || j == 2)) / 28.0f, r = (j < 2 ? 1.62f : 1.62f + 0.12f + 1.6f * wide), q[3] = {r * cosf(an), 0.05f, 0.80f * r * sinf(an)}; aura_put(&a, q, j < 2 ? warm : rim, beat * grown); }
            aura_quad(&a, v);
        }
        aura_submit(f, transform, first, -1, 2);
    }
    if (spikes) {
        const float down = hit > 0 ? fminf(1.0f, t / 20.0f) : 0.0f, h = 1.25f * grown * (1.0f - down) + 0.02f;
        tr_box(1.12f, 0.09f, 0.62f);
        tr_part(&p[n++], 0, 0.30f, 0.31f, 0.40f, 1);
        const uint32_t from = g_tr_ni;
        for (int i = 0; i < 8; i++) {
            const float x = -0.81f + 0.54f * (float)(i & 3), z = i < 4 ? 0.30f : -0.30f, k = (i & 1) ^ (i > 3) ? 0.88f : 1.0f;
            tr_turned(x, z, 0.255f, 0.08f, 0.10f, 0.08f + 0.55f * h * k, 12);
            tr_turned(x, z, 0.10f, 0.08f + 0.55f * h * k, 0.0f, 0.08f + h * k, 12);
        }
        tr_part(&p[n++], from, 0.80f, 0.81f, 0.95f, 1);
    } else {
        /* driven into: down for 2 steps, far up, then it swings out */
        const float swing = hit > 0 ? (t < 3.0f ? -0.6f * t / 3.0f : 1.9f * expf(-0.085f * (t - 3.0f)) * cosf(0.42f * (t - 3.0f))) : 0.0f;
        const float top = (0.50f * (1.0f + fmaxf(-0.75f, swing))) * grown + 0.06f, w = 0.80f * (0.4f + 0.6f * grown);
        tr_turned(0, 0, 0.62f, 0.0f, 0.62f, 0.08f, 20); tr_turned(0, 0, 0.62f, 0.08f, 0.0f, 0.08f, 20);
        tr_part(&p[n++], 0, 0.22f, 0.22f, 0.28f, 1);
        uint32_t from = g_tr_ni;
        enum { TURNS = 3, AROUND = 14, THICK = 6 };
        const uint32_t v = g_tr_np;
        for (int i = 0; i <= TURNS * AROUND; i++) {        /* the coil */
            const float an = 6.2831853f * (float)i / AROUND, c = cosf(an), s = sinf(an), y = 0.10f + (top - 0.10f) * (float)i / (TURNS * AROUND);
            for (int j = 0; j < THICK; j++) { const float b = 6.2831853f * (float)j / THICK, cb = cosf(b), sb = sinf(b); tr_point((0.40f + 0.065f * cb) * c, y + 0.065f * sb, (0.40f + 0.065f * cb) * s, cb * c, sb, cb * s); }
        }
        for (uint32_t i = 0; i < TURNS * AROUND; i++) for (uint32_t j = 0; j < THICK; j++) { const uint32_t k = (j + 1) % THICK; tr_quad(v + i * THICK + j, v + i * THICK + k, v + (i + 1) * THICK + k, v + (i + 1) * THICK + j); }
        tr_part(&p[n++], from, 0.72f, 0.73f, 0.88f, 1);
        from = g_tr_ni;                                    /* the red pad with its rim of gold and its white ring */
        tr_turned(0, 0, w * 0.93f, top, w, top + 0.05f, 24); tr_turned(0, 0, w, top + 0.05f, w, top + 0.17f, 24); tr_turned(0, 0, w, top + 0.17f, w * 0.86f, top + 0.23f, 24);
        tr_turned(0, 0, w * 0.42f, top + 0.235f, 0.0f, top + 0.245f, 24);
        tr_turned(0, 0, 0.0f, top, w * 0.93f, top, 24);
        tr_part(&p[n++], from, 0.90f, 0.04f, 0.03f, 0);
        from = g_tr_ni;
        tr_turned(0, 0, w * 0.86f, top + 0.23f, w * 0.68f, top + 0.235f, 24);
        tr_part(&p[n++], from, 1.0f, 0.62f, 0.05f, 0);
        from = g_tr_ni;
        tr_turned(0, 0, w * 0.68f, top + 0.235f, w * 0.42f, top + 0.235f, 24);
        tr_part(&p[n++], from, 0.95f, 0.95f, 0.95f, 0);
    }
    g_cr_light_of = seat;
    cr_emit(f, (const float (*)[3])g_tr_pos, (const float (*)[3])g_tr_nrm, (const float (*)[2])g_tr_uv, g_tr_idx, p, n, transform);
    g_cr_light_of = 8;
    if (since < 14u) {                                     /* sparks where he struck */
        float m[12], right[3], up[3], eye[3];
        memcpy(m, transform, sizeof m);
        for (int i = 0; i < 3; i++) { right[i] = m[i]; up[i] = m[4 + i]; eye[i] = m[8 + i]; }
        rr_norm3(right); rr_norm3(up); rr_norm3(eye);
        psy_room(f, 20 + EM_GLOW_SIDES);
        first = f->nidx;
        for (uint32_t i = 0; i < 20; i++) {
            const float an = 6.2831853f * aura_hash(i + 5u), hi = 0.3f + 1.2f * aura_hash(i + 60u), off = (0.12f + 0.16f * aura_hash(i + 31u)) * (t + 2.0f);
            const float d[3] = {cosf(an), hi, sinf(an)}, q0[3] = {off * d[0], 0.4f + off * d[1], off * d[2]}, q1[3] = {(off + 0.7f) * d[0], 0.4f + (off + 0.7f) * d[1], (off + 0.7f) * d[2]};
            em_ray(&a, q0, q1, eye, 0.02f, 0.05f, spark, spark, 0.0f, 1.0f - t / 14.0f);
        }
        const float mid[3] = {0, 0.5f, 0};
        em_glow(&a, mid, right, up, 1.3f, spark, 0.8f * (1.0f - t / 14.0f));
        aura_submit(f, transform, first, -1, 0);
    }
}
/* ---- the other items' looks (chaos_shadow.c chaos_gone_send, code 11). what: 0 a bolt of lightning on a racer (tick = steps since), 1 the Orange Rocket's flame
 * (+z = the way he goes; amount: it dies down), 2 an Eggman monitor and 3 a bomb on the road (tick = steps since it went off, 0xFFFF: not yet; amount: it comes up) */
static void fx_boom(AuraCtx* a, const float right[3], const float up[3], const float eye[3], float t, float reach, float high) {
    static const float white[3] = {1.0f, 0.97f, 0.85f}, orange[3] = {1.0f, 0.50f, 0.08f}, red[3] = {0.85f, 0.10f, 0.03f};
    const float out = em_ease(t / 9.0f), gone = 1.0f - em_ease((t - 6.0f) / 22.0f), mid[3] = {0, high, 0};
    em_glow(a, mid, right, up, 0.6f + reach * out, red, 0.45f * gone);
    em_glow(a, mid, right, up, 0.5f + 0.70f * reach * out, orange, 0.75f * gone);
    em_glow(a, mid, right, up, 0.4f + 0.35f * reach * out, white, 0.95f * gone * gone);
    for (uint32_t i = 0; i < 22; i++) {
        const float an = 6.2831853f * aura_hash(i + 5u), hi = 0.15f + 1.1f * aura_hash(i + 60u), r0 = reach * out * (0.35f + 0.5f * aura_hash(i + 31u)), r1 = r0 + 0.9f + 0.4f * reach * out;
        const float d[3] = {cosf(an), hi, sinf(an)}, q0[3] = {r0 * d[0], high + r0 * d[1], r0 * d[2]}, q1[3] = {r1 * d[0], high + r1 * d[1], r1 * d[2]};
        em_ray(a, q0, q1, eye, 0.10f, 0.03f, white, orange, 0.9f * gone, 0.0f);
    }
}
/* A wisp beside the racer whose power it is (items/wisp-<name>.rrwisp and its pictures, tools: the file's layout is in items.md): 1 unit high, on y = 0, looking along +z */
typedef struct { int tried, n; uint32_t np, ni; float (*pos)[3], (*nrm)[3], (*uv)[2]; uint32_t* idx; CrPrim part[8]; } WispModel;
static const WispModel* wisp_model(int which) {
    static WispModel w[4];
    static const char* const name[4] = {"wisp-rocket", "wisp-ghost", "form-rocket", "form-ghost"};   /* the forms (mk: 1 unit long, middle at 0, nose along +z) */
    WispModel* m = &w[which & 3];
    if (m->tried) return m->n ? m : NULL;
    m->tried = 1;
    char path[64];
    snprintf(path, sizeof path, "items/%s.rrwisp", name[which & 3]);
    FILE* f = fopen(path, "rb");
    uint32_t h[4];
    if (!f) return NULL;
    if (fread(h, 4, 4, f) == 4 && h[0] == 0x31575252u && h[1] && h[1] < 200000u && h[2] < 1200000u && h[3] && h[3] <= 8u) {
        struct { uint32_t first, count, picture; float color[4]; } part[8];
        float* v = malloc(sizeof(float) * 8u * h[1]);
        m->pos = malloc(sizeof *m->pos * h[1]); m->nrm = malloc(sizeof *m->nrm * h[1]); m->uv = malloc(sizeof *m->uv * h[1]); m->idx = malloc(4u * h[2]);
        if (v && m->pos && m->nrm && m->uv && m->idx && fread(part, sizeof part[0], h[3], f) == h[3] && fread(v, 32, h[1], f) == h[1] && fread(m->idx, 4, h[2], f) == h[2]) {
            int tex[2] = {-1, -1};
            for (uint32_t i = 0; i < h[1]; i++) { memcpy(m->pos[i], v + 8 * i, 12); memcpy(m->nrm[i], v + 8 * i + 3, 12); memcpy(m->uv[i], v + 8 * i + 6, 8); }
            for (int k = 0; k < 2; k++) {
                int w_ = 0, h_ = 0, comp = 0;
                snprintf(path, sizeof path, "items/%s-%s.png", name[which & 3], k ? "eye" : "body");
                unsigned char* px = stbi_load(path, &w_, &h_, &comp, 4);
                if (!px) continue;
                uint8_t* own = malloc((size_t)w_ * h_ * 4);
                if (own) { memcpy(own, px, (size_t)w_ * h_ * 4); tex[k] = gx_texture_from_rgba((uint32_t)w_, (uint32_t)h_, own); if (tex[k] < 0) free(own); }
                stbi_image_free(px);
            }
            for (uint32_t i = 0; i < h[3]; i++) {
                int bad = part[i].first + part[i].count > h[2];
                for (uint32_t j = 0; !bad && j < part[i].count; j++) bad = m->idx[part[i].first + j] >= h[1];
                if (bad) continue;
                CrPrim* p = &m->part[m->n++];
                memset(p, 0, sizeof *p);
                p->first = part[i].first; p->count = part[i].count; p->texture = part[i].picture < 2u ? tex[part[i].picture] : -1;
                memcpy(p->color, part[i].color, sizeof p->color);
            }
            m->np = h[1]; m->ni = h[2];
        }
        free(v);
    }
    fclose(f);
    rt_log("[items] %s: %d parts, %u points", path, m->n, m->np);
    return m->n ? m : NULL;
}
static void item_fx_show(const uint32_t* transform, uint32_t tick, int what, float amount, unsigned seat) {
    if (what == 6 || what == 7) {                           /* what he is turned into: the rocket rolls about its length, the ghost sways */
        const WispModel* w = wisp_model(what - 4);
        if (!w) return;
        float m[12];
        memcpy(m, transform, sizeof m);
        const float t = (float)tick, size = (what == 6 ? 2.2f : 1.7f) * em_ease(amount), roll = what == 6 ? 0.21f * t : 0.22f * sinf(0.07f * t), c = cosf(roll), s = sinf(roll);
        const float bob = what == 7 ? 0.10f * sinf(0.09f * t) : 0.0f, breath = what == 7 ? 1.0f + 0.06f * sinf(0.13f * t) : 1.0f;
        for (int r = 0; r < 3; r++) {
            const float x = m[4 * r], y = m[4 * r + 1], z = m[4 * r + 2];
            m[4 * r + 3] += y * bob;
            m[4 * r] = size * breath * (c * x + s * y); m[4 * r + 1] = size * breath * (c * y - s * x); m[4 * r + 2] = size * z / breath;
        }
        g_cr_light_of = seat;
        cr_emit(frame(), (const float (*)[3])w->pos, (const float (*)[3])w->nrm, (const float (*)[2])w->uv, w->idx, w->part, w->n, (const uint32_t*)m);
        g_cr_light_of = 8;
        return;
    }
    if (what == 4 || what == 5) {                           /* the wisp itself: it comes out of him, floats at his shoulder and goes as its time runs out */
        const WispModel* w = wisp_model(what - 4);
        if (!w) return;
        float m[12];
        memcpy(m, transform, sizeof m);
        const float size = 0.62f * em_ease(amount * 3.0f), t = (float)tick, bob = 0.07f * sinf(0.11f * t), sway = 0.20f * sinf(0.045f * t), c = cosf(sway), s = sinf(sway);
        for (int r = 0; r < 3; r++) {                       /* a little turn about its own height, then its size and its bobbing */
            const float x = m[4 * r], y = m[4 * r + 1], z = m[4 * r + 2];
            m[4 * r + 3] += y * bob;
            m[4 * r] = size * (c * x - s * z); m[4 * r + 1] = size * y; m[4 * r + 2] = size * (s * x + c * z);
        }
        g_cr_light_of = seat;
        cr_emit(frame(), (const float (*)[3])w->pos, (const float (*)[3])w->nrm, (const float (*)[2])w->uv, w->idx, w->part, w->n, (const uint32_t*)m);
        g_cr_light_of = 8;
        return;
    }
    static const float ivory[3] = {1.0f, 0.98f, 0.82f}, yellow[3] = {1.0f, 0.86f, 0.25f}, flame[3] = {1.0f, 0.48f, 0.06f}, hot[3] = {1.0f, 0.90f, 0.45f}, warn[3] = {1.0f, 0.08f, 0.04f};
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int i = 0; i < 3; i++) { right[i] = m[i]; up[i] = m[4 + i]; eye[i] = m[8 + i]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    const float t = (float)tick;
    if (what == 0) {                                        /* from the sky to him, a new line every two steps; then its light on the road */
        psy_room(f, 3 * 12 + 3 * EM_GLOW_SIDES);
        AuraCtx a = {{0}, {1, 1, 1}, 1, f};
        const uint32_t first = f->nidx, seed = (tick / 2u) * 131u;
        const float on = tick < 14u ? 1.0f : fmaxf(0.0f, 1.0f - (t - 14.0f) / 12.0f);
        for (uint32_t b = 0; b < 3u && tick < 16u; b++) {
            float p[3] = {2.5f * (aura_hash(seed + b) - 0.5f), 26.0f, 2.5f * (aura_hash(seed + b + 9u) - 0.5f)};
            for (uint32_t j = 0; j < 12; j++) {
                const float y = 26.0f * (1.0f - (float)(j + 1) / 12.0f), wide = j == 11u ? 0.0f : 1.5f, q[3] = {wide * (aura_hash(seed + 7u * j + b * 3u) - 0.5f), y + 0.3f, wide * (aura_hash(seed + 5u * j + b * 11u + 2u) - 0.5f)};
                em_ray(&a, p, q, eye, b ? 0.07f : 0.20f, b ? 0.07f : 0.20f, ivory, b ? yellow : ivory, on, on);
                memcpy(p, q, sizeof q);
            }
        }
        const float foot[3] = {0, 0.6f, 0};
        em_glow(&a, foot, right, up, 2.6f, yellow, 0.55f * on);
        em_glow(&a, foot, right, up, 1.3f, ivory, 0.9f * on);
        aura_submit(f, transform, first, -1, 0);
        return;
    }
    if (what == 1 || what == 8) {                           /* a flame behind him, white at the root, that beats; 8: out of the rocket he has become, thin enough to see it from behind */
        const float thin = what == 8 ? 0.42f : 1.0f;
        psy_room(f, 9 * EM_GLOW_SIDES + 14);
        AuraCtx a = {{0}, {1, 1, 1}, 1, f};
        const uint32_t first = f->nidx;
        const float on = fminf(1.0f, 0.2f + amount), beat = 0.85f + 0.15f * sinf(1.9f * t);
        for (int i = 0; i < 9; i++) {
            const float u = (float)i / 8.0f, c[3] = {0.10f * thin * sinf(0.7f * t + 2.0f * (float)i) * u, 0.05f * u * thin, -0.55f * thin - 2.9f * u * beat};
            em_glow(&a, c, right, up, thin * (0.62f - 0.40f * u) * (0.8f + 0.2f * beat), u < 0.3f ? hot : flame, (0.75f - 0.55f * u) * on * (thin < 1.0f ? 0.8f : 1.0f));
        }
        for (uint32_t i = 0; i < 14; i++) {                 /* sparks that fall behind */
            const float x = fmodf(t * 0.09f + aura_hash(i + 3u), 1.0f), an = 6.2831853f * aura_hash(i + 20u), r = thin * (0.25f + 0.5f * x);
            const float p[3] = {r * cosf(an), r * sinf(an), -0.8f - 5.0f * x}, q[3] = {p[0], p[1], p[2] - 0.7f};
            em_ray(&a, p, q, eye, 0.035f, 0.01f, hot, flame, 0.8f * on * (1.0f - x), 0.0f);
        }
        aura_submit(f, transform, first, -1, 0);
        return;
    }
    const int off = tick != 0xFFFFu, bomb = what == 3;
    const float grown = em_ease(amount), bob = 0.07f * sinf((float)(race_clock_ns() / 1000000ull % 2400ull) * (6.2831853f / 2400.0f));
    if (!off) {                                             /* solid, in the stage's light */
        CrPrim p[4];
        int n = 0;
        g_tr_np = g_tr_ni = 0;
        if (bomb) {
            const float R = 0.52f * grown, y = R + 0.04f;
            for (int j = 0; j < 8; j++) { const float a0 = 3.1415927f * (float)j / 8.0f, a1 = 3.1415927f * (float)(j + 1) / 8.0f; tr_turned(0, 0, R * sinf(a0), y + R * cosf(a0), R * sinf(a1), y + R * cosf(a1), 16); }
            tr_part(&p[n++], 0, 0.035f, 0.035f, 0.05f, 1);
            const uint32_t from = g_tr_ni;
            tr_turned(0, 0, 0.13f * grown, y + R - 0.03f, 0.13f * grown, y + R + 0.14f, 10); tr_turned(0, 0, 0.13f * grown, y + R + 0.14f, 0, y + R + 0.14f, 10);
            tr_part(&p[n++], from, 0.55f, 0.56f, 0.62f, 1);
        } else {                                            /* a monitor that hangs over the road as a capsule does: a grey case, Eggman on its screen towards both ways of the road */
            static int face = -2;
            if (face == -2) {
                int w_ = 0, h_ = 0, comp = 0;
                unsigned char* px = stbi_load("items/eggman-slot.png", &w_, &h_, &comp, 4);
                uint8_t* own = px ? malloc((size_t)w_ * h_ * 4) : NULL;
                face = -1;
                if (own) { memcpy(own, px, (size_t)w_ * h_ * 4); face = gx_texture_from_rgba((uint32_t)w_, (uint32_t)h_, own); if (face < 0) free(own); }
                if (px) stbi_image_free(px);
            }
            const float y = (0.50f + bob) * grown, w = 0.66f * grown, h = 1.32f * grown, d = 0.30f * grown;
            for (int k = 0; k < 6; k++) {                   /* the case: four sides, top and bottom */
                static const float n[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
                const float *q = n[k], ax[3] = {q[0] != 0 ? 0.0f : 1.0f, 0, q[0] != 0 ? 1.0f : 0.0f}, bx[3] = {0, q[1] != 0 ? 0.0f : 1.0f, q[1] != 0 ? 1.0f : 0.0f};
                uint32_t v = 0;
                for (int c = 0; c < 4; c++) {
                    const float sa = c == 0 || c == 3 ? -1.0f : 1.0f, sb = c < 2 ? -1.0f : 1.0f, x = q[0] + sa * ax[0] + sb * bx[0], yy = q[1] + sa * ax[1] + sb * bx[1], z = q[2] + sa * ax[2] + sb * bx[2];
                    const uint32_t i = tr_point(x * w, y + 0.5f * h + yy * 0.5f * h, z * d, q[0], q[1], q[2]);
                    if (!c) v = i;
                }
                tr_quad(v, v + 1, v + 2, v + 3); tr_quad(v + 3, v + 2, v + 1, v);
            }
            tr_part(&p[n++], 0, 0.46f, 0.48f, 0.56f, 1);
            const uint32_t from = g_tr_ni;
            for (int k = 0; k < 2; k++) {                   /* the two screens */
                const float z = (k ? -1.0f : 1.0f) * (d + 0.012f), s = 0.56f * grown, cy = y + 0.56f * h;
                uint32_t v = 0;
                for (int c = 0; c < 4; c++) {
                    const float sx = (c == 0 || c == 3 ? -1.0f : 1.0f) * (k ? -1.0f : 1.0f), sy = c < 2 ? -1.0f : 1.0f;
                    const uint32_t i = tr_point(sx * s, cy + sy * s, z, 0, 0, k ? -1.0f : 1.0f);
                    g_tr_uv[i][0] = c == 0 || c == 3 ? 0.0f : 1.0f; g_tr_uv[i][1] = sy < 0 ? 1.0f : 0.0f;
                    if (!c) v = i;
                }
                tr_quad(v, v + 1, v + 2, v + 3); tr_quad(v + 3, v + 2, v + 1, v);
            }
            tr_part(&p[n++], from, face < 0 ? 0.75f : 1.0f, face < 0 ? 0.03f : 1.0f, face < 0 ? 0.03f : 1.0f, 0);
            p[n - 1].texture = face; p[n - 1].unlit = 1;
        }
        g_cr_light_of = seat;
        cr_emit(f, (const float (*)[3])g_tr_pos, (const float (*)[3])g_tr_nrm, (const float (*)[2])g_tr_uv, g_tr_idx, p, n, transform);
        g_cr_light_of = 8;
    }
    psy_room(f, 24 + 6 * EM_GLOW_SIDES);
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const uint32_t first = f->nidx;
    if (off) fx_boom(&a, right, up, eye, t, bomb ? 7.0f : 3.0f, bomb ? 0.5f : 1.0f);
    else if (bomb) {                                        /* the fuse: a spark that beats faster and faster */
        const float beat = 0.5f + 0.5f * sinf((float)(race_clock_ns() / 1000000ull % 300ull) * (6.2831853f / 300.0f)), tip[3] = {0, 1.24f * grown, 0};
        em_glow(&a, tip, right, up, 0.16f + 0.10f * beat, hot, 0.9f);
        em_glow(&a, tip, right, up, 0.50f, warn, 0.35f + 0.35f * beat);
    } else {                                                /* the screen glows red: who looks sees it is no capsule */
        const float mid[3] = {0, (1.10f + bob) * grown, 0}, beat = 0.6f + 0.4f * sinf((float)(race_clock_ns() / 1000000ull % 900ull) * (6.2831853f / 900.0f));
        em_glow(&a, mid, right, up, 0.95f, warn, 0.40f * beat * grown);
    }
    aura_submit(f, transform, first, -1, 0);
}
/* ---- the slot, under the rings: what he holds in the game's leaning frame, the Y button beside it; a new one flies there from the middle ---- */
/* HIT! (items/hit.png): spins in, stays about a second, spins out (user, 2026-12-30) */
enum { HIT_IN = 16, HIT_STAY = 64, HIT_OUT = 16, HIT_ALL = HIT_IN + HIT_STAY + HIT_OUT };
static void item_hit_draw(GxFrame* f, VoteBase base, int insert, uint32_t since) {
    static int pic[1], tried;
    const int tex = chaos_picture("items/hit.png", pic, &tried, 1, 0);
    if (tex < 0 || base.cmd < 0 || since >= HIT_ALL) return;
    const float t = (float)since, in = em_ease((t + 1.0f) / HIT_IN), out = em_ease((t - HIT_IN - HIT_STAY) / HIT_OUT), kick = t >= HIT_IN && t < HIT_IN + 12 ? sinf(3.1415927f * (t - HIT_IN) / 12.0f) : 0.0f;
    const float turn = -0.10f + 9.4247780f * (1.0f - in) - 9.4247780f * out, size = in * (1.0f - out) * (1.0f + 0.22f * kick) * (g_gauge_views > 1 ? 0.75f : 1.0f);
    const float cx = 320.0f, cy = g_gauge_views > 2 ? 235.0f : g_gauge_views > 1 ? 315.0f : 128.0f, w = 78.0f * size, h = 39.0f * size, c = cosf(turn), s = sinf(turn), full[4] = {1, 1, 1, fminf(1.0f, 3.0f * in) * (1.0f - out * out)};
    float p[4][2];
    for (int k = 0; k < 4; k++) { const float x = k & 1 ? w : -w, y = k & 2 ? h : -h; gauge_pt(p[k], cx + c * x - s * y, cy + s * x + c * y); }
    g_mode_nlater = 0;
    g_gauge_tex = tex;
    gauge_quad(f, &base, p[2], p[3], p[0], p[1], full);
    g_gauge_tex = -1;
    gauge_insert(f, insert);
}
/* a homing missile is after him: its picture blinks at the bottom of his view */
static void item_warn_draw(GxFrame* f, VoteBase base, int insert) {
    static int pic, tried;
    const int tex = chaos_picture("items/homing-slot.png", &pic, &tried, 1, 0), views = g_gauge_views;
    if (tex < 0 || base.cmd < 0) return;
    g_mode_nlater = 0;
    const float beat = 0.5f + 0.5f * sinf((float)(race_clock_ns() / 1000000ull % 300ull) * (6.2831853f / 300.0f));
    const float x = 320.0f, y = views > 2 ? 318.0f : views > 1 ? 446.0f : 404.0f, r = (views > 1 ? 15.0f : 20.0f) * (0.9f + 0.2f * beat), col[4] = {1, 1, 1, 0.35f + 0.65f * beat};
    chaos_image(f, &base, tex, x - r, y - r, x + r, y + r, col);
    g_gauge_tex = -1;
    gauge_insert(f, insert);
}
static void item_hud_draw(GxFrame* f, VoteBase base, int insert, int item, uint32_t since_got, int count) {
    static int pic[2][ITEMS], tried[2][ITEMS];
    char path[64], small[64];
    if (item <= 0 || item >= ITEMS || base.cmd < 0) return;
    enum { ROLL = 40 };                                     /* items.c ROLL_STEPS: the slot spins through the pictures first */
    const int rolling = since_got < ROLL;
    const uint32_t since = rolling ? 12u : since_got - ROLL;
    if (rolling) item = 1 + (int)((since_got / 3u * 5u + (uint32_t)item) % (uint32_t)(ITEMS - 1));
    snprintf(path, sizeof path, "items/%s.png", item_file(item));
    snprintf(small, sizeof small, "items/%s-slot.png", item_file(item));
    const int tex = chaos_picture(path, &pic[0][item], &tried[0][item], 1, 0), slot = chaos_picture(small, &pic[1][item], &tried[1][item], 1, 0), white = chaos_white();
    if (white < 0) return;
    g_mode_nlater = 0;
    const float in = em_ease((float)since / 10.0f), fly = em_ease(((float)since - 34.0f) / 16.0f), beat = 0.5f + 0.5f * sinf((float)(race_clock_ns() / 1000000ull % 900ull) * (6.2831853f / 900.0f));
    /* one player: under the rings; two (a view shows 240 of the layout's 480 from the bottom) and four (its middle 458, 343 high): clear of their own panels */
    const int views = g_gauge_views;
    const float sx = views > 2 ? (g_gauge_vx < 0.0f ? 300.0f : 316.0f) : views > 1 ? 132.0f : 66.0f, sy = views > 2 ? 262.0f : views > 1 ? 362.0f : 168.0f,
                px = 320.0f, py = views > 2 ? 250.0f : views > 1 ? 330.0f : 175.0f, big = views > 1 ? 40.0f : 52.0f, small_ = views > 1 ? 21.0f : 26.0f;
    const float x = px + (sx - px) * fly, y = py + (sy - py) * fly, r = (big + (small_ - big) * fly) * (0.3f + 0.7f * in) * (1.0f + 0.10f * sinf(3.1415927f * in));
    const float full[4] = {1, 1, 1, in}, dim[4] = {1, 1, 1, 0.8f * in};
    if (fly > 0.5f && slot >= 0) for (int k = count - 1; k > 0; k--) chaos_image(f, &base, slot, x - r + 9.0f * (float)k, y - r - 6.0f * (float)k, x + r + 9.0f * (float)k, y + r - 6.0f * (float)k, dim);   /* the ones behind it */
    chaos_image(f, &base, fly < 0.5f || slot < 0 ? tex : slot, x - r, y - r, x + r, y + r, full);  /* the whole monitor, then its screen */
    if (fly > 0.5f) {
        const float h = 9.5f + 0.9f * beat, w = h * (float)TURB_Y_W / (float)TURB_Y_H, cx = x + r + 17.0f, cy = y + r - 8.0f;
        chaos_image(f, &base, prompt_texture(0), cx - w, cy - h, cx + w, cy + h, full);
    }
    g_gauge_tex = -1;
    gauge_insert(f, insert);
}
