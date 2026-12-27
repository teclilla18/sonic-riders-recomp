/* The gravity meter of the stages converted from Zero Gravity (gravity.c), part of gx_render.c: an upright bar at the left of
 * a player's view with the Z button above it (the picture gx_turb_prompt.h uses). Drawn through the HUD's own pieces like the
 * start charge gauge; our own shapes, no picture of either game. */
int gravity_meter(unsigned seat, float* fill, int* busy, int* ready);

static void gravity_hud_draw(GxFrame* f, unsigned seat, VoteBase base, int insert, int split) {
    float fill;
    int busy, ready;
    if (base.cmd < 0 || !gravity_meter(seat, &fill, &busy, &ready)) return;
    static float shown[8];
    const __typeof__(g_gauge_anchor) was = g_gauge_anchor;
    if (fabsf(shown[seat] - fill) > 0.3f) shown[seat] = fill;
    shown[seat] += (fill - shown[seat]) * 0.2f;
    fill = shown[seat];
    g_mode_nlater = 0;
    if (!split) g_gauge_anchor = GX_ANCHOR_LEFT;
    const float beat = 0.5f + 0.5f * sinf((float)(platform_now_ns() / 1000000ull % 500ull) * (6.2831853f / 500.0f));
    const float x = 40.0f, foot = split ? 440.0f : 335.0f, len = split ? 75.0f : 105.0f, top = foot - len;
    const float edge[4] = {0.93f, 0.90f, 1.0f, 0.95f}, back[4] = {0.10f, 0.05f, 0.20f, 0.85f};
    const float glow = busy ? 0.55f + 0.45f * beat : ready ? 1.0f : 0.45f;
    const float now[4] = {0.66f * glow, 0.28f * glow, 1.0f * glow, 1.0f}, hot[4] = {0.90f * glow, 0.70f * glow, 1.0f * glow, 1.0f};
    gauge_bar(f, &base, x, foot + 3.0f, x, top - 3.0f, 9.0f, 9.0f, edge);
    gauge_bar(f, &base, x, foot, x, top, 6.5f, 6.5f, back);
    if (fill > 0.01f) {
        gauge_bar(f, &base, x, foot, x, foot - len * fill, 6.5f, 6.5f, now);
        gauge_bar(f, &base, x - 2.5f, foot, x - 2.5f, foot - len * fill, 1.6f, 1.6f, hot);
    }
    for (int k = 1; k < 4; k++) gauge_bar(f, &base, x - 6.5f, foot - len * 0.25f * (float)k, x + 6.5f, foot - len * 0.25f * (float)k, 0.6f, 0.6f, back);
    const int tex = prompt_texture(1);
    if (tex >= 0) {
        const float h = 11.0f, w = h * (float)EMERALD_Z_W / (float)EMERALD_Z_H, y = top - 18.0f, dim = ready || busy ? 1.0f : 0.5f, c[4] = {dim, dim, dim, 1.0f};
        float bl[2], br[2], tl[2], tr[2];
        gauge_pt(bl, x - w, y + h); gauge_pt(br, x + w, y + h);
        gauge_pt(tl, x - w, y - h); gauge_pt(tr, x + w, y - h);
        g_gauge_tex = tex;
        gauge_quad(f, &base, bl, br, tl, tr, c);
        g_gauge_tex = -1;
    }
    g_gauge_anchor = was;
    gauge_insert(f, insert);
}
