/* An added bike's fire (bike_gear.c; user, 2026-12-29), part of gx_render.c: flames out of the exhausts in a boost, and one trail of fire on
 * the road where the rear tyre ran in a boost or a drift. word: bits 0-15 the step, 19 set, 20 the trail (else an exhaust), 21-23 whose, 24-31 how strong. */
#include "bike_gear.h"
static AuraCtx bf_open(uint32_t quads, uint32_t* first) {
    GxFrame* f = frame();
    if (f->nverts + 4 * quads > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + 4 * quads, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + 6 * quads, sizeof *f->idx);
    *first = f->nidx;
    return (AuraCtx){{0}, {1, 1, 1}, 1, f};
}
static const float bf_white[3] = {1.0f, 0.93f, 0.70f}, bf_yellow[3] = {1.0f, 0.68f, 0.16f}, bf_orange[3] = {1.0f, 0.36f, 0.05f}, bf_red[3] = {0.85f, 0.10f, 0.02f}, bf_blue[3] = {0.35f, 0.55f, 1.0f};

/* the pipe's end at 0, the flame along -z */
static void bike_exhaust_show(const uint32_t* transform, uint32_t tick, uint32_t seat, float k) {
    enum { GLOWS = 7, SPARKS = 6 };
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int a = 0; a < 3; a++) { right[a] = m[a]; up[a] = m[4 + a]; eye[a] = m[8 + a]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    uint32_t first;
    AuraCtx a = bf_open(GLOWS * EM_GLOW_SIDES + 2 * (4 + SPARKS), &first);
    const uint32_t s = tick * 31u + seat * 977u + (m[3] > 0 ? 7u : 0u);
    const float t = (float)tick, len = k * (1.05f + 0.28f * aura_hash(s) + 0.10f * sinf(t * 0.9f + (float)seat));
    const float o[3] = {0, 0, 0.02f}, e1[3] = {0, 0.05f * len, -1.25f * len}, e2[3] = {0.015f * sinf(t * 1.3f), 0.03f * len, -0.85f * len}, e3[3] = {0, 0, -0.42f * len};
    {   /* its body over the picture, so it stays orange before a bright road */
        AuraCtx b = bf_open(8, &first);
        em_ray(&b, o, e1, eye, 0.120f * k, 0.015f, bf_orange, bf_red, 0.70f * k, 0.0f);
        aura_submit(b.f, transform, first, -1, 2);
        a = bf_open(GLOWS * EM_GLOW_SIDES + 2 * (4 + SPARKS), &first);
    }
    em_ray(&a, o, e1, eye, 0.150f * k, 0.020f, bf_orange, bf_red, 0.80f * k, 0.0f);
    em_ray(&a, o, e2, eye, 0.095f * k, 0.012f, bf_yellow, bf_orange, 0.90f * k, 0.05f);
    em_ray(&a, o, e3, eye, 0.055f * k, 0.008f, bf_white, bf_yellow, 1.0f * k, 0.2f);
    em_ray(&a, o, (const float[3]){0, 0, -0.16f * k}, eye, 0.055f * k, 0.02f, bf_blue, bf_blue, 0.55f * k, 0.0f);
    for (int i = 0; i < GLOWS; i++) {  /* round as well when it points at the camera */
        const float u = (float)i / (GLOWS - 1), c[3] = {0, 0.05f * len * u, -1.05f * len * u}, r = (0.165f + 0.07f * sinf(3.1416f * u) - 0.06f * u) * k * (0.85f + 0.3f * aura_hash(s + 11u * (uint32_t)i));
        em_glow(&a, c, right, up, r, u < 0.25f ? bf_yellow : u < 0.65f ? bf_orange : bf_red, (0.50f - 0.36f * u) * k);
    }
    for (int i = 0; i < SPARKS; i++) {
        const uint32_t life = tick + (uint32_t)i * 5u, n = life / 18u * 131u + (uint32_t)i * 17u + seat;
        const float u = (float)(life % 18u) / 18.0f, z = -len * (0.5f + 2.0f * u), x = (aura_hash(n) - 0.5f) * 0.5f * u, y = (aura_hash(n + 3u) - 0.35f) * 0.5f * u;
        em_ray(&a, (const float[3]){x, y, z}, (const float[3]){x * 1.15f, y * 1.15f, z - 0.09f}, eye, 0.012f, 0.004f, bf_white, bf_orange, k * (1.0f - u), 0.0f);
    }
    aura_submit(a.f, transform, first, -1, 0);
}

