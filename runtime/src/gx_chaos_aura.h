/* The thin aura round Running Gear Shadow while his Chaos ability can be used (user, 2026-12-28), part of gx_render.c: green Chaos
 * Control, yellow Chaos Spear, red Chaos Blast. After his body aura in Shadow Generations: a rim that shows at his edges only
 * (racer_outline, racer tag 4), with that aura's smoke and sparks (chaos/aura.rraura, tools/super_flight/chaos_aura.py). Set
 * behind his body, so it never covers him. Space: his heart at 0, +z = the way he looks. */
static int chaos_aura_tex(int i) {
    static int tried, tex[2] = {-1, -1};
    if (!tried) {
        tried = 1;
        FILE* f = fopen("chaos/aura.rraura", "rb");
        char magic[4];
        int ok = f && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RRA1", 4);
        for (int k = 0; ok && k < 2; k++) {
            uint32_t h[2];
            uint8_t* px = NULL;
            ok = fread(h, 8, 1, f) == 1 && h[0] && h[1] && h[0] <= 1024u && h[1] <= 1024u && (px = malloc(4u * h[0] * h[1])) != NULL &&
                 fread(px, 4u * h[0], h[1], f) == h[1] && (tex[k] = gx_texture_from_rgba((int)h[0], (int)h[1], px)) >= 0;
            if (!ok) free(px);
        }
        if (f) fclose(f);
        rt_log("[chaos] aura pictures %s", ok ? "loaded" : "not there");
    }
    return tex[i];
}
/* a picture that faces the camera: one cell of n x n */
static void aura_card(AuraCtx* a, const float c[3], const float right[3], const float up[3], float r, float turn, int cell, int n, const float rgb[3], float al) {
    const uint32_t v = a->f->nverts;
    const float cs = cosf(turn) * r, sn = sinf(turn) * r;
    for (int q = 0; q < 4; q++) {
        const float x = q == 1 || q == 2 ? 1.0f : -1.0f, y = q >= 2 ? 1.0f : -1.0f, h = cs * x - sn * y, w = sn * x + cs * y;
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = c[k] + h * right[k] + w * up[k];
        aura_put(a, p, rgb, al);
        GxVertex* o = &a->f->verts[a->f->nverts - 1];
        o->tex[0][0] = ((float)(cell % n) + 0.5f + 0.49f * x) / (float)n;
        o->tex[0][1] = ((float)(cell / n) + 0.5f - 0.49f * y) / (float)n;
    }
    aura_quad(a, v);
}
static void chaos_aura_show(const uint32_t* transform, uint32_t tick, int move, float on) {
    enum { PUFFS = 18, LIFE = 36, SPARKS = 3 };
    const float* rgb = k_aura_rgb[move < 5 ? move : 0];
    float m[12], right[3], up[3], eye[3], pale[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; pale[k] = 0.5f + 0.5f * rgb[k]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    if (chaos_aura_tex(0) < 0 || chaos_aura_tex(1) < 0) return;
    GxFrame* f = frame();
    const uint32_t quads = PUFFS + SPARKS;
    if (f->nverts + 4 * quads > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + 4 * quads, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + 6 * quads, sizeof *f->idx);
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    uint32_t first = f->nidx;
    for (uint32_t i = 0; i < PUFFS; i++) {  /* smoke that leaves his outline, upwards and behind him */
        const uint32_t n = tick + i * LIFE / PUFFS, seed = n / LIFE * 613u + i * 97u;
        const float x = (float)(n % LIFE) / LIFE, an = 6.2831853f * aura_hash(seed), w = 0.27f + 0.08f * x, h = 0.46f;
        float c[3];
        for (int k = 0; k < 3; k++) c[k] = w * cosf(an) * right[k] + h * sinf(an) * up[k] - 0.45f * eye[k];  /* the camera looks along -eye */
        c[1] += 0.30f * x;
        c[2] -= 0.30f * x;
        aura_card(&a, c, right, up, 0.19f + 0.12f * x, 6.2831853f * aura_hash(seed + 7u) + 0.9f * x, (int)(aura_hash(seed + 3u) * 3.99f), 2, rgb, 0.42f * on * sinf(3.1415927f * x));
    }
    aura_submit(f, transform, first, chaos_aura_tex(0), 0);
    first = f->nidx;
    for (uint32_t i = 0; i < SPARKS; i++) {  /* now and then a small spark at his edge */
        const uint32_t n = tick + i * 13u, seed = n / 40u * 409u + i * 31u, k0 = n % 40u;
        if (k0 >= 9u) continue;
        const float an = 6.2831853f * aura_hash(seed);
        float c[3];
        for (int k = 0; k < 3; k++) c[k] = 0.30f * cosf(an) * right[k] + 0.42f * sinf(an) * up[k] + 0.10f * eye[k];
        aura_card(&a, c, right, up, 0.20f, 6.2831853f * aura_hash(seed + 5u), (int)(aura_hash(seed + k0 / 3u) * 15.99f), 4, pale, 0.75f * on * (1.0f - (float)k0 / 9.0f));
    }
    if (f->nidx > first) aura_submit(f, transform, first, chaos_aura_tex(1), 0);
}
