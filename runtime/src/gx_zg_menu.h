/* Zero Gravity's Course Select (zg_menu.c) put into the picture, part of gx_render.c: its triangles go out as draws of the
 * game's own flat menu pieces with our pictures, so every renderer and every screen mode takes them as it takes the HUD. */
#include "zg_menu.h"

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
