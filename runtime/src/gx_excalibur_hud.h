/* Sonic with Excalibur on the one-player race screen, part of gx_render.c (user, 2026-12-27). The level panel and its "Lv." are one piece
 * of the HUD sheet (12 indices): the panel is cut off the piece, and while he is blue a taller one of our own stands there, lettered like the
 * HUD: "Hits left" and under it "Until SUPER", the last word in gold with a gleam and sparkles, as the boost bar has as Super. */
int excalibur_blue(uint32_t racer);
int excalibur_changed(uint32_t racer);

enum { XH_W = 82, XH_H = 32, XH_SW = 45, XH_SH = 15, XH_S = 6, XH_FRAMES = 16 };  /* HUD pixels, texels a pixel, the word's pictures */
typedef struct { char ch; float adv; int n; float b[5][4]; } HudGlyph;  /* boxes x0 y0 x1 y1 before the slant; capitals 10 high */
static const HudGlyph k_hud_glyph[] = {
    {'H', 9.8f, 3, {{0, 0, 2.4f, 10}, {6.2f, 0, 8.6f, 10}, {0, 4, 8.6f, 5.9f}}},
    {'i', 3.7f, 2, {{0, 0, 2.4f, 1.6f}, {0, 2.7f, 2.4f, 10}}},
    {'l', 3.7f, 1, {{0, 0, 2.4f, 10}}},
    {'t', 6.6f, 3, {{.9f, .5f, 3.3f, 10}, {0, 2.7f, 5.6f, 4.4f}, {.9f, 8.2f, 5.6f, 10}}},
    {'s', 8.1f, 5, {{0, 2.7f, 7, 4.2f}, {0, 2.7f, 2.3f, 6.9f}, {0, 5.5f, 7, 7.1f}, {4.7f, 5.5f, 7, 10}, {0, 8.4f, 7, 10}}},
    {'e', 8.3f, 5, {{0, 2.7f, 7.2f, 4.2f}, {0, 2.7f, 2.3f, 10}, {4.9f, 2.7f, 7.2f, 7}, {0, 5.6f, 7.2f, 7}, {0, 8.4f, 7.2f, 10}}},
    {'f', 6.2f, 3, {{.9f, 0, 3.3f, 10}, {.9f, 0, 5.6f, 1.8f}, {0, 2.7f, 5.4f, 4.4f}}},
    {'n', 8.3f, 3, {{0, 2.7f, 2.3f, 10}, {0, 2.7f, 7.2f, 4.5f}, {4.9f, 2.7f, 7.2f, 10}}},
    {'U', 9.8f, 3, {{0, 0, 2.4f, 10}, {6.2f, 0, 8.6f, 10}, {0, 8, 8.6f, 10}}},
    {'S', 9.4f, 5, {{0, 0, 8.2f, 2}, {0, 0, 2.4f, 5.9f}, {0, 4, 8.2f, 5.9f}, {5.8f, 4, 8.2f, 10}, {0, 8, 8.2f, 10}}},
    {'P', 9.4f, 4, {{0, 0, 2.4f, 10}, {0, 0, 8.4f, 2}, {6, 0, 8.4f, 6.3f}, {0, 4.4f, 8.4f, 6.3f}}},
    {'E', 8.8f, 4, {{0, 0, 2.4f, 10}, {0, 0, 7.8f, 2}, {0, 4, 7.4f, 5.9f}, {0, 8, 7.8f, 10}}},
    {'R', 9.4f, 5, {{0, 0, 2.4f, 10}, {0, 0, 8.4f, 2}, {6, 0, 8.4f, 6.3f}, {0, 4.4f, 8.4f, 6.3f}, {5.6f, 5.9f, 8.2f, 10}}},
    {' ', 3.4f, 0, {{0}}}};
