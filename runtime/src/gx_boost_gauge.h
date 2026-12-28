/* The Running Gear's boost gauge (user, 2026-12-24): a horizontal bar at the bottom right of the screen in place of the
 * upright air meter, for a racer on Running Gear. A long plate that narrows to a slanted end at the left and widens at
 * the right into a small pod the game's own SPEED word and digits sit in (moved down beside the plate, which grows with the
 * gear level to its full length at level 5), a cog, two rings and a band of stripes at that end;
 * a slot with the fill inside the plate; the button on a burst and the HUD's word BOOST above it. The button's picture
 * is the GameCube B of the maintainer's CC0 prompt pack (boost_b_icon.h). Drawn from nothing but our own shapes, in the colours of this game's HUD (the colour it gives each
 * character's panels and air meter, darker edges, white): no picture of another game is used or needed.
 *
 * What it does (the behaviour of the modern games' bar, from footage): the fill follows the racer's air (a full bar
 * = a full tank), from the pod leftwards; in a boost it turns hot and flickers and the frame glows; what was spent is a
 * red tail that shrinks away; when the boost ends the fill flashes pale and settles; the button is lit while the boost
 * lasts and dimmed when one cannot be paid. The plate flashes once when a gear level changes its length.
 *
 * Every piece is a copy of one of the game's own HUD draws of this frame (the air meter's plate) with our own
 * texture, so screen modes apply to it as to the rest of the HUD. Render only. One view on the screen (one player,
 * or online): with a split screen the game's own air meter stays.
 * Included by gx_render.c after the start charge gauge (gauge_quad, gauge_pt). */
#include "boost_b_icon.h"
int shoes_boost_meter(unsigned seat, float* fill, int* boosting, int* ready, int* level);  /* shoes_gear.c */

enum { BG_S = 3, BG_X0 = 166, BG_Y0 = 378, BG_W = 470, BG_H = 102 };
#define BG_DROP 22.0f  /* game pixels the game's SPEED word and digits are moved down, into the pod beside the plate */  /* the plate picture: texels a game pixel, its box */
enum { BG_LEVELS = 5 };  /* gear levels: the plate grows a step with each, its full length at level 5 */
static int bg_tex_frame[BG_LEVELS] = {-1, -1, -1, -1, -1}, bg_tex_badge = -1, bg_tex_button = -1, bg_tex_white = -1, bg_tex_glow = -1, bg_tex_star = -1;

static float bg_sat(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
/* signed distance to a polygon (negative inside) */
static float bg_poly(const float (*p)[2], int n, float x, float y) {
    float d = 1e30f;
    int in = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        const float ex = p[j][0] - p[i][0], ey = p[j][1] - p[i][1], wx = x - p[i][0], wy = y - p[i][1];
        const float t = bg_sat((wx * ex + wy * ey) / (ex * ex + ey * ey));
        const float bx = wx - ex * t, by = wy - ey * t;
        d = fminf(d, bx * bx + by * by);
        if ((p[i][1] > y) != (p[j][1] > y) && x < p[i][0] + ex * (y - p[i][1]) / ey) in = !in;
    }
    return in ? -sqrtf(d) : sqrtf(d);
}
/* colour over the texel, by how much of it the shape at distance d covers */
static void bg_over(float* o, float d, float r, float g, float b, float a) {
    const float c = bg_sat(0.5f - d * (float)BG_S) * a;
    if (c <= 0.0f) return;
    const float na = c + o[3] * (1.0f - c);
    for (int k = 0; k < 3; k++) o[k] = ((k == 0 ? r : k == 1 ? g : b) * c + o[k] * o[3] * (1.0f - c)) / na;
    o[3] = na;
}
static int bg_upload(const float* img, int w, int h) {
    uint8_t* px = malloc((size_t)w * h * 4);
    if (!px) return -1;
    for (int i = 0; i < w * h * 4; i++) px[i] = (uint8_t)(bg_sat(img[i]) * 255.0f + 0.5f);
    return gx_texture_from_rgba((uint32_t)w, (uint32_t)h, px);
}
/* The plate runs below the rear-view marks at the bottom centre (y 430-436); the pod stands beside it, at its right
 * end, on the same foot. Its left end, by gear level: the slot is 79 game pixels long at level 1 and 299 at level 5 (55 more a level:
 * a level up is plain to see; user, 2026-12-24). */
