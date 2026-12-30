/* Silver's Psycho Smash (chaos_shadow.c), part of gx_render.c. 0 = his heart, the world's axes. No pictures: a thin bubble whose rim shines, streaks that run in
 * to him while he gathers, then the shock: the bubble goes out as far as the wave does, a ring along the road under it. */
enum { PSY_WAVE = 22 };                  /* as k_ps there */
#define PSY_NEAR 17.0f
#define PSY_FAR 46.0f
#define PSY_LEAST 0.35f
static const float k_psy_teal[3] = {0.16f, 0.95f, 0.86f}, k_psy_pale[3] = {0.78f, 1.0f, 0.97f}, k_psy_deep[3] = {0.05f, 0.45f, 0.75f};
static void psy_room(GxFrame* f, uint32_t quads) {
    if (f->nverts + 4 * quads > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + 4 * quads, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + 6 * quads, sizeof *f->idx);
}
/* a bubble: seen best where it turns away from the eye; bands of light run over it */
static void psy_bubble(AuraCtx* a, float r, const float eye[3], float t, const float rgb[3], float alpha, float thick) {
    enum { UP = 10, ROUND = 24 };
    static float p[UP + 1][ROUND + 1][4];
    for (int i = 0; i <= UP; i++)
        for (int j = 0; j <= ROUND; j++) {
            const float la = 3.1415927f * ((float)i / UP - 0.5f), lo = 6.2831853f * (float)(j % ROUND) / ROUND, n[3] = {cosf(la) * cosf(lo), sinf(la), cosf(la) * sinf(lo)};
            const float face = fabsf(n[0] * eye[0] + n[1] * eye[1] + n[2] * eye[2]), rim = powf(1.0f - face, thick);
            const float band = 0.75f + 0.25f * sinf(9.0f * la + 3.0f * lo + 0.35f * t);
            for (int k = 0; k < 3; k++) p[i][j][k] = r * n[k];
            p[i][j][3] = alpha * (0.04f + 0.96f * rim) * band;
        }
    for (int i = 0; i < UP; i++)
        for (int j = 0; j < ROUND; j++) {
            const uint32_t v = a->f->nverts;
            aura_put(a, p[i][j], rgb, p[i][j][3]); aura_put(a, p[i][j + 1], rgb, p[i][j + 1][3]);
            aura_put(a, p[i + 1][j + 1], rgb, p[i + 1][j + 1][3]); aura_put(a, p[i + 1][j], rgb, p[i + 1][j][3]);
            aura_quad(a, v);
        }
}
static void psycho_smash_show(const uint32_t* transform, uint32_t tick, uint32_t out, float power) {
    enum { GLOWS = 4, RAYS = 40, RING = 48, SHELL = 240 };
    static int off_test = -1;            /* SR_SMASHFX=0 (tests): his pose without the light */
    if (off_test < 0) { const char* e = getenv("SR_SMASHFX"); off_test = e && !atoi(e); }
    if (off_test) return;
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, GLOWS * EM_GLOW_SIDES + 2 * (RAYS + RING) + 2 * SHELL);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float c[3] = {0, 0.1f, 0}, t = (float)tick, full = power > 0.97f ? 1.0f : 0.0f;
    if (!out) {
        const float on = em_ease((t + 1.0f) / 14.0f), beat = 0.5f + 0.5f * sinf(0.45f * t), r = (0.75f + 0.45f * power) * on * (1.0f + (0.02f + 0.05f * full) * sinf(0.9f * t));
        psy_bubble(&a, r, eye, t, full > 0 ? k_psy_pale : k_psy_teal, (0.40f + 0.15f * power + 0.12f * full * beat) * on, 2.2f);
        em_glow(&a, c, right, up, 0.7f + 0.9f * power, k_psy_teal, (0.10f + 0.14f * power) * on);
        em_glow(&a, c, right, up, 0.25f + 0.25f * power, k_psy_pale, (0.12f + 0.18f * full * beat) * on);
        for (uint32_t k = 0; k < RAYS; k++) {  /* streaks that run in to him, more of them the longer he holds */
            if ((float)k > RAYS * power) break;
            const uint32_t turn = tick + k * 5u, seed = turn / 22u * 409u + k * 77u;
            const float x = 1.0f - (float)(turn % 22u) / 22.0f, h = 2.0f * aura_hash(seed + 3u) - 1.0f, l = sqrtf(1.0f - h * h), an = 6.2831853f * aura_hash(seed) + 1.4f * x;
            const float r0 = 0.35f + (1.6f + 1.8f * power) * x * x, r1 = r0 + 0.5f * x, d[3] = {l * cosf(an), h, l * sinf(an)}, e[3] = {l * cosf(an + 0.12f), h, l * sinf(an + 0.12f)};
            const float p[3] = {d[0] * r0, d[1] * r0, d[2] * r0}, q[3] = {e[0] * r1, e[1] * r1, e[2] * r1};
            em_ray(&a, p, q, eye, 0.035f, 0.008f, k_psy_pale, k_psy_teal, on * (1.0f - x) * 0.9f, 0.0f);
        }
    } else {
        const float reach = PSY_NEAR + (PSY_FAR - PSY_NEAR) * (power - PSY_LEAST) / (1.0f - PSY_LEAST), open = t < PSY_WAVE ? 1.0f - t / (float)PSY_WAVE : 0.0f;
        const float r = reach * (1.0f - open * open), off = 1.0f - em_ease((t - 6.0f) / 30.0f), core = 1.0f - em_ease(t / 12.0f);
        psy_bubble(&a, r + 0.02f * t, eye, t, k_psy_teal, 0.40f * off, 2.4f);
        psy_bubble(&a, 0.72f * r, eye, -t, k_psy_deep, 0.20f * off, 2.2f);
        em_glow(&a, c, right, up, 1.2f + 0.10f * r, k_psy_teal, 0.22f * off);
        em_glow(&a, c, right, up, 0.7f + 0.05f * r, k_psy_pale, 0.55f * core);
        for (int k = 0; k < RING; k++) {  /* the wave along the road: how far it goes is seen */
            const float wide = 0.4f + 0.05f * r;
            const uint32_t n = f->nverts;
            float v[4][3];
            for (int j = 0; j < 2; j++) {
                const float an = 6.2831853f * (float)(k + j) / RING;
                v[2 * j][0] = r * cosf(an); v[2 * j][2] = r * sinf(an);
                v[2 * j + 1][0] = (r - 3.0f * wide) * cosf(an); v[2 * j + 1][2] = (r - 3.0f * wide) * sinf(an);
                v[2 * j][1] = v[2 * j + 1][1] = -0.35f;
            }
            aura_put(&a, v[0], k_psy_pale, 0.90f * off); aura_put(&a, v[2], k_psy_pale, 0.90f * off); aura_put(&a, v[3], k_psy_teal, 0.0f); aura_put(&a, v[1], k_psy_teal, 0.0f);
            aura_quad(&a, n);
        }
        for (uint32_t k = 0; k < RAYS; k++) {
            const uint32_t seed = k * 409u + 77u;
            const float an = 6.2831853f * aura_hash(seed), h = 1.3f * aura_hash(seed + 3u) - 0.35f, l = sqrtf(fmaxf(0.0f, 1.0f - h * h)), d[3] = {l * cosf(an), h, l * sinf(an)};
            const float r0 = 0.5f + r * (0.35f + 0.60f * aura_hash(seed + 9u)), r1 = r0 + (0.8f + 3.0f * aura_hash(seed + 11u)) * off;
            const float p[3] = {d[0] * r0, d[1] * r0, d[2] * r0}, q[3] = {d[0] * r1, d[1] * r1, d[2] * r1};
            em_ray(&a, p, q, eye, 0.13f * off + 0.01f, 0.02f, k_psy_pale, k & 1u ? k_psy_teal : k_psy_deep, off, 0.1f);
        }
    }
    aura_submit(f, transform, first, -1, 0);
}
/* Silver's Teleport Dash: 0 = where he came out, +z back to where he went, `way` long. Streaks along the way that thin out behind him, a ring and a bubble at both ends. */
static void teleport_dash_show(const uint32_t* transform, uint32_t tick, float way) {
    enum { LINES = 46, RING = 28, SHELL = 240, SHOW = 26 };
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, 2 * EM_GLOW_SIDES + 2 * LINES + 2 * RING + 2 * SHELL);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float t = (float)tick, off = 1.0f - em_ease(t / SHOW), quick = 1.0f - em_ease(t / 12.0f);
    for (uint32_t k = 0; k < LINES; k++) {
        const uint32_t seed = k * 409u + 31u;
        const float an = 6.2831853f * aura_hash(seed), r = 0.15f + 0.75f * aura_hash(seed + 3u), z0 = way * aura_hash(seed + 7u), l = (2.0f + 7.0f * aura_hash(seed + 9u)) * (0.35f + 0.65f * off);
        const float z1 = fminf(way, z0 + l), wide = (0.03f + 0.045f * aura_hash(seed + 13u)) * (0.3f + 0.7f * off), c = cosf(an), d = sinf(an);
        const float* rgb = k & 1u ? k_psy_teal : k_psy_deep;
        const uint32_t n = f->nverts;    /* flat to the way's middle: from behind him a ribbon made to face the eye would be seen edge-on */
        const float v[4][3] = {{r * c + wide * d, r * d - wide * c, z0}, {r * c - wide * d, r * d + wide * c, z0}, {r * c - wide * d, r * d + wide * c, z1}, {r * c + wide * d, r * d - wide * c, z1}};
        aura_put(&a, v[0], k_psy_pale, 0.95f * off); aura_put(&a, v[1], k_psy_pale, 0.95f * off); aura_put(&a, v[2], rgb, 0.10f * off); aura_put(&a, v[3], rgb, 0.10f * off);
        aura_quad(&a, n);
    }
    for (int e = 0; e < 2; e++) {
        const float z = e ? way : 0.0f, r = 0.5f + 1.7f * em_ease(t / 14.0f), c[3] = {0, 0, z};
        em_glow(&a, c, right, up, 1.1f, k_psy_teal, 0.50f * quick);
        for (int k = 0; k < RING; k++) {
            const uint32_t n = f->nverts;
            float v[4][3];
            for (int j = 0; j < 2; j++) {
                const float an = 6.2831853f * (float)(k + j) / RING;
                for (int i = 0; i < 2; i++) { const float w = i ? 0.80f * r : r; v[2 * j + i][0] = w * cosf(an); v[2 * j + i][1] = w * sinf(an); v[2 * j + i][2] = z; }
            }
            aura_put(&a, v[0], k_psy_pale, 0.80f * off); aura_put(&a, v[2], k_psy_pale, 0.80f * off); aura_put(&a, v[3], k_psy_teal, 0.0f); aura_put(&a, v[1], k_psy_teal, 0.0f);
            aura_quad(&a, n);
        }
    }
    psy_bubble(&a, 0.8f + 0.5f * em_ease(t / 14.0f), eye, t, k_psy_teal, 0.45f * quick, 2.2f);
    aura_submit(f, transform, first, -1, 0);
}
/* Chaos Control, where he was: a green flash, a ring that opens along the road, a pillar of light and sparks that rise out of it (chaos_gone_send: in every player's view). */
static void chaos_gone_show(const uint32_t* transform, uint32_t tick, uint32_t swap /* items.c: blue and gold */) {
    enum { SPARKS = 44, RING = 40, SIDES = 14, SHOW = 46 };
    static const float tone[2][3][3] = {{{0.88f, 1.0f, 0.92f}, {0.20f, 1.0f, 0.42f}, {0.02f, 0.62f, 0.22f}}, {{1.0f, 0.90f, 0.45f}, {0.38f, 0.48f, 1.0f}, {0.12f, 0.16f, 0.85f}}};
    const float *white = tone[swap][0], *green = tone[swap][1], *deep = tone[swap][2];
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, 3 * EM_GLOW_SIDES + 2 * SPARKS + 2 * RING + 2 * SIDES);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float t = (float)tick, off = 1.0f - em_ease(t / SHOW), flash = 1.0f - em_ease(t / 16.0f), open = 1.0f - t / SHOW, c[3] = {0, 0, 0};
    em_glow(&a, c, right, up, 2.2f + 3.2f * em_ease(t / 9.0f), green, 0.80f * flash);
    em_glow(&a, c, right, up, 1.0f + 1.2f * em_ease(t / 9.0f), white, 0.95f * flash);
    em_glow(&a, c, right, up, 1.5f, green, 0.45f * off);
    for (int k = 0; k < SIDES; k++) {                /* the pillar: closed below, gone at the top, thinner and thinner */
        const uint32_t n = f->nverts;
        const float r = 0.85f * off + 0.05f, high = 2.0f + 6.0f * em_ease(t / 14.0f);
        float v[4][3];
        for (int j = 0; j < 2; j++) {
            const float an = 6.2831853f * (float)(k + j) / SIDES;
            for (int i = 0; i < 2; i++) { v[2 * j + i][0] = r * cosf(an); v[2 * j + i][1] = i ? high : -0.75f; v[2 * j + i][2] = r * sinf(an); }
        }
        aura_put(&a, v[0], green, 0.38f * off); aura_put(&a, v[2], green, 0.38f * off); aura_put(&a, v[3], deep, 0.0f); aura_put(&a, v[1], deep, 0.0f);
        aura_quad(&a, n);
    }
    for (int k = 0; k < RING; k++) {
        const uint32_t n = f->nverts;
        const float r = 0.5f + 5.5f * (1.0f - open * open * open);
        float v[4][3];
        for (int j = 0; j < 2; j++) {
            const float an = 6.2831853f * (float)(k + j) / RING;
            for (int i = 0; i < 2; i++) { const float w = i ? 0.72f * r : r; v[2 * j + i][0] = w * cosf(an); v[2 * j + i][1] = -0.68f; v[2 * j + i][2] = w * sinf(an); }
        }
        aura_put(&a, v[0], white, 0.75f * off); aura_put(&a, v[2], white, 0.75f * off); aura_put(&a, v[3], green, 0.0f); aura_put(&a, v[1], green, 0.0f);
        aura_quad(&a, n);
    }
    for (uint32_t k = 0; k < SPARKS; k++) {
        const uint32_t seed = k * 409u + 151u;
        const float an = 6.2831853f * aura_hash(seed), r = 0.25f + 1.5f * aura_hash(seed + 3u) * (0.4f + 0.6f * em_ease(t / 20.0f)), y = -0.6f + (1.0f + 5.0f * aura_hash(seed + 7u)) * em_ease(t / (18.0f + 26.0f * aura_hash(seed + 9u)));
        const float p[3] = {r * cosf(an), y, r * sinf(an)}, q[3] = {p[0], y - 0.25f - 0.6f * off, p[2]};
        em_ray(&a, p, q, eye, 0.045f, 0.01f, white, green, off, 0.1f);
    }
    aura_submit(f, transform, first, -1, 0);
}