/* how much of the point (u, v) a word covers; it starts at x, y and is `size` times 10 high */
static float hud_word(const char* w, float x, float y, float size, float u, float v) {
    const float b = (v - y) / size, a = (u - x) / size - (10.0f - b) * 0.2f;
    float at = 0, in = -9.0f;
    for (; *w; w++)
        for (unsigned g = 0; g < sizeof k_hud_glyph / sizeof k_hud_glyph[0]; g++) {
            const HudGlyph* G = &k_hud_glyph[g];
            if (G->ch != *w) continue;
            for (int k = 0; k < G->n; k++) {  /* rounded boxes */
                const float* B = G->b[k], r = 0.6f;
                const float dx = fabsf(a - at - 0.5f * (B[0] + B[2])) - 0.5f * (B[2] - B[0]) + r, dy = fabsf(b - 0.5f * (B[1] + B[3])) - 0.5f * (B[3] - B[1]) + r;
                in = fmaxf(in, r - (dx > 0 && dy > 0 ? sqrtf(dx * dx + dy * dy) : fmaxf(dx, dy)));
            }
            at += G->adv;
            break;
        }
    return fminf(1.0f, fmaxf(0.0f, in * size * XH_S * 0.7f + 0.5f));
}
static float hud_star(float u, float v, float x, float y, float r) {  /* a four-pointed sparkle */
    if (r <= 0.0f) return 0.0f;
    const float dx = fabsf(u - x) / r, dy = fabsf(v - y) / r;
    return fminf(1.0f, fmaxf(0.0f, 1.0f - (sqrtf(dx) + sqrtf(dy))) * 3.0f);
}
/* k < 0: the panel with the teal words; else picture k of the gold word */
static int hits_texture(int k) {
    static int tex[XH_FRAMES + 1], tried[XH_FRAMES + 1];
    const int id = k < 0 ? XH_FRAMES : k, W = (k < 0 ? XH_W : XH_SW) * XH_S, H = (k < 0 ? XH_H : XH_SH) * XH_S;
    if (tried[id]) return tex[id];
    tried[id] = 1;
    tex[id] = -1;
    uint8_t* px = malloc((size_t)(W * H) * 4u);
    if (!px) return -1;
    static const float spot[4][3] = {{5, 4.5f, 0}, {31, 11, 4}, {18, 3.5f, 8}, {41, 5, 12}};  /* place, picture they shine in */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const float u = ((float)x + 0.5f) / XH_S, v = ((float)y + 0.5f) / XH_S;
            uint8_t* p = px + 4 * (y * W + x);
            if (k < 0) {
                const float a = fmaxf(hud_word("Hits left", 5, 4, 1.0f, u, v), hud_word("Until", 4, 18.5f, 0.86f, u, v));
                p[0] = (uint8_t)(3.0f + 95.0f * a); p[1] = (uint8_t)(32.0f + 173.0f * a); p[2] = (uint8_t)(40.0f + 172.0f * a); p[3] = 255;
                continue;
            }
            const float a = hud_word("SUPER", 1, 3, 0.86f, u, v), deep = fminf(1.0f, fmaxf(0.0f, (v - 3.0f) / 8.6f));
            const float gleam = fmaxf(0.0f, 1.0f - fabsf(u + 0.5f * v - ((float)k / XH_FRAMES * 76.0f - 12.0f)) / 5.0f);
            float star = 0;
            for (int q = 0; q < 4; q++) {
                const int d = ((k - (int)spot[q][2]) % XH_FRAMES + XH_FRAMES) % XH_FRAMES;
                star = fmaxf(star, hud_star(u, v, spot[q][0], spot[q][1], d < 6 ? 5.0f * sinf(3.14159f * ((float)d + 0.5f) / 6.0f) : 0.0f));
            }
            const float white = fmaxf(star, gleam * 0.85f), c[3] = {255.0f, 226.0f - 74.0f * deep, 84.0f - 66.0f * deep};
            for (int n = 0; n < 3; n++) p[n] = (uint8_t)(c[n] + (255.0f - c[n]) * white);
            p[3] = (uint8_t)(255.0f * fmaxf(a, star));
        }
    tex[id] = gx_texture_from_rgba((uint32_t)W, (uint32_t)H, px);
    if (tex[id] < 0) free(px);
    return tex[id];
}
static void excalibur_hud_frame(GxFrame* f) {
    const int blue = excalibur_blue(GAME_PLAYERS), gold = excalibur_changed(GAME_PLAYERS);
    if ((!blue && !gold) || netplay_in_session()) return;
    int cu = -1, ct = -1, si = -1, plate = -1;
    float pb[4] = {0}, anchor = 0, alpha = 1;
    VoteBase base = {-1};
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0 || f->unis[cu].xfr[0x26] == 0 || !vote_tex_size(c, 512, 512)) continue;
        float u0, v0, u1, v1;
        if (c->b == 12) {
            vote_uv(f, c, &u0, &v0, &u1, &v1);
            if (fabsf(u0 - 0.1445f) > 0.003f || fabsf(v0 - 0.1641f) > 0.003f || fabsf(u1 - 0.4844f) > 0.003f || fabsf(v1 - 0.3008f) > 0.003f) continue;
            if (plate >= 0) return;  /* a split screen */
            plate = (int)i;
            ov_bbox(f, c, &f->unis[cu], &f->xtabs[ct], pb);
            const GxVertex* v = &f->verts[f->idx[c->a]];
            anchor = v->nrm[3]; alpha = v->col[0][3];
            {  /* its lowest 22 of 70 rows are the level panel */
                float top = 0, low = 0;
                for (int k = 0; k < 12; k++) {
                    const GxVertex* w = &f->verts[f->idx[c->a + (uint32_t)k]];
                    if (fabsf(w->tex[0][1] - v0) < 1e-4f) top = w->pos[1];
                    if (fabsf(w->tex[0][1] - v1) < 1e-4f) low = w->pos[1];
                }
                for (int k = 0; k < 12; k++) {
                    GxVertex* w = &f->verts[f->idx[c->a + (uint32_t)k]];
                    if (fabsf(w->tex[0][1] - v1) > 1e-4f || w->pos[1] != low) continue;
                    w->pos[1] = low + (top - low) * 22.0f / 70.0f;
                    w->tex[0][1] = v1 - 22.0f / 512.0f;
                }
            }
            if (gold) return;
        } else if (plate >= 0 && base.cmd < 0 && c->b == 6) {  /* the next plain piece: the picture is drawn as it is */
            float b[4];
            uint32_t first;
            if (!bg_own_quad(f, c, &first)) continue;
            ov_bbox(f, c, &f->unis[cu], &f->xtabs[ct], b);
            vote_uv(f, c, &u0, &v0, &u1, &v1);
            base = (VoteBase){(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1};
        }
    }
    const int insert = plate + 1, panel = hits_texture(-1), word = hits_texture((int)(ld32(0x8021BB64u) / 4u % XH_FRAMES));
    if (plate < 0 || base.cmd < 0 || panel < 0 || word < 0) return;
    const float ux = (pb[1] - pb[0]) / 174.0f, uy = (pb[3] - pb[2]) / 70.0f, tint[4] = {1, 1, 1, alpha};
    const __typeof__(g_gauge_anchor) was = g_gauge_anchor;
    g_mode_nlater = 0;
    g_gauge_anchor = (__typeof__(g_gauge_anchor))anchor;
    for (int k = 0; k < 2; k++) {
        const float x0 = pb[0] + (k ? 35.0f : 1.0f) * ux, x1 = x0 + (float)(k ? XH_SW : XH_W) * ux, y1 = pb[3] - (k ? 63.5f : 48.0f) * uy, y0 = y1 - (float)(k ? XH_SH : XH_H) * uy;
        const float bl[2] = {x0, y0}, br[2] = {x1, y0}, tl[2] = {x0, y1}, tr[2] = {x1, y1};
        g_gauge_tex = k ? word : panel;
        gauge_quad(f, &base, bl, br, tl, tr, tint);
    }
    g_gauge_tex = -1;
    g_gauge_anchor = was;
    const unsigned n = g_mode_nlater;
    if (!n) return;
    const uint32_t ntail = f->ncmds - (uint32_t)insert;
    GxCmd* tail = malloc(sizeof(GxCmd) * (ntail ? ntail : 1));
    if (!tail) { g_mode_nlater = 0; return; }
    memcpy(tail, f->cmds + insert, sizeof(GxCmd) * ntail);
    f->ncmds = (uint32_t)insert;
    mode_emit(f, NULL, n);
    f->cmds = grow(f->cmds, &f->cap_cmds, f->ncmds + ntail, sizeof(GxCmd));
    memcpy(f->cmds + f->ncmds, tail, sizeof(GxCmd) * ntail);
    f->ncmds += ntail;
    free(tail);
}
