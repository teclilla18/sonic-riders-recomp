/* Sonic with Excalibur on the one-player race screen, part of gx_render.c (user, 2026-12-27): "Hits" where the level panel says "Lv." while he
 * is blue, and no level panel as Excalibur Sonic. The panel and its "Lv." are one piece of the HUD sheet (12 indices): the word is covered by
 * a picture of our own in the panel's flat colour, lettered like the HUD, and the panel is cut off the piece. */
int excalibur_blue(uint32_t racer);
int excalibur_changed(uint32_t racer);

enum { XH_W = 52, XH_H = 19, XH_S = 4 };  /* the picture in HUD pixels, texels a pixel */
static int hits_texture(void) {
    static const float box[][4] = {  /* x0 y0 x1 y1, before the slant */
        {0, 0, 3.3f, 13}, {8.5f, 0, 11.8f, 13}, {0, 5.1f, 11.8f, 7.7f},                 /* H */
        {14, 0, 17.2f, 2}, {14, 3.4f, 17.2f, 13},                                       /* i */
        {20.2f, .8f, 23.4f, 13}, {19, 3.4f, 26.6f, 5.7f}, {20.2f, 10.7f, 26.6f, 13},    /* t */
        {28.4f, 3.2f, 38, 5.4f}, {28.4f, 3.2f, 31.4f, 9.3f}, {28.4f, 7, 38, 9.3f}, {35, 7, 38, 13}, {28.4f, 10.8f, 38, 13}};  /* s */
    static int tex = -1, tried;
    if (tex >= 0 || tried) return tex;
    tried = 1;
    uint8_t* px = malloc(XH_W * XH_S * XH_H * XH_S * 4);
    if (!px) return -1;
    for (int y = 0; y < XH_H * XH_S; y++)
        for (int x = 0; x < XH_W * XH_S; x++) {
            const float v = ((float)y + 0.5f) / XH_S - 3.0f, u = ((float)x + 0.5f) / XH_S - 5.0f - (13.0f - v) * 0.2f;
            float in = -9.0f;
            for (unsigned k = 0; k < sizeof box / sizeof box[0]; k++) {  /* rounded boxes */
                const float cx = 0.5f * (box[k][0] + box[k][2]), cy = 0.5f * (box[k][1] + box[k][3]), r = 0.7f;
                const float dx = fabsf(u - cx) - 0.5f * (box[k][2] - box[k][0]) + r, dy = fabsf(v - cy) - 0.5f * (box[k][3] - box[k][1]) + r;
                const float d = r - (dx > 0 && dy > 0 ? sqrtf(dx * dx + dy * dy) : fmaxf(dx, dy));
                if (d > in) in = d;
            }
            const float a = fminf(1.0f, fmaxf(0.0f, in * XH_S * 0.7f + 0.5f));
            uint8_t* p = px + 4 * (y * XH_W * XH_S + x);
            p[0] = (uint8_t)(3.0f + (98.0f - 3.0f) * a); p[1] = (uint8_t)(32.0f + (205.0f - 32.0f) * a); p[2] = (uint8_t)(40.0f + (212.0f - 40.0f) * a); p[3] = 255;
        }
    tex = gx_texture_from_rgba(XH_W * XH_S, XH_H * XH_S, px);
    if (tex < 0) free(px);
    return tex;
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
            if (gold) {  /* its lowest 22 of 70 rows are the level panel */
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
                return;
            }
        } else if (plate >= 0 && base.cmd < 0 && c->b == 6) {  /* the next plain piece: the picture is drawn as it is */
            float b[4];
            uint32_t first;
            if (!bg_own_quad(f, c, &first)) continue;
            ov_bbox(f, c, &f->unis[cu], &f->xtabs[ct], b);
            vote_uv(f, c, &u0, &v0, &u1, &v1);
            base = (VoteBase){(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1};
        }
    }
    const int tex = hits_texture(), insert = plate + 1;
    if (plate < 0 || base.cmd < 0 || tex < 0) return;
    const float ux = (pb[1] - pb[0]) / 174.0f, uy = (pb[3] - pb[2]) / 70.0f, x0 = pb[0] + 5.0f * ux, x1 = x0 + XH_W * ux, y1 = pb[3] - 50.0f * uy, y0 = y1 - XH_H * uy;
    const float bl[2] = {x0, y0}, br[2] = {x1, y0}, tl[2] = {x0, y1}, tr[2] = {x1, y1}, tint[4] = {1, 1, 1, alpha};
    const __typeof__(g_gauge_anchor) was = g_gauge_anchor;
    g_mode_nlater = 0;
    g_gauge_anchor = (__typeof__(g_gauge_anchor))anchor;
    g_gauge_tex = tex;
    gauge_quad(f, &base, bl, br, tl, tr, tint);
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
