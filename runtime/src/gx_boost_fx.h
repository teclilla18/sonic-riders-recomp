/* The shared boost effect (included by gx_render.c): a small replay of mesh emitters from the local file
 * boost-fx.rrfx (tools/build_boost_fx.py; the player's own file, never shipped). Each layer emits a textured mesh
 * every few steps; an element lives a few steps, grows and fades along its curves and gets a random roll, so the
 * effect flickers and flows instead of sitting around the racer as a still shell. One effect, three palettes
 * (original, gold, blue) and four placements (Sonic's Shoes, Super Shadow, Shadow's Shoes, Super Sonic).
 * Render only and per racer: nothing here reads or writes game state. Without the file the older auras are used. */
enum { FX_LAYER_FLOATS = 96, FX_MAX_TEX = 16, FX_MAX_MESH = 8, FX_MAX_LAYER = 16, FX_RELEASE_STEPS = 14 };
typedef struct { uint32_t n; float* v; uint8_t* c; } FxMesh;  /* v: x y z u v per vertex; c: rgba */
static struct {
    int attempted, ok;
    uint32_t ntex, nmesh, nlayer;
    int tex[FX_MAX_TEX];
    FxMesh mesh[FX_MAX_MESH];
    float layer[FX_MAX_LAYER][FX_LAYER_FLOATS];
} g_fx;
typedef struct { uint32_t start, last_boost, sub_step; unsigned long long last_frame; float sub; } FxRacer;
static FxRacer g_fx_racer[16];  /* 8-15: the start charge's aura, with its own clock */
/* The start charge (user, 2026-12-17: "an aura, a moving aura, not a cone"): the same layers, textures and flicker,
 * folded into a shell around the character instead of streaming behind it. Along the racer's length every piece is
 * pulled in to within half a unit of the body (the long tube and the domes become a rounded bubble), the pieces
 * turn slowly round the body, and the start burst is left out. */
static int g_fx_charge;

/* where the effect sits on each character (racer model space: y up, +z front) and how it is coloured.
 * SR_BOOSTFX="<profile>:<x>,<y>,<z>,<scale>,<gain>" overrides one profile (tuning). */
typedef struct { float pos[3], scale, gain; int palette; } FxProfile;
static FxProfile g_fx_profile[5] = {
    /* the head of the effect sits closer and wraps the racer (user, 2026-12-10): moved back and a little larger */
    {{0.0f, 0.05f, -0.50f}, 1.38f, 0.8f, 2},  /* 0 Sonic's Shoes: blue */
    {{0.0f, 0.05f, -0.50f}, 1.38f, 0.8f, 1},  /* 1 Super Shadow: gold */
    {{0.0f, 0.05f, -0.50f}, 1.38f, 0.8f, 0},  /* 2 Shadow's Shoes: the effect's own red and orange */
    {{0.0f, 0.05f, -0.50f}, 1.38f, 0.8f, 1},  /* 3 Super Sonic: gold */
    {{0.0f, 0.30f, 0.00f}, 1.10f, 0.9f, 3},   /* 4 a psychic hold (an added character's attack): cyan and teal */
};

