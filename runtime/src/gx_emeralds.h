/* The seven Chaos Emeralds round a racer who turns Super (preview, 2026-12-26; included by gx_render.c). Models: the optional
 * local file super-sonic/emeralds.rrgems, from FearlessKaii's Unity package "The 7 Chaos Emeralds 2" (tools/super_flight/gems.py).
 * Picture only. t = game steps since the start; at EM_FLASH they have gone into him. Racer space: y up, +z front. */
enum { EM_GEMS = 7, EM_FLASH = 54, EM_GLOW_SIDES = 20 };
static struct { int tried, lines, burst; uint32_t n; float rgb[EM_GEMS][3]; float* v; } g_em;
static int em_grey(FILE* f) {  /* a 256 x 256 grey picture -> a white texture with that alpha */
    enum { N = 256 * 256 };
    uint8_t* px = malloc(N * 4);
    static uint8_t g[N];
    if (!px || fread(g, 1, N, f) != N) { free(px); return -1; }
    for (int i = 0; i < N; i++) { px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = 255; px[4 * i + 3] = g[i]; }
    return gx_texture_from_rgba(256, 256, px);
}
static int em_load(void) {
    if (g_em.tried) return g_em.tried > 0;
    g_em.tried = -1;
    FILE* f = fopen("super-sonic/emeralds.rrgems", "rb");
    char magic[4];
    int ok = f && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RGM2", 4) && fread(&g_em.n, 4, 1, f) == 1 && g_em.n > 0 &&
             g_em.n < 6000 && fread(g_em.rgb, sizeof g_em.rgb, 1, f) == 1 && (g_em.v = malloc(32u * g_em.n)) != NULL &&
             fread(g_em.v, 32, g_em.n, f) == g_em.n && (g_em.lines = em_grey(f)) >= 0 && (g_em.burst = em_grey(f)) >= 0;
    if (f) fclose(f);
    if (ok) g_em.tried = 1;
    rt_log("[emeralds] %s", ok ? "loaded" : "super-sonic/emeralds.rrgems not usable");
    return ok;
}

/* Super Sonic's head, hair, body and arms (DrewsDigitalDesigns' model, tools/super_flight/super_body.py) on the pose just sent
 * with gx_custom_racer_pose. Hands, legs and shoes are the game's own model (rr_anim.c hides the rest of it). */
