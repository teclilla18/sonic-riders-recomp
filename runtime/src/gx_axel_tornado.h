/* Blaze's Axel Tornado (chaos_shadow.c), part of gx_render.c. 0 = her heart, the world's axes: ribbons of flame that climb round her, wider the higher, a ring of fire at her
 * feet and sparks thrown outwards. No pictures: painted by its points. */
static void axel_tornado_show(const uint32_t* transform, uint32_t tick, float left) {
    enum { RIBBONS = 5, SLICES = 22, RING = 36, SPARKS = 40 };
    static const float white[3] = {1.0f, 0.95f, 0.70f}, gold[3] = {1.0f, 0.66f, 0.14f}, flame[3] = {1.0f, 0.34f, 0.05f}, red[3] = {0.75f, 0.06f, 0.04f};
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, 2 * EM_GLOW_SIDES + 2 * (RIBBONS * SLICES * 2 + RING + SPARKS));
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float t = (float)tick, on = em_ease((t + 1.0f) / 12.0f) * em_ease(left / 0.14f), c[3] = {0, 0.15f, 0};
    em_glow(&a, c, right, up, 1.7f, flame, 0.26f * on);
    for (int r = 0; r < RIBBONS; r++)
        for (int layer = 0; layer < 2; layer++) {        /* a broad red one, a thin bright one in it */
            const float turn = 0.36f * t + 6.2831853f * (float)r / RIBBONS + 0.25f * (float)layer, wide = (layer ? 0.16f : 0.36f) * (0.85f + 0.25f * sinf(0.5f * t + 2.1f * (float)r));
            for (int i = 0; i < SLICES; i++) {
                const uint32_t n = f->nverts;
                float v[4][3], al[2];
                for (int j = 0; j < 2; j++) {
                    const float h = (float)(i + j) / SLICES, an = turn + 5.2f * h, y = -0.72f + 2.35f * h, rad = (0.55f + 0.95f * h * h + 0.07f * sinf(0.7f * t + 9.0f * h + (float)r)) * on, w = wide * (1.0f - 0.55f * h);
                    v[2 * j][0] = v[2 * j + 1][0] = rad * cosf(an); v[2 * j][2] = v[2 * j + 1][2] = rad * sinf(an);
                    v[2 * j][1] = y + w; v[2 * j + 1][1] = y - w;
                    al[j] = (layer ? 0.70f : 0.42f) * on * sinf(3.1415927f * fminf(1.0f, 0.12f + h));
                }
                const float *hi = layer ? gold : red, *lo = layer ? white : flame;
                aura_put(&a, v[0], hi, 0.25f * al[0]); aura_put(&a, v[2], hi, 0.25f * al[1]); aura_put(&a, v[3], lo, al[1]); aura_put(&a, v[1], lo, al[0]);
                aura_quad(&a, n);
            }
        }
    for (int k = 0; k < RING; k++) {
        const uint32_t n = f->nverts;
        float v[4][3];
        for (int j = 0; j < 2; j++) {
            const float an = 6.2831853f * (float)((k + j) % RING) / RING, r = (1.55f + 0.16f * sinf(5.0f * an + 0.9f * t)) * on;
            for (int i = 0; i < 2; i++) { const float w = i ? 0.55f * r : r; v[2 * j + i][0] = w * cosf(an); v[2 * j + i][1] = -0.72f; v[2 * j + i][2] = w * sinf(an); }
        }
        aura_put(&a, v[0], flame, 0.60f * on); aura_put(&a, v[2], flame, 0.60f * on); aura_put(&a, v[3], gold, 0.0f); aura_put(&a, v[1], gold, 0.0f);
        aura_quad(&a, n);
    }
    for (uint32_t k = 0; k < SPARKS; k++) {
        const uint32_t life = 16u + k % 9u, turn = tick + k * 7u, seed = turn / life * 409u + k * 77u;
        const float x = (float)(turn % life) / (float)life, an = 6.2831853f * aura_hash(seed) + 1.6f * x, r0 = 0.8f + 2.0f * x, y = -0.5f + 1.7f * aura_hash(seed + 5u) + 0.7f * x;
        const float p[3] = {r0 * cosf(an), y, r0 * sinf(an)}, q[3] = {(r0 - 0.3f) * cosf(an - 0.16f), y - 0.08f, (r0 - 0.3f) * sinf(an - 0.16f)};
        em_ray(&a, p, q, eye, 0.045f, 0.01f, white, flame, on * (1.0f - x), 0.0f);
    }
    aura_submit(f, transform, first, -1, 0);
}
/* The fire she leaves along her weaving line (0 = the line's first place, the world's axes): it stands where the whirl has been and burns out from there; `run` = how
 * far along it the whirl is, 1 = it is through (she finishes her spin herself). */
