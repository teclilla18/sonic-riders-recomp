/* The Running Gear's boost gauge (user, 2026-12-24): a bar at the bottom left of the screen in place of the air meter
 * at the right, for a racer on Running Gear. Its layout is that of the boost bars of the modern Sonic games (a long
 * plate that narrows to a slanted end, a slot with the fill inside it, a cog and rings at its left end, the button and
 * the word above), drawn here from nothing but our own shapes in the colours of this game's HUD (teal plates, white,
 * the orange of its numbers). No picture of another game is used or needed.
 *
 * What it does: the fill follows the racer's air (a full bar = a full tank); it drains with a paler tail that catches
 * up, flashes white when air comes in, glows and runs a bright band along the fill while the racer boosts, with a
 * spark at its tip, shines across when it is full, and dims the button when a boost cannot be paid.
 *
 * Every piece is a copy of one of the game's own HUD draws of this frame (the air meter's plate) with our own
 * texture, so screen modes apply to it as to the rest of the HUD. Render only. One view on the screen (one player,
 * or online): with a split screen the game's own air meter stays.
 * Included by gx_render.c after the start charge gauge (gauge_quad, gauge_pt). */
int shoes_boost_meter(unsigned seat, float* fill, int* boosting, int* ready);  /* shoes_gear.c */