typedef struct { float pos[3], nrm[3], uv[2], w[4]; uint8_t j[4]; } EmVertex;
enum { EB_SUPER, EB_EXCALIBUR, EB_SWORD, EB_MODELS, EB_PARTS = 4 };
static struct EmBody { int tried, parts; uint32_t n; EmVertex* v; float (*pos)[3], (*nrm)[3], (*uv)[2]; uint32_t* idx; CrPrim prim[EB_PARTS]; } g_eb[EB_MODELS];
static struct EmBody* eb_load(int which) {
    static const char* const path[EB_MODELS] = {"super-sonic/body.rrbody", "excalibur/body.rrbody", "excalibur/sword.rrbody"};
    struct EmBody* b = &g_eb[which];
    if (b->tried) return b->tried > 0 ? b : NULL;
    b->tried = -1;
    FILE* f = fopen(path[which], "rb");
    char magic[4];
    uint32_t h[2] = {0, 0};
    int ok = f && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RSB1", 4) && fread(h, 8, 1, f) == 1 && h[0] >= 1 && h[0] <= EB_PARTS && h[1] > 0 && h[1] < 60000;
    for (uint32_t k = 0; ok && k < h[0]; k++) {
        uint32_t t[4];
        ok = fread(t, 16, 1, f) == 1 && t[0] && t[1] && t[0] <= 1024 && t[1] <= 1024 && t[2] <= h[1] && t[3] <= h[1] - t[2];
        uint8_t* px = ok ? malloc((size_t)t[0] * t[1] * 4) : NULL;
        ok = px && fread(px, (size_t)t[0] * t[1] * 4, 1, f) == 1;
        if (!ok) { free(px); break; }
        CrPrim* p = &b->prim[k];
        memset(p, 0, sizeof *p);
        p->first = t[2]; p->count = t[3];
        p->texture = gx_texture_from_rgba(t[0], t[1], px);
        for (int c = 0; c < 4; c++) p->color[c] = 1.0f;
        b->parts++;
    }
    if (ok) {
        b->n = h[1];
        b->v = malloc(sizeof *b->v * h[1]);
        b->pos = malloc(12u * h[1]); b->nrm = malloc(12u * h[1]); b->uv = malloc(8u * h[1]); b->idx = malloc(4u * h[1]);
        ok = b->v && b->pos && b->nrm && b->uv && b->idx && fread(b->v, sizeof *b->v, h[1], f) == h[1];
        for (uint32_t i = 0; ok && i < h[1]; i++) {
            b->idx[i] = i;
            memcpy(b->uv[i], b->v[i].uv, 8);
            for (int k = 0; k < 4; k++) if (b->v[i].j[k] >= 71) ok = 0;
        }
    }
    if (f) fclose(f);
    if (ok) b->tried = 1;
    rt_log("[emeralds] %s %s", path[which], ok ? "loaded" : "not usable");
    return ok ? b : NULL;
}
/* last: nothing else is drawn on this pose */
static void super_body(const uint32_t* transform, unsigned racer, int which, int last) {
    struct EmBody* b = eb_load(which);
    if (!g_cr_base[racer].fresh || g_cr_base[racer].nodes < 71) return;
    if (last) g_cr_base[racer].fresh = 0;
    if (!b) return;
    static float m[71][12];
    for (int k = 0; k < 71; k++) cr_mul34(m[k], g_cr_base[racer].rel[k], g_cr_base[racer].ib[k]);
    for (uint32_t i = 0; i < b->n; i++) {
        const EmVertex* v = &b->v[i];
        float p[3] = {0, 0, 0}, n[3] = {0, 0, 0};
        for (int k = 0; k < 4 && v->w[k] > 0; k++) {
            const float* a = m[v->j[k]];
            for (int r = 0; r < 3; r++) {
                p[r] += v->w[k] * (a[4 * r] * v->pos[0] + a[4 * r + 1] * v->pos[1] + a[4 * r + 2] * v->pos[2] + a[4 * r + 3]);
                n[r] += v->w[k] * (a[4 * r] * v->nrm[0] + a[4 * r + 1] * v->nrm[1] + a[4 * r + 2] * v->nrm[2]);
            }
        }
        memcpy(b->pos[i], p, 12);
        memcpy(b->nrm[i], n, 12);
    }
    g_cr_light_of = racer;  /* the light the game gives this racer */
    cr_emit(frame(), (const float (*)[3])b->pos, (const float (*)[3])b->nrm, (const float (*)[2])b->uv, b->idx, b->prim, b->parts, transform);
}
/* The aura's picture: 8 x 8 frames of golden wisps from Kewels' Super Sonic (super-sonic/aura.rrsheet). -1 = not there */
static int em_wisps(void) {
    static int tex = -2;
    if (tex != -2) return tex;
    tex = -1;
    FILE* f = fopen("super-sonic/aura.rrsheet", "rb");
    char magic[4];
    uint32_t h[4];
    if (f && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "RSH1", 4) && fread(h, 16, 1, f) == 1 && h[0] == 1024 && h[1] == 1024 && h[2] == 8 && h[3] == 8) {
        const size_t n = 1024u * 1024u;
        uint8_t *g = malloc(n), *px = malloc(4 * n);
        if (g && px && fread(g, 1, n, f) == n) {
            for (size_t i = 0; i < n; i++) { px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = 255; px[4 * i + 3] = g[i]; }
            tex = gx_texture_from_rgba(1024, 1024, px);
        } else free(px);
        free(g);
    }
    if (f) fclose(f);
    rt_log("[emeralds] aura picture %s", tex >= 0 ? "loaded" : "not there");
    return tex;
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
/* EM_RACE: he turns Super. The other two: he carries them and they go slowly round him, on his Player Entry card and before
 * the countdown (there bits 16-23 of word = how far they have gone into him) */