static float bg_xl = 338.0f;  /* the plate's bottom left corner now */
static float bg_level_x(int level) {
    level = level < 0 ? 0 : level >= BG_LEVELS ? BG_LEVELS - 1 : level;
    return 182.0f + 55.0f * (float)(BG_LEVELS - 1 - level);
}
static float bg_round_box(float x, float y, float cx, float cy, float hx, float hy, float r) {
    const float dx = fabsf(x - cx) - (hx - r), dy = fabsf(y - cy) - (hy - r);
    const float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0;
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(dx, dy), 0.0f) - r;
}
/* a rounded box that leans as the HUD's digits do (its top to the right) */
static float bg_lean_box(float x, float y, float cx, float cy, float hx, float hy, float r) {
    return bg_round_box(x + (y - cy) * 0.22f, y, cx, cy, hx, hy, r);
}
/* the plate and the pod as one shape */
static float bg_body(float x, float y) {
    const float bar[4][2] = {{bg_xl + 14.0f, 441.0f}, {520.0f, 441.0f}, {520.0f, 461.0f}, {bg_xl, 461.0f}};
    /* the pod: a close, even border round its window */
    return fminf(bg_poly(bar, 4, x, y), bg_lean_box(x, y, 556.0f, 414.0f + BG_DROP, 44.0f, 25.0f, 8.0f));
}
/* the character's HUD colour (the game tints its own air meter and panels with it): the plate is painted in it */
static float bg_col[3] = {0.39f, 0.78f, 0.82f};
static struct { int id; unsigned long long at; } bg_old[40];  /* plates of another colour, to be freed */
static int bg_nold;
static void bg_make(int level) {
    static int tried;
    if (bg_tex_frame[level] < 0) {   /* the plate with its slot, the pod with the window the speed shows in */
        bg_xl = bg_level_x(level);
        const float slot[4][2] = {{bg_xl + 21.0f, 447.0f}, {502.0f, 447.0f}, {496.0f, 455.0f}, {bg_xl + 15.0f, 455.0f}};
        const int w = BG_W * BG_S, h = BG_H * BG_S;
        float* img = calloc((size_t)w * h * 4, sizeof(float));
        if (!img) return;
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                const float x = BG_X0 + ((float)i + 0.5f) / BG_S, y = BG_Y0 + ((float)j + 0.5f) / BG_S;
                float* o = &img[4 * (j * w + i)];
                /* the HUD's colour for this character, its dark edge, its darkest (windows) */
                const float TL[3] = {fminf(1.0f, bg_col[0] * 1.12f), fminf(1.0f, bg_col[1] * 1.12f), fminf(1.0f, bg_col[2] * 1.12f)};
                const float DK[3] = {bg_col[0] * 0.18f, bg_col[1] * 0.22f, bg_col[2] * 0.28f};
                const float WN[3] = {0.02f + bg_col[0] * 0.10f, 0.02f + bg_col[1] * 0.14f, 0.03f + bg_col[2] * 0.19f};
                {   /* a band of stripes round the lower right */
                    const float dx = x - 605, dy = y - 451, r = sqrtf(dx * dx + dy * dy);
                    float d = fabsf(r - 21.0f) - 3.6f;
                    const float st = fabsf(fmodf((y - x) * 0.28f + 400.0f, 1.0f) - 0.5f) * 2.0f;  /* 0..1 across a stripe */
                    d = fmaxf(d, (0.5f - st) * 1.8f);
                    d = fmaxf(d, (-dx - dy) * 0.7071f - 3.0f);
                    bg_over(o, d, TL[0], TL[1], TL[2], 1.0f);
                }
                {   /* two rings */
                    float r = sqrtf((x - 612) * (x - 612) + (y - 444) * (y - 444));
                    bg_over(o, fabsf(r - 15.0f) - 2.6f, DK[0], DK[1], DK[2], 1.0f);
                    bg_over(o, fabsf(r - 15.0f) - 1.6f, TL[0], TL[1], TL[2], 1.0f);
                    r = sqrtf((x - 592) * (x - 592) + (y - 464) * (y - 464));
                    bg_over(o, fabsf(r - 10.0f) - 2.6f, DK[0], DK[1], DK[2], 1.0f);
                    bg_over(o, fabsf(r - 10.0f) - 1.6f, TL[0], TL[1], TL[2], 1.0f);
                }
                {   /* the cog */
                    const float dx = x - 604, dy = y - 451, r = sqrtf(dx * dx + dy * dy), a = atan2f(dy, dx);
                    float tooth = sinf(a * 12.0f) * 3.0f;
                    tooth = tooth < -1.0f ? -1.0f : tooth > 1.0f ? 1.0f : tooth;
                    const float d = r - (12.6f + 1.9f * tooth);
                    bg_over(o, d - 1.0f, DK[0], DK[1], DK[2], 1.0f);
                    bg_over(o, d, 1.0f, 1.0f, 1.0f, 1.0f);
                }
                const float d = bg_body(x, y);
                /* a soft shadow, a dark teal edge, a pale rim, the HUD's teal inside (lighter above) */
                bg_over(o, bg_body(x - 2.0f, y - 2.5f) - 2.0f, 0.0f, 0.05f, 0.10f, 0.38f);
                bg_over(o, d - 2.2f, DK[0], DK[1], DK[2], 1.0f);
                bg_over(o, d - 0.9f, 0.5f + 0.5f * TL[0], 0.5f + 0.5f * TL[1], 0.5f + 0.5f * TL[2], 1.0f);
                const float t = bg_sat((y - 410.0f) / 52.0f), lit = bg_sat(1.0f - (y - 410.0f) / 9.0f) * 0.25f;
                bg_over(o, d + 0.7f, bg_sat(TL[0] * (0.95f - 0.62f * t) + lit), bg_sat(TL[1] * (0.95f - 0.45f * t) + lit),
                        bg_sat(TL[2] * (0.95f - 0.36f * t) + lit), 1.0f);
                {   /* the window in the pod */
                    const float dw = bg_lean_box(x, y, 556.0f, 414.0f + BG_DROP, 39.0f, 20.5f, 5.0f);
                    bg_over(o, dw - 1.2f, DK[0], DK[1], DK[2], 1.0f);
                    bg_over(o, dw, WN[0], WN[1], WN[2], 0.94f);
                }
                {   /* the slot */
                    const float ds = bg_poly(slot, 4, x, y);
                    bg_over(o, ds - 1.3f, DK[0] * 0.6f, DK[1] * 0.6f, DK[2] * 0.6f, 1.0f);
                    bg_over(o, ds, WN[0], WN[1], WN[2], 1.0f);
                }
            }
        bg_tex_frame[level] = bg_upload(img, w, h);
        free(img);
    }
    if (tried) return;
    tried = 1;
    {   /* the burst the button sits on */
        const int n = 34 * BG_S;
        float* img = calloc((size_t)n * n * 4, sizeof(float));
        if (!img) return;
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++) {
                const float x = ((float)i + 0.5f) / BG_S - 17.0f, y = ((float)j + 0.5f) / BG_S - 17.0f;
                float* o = &img[4 * (j * n + i)];
                const float r = sqrtf(x * x + y * y), a = atan2f(y, x);
                const float tri = fabsf(fmodf(a * 14.0f / 6.2831853f + 100.0f, 1.0f) - 0.5f) * 2.0f;
                const float d = r - (11.2f + 3.4f * tri), up = bg_sat(0.5f - y / 28.0f);
                /* the spikes: red, bright above to deep below (user, 2026-12-24) */
                bg_over(o, d - 1.0f, 0.26f, 0.0f, 0.03f, 1.0f);
                bg_over(o, d, 0.52f + 0.48f * up, 0.02f + 0.36f * up * up, 0.05f + 0.27f * up * up, 1.0f);
            }
        bg_tex_badge = bg_upload(img, n, n);
        free(img);
        uint8_t* px = malloc(BOOST_B_W * BOOST_B_H * 4);
        if (px) {
            memcpy(px, k_boost_b_rgba, BOOST_B_W * BOOST_B_H * 4);
            /* the disc made a glossy red (user, 2026-12-24): its red parts take a deeper, fuller red that is lighter
             * above and darker at the foot, with a soft white shine on the upper half; the letter stays white */
            for (int y = 0; y < BOOST_B_H; y++)
                for (int x = 0; x < BOOST_B_W; x++) {
                    uint8_t* q = &px[4 * (y * BOOST_B_W + x)];
                    if (!q[3]) continue;
                    const float r = q[0] / 255.0f, g = q[1] / 255.0f, b = q[2] / 255.0f;
                    const float white = bg_sat((fminf(g, b) - 0.55f) / 0.35f);  /* the letter and its soft edge */
                    const float u = ((float)x + 0.5f) / BOOST_B_W * 2.0f - 1.0f, v = ((float)y + 0.5f) / BOOST_B_H * 2.0f - 1.0f;
                    const float shade = (0.62f + 0.38f * r) * (1.08f - 0.34f * bg_sat(v * 0.5f + 0.5f));
                    float c[3] = {0.95f * shade, 0.06f * shade, 0.09f * shade};
                    {   /* the shine: an oval high on the disc, fading downwards */
                        const float ex = u / 0.62f, ey = (v + 0.46f) / 0.34f, e = ex * ex + ey * ey;
                        const float k = e < 1.0f ? (1.0f - e) * 0.62f : 0.0f;
                        for (int n = 0; n < 3; n++) c[n] += (1.0f - c[n]) * k;
                    }
                    {   /* a thin light along the lower rim */
                        const float rr = sqrtf(u * u + v * v), k = v > 0.2f ? bg_sat(1.0f - fabsf(rr - 0.74f) / 0.07f) * 0.28f * bg_sat((v - 0.2f) / 0.4f) : 0.0f;
                        for (int n = 0; n < 3; n++) c[n] += (1.0f - c[n]) * k;
                    }
                    q[0] = (uint8_t)(bg_sat(c[0] + (r - c[0]) * white) * 255.0f + 0.5f);
                    q[1] = (uint8_t)(bg_sat(c[1] + (g - c[1]) * white) * 255.0f + 0.5f);
                    q[2] = (uint8_t)(bg_sat(c[2] + (b - c[2]) * white) * 255.0f + 0.5f);
                }
            bg_tex_button = gx_texture_from_rgba(BOOST_B_W, BOOST_B_H, px);
        }
    }
    {   /* a soft bar of light, a four-point spark, a plain white */
        enum { GW = 128, GH = 48, SN = 32 };
        float* img = calloc((size_t)GW * GH * 4, sizeof(float));
        if (!img) return;
        for (int j = 0; j < GH; j++)
            for (int i = 0; i < GW; i++) {
                const float x = ((float)i + 0.5f) / GW * 2.0f - 1.0f, y = ((float)j + 0.5f) / GH * 2.0f - 1.0f;
                const float dx = fmaxf(fabsf(x) - 0.72f, 0.0f) / 0.26f, dy = fabsf(y) / 0.9f, d = sqrtf(dx * dx + dy * dy);
                float* o = &img[4 * (j * GW + i)];
                o[0] = o[1] = o[2] = 1.0f;
                o[3] = d < 1.0f ? (1.0f - d) * (1.0f - d) : 0.0f;
            }
        bg_tex_glow = bg_upload(img, GW, GH);
        free(img);
        img = calloc(SN * SN * 4, sizeof(float));
        if (!img) return;
        for (int j = 0; j < SN; j++)
            for (int i = 0; i < SN; i++) {
                const float x = ((float)i + 0.5f) / SN * 2.0f - 1.0f, y = ((float)j + 0.5f) / SN * 2.0f - 1.0f;
                float* o = &img[4 * (j * SN + i)];
                o[0] = o[1] = o[2] = 1.0f;
                o[3] = bg_sat(1.0f - fabsf(x * y) * 26.0f - (x * x + y * y) * 1.05f);
            }
        bg_tex_star = bg_upload(img, SN, SN);
        free(img);
        img = calloc(4 * 4 * 4, sizeof(float));
        if (!img) return;
        for (int i = 0; i < 64; i++) img[i] = 1.0f;
        bg_tex_white = bg_upload(img, 4, 4);
        free(img);
    }
}

