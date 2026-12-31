/* Fire that looks like fire (user, 2026-12-30: the Flame Shield's smooth waves and streaks did not), part of gx_render.c: two pictures painted once in code.
 * FIRE_FLAME: one flame in 16 pictures that run in a circle, white-hot at its root, orange, dark red where it tears off.
 * FIRE_SKIN: burning gas without an edge in any direction, for a surface. */
enum { FIRE_FLAME, FIRE_SKIN, FIRE_CELLS = 4, FIRE_W = 48, FIRE_H = 64, FIRE_TILE = 96 };
static float fire_noise(float x, float y, int px, int py, int seed) {   /* smooth noise that repeats after px, py */
    const float fx = floorf(x), fy = floorf(y);
    float u = x - fx, v = y - fy;
    const int x0 = (((int)fx % px) + px) % px, y0 = (((int)fy % py) + py) % py, x1 = (x0 + 1) % px, y1 = (y0 + 1) % py;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
#define FIRE_AT(a, b) aura_hash((uint32_t)((a) * 73 + (b) * 1031 + seed * 7919 + 11))
    const float a = FIRE_AT(x0, y0), b = FIRE_AT(x1, y0), c = FIRE_AT(x0, y1), d = FIRE_AT(x1, y1);
#undef FIRE_AT
    return a + (b - a) * u + (c + (d - c) * u - a - (b - a) * u) * v;
}
static void fire_colour(float heat, uint8_t* o) {                      /* what is cooler is redder, and thinner */
    static const float at[5] = {0.0f, 0.22f, 0.46f, 0.74f, 1.0f}, c[5][3] = {{0.22f, 0.01f, 0.0f}, {0.70f, 0.07f, 0.01f}, {1.0f, 0.36f, 0.03f}, {1.0f, 0.74f, 0.18f}, {1.0f, 0.97f, 0.78f}};
    heat = heat < 0 ? 0 : heat > 1 ? 1 : heat;
    int k = 0;
    while (k < 3 && heat > at[k + 1]) k++;
    const float u = (heat - at[k]) / (at[k + 1] - at[k]);
    for (int i = 0; i < 3; i++) o[i] = (uint8_t)(255.0f * (c[k][i] + u * (c[k + 1][i] - c[k][i])));
    o[3] = (uint8_t)(255.0f * em_ease(heat / 0.40f));
}
static int fire_picture(int which) {
    static int tex[2] = {-2, -2};
    if (tex[which] != -2) return tex[which];
    const int w = which == FIRE_FLAME ? FIRE_CELLS * FIRE_W : FIRE_TILE, h = which == FIRE_FLAME ? FIRE_CELLS * FIRE_H : FIRE_TILE;
    uint8_t* px = malloc((size_t)w * (size_t)h * 4u);
    if (!px) return tex[which] = -1;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        uint8_t* o = px + 4 * (j * w + i);
        if (which == FIRE_SKIN) {
            const float x = (float)i / (float)w, y = (float)j / (float)h;
            const float wx = fire_noise(4 * x, 4 * y, 4, 4, 1) - 0.5f, wy = fire_noise(4 * x, 4 * y, 4, 4, 2) - 0.5f;
            float heat = 0, much = 0.55f;
            for (int q = 0, n = 5; q < 3; q++, n *= 2, much *= 0.5f) heat += much * (1.0f - fabsf(2.0f * fire_noise((float)n * (x + 0.22f * wx), (float)n * (y + 0.22f * wy), n, n, 5 + q) - 1.0f));   /* bright veins */
            fire_colour(1.9f * (heat - 0.47f), o);
            continue;
        }
        const int cell = j / FIRE_H * FIRE_CELLS + i / FIRE_W;
        const float p = (float)cell / (float)(FIRE_CELLS * FIRE_CELLS), x = 2.0f * ((float)(i % FIRE_W) + 0.5f) / FIRE_W - 1.0f, y = 1.0f - ((float)(j % FIRE_H) + 0.5f) / FIRE_H;
        const float sway = fire_noise(1.5f * x + 9.0f, 2.2f * y - 4.0f * p, 64, 4, 21) - 0.5f, curl = fire_noise(3.0f * x + 9.0f, 4.5f * y - 8.0f * p, 64, 8, 22) - 0.5f;
        const float bent = x + (0.95f * sway + 0.45f * curl) * powf(y, 0.8f), wide = 0.80f * sqrtf(fminf(1.0f, 4.0f * y + 0.12f)) * powf(fmaxf(0.0f, 1.0f - y), 0.62f);
        const float eat = 0.60f * fire_noise(3.2f * bent + 9.0f, 3.4f * y - 8.0f * p, 64, 8, 23) + 0.40f * fire_noise(6.5f * bent + 9.0f, 6.5f * y - 16.0f * p, 64, 16, 24);
        const float in = wide > 0.01f ? 1.0f - fabsf(bent) / wide : -1.0f;
        fire_colour(1.25f * in + 0.42f * (1.0f - y) - (0.45f + 1.35f * y) * eat + 0.12f, o);
        o[3] = in <= 0 ? 0 : (uint8_t)((float)o[3] * em_ease(y / 0.16f));
    }
    tex[which] = gx_texture_from_rgba((uint32_t)w, (uint32_t)h, px);   /* keeps px */
    return tex[which];
}
/* a flame that faces the eye: from `root` along `way` (its length = its height); picture 0 to 15 */
static void fire_flame(AuraCtx* a, const float root[3], const float way[3], const float eye[3], float wide, uint32_t picture, float al) {
    float side[3] = {way[1] * eye[2] - way[2] * eye[1], way[2] * eye[0] - way[0] * eye[2], way[0] * eye[1] - way[1] * eye[0]};
    if (rr_len3(side) < 1e-4f || al <= 0.004f) return;
    rr_norm3(side);
    static const float white[3] = {1, 1, 1};
    const uint32_t v = a->f->nverts;
    const float cu = (float)(picture % FIRE_CELLS), cv = (float)(picture / FIRE_CELLS % FIRE_CELLS);
    for (int q = 0; q < 4; q++) {
        const float s = q == 1 || q == 2 ? 1.0f : -1.0f, h = q > 1 ? 1.0f : 0.0f;
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = root[k] + h * way[k] + s * wide * side[k];
        aura_put(a, p, white, al);
        GxVertex* o = &a->f->verts[a->f->nverts - 1];
        o->tex[0][0] = (cu + 0.5f + 0.48f * s) / FIRE_CELLS;
        o->tex[0][1] = (cv + (h > 0.5f ? 0.01f : 0.99f)) / FIRE_CELLS;
    }
    aura_quad(a, v);
}
/* The Flame Shield: "Fireball Energy Sphere" by dabori (supplied by the maintainer, 2026-12-30), which stands still: here its fire flows. items/fire-sphere.png
 * (tools/item_fire_sphere.py) is its pattern by the direction from the middle. Every point of the ball looks the pattern up a little way back along a stream that
 * curls and rises; two such looks, half a turn of the clock apart, take over from each other, so nothing ever jumps back. 0 = his heart; on: how strong; open: how
 * far it has burst; t: steps */
