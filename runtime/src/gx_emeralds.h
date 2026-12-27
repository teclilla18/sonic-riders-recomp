/* The seven Chaos Emeralds round a racer who turns Super (preview, 2026-12-26; included by gx_render.c). Models: the optional
 * local file super-sonic/emeralds.rrgems, baked from Jackal Phantom's "7 Chaos Emeralds" (tools/super_flight/gems.py).
 * Picture only. t = game steps since the start; at EM_FLASH they have gone into him. Racer space: y up, +z front. */
enum { EM_GEMS = 7, EM_FLASH = 54, EM_GLOW_SIDES = 20 };
static struct { int tried; uint32_t n[EM_GEMS]; float rgb[EM_GEMS][3]; float* v[EM_GEMS]; } g_em;
static int em_load(void) {
    if (g_em.tried) return g_em.tried > 0;
    g_em.tried = -1;
    FILE* f = fopen("super-sonic/emeralds.rrgems", "rb");
    char magic[4];
    uint32_t gems = 0;
    int ok = f && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RGM1", 4) && fread(&gems, 4, 1, f) == 1 && gems == EM_GEMS;
    for (int k = 0; ok && k < EM_GEMS; k++) {
        ok = fread(g_em.rgb[k], 12, 1, f) == 1 && fread(&g_em.n[k], 4, 1, f) == 1 && g_em.n[k] > 0 && g_em.n[k] < 6000 &&
             (g_em.v[k] = malloc(24u * g_em.n[k])) != NULL && fread(g_em.v[k], 24, g_em.n[k], f) == g_em.n[k];
    }
    if (f) fclose(f);
    if (ok) g_em.tried = 1;
    rt_log("[emeralds] %s", ok ? "loaded" : "super-sonic/emeralds.rrgems not usable");
    return ok;
}
static float em_ease(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
/* a soft round light facing the camera (right / up: the picture's axes in racer space) */
static void em_glow(AuraCtx* a, const float c[3], const float right[3], const float up[3], float r, const float rgb[3], float al) {
    for (int s = 0; s < EM_GLOW_SIDES; s++) {
        const uint32_t v = a->f->nverts;
        for (int q = 0; q < 4; q++) {
            const float an = 6.2831853f * (float)(s + (q == 2 || q == 3)) / EM_GLOW_SIDES, l = q == 1 || q == 2 ? r : 0.0f;
            float p[3];
            for (int k = 0; k < 3; k++) p[k] = c[k] + l * (cosf(an) * right[k] + sinf(an) * up[k]);
            aura_put(a, p, rgb, l > 0 ? 0.0f : al);
        }
        aura_quad(a, v);
    }
}
static void emerald_show(const uint32_t* transform, uint32_t step) {
    if (!em_load()) return;
    const float t = (float)step;
    float m[12], right[3], up[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; }
    rr_norm3(right);
    rr_norm3(up);
    uint32_t total = 0;
    for (int k = 0; k < EM_GEMS; k++) total += g_em.n[k];
    const uint32_t glow = (EM_GEMS + 2) * EM_GLOW_SIDES;
    GxFrame* f = frame();
    if (f->nverts + total + 4 * glow > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + total + 4 * glow, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + total + 6 * glow, sizeof *f->idx);
    float at[EM_GEMS][3];
    const float in = em_ease(t / 14.0f), close = em_ease((t - 36.0f) / (EM_FLASH - 36.0f));
    const float size = 0.31f * in * (1.0f - 0.45f * close), ring = (0.35f + 0.72f * in) * (1.0f - 0.88f * close);
    const float spin = 0.05f * t + 0.0026f * t * t;   /* faster and faster */
    const float mid = 0.62f + 0.50f * em_ease(t / 24.0f);
    uint32_t first = f->nidx;
    for (int k = 0; k < EM_GEMS && step < EM_FLASH; k++) {
        const float an = spin + 6.2831853f * (float)k / EM_GEMS, own = 0.07f * t + (float)k, cs = cosf(own), sn = sinf(own);
        at[k][0] = ring * cosf(an);
        at[k][1] = mid + 0.10f * (1.0f - close) * sinf(0.11f * t + 1.8f * (float)k);
        at[k][2] = ring * sinf(an);
        for (uint32_t i = 0; i < g_em.n[k]; i++) {
            const float* s = g_em.v[k] + 6 * i;
            const float p[3] = {cs * s[0] + sn * s[2], s[1], cs * s[2] - sn * s[0]}, n[3] = {cs * s[3] + sn * s[5], s[4], cs * s[5] - sn * s[3]};
            const float day = 0.42f + 0.58f * fmaxf(0.0f, 0.35f * n[0] + 0.80f * n[1] - 0.48f * n[2]);
            const float edge = powf(fmaxf(0.0f, -0.45f * n[0] + 0.62f * n[1] - 0.64f * n[2]), 14.0f);  /* a facet catches the light */
            f->idx[f->nidx++] = f->nverts;
            GxVertex* o = &f->verts[f->nverts++];
            memset(o, 0, sizeof *o);
            for (int a = 0; a < 3; a++) {
                o->pos[a] = at[k][a] + size * p[a];
                o->col[0][a] = fminf(1.0f, g_em.rgb[k][a] * day + 0.75f * edge);
            }
            o->nrm[1] = 1.0f;
            o->col[0][3] = 1.0f;
        }
    }
    if (f->nidx > first) aura_submit(f, transform, first, -1, 1);
    first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    for (int k = 0; k < EM_GEMS && step < EM_FLASH; k++) em_glow(&a, at[k], right, up, 0.26f * in, g_em.rgb[k], 0.45f + 0.35f * close);
    if (t >= EM_FLASH + 8) {  /* flying: a soft golden light round him that breathes */
        static const float warm[3] = {1.0f, 0.74f, 0.16f};
        const float c[3] = {0.0f, 0.52f, -0.10f}, grow_in = em_ease((t - EM_FLASH - 8.0f) / 26.0f);
        em_glow(&a, c, right, up, 0.92f + 0.05f * sinf(0.13f * t), warm, (0.40f + 0.06f * sinf(0.21f * t)) * grow_in);
    }
    /* the flash: white-gold, up in a few steps, gone in under half a second */
    const float fl = t < EM_FLASH ? em_ease((t - EM_FLASH + 12.0f) / 12.0f) : 1.0f - em_ease((t - EM_FLASH) / 22.0f);
    if (fl > 0.0f) {
        static const float white[3] = {1.0f, 0.98f, 0.86f}, gold[3] = {1.0f, 0.78f, 0.22f};
        const float c[3] = {0.0f, mid, 0.0f};
        em_glow(&a, c, right, up, 0.5f + 1.1f * fl, white, fl);
        em_glow(&a, c, right, up, 1.0f + 2.2f * fl, gold, 0.8f * fl);
    }
    if (f->nidx > first) aura_submit(f, transform, first, -1, 0);
}