/* a picture of ours in a box of game pixels */
static void bg_img(GxFrame* f, const VoteBase* B, int tex, float x0, float y0, float x1, float y1, const float rgba[4]) {
    float bl[2], br[2], tl[2], tr[2];
    if (tex < 0) return;
    /* the plate's picture part runs bottom to top: our pictures go in the other way up */
    gauge_pt(bl, x0, y0); gauge_pt(br, x1, y0); gauge_pt(tl, x0, y1); gauge_pt(tr, x1, y1);
    g_gauge_tex = tex;
    gauge_quad(f, B, bl, br, tl, tr, rgba);
    g_gauge_tex = -1;
}
/* where the fill's edge is at fraction t (0 the slot's right end, at the pod; 1 its left end), at height y */
static float bg_slot_x(float t, float y) {
    const float r = 495.2f + (455.0f - y) * 0.75f, l = bg_xl + 15.8f + (455.0f - y) * 0.75f;
    return r - t * (r - l);
}
/* a piece of the slot between two fractions, between two heights */
static void bg_fill(GxFrame* f, const VoteBase* B, float t0, float t1, float yt, float yb, const float rgba[4]) {
    float bl[2], br[2], tl[2], tr[2];
    if (t1 <= t0 || bg_tex_white < 0) return;
    gauge_pt(br, bg_slot_x(t0, yb), yb); gauge_pt(bl, bg_slot_x(t1, yb), yb);
    gauge_pt(tr, bg_slot_x(t0, yt), yt); gauge_pt(tl, bg_slot_x(t1, yt), yt);
    g_gauge_tex = bg_tex_white;
    gauge_quad(f, B, bl, br, tl, tr, rgba);
    g_gauge_tex = -1;
}
/* the pieces gathered in g_mode_later go into the frame at command 'insert' */
static void bg_flush(GxFrame* f, int insert) {
    unsigned n = g_mode_nlater;
    if (!n) return;
    GxCmd* tail = malloc(sizeof(GxCmd) * (f->ncmds - (uint32_t)insert));
    if (!tail) { g_mode_nlater = 0; return; }
    uint32_t ntail = f->ncmds - (uint32_t)insert;
    memcpy(tail, f->cmds + insert, sizeof(GxCmd) * ntail);
    f->ncmds = (uint32_t)insert;
    mode_emit(f, NULL, n);
    f->cmds = grow(f->cmds, &f->cap_cmds, f->ncmds + ntail, sizeof(GxCmd));
    memcpy(f->cmds + f->ncmds, tail, sizeof(GxCmd) * ntail);
    f->ncmds += ntail;
    free(tail);
    g_mode_nlater = 0;
}
typedef struct { uint32_t first; int cu, ct; } BgPiece;
/* a flat HUD quad of this frame moved up by dclip (clip units of the screen) */
static void bg_shift(GxFrame* f, const BgPiece* p, float dclip) {
    const GxUniforms* un = &f->unis[p->cu];
    const GxXTab* xt = &f->xtabs[p->ct];
    const float P2 = fbits(un->xfr[0x22]), vxs = fbits(un->xfr[0x1A]), vys = fbits(un->xfr[0x1B]);
    float d = dclip;
    if (fabsf(vxs) > 1.0f && fabsf(vys) > 1.0f) d = -dclip * 240.0f / vys;  /* as gauge_quad: into the draw's viewport */
    for (int k = 0; k < 4; k++) {
        GxVertex* w = &f->verts[p->first + (uint32_t)k];
        const uint32_t a = (((uint32_t)w->pos[3] * 4) & 0xFFC) + 5;
        const float r5 = a / GX_XFM_CHUNK < GX_XFM_CHUNKS ? fbits(f->xchunks[(size_t)xt->xtab[a / GX_XFM_CHUNK] * GX_XFM_CHUNK + a % GX_XFM_CHUNK]) : 0.0f;
        if (fabsf(r5) < 1e-9f || fabsf(P2) < 1e-9f) continue;
        w->pos[1] += d / (P2 * r5);
    }
}
/* a quad's four vertices are its own (first .. first + 3) */
static int bg_own_quad(const GxFrame* f, const GxCmd* c, uint32_t* first) {
    *first = f->idx[c->a];
    for (uint32_t i = 0; i < c->b; i++) {
        if (f->idx[c->a + i] < *first) *first = f->idx[c->a + i];
    }
    for (uint32_t i = 0; i < c->b; i++) if (f->idx[c->a + i] - *first > 3) return 0;
    return 1;
}