static void fire_stream(const float n[3], float t, float o[3]) {
    const float a = sinf(3.1f * n[1] + 1.7f * n[2] + 0.021f * t), b = sinf(2.7f * n[2] - 2.1f * n[0] + 0.017f * t + 2.0f), c = sinf(2.9f * n[0] + 2.3f * n[1] - 0.019f * t + 4.0f);
    const float w[3] = {0.8f * a + 0.5f * c, 0.8f * b, 0.8f * c - 0.5f * a};   /* turns about this, and climbs */
    o[0] = w[1] * n[2] - w[2] * n[1]; o[1] = w[2] * n[0] - w[0] * n[2] + 0.9f * (1.0f - n[1] * n[1]); o[2] = w[0] * n[1] - w[1] * n[0];
}
static void fire_shield(GxFrame* f, const uint32_t* transform, const float right[3], const float up[3], const float eye[3], float t, float on, float open) {
    enum { AROUND = 48, UP = 26, EMBERS = 14, TURN = 84 /* steps a look lasts */ };
    static const float white[3] = {1.0f, 0.97f, 0.92f}, glow[3] = {1.0f, 0.42f, 0.08f}, ember[3] = {1.0f, 0.62f, 0.18f};
    static int pic[1], tried;
    const int tex = chaos_picture("items/fire-sphere.png", pic, &tried, 1, 0);
    const float R = 1.10f * open;
    psy_room(f, 2 * AROUND * UP + (1 + EMBERS) * EM_GLOW_SIDES);
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    uint32_t first = f->nidx;
    if (tex >= 0) {
        for (int look = 0; look < 2; look++) {
            const float clock = t / TURN + 0.5f * (float)look, x = clock - floorf(clock), part = 1.0f - fabsf(2.0f * x - 1.0f);
            const uint32_t v0 = f->nverts;
            for (int j = 0; j <= UP; j++) for (int i = 0; i <= AROUND; i++) {
                const float an = 6.2831853f * (float)i / AROUND, la = 3.1415927f * (float)j / UP, n[3] = {sinf(la) * cosf(an), cosf(la), sinf(la) * sinf(an)};
                float s[3], d[3];
                fire_stream(n, t, s);
                for (int k = 0; k < 3; k++) d[k] = n[k] - 0.62f * (x - 0.5f) * s[k];
                rr_norm3(d);
                const float face = n[0] * eye[0] + n[1] * eye[1] + n[2] * eye[2], rim = powf(1.0f - fabsf(face), 1.4f);
                const float r = R * (1.0f + 0.030f * sinf(5.0f * n[1] + 3.0f * n[0] - 0.16f * t) + 0.022f * sinf(7.0f * n[2] - 4.0f * n[1] - 0.23f * t)), p[3] = {r * n[0], r * n[1], r * n[2]};
                aura_put(&a, p, white, on * part * (face > 0 ? 0.42f + 0.80f * rim : 0.30f + 0.55f * rim));      /* he is seen through it; its rim is thick */
                /* the pattern's own turn: a slow one of the whole ball; the seam: the way round that is nearest to this point's own */
                float u = atan2f(d[2], d[0]) / 6.2831853f;
                u += roundf((float)i / AROUND - u);
                GxVertex* o = &f->verts[f->nverts - 1];
                o->tex[0][0] = u + 0.0012f * t + 0.37f * (float)look;
                o->tex[0][1] = 1.0f - acosf(fmaxf(-1.0f, fminf(1.0f, d[1]))) / 3.1415927f;   /* chaos_picture turns it upside down */
            }
            for (uint32_t j = 0; j < UP; j++) for (uint32_t i = 0; i < AROUND; i++) {
                const uint32_t k = v0 + j * (AROUND + 1u) + i, q[6] = {k, k + 1u, k + AROUND + 2u, k, k + AROUND + 2u, k + AROUND + 1u};
                memcpy(f->idx + f->nidx, q, sizeof q);
                f->nidx += 6;
            }
        }
        aura_submit(f, transform, first, tex, 2);
    }
    first = f->nidx;
    const float c[3] = {0, 0, 0};
    em_glow(&a, c, right, up, 1.6f * R, glow, 0.10f * on);
    for (uint32_t i = 0; i < EMBERS; i++) {
        const float cycle = 34.0f + 20.0f * aura_hash(i + 200u), x = fmodf(t + 80.0f * aura_hash(i + 240u), cycle) / cycle, an = 6.2831853f * aura_hash(i + 280u) + 1.2f * x, r = R * (0.75f + 0.45f * aura_hash(i + 320u));
        const float p[3] = {r * cosf(an), (-0.5f + 2.3f * x) * R, r * sinf(an)};
        em_glow(&a, p, right, up, 0.035f + 0.03f * aura_hash(i + 360u), ember, on * sinf(3.1415927f * x));
    }
    aura_submit(f, transform, first, -1, 0);
}
