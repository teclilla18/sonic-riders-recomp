/* gx_render.c: the "CPU Difficulty" button of cpu_menu.c, made of the menu's own pieces of the same frame */
#include "cpu_menu.h"
static void cpu_menu_dump(GxFrame* f, int screen, int on) {  /* SR_CPUMENUDUMP=1 (tests): every flat quad of the screen, once a second */
    static int want = -1; static unsigned n;
    if (want < 0) want = getenv("SR_CPUMENUDUMP") != NULL;
    if (!want || n++ % 60) return;
    int cu = -1, ct = -1;
    rt_log("[cpumenu] screen %d on %d", screen, on);
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0) continue;
        float b[4], u0, v0, u1, v1;
        ov_bbox(f, c, u, &f->xtabs[ct], b);
        vote_uv(f, c, &u0, &v0, &u1, &v1);
        GxTexture* t = gx_texture_get(c->tex[0]);
        const GxVertex* v = &f->verts[f->idx[c->a]];
        rt_log("[cpumenu] cmd %u idx %u tex %d %dx%d px x %.1f..%.1f y %.1f..%.1f uv %.3f,%.3f-%.3f,%.3f col %.2f %.2f %.2f %.2f", i, c->b, (int)c->tex[0],
               t ? (int)t->game_w : 0, t ? (int)t->game_h : 0, (b[0] + 1) * 320, (b[1] + 1) * 320, (1 - b[3]) * 240, (1 - b[2]) * 240, u0, v0, u1, v1,
               v->col[0][0], v->col[0][1], v->col[0][2], v->col[0][3]);
    }
}
/* a piece again, moved by dy, its colour times k (rgb) and a (alpha) */
static void cpu_menu_again(GxFrame* f, const VoteBase* B, float dy, float k, float a) {
    const float col[4] = {k, k, k, a};
    vote_copy(f, B, B->b[0], B->b[1], B->b[2] - dy / 240.0f, B->b[3] - dy / 240.0f, B->u0, B->v0, B->u1, B->v1, -1, col);
}
static int cpu_menu_word(int which, float* wide) {  /* 0-3 the levels, 4 the name, 5-7 the Items switch: the menu's own letters, made once */
    static const char* const text[8] = {"Original", "Hard", "Expert", "Unfair", "CPU Difficulty", "Items", "ON", "OFF"};
    static int tex[8]; static float w[8];
    if (!tex[which]) {
        int menu_dynamic_word(uint8_t* out, const char* text);
        uint8_t* px = calloc(196 * 24, 4);
        if (!px || !menu_dynamic_word(px, text[which])) { free(px); return -1; }
        {   /* the letters' cells hold the top of the next line's letters (a dash under every i), and the menu's own words have a stronger
             * dark edge: keep the letters, make the edge anew */
            static uint8_t ink[24][196];
            for (int y = 0; y < 24; y++) for (int x = 0; x < 196; x++) ink[y][x] = y < 19 && px[4 * (196 * y + x)] ? px[4 * (196 * y + x) + 3] : 0;
            for (int y = 0; y < 24; y++) for (int x = 0; x < 196; x++) {
                int edge = 0;
                for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) {
                    if (y + dy < 0 || y + dy > 23 || x + dx < 0 || x + dx > 195) continue;
                    const int r = dx * dx + dy * dy, a = r <= 2 ? ink[y + dy][x + dx] : r <= 5 ? ink[y + dy][x + dx] / 2 : 0;
                    if (a > edge) edge = a;
                }
                uint8_t* q = px + 4 * (196 * y + x);
                q[0] = q[1] = q[2] = ink[y][x]; q[3] = (uint8_t)(ink[y][x] > edge ? ink[y][x] : edge);
            }
        }
        for (int y = 0; y < 24; y++) for (int x = 0; x < 196; x++) if (px[4 * (196 * y + x) + 3] && (float)x > w[which]) w[which] = (float)x;
        tex[which] = gx_texture_from_rgba(196, 24, px) + 1;  /* keeps px */
    }
    *wide = w[which];
    return tex[which] - 1;
}
static void cpu_menu_frame(GxFrame* f) {
    int on = 0, level = 0, screen = cpu_menu_state(&on, &level);
    if (!screen) return;
    int items_lit = 0, items_value = 0;
    const int items = (screen == 2 || screen == 3) && cpu_menu_items(&items_lit, &items_value), mine = on == 1;
    cpu_menu_dump(f, screen, on);
    enum { MOST = 40 };
    VoteBase part[MOST]; int what[MOST];                   /* what: 0 only moved, 1 plate / 2 word of the row that is dimmed, 3 its glow */
    unsigned n = 0; int insert = -1, cu = -1, ct = -1, si = -1;
    VoteBase plate = {-1}, word = {-1};
    float top = 1000;                                       /* screen 4: Mode Select's first row */
    float lift = screen == 2 ? -34.0f : screen == 3 ? (items ? -38.0f : -19.0f) : 0.0f;   /* the Story menu: two rows of ours under the game's */
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0 || c->b != 6) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0) continue;
        VoteBase me = {(int)i, si};
        ov_bbox(f, c, u, &f->xtabs[ct], me.b);
        vote_uv(f, c, &me.u0, &me.v0, &me.u1, &me.v1);
        const float x0 = (me.b[0] + 1) * 320, x1 = (me.b[1] + 1) * 320, y0 = (1 - me.b[3]) * 240, y1 = (1 - me.b[2]) * 240;
        const int flat = !gx_texture_get(c->tex[0]);
        int k = -1;
        if (screen == 1) {
            if (vote_tex_size(c, 256, 128) && vote_near(me.v0, 0.523f) && vote_near(me.u1, 0.812f) && vote_near(me.v1, 0.773f)) k = 1, plate = me;
            else if (plate.cmd >= 0 && vote_tex_size(c, 512, 128) && vote_near(me.u1, 0.314f) && vote_near(me.v1, 0.195f)) k = 2, word = me;
            else if (plate.cmd >= 0 && flat && x0 > 400 && y0 > 190 && y1 < 242) k = 3;
            else if (x0 > 405 && y0 > 240 && y1 < 320 && (vote_tex_size(c, 512, 256) || vote_tex_size(c, 256, 128))) k = 0;  /* Best Lap */
        } else if (screen == 2) {
            const int inside = x0 > 0 && x1 < 415 && y0 > 235 && y1 < 370;
            if (inside && vote_tex_size(c, 512, 256) && vote_near(me.v0, 0.484f) && vote_near(me.u1, 0.316f) && y0 > 315) k = 1, plate = me;
            else if (inside && vote_tex_size(c, 512, 128) && vote_near(me.u1, 0.314f)) k = 2, word = me;
            else if (inside && x1 - x0 > 100 && (vote_tex_size(c, 512, 256) || vote_tex_size(c, 256, 128))) k = 0;           /* the box, the cups, the picture */
        } else if (screen == 4) {                           /* Mode Select: its rows stay as they are, but for the lit one while ours is chosen */
            const int inside = x0 > 36 && x1 < 300 && y0 > 95 && y1 < 350, lit = f->verts[f->idx[c->a]].col[0][0] > 0.9f;
            if (inside && vote_tex_size(c, 256, 32) && x1 - x0 > 250) {
                if (y0 < top) top = y0;
                if (lit || plate.cmd < 0) plate = me;
                if (on && lit) k = 1;
                insert = (int)i + 1;
            } else if (inside && vote_tex_size(c, 512, 512) && vote_near(me.u1, 0.383f)) {
                if (lit || word.cmd < 0) word = me;
                if (on && lit) k = 2;
                insert = (int)i + 1;
            } else if (inside && flat && y1 - y0 < 20 && x1 - x0 > 60) { insert = (int)i + 1; if (on) k = 3; }
        } else {
            const int inside = x0 > 40 && x1 < 312 && y0 > 185 && y1 < 275;
            const int lit = f->verts[f->idx[c->a]].col[0][0] > 0.9f;
            if (inside && vote_tex_size(c, 256, 32)) { k = lit ? 1 : 0; if (lit || plate.cmd < 0) plate = me; }
            else if (inside && vote_tex_size(c, 512, 512) && vote_near(me.u1, 0.383f)) { k = lit ? 2 : 0; word = me; }
            else if (inside && flat) k = 3;
            else if (items && flat && x0 > 30 && x1 < 325 && y0 > 150 && y1 < 300)   /* the box round the rows: 38 higher for the fourth */
                k = x1 - x0 > 250 && y1 - y0 > 100 ? 4 : y1 - y0 < 2.5f ? (y0 < 200 ? 5 : 6) : x1 - x0 < 2.5f ? 7 : -1;
        }
        if (k < 0 || n >= MOST) continue;
        what[n] = k; part[n++] = me; insert = (int)i + 1;
    }
    if (plate.cmd < 0 || word.cmd < 0) return;              /* the row has not slid in yet, or Rule Settings is open */
    float name_w, level_w;
    const int name = cpu_menu_word(4, &name_w), value = cpu_menu_word(level, &level_w);
    if (name < 0 || value < 0) return;
    float most = 0;                                         /* the longest level: the button keeps its size */
    for (int i = 0; i < 4; i++) { float w; if (cpu_menu_word(i, &w) < 0) return; if (w > most) most = w; }
    const float gap = 14.0f, before = screen == 1 ? 34.0f : screen == 2 ? 8.0f : 32.0f, after = screen == 1 ? 30.0f : screen == 2 ? 10.0f : 20.0f;
    const float text = (name_w + most) * 1.28f + gap;       /* as wide as the letters of "Rule Settings" */
    const float base = f->verts[f->idx[f->cmds[plate.cmd].a]].col[0][0], wbase = f->verts[f->idx[f->cmds[word.cmd].a]].col[0][0];
    const float dim = screen == 1 ? 0.58f : 0.19f, wdim = screen == 2 ? 0.19f : 0.58f, ndim = screen == 2 ? 0.42f : wdim, up = base > 0.01f ? 1.0f / base : 1.0f;
    const float px0 = (plate.b[0] + 1) * 320, px1 = (plate.b[1] + 1) * 320, py0 = (1 - plate.b[3]) * 240, py1 = (1 - plate.b[2]) * 240;
    /* ours: under Rule Settings; wide enough for the name and the level */
    const float x1 = screen == 2 ? px0 + before + text + after : screen == 4 ? 616.0f : px1, x0 = screen == 4 ? x1 - before - text - after : screen == 1 ? px1 - before - text - after : px0;
    const float y0 = screen == 4 ? top : screen == 1 ? py0 + 35.0f : screen == 2 ? py1 + lift + 11.0f : (py0 < 220.0f ? py0 + 76.0f : py0 + 38.0f) + lift, y1 = y0 + (py1 - py0);
    g_mode_nlater = 0;
    VoteBase glow[4]; unsigned nglow = 0;
    for (unsigned i = 0; i < n; i++) {
        const int k = what[i];
        if (on && k == 3) { if (nglow < 4) glow[nglow++] = part[i]; continue; }
        if (k >= 4) {
            const VoteBase* B = &part[i];
            const float white[4] = {1, 1, 1, 1};
            if (k == 4 || k == 7) vote_copy(f, B, B->b[0], B->b[1], VY(k == 4 ? 311.0f : 312.0f), VY(141.0f), 0, 0, 0, 0, -1, white);
            else cpu_menu_again(f, B, k == 5 ? -19.0f : 19.0f, 1.0f, 1.0f);
            continue;
        }
        cpu_menu_again(f, &part[i], k == 0 && screen == 1 ? 36.0f : lift, on && k == 1 ? dim : on && k == 2 ? wdim : 1.0f, 1.0f);
    }
    {   /* the plate: its two ends as they are, the middle as long as needed */
        const float c0 = (mine ? 1.0f : dim) * up, col[4] = {c0, c0, c0, 1.0f};
        const float w = px1 - px0, l = screen == 2 ? 20.0f : 60.0f, r = screen == 2 ? 20.0f : 50.0f, du = (plate.u1 - plate.u0) / w;
        const float ul = plate.u0 + l * du, ur = plate.u1 - r * du;
        vote_copy(f, &plate, VX(x0), VX(x0 + l), VY(y1), VY(y0), plate.u0, plate.v0, ul, plate.v1, -1, col);
        vote_copy(f, &plate, VX(x0 + l), VX(x1 - r), VY(y1), VY(y0), ul, plate.v0, ur, plate.v1, -1, col);
        vote_copy(f, &plate, VX(x1 - r), VX(x1), VY(y1), VY(y0), ur, plate.v0, plate.u1, plate.v1, -1, col);
    }
    {
        const float k = wbase > 0.01f ? 1.0f / wbase : 1.0f, c1 = (mine ? 1.0f : ndim) * k, col[4] = {c1, c1, c1, 1.0f}, val[4] = {k, k, k, 1.0f};
        const float left = x0 + before, room = x1 - after - left, sx = text > room ? 1.28f * (room - gap) / (text - gap) : 1.28f;
        const float ty = y0 + 0.5f * (y1 - y0) - 12.0f, vx = left + name_w * sx + gap;
        vote_copy(f, &word, VX(left), VX(left + 196.0f * sx), VY(ty + 24.0f), VY(ty), 0, 0, 1, 1, name, col);
        vote_copy(f, &word, VX(vx), VX(vx + 196.0f * sx), VY(ty + 24.0f), VY(ty), 0, 0, 1, 1, value, val);
    }
    /* the Items switch: the Story menu's fourth row, or a button right of CPU Difficulty on World Grand Prix's Track Select */
    float ix0 = x0, ix1 = x1, iy0 = y0 + 38.0f, iy1 = y1 + 38.0f;
    if (items) {
        float iw, vw, ow;
        const int iname = cpu_menu_word(5, &iw), ivalue = cpu_menu_word(items_value ? 6 : 7, &vw);
        if (iname >= 0 && ivalue >= 0 && cpu_menu_word(7, &ow) >= 0) {
            if (screen == 2) { ix0 = x1 + 8.0f; ix1 = ix0 + before + (iw + ow) * 1.28f + gap + after; iy0 = y0; iy1 = y1; }
            const float c0 = (on == 2 ? 1.0f : dim) * up, col[4] = {c0, c0, c0, 1.0f};
            const float w = px1 - px0, l = screen == 2 ? 20.0f : 60.0f, r = screen == 2 ? 20.0f : 50.0f, du = (plate.u1 - plate.u0) / w;
            const float ul = plate.u0 + l * du, ur = plate.u1 - r * du;
            vote_copy(f, &plate, VX(ix0), VX(ix0 + l), VY(iy1), VY(iy0), plate.u0, plate.v0, ul, plate.v1, -1, col);
            vote_copy(f, &plate, VX(ix0 + l), VX(ix1 - r), VY(iy1), VY(iy0), ul, plate.v0, ur, plate.v1, -1, col);
            vote_copy(f, &plate, VX(ix1 - r), VX(ix1), VY(iy1), VY(iy0), ur, plate.v0, plate.u1, plate.v1, -1, col);
            const float k = wbase > 0.01f ? 1.0f / wbase : 1.0f, c1 = (on == 2 ? 1.0f : ndim) * k, ncol[4] = {c1, c1, c1, 1.0f};
            const float vcol[4] = {k, items_value ? 0.95f * k : 0.8f * k, items_value ? 0.35f * k : 0.8f * k, 1.0f};   /* ON in yellow */
            const float left = ix0 + before, ty = iy0 + 0.5f * (iy1 - iy0) - 12.0f, vx = left + iw * 1.28f + gap;
            vote_copy(f, &word, VX(left), VX(left + 196.0f * 1.28f), VY(ty + 24.0f), VY(ty), 0, 0, 1, 1, iname, ncol);
            vote_copy(f, &word, VX(vx), VX(vx + 196.0f * 1.28f), VY(ty + 24.0f), VY(ty), 0, 0, 1, 1, ivalue, vcol);
        }
    }
    for (unsigned i = 0; i < nglow; i++) {                 /* the game's glow of the lit row on ours (or on the Items switch), over the words as in the game */
        const float ty0 = on == 2 ? iy0 : y0, tx0 = on == 2 ? ix0 : x0, tx1 = on == 2 ? ix1 : x1;
        const float gy0 = (1 - glow[i].b[3]) * 240 - py0 + ty0, gy1 = (1 - glow[i].b[2]) * 240 - py0 + ty0, white[4] = {1, 1, 1, 1};
        const float gx0 = (glow[i].b[0] + 1) * 320 - px0 + tx0, gx1 = (glow[i].b[1] + 1) * 320 - px1 + tx1;
        vote_copy(f, &glow[i], VX(gx0), VX(gx1), VY(gy1), VY(gy0), 0, 0, 0, 0, -1, white);
    }
    for (unsigned i = 0; i < n; i++) f->cmds[part[i].cmd].b = 0;  /* after the copies were taken */
    unsigned order[64], m = g_mode_nlater;
    if (m > 64) m = 64;
    for (unsigned i = 0; i < m; i++) order[i] = i;
    uint32_t ntail = f->ncmds - (uint32_t)insert;           /* right after the last piece: fades stay on top */
    GxCmd* tail = malloc(sizeof(GxCmd) * (ntail + 1u));
    if (!tail) { g_mode_nlater = 0; return; }
    memcpy(tail, f->cmds + insert, sizeof(GxCmd) * ntail);
    f->ncmds = (uint32_t)insert;
    mode_emit(f, order, m);
    f->cmds = grow(f->cmds, &f->cap_cmds, f->ncmds + ntail, sizeof(GxCmd));
    memcpy(f->cmds + f->ncmds, tail, sizeof(GxCmd) * ntail);
    f->ncmds += ntail;
    free(tail);
}