static int fx_load(void) {
    if (g_fx.attempted) return g_fx.ok;
    g_fx.attempted = 1;
    const char* e = getenv("SR_BOOSTFX");
    if (e && !strcmp(e, "off")) return 0;
    if (e) {
        int i; float x, y, z, s, g;
        if (sscanf(e, "%d:%f,%f,%f,%f,%f", &i, &x, &y, &z, &s, &g) == 6 && i >= 0 && i < 4) {
            g_fx_profile[i].pos[0] = x; g_fx_profile[i].pos[1] = y; g_fx_profile[i].pos[2] = z;
            g_fx_profile[i].scale = s; g_fx_profile[i].gain = g;
        }
    }
    FILE* f = fopen("boost-fx.rrfx", "rb");
    if (!f) { rt_log("[boostfx] boost-fx.rrfx not found: the built-in boost auras are used"); return 0; }
    uint32_t h[4];
    int ok = fread(h, sizeof h, 1, f) == 1 && h[0] == 0x31584652u && h[1] <= FX_MAX_TEX && h[2] <= FX_MAX_MESH &&
             h[2] > 0 && h[3] > 0 && h[3] <= FX_MAX_LAYER;
    for (uint32_t i = 0; ok && i < h[1]; i++) {
        uint32_t wh[2];
        ok = fread(wh, sizeof wh, 1, f) == 1 && wh[0] > 0 && wh[1] > 0 && wh[0] <= 1024 && wh[1] <= 1024;
        if (!ok) break;
        uint8_t* px = malloc((size_t)wh[0] * wh[1] * 4);
        ok = px && fread(px, (size_t)wh[0] * wh[1] * 4, 1, f) == 1;
        if (ok) g_fx.tex[i] = gx_texture_from_rgba(wh[0], wh[1], px);  /* the texture keeps the pixels */
        else free(px);
        ok = ok && g_fx.tex[i] >= 0;
    }
    for (uint32_t i = 0; ok && i < h[2]; i++) {
        uint32_t n;
        ok = fread(&n, 4, 1, f) == 1 && n > 0 && n <= 60000 && n % 3 == 0;
        if (!ok) break;
        FxMesh* m = &g_fx.mesh[i];
        m->n = n;
        m->v = malloc((size_t)n * 5 * sizeof(float));
        m->c = malloc((size_t)n * 4);
        ok = m->v && m->c;
        for (uint32_t k = 0; ok && k < n; k++)
            ok = fread(m->v + (size_t)k * 5, sizeof(float), 5, f) == 5 && fread(m->c + (size_t)k * 4, 1, 4, f) == 4;
        for (size_t k = 0; ok && k < (size_t)n * 5; k++) ok = isfinite(m->v[k]) && fabsf(m->v[k]) < 100.0f;
    }
    for (uint32_t i = 0; ok && i < h[3]; i++) {
        float* L = g_fx.layer[i];
        ok = fread(L, sizeof(float), FX_LAYER_FLOATS, f) == FX_LAYER_FLOATS;
        for (int k = 0; ok && k < FX_LAYER_FLOATS; k++) ok = isfinite(L[k]);
        ok = ok && L[1] >= 0 && L[1] < (float)h[2] && L[2] >= 0 && L[2] < (float)h[1] && L[3] >= 0.25f && L[4] >= 1 &&
             L[4] <= 8 && L[5] > 0 && L[5] <= 120 && L[35] >= 1 && L[35] <= 8 && L[52] >= 1 && L[52] <= 6 && L[85] <= 5;
    }
    fclose(f);
    if (!ok) { rt_log("[boostfx] boost-fx.rrfx rejected: the built-in boost auras are used"); return 0; }
    g_fx.ntex = h[1]; g_fx.nmesh = h[2]; g_fx.nlayer = h[3];
    g_fx.ok = 1;
    rt_log("[boostfx] boost effect loaded: %u textures, %u meshes, %u layers", h[1], h[2], h[3]);
    return 1;
}

static float fx_curve(const float* keys, int n, int stride, int channel, float frame) {  /* keys: frame, values... */
    if (frame <= keys[0]) return keys[1 + channel];
    for (int i = 1; i < n; i++) {
        const float *a = keys + (i - 1) * stride, *b = keys + i * stride;
        if (frame <= b[0]) return a[1 + channel] + (b[1 + channel] - a[1 + channel]) * (frame - a[0]) / (b[0] - a[0]);
    }
    return keys[(n - 1) * stride + 1 + channel];
}

static void fx_euler(float m[3][3], const float r[3]) {  /* R = Ry * Rx * Rz */
    float cx = cosf(r[0]), sx = sinf(r[0]), cy = cosf(r[1]), sy = sinf(r[1]), cz = cosf(r[2]), sz = sinf(r[2]);
    m[0][0] = cy * cz + sy * sx * sz; m[0][1] = -cy * sz + sy * sx * cz; m[0][2] = sy * cx;
    m[1][0] = cx * sz;                m[1][1] = cx * cz;                 m[1][2] = -sx;
    m[2][0] = -sy * cz + cy * sx * sz; m[2][1] = sy * sz + cy * sx * cz;  m[2][2] = cy * cx;
}
static void fx_apply(float o[3], const float m[3][3], const float v[3]) {
    float x = m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2], y = m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2];
    o[2] = m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2]; o[0] = x; o[1] = y;
}

/* a layer's colour in the profile's palette: the hue moves, brightness and saturation relations stay.
 * Warm layers (the effect's reds and oranges) take the palette's main hue, its cool accent the accent hue. */
