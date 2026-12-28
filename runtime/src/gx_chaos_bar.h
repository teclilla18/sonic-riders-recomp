/* Running Gear Shadow's Chaos bar and the flash of his Chaos Control (chaos_shadow.c), part of gx_render.c. Drawn like the
 * other prompts through the HUD's own pieces, in the player's own view; laid out for a one-player screen (640 x 480). */
float chaos_bar(unsigned seat);
float chaos_flash(unsigned seat);

static int chaos_white(void) {
    static int tex = -1, tried;
    if (tried) return tex;
    tried = 1;
    uint8_t* px = malloc(4 * 4 * 4);
    if (!px) return -1;
    memset(px, 255, 4 * 4 * 4);
    tex = gx_texture_from_rgba(4, 4, px);
    if (tex < 0) free(px);
    return tex;
}
/* his green emerald, the picture of the gear card */
static int chaos_emerald(void) {
    static int tex = -1, tried;
    if (tried) return tex;
    tried = 1;
    int w = 0, h = 0, comp = 0;
    unsigned char* file = stbi_load("chaos/ability-card.png", &w, &h, &comp, 4);
    uint8_t* px = file ? malloc((size_t)w * h * 4) : NULL;
    if (px) {
        for (int y = 0; y < h; y++) memcpy(px + 4 * w * (h - 1 - y), file + 4 * w * y, 4 * (size_t)w);  /* bottom to top */
        tex = gx_texture_from_rgba((uint32_t)w, (uint32_t)h, px);
        if (tex < 0) free(px);
    }
    stbi_image_free(file);
    return tex;
}
/* a leaning piece: from x0 to x1 at the bottom, as the boost bar below it leans */
static void chaos_piece(GxFrame* f, const VoteBase* B, float x0, float x1, float yt, float yb, const float rgba[4]) {
    const float lean = 0.75f * (yb - yt);
    float bl[2], br[2], tl[2], tr[2];
    gauge_pt(bl, x0, yb); gauge_pt(br, x1, yb);
    gauge_pt(tl, x0 + lean, yt); gauge_pt(tr, x1 + lean, yt);
    gauge_quad(f, B, bl, br, tl, tr, rgba);
}
static void chaos_bar_draw(GxFrame* f, VoteBase base, int insert, float bar, float flash) {
    const int tex = chaos_white();
    if (tex < 0 || base.cmd < 0) return;
    g_mode_nlater = 0;
    g_gauge_tex = tex;
    if (flash > 0.0f) {
        const float light[4] = {1.0f, 0.55f + 0.45f * flash, 0.50f + 0.45f * flash, 0.85f * flash};
        const float bl[2] = {g_gauge_vx - 3.0f, g_gauge_vy - 3.0f}, br[2] = {g_gauge_vx + 3.0f, g_gauge_vy - 3.0f},
                    tl[2] = {g_gauge_vx - 3.0f, g_gauge_vy + 3.0f}, tr[2] = {g_gauge_vx + 3.0f, g_gauge_vy + 3.0f};
        gauge_quad(f, &base, bl, br, tl, tr, light);
    }
    if (bar >= 0.0f) {
        const float x0 = 392.0f, x1 = 512.0f, y0 = 402.0f, y1 = 411.0f, beat = 0.5f + 0.5f * sinf((float)(platform_now_ns() / 1000000ull % 700ull) * (6.2831853f / 700.0f));
        const float rim[4] = {0.80f, 0.82f, 0.86f, 0.90f}, slot[4] = {0.05f, 0.02f, 0.03f, 0.85f};
        const float full = bar >= 1.0f ? beat : 0.0f, red[4] = {1.0f, 0.10f + 0.55f * full, 0.08f + 0.45f * full, 1.0f}, shine[4] = {1.0f, 0.55f + 0.4f * full, 0.50f + 0.4f * full, 0.75f};
        chaos_piece(f, &base, x0 - 2.5f, x1 + 1.0f, y0 - 1.6f, y1 + 1.6f, rim);
        chaos_piece(f, &base, x0, x1, y0, y1, slot);
        if (bar > 0.004f) {
            chaos_piece(f, &base, x0, x0 + bar * (x1 - x0), y0, y1, red);
            chaos_piece(f, &base, x0 + 5.2f, x0 + 5.2f + bar * (x1 - x0), y0, y0 + 2.2f, shine);
        }
        const int gem = chaos_emerald();
        if (gem >= 0) {  /* dim until the bar is full */
            const float lit = bar >= 1.0f ? 1.0f : 0.45f, col[4] = {lit, lit, lit, 1.0f}, r = 15.0f + (bar >= 1.0f ? 1.5f * beat : 0.0f), cx = x0 - 5.0f, cy = 0.5f * (y0 + y1);
            float bl[2], br[2], tl[2], tr[2];
            gauge_pt(bl, cx - r, cy + r); gauge_pt(br, cx + r, cy + r);
            gauge_pt(tl, cx - r, cy - r); gauge_pt(tr, cx + r, cy - r);
            g_gauge_tex = gem;
            gauge_quad(f, &base, bl, br, tl, tr, col);
        }
    }
    g_gauge_tex = -1;
    gauge_insert(f, insert);
}