enum { EM_RACE, EM_CARD, EM_INTRO };
static void emerald_show(const uint32_t* transform, uint32_t word, int where, int no_gems) {
    const int card = where != EM_RACE, intro = where == EM_INTRO;
    const uint32_t step = word & 0xFFFFu;
    const float speed = (float)((word >> 16) & 511u), pace = fminf(1.0f, speed / 210.0f);
    const int boost = (word >> 28) & 1u;
    if (!em_load()) return;
    const float t = (float)step;
    float m[12], right[3], up[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; }
    rr_norm3(right);
    rr_norm3(up);
    enum { WISPS = 6, SPARKS = 26 };
    const uint32_t total = 2 * EM_GEMS * g_em.n + 8 + 6 * WISPS;  /* the gems, their lines, the burst, the wisps */
    const uint32_t glow = (EM_GEMS + 3 + SPARKS) * EM_GLOW_SIDES;
    GxFrame* f = frame();
    if (f->nverts + total + 4 * glow > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + total + 4 * glow, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + total + 6 * glow, sizeof *f->idx);
    float at[EM_GEMS][3];
    const float in = intro ? 1.0f : em_ease(t / 14.0f), close = intro ? em_ease((float)((word >> 16) & 255u) / 255.0f) : card ? 0.0f : em_ease((t - 36.0f) / (EM_FLASH - 36.0f));
    const float size = (card ? 0.24f : 0.31f) * in * (1.0f - (intro ? 1.0f : 0.45f) * close), ring = intro ? 0.80f * (1.0f - close) : card ? 0.20f + 0.42f * in : (0.35f + 0.72f * in) * (1.0f - 0.88f * close);
    const float spin = intro ? 0.035f * t + 3.0f * close : card ? 0.022f * t : 0.05f * t + 0.0026f * t * t;   /* faster and faster */
    const int gems = !no_gems && (card || step < EM_FLASH);  /* Excalibur: the light alone */
    const float mid = card ? 0.52f : 0.62f + 0.50f * em_ease(t / 24.0f);
    uint32_t first = f->nidx;
    for (int k = 0; k < EM_GEMS && gems; k++) {
        const float an = spin + 6.2831853f * (float)k / EM_GEMS, own = 0.07f * t + (float)k, cs = cosf(own), sn = sinf(own);
        at[k][0] = ring * cosf(an);
        at[k][1] = mid + 0.10f * (1.0f - close) * sinf(0.11f * t + 1.8f * (float)k);
        at[k][2] = ring * sinf(an);
        for (uint32_t i = 0; i < g_em.n; i++) {
            const float* s = g_em.v + 8 * i;
            const float p[3] = {cs * s[0] + sn * s[2], s[1], cs * s[2] - sn * s[0]}, n[3] = {cs * s[3] + sn * s[5], s[4], cs * s[5] - sn * s[3]};
            const float day = 0.55f + 0.45f * fmaxf(0.0f, 0.35f * n[0] + 0.80f * n[1] - 0.48f * n[2]);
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
            memcpy(o->tex[0], s + 6, 8);
        }
    }
    if (f->nidx > first) {
        const uint32_t from = f->idx[first], count = f->nidx - first;
        aura_submit(f, transform, first, -1, 1);
        first = f->nidx;  /* the same facets once more, a hair larger: their edges as thin lines of light */
        for (uint32_t i = 0; i < count; i++) {
            const int k = (int)(i / g_em.n);
            GxVertex v = f->verts[from + i];
            for (int a = 0; a < 3; a++) { v.pos[a] = at[k][a] + (v.pos[a] - at[k][a]) * 1.012f; v.col[0][a] = 1.0f; }
            v.col[0][3] = 0.75f;
            f->idx[f->nidx++] = f->nverts;
            f->verts[f->nverts++] = v;
        }
        aura_submit(f, transform, first, g_em.lines, 0);
    }
    if (!card && t >= EM_FLASH - 4 && t < EM_FLASH + 24) {  /* a ring of light streaks bursts out of the flash */
        const float s = (t - EM_FLASH + 4.0f) / 28.0f, r = 0.5f + 2.9f * (1.0f - (1.0f - s) * (1.0f - s)), al = 1.0f - s * s;
        first = f->nidx;
        const uint32_t v0 = f->nverts;
        for (int q = 0; q < 4; q++) {
            GxVertex* o = &f->verts[f->nverts++];
            memset(o, 0, sizeof *o);
            const float x = q == 0 || q == 3 ? -1.0f : 1.0f, y = q < 2 ? -1.0f : 1.0f, c = cosf(0.03f * t), n = sinf(0.03f * t);
            for (int a = 0; a < 3; a++) o->pos[a] = (a == 1 ? mid : 0.0f) + r * ((x * c - y * n) * right[a] + (x * n + y * c) * up[a]);
            o->nrm[1] = 1.0f;
            o->tex[0][0] = 0.5f + 0.5f * x; o->tex[0][1] = 0.5f - 0.5f * y;
            o->col[0][0] = 1.0f; o->col[0][1] = 0.93f; o->col[0][2] = 0.62f; o->col[0][3] = al;
        }
        const uint32_t quad[6] = {v0, v0 + 1, v0 + 2, v0, v0 + 2, v0 + 3};
        for (int q = 0; q < 6; q++) f->idx[f->nidx++] = quad[q];
        aura_submit(f, transform, first, g_em.burst, 0);
    }
    first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    for (int k = 0; k < EM_GEMS && gems; k++) em_glow(&a, at[k], right, up, (card ? 0.20f : 0.26f) * in * (intro ? 1.0f - close : 1.0f), g_em.rgb[k], 0.45f + 0.35f * close);
    if (card) {
        aura_submit(f, transform, first, -1, 0);
        return;
    }
    if (t >= EM_FLASH + 8) {  /* flying: a soft golden light round him that breathes */
        static const float warm[3] = {1.0f, 0.74f, 0.16f};
        const float c[3] = {0.0f, 0.52f, -0.10f}, grow_in = em_ease((t - EM_FLASH - 8.0f) / 26.0f);
        em_glow(&a, c, right, up, 0.92f + 0.05f * sinf(0.13f * t), warm, (0.40f + 0.06f * sinf(0.21f * t)) * grow_in);
    }
    if (t >= EM_FLASH) {  /* sparks fly off him and are left behind, the faster he goes the longer their way */
        const float strong = em_ease((t - EM_FLASH) / 12.0f);
        for (int k = 0; k < SPARKS; k++) {
            const float life = 26.0f + 14.0f * aura_hash((uint32_t)k * 7u + 1u), u = t / life + aura_hash((uint32_t)k * 13u + 5u), n = floorf(u), q = u - n;
            const uint32_t seed = (uint32_t)k * 977u + (uint32_t)n * 131u;
            const float an = 6.2831853f * aura_hash(seed), r0 = 0.12f + 0.32f * aura_hash(seed + 3u);
            const float c[3] = {r0 * cosf(an) * (1.0f + 0.5f * q), 0.55f + r0 * sinf(an) + 0.45f * q * (1.0f - 0.7f * pace),
                                0.25f - (0.2f + (boost ? 3.4f : 2.2f) * pace) * q * (0.6f + 0.8f * aura_hash(seed + 9u))};
            static const float hot[3] = {1.0f, 0.93f, 0.55f};
            em_glow(&a, c, right, up, (0.035f + 0.035f * aura_hash(seed + 11u)) * (1.0f - 0.5f * q), hot, strong * (1.0f - q * q) * 0.95f);
        }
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
    const int wisp = t >= EM_FLASH ? em_wisps() : -1;
    if (wisp < 0) return;
    first = f->nidx;
    const float strong = em_ease((t - EM_FLASH) / 20.0f) * (boost ? 1.0f : 0.72f);
    for (int k = 0; k < WISPS; k++) {  /* the swirl: around him when he floats, drawn out behind him in flight */
        const float back = (float)k / (float)(WISPS - 1);
        const int cell = ((int)(t * (0.9f + 0.05f * (float)k)) + k * 11) % 64;
        const float r = (0.80f + 0.18f * back * pace) * (boost ? 1.2f : 1.0f), an = 1.9f * (float)k + 0.012f * t * (k & 1 ? 1.0f : -1.0f);
        const float c[3] = {0.10f * sinf(2.1f * (float)k), 0.55f + 0.08f * cosf(1.7f * (float)k), 0.15f - (boost ? 1.9f : 1.25f) * back * pace};
        const uint32_t v0 = f->nverts;
        for (int q = 0; q < 4; q++) {
            const float x = q == 0 || q == 3 ? -1.0f : 1.0f, y = q < 2 ? -1.0f : 1.0f, cs = cosf(an), sn = sinf(an);
            GxVertex* o = &f->verts[f->nverts++];
            memset(o, 0, sizeof *o);
            for (int i = 0; i < 3; i++) o->pos[i] = c[i] + r * ((x * cs - y * sn) * right[i] + (x * sn + y * cs) * up[i]);
            o->nrm[1] = 1.0f;
            o->tex[0][0] = ((float)(cell % 8) + 0.5f + 0.48f * x) / 8.0f;
            o->tex[0][1] = ((float)(cell / 8) + 0.5f - 0.48f * y) / 8.0f;
            o->col[0][0] = 1.0f; o->col[0][1] = 0.82f; o->col[0][2] = 0.24f;
            o->col[0][3] = strong * (1.0f - 0.55f * back);
        }
        const uint32_t quad[6] = {v0, v0 + 1, v0 + 2, v0, v0 + 2, v0 + 3};
        for (int q = 0; q < 6; q++) f->idx[f->nidx++] = quad[q];
    }
    aura_submit(f, transform, first, wisp, 0);
}