static void fx_palette(float rgb[3], int palette) {
    if (!palette) return;
    float mx = fmaxf(rgb[0], fmaxf(rgb[1], rgb[2])), mn = fminf(rgb[0], fminf(rgb[1], rgb[2])), d = mx - mn;
    if (mx <= 0 || d < 0.02f * mx) return;
    float h = mx == rgb[0] ? fmodf((rgb[1] - rgb[2]) / d, 6.0f) : mx == rgb[1] ? (rgb[2] - rgb[0]) / d + 2.0f
                                                                              : (rgb[0] - rgb[1]) / d + 4.0f;
    h *= 60.0f;
    if (h < 0) h += 360.0f;
    float s = d / mx;
    int warm = h < 70.0f || h > 330.0f;
    float warm_off = h > 330.0f ? h - 360.0f - 15.0f : h - 15.0f;  /* around the effect's own orange */
    if (palette == 1) { h = warm ? 45.0f + 0.4f * warm_off : 54.0f; s *= warm ? 0.92f : 0.45f; }
    else if (palette == 3) { h = warm ? 172.0f - 0.4f * warm_off : 190.0f; s *= warm ? 0.80f : 0.55f; }
    else { h = warm ? 207.0f - 0.5f * warm_off : 186.0f; s *= warm ? 0.88f : 0.60f; }
    float c = mx * s, hp = h / 60.0f, x = c * (1.0f - fabsf(fmodf(hp, 2.0f) - 1.0f)), m = mx - c;
    float r = 0, g = 0, b = 0;
    if (hp < 1) { r = c; g = x; } else if (hp < 2) { r = x; g = c; } else if (hp < 3) { g = c; b = x; }
    else if (hp < 4) { g = x; b = c; } else if (hp < 5) { r = x; b = c; } else { r = c; b = x; }
    rgb[0] = r + m; rgb[1] = g + m; rgb[2] = b + m;
}

