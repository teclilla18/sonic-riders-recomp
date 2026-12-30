/* Zero Gravity's Course Select (zg_menu.c) put into the picture, part of gx_render.c: its triangles go out as draws of the
 * game's own flat menu pieces with our pictures, so every renderer and every screen mode takes them as it takes the HUD. */
#include "zg_menu.h"

/* words in the menu's own letters, with the strong dark edge of the menu's own words; the letters' cells also hold the top of the next line: cut off */
static int menu_word(int slot, const char* text, float* wide) {
    static int texs[4]; static float ws[4];
    int tex = texs[slot]; float w = ws[slot];
    if (!tex) {
        int menu_dynamic_word(uint8_t* out, const char* text);
        uint8_t* px = calloc(196 * 24, 4);
        static uint8_t ink[24][196];
        if (!px || !menu_dynamic_word(px, text)) { free(px); return -1; }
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
            if (q[3]) w = fmaxf(w, (float)x);
        }
        tex = texs[slot] = gx_texture_from_rgba(196, 24, px) + 1;       /* keeps px */
        ws[slot] = w;
    }
    *wide = w;
    return tex - 1;
}
/* "R Gravity Stages" on Track Select, under the track's name on a second plate like it (user, 2026-12-30, by a drawing: "in the game's own
 * textures"). It slides in and goes with the name; while the box with the track and its pair is open there, it is left out. */
static void zg_hint_frame(GxFrame* f) {
    if (!zg_menu_hint()) return;
    VoteBase plate = {-1}, name = {-1};
    int cu = -1, ct = -1, si = -1, insert = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0 || c->b != 6 || !vote_tex_size(c, 512, 256)) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0) continue;
        VoteBase me = {(int)i, si};
        ov_bbox(f, c, u, &f->xtabs[ct], me.b);
        vote_uv(f, c, &me.u0, &me.v0, &me.u1, &me.v1);
        if (vote_near(me.u0, 0.004f) && vote_near(me.v0, 0.484f) && me.b[1] > -0.98f) return;   /* the box's plates */
        if (vote_near(me.u0, 0.326f) && vote_near(me.v0, 0.484f)) { plate = me; insert = (int)i + 1; }
        else if (vote_near(me.u0, 0.625f) && me.b[2] > 0.0f) { name = me; insert = (int)i + 1; }
    }
    float wide;
    const int word = menu_word(1, "Gravity Stages", &wide), r = zg_menu_icon(2);
    if (plate.cmd < 0 || name.cmd < 0 || word < 0 || r < 0) return;
    static unsigned beat;
    const float lit = 0.88f + 0.12f * sinf((float)(beat++ % 360u) * 0.0698f), col[4] = {lit, lit, lit, 1.0f}, white[4] = {1, 1, 1, 1};
    const float x0 = (plate.b[0] + 1) * 320, x1 = (plate.b[1] + 1) * 320, y0 = (1 - plate.b[3]) * 240 + 46.0f, y1 = (1 - plate.b[2]) * 240 + 46.0f, mid = 0.5f * (y0 + y1) + 0.5f;
    const float left = x1 - 238.0f, h = 20.0f, w = h * 98.0f / 64.0f, sx = 1.02f;
#define ZX(x) ((x) / 320.0f - 1.0f)
#define ZY(y) (1.0f - (y) / 240.0f)
    g_mode_nlater = 0;
    vote_copy(f, &plate, ZX(x0), ZX(x1), ZY(y1), ZY(y0), plate.u0, plate.v0, plate.u1, plate.v1, -1, col);
    vote_copy(f, &name, ZX(left), ZX(left + w), ZY(mid + 0.5f * h), ZY(mid - 0.5f * h), 0, 0, 1, 1, r, white);
    vote_copy(f, &name, ZX(left + w + 6.0f), ZX(left + w + 6.0f + 196.0f * sx), ZY(mid + 13.0f), ZY(mid - 11.0f), 0, 0, 1, 1, word, white);