/* SR_BOOSTBARLOG=1 (tests): once, every piece of the HUD sheet in a frame that carries more than one view's HUD */
static void bg_dump_views(GxFrame* f) {
    static int dumped;
    if (!getenv("SR_BOOSTBARLOG") || dumped || !f->in_race) return;
    dumped = 1;
    int u2 = -1, t2 = -1;
    for (uint32_t q = 0; q < f->ncmds; q++) {
        GxCmd* d = &f->cmds[q];
        if (d->type == GXC_STATE) { u2 = (int)d->a; t2 = (int)d->b; continue; }
        if (d->type != GXC_DRAW || u2 < 0 || t2 < 0 || f->unis[u2].xfr[0x26] == 0 || d->b != 6 || !vote_tex_size(d, 512, 512)) continue;
        float bb[4], a0, a1, a2, a3;
        ov_bbox(f, d, &f->unis[u2], &f->xtabs[t2], bb);
        vote_uv(f, d, &a0, &a1, &a2, &a3);
        const GxUniforms* uu = &f->unis[u2];
        rt_log("[boostbar] 2v cmd %u tag %02X vp %.0f %.0f %.0f %.0f box x %.3f..%.3f y %.3f..%.3f uv %.3f,%.3f-%.3f,%.3f col %.2f %.2f %.2f", q,
               uu->xfr[GX_XR_HUD_SEAT] & 0xFFu, fbits(uu->xfr[0x1A]), fbits(uu->xfr[0x1B]), fbits(uu->xfr[0x1D]), fbits(uu->xfr[0x1E]),
               bb[0], bb[1], bb[2], bb[3], a0, a1, a2, a3, f->verts[f->idx[d->a]].col[0][0], f->verts[f->idx[d->a]].col[0][1], f->verts[f->idx[d->a]].col[0][2]);
    }
}