/* 1 = handled (drawn, or nothing left to draw); 0 = no effect file: the caller draws its own aura */
static int boost_fx_draw(const uint32_t* transform, uint32_t step, unsigned racer, unsigned profile, int boosting) {
    if (!fx_load() || racer >= 8 || profile >= 5) return 0;
    FxRacer* R = &g_fx_racer[racer + (g_fx_charge ? 8 : 0)];
    const FxProfile* P = &g_fx_profile[profile];
    if (boosting) {
        if (!R->last_boost || step - R->last_boost > 3) R->start = step;  /* a new boost: the burst plays once */
        R->last_boost = step;
    } else if (!R->last_boost || step - R->last_boost > FX_RELEASE_STEPS) {
        return 1;
    }
    unsigned long long fr = gx_frames_presented();
    if (step != R->sub_step) { R->sub_step = step; R->sub = 0.0f; }
    else if (fr != R->last_frame) R->sub = fminf(R->sub + 0.34f, 0.95f);
    R->last_frame = fr;
    /* steps since this boost began; the charge aura plays at 40 % speed (slow, heavy) */
    const float now = ((float)(step - R->start) + R->sub) * (g_fx_charge ? 0.4f : 1.0f);
    const float emit_end = boosting ? now : (float)(R->last_boost - R->start) + 0.5f;  /* nothing new after it ends */
    GxFrame* f = frame();
    for (uint32_t li = 0; li < g_fx.nlayer; li++) {
        const float* L = g_fx.layer[li];
        const FxMesh* M = &g_fx.mesh[(int)L[1]];
        const float interval = L[3], life = L[5], delay = L[8];
        const int count = (int)L[4], impact = L[0] != 0.0f;
        if (g_fx_charge && impact) continue;
        float last = fminf(now, emit_end) - delay;
        if (L[7] > 0) last = fminf(last, L[7] - 0.001f);
        if (last < 0) continue;
        int n1 = (int)floorf(last / interval), n0 = (int)ceilf((now - delay - life) / interval);
        if (n0 < 0) n0 = 0;
        if (n1 < n0) continue;
        if (n1 - n0 > 40) n0 = n1 - 40;
        const uint32_t need = (uint32_t)(n1 - n0 + 1) * (uint32_t)count * M->n;
        if (f->nverts + need > f->cap_verts) gx_decode_sync();
        f->verts = grow(f->verts, &f->cap_verts, f->nverts + need, sizeof *f->verts);
        f->idx = grow(f->idx, &f->cap_idx, f->nidx + need, sizeof *f->idx);
        const uint32_t first = f->nidx;
        float root[3][3], emitter[3][3];
        fx_euler(root, L + 81);
        fx_euler(emitter, L + 12);
        for (int n = n0; n <= n1; n++) {
            for (int k = 0; k < count; k++) {
                uint32_t seed = (racer * 977u + li * 131u + (uint32_t)k * 31u) * 2654435761u + (uint32_t)n * 40503u +
                                R->start * 7919u;
                float lifetime = life * (1.0f + L[6] * aura_hash(seed + 5));
                float age = now - delay - (float)n * interval;
                if (age < 0 || age >= lifetime) continue;
                float alpha = fx_curve(L + 36, (int)L[35], 2, 0, age);
                float lum = L[30] * (L[85] > 0 ? fx_curve(L + 86, (int)L[85], 2, 0, age) : 1.0f);
                float scale[3], rot[3], elem[3][3];
                for (int a = 0; a < 3; a++) {
                    scale[a] = L[15 + a] * fx_curve(L + 53, (int)L[52], 4, a, age);
                    rot[a] = L[18 + a] * (1.0f + L[21 + a] * (2.0f * aura_hash(seed + 11 + (uint32_t)a) - 1.0f)) +
                             L[24 + a] * age;
                }
                fx_euler(elem, rot);
                float rgb[3] = {L[27], L[28], L[29]};
                fx_palette(rgb, P->palette);
                /* the source is bright (emissive) colour for a bloom pass; here it is added to the picture, so it
                 * is brought into range without losing the layer's hue */
                {   /* brightness from the layer's emissive strength; very strong layers burn towards white, as
                     * the bloom of the original look does */
                    float peak = fmaxf(rgb[0], fmaxf(rgb[1], rgb[2])), power = peak * lum * P->gain;
                    float bright = 0.55f + 0.45f * (1.0f - expf(-1.6f * power));
                    float white = fminf(fmaxf((power - 1.5f) / 20.0f, 0.0f), 0.28f);
                    for (int a = 0; a < 3; a++) {
                        float c = peak > 0 ? rgb[a] / peak : 0.0f;
                        rgb[a] = bright * (c + (1.0f - c) * white);
                    }
                }
                if (alpha <= 0.003f) continue;
                if (impact) alpha *= 0.8f;
                for (uint32_t v = 0; v < M->n; v++) {
                    const float* s = M->v + (size_t)v * 5;
                    const uint8_t* c = M->c + (size_t)v * 4;
                    float p[3] = {s[0] * scale[0], s[1] * scale[1], s[2] * scale[2]};
                    fx_apply(p, elem, p);
                    fx_apply(p, emitter, p);
                    /* the start burst sits on the body, not ahead of it (user, 2026-12-10): its own forward
                     * offsets (up to 3 units for the ring) are left out */
                    for (int a = 0; a < (impact ? 2 : 3); a++) p[a] += L[9 + a];
                    fx_apply(p, root, p);
                    f->idx[f->nidx++] = f->nverts;
                    GxVertex* o = &f->verts[f->nverts++];
                    memset(o, 0, sizeof *o);
                    /* racer model space: +z is his front. The domes' closed end leads and the tube trails behind
                     * him (user screenshots, 2026-12-10: turned the other way the cap sat at his back). */
                    o->pos[0] = P->pos[0] + P->scale * (p[0] + L[78]);
                    o->pos[1] = P->pos[1] + P->scale * (p[1] + L[79]);
                    o->pos[2] = P->pos[2] + P->scale * (p[2] + (impact ? 0.45f : L[80]));
                    if (g_fx_charge) {
                        /* A standing flame of power (user, 2026-12-17: "Dragon Ball Z like aura, nice and slow
                         * but intense", and no spinning round the character): the effect's length, which streams
                         * behind a boosting racer, is stood upright, so its pieces rise from the feet and taper
                         * above the head; its width wraps the body. Nothing turns: the motion is the pieces' own
                         * growth and fade, at the slowed clock, plus a slow swell. */
                        float x = p[0] + L[78], y = p[1] + L[79], z = p[2] + L[80];
                        float rise = fabsf(z);                                   /* its whole length goes up */
                        float h = tanhf(rise * 0.62f);                           /* 0 at the feet .. 1 at the tip */
                        float swell = 1.0f + 0.07f * sinf(now * 0.16f + (float)li * 1.7f);
                        float wide = 1.05f * swell * (1.0f - 0.62f * h * h);     /* a flame: narrow at the top */
                        o->pos[0] = wide * x;
                        o->pos[2] = wide * y;
                        o->pos[1] = -0.05f + 2.45f * h;
                    }
                    o->nrm[1] = 1.0f;
                    o->tex[0][0] = s[3] * L[31] + L[33];
                    o->tex[0][1] = s[4] * L[32] + L[34];
                    for (int a = 0; a < 3; a++) o->col[0][a] = rgb[a] * (float)c[a] / 255.0f;
                    /* the source blends these layers over the picture; added light needs more of it to read */
                    float av = (g_fx_charge ? 3.0f : 2.0f) * alpha * (float)c[3] / 255.0f;  /* the charge aura reads a bit stronger */
                    o->col[0][3] = av > 1.0f ? 1.0f : av;
                }
            }
        }
        if (f->nidx > first) aura_submit(f, transform, first, g_fx.tex[(int)L[2]], 0);
    }
    return 1;
}
