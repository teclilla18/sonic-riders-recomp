/* rpi4_rightcol.h: the presented picture's right edge on the Raspberry Pi 4 build (SR_RPI4; included by render_vk.c
 * only, before present_picture).
 *
 * In the wide modes the EFB width factor is not a whole number of pixels: Fit to screen at 1080p gives 854/640, so at
 * 1.25x the game's viewport is 640 * 1.334375 * 1.25 = 1067.5 pixels wide. XSC rounds the copy's right edge up to
 * 1068, and column 1067 (centre 1067.5, on the viewport's edge) is never drawn: it keeps the clear colour or an older
 * frame (black or blue in the captures), and the screen shows it as a 1-2 pixel line on the right (the display
 * controller or the GPU scales 1068 columns to 1920). Here the right edge is rounded down to the last column the
 * viewport covers (1067): the picture is 0.09% wider, the line is gone. Whole edges (4:3, 800) do not change.
 *
 * SR_NO_RIGHTCOL=1: as before (XSC). */
#ifndef RPI4_RIGHTCOL_H
#define RPI4_RIGHTCOL_H
#include <math.h>
#include <stdlib.h>

static uint32_t rpi4_pic_xsc(uint32_t v) {
    static int off = -1;
    if (off < 0) {
        off = getenv("SR_NO_RIGHTCOL") != NULL;
        rt_log("[vk] picture right edge: %s", off ? "rounded (SR_NO_RIGHTCOL)" : "last covered column");
    }
    if (off) return XSC(v);
    return (uint32_t)floorf((float)v * g_k * g_s + 0.001f);  /* the epsilon keeps whole edges whole (float error) */
}
#define PIC_XSC(v) rpi4_pic_xsc(v)

/* The GPU path (headless, full-screen menus) scales the picture with a linear filter: when it enlarges, the last
 * screen pixel's centre lands past the last texel's centre (Fit 1080p: 600 rows over 0.42..1079.58, 0.23 texel into
 * the next row) and mixes up to ~22% of what lies outside the picture (another frame, clear colour) into the right
 * column and the bottom row. The KMS path has its guard column and row instead. Here, for each axis where that
 * happens, the texture rect is shrunk so the last covered pixel's centre lands on the last texel's centre. The left
 * and top edges stay (the texture's own edge at 0 clamps). uv in EFB fractions, [xl, xr) x [yt, yb) the picture's
 * texels, px its screen rect. */
static float rpi4_edge_span(float s, float p0, float p1) {
    float t = floorf(p1 - 0.5f) + 0.5f - p0;  /* the last pixel centre inside [p0, p1), from p0 */
    if (s <= 1.0f || t <= 0.0f || s * t / (p1 - p0) <= s - 0.5f) return s;  /* already on or before the last texel's centre */
    return (s - 0.5f) * (p1 - p0) / t;
}
static void rpi4_pic_uv_edges(float uv[4], float xl, float xr, float yt, float yb, const float px[4]) {
    if (getenv("SR_NO_RIGHTCOL")) return;
    uv[2] = (xl + rpi4_edge_span(xr - xl, px[0], px[2])) / (float)EFB_W;
    uv[3] = (yt + rpi4_edge_span(yb - yt, px[1], px[3])) / (float)EFB_H;
}
#endif
