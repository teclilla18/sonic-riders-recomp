/* Tails' Homing Missiles (homing_missiles.h), part of gx_render.c. transform = a view (the points are the world's own). bits 0-15 the step, 16 which of the two */
#include "missile_trail.h"
static void missile_show(const uint32_t* transform, uint32_t now, int which, unsigned seat) {
    static const float white[3] = {1.0f, 0.97f, 0.85f}, gold[3] = {1.0f, 0.74f, 0.20f}, flame[3] = {1.0f, 0.34f, 0.05f}, red[3] = {0.55f, 0.05f, 0.02f}, grey[2][3] = {{0.62f, 0.60f, 0.58f}, {0.22f, 0.21f, 0.21f}};
    const MissileTrail* T = missile_trail((int)seat, which);
    const uint32_t head = T->head;
    if (!head) return;
    const int have = head < MISSILE_POINTS ? (int)head : MISSILE_POINTS;
    float V[12], right[3], up[3], eye[3];
    memcpy(V, transform, sizeof V);
    for (int k = 0; k < 3; k++) { right[k] = V[k]; up[k] = V[4 + k]; eye[k] = V[8 + k]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, MISSILE_POINTS * 3 * EM_GLOW_SIDES + 16 * EM_GLOW_SIDES + 90);
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    /* what is close to the lens fades: his own missiles start beside him, and their trail runs past the camera */
#define SEEN(q) fmaxf(0.0f, fminf(1.0f, (-(V[8] * (q)[0] + V[9] * (q)[1] + V[10] * (q)[2] + V[11]) - 1.5f) / 5.0f))
    const MissilePoint* last = &T->at[(head - 1u) % MISSILE_POINTS];
    /* smoke: lies over the picture, the oldest first, each puff its own way */
    uint32_t first = f->nidx;
    for (int i = have - 1; i >= 0; i--) {
        const MissilePoint* P = &T->at[(head - 1u - (uint32_t)i) % MISSILE_POINTS];
        const uint32_t age = (now - P->step) & 0xFFFFu, seed = P->step * 31u + (uint32_t)which * 977u + seat * 53u;
        if (age < 1u || age >= MISSILE_SMOKE) continue;
        const float x = (float)age / MISSILE_SMOKE, tone = 0.35f + 0.65f * aura_hash(seed), r = 0.30f + 1.35f * em_ease(x) * (0.7f + 0.6f * aura_hash(seed + 1u));
        float p[3], c[3];
        for (int k = 0; k < 3; k++) { p[k] = P->p[k] + 0.9f * x * (aura_hash(seed + 2u + (uint32_t)k) - 0.5f) + (k == 1 ? 0.55f * x : 0.0f); c[k] = grey[1][k] + tone * (grey[0][k] - grey[1][k]); }
        em_glow(&a, p, right, up, r, c, SEEN(p) * 0.70f * (1.0f - x) * fminf(1.0f, (float)age / 3.0f));
    }
    for (int i = have - 1; i >= 0; i--) {                   /* burning: over the picture too, so it stays orange before a bright sky */
        const MissilePoint* P = &T->at[(head - 1u - (uint32_t)i) % MISSILE_POINTS];
        const uint32_t age = (now - P->step) & 0xFFFFu, seed = P->step * 13u + (uint32_t)which * 71u;
        if (age >= 15u) continue;
        const float x = (float)age / 15.0f;
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = P->p[k] - 0.95f * P->go[k] + 0.5f * x * (aura_hash(seed + (uint32_t)k) - 0.5f);
        em_glow(&a, p, right, up, (0.50f + 0.45f * x) * (0.8f + 0.4f * aura_hash(seed + now)), x < 0.3f ? gold : flame, SEEN(p) * 0.85f * (1.0f - x));
    }
    if (f->nidx > first) aura_submit(f, transform, first, -1, 2);
    /* the fire behind it: white at the nozzle, gold, red, gone after a third of a second */
    first = f->nidx;
    for (int i = have - 1; i >= 0; i--) {
        const MissilePoint* P = &T->at[(head - 1u - (uint32_t)i) % MISSILE_POINTS];
        const uint32_t age = (now - P->step) & 0xFFFFu, seed = P->step * 17u + (uint32_t)which * 611u;
        if (age >= 17u) continue;
        const float x = (float)age / 17.0f, r = (0.55f + 0.50f * x) * (0.75f + 0.5f * aura_hash(seed + now));
        float p[3], c[3];
        for (int k = 0; k < 3; k++) { p[k] = P->p[k] - 0.95f * P->go[k] + 0.55f * x * (aura_hash(seed + (uint32_t)k) - 0.5f); c[k] = x < 0.15f ? white[k] : x < 0.45f ? gold[k] + (x - 0.15f) / 0.30f * (flame[k] - gold[k]) : flame[k] + (x - 0.45f) / 0.55f * (red[k] - flame[k]); }
        em_glow(&a, p, right, up, r, c, SEEN(p) * 0.34f * (1.0f - x));
        if (i + 1 < have && age < 15u) {                    /* one tongue from place to place */
            const MissilePoint* Q = &T->at[(head - 2u - (uint32_t)i) % MISSILE_POINTS];
            float q[3], b[3];
            for (int k = 0; k < 3; k++) { q[k] = Q->p[k] - 0.95f * Q->go[k]; b[k] = P->p[k] - 0.95f * P->go[k]; }
            em_ray(&a, b, q, eye, 0.30f * (1.0f - x), 0.26f * (1.0f - x), x < 0.2f ? white : gold, flame, SEEN(p) * 0.55f * (1.0f - x), SEEN(p) * 0.45f * (1.0f - x));
        }
    }
    const uint32_t gone = T->hit ? (now + 1u - T->hit) & 0xFFFFu : 0xFFFFu;
    if (gone < 34u) {                                       /* it goes off */
        const float x = (float)gone / 34.0f, b = 1.0f - x;
        em_glow(&a, last->p, right, up, 1.0f + 4.2f * em_ease(fminf(1.0f, 2.2f * x)), x < 0.2f ? white : flame, 0.95f * b * b);
        em_glow(&a, last->p, right, up, 0.6f + 2.4f * em_ease(fminf(1.0f, 2.0f * x)), gold, b);
        for (uint32_t i = 0; i < 30u; i++) {
            const float an = 6.2831853f * aura_hash(i + 7u), hi = 2.0f * aura_hash(i + 91u) - 0.6f, off = (0.5f + 4.0f * em_ease(x)) * (0.5f + 0.7f * aura_hash(i + 40u));
            const float d[3] = {cosf(an), hi, sinf(an)}, p0[3] = {last->p[0] + 0.55f * off * d[0], last->p[1] + 0.55f * off * d[1], last->p[2] + 0.55f * off * d[2]}, p1[3] = {last->p[0] + off * d[0], last->p[1] + off * d[1], last->p[2] + off * d[2]};
            em_ray(&a, p0, p1, eye, 0.04f, 0.20f * b, flame, gold, 0.0f, b);
        }
    }
    if (f->nidx > first) aura_submit(f, transform, first, -1, 0);
#undef SEEN
    if (!T->flies) return;
    /* the missile: white, a red nose, a yellow band, four fins; 0 = its middle, +z ahead */
    float z[3] = {last->go[0], last->go[1], last->go[2]}, x[3], y[3], M[12];
    rr_norm3(z);
    x[0] = z[2]; x[1] = 0; x[2] = -z[0];
    if (!(rr_len3(x) > 0.01f)) x[0] = 1;
    rr_norm3(x);
    y[0] = z[1] * x[2] - z[2] * x[1]; y[1] = z[2] * x[0] - z[0] * x[2]; y[2] = z[0] * x[1] - z[1] * x[0];
    /* tr_turned's long axis is y: it lies along z here */
    for (int r = 0; r < 3; r++) {
        const float* v = V + 4 * r;
        const float big = 1.75f;
        M[4 * r] = v[0] * x[0] + v[1] * x[1] + v[2] * x[2]; M[4 * r + 1] = v[0] * z[0] + v[1] * z[1] + v[2] * z[2]; M[4 * r + 2] = -(v[0] * y[0] + v[1] * y[1] + v[2] * y[2]);
        for (int c = 0; c < 3; c++) M[4 * r + c] *= big;
        M[4 * r + 3] = v[0] * last->p[0] + v[1] * last->p[1] + v[2] * last->p[2] + v[3];
    }
    {                                                       /* its rocket: the exhausts' own flame, large (gx_bike_fire.h: 0 = the nozzle, -z the way it burns) */
        float E[12];
        for (int r = 0; r < 3; r++) {
            const float* v = V + 4 * r;
            E[4 * r] = 2.6f * (v[0] * x[0] + v[1] * x[1] + v[2] * x[2]); E[4 * r + 1] = 2.6f * (v[0] * y[0] + v[1] * y[1] + v[2] * y[2]); E[4 * r + 2] = 2.6f * (v[0] * z[0] + v[1] * z[1] + v[2] * z[2]);
            E[4 * r + 3] = M[4 * r + 3] - 0.86f * (v[0] * z[0] + v[1] * z[1] + v[2] * z[2]);
        }
        bike_exhaust_show((const uint32_t*)E, now, seat + 3u * (uint32_t)which, 1.0f);
    }
    CrPrim p[4];
    int n = 0;
    uint32_t from;
    g_tr_np = g_tr_ni = 0;
    tr_turned(0, 0, 0.10f, -0.50f, 0.125f, -0.38f, 14); tr_turned(0, 0, 0.125f, -0.38f, 0.125f, 0.05f, 14); tr_turned(0, 0, 0.125f, 0.15f, 0.125f, 0.22f, 14);
    tr_part(&p[n++], 0, 0.92f, 0.92f, 0.95f, 0);
    from = g_tr_ni;
    tr_turned(0, 0, 0.125f, 0.22f, 0.085f, 0.40f, 14); tr_turned(0, 0, 0.085f, 0.40f, 0.0f, 0.54f, 14);
    tr_part(&p[n++], from, 0.92f, 0.07f, 0.05f, 0);
    from = g_tr_ni;
    tr_turned(0, 0, 0.13f, 0.05f, 0.13f, 0.15f, 14);
    tr_part(&p[n++], from, 1.0f, 0.78f, 0.08f, 0);
    from = g_tr_ni;
    for (int i = 0; i < 4; i++) {
        const float an = 0.7854f + 1.5708f * (float)i, c = cosf(an), s = sinf(an);
        for (int side = -1; side <= 1; side += 2) {
            const float o = 0.012f * (float)side, nx = -s * (float)side, nz = c * (float)side;
            const uint32_t v = tr_point(0.11f * c - o * s, -0.22f, 0.11f * s + o * c, nx, 0, nz);
            tr_point(0.30f * c - o * s, -0.42f, 0.30f * s + o * c, nx, 0, nz); tr_point(0.30f * c - o * s, -0.54f, 0.30f * s + o * c, nx, 0, nz); tr_point(0.11f * c - o * s, -0.48f, 0.11f * s + o * c, nx, 0, nz);
            tr_quad(v, v + 1, v + 2, v + 3);
        }
    }
    tr_part(&p[n++], from, 0.10f, 0.25f, 0.85f, 0);
    g_cr_light_of = seat;
    cr_emit(f, (const float (*)[3])g_tr_pos, (const float (*)[3])g_tr_nrm, (const float (*)[2])g_tr_uv, g_tr_idx, p, n, (const uint32_t*)M);
    g_cr_light_of = 8;
}
/* the sight on a rival: 0 = his heart; two brackets that turn, red */
static void missile_sight_show(const uint32_t* transform, uint32_t tick, int which) {
    static const float red[3] = {1.0f, 0.16f, 0.10f}, gold[3] = {1.0f, 0.80f, 0.25f};
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, 60);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float t = 0.05f * (float)tick * (which ? -1.0f : 1.0f), beat = 0.75f + 0.25f * sinf(0.25f * (float)tick);
    for (int q = 0; q < 4; q++) for (int i = 0; i < 6; i++) {                       /* four arcs */
        const float a0 = t + 1.5708f * (float)q + 0.17f * (float)i, a1 = a0 + 0.17f;
        const uint32_t v = f->nverts;
        for (int j = 0; j < 4; j++) { const float an = j == 1 || j == 2 ? a1 : a0, r = j < 2 ? 1.25f : 1.36f; float p[3]; for (int k = 0; k < 3; k++) p[k] = r * (cosf(an) * right[k] + sinf(an) * up[k]); aura_put(&a, p, red, beat); }
        aura_quad(&a, v);
    }
    for (int q = 0; q < 4; q++) {                                                   /* four marks that point in */
        const float an = -t + 0.7854f + 1.5708f * (float)q; float p0[3], p1[3];
        for (int k = 0; k < 3; k++) { const float d = cosf(an) * right[k] + sinf(an) * up[k]; p0[k] = 1.75f * d; p1[k] = 1.05f * d; }
        em_ray(&a, p0, p1, eye, 0.16f, 0.01f, gold, red, beat, beat);
    }
    aura_submit(f, transform, first, -1, 0);
}
