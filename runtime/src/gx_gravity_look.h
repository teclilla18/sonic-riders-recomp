/* How the picture looks during a gravity move of the stages converted from Zero Gravity (gravity.c), part of gx_render.c. As in
 * that game: while a move is held the whole picture under the HUD turns over (bright grey, colours reversed) and a dark swirling lens
 * grows out of the racer in the first steps; as he shoots off the colours are back and the picture rushes past in white streaks.
 * One plate over the view, blended: 0.66 x (1 - what is there) + 0.36 x what is there. Our own shapes, no picture of either game. */
int gravity_look_view(unsigned seat, int* held, int* rush);

enum { GL_N = 256 };
static int gl_white = -1, gl_lens = -1, gl_rays = -1;
static float gl_hash(int k) { const float v = sinf((float)k * 127.1f + 311.7f) * 43758.5453f; return v - floorf(v); }
static int gl_make(int kind) {
    uint8_t* px = malloc(GL_N * GL_N * 4);
    if (!px) return -1;
    for (int j = 0; j < GL_N; j++)
        for (int i = 0; i < GL_N; i++) {
            uint8_t* o = px + 4 * (j * GL_N + i);
            const float x = ((float)i + 0.5f) / (GL_N / 2) - 1.0f, y = ((float)j + 0.5f) / (GL_N / 2) - 1.0f, r = sqrtf(x * x + y * y), a = atan2f(y, x);
            float c[4] = {1, 1, 1, 1};
            if (kind == 1) {                                     /* the lens: blue, green and violet clouds, clear in the middle */
                const float t = a + 1.6f * r, u = 0.5f + 0.5f * sinf(3.0f * t + 4.0f * r + 1.3f * sinf(5.0f * a - 6.0f * r)),
                            v = 0.5f + 0.5f * sinf(5.0f * t - 7.0f * r + 1.7f * sinf(2.0f * a + 9.0f * r));
                c[0] = 0.10f + 0.24f * u * (1 - v); c[1] = 0.12f + 0.34f * v * (1 - u) + 0.08f * u; c[2] = 0.20f + 0.42f * u + 0.12f * v;
                c[3] = r > 0.99f ? 0.0f : 0.66f * fminf(1.0f, fmaxf(0.0f, (r - 0.16f) / 0.5f)) * (0.65f + 0.35f * fabsf(u - v)) + (r > 0.95f ? 0.12f : 0.0f);
            } else if (kind == 2) {                              /* streaks out of the middle */
                const float s = (a / 6.2831853f + 0.5f) * 200.0f;
                const int k = (int)s;
                const float w = s - (float)k, n = gl_hash(k % 200) * (1 - w) + gl_hash((k + 1) % 200) * w;
                c[3] = n * n * n * fminf(1.0f, fmaxf(0.0f, (r - 0.12f) * 1.6f));
            }
            for (int q = 0; q < 4; q++) o[q] = (uint8_t)(255.0f * fminf(1.0f, fmaxf(0.0f, c[q])) + 0.5f);
        }
    const int id = gx_texture_from_rgba(GL_N, GL_N, px);
    if (id < 0) free(px);
    return id;
}
static void gl_plate(GxFrame* f, const VoteBase* B, int tex, float x, float y, float hw, float hh, const float rgba[4], uint32_t blend) {
    const float bl[2] = {x - hw, y - hh}, br[2] = {x + hw, y - hh}, tl[2] = {x - hw, y + hh}, tr[2] = {x + hw, y + hh};
    const unsigned n = g_mode_nlater;
    g_gauge_tex = tex;
    gauge_quad(f, B, bl, br, tl, tr, rgba);
    g_gauge_tex = -1;
    if (g_mode_nlater == n || !blend) return;
    f->unis = grow(f->unis, &f->cap_unis, f->nunis + 1, sizeof *f->unis);        /* the HUD's state with this blend */
    f->unis[f->nunis] = f->unis[g_mode_later[n].state.a];
    f->unis[f->nunis].bp[0x41] = blend;
    g_mode_later[n].state.a = f->nunis++;
}
/* x, y, w, h: the view (clip space: its middle and half its size). Returns how many commands went in at `insert`. */
static int gravity_look_draw(GxFrame* f, unsigned seat, VoteBase base, int insert, float x, float y, float w, float h, int alone) {
    int held, rush;
    if (base.cmd < 0 || !gravity_look_view(seat, &held, &rush)) return 0;
    if (gl_white < 0) { gl_white = gl_make(0); gl_lens = gl_make(1); gl_rays = gl_make(2); }
    if (gl_white < 0 || gl_lens < 0 || gl_rays < 0) return 0;
    const uint32_t before = f->ncmds;
    const float over = alone ? 3.0f : 1.0f;                      /* wide screens: past the 4:3 picture's sides */
    enum { TURNED = 1 | 1 << 3 | 4 << 5 | 3 << 8, OVER = 1 | 1 << 3 | 5 << 5 | 4 << 8 };
    g_mode_nlater = 0;
    if (held >= 0) {
        const float c[4] = {0.66f, 0.66f, 0.67f, 0.36f};
        gl_plate(f, &base, gl_white, x, y, w * over, h, c, TURNED);
        if (held >= 2 && held < 30) {
            const float r = 0.085f * (float)(held - 1), l[4] = {1, 1, 1, held < 13 ? 1.0f : 1.0f - (float)(held - 13) / 17.0f};
            gl_plate(f, &base, gl_lens, x, y - 0.12f * h, w * r, h * r * 4.0f / 3.0f, l, OVER);
        }
    } else {
        const float t = (float)rush, a = t < 8.0f ? t / 8.0f : fmaxf(0.0f, 1.0f - (t - 8.0f) / 12.0f), l[4] = {1, 1, 1, 0.85f * a};
        gl_plate(f, &base, gl_rays, x, y + 0.06f * h, w * 1.9f, h * 1.9f, l, OVER);
    }
    gauge_insert(f, insert);
    return (int)(f->ncmds - before);
}
