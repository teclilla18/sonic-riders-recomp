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
