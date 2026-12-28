/* The Y button of "Turbulence with Y" (turb_button.c), part of gx_render.c: shown in a player's own view while
 * the game would pull them into a turbulence. It goes through the HUD's own pieces like the start charge gauge
 * (gauge_quad: the view's air meter plate gives the place, the state and the viewport), so it sits in the right
 * view of a split screen and of an online picture. The picture is the GameCube controller's Y button from Xelu's
 * CC0 prompt pack (turb_y_icon.h, credits there and in the README). Nothing of it comes from the game's files. */
#include "turb_y_icon.h"
#include "emerald_z_icon.h"
int emerald_prompt(unsigned seat);  /* emerald_form.c: Z turns him Super now */
int turb_button_prompt(unsigned racer_index);  /* turb_button.c */

static int prompt_texture(int z) {
    static int texs[2] = {-1, -1}, trieds[2];
    if (texs[z] >= 0 || trieds[z]) return texs[z];
    trieds[z] = 1;
    const int w = z ? EMERALD_Z_W : TURB_Y_W, h = z ? EMERALD_Z_H : TURB_Y_H;
    uint8_t* px = malloc((size_t)w * h * 4);
    if (!px) return -1;
    for (int y = 0; y < h; y++)  /* the texture's rows go bottom to top */
        memcpy(px + 4 * w * (h - 1 - y), (z ? k_emerald_z_rgba : k_turb_y_rgba) + 4 * w * y, 4 * (size_t)w);
    texs[z] = gx_texture_from_rgba((uint32_t)w, (uint32_t)h, px);
    if (texs[z] < 0) free(px);
    return texs[z];
}

/* the pieces gathered in g_mode_later go into the frame at command 'insert' */
static void prompt_put(GxFrame* f, int insert) {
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

/* one view's button, put into the frame at `insert` (after that view's air meter plate). The caller has set the
 * view (g_gauge_vx / vy / s); the place is given in the gauge's 640 x 480 layout, measured from the view's bottom.
 * split: the screen shows more than one player's view. */
/* z: the emerald ability's Z instead, on the left side of the view (both can show) */
static void turb_prompt_draw(GxFrame* f, VoteBase base, int insert, int split, int z) {
    int tex = prompt_texture(z);
    if (tex < 0 || base.cmd < 0) return;
    g_mode_nlater = 0;
    /* a slow pulse, so the eye finds it (picture only) */
    float beat = 0.5f + 0.5f * sinf((float)(platform_now_ns() / 1000000ull % 700ull) * (6.2831853f / 700.0f));
    /* right of the middle, a little above half the view's height: where the user circled it (2026-12-24), on the way
     * ahead and clear of the character. A split screen's views use the same spot of their own, smaller: two halves
     * are 240 of the layout's 480 high, four quarters use a smaller scale (g_gauge_s). The button is wider than
     * high, as on the controller. */
    const int quarter = split && g_gauge_s < 1.0f;
    const float right = quarter ? 394.0f : split ? 385.0f : 423.0f, cx = z ? 640.0f - right : right, cy = quarter ? 297.0f : split ? 352.0f : 223.0f;
    const float h = ((split ? 13.0f : 18.0f) + 2.0f * beat) * (z ? 1.35f : 1.0f), w = z ? h * (float)EMERALD_Z_W / (float)EMERALD_Z_H : h * (float)TURB_Y_W / (float)TURB_Y_H;
    const float white[4] = {1, 1, 1, 1};
    float bl[2], br[2], tl[2], tr[2];
    gauge_pt(bl, cx - w, cy + h); gauge_pt(br, cx + w, cy + h);
    gauge_pt(tl, cx - w, cy - h); gauge_pt(tr, cx + w, cy - h);
    g_gauge_tex = tex;
    gauge_quad(f, &base, bl, br, tl, tr, white);
    g_gauge_tex = -1;
    prompt_put(f, insert);
}
