/* The question mark behind the last track of Track Select (random_stage.c), part of gx_render.c: the row's own pictures go over by one place and ours
 * comes in under the cursor; its name on the track's plate, no best lap, the right arrow lit while it is still to come. */
#include "random_stage.h"
#include "emerald_z_icon.h"
/* a word in the menu's own letters (196 x 24, wide = how much of it is used), drawn three times as fine, with the strong dark edge of the menu's own words;
 * the letters' cells also hold the top of the next line: cut off */
static int menu_word(int slot, const char* text, float* wide) {
    enum { W = 196, H = 24, K = 3, R = 5 };
    static int texs[4]; static float ws[4];
    if (!texs[slot]) {
        int menu_dynamic_word(uint8_t* out, const char* text);
        uint8_t* px = calloc(W * H, 4); uint8_t* out = calloc(W * H * K * K, 4); float* ink = calloc(W * H * K * K, sizeof(float));
        if (!px || !out || !ink || !menu_dynamic_word(px, text)) { free(px); free(out); free(ink); return -1; }
        for (int y = 0; y < H * K; y++) for (int x = 0; x < W * K; x++) {      /* between the letters' points, then their edge made sharp again */
            const float fx = fmaxf(0.0f, ((float)x + 0.5f) / K - 0.5f), fy = fmaxf(0.0f, ((float)y + 0.5f) / K - 0.5f);
            const int ix = (int)fx, iy = (int)fy;
            float a = 0;
            for (int q = 0; q < 4; q++) {
                const int u = ix + (q & 1), v = iy + (q >> 1);
                if (u >= W || v >= 19 || !px[4 * (W * v + u)]) continue;
                a += (float)px[4 * (W * v + u) + 3] / 255.0f * ((q & 1) ? fx - (float)ix : 1.0f - fx + (float)ix) * ((q >> 1) ? fy - (float)iy : 1.0f - fy + (float)iy);
            }
            a = fmaxf(0.0f, fminf(1.0f, (a - 0.40f) / 0.34f));
            ink[W * K * y + x] = a * a * (3.0f - 2.0f * a);
        }
        for (int y = 0; y < H * K; y++) for (int x = 0; x < W * K; x++) {
            float edge = 0;
            for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) {
                if (y + dy < 0 || y + dy >= H * K || x + dx < 0 || x + dx >= W * K) continue;
                edge = fmaxf(edge, ink[W * K * (y + dy) + x + dx] * fmaxf(0.0f, fminf(1.0f, (float)R - hypotf((float)dx, (float)dy) + 0.5f)));
            }
            uint8_t* q = out + 4 * (W * K * y + x);
            q[0] = q[1] = q[2] = (uint8_t)(255.0f * ink[W * K * y + x]); q[3] = (uint8_t)(255.0f * edge);
            if (q[3]) ws[slot] = fmaxf(ws[slot], (float)x / K);
        }
        free(px); free(ink);
        texs[slot] = gx_texture_from_rgba(W * K, H * K, out) + 1;       /* keeps out */
    }
    *wide = ws[slot];
    return texs[slot] - 1;
}
static float rs_seg(float x, float y, float ax, float ay, float bx, float by) {
    const float dx = bx - ax, dy = by - ay, t = fmaxf(0.0f, fminf(1.0f, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)));
    return hypotf(x - ax - t * dx, y - ay - t * dy);
}
static float rs_mark(float x, float y) {                    /* how far from the question mark's stroke, 1 = the tile's side: upright, all of it on the tile's middle line */
    enum { CX = 500, CY = 365, R = 150 };                   /* the bow, a true circle, of 1000 */
    const float cx = CX / 1000.0f, cy = CY / 1000.0f, r = R / 1000.0f, pi = 3.14159265f;
    float d = 1e9f, px = 0, py = 0;
    for (int i = 0; i <= 28; i++) {                         /* from the left end over the top to the lower right */
        const float a = pi + 1.25f * pi * (float)i / 28.0f, qx = cx + r * cosf(a), qy = cy + r * sinf(a);
        if (i) d = fminf(d, rs_seg(x, y, px, py, qx, qy));
        px = qx; py = qy;
    }
    const float ax = px, ay = py, by = ay + (ax - cx), ey = by + 0.055f;    /* on along the circle's direction, round into the upright stem */
    for (int i = 1; i <= 12; i++) {
        const float t = (float)i / 12.0f, u = 1.0f - t, qx = u * u * ax + (1.0f - u * u) * cx, qy = u * u * ay + 2.0f * u * t * by + t * t * ey;
        d = fminf(d, rs_seg(x, y, px, py, qx, qy));
        px = qx; py = qy;
    }
    return fminf(d - 0.052f, hypotf(x - cx, y - 0.780f) - 0.060f);
}
static int rs_tile(void) {
    enum { N = 168 };
    static int tex;
    if (tex) return tex - 1;
    uint8_t* px = malloc(N * N * 4);
    if (!px) return -1;
    for (int j = 0; j < N; j++) for (int i = 0; i < N; i++) {
        const float x = ((float)i + 0.5f) / N, y = ((float)j + 0.5f) / N;
        const float qx = fmaxf(fabsf(x - 0.5f) - 0.415f, 0.0f), qy = fmaxf(fabsf(y - 0.5f) - 0.415f, 0.0f), edge = hypotf(qx, qy) - 0.055f;   /* rounded as the others are */
        const float in = fmaxf(0.0f, fminf(1.0f, 0.5f - edge * N)), rim = fmaxf(0.0f, fminf(1.0f, 1.0f + (edge + 0.012f) * 60.0f));
        const float r = hypotf(x - 0.5f, y - 0.5f), glow = fmaxf(0.0f, 1.0f - 1.55f * r);
        float c[3] = {0.02f + 0.10f * glow, 0.10f + 0.42f * glow + 0.06f * (1 - y), 0.34f + 0.60f * glow + 0.08f * (1 - y)};
        const float ring = fmaxf(0.0f, 1.0f - fabsf(r - 0.395f) * 60.0f) * 0.28f + ((j / 3) & 1 ? 0.03f : 0.0f);      /* the menu's rings and lines */
        for (int k = 0; k < 3; k++) c[k] += ring * (k ? 1.0f : 0.5f);
        const float d = rs_mark(x, y), shade = fmaxf(0.0f, fminf(1.0f, 0.75f - rs_mark(x, y - 0.026f) * 34.0f)) * 0.55f;
        const float dark = fmaxf(0.0f, fminf(1.0f, 0.5f - (d - 0.026f) * N)), ink = fmaxf(0.0f, fminf(1.0f, 0.5f - d * N)), top = 1.0f - 0.42f * fmaxf(0.0f, fminf(1.0f, (y - 0.2f) / 0.62f));
        const float face[3] = {top, top * 1.0f, fminf(1.0f, top * 1.10f)}, line[3] = {0.01f, 0.03f, 0.12f};
        for (int k = 0; k < 3; k++) {
            c[k] *= 1.0f - shade;
            c[k] += (line[k] - c[k]) * dark;
            c[k] += (face[k] - c[k]) * ink;
            c[k] += (0.86f - c[k]) * rim * 0.8f;
            px[4 * (N * j + i) + k] = (uint8_t)(255.0f * fmaxf(0.0f, fminf(1.0f, c[k])));
        }
        px[4 * (N * j + i) + 3] = (uint8_t)(255.0f * in);
    }
    tex = gx_texture_from_rgba(N, N, px) + 1;               /* keeps px */
    return tex - 1;
}
/* the pieces made since g_mode_nlater was 0, put in at command `insert` */
static void rs_insert(GxFrame* f, int insert) {
    if (!g_mode_nlater) return;
    unsigned order[32], m = g_mode_nlater;
    if (m > 32) m = 32;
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
/* "Z Random" under the track's name, on a second plate like it (user, 2026-12-30): the shortcut of random_stage.c. It comes and goes with the name; not
 * while the box with a track and its pair is open there, nor on the question mark itself. */
static void random_hint_frame(GxFrame* f) {
    static int icon;
    int on;
    float gone, wide;
    if (!random_stage_state(&on, &gone) || on) return;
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
    if (!icon) {
        uint8_t* px = malloc(sizeof k_emerald_z_rgba);      /* gx_texture_from_rgba keeps it */
        if (px) { memcpy(px, k_emerald_z_rgba, sizeof k_emerald_z_rgba); icon = gx_texture_from_rgba(EMERALD_Z_W, EMERALD_Z_H, px) + 1; }
    }
    const int word = menu_word(1, "Random", &wide);
    if (plate.cmd < 0 || name.cmd < 0 || word < 0 || !icon) return;
    static unsigned beat;
    const float lit = 0.88f + 0.12f * sinf((float)(beat++ % 360u) * 0.0698f), col[4] = {lit, lit, lit, 1.0f}, white[4] = {1, 1, 1, 1};
    /* under the lowest plate there is: R Gravity Stages (zg_hint_frame, before this) keeps the place right under the name */
    const float down = 46.0f / 240.0f, mid = 0.5f * (plate.b[2] + plate.b[3]) - down - 0.5f / 240.0f;
    const float x0 = plate.b[1] - 238.0f / 320.0f, h = 17.0f, w = h * EMERALD_Z_W / EMERALD_Z_H / 320.0f, x1 = x0 + w + 7.0f / 320.0f, k = 1.12f;
    g_mode_nlater = 0;
    vote_copy(f, &plate, plate.b[0], plate.b[1], plate.b[2] - down, plate.b[3] - down, plate.u0, plate.v0, plate.u1, plate.v1, -1, col);
    vote_copy(f, &name, x0, x0 + w, mid - 0.5f * h / 240.0f, mid + 0.5f * h / 240.0f, 0, 0, 1, 1, icon - 1, white);
    vote_copy(f, &name, x1, x1 + 196.0f * k / 320.0f, mid - 14.0f / 240.0f, mid + 12.4f / 240.0f, 0, 0, 1, 1, word, white);
    rs_insert(f, insert);
}
static void random_stage_frame(GxFrame* f) {
    int on;
    float gone;
    if (!random_stage_state(&on, &gone)) return;
    VoteBase row[8], arrow = {-1}, name = {-1}, lap[12], plate = {-1};
    int nrow = 0, nlap = 0, cu = -1, ct = -1, si = -1, insert = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0 || c->b != 6) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0) continue;
        const int small = vote_tex_size(c, 256, 256), wide = vote_tex_size(c, 512, 256), digits = vote_tex_size(c, 256, 128);
        if (!small && !wide && !digits) continue;
        VoteBase me = {(int)i, si};
        ov_bbox(f, c, u, &f->xtabs[ct], me.b);
        vote_uv(f, c, &me.u0, &me.v0, &me.u1, &me.v1);
        if (small && me.b[2] > 0.26f && me.b[3] < 0.64f && vote_near(me.u1 - me.u0, 0.328f) && nrow < 8) { row[nrow++] = me; insert = (int)i + 1; }
        else if (small && vote_near(me.u0, 0.594f) && vote_near(me.v0, 0.086f) && me.b[0] > 0.5f) arrow = me;
        else if (wide && vote_near(me.u0, 0.326f) && vote_near(me.v0, 0.484f) && me.b[2] > 0.0f) plate = me;
        else if (wide && vote_near(me.u0, 0.625f) && me.b[2] > 0.0f) name = me;
        else if (digits && me.v1 < 0.19f && me.b[0] > 0.35f && me.b[2] < -0.10f && nlap < 12) lap[nlap++] = me;
    }
    const int tile = rs_tile();
    if (nrow < 5 || tile < 0) return;
    const GxCmd* last = &f->cmds[row[nrow - 1].cmd];
    (void)last;
    /* the row's last picture stands in its last place: ours is one place further */
    const float step = row[nrow - 1].b[0] - row[nrow - 2].b[0], go = gone * gone * (3.0f - 2.0f * gone), white[4] = {1, 1, 1, 1};
    if (!(step > 0.2f && step < 0.4f) || row[nrow - 1].b[0] < 0.40f) return;       /* not there yet, or the cursor is gone from it */
    g_mode_nlater = 0;
    if (go > 0.0f) {
        const float grey = 0.58f, dim[4] = {grey, grey, grey, 1}, lit = 1.0f - (1.0f - grey) * go, was[4] = {lit, lit, lit, 1}, now = grey + (1.0f - grey) * go, own[4] = {now, now, now, 1};
        for (int k = 0; k < nrow; k++) {
            const VoteBase* q = &row[k];
            if (q->b[0] > -0.78f) {                          /* the first one goes out behind the frame */
                float x0 = q->b[0] - step * go, u0 = q->u0;
                const float edge = -0.755f;                 /* the row's window */
                if (x0 < edge) { const float cut = (edge - x0) / (q->b[1] - q->b[0]); x0 = edge; u0 += cut * (q->u1 - q->u0); }
                if (x0 < q->b[1] - step * go) vote_copy(f, q, x0, q->b[1] - step * go, q->b[2], q->b[3], u0, q->v0, q->u1, q->v1, -1, k == nrow - 1 ? was : dim);
            }
            f->cmds[q->cmd].b = 0;
        }
        const VoteBase* q = &row[nrow - 1];
        const float x0 = q->b[0] + step * (1.0f - go), w = q->b[1] - q->b[0], edge = 0.768f, x1 = fminf(x0 + w, edge);
        if (x1 > x0) vote_copy(f, name.cmd >= 0 ? &name : q, x0, x1, q->b[2], q->b[3], 0, 0, (x1 - x0) / w, 1, tile, own);
    }
    if (on) {
        float wide;
        const int word = menu_word(0, "Random Stage", &wide);
        if (name.cmd >= 0 && word >= 0) {
            const float h = 15.6f / 240.0f, mid = 0.5f * (name.b[2] + name.b[3]) - 2.0f / 240.0f, x0 = name.b[0] + 1.0f / 320.0f;      /* the letters as high as the names' */
            vote_copy(f, &name, x0, x0 + 196.0f * 1.38f / 320.0f, mid - h, mid + h, 0, 0, 1, 1, word, white);
            f->cmds[name.cmd].b = 0;
            if (name.cmd + 1 > insert) insert = name.cmd + 1;
        }
        for (int k = 0; k < nlap; k++) f->cmds[lap[k].cmd].b = 0;
    } else if (arrow.cmd >= 0) {                             /* there is one more to the right */
        static unsigned beat;
        const float a[4] = {1, 1, 1, 0.80f + 0.20f * sinf((float)(beat++ % 360u) * 0.105f)};
for (int k = 0; k < 6; k++) memcpy(f->verts[f->idx[f->cmds[arrow.cmd].a + (uint32_t)k]].col[0], a, sizeof a);   /* the game's own is there, see-through at the row's end (what comes later is masked off there) */
    }
    (void)plate;
    rs_insert(f, insert);
}
