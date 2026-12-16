/* One atlas, one additive draw per foot. The five marker axes are in the
 * exact same bind space as the rigid part of the shoe, including Super's
 * ankle transform. No history of world-space points survives a teleport. */
static void jet_quad(AuraCtx* ctx, const float* origin, const float* axis, const float* across,
                     float length, float width, const float* color, float gain, int tile) {
    uint32_t first = ctx->f->nverts;
    int size = tile < 64 ? 32 : 128;
    int x = tile < 64 ? (tile % 8)*32 : (tile-64)*128;
    int y = tile < 64 ? (tile / 8)*32 : 256;
    for (int v = 0; v < 4; ++v) {
        int right = v == 1 || v == 2, tip = v >= 2;
        float p[3], w = (right ? width : -width);
        float along = tip ? length : 0;
        if (tile >= 64) along -= length*.5f;
        else w *= tip ? .64f : 1;
        for (int k = 0; k < 3; ++k) p[k] = origin[k] + axis[k]*along + across[k]*w;
        aura_put(ctx, p, color, gain * (tile < 64 && tip ? .30f : 1));
        GxVertex* vert = &ctx->f->verts[first + v];
        vert->tex[0][0] = (x + (right ? size-1.0f : 1.0f))/256;
        vert->tex[0][1] = (y + (tip ? 1.0f : size-1.0f))/512;
    }
    aura_quad(ctx, first);
}

/* palette: 0 Shadow's own colours, 1 Super gold, 2 Sonic blue (the boost aura's fx_palette, so the shades match) */
static void fx_palette(float rgb[3], int palette);
static void draw_effect_jets(const uint32_t* matrix, unsigned mode, int palette) {
    const JetProfile* p = gear_jet_profile();
    unsigned side = mode & 1u, tick = mode >> 24;
    const float (*points)[3] = gear_air_jets(side);
    float energy = ((mode >> 8) & 255) / 255.0f, dust = ((mode >> 16) & 255) / 255.0f;
    if (!p || !points || energy <= 0) return;
    static int tex = -1;
    if (tex < 0) {
        uint8_t* rgba = malloc(sizeof p->mask * 4);
        if (!rgba) return;
        memset(rgba, 255, sizeof p->mask * 4);
        for (size_t i = 0; i < sizeof p->mask; ++i) rgba[4*i+3] = p->mask[i];
        tex = gx_texture_from_rgba(256, 512, rgba);
        /* GX owns the decoded pixels. */
        if (tex < 0) return;
    }
    GxFrame* f = frame();
    enum { MAX_QUADS = 5 * 3 + 2 };
    if (f->nverts + MAX_QUADS*4 > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + MAX_QUADS*4, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + MAX_QUADS*6, sizeof *f->idx);
    uint32_t first = f->nidx;
    AuraCtx ctx = {{0}, {1,1,1}, 1, f};
    float m[12], right[3], up[3];
    memcpy(m, matrix, sizeof m);
    for (int k = 0; k < 3; ++k) {
        float scale = sqrtf(m[k]*m[k]+m[k+4]*m[k+4]+m[k+8]*m[k+8]);
        if (!(scale > 1e-6f)) return;
        right[k] = m[k]/scale; up[k] = m[k+4]/scale;
    }
    float warm[3] = {1, .78f, .32f}, cool[3], glow[3] = {.5f*(p->color[2][0]+p->color[3][0]),
                     .5f*(p->color[2][1]+p->color[3][1]), .5f*(p->color[2][2]+p->color[3][2])};
    memcpy(cool, p->color[1], sizeof cool);
    if (palette) { fx_palette(warm, palette); fx_palette(cool, palette); fx_palette(glow, palette); }
    for (int j = 0; j < 5; ++j) {
        const float* a = p->axis[side][j];
        float u[3] = {1,0,0}, v[3] = {0, a[2], -a[1]};
        int t = (int)(tick * (16.f / (60*p->life[0]))) + j*13 + side*23;
        int second = (int)(tick * (16.f / (60*p->life[1]))) + j*13 + side*23 + 19;
        t &= 63;
        float flow = .90f + .10f*sinf(t*0.78539816f);
        /* flames-only (Sonic): longer and brighter, so they read over his own blue boost aura */
        const float big = mode & JET_ONLY ? 1.4f : 1, hot_gain = mode & JET_ONLY ? 1.6f : 1;
        float len = (.070f + .36f*energy) * flow * big;
        float w = (.037f + .033f*energy) * big;
        float hot[3];
        for (int k = 0; k < 3; ++k) hot[k] = .46f*p->color[0][k]+.54f*warm[k];
        if (palette) fx_palette(hot, palette);
        jet_quad(&ctx, points[j], a, u, len, w, hot, energy*2.1f*hot_gain, t);
        jet_quad(&ctx, points[j], a, v, len*.84f, w, cool, energy*1.6f*hot_gain, second & 63);
        float size = w*1.18f;
        float center[3];
        for (int k = 0; k < 3; ++k) center[k] = points[j][k] + a[k]*.022f;
        jet_quad(&ctx, center, up, right, size*2, size, warm, energy*1.35f*hot_gain, 64);
        if (j == 2) {
            /* The extra third-outlet point light is a local halo, with no scene lights. */
            jet_quad(&ctx, center, up, right, size*4.4f, size*2.2f, glow, energy*.72f, 64);
        }
    }
    if (dust > 0) {
        const float tint[3] = {.78f,.72f,.62f};
        jet_quad(&ctx, points[0], up, right, .12f, .10f, tint, dust*.36f, 65);
    }
    aura_submit(f, matrix, first, tex, 0);
}
