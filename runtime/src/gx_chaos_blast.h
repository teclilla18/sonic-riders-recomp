/* Running Gear Shadow's Chaos Blast (chaos_shadow.c), part of gx_render.c. The pieces are the original effect's own (chaos/blast.rrblast,
 * tools/super_flight/chaos_blast.py): its red sphere and lightning while he gathers himself, then the fiery sphere that goes out from
 * him. 0 = his heart; the world's axes. Without the file only the glows and rays are drawn. */
enum { BLAST_PICTURES = 6, BLAST_PIECES = 6, BLAST_BREAKS = 112, BLAST_WAVE = 30 };
#define BLAST_REACH 55.0f
#define BLAST_BIG 1.6f  /* what he gathers round him */  /* as BLAST_AT, k_cc.wave and k_cc.blast there */
static struct { int tried, n, tex[BLAST_PICTURES], pic[BLAST_PIECES]; uint32_t nv[BLAST_PIECES]; float* v[BLAST_PIECES]; } g_blast_fx;
static void blast_load(void) {
    if (g_blast_fx.tried) return;
    g_blast_fx.tried = 1;
    FILE* f = fopen("chaos/blast.rrblast", "rb");
    char magic[4];
    uint32_t n = 0;
    int ok = f && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RRB1", 4) && fread(&n, 4, 1, f) == 1 && n == BLAST_PICTURES;
    for (int i = 0; ok && i < BLAST_PICTURES; i++) {
        uint8_t* px = malloc(64 * 64 * 4);
        ok = px && fread(px, 64 * 64 * 4, 1, f) == 1 && (g_blast_fx.tex[i] = gx_texture_from_rgba(64, 64, px)) >= 0;
        if (!ok) free(px);
    }
    ok = ok && fread(&n, 4, 1, f) == 1 && n == BLAST_PIECES;
    for (int i = 0; ok && i < BLAST_PIECES; i++) {
        uint32_t h[2];
        ok = fread(h, 8, 1, f) == 1 && h[0] < BLAST_PICTURES && h[1] && h[1] < 6000u && h[1] % 3u == 0 && (g_blast_fx.v[i] = malloc(24 * h[1])) != NULL &&
             fread(g_blast_fx.v[i], 24, h[1], f) == h[1];
        if (ok) { g_blast_fx.pic[i] = (int)h[0]; g_blast_fx.nv[i] = h[1]; }
    }
    if (f) fclose(f);
    g_blast_fx.n = ok ? BLAST_PIECES : 0;
    rt_log("[chaos] blast effect %s", ok ? "loaded" : "not there");
}
/* one piece: its size, a turn about the upright, its picture moved by (u, v), colour and strength */
static void blast_piece(const uint32_t* transform, int i, float size, float turn, float u, float v, const float rgb[3], float alpha) {
    if (i >= g_blast_fx.n || alpha <= 0.004f || size <= 0.0f) return;
    GxFrame* f = frame();
    const uint32_t n = g_blast_fx.nv[i];
    if (f->nverts + n > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + n, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + n, sizeof *f->idx);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float c = cosf(turn), s = sinf(turn);
    for (uint32_t k = 0; k < n; k++) {
        const float *q = g_blast_fx.v[i] + 6 * k, p[3] = {size * (c * q[0] + s * q[2]), size * q[1], size * (c * q[2] - s * q[0])};
        aura_put(&a, p, rgb, alpha * q[5]);
        GxVertex* o = &f->verts[f->nverts - 1];
        o->tex[0][0] = q[3] + u;
        o->tex[0][1] = q[4] + v;
        f->idx[f->nidx++] = f->nverts - 1;
    }
    aura_submit(f, transform, first, g_blast_fx.tex[g_blast_fx.pic[i]], 0);
}
static void chaos_blast_show(const uint32_t* transform, uint32_t tick) {
    enum { GLOWS = 4, RAYS = 48, RING = 48 };
    static const float white[3] = {1.0f, 0.93f, 0.82f}, red[3] = {1.0f, 0.10f, 0.05f}, orange[3] = {1.0f, 0.45f, 0.10f}, plain[3] = {1, 1, 1};
    blast_load();
    const float w = (float)tick - (float)BLAST_BREAKS, t = (float)tick, u = w / 60.0f;
    const uint32_t jump = tick / 3u;  /* the lightning's pictures jump, as in the original */
    const float jx = aura_hash(jump * 31u + 1u), jy = 0.2f * aura_hash(jump * 17u + 5u);
    if (w < 0) {  /* he gathers himself */
        const float on = em_ease((t - 6.0f) / 50.0f), late = em_ease((t - 50.0f) / 50.0f), close = em_ease((t - 100.0f) / 12.0f);
        const float r = BLAST_BIG * (0.7f + 0.8f * on + 0.5f * late) * (1.0f - 0.55f * close) * (1.0f + 0.04f * sinf(0.9f * t));
        blast_piece(transform, 0, r, 0.05f * t, 0.0f, -0.033f * t, red, 0.75f * on);
        blast_piece(transform, 0, 0.72f * r, -0.08f * t, 0.3f, -0.05f * t, orange, 0.35f * late);
        for (int i = 2; i < 6; i++) blast_piece(transform, i, 2.3f * r, (i < 4 ? 0.026f : -0.026f) * t, jx, jy, plain, late * (0.55f + 0.45f * aura_hash(jump + (uint32_t)i)));
    } else {
        const float open = w < BLAST_WAVE ? 1.0f - w / (float)BLAST_WAVE : 0.0f, r = BLAST_REACH * (1.0f - open * open) + 0.03f * w, off = 1.0f - em_ease((w - 10.0f) / 50.0f);
        blast_piece(transform, 1, r, 0.02f * w, 0.0f, -3.0f * u, plain, 0.62f * off);
        blast_piece(transform, 0, 0.8f * r, -0.03f * w, 0.0f, -2.0f * u, red, 0.50f * off);
        for (int i = 2; i < 6; i++) blast_piece(transform, i, 3.0f + 0.9f * r, (i < 4 ? 0.013f : -0.013f) * w, jx, jy, plain, off * (0.5f + 0.5f * aura_hash(jump + (uint32_t)i)));
    }
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    const uint32_t quads = GLOWS * EM_GLOW_SIDES + 2 * (RAYS + RING);
    if (f->nverts + 4 * quads > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + 4 * quads, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + 6 * quads, sizeof *f->idx);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float c[3] = {0, 0, 0};
    if (w < 0) {
        const float on = em_ease((t - 6.0f) / 80.0f);
        em_glow(&a, c, right, up, 0.9f + 1.3f * on, red, 0.55f * on);
        for (int k = 0; k < RAYS / 2; k++) {  /* power that comes in to him */
            const uint32_t turn = tick + (uint32_t)k * 7u, seed = turn / 24u * 409u + (uint32_t)k * 77u;
            const float x = 1.0f - (float)(turn % 24u) / 24.0f, an = 6.2831853f * aura_hash(seed), h = 2.0f * aura_hash(seed + 3u) - 1.0f, l = sqrtf(1.0f - h * h);
            const float d[3] = {l * cosf(an), h, l * sinf(an)}, r0 = 0.4f + 2.6f * x * x, r1 = r0 + 0.55f * x;
            const float p[3] = {d[0] * r0, d[1] * r0, d[2] * r0}, q[3] = {d[0] * r1, d[1] * r1, d[2] * r1};
            em_ray(&a, p, q, eye, 0.035f, 0.01f, white, red, on * (1.0f - x), 0.0f);
        }
    } else {
        const float open = w < BLAST_WAVE ? 1.0f - w / (float)BLAST_WAVE : 0.0f, r = BLAST_REACH * (1.0f - open * open), on = 1.0f - em_ease(w / 34.0f), core = 1.0f - em_ease(w / 16.0f);
        em_glow(&a, c, right, up, 2.0f + 0.35f * r, orange, 0.55f * on);
        em_glow(&a, c, right, up, 1.0f + 0.15f * r, white, 0.90f * core);
        for (int k = 0; k < RING; k++) {  /* the wave along the road: how far it goes is seen */
            const float a0 = 6.2831853f * (float)k / RING, a1 = 6.2831853f * (float)(k + 1) / RING, wide = 0.5f + 0.05f * r;
            float v[4][3];
            for (int j = 0; j < 2; j++) {
                const float an = j ? a1 : a0;
                v[2 * j][0] = r * cosf(an); v[2 * j][2] = r * sinf(an);
                v[2 * j + 1][0] = (r - 3.0f * wide) * cosf(an); v[2 * j + 1][2] = (r - 3.0f * wide) * sinf(an);
                v[2 * j][1] = v[2 * j + 1][1] = -0.35f;
            }
            const uint32_t n = f->nverts;
            aura_put(&a, v[0], white, 0.85f * on); aura_put(&a, v[2], white, 0.85f * on); aura_put(&a, v[3], red, 0.0f); aura_put(&a, v[1], red, 0.0f);
            aura_quad(&a, n);
        }
        for (int k = 0; k < RAYS; k++) {
            const uint32_t seed = (uint32_t)k * 409u + 77u;
            const float an = 6.2831853f * aura_hash(seed), h = 1.4f * aura_hash(seed + 3u) - 0.4f, l = sqrtf(1.0f - h * h), d[3] = {l * cosf(an), h, l * sinf(an)};
            const float r0 = 0.5f + 0.7f * r * (0.35f + 0.65f * aura_hash(seed + 9u)), r1 = r0 + (1.0f + 4.0f * aura_hash(seed + 11u)) * on;
            const float p[3] = {d[0] * r0, d[1] * r0, d[2] * r0}, q[3] = {d[0] * r1, d[1] * r1, d[2] * r1};
            em_ray(&a, p, q, eye, 0.16f * on + 0.01f, 0.02f, white, k & 1 ? orange : red, on, 0.1f);
        }
    }
    aura_submit(f, transform, first, -1, 0);
}