#undef ZX
#undef ZY
    unsigned order[8], m = g_mode_nlater;
    if (m > 8) m = 8;
    for (unsigned i = 0; i < m; i++) order[i] = i;
    const uint32_t ntail = f->ncmds - (uint32_t)insert;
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
static void zg_menu_frame(GxFrame* f) {
    if (!zg_menu_there()) return;
    ZgPicture pic;
    /* a piece of Track Select to copy the state of: textured, upright, drawn through the flat projection */
    int cu = -1, ct = -1, si = -1, last = -1;
    GxCmd state = {0}, draw = {0};
    static struct { int have; GxCmd state, draw; GxUniforms uni; GxXTab tab; GxVertex v; float r[8]; } keep;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0) continue;
        last = (int)i;
        if (c->b == 6 && vote_tex_size(c, 512, 128)) {            /* the game's own A and B, beside Select and Back in the title band */
            float u0, v0, u1, v1;
            vote_uv(f, c, &u0, &v0, &u1, &v1);
            if (u0 < 0.01f && u1 < 0.06f && u1 > 0.03f) zg_menu_button(v0 < 0.05f ? 0 : 1, c->tex[0], u0, v0, u1, v1);
        }
        if (c->b != 6 || !vote_tex_size(c, 512, 256)) continue;
        const GxXTab* xt = &f->xtabs[ct];
        const GxVertex v = f->verts[f->idx[c->a]];
        const uint32_t pm = ((uint32_t)v.pos[3] * 4) & 0xFFC;
        float r[8];
        for (uint32_t q = 0; q < 8; q++) {
            const uint32_t a = pm + q;
            r[q] = a / GX_XFM_CHUNK < GX_XFM_CHUNKS ? fbits(f->xchunks[(size_t)xt->xtab[a / GX_XFM_CHUNK] * GX_XFM_CHUNK + a % GX_XFM_CHUNK]) : 0.0f;
        }
        if (fabsf(r[0]) < 1e-9f || fabsf(r[5]) < 1e-9f || fabsf(fbits(u->xfr[0x20])) < 1e-9f || fabsf(fbits(u->xfr[0x22])) < 1e-9f) continue;
        keep.have = 1; state = f->cmds[si]; draw = *c; keep.v = v;
        memcpy(keep.r, r, sizeof r);
        keep.uni = *u;
    }
    if (!zg_menu_picture(&pic)) return;
    if (last < 0 || !keep.have || draw.type != GXC_DRAW) return;     /* no piece this frame: nothing to lay it on */
    const GxUniforms* un = &keep.uni;
    const float P0 = fbits(un->xfr[0x20]), P1 = fbits(un->xfr[0x21]), P2 = fbits(un->xfr[0x22]), P3 = fbits(un->xfr[0x23]), *r = keep.r;
    const uint32_t insert = (uint32_t)last + 1, ntail = f->ncmds - insert;
    GxCmd* tail = malloc(sizeof(GxCmd) * (ntail ? ntail : 1));
    if (!tail) return;
    memcpy(tail, f->cmds + insert, sizeof(GxCmd) * ntail);
    GxCmd now = f->cmds[0];
    int has_now = 0;
    for (uint32_t i = insert; i-- > 0;) if (f->cmds[i].type == GXC_STATE) { now = f->cmds[i]; has_now = 1; break; }
    f->ncmds = insert;
    uint32_t total = 0;
    for (uint32_t b = 0; b < pic.nb; b++) total += pic.b[b].count;
    if (f->nverts + total > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + total, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + total, sizeof *f->idx);
    *push_cmd(GXC_STATE) = state;
    for (uint32_t b = 0; b < pic.nb; b++) {
        const ZgBatch* q = &pic.b[b];
        if (q->tex < 0 || !q->count) continue;
        GxCmd c = draw;
        c.tex[0] = q->tex;
        c.a = f->nidx;
        c.b = q->count;
        for (uint32_t i = 0; i < q->count; i++) {
            const ZgVertex* s = &pic.v[q->first + i];
            GxVertex w = keep.v;
            const float nx = s->x / 320.0f - 1.0f, ny = 1.0f - s->y / 240.0f;
            float py = ((ny - P3) / P2 - r[4] * w.pos[0] - r[6] * w.pos[2] - r[7]) / r[5];
            const float px = ((nx - P1) / P0 - r[1] * py - r[2] * w.pos[2] - r[3]) / r[0];
            py = ((ny - P3) / P2 - r[4] * px - r[6] * w.pos[2] - r[7]) / r[5];
            w.pos[0] = px; w.pos[1] = py;
            w.tex[0][0] = s->u; w.tex[0][1] = s->v;
            for (int k = 0; k < 4; k++) w.col[0][k] = (float)s->c[k] / 255.0f;
            w.nrm[3] = (float)GX_ANCHOR_MIDDLE;
            f->verts[f->nverts] = w;
            f->idx[f->nidx++] = f->nverts++;
        }
        *push_cmd(GXC_DRAW) = c;
    }
    if (has_now) *push_cmd(GXC_STATE) = now;
    f->cmds = grow(f->cmds, &f->cap_cmds, f->ncmds + ntail, sizeof(GxCmd));
    memcpy(f->cmds + f->ncmds, tail, sizeof(GxCmd) * ntail);
    f->ncmds += ntail;
    free(tail);
}
