/* The Y button of "Turbulence by button" (turb_button.c), part of gx_render.c: shown in a player's own view while
 * the game would pull them into a turbulence. It goes through the HUD's own pieces like the start charge gauge
 * (gauge_quad: the view's air meter plate gives the place, the state and the viewport), so it sits in the right
 * view of a split screen and of an online picture. The picture is made here, in code: a round light grey button
 * with a dark rim and a "Y", in the manner of the HUD's red B. Nothing of it comes from the game's files. */
int turb_button_prompt(unsigned racer_index);  /* turb_button.c */

#define TURB_ICON 64
static float turb_seg(float px, float py, float ax, float ay, float bx, float by) {  /* distance to a stroke */
    float dx = bx - ax, dy = by - ay, t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    float x = ax + t * dx - px, y = ay + t * dy - py;
    return sqrtf(x * x + y * y);
}
static float turb_cover(float d) { return d < -0.5f ? 1.0f : d > 0.5f ? 0.0f : 0.5f - d; }  /* edge, one pixel soft */
static int turb_icon_texture(void) {
    static int tex = -1, tried;
    if (tex >= 0 || tried) return tex;
    tried = 1;
    uint8_t* px = calloc(TURB_ICON * TURB_ICON, 4);
    if (!px) return -1;
    const float c = TURB_ICON * 0.5f, R = c - 1.5f;
    for (int y = 0; y < TURB_ICON; y++)
        for (int x = 0; x < TURB_ICON; x++) {
            float fx = (float)x + 0.5f, fy = (float)y + 0.5f, d = sqrtf((fx - c) * (fx - c) + (fy - c) * (fy - c));
            float disc = turb_cover(d - R), rim = turb_cover(d - (R - 5.0f));  /* 1 on the face, 0 on the rim around it */
            /* the face: light grey, lighter towards the top left like a lit button */
            float lit = 1.0f - 0.22f * ((fx - c) + (fy - c)) / R;
            float face[3] = {0.80f * lit, 0.82f * lit, 0.84f * lit}, edge[3] = {0.20f, 0.21f, 0.24f};
            /* the letter: two arms and a stem */
            float s = turb_seg(fx, fy, c - 11.0f, c - 15.0f, c, c + 1.0f);
            float s2 = turb_seg(fx, fy, c + 11.0f, c - 15.0f, c, c + 1.0f), s3 = turb_seg(fx, fy, c, c + 1.0f, c, c + 16.0f);
            if (s2 < s) s = s2;
            if (s3 < s) s = s3;
            float ink = turb_cover(s - 4.2f);
            float col[3];
            for (int k = 0; k < 3; k++) {
                float v = face[k] * rim + edge[k] * (1.0f - rim);
                v = v * (1.0f - ink) + edge[k] * ink;
                col[k] = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
            }
            uint8_t* o = px + 4 * (TURB_ICON * (TURB_ICON - 1 - y) + x);  /* rows go bottom to top */
            o[0] = (uint8_t)(col[0] * 255.0f + 0.5f);
            o[1] = (uint8_t)(col[1] * 255.0f + 0.5f);
            o[2] = (uint8_t)(col[2] * 255.0f + 0.5f);
            o[3] = (uint8_t)(disc * 255.0f + 0.5f);
        }
    tex = gx_texture_from_rgba(TURB_ICON, TURB_ICON, px);
    if (tex < 0) free(px);
    return tex;
}

/* one view's button, put into the frame at `insert` (after that view's air meter plate). The caller has set the
 * view (g_gauge_vx / vy / s); the place is given in the gauge's 640 x 480 layout, measured from the view's bottom.
 * split: the screen shows more than one player's view. */
static void turb_prompt_draw(GxFrame* f, VoteBase base, int insert, int split) {
    int tex = turb_icon_texture();
    if (tex < 0 || base.cmd < 0) return;
    g_mode_nlater = 0;
    /* a slow pulse, so the eye finds it (picture only) */
    float beat = 0.5f + 0.5f * sinf((float)(platform_now_ns() / 1000000ull % 700ull) * (6.2831853f / 700.0f));
    /* low, right of the middle (user, 2026-12-24): between the lap bar and the speed meter, clear of the character
     * in every view. A split screen's views are half as high: a little smaller there. */
    const float cx = split ? 392.0f : 448.0f, cy = split ? 452.0f : 446.0f,  /* split: left of the map that hangs there */ h = (split ? 14.0f : 19.0f) + 2.0f * beat, white[4] = {1, 1, 1, 1};
    float bl[2], br[2], tl[2], tr[2];
    gauge_pt(bl, cx - h, cy + h); gauge_pt(br, cx + h, cy + h);
    gauge_pt(tl, cx - h, cy - h); gauge_pt(tr, cx + h, cy - h);
    g_gauge_tex = tex;
    gauge_quad(f, &base, bl, br, tl, tr, white);
    g_gauge_tex = -1;
    unsigned n = g_mode_nlater;
    if (!n) return;
    uint32_t ntail = f->ncmds - (uint32_t)insert;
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