/* The Cyclone's jet: a solid flame in three skins round one axis (user, 2026-12-30: the flat one "looks 2D"), so it has a front and a back from any side.
 * The nozzle at 0, the flame along -z. Each skin's rim swells and tears by a noise that streams backwards; brightest where one looks through most of it. */
static void jet_flame_show(const uint32_t* transform, uint32_t tick, uint32_t seat, float k) {
    enum { RINGS = 14, SIDES = 16, SKINS = 3, SPARKS = 8, GLOWS = 3 };
    static const struct { float wide, len, tear, al; const float *root, *tip; } skin[SKINS] = {
        {0.185f, 0.92f, 0.62f, 0.34f, bf_orange, bf_red}, {0.130f, 0.70f, 0.42f, 0.50f, bf_yellow, bf_orange}, {0.075f, 0.44f, 0.22f, 0.85f, bf_white, bf_yellow}};
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int a = 0; a < 3; a++) { right[a] = m[a]; up[a] = m[4 + a]; }
    {   /* where the camera is, in the flame's own space (the view's origin seen from the nozzle) */
        const float size = m[0] * m[0] + m[4] * m[4] + m[8] * m[8];
        for (int a = 0; a < 3; a++) eye[a] = -(m[a] * m[3] + m[4 + a] * m[7] + m[8 + a] * m[11]) / (size > 1e-6f ? size : 1.0f);
    }
    rr_norm3(right); rr_norm3(up);
    uint32_t first;
    const float t = (float)tick, long_ = 0.35f + 0.65f * k, beat = 1.0f + 0.07f * sinf(t * 0.83f + (float)seat) + 0.05f * sinf(t * 1.71f);
    for (int pass = 0; pass < 2; pass++) {  /* its body over the picture first, so it keeps its colour before a bright sky, then its light */
        AuraCtx a = bf_open(SKINS * RINGS * SIDES + GLOWS * EM_GLOW_SIDES + SPARKS, &first);
        for (int q = 0; q < (pass ? SKINS : 2); q++) {
            const float len = skin[q].len * long_ * beat, wide = skin[q].wide * (0.55f + 0.45f * k);
            float v[2][SIDES + 1][3], al[2][SIDES + 1];
            for (int i = 0; i <= RINGS; i++) {
                const float u = (float)i / RINGS, r0 = wide * (0.62f + 1.5f * u) * powf(1.0f - u, 0.85f) * 1.25f;
                const int now = i & 1;
                for (int j = 0; j <= SIDES; j++) {
                    const float w = 6.2831853f * (float)(j % SIDES) / SIDES, cx = cosf(w), cy = sinf(w);
                    const float tear = ca_flame(cx * 1.6f + (float)(q * 7), u * 3.2f - t * 0.16f * (1.0f + 0.2f * (float)q), cy * 1.6f + (float)seat) - 0.5f;
                    const float r = r0 * (1.0f + 1.5f * skin[q].tear * u * tear), z = -len * u * (1.0f + 0.55f * skin[q].tear * u * tear);
                    v[now][j][0] = cx * r; v[now][j][1] = cy * r; v[now][j][2] = z;
                    const float to[3] = {eye[0] - v[now][j][0], eye[1] - v[now][j][1], eye[2] - z}, d = rr_len3(to);
                    const float face = d > 1e-4f ? fabsf((cx * to[0] + cy * to[1] + 0.25f * to[2]) / d) : 0.0f;   /* its rim fades: a body of gas, not a cup */
                    al[now][j] = skin[q].al * k * (0.18f + 0.82f * face) * (1.0f - u * u) * (0.75f + 0.5f * (tear + 0.5f)) * (pass ? 0.62f : 0.75f) * fmaxf(0.0f, fminf(1.0f, (d - 0.5f) / 1.3f));   /* gone before it covers the road from right behind */
                }
                if (!i) continue;
                float c0[3], c1[3];
                const float u0 = (float)(i - 1) / RINGS;
                for (int n = 0; n < 3; n++) { c0[n] = skin[q].root[n] + (skin[q].tip[n] - skin[q].root[n]) * u0; c1[n] = skin[q].root[n] + (skin[q].tip[n] - skin[q].root[n]) * u; }
                for (int j = 0; j < SIDES; j++) {
                    const uint32_t at = a.f->nverts;
                    aura_put(&a, v[!now][j], c0, al[!now][j]); aura_put(&a, v[!now][j + 1], c0, al[!now][j + 1]);
                    aura_put(&a, v[now][j + 1], c1, al[now][j + 1]); aura_put(&a, v[now][j], c1, al[now][j]);
                    aura_quad(&a, at);
                }
            }
        }
        if (pass) {
            for (int i = 0; i < GLOWS; i++) { const float c[3] = {0, 0, -0.22f * (float)i * long_}; em_glow(&a, c, right, up, (0.30f - 0.05f * (float)i) * (0.6f + 0.4f * k), i ? bf_orange : bf_yellow, 0.34f * k); }
            for (int i = 0; i < SPARKS; i++) {
                const uint32_t life = tick + (uint32_t)i * 5u, n = life / 20u * 131u + (uint32_t)i * 17u + seat;
                const float u = (float)(life % 20u) / 20.0f, z = -long_ * (0.6f + 2.0f * u), x = (aura_hash(n) - 0.5f) * 0.6f * u, y = (aura_hash(n + 3u) - 0.4f) * 0.6f * u;
                float to[3] = {eye[0] - x, eye[1] - y, eye[2] - z};
                rr_norm3(to);
                em_ray(&a, (const float[3]){x, y, z}, (const float[3]){x * 1.15f, y * 1.15f, z - 0.09f}, to, 0.012f, 0.004f, bf_white, bf_orange, k * (1.0f - u), 0.0f);
            }
        }
        aura_submit(a.f, transform, first, -1, pass ? 0 : 2);
    }
}
/* transform = the view: the points are places on the track. Twice over the same line: the scorched road and the flames' bodies laid over the
 * picture (added to a bright road they turned into a pale beam), then the light in them added to it. */