const float (*axel_trail(unsigned seat, int* n))[3];
static void axel_trail_show(const uint32_t* transform, uint32_t tick, float run, unsigned seat) {
    enum { MOST = 96, TONGUES = 5, FINE = 3 };
    static const float white[3] = {1.0f, 0.95f, 0.70f}, gold[3] = {1.0f, 0.66f, 0.14f}, flame[3] = {1.0f, 0.34f, 0.05f}, red[3] = {0.75f, 0.06f, 0.04f};
    int n;
    const float (*w)[3] = axel_trail(seat, &n);
    if (!w || n < 2) return;
    if (n > MOST) n = MOST;
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; }
    right[2] *= AURA_FWD; up[2] *= AURA_FWD; eye[2] *= AURA_FWD;  /* aura_put turns z */
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, n * FINE * (2 * TONGUES + 2) + 4);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float front = run * (float)(n - 1), t = (float)tick, go = 26.0f;  /* k_ax.go */
#define LINE_AT(x, o) do { const float x_ = fminf((x), (float)(n - 1)); const int i_ = (int)x_ < n - 1 ? (int)x_ : n - 2; for (int q_ = 0; q_ < 3; q_++) \
        (o)[q_] = (w[i_][q_] + (x_ - (float)i_) * (w[i_ + 1][q_] - w[i_][q_]) - w[0][q_]) * (q_ == 2 ? AURA_FWD : 1.0f); } while (0)
    for (int i = 0; i < (n - 1) * FINE; i++) {
        const float x0 = (float)i / FINE, x1 = (float)(i + 1) / FINE;
        if (x0 >= front) break;
        const float age = t - go * x0 / (float)(n - 1), live = em_ease((age + 1.0f) / 4.0f) * (1.0f - em_ease((age - 22.0f) / 50.0f));
        if (live <= 0.01f) continue;
        float p[2][3], side[3];
        LINE_AT(x0, p[0]); LINE_AT(x1, p[1]);
        const float dx = p[1][0] - p[0][0], dz = p[1][2] - p[0][2], l = sqrtf(dx * dx + dz * dz);
        side[0] = l > 0.001f ? dz / l : 1.0f; side[1] = 0; side[2] = l > 0.001f ? -dx / l : 0.0f;
        for (int k = 0; k < TONGUES; k++) {                    /* tongues of flame that face whoever looks: each rises, thins out and starts again */
            const uint32_t seed = (uint32_t)i * 11u + (uint32_t)k * 37u;
            const float cycle = 13.0f + 9.0f * aura_hash(seed), x = fmodf(t + 40.0f * aura_hash(seed + 3u), cycle) / cycle, big = (0.55f + 0.45f * live) * (0.7f + 0.6f * aura_hash(seed + 5u));
            const float off = 2.6f * (aura_hash(seed + 9u) - 0.5f), along = aura_hash(seed + 13u), y = 0.1f + 1.7f * x * big, sway = 0.5f * sinf(0.3f * t + (float)seed);
            float b[3], q[3];
            for (int c = 0; c < 3; c++) b[c] = p[0][c] + along * (p[1][c] - p[0][c]) + off * side[c];
            for (int c = 0; c < 3; c++) q[c] = b[c] + sway * side[c];
            b[1] += y; q[1] += y + 2.4f * big * (1.0f - 0.45f * x);
            em_ray(&a, b, q, eye, 0.62f * big * (1.0f - 0.5f * x), 0.06f, x < 0.35f ? gold : flame, red, 0.75f * live * (1.0f - x), 0.0f);
            if (k < 2) em_ray(&a, b, (const float[3]){0.5f * (b[0] + q[0]), 0.5f * (b[1] + q[1]), 0.5f * (b[2] + q[2])}, eye, 0.26f * big, 0.03f, white, gold, 0.8f * live * (1.0f - x), 0.0f);
        }
        for (int k = 0; k < 2; k++) {                          /* the glowing road under them */
            const uint32_t v = f->nverts;
            const float wide = k ? 2.3f : -2.3f;
            float q[4][3];
            for (int j = 0; j < 2; j++) for (int c = 0; c < 3; c++) { q[2 * j][c] = p[j][c] + (c == 1 ? 0.22f : 0.0f); q[2 * j + 1][c] = q[2 * j][c] + wide * side[c]; }
            aura_put(&a, q[0], k ? white : gold, 0.50f * live); aura_put(&a, q[2], k ? white : gold, 0.50f * live); aura_put(&a, q[3], flame, 0.0f); aura_put(&a, q[1], flame, 0.0f);
            aura_quad(&a, v);
        }
    }
    aura_submit(f, transform, first, -1, 0);
    if (run < 0.999f) {                                        /* the whirl itself, larger while it runs */
        float at[3], o[12];
        LINE_AT(front, at);
        at[2] *= AURA_FWD;
        memcpy(o, m, sizeof o);
        for (int r = 0; r < 3; r++) {
            o[4 * r + 3] += m[4 * r] * at[0] + m[4 * r + 1] * (at[1] + 1.75f) + m[4 * r + 2] * at[2];
            for (int c = 0; c < 3; c++) o[4 * r + c] *= 2.4f;
        }
        uint32_t send[12];
        memcpy(send, o, sizeof send);
        axel_tornado_show(send, tick + 12u, 1.0f);
    }
#undef LINE_AT
}