enum { BG_S = 3, BG_X0 = 22, BG_Y0 = 392, BG_W = 268, BG_H = 86 };  /* the plate picture: texels a game pixel, its box */
static int bg_tex_frame = -1, bg_tex_badge = -1, bg_tex_white = -1, bg_tex_glow = -1, bg_tex_star = -1;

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
static const float BG_PLATE[8][2] = {{60, 426}, {100, 427.5f}, {140, 431}, {254, 431}, {268, 450}, {140, 450}, {72, 452}, {58, 446}};
static const float BG_SLOT[4][2] = {{98, 436.5f}, {250.5f, 436.5f}, {256.5f, 444.5f}, {94, 444.5f}};
static void bg_make(void) {
    static int tried;
    if (tried) return;
    tried = 1;
    const float OR[3] = {1.0f, 0.60f, 0.12f};
    {   /* the plate, its slot, the cog and the rings */
        const int w = BG_W * BG_S, h = BG_H * BG_S;
        float* img = calloc((size_t)w * h * 4, sizeof(float));
        if (!img) return;
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                const float x = BG_X0 + ((float)i + 0.5f) / BG_S, y = BG_Y0 + ((float)j + 0.5f) / BG_S;
                float* o = &img[4 * (j * w + i)];
                {   /* a band of stripes round the lower left */
                    const float dx = x - 54, dy = y - 441, r = sqrtf(dx * dx + dy * dy);
                    float d = fabsf(r - 21.0f) - 3.6f;
                    const float s = fabsf(fmodf((x + y) * 0.28f + 100.0f, 1.0f) - 0.5f) * 2.0f;  /* 0..1 across a stripe */
                    d = fmaxf(d, (0.5f - s) * 1.8f);
                    d = fmaxf(d, (dx - dy) * 0.7071f - 3.0f);
                    bg_over(o, d, OR[0], OR[1], OR[2], 1.0f);
                }
                {   /* two rings */
                    float r = sqrtf((x - 47) * (x - 47) + (y - 432) * (y - 432));
                    bg_over(o, fabsf(r - 15.0f) - 1.7f, OR[0], OR[1], OR[2], 1.0f);
                    r = sqrtf((x - 67) * (x - 67) + (y - 456) * (y - 456));
                    bg_over(o, fabsf(r - 10.0f) - 1.7f, OR[0], OR[1], OR[2], 1.0f);
                }
                {   /* the cog */
                    const float dx = x - 56, dy = y - 439, r = sqrtf(dx * dx + dy * dy), a = atan2f(dy, dx);
                    float tooth = sinf(a * 12.0f) * 3.0f;
                    tooth = tooth < -1.0f ? -1.0f : tooth > 1.0f ? 1.0f : tooth;
                    const float d = r - (12.6f + 1.9f * tooth);
                    bg_over(o, d - 1.0f, 0.05f, 0.22f, 0.36f, 0.9f);
                    bg_over(o, d, 1.0f, 1.0f, 1.0f, 1.0f);
                    bg_over(o, r - 5.0f, 0.80f, 0.93f, 0.97f, 1.0f);
                }
                {   /* the plate: a soft shadow, the orange edge, a white rim, teal inside (lighter above) */
                    const float d = bg_poly(BG_PLATE, 8, x, y);
                    bg_over(o, bg_poly(BG_PLATE, 8, x - 2.0f, y - 2.5f) - 2.0f, 0.0f, 0.05f, 0.12f, 0.40f);
                    bg_over(o, d - 2.4f, OR[0], OR[1], OR[2], 1.0f);
                    bg_over(o, d - 0.9f, 1.0f, 1.0f, 1.0f, 1.0f);
                    const float t = bg_sat((y - 426.0f) / 25.0f), lit = bg_sat(1.0f - (y - 427.0f) / 6.0f) * 0.35f;
                    bg_over(o, d + 0.7f, 0.42f + (0.04f - 0.42f) * t + lit, 0.84f + (0.32f - 0.84f) * t + lit,
                            0.92f + (0.55f - 0.92f) * t + lit, 1.0f);
                }
                {   /* the slot */
                    const float d = bg_poly(BG_SLOT, 4, x, y);
                    bg_over(o, d - 1.3f, 0.0f, 0.03f, 0.08f, 1.0f);
                    bg_over(o, d, 0.03f, 0.10f, 0.22f, 1.0f);
                }
            }
        bg_tex_frame = bg_upload(img, w, h);
        free(img);
    }
    {   /* the button: a burst, a red disc, the letter B */
        const int n = 34 * BG_S;
        float* img = calloc((size_t)n * n * 4, sizeof(float));
        if (!img) return;
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++) {
                const float x = ((float)i + 0.5f) / BG_S - 17.0f, y = ((float)j + 0.5f) / BG_S - 17.0f;
                float* o = &img[4 * (j * n + i)];
                const float r = sqrtf(x * x + y * y), a = atan2f(y, x);
                const float tri = fabsf(fmodf(a * 14.0f / 6.2831853f + 100.0f, 1.0f) - 0.5f) * 2.0f;
                float d = r - (11.2f + 3.4f * tri);
                bg_over(o, d - 1.0f, 0.35f, 0.14f, 0.0f, 1.0f);
                bg_over(o, d, 1.0f, 0.62f + 0.25f * bg_sat(-y / 14.0f), 0.12f, 1.0f);
                bg_over(o, r - 9.4f, 1.0f, 1.0f, 1.0f, 1.0f);
                const float lit = bg_sat(0.5f - y / 14.0f) * 0.30f;
                bg_over(o, r - 8.3f, 0.80f + lit, 0.10f + lit, 0.14f + lit, 1.0f);
                d = fmaxf(fabsf(x + 2.9f) - 0.95f, fabsf(y) - 5.0f);  /* B: its stem, two bowls */
                for (int k = 0; k < 2; k++) {
                    const float cy = k ? 2.15f : -2.15f, bx = x + 0.3f, by = y - cy;
                    float bowl = fabsf(sqrtf(bx * bx + by * by) - 1.95f) - 0.85f;
                    if (bx < 0.0f) bowl = fminf(fmaxf(fabsf(by - 1.95f) - 0.85f, fmaxf(-bx - 2.6f, bx)), fmaxf(fabsf(by + 1.95f) - 0.85f, fmaxf(-bx - 2.6f, bx)));
                    d = fminf(d, bowl);
                }
                bg_over(o, d, 1.0f, 1.0f, 1.0f, 1.0f);
            }
        bg_tex_badge = bg_upload(img, n, n);
        free(img);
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
/* where the fill's edge is at fraction t (0 the slot's left end, 1 its right), at height y */
static float bg_slot_x(float t, float y) {
    const float l = 95.3f + (444.5f - y) * 0.5f, r = 254.4f - (444.5f - y) * 0.75f;
    return l + t * (r - l);
}
/* a piece of the slot between two fractions, between two heights */
static void bg_fill(GxFrame* f, const VoteBase* B, float t0, float t1, float yt, float yb, const float rgba[4]) {
    float bl[2], br[2], tl[2], tr[2];
    if (t1 <= t0 || bg_tex_white < 0) return;
    gauge_pt(bl, bg_slot_x(t0, yb), yb); gauge_pt(br, bg_slot_x(t1, yb), yb);
    gauge_pt(tl, bg_slot_x(t0, yt), yt); gauge_pt(tr, bg_slot_x(t1, yt), yt);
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

static void boost_gauge_frame(GxFrame* f) {
    static int off = -1;
    if (off < 0) off = getenv("SR_NO_BOOST_GAUGE") != NULL;
    if (off) return;
    const unsigned seat = shoes_charge_local_seat();
    float fill;
    int boosting, ready;
    if (!shoes_boost_meter(seat, &fill, &boosting, &ready)) return;
    /* the air meter's pieces, the lap panel at the bottom left, the HUD's word BOOST */
    enum { MAXP = 12, MAXL = 40 };
    BgPiece plates[MAXP], lap[MAXL], tank = {0, -1, -1};
    int np = 0, nl = 0, cu = -1, ct = -1, si = -1;
    VoteBase base = {-1}, word = {-1};
    float px = 0.0f, tank_v0 = 0.0f, tank_v1 = 0.0f;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0 || c->b != 6) continue;
        const int sheet = vote_tex_size(c, 512, 512);
        unsigned hud_seat = u->xfr[GX_XR_HUD_SEAT] & 0x0Fu;
        if (hud_seat && g_solo_me >= 0 && hud_seat != (unsigned)g_solo_seat + 1) continue;
        float b[4], u0, v0, u1, v1;
        uint32_t first;
        ov_bbox(f, c, u, &f->xtabs[ct], b);
        vote_uv(f, c, &u0, &v0, &u1, &v1);
        if (!bg_own_quad(f, c, &first)) continue;
        if (!sheet) {  /* another sheet's piece at the bottom left (the place) moves with the lap panel */
            if (b[1] < -0.25f && b[3] < -0.38f && b[2] > -0.93f && b[0] > -0.95f && nl < MAXL) lap[nl++] = (BgPiece){first, cu, ct};
            continue;
        }
        if (u0 > 0.945f && u0 < 0.975f && v0 > 0.135f && v0 < 0.152f && u1 - u0 < 0.03f && b[0] > 0.6f) {
            const float x = 0.5f * (b[0] + b[1]);
            if (np && fabsf(x - px) > 0.06f) return;  /* a second view's meter: a split screen keeps the game's own */
            px = x;
            if (base.cmd < 0) base = (VoteBase){(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1};
            if (np < MAXP) plates[np++] = (BgPiece){first, cu, ct};
        } else if (fabsf(u0 - 0.781f) < 0.01f && fabsf(v0 - 0.586f) < 0.01f && u1 > 0.89f && b[0] > 0.5f) {
            if (tank.cu >= 0) return;
            tank = (BgPiece){first, cu, ct};
            tank_v0 = v0; tank_v1 = v1;
        } else if (u0 < 0.01f && fabsf(v0 - 0.875f) < 0.012f && u1 < 0.14f) word = (VoteBase){(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1};
        else if (b[1] < -0.25f && b[3] < -0.38f && b[2] > -0.93f && b[0] > -0.95f && nl < MAXL) lap[nl++] = (BgPiece){first, cu, ct};
    }
    if (base.cmd < 0) return;
    bg_make();
    if (bg_tex_frame < 0 || bg_tex_white < 0) return;

    /* what the bar shows, eased a frame at a time */
    static struct { float shown, ghost, flash, hold; unsigned long long last; } s[8];
    const unsigned long long now = gx_frames_presented();
    if (now - s[seat].last > 30) { s[seat].shown = s[seat].ghost = fill; s[seat].flash = 0.0f; }
    if (now != s[seat].last) {
        if (fill > s[seat].shown + 0.004f) s[seat].flash = 1.0f;
        else s[seat].flash *= 0.86f;
        s[seat].shown = fill;
        if (fill >= s[seat].ghost) { s[seat].ghost = fill; s[seat].hold = 0.0f; }
        else if (boosting) s[seat].hold = 14.0f;                 /* the tail waits while the boost drains the bar */
        else if (s[seat].hold > 0.0f) s[seat].hold -= 1.0f;
        else s[seat].ghost = fmaxf(fill, s[seat].ghost - 0.012f);
        s[seat].last = now;
    }
    const float a = bg_sat(s[seat].shown), ghost = bg_sat(s[seat].ghost), flash = s[seat].flash;
    const float t = (float)(now % 100000ull);
    const float yt = 437.3f, yb = 443.7f;

    g_mode_nlater = 0;
    g_gauge_anchor = GX_ANCHOR_LEFT;
    if (boosting || a >= 0.995f) {  /* the light round the bar: strong and quick in a boost, slow when it is full */
        const float k = boosting ? 0.50f + 0.25f * sinf(t * 0.42f) : 0.16f + 0.10f * sinf(t * 0.07f);
        const float glow[4] = {0.35f, 0.92f, 1.0f, k};
        bg_img(f, &base, bg_tex_glow, 40.0f, 412.0f, 290.0f, 468.0f, glow);
    }
    {
        const float white[4] = {1, 1, 1, 1};
        bg_img(f, &base, bg_tex_frame, (float)BG_X0, (float)BG_Y0, (float)(BG_X0 + BG_W), (float)(BG_Y0 + BG_H), white);
    }
    if (ghost > a + 0.002f) {  /* what was just spent */
        const float tail[4] = {1.0f, 0.74f, 0.30f, 0.95f};
        bg_fill(f, &base, a, ghost, yt, yb, tail);
    }
    {   /* the fill: deep blue at the left to the HUD's light cyan, a bright band running along it in a boost */
        const int n = boosting ? 18 : 9;
        const float band = fmodf(t * 0.028f, 1.25f) - 0.1f;
        for (int k = 0; k < n; k++) {
            const float t0 = a * (float)k / n, t1 = a * (float)(k + 1) / n, tm = 0.5f * (t0 + t1);
            float c[4] = {0.06f + 0.30f * tm, 0.36f + 0.58f * tm, 1.0f, 1.0f};
            if (boosting) {
                const float d = (tm - band) / 0.07f, lit = 0.22f + 0.12f * sinf(t * 0.42f) + 0.6f * expf(-d * d);
                for (int q = 0; q < 3; q++) c[q] = fminf(1.0f, c[q] + lit * (1.0f - c[q]));
            }
            bg_fill(f, &base, t0, t1 + 0.0015f, yt, yb, c);
        }
        const float gleam[4] = {1.0f, 1.0f, 1.0f, 0.30f};
        bg_fill(f, &base, 0.0f, a, yt, yt + 2.3f, gleam);
    }
    if (flash > 0.03f) {  /* air came in */
        const float w[4] = {1.0f, 1.0f, 1.0f, 0.8f * flash};
        bg_fill(f, &base, 0.0f, a, yt, yb, w);
    }
    if (a >= 0.995f && !boosting) {  /* full: a shine crosses it now and then */
        const float p = (float)(now % 120ull) / 34.0f;
        if (p < 1.0f) {
            const float w[4] = {1.0f, 1.0f, 1.0f, 0.85f};
            bg_fill(f, &base, fmaxf(0.0f, p - 0.035f), fminf(1.0f, p + 0.035f), yt, yb, w);
        }
    }
    if ((boosting || flash > 0.25f) && a > 0.01f) {  /* a spark at the fill's tip, two smaller ones behind it */
        const float cx = bg_slot_x(a, 440.5f), size = 11.0f + 3.0f * sinf(t * 0.9f) + 6.0f * flash;
        const float sp[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        bg_img(f, &base, bg_tex_star, cx - size, 440.5f - size, cx + size, 440.5f + size, sp);
        if (boosting)
            for (int k = 0; k < 2; k++) {
                const unsigned h = (unsigned)(now / 3ull) * 2654435761u + (unsigned)k * 40503u;
                const float ox = (float)(h >> 8 & 31) + 6.0f, oy = (float)(h >> 16 & 7) - 3.5f, sz = 3.0f + (float)(h >> 24 & 3);
                if (cx - ox > bg_slot_x(0.0f, 440.5f)) bg_img(f, &base, bg_tex_star, cx - ox - sz, 440.5f + oy - sz, cx - ox + sz, 440.5f + oy + sz, sp);
            }
    }
    {   /* the button, and the HUD's own word beside it: dimmed while a boost cannot be paid */
        const float k = ready ? 1.0f : 0.45f, grow_by = boosting ? 1.5f + 0.8f * sinf(t * 0.42f) : 0.0f;
        const float tint[4] = {k, k, k, 1.0f};
        bg_img(f, &base, bg_tex_badge, 26.0f - grow_by, 393.0f - grow_by, 60.0f + grow_by, 427.0f + grow_by, tint);
        if (word.cmd >= 0) {
            float bl[2], br[2], tl[2], tr[2];
            gauge_pt(bl, 62.0f, 420.0f); gauge_pt(br, 120.0f, 420.0f); gauge_pt(tl, 62.0f, 403.5f); gauge_pt(tr, 120.0f, 403.5f);
            gauge_quad(f, &word, bl, br, tl, tr, tint);
        }
    }
    g_gauge_anchor = GX_ANCHOR_MIDDLE;
    bg_flush(f, base.cmd + 1);

    /* the game's air meter goes: its plates fold to a point, its frame keeps only the foot the speed stands on;
     * the lap panel moves up to make room */
    for (int k = 0; k < np; k++)
        for (int q = 1; q < 4; q++) memcpy(f->verts[plates[k].first + (uint32_t)q].pos, f->verts[plates[k].first].pos, 3 * sizeof(float));
    if (tank.cu >= 0 && tank_v1 > tank_v0) {
        const float keep = 0.30f, mid = 0.5f * (tank_v0 + tank_v1);
        GxVertex* v = &f->verts[tank.first];
        for (int k = 0; k < 4; k++) {
            if (v[k].tex[0][1] > mid) continue;  /* a top corner: towards the bottom corner of its side */
            int other = -1;
            for (int q = 0; q < 4; q++)
                if (v[q].tex[0][1] > mid && (other < 0 || fabsf(v[q].tex[0][0] - v[k].tex[0][0]) < fabsf(v[other].tex[0][0] - v[k].tex[0][0]))) other = q;
            if (other < 0) continue;
            for (int q = 0; q < 3; q++) v[k].pos[q] = v[other].pos[q] + (v[k].pos[q] - v[other].pos[q]) * keep;
            v[k].tex[0][1] = v[other].tex[0][1] + (v[k].tex[0][1] - v[other].tex[0][1]) * keep;
        }
    }
    for (int k = 0; k < nl; k++) bg_shift(f, &lap[k], 0.19f);
}