static void bike_trail_pass(const uint32_t* transform, uint32_t tick, uint32_t seat, int light) {
    enum { DENSE = 9, SPARSE = 3, FRESH = 14 };  /* flames a point: the player sees mostly the stretch right behind the tyre */
    static const float scorch[3] = {0.07f, 0.02f, 0.01f}, deep[3] = {0.95f, 0.26f, 0.03f}, tip[3] = {0.62f, 0.07f, 0.02f};
    const BikeTrail* T = bike_trail((int)seat);
    float m[12], eye[3];
    memcpy(m, transform, sizeof m);
    for (int a = 0; a < 3; a++) eye[a] = m[8 + a];
    rr_norm3(eye);
    uint32_t first;
    AuraCtx a = bf_open(BIKE_TRAIL_STEPS * (4 + 2 * SPARSE) + FRESH * 2 * DENSE, &first);
    const uint32_t head = T->head;
    const float clock = (float)tick;
    for (uint32_t i = 0; i + 1 < BIKE_TRAIL_POINTS && i < BIKE_TRAIL_STEPS; i++) {
        const BikeTrailPoint *n = &T->at[(head - 1u - i) % BIKE_TRAIL_POINTS], *o = &T->at[(head - 2u - i) % BIKE_TRAIL_POINTS];
        const float age0 = (float)(uint16_t)(tick - n->step), age1 = (float)(uint16_t)(tick - o->step);
        if (!o->step || (age1 >= BIKE_TRAIL_STEPS && age1 < 30000.0f)) break;  /* older ones are older still; above that: ahead of this picture */
        if (n->first || age0 >= BIKE_TRAIL_STEPS || age1 >= BIKE_TRAIL_STEPS) continue;  /* a new stretch begins at n */
        float d[3], side[3], len2 = 0;
        for (int k = 0; k < 3; k++) { d[k] = n->p[k] - o->p[k]; len2 += d[k] * d[k]; }
        if (len2 < 1e-6f || len2 > 36.0f) continue;                      /* put somewhere else */
        side[0] = d[1] * n->up[2] - d[2] * n->up[1]; side[1] = d[2] * n->up[0] - d[0] * n->up[2]; side[2] = d[0] * n->up[1] - d[1] * n->up[0];
        rr_norm3(side);
        const float u0 = age0 / BIKE_TRAIL_STEPS, u1 = age1 / BIKE_TRAIL_STEPS, on0 = n->k * (1.0f - em_ease(u0)), on1 = o->k * (1.0f - em_ease(u1));
        /* the road: scorched a little wider than the tyre, and in it the line that burns, from the tyre itself */
        for (int layer = light; layer < 2; layer++) {
            float c0[3], c1[3];
            const float w0 = layer ? (light ? 0.07f : 0.135f) : 0.26f + 0.05f * u0, w1 = layer ? (light ? 0.07f : 0.135f) : 0.26f + 0.05f * u1, lift = 0.025f + 0.006f * (float)(layer + light);
            const float a0 = (light ? 0.50f * on0 : layer ? 0.95f : 0.80f) * on0, a1 = (light ? 0.50f * on1 : layer ? 0.95f : 0.80f) * on1;
            if (!layer) { memcpy(c0, scorch, sizeof c0); memcpy(c1, scorch, sizeof c1); }
            else if (light) { aura_mix(c0, bf_yellow, bf_red, ca_sat(2.5f * u0)); aura_mix(c1, bf_yellow, bf_red, ca_sat(2.5f * u1)); }
            else { aura_mix(c0, bf_orange, tip, u0); aura_mix(c1, bf_orange, tip, u1); }
            for (int half = 0; half < 2; half++) {
                const float s = half ? -1.0f : 1.0f;
                float p0[3], p1[3], q0[3], q1[3];
                for (int k = 0; k < 3; k++) {
                    p0[k] = n->p[k] + lift * n->up[k]; p1[k] = o->p[k] + lift * o->up[k];
                    q0[k] = p0[k] + s * w0 * side[k]; q1[k] = p1[k] + s * w1 * side[k];
                }
                const uint32_t v = a.f->nverts;
                aura_put(&a, p0, c0, a0); aura_put(&a, p1, c1, a1); aura_put(&a, q1, c1, 0.0f); aura_put(&a, q0, c0, 0.0f);
                aura_quad(&a, v);
            }
        }
        const int flames = i < FRESH ? DENSE : SPARSE;
        for (int j = 0; j < flames; j++) {  /* flames that stand on it, uneven, each with its own beat */
            const uint32_t seed = n->step * 61u + (uint32_t)j * 7919u;
            const float at = ((float)j + aura_hash(seed)) / (float)flames, u = u0 + (u1 - u0) * at, on = on0 + (on1 - on0) * at, tall = aura_hash(seed + 1u), ph = 6.2832f * aura_hash(seed + 2u);
            const float beat = 0.66f + 0.34f * sinf(clock * (0.34f + 0.26f * tall) + ph);
            const float h = (0.24f + 0.62f * tall * (1.0f - 0.55f * u)) * beat * (0.30f + 0.70f * on) * (light ? 0.50f : 1.0f);
            if (on < 0.03f || (light && tall < 0.30f)) continue;         /* only the taller ones are bright inside */
            const float off = (aura_hash(seed + 3u) - 0.5f) * 0.34f, sway = sinf(clock * 0.19f + ph) * 0.16f, back = -0.25f;  /* the wind lays them back a little */
            float p[3], q[3];
            for (int k = 0; k < 3; k++) {
                p[k] = n->p[k] + (o->p[k] - n->p[k]) * at + off * side[k];
                q[k] = p[k] + h * (n->up[k] + sway * side[k] + back * d[k] / sqrtf(len2));
            }
            const float w = (light ? 0.040f : 0.080f) + 0.075f * tall * (light ? 0.5f : 1.0f);
            em_ray(&a, p, q, eye, w, 0.008f, light ? bf_yellow : deep, light ? bf_orange : tip, (light ? 0.50f : 0.88f) * on, light ? 0.0f : 0.12f * on);
        }
    }
    if (a.f->nidx > first) aura_submit(a.f, transform, first, -1, light ? 0 : 2);
}
static void bike_trail_show(const uint32_t* transform, uint32_t tick, uint32_t seat) {
    bike_trail_pass(transform, tick, seat, 0);
    bike_trail_pass(transform, tick, seat, 1);
}