static void boost_gauge_frame(GxFrame* f) {
    if (boost_gauge_off()) return;
    const unsigned seat = shoes_charge_local_seat();
    float fill;
    int boosting, ready, level;
    {
        static int log = -1;
        static unsigned long long last;
        if (log < 0) log = getenv("SR_BOOSTBARLOG") != NULL;
        if (log && gx_frames_presented() - last >= 120) {
            last = gx_frames_presented();
            const int m = shoes_boost_meter(seat, &fill, &boosting, &ready, &level);
            rt_log("[boostbar] seat %u meter %d in_race %d", seat, m, f->in_race);
        }
    }
    if (!shoes_boost_meter(seat, &fill, &boosting, &ready, &level)) return;
    level = level < 0 ? 0 : level >= BG_LEVELS ? BG_LEVELS - 1 : level;
    /* the air meter's pieces (its plates, its frame with the foot under SPEED), the HUD's word BOOST */
    enum { MAXP = 12, MAXS = 16 };
    BgPiece plates[MAXP], speed[MAXS], tank = {0, -1, -1};
    int ns = 0, np = 0, cu = -1, ct = -1, si = -1, tank_cmd = -1;
    VoteBase base = {-1}, word = {-1}, word2 = {-1};
    float tank_y0 = -2.0f, tank_y1 = 2.0f, tank_x0 = 2.0f, tank_x1 = -2.0f;
    /* Whose HUD: a frame may carry more than one racer's (a split screen; online, where every machine shows one
     * player, the other players' sets are still in the frame, unmoved and not shown). The air meters' frames, in
     * reading order, are the views; online this machine's own is taken (as the start charge gauge does), on a split
     * screen the game's own meters stay. */
    float own_y0 = -2.0f, own_y1 = 2.0f;
    {
        float ty0[8], ty1[8], tx[8];
        int nt = 0, u2 = -1, t2 = -1;
        for (uint32_t i = 0; i < f->ncmds && nt < 8; i++) {
            GxCmd* c = &f->cmds[i];
            if (c->type == GXC_STATE) { u2 = (int)c->a; t2 = (int)c->b; continue; }
            if (c->type != GXC_DRAW || u2 < 0 || t2 < 0 || f->unis[u2].xfr[0x26] == 0 || c->b != 6 || !vote_tex_size(c, 512, 512)) continue;
            unsigned hud_seat = f->unis[u2].xfr[GX_XR_HUD_SEAT] & 0x0Fu;
            if (hud_seat && g_solo_me >= 0 && hud_seat != (unsigned)g_solo_seat + 1) continue;
            float b[4], u0, v0, u1, v1;
            vote_uv(f, c, &u0, &v0, &u1, &v1);
            if (!(fabsf(u0 - 0.781f) < 0.01f && fabsf(v0 - 0.586f) < 0.01f && u1 > 0.89f)) continue;
            ov_bbox(f, c, &f->unis[u2], &f->xtabs[t2], b);
            ty0[nt] = b[2]; ty1[nt] = b[3]; tx[nt] = 0.5f * (b[0] + b[1]); nt++;
        }
        if (nt > 1) {
            if (!netplay_in_session()) { bg_dump_views(f); return; }
            for (int a2 = 1; a2 < nt; a2++)   /* reading order: top to bottom, then left to right */
                for (int k = a2; k > 0; k--) {
                    const int later = fabsf(ty1[k - 1] - ty1[k]) > 0.1f ? ty1[k - 1] < ty1[k] : tx[k - 1] > tx[k];
                    if (!later) break;
                    float t;
                    t = ty0[k]; ty0[k] = ty0[k - 1]; ty0[k - 1] = t;
                    t = ty1[k]; ty1[k] = ty1[k - 1]; ty1[k - 1] = t;
                    t = tx[k]; tx[k] = tx[k - 1]; tx[k - 1] = t;
                }
            bg_dump_views(f);
            if (seat >= (unsigned)nt) return;
            own_y0 = ty0[seat] - 0.03f; own_y1 = ty1[seat] + 0.03f;
        }
    }
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0 || c->b != 6 || !vote_tex_size(c, 512, 512)) continue;
        unsigned hud_seat = u->xfr[GX_XR_HUD_SEAT] & 0x0Fu;
        if (hud_seat && g_solo_me >= 0 && hud_seat != (unsigned)g_solo_seat + 1) continue;
        float b[4], u0, v0, u1, v1;
        uint32_t first;
        ov_bbox(f, c, u, &f->xtabs[ct], b);
        vote_uv(f, c, &u0, &v0, &u1, &v1);
        if (!bg_own_quad(f, c, &first)) continue;
        const float cy = 0.5f * (b[2] + b[3]);
        const int mine = cy > own_y0 && cy < own_y1;  /* inside this racer's own meter's height */
        const int small_word = fabsf(u0 - 0.777f) < 0.01f && fabsf(v0 - 0.432f) < 0.01f && u1 < 0.91f;  /* the HUD's small BOOST */
        if (!mine && !small_word && !(u0 < 0.01f && fabsf(v0 - 0.875f) < 0.012f && u1 < 0.14f)) continue;
        if (u0 > 0.945f && u0 < 0.975f && v0 > 0.135f && v0 < 0.152f && u1 - u0 < 0.03f && b[0] > 0.6f) {
            /* a plate of this racer's own meter (inside its frame, which is drawn first), not one left from another's */
            if (base.cmd < 0 && (tank.cu < 0 || (cy > tank_y0 && cy < tank_y1))) base = (VoteBase){(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1};
            if (np < MAXP) plates[np++] = (BgPiece){first, cu, ct};
        } else if (fabsf(u0 - 0.781f) < 0.01f && fabsf(v0 - 0.586f) < 0.01f && u1 > 0.89f && b[0] > 0.5f) {
            if (tank.cu >= 0) continue;
            tank = (BgPiece){first, cu, ct};
            tank_cmd = (int)i;
            tank_y0 = b[2]; tank_y1 = b[3]; tank_x0 = b[0]; tank_x1 = b[1];
        } else if (u0 < 0.01f && fabsf(v0 - 0.875f) < 0.012f && u1 < 0.14f) word = (VoteBase){(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1};
        else if (small_word) { if (word2.cmd < 0 || mine) word2 = (VoteBase){(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1}; }
        else if (b[0] > 0.58f && b[3] < -0.60f && b[2] > -0.85f && ns < MAXS) speed[ns++] = (BgPiece){first, cu, ct};  /* SPEED and its digits */
    }
    {   /* SR_BOOSTBARLOG=1 (tests): what was found, now and then; with nothing found, the HUD sheet's thin plates */
        static int log = -1;
        static unsigned long long last;
        if (log < 0) log = getenv("SR_BOOSTBARLOG") != NULL;
        if (log && gx_frames_presented() - last >= 240) {
            last = gx_frames_presented();
            rt_log("[boostbar] seat %u plates %d tank %d word %d speed %d base %d solo %d/%d", seat, np, tank_cmd, word.cmd, ns, base.cmd, g_solo_me, g_solo_seat);
            if (base.cmd < 0) {   /* every flat draw by index count and texture size */
                struct { uint32_t b; int w, h, n, sheet; } hist[24]; int nh = 0, cu3 = -1;
                for (uint32_t i = 0; i < f->ncmds; i++) {
                    GxCmd* c = &f->cmds[i];
                    if (c->type == GXC_STATE) { cu3 = (int)c->a; continue; }
                    if (c->type != GXC_DRAW || cu3 < 0) continue;
                    GxTexture* tx = gx_texture_get(c->tex[0]);
                    const int w = tx ? (int)tx->width : 0, h = tx ? (int)tx->height : 0, flat = f->unis[cu3].xfr[0x26] != 0;
                    if (!flat && !(w == 512 && h == 512)) continue;
                    int k = 0;
                    while (k < nh && !(hist[k].b == c->b && hist[k].w == w && hist[k].h == h && hist[k].sheet == flat)) k++;
                    if (k == nh) { if (nh == 24) continue; hist[nh].b = c->b; hist[nh].w = w; hist[nh].h = h; hist[nh].n = 0; hist[nh].sheet = flat; nh++; }
                    hist[k].n++;
                }
                for (int k = 0; k < nh; k++) rt_log("[boostbar]   %d draws of %u indices, texture %dx%d, %s", hist[k].n, hist[k].b, hist[k].w, hist[k].h, hist[k].sheet ? "flat" : "3D");
            }
            if (base.cmd < 0) {
                int u2 = -1, t2 = -1, n = 0;
                for (uint32_t i = 0; i < f->ncmds && n < 40; i++) {
                    GxCmd* c = &f->cmds[i];
                    if (c->type == GXC_STATE) { u2 = (int)c->a; t2 = (int)c->b; continue; }
                    if (c->type != GXC_DRAW || u2 < 0 || t2 < 0 || f->unis[u2].xfr[0x26] == 0 || c->b != 6) continue;
                    float b[4], u0, v0, u1, v1;
                    ov_bbox(f, c, &f->unis[u2], &f->xtabs[t2], b);
                    vote_uv(f, c, &u0, &v0, &u1, &v1);
                    GxTexture* tx = gx_texture_get(c->tex[0]);
                    if (b[2] > -0.2f && b[1] < 0.3f) continue;  /* the lower and the right parts */
                    n++;
                    rt_log("[boostbar]   cmd %u tex %dx%d seat %u box x %.3f..%.3f y %.3f..%.3f uv %.3f,%.3f-%.3f,%.3f", i, tx ? (int)tx->width : 0,
                           tx ? (int)tx->height : 0, f->unis[u2].xfr[GX_XR_HUD_SEAT] & 0x1Fu, b[0], b[1], b[2], b[3], u0, v0, u1, v1);
                }
            }
        }
    }
    if (base.cmd < 0) return;
    /* What the game plays ON its air meter goes with it (user, 2026-12-25): the glow while a jump is charged (A held)
     * and the swirl when air comes in: the HUD sheet's effect pictures drawn over the meter's frame, above the speed. */
    enum { MAXX = 32 };
    uint32_t extra[MAXX];
    int nx = 0;
    if (tank.cu >= 0) {
        int u2 = -1, t2 = -1;
        static int log = -1;
        if (log < 0) log = getenv("SR_BOOSTBARLOG") != NULL;
        for (uint32_t i = 0; i < f->ncmds && nx < MAXX; i++) {
            GxCmd* c = &f->cmds[i];
            if (c->type == GXC_STATE) { u2 = (int)c->a; t2 = (int)c->b; continue; }
            if (c->type != GXC_DRAW || u2 < 0 || t2 < 0 || f->unis[u2].xfr[0x26] == 0 || c->b != 6 || !vote_tex_size(c, 512, 512)) continue;
            if ((int)i == tank_cmd) continue;
            float b[4], u0, v0, u1, v1;
            uint32_t first;
            ov_bbox(f, c, &f->unis[u2], &f->xtabs[t2], b);
            const float cx = 0.5f * (b[0] + b[1]), cy = 0.5f * (b[2] + b[3]);
            if (cx < tank_x0 - 0.06f || cx > tank_x1 + 0.06f || cy < tank_y0 + 0.215f || cy > tank_y1 + 0.08f) continue;
            vote_uv(f, c, &u0, &v0, &u1, &v1);
            const int pw = (int)((u1 - u0) * 512.0f + 0.5f), ph = (int)((v1 - v0) * 512.0f + 0.5f);
            /* the meter's effect pictures: the 64 x 64 cells in the sheet's rows at y 256 and 320 (the glow's frames)
             * and the swirl's ring. The words and numbers of the start bonus pass over the same place and stay. */
            const int sx = (int)(u0 * 512.0f + 0.5f), sy = (int)(v0 * 512.0f + 0.5f);
            const int glow = pw == 64 && ph == 64 && sx <= 200 && sy >= 250 && sy <= 330;
            const int ring = pw == 55 && ph == 23 && sx >= 234 && sx <= 242 && sy <= 4;  /* the swirl's ring, at 238,0 */
            if (!glow && !ring) continue;
            if (!bg_own_quad(f, c, &first)) continue;
            if (log) {
                static uint32_t seen[24];
                static int ns2;
                const uint32_t key = (uint32_t)(u0 * 512.0f + 0.5f) << 16 | (uint32_t)(v0 * 512.0f + 0.5f);
                int k = 0;
                while (k < ns2 && seen[k] != key) k++;
                if (k == ns2 && ns2 < 24) { seen[ns2++] = key; rt_log("[boostbar] over the meter: sheet %d,%d %dx%d at x %.3f..%.3f y %.3f..%.3f: hidden", (int)(u0 * 512.0f + 0.5f), (int)(v0 * 512.0f + 0.5f), pw, ph, b[0], b[1], b[2], b[3]); }
            }
            extra[nx++] = first;
        }
    }
    while (bg_nold && gx_frames_presented() - bg_old[0].at > 60) {
        gx_texture_free(bg_old[0].id);
        memmove(bg_old, bg_old + 1, sizeof bg_old[0] * (size_t)--bg_nold);
    }
    float emerald_meter(uint32_t racer);
    const int super = emerald_meter(GAME_PLAYERS + seat * GAME_PLAYER_SIZE) >= 0.0f;  /* Super Sonic: his yellow, and alive */
    if (tank.cu >= 0) {  /* the colour the game gave its air meter: this character's */
        static const float gold[3] = {1.0f, 0.80f, 0.10f};
        const float* c = super ? gold : f->verts[tank.first].col[0];
        if (c[0] + c[1] + c[2] > 0.3f && (fabsf(c[0] - bg_col[0]) > 0.02f || fabsf(c[1] - bg_col[1]) > 0.02f || fabsf(c[2] - bg_col[2]) > 0.02f)) {
            memcpy(bg_col, c, sizeof bg_col);
            /* the old plates go a second later: a frame still on its way to the screen may show them */
            for (int k = 0; k < BG_LEVELS; k++)
                if (bg_tex_frame[k] >= 0) {
                    if (bg_nold < (int)(sizeof bg_old / sizeof bg_old[0])) { bg_old[bg_nold].id = bg_tex_frame[k]; bg_old[bg_nold++].at = gx_frames_presented(); }
                    bg_tex_frame[k] = -1;
                }
        }
    }
    if (word.cmd < 0) word = word2;  /* the many-player HUD has only the small word */
    bg_make(level);
    if (bg_tex_frame[level] < 0 || bg_tex_white < 0) return;
    bg_xl = bg_level_x(level);

    /* What the bar shows, a frame at a time. The timing follows footage of the modern games' bar (studied frame by
     * frame, 2026-12-24): steady while idle; in a boost the fill turns hot and flickers and the frame glows; what was
     * spent shows as a red tail that shrinks away; when the boost ends the fill flashes pale and settles back in about a
     * fifth of a second; the button is lit while the boost lasts. Air coming in just moves the fill. */
    static struct { float shown, ghost, flash, endf, hold; int level, was; unsigned long long last; } s[8];
    /* paused, the bar stands still like the rest of the race (user, 2026-12-26): its clocks run while the game steps */
    static uint32_t bar_step;
    static uint64_t bar_moved, bar_ns, bar_run;
    static unsigned long long bar_seen, bar_now = 100;
    const uint64_t real = platform_now_ns();
    if (ld32(0x8021BB64u) != bar_step) { bar_step = ld32(0x8021BB64u); bar_moved = real; }
    const int bar_live = real - bar_moved < 100000000ull;
    if (bar_live && real - bar_ns < 500000000ull) bar_run += real - bar_ns;
    bar_ns = real;
    if (gx_frames_presented() != bar_seen) {
        if (bar_live) bar_now += gx_frames_presented() - bar_seen;
        bar_seen = gx_frames_presented();
    }
    const unsigned long long now = bar_now;
    if (now - s[seat].last > 30) { s[seat].shown = s[seat].ghost = fill; s[seat].flash = s[seat].endf = 0.0f; s[seat].level = level; s[seat].was = boosting; }
    if (now != s[seat].last) {
        if (level != s[seat].level) { s[seat].flash = super ? 0.0f : 1.0f; s[seat].ghost = fill; s[seat].level = level; }  /* a new length */
        else s[seat].flash *= 0.86f;
        if (s[seat].was && !boosting) s[seat].endf = 1.0f;
        else s[seat].endf = fmaxf(0.0f, s[seat].endf - 1.0f / 12.0f);
        s[seat].was = boosting;
        s[seat].shown = fill;
        if (fill >= s[seat].ghost) { s[seat].ghost = fill; s[seat].hold = 0.0f; }
        else if (boosting) s[seat].hold = 8.0f;                  /* the tail waits while the boost drains the bar */
        else if (s[seat].hold > 0.0f) s[seat].hold -= 1.0f;
        else s[seat].ghost = fmaxf(fill, s[seat].ghost - 0.02f);
        s[seat].last = now;
    }
    const float a = bg_sat(s[seat].shown), ghost = bg_sat(s[seat].ghost), flash = s[seat].flash, endf = s[seat].endf;
    const float yt = 447.9f, yb = 454.1f;
    const int flick = (int)(now / 2ull % 2ull);  /* the boost's flicker: two frames bright, two less */

    g_mode_nlater = 0;
    /* with the game's own meter, whichever way the HUD stands now: once the race is over it leaves the screen's edges, and
     * the bar stayed at the right without the speed that belongs in it (maintainer's picture, 2026-12-28) */
    g_gauge_anchor = tank.cu >= 0 ? (int)f->verts[tank.first].nrm[3] : GX_ANCHOR_RIGHT;
    const float clock = (float)(bar_run / 1000000ull % 3600000ull) / 1000.0f, breath = 0.5f + 0.5f * sinf(clock * 5.2f);
    const int low = super && a < 0.2f;  /* nearly over: the bar blinks */
    if (boosting || super) {  /* the light round the bar while the boost lasts; Super Sonic's breathes all the time */
        const float glow[4] = {0.5f + 0.5f * bg_col[0], 0.5f + 0.5f * bg_col[1], super ? 0.35f : 0.5f + 0.5f * bg_col[2],
                               boosting ? (flick ? 0.62f : 0.40f) : low ? (sinf(clock * 16.0f) > 0.0f ? 0.7f : 0.1f) : 0.22f + 0.28f * breath};
        bg_img(f, &base, bg_tex_glow, bg_xl - 16.0f, 427.0f, 528.0f, 475.0f, glow);
    }
    {
        const float white[4] = {1, 1, 1, 1};
        bg_img(f, &base, bg_tex_frame[level], (float)BG_X0, (float)BG_Y0, (float)(BG_X0 + BG_W), (float)(BG_Y0 + BG_H), white);
    }
    if (ghost > a + 0.002f) {  /* what was just spent: red, as the game's own air meter shows it */
        const float tail[4] = {0.95f, 0.14f, 0.12f, 1.0f};
        bg_fill(f, &base, a, ghost, yt, yb, tail);
    }
    if (a > 0.0f) {  /* the fill: a lighter rim round a core, deep blue at the pod to the HUD's light cyan at its far end */
        const float hot = boosting ? (flick ? 0.85f : 0.55f) : 0.0f, pale = fmaxf(endf, flash);
        float rim[4] = {super ? 1.0f : 0.50f, super ? 0.95f : 0.92f, super ? 0.45f : 1.0f, 1.0f};
        for (int q = 0; q < 3; q++) rim[q] += (1.0f - rim[q]) * fmaxf(hot, pale);
        bg_fill(f, &base, 0.0f, a, yt, yb, rim);
        enum { NMAX = 24 };
        const int N = super ? NMAX : 9;
        for (int k = 0; k < N; k++) {
            const float t0 = a * (float)k / N, t1 = a * (float)(k + 1) / N, tm = 0.5f * (t0 + t1);
            float c[4] = {0.06f + 0.30f * tm, 0.36f + 0.58f * tm, 1.0f, 1.0f};
            if (super) {  /* molten gold: waves of light run through it towards the far end */
                const float w = 0.5f + 0.5f * sinf(tm * 26.0f - clock * 9.0f), w2 = 0.5f + 0.5f * sinf(tm * 11.0f - clock * 5.3f + 1.7f);
                const float l = w * w * w * 0.8f + 0.35f * w2;
                c[0] = 1.0f; c[1] = fminf(1.0f, 0.58f + 0.40f * l); c[2] = fminf(1.0f, 0.04f + 0.70f * w * w * w);
                if (low && sinf(clock * 16.0f) > 0.0f) { c[1] = 0.25f; c[2] = 0.08f; }
            }
            for (int q = 0; q < 3; q++) {
                c[q] += (1.0f - c[q]) * hot;                              /* hot in a boost */
                c[q] += ((q == 0 ? 0.82f : q == 1 ? 0.95f : 1.0f) - c[q]) * pale;  /* pale as it ends */
            }
            bg_fill(f, &base, t0, t1 + 0.0015f, yt + 1.3f, yb - 1.3f, c);
        }
    }
    if (super && bg_tex_star >= 0)  /* sparks jump off the plate */
        for (int k = 0; k < 7; k++) {
            const float per = 0.75f + 0.09f * (float)k, u = clock / per + 0.37f * (float)k, n = floorf(u), t = u - n;
            const float h1 = sinf(n * 12.9898f + (float)k * 78.233f) * 43758.547f, h = h1 - floorf(h1);
            const float x = bg_xl + 12.0f + (500.0f - bg_xl) * h, y = 449.0f - 16.0f * t * (0.5f + h), r = 7.0f * sinf(3.14159f * t) * (boosting ? 1.5f : 1.0f);
            const float spark[4] = {1.0f, 0.95f, 0.55f, 1.0f - t * t};
            bg_img(f, &base, bg_tex_star, x - r, y - r, x + r, y + r, spark);
        }
    {   /* the button, and the HUD's own word beside it: lit while the boost lasts, dimmed while one cannot be paid */
        const float k = !ready ? 0.45f : boosting ? 1.0f : 0.86f, grow_by = boosting ? (flick ? 2.0f : 1.0f) : 0.0f;
        const float tint[4] = {k, k, k, 1.0f};
        /* right of the rear-view marks, above the plate */
        bg_img(f, &base, bg_tex_badge, 421.0f - grow_by, 407.0f - grow_by, 453.0f + grow_by, 439.0f + grow_by, tint);
        bg_img(f, &base, bg_tex_button, 427.5f - grow_by, 413.5f - grow_by, 446.5f + grow_by, 432.5f + grow_by, tint);
        if (word.cmd >= 0) {
            float bl[2], br[2], tl[2], tr[2];
            gauge_pt(bl, 455.0f, 431.5f); gauge_pt(br, 506.0f, 431.5f); gauge_pt(tl, 455.0f, 416.5f); gauge_pt(tr, 506.0f, 416.5f);
            gauge_quad(f, &word, bl, br, tl, tr, tint);
        }
    }
    g_gauge_anchor = GX_ANCHOR_MIDDLE;
    /* before the game's SPEED word and digits (they follow the meter's frame), so they show inside the pod */
    bg_flush(f, tank_cmd >= 0 && tank_cmd < base.cmd ? tank_cmd : base.cmd);

    /* the game's air meter goes: its plates and its frame fold to a point */
    for (int k = 0; k < np; k++)
        for (int q = 1; q < 4; q++) memcpy(f->verts[plates[k].first + (uint32_t)q].pos, f->verts[plates[k].first].pos, 3 * sizeof(float));
    if (tank.cu >= 0)
        for (int q = 1; q < 4; q++) memcpy(f->verts[tank.first + (uint32_t)q].pos, f->verts[tank.first].pos, 3 * sizeof(float));
    for (int k = 0; k < nx; k++)
        for (int q = 1; q < 4; q++) memcpy(f->verts[extra[k] + (uint32_t)q].pos, f->verts[extra[k]].pos, 3 * sizeof(float));
    /* the speed moves down into the pod */
    for (int k = 0; k < ns; k++) bg_shift(f, &speed[k], -BG_DROP / 240.0f);
}
