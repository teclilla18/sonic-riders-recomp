/* The items' pictures (items.c), part of gx_render.c: a shield round its racer and how it breaks; the slot on the screen. */
#include "items.h"
/* 0 = his heart, the world's axes. kind ITEM_FLAME .. ITEM_AQUA; left 1..0 = its time; burst: it has just taken a hit, tick = steps since */
static void item_shield_show(const uint32_t* transform, uint32_t tick, int kind, float left, int burst) {
    enum { AROUND = 28, UP = 16, RAYS = 40 };
    static const float body[3][3] = {{0.95f, 0.20f, 0.03f}, {0.26f, 0.20f, 1.0f}, {0.06f, 0.36f, 0.95f}}, light[3][3] = {{1.0f, 0.66f, 0.14f}, {1.0f, 0.96f, 0.45f}, {0.62f, 0.92f, 1.0f}};
    const int k = kind - ITEM_FLAME;
    if (k < 0 || k > 2) return;
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int i = 0; i < 3; i++) { right[i] = m[i]; up[i] = m[4 + i]; eye[i] = m[8 + i]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, AROUND * UP + 2 * RAYS * 4 + 8 * EM_GLOW_SIDES);
    uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float t = (float)tick, open = burst ? 1.0f + 1.1f * em_ease(t / 22.0f) : 1.0f, warn = left < 0.12f && !burst ? 0.45f + 0.55f * sinf(0.55f * t) : 1.0f,
                on = burst ? 1.0f - em_ease(t / 24.0f) : fmaxf(0.15f, warn), R = 1.06f * open;
#define SHELL(u, v, p, al, c) do { const float an_ = 6.2831853f * (u), la_ = 3.1415927f * (v), n_[3] = {sinf(la_) * cosf(an_), cosf(la_), sinf(la_) * sinf(an_)}; \
        const float face_ = fabsf(n_[0] * eye[0] + n_[1] * eye[1] + n_[2] * eye[2]), rim_ = powf(1.0f - fminf(1.0f, face_), 2.2f); \
        const float wave_ = k == 0 ? 0.5f + 0.5f * sinf(9.0f * la_ + 0.42f * t + 2.0f * sinf(3.0f * an_ - 0.2f * t)) : k == 1 ? powf(fabsf(sinf(2.5f * an_ + 0.31f * t + 1.7f * sinf(5.0f * la_ - 0.4f * t))), 14.0f) : \
                            0.5f + 0.5f * sinf(5.0f * n_[1] + 3.0f * n_[0] + 0.13f * t); \
        const float r_ = R * (1.0f + (k == 2 ? 0.035f * sinf(4.0f * n_[1] + 0.16f * t) : k == 0 ? 0.03f * wave_ : 0.0f)); \
        for (int q_ = 0; q_ < 3; q_++) { (p)[q_] = r_ * n_[q_]; (c)[q_] = body[k][q_] + (light[k][q_] - body[k][q_]) * fminf(1.0f, 0.75f * rim_ + 0.55f * wave_ * (k == 1)); } \
        (al) = 0.62f * on * ((k == 0 ? 0.03f : 0.10f) + 0.90f * rim_ + (k == 0 ? 0.30f * rim_ + 0.10f : k == 1 ? 0.75f : 0.10f) * wave_); } while (0)
    for (int j = 0; j < UP; j++)
        for (int i = 0; i < AROUND; i++) {
            const uint32_t v0 = f->nverts;
            const float u0 = (float)i / AROUND, u1 = (float)(i + 1) / AROUND, v0f = (float)j / UP, v1f = (float)(j + 1) / UP, uu[4] = {u0, u1, u1, u0}, vv[4] = {v0f, v0f, v1f, v1f};
            for (int q = 0; q < 4; q++) { float p[3], c[3], al; SHELL(uu[q], vv[q], p, al, c); aura_put(&a, p, c, al); }
            aura_quad(&a, v0);
        }
#undef SHELL
    aura_submit(f, transform, first, -1, 2);                /* over the picture: its colour holds on a bright road; the rest is light */
    first = f->nidx;
    if (k == 0) for (uint32_t i = 0; i < RAYS; i++) {      /* tongues that leave the shell upwards */
        const float cycle = 15.0f + 8.0f * aura_hash(i), x = fmodf(t + 40.0f * aura_hash(i + 60u), cycle) / cycle, an = 6.2831853f * aura_hash(i + 9u) + 0.03f * t, la = 0.5f + 1.7f * aura_hash(i + 23u);
        const float s = R * sinf(la), p[3] = {s * cosf(an), R * cosf(la) + 0.25f * x, s * sinf(an)}, q[3] = {p[0] * (1.0f - 0.25f * x), p[1] + 0.42f + 0.2f * x, p[2] * (1.0f - 0.25f * x)};
        em_ray(&a, p, q, eye, 0.15f * (1.0f - 0.5f * x), 0.02f, light[0], body[0], 0.55f * on * (1.0f - x), 0.0f);
    }
    if (k == 1) for (uint32_t i = 0; i < 9; i++) {         /* arcs that jump over it, new ones every four steps */
        const uint32_t seed = (tick / 4u) * 97u + i * 31u;
        float an = 6.2831853f * aura_hash(seed), la = 0.4f + 2.3f * aura_hash(seed + 3u), p[3] = {R * sinf(la) * cosf(an), R * cosf(la), R * sinf(la) * sinf(an)};
        for (uint32_t j = 0; j < 4; j++) {
            an += 0.75f * (aura_hash(seed + 7u * j + 11u) - 0.4f); la += 0.55f * (aura_hash(seed + 5u * j + 17u) - 0.5f);
            const float r = R * (1.0f + 0.12f * aura_hash(seed + j)), q[3] = {r * sinf(la) * cosf(an), r * cosf(la), r * sinf(la) * sinf(an)};
            em_ray(&a, p, q, eye, 0.030f, 0.020f, light[1], body[1], 0.75f * on, 0.6f * on);
            memcpy(p, q, sizeof q);
        }
    }
    if (k == 2) {                                          /* two lights on the bubble, small ones rising in it */
        const float h[3] = {-0.42f * right[0] * R + 0.52f * up[0] * R + 0.6f * eye[0], -0.42f * right[1] * R + 0.52f * up[1] * R + 0.6f * eye[1], -0.42f * right[2] * R + 0.52f * up[2] * R + 0.6f * eye[2]};
        em_glow(&a, h, right, up, 0.20f, light[2], 0.85f * on);
        for (uint32_t i = 0; i < 6; i++) {
            const float cycle = 50.0f + 30.0f * aura_hash(i), x = fmodf(t + 90.0f * aura_hash(i + 40u), cycle) / cycle, an = 6.2831853f * aura_hash(i + 7u) + 0.02f * t, r = 0.55f * R * (0.4f + aura_hash(i + 77u));
            const float c[3] = {r * cosf(an), (-0.8f + 1.5f * x) * R, r * sinf(an)};
            em_glow(&a, c, right, up, 0.05f + 0.04f * aura_hash(i + 3u), light[2], 0.7f * on * sinf(3.1415927f * x));
        }
    }
    if (burst) {
        const float c[3] = {0, 0, 0};
        em_glow(&a, c, right, up, 1.3f * open, light[k], 0.8f * on * on);
        for (uint32_t i = 0; i < 24; i++) {                /* pieces fly off */
            const float an = 6.2831853f * aura_hash(i + 5u), la = 3.1415927f * aura_hash(i + 50u), n[3] = {sinf(la) * cosf(an), cosf(la), sinf(la) * sinf(an)}, r0 = R * (1.0f + 0.05f * t * aura_hash(i + 90u)), r1 = r0 + 0.35f;
            const float p[3] = {r0 * n[0], r0 * n[1], r0 * n[2]}, q[3] = {r1 * n[0], r1 * n[1], r1 * n[2]};
            em_ray(&a, p, q, eye, 0.05f, 0.015f, light[k], body[k], on, 0.0f);
        }
    }
    aura_submit(f, transform, first, -1, 0);
}
/* The stars: 0 = his heart, +z ahead. Twinkling four-pointed stars run round him on two rings and are left behind, their colours go round; left 1..0: they go out */
static void item_stars_show(const uint32_t* transform, uint32_t tick, float left) {
    enum { STARS = 22, SPARKS = 34 };
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int i = 0; i < 3; i++) { right[i] = m[i]; up[i] = m[4 + i]; eye[i] = m[8 + i]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, STARS * (4 + EM_GLOW_SIDES) + SPARKS * EM_GLOW_SIDES + 2 * EM_GLOW_SIDES);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float t = (float)tick, on = left < 0.99f ? left * (0.6f + 0.4f * sinf(0.6f * t)) : 1.0f, none[3] = {0, 0, 0};
    static const float white[3] = {1, 1, 1};
#define HUE(h, c) do { const float h_ = (h) - floorf(h); for (int q_ = 0; q_ < 3; q_++) { const float d_ = fabsf(fmodf(h_ * 6.0f + (q_ == 0 ? 0.0f : q_ == 1 ? 4.0f : 2.0f), 6.0f) - 3.0f) - 1.0f; (c)[q_] = 0.35f + 0.65f * fmaxf(0.0f, fminf(1.0f, d_)); } } while (0)
    float c0[3];
    HUE(0.011f * t, c0);
    em_glow(&a, none, right, up, 1.05f, c0, 0.30f * on);
    for (uint32_t i = 0; i < STARS; i++) {
        const int ring = (int)(i & 1u);
        const float an = 6.2831853f * (float)i / STARS + (ring ? -0.13f : 0.16f) * t, tilt = ring ? 0.75f : -0.65f, r = 1.02f + 0.08f * sinf(0.2f * t + (float)i);
        const float p[3] = {r * cosf(an), r * sinf(an) * sinf(tilt) + 0.05f, r * sinf(an) * cosf(tilt)}, big = (0.10f + 0.10f * aura_hash(i + 3u)) * (0.6f + 0.4f * sinf(0.45f * t + 2.0f * (float)i));
        float c[3];
        HUE(0.011f * t + (float)i / STARS, c);
        for (int k = 0; k < 4; k++) {                      /* four points */
            const float x = k == 0 ? 1.0f : k == 1 ? -1.0f : 0.0f, y = k == 2 ? 1.0f : k == 3 ? -1.0f : 0.0f, len = 2.3f * big;
            const float q[3] = {p[0] + len * (x * right[0] + y * up[0]), p[1] + len * (x * right[1] + y * up[1]), p[2] + len * (x * right[2] + y * up[2])};
            em_ray(&a, p, q, eye, 0.34f * big, 0.004f, white, c, on, 0.1f * on);
        }
        em_glow(&a, p, right, up, 1.2f * big, c, 0.7f * on);
    }
    for (uint32_t i = 0; i < SPARKS; i++) {                /* what falls behind */
        const float life = 18.0f + 14.0f * aura_hash(i), u = t / life + aura_hash(i + 80u), n = floorf(u), x = u - n;
        const uint32_t seed = i * 977u + (uint32_t)n * 131u;
        const float an = 6.2831853f * aura_hash(seed), r = 0.9f * aura_hash(seed + 3u), p[3] = {r * cosf(an), r * sinf(an) - 0.2f * x, -0.3f - 3.4f * x};
        float c[3];
        HUE(0.011f * t + aura_hash(seed + 9u), c);
        em_glow(&a, p, right, up, (0.05f + 0.05f * aura_hash(seed + 11u)) * (1.0f - 0.6f * x), c, on * (1.0f - x));
    }
#undef HUE
    aura_submit(f, transform, first, -1, 0);
}
/* Power Sneakers: 0 = the ground under him, +z ahead. Streaks from his feet, red, white and gold, and rings of air he runs through */
static void item_sneakers_show(const uint32_t* transform, uint32_t tick, float left) {
    enum { STREAKS = 34, RINGS = 3, AROUND = 24 };
    static const float col[3][3] = {{1.0f, 0.12f, 0.06f}, {1.0f, 0.96f, 0.90f}, {1.0f, 0.72f, 0.12f}}, red[3] = {0.9f, 0.05f, 0.03f};
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int i = 0; i < 3; i++) { right[i] = m[i]; up[i] = m[4 + i]; eye[i] = m[8 + i]; }
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    psy_room(f, STREAKS + RINGS * AROUND + 2 * EM_GLOW_SIDES);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    const float t = (float)tick, on = left;
    for (uint32_t i = 0; i < STREAKS; i++) {
        const float life = 9.0f + 7.0f * aura_hash(i), u = t / life + aura_hash(i + 40u), n = floorf(u), x = u - n;
        const uint32_t seed = i * 613u + (uint32_t)n * 89u;
        const float side = 0.55f * (aura_hash(seed) - 0.5f) + (i & 1u ? 0.18f : -0.18f), y = 0.05f + 0.55f * aura_hash(seed + 5u) * aura_hash(seed + 6u), z = 0.15f - 3.2f * x;
        const float p[3] = {side, y, z}, q[3] = {side * 1.15f, y + 0.05f, z - 0.9f - 1.3f * aura_hash(seed + 7u)};
        em_ray(&a, p, q, eye, 0.055f, 0.012f, col[i % 3u], red, 0.9f * on * (1.0f - x), 0.0f);
    }
    for (int k = 0; k < RINGS; k++) {
        const float x = fmodf(t / 22.0f + (float)k / RINGS, 1.0f), r = 0.35f + 0.85f * x, z = 0.5f - 3.0f * x, al = 0.40f * on * sinf(3.1415927f * x);
        for (int i = 0; i < AROUND; i++) {
            const uint32_t v = f->nverts;
            for (int j = 0; j < 4; j++) {
                const float an = 6.2831853f * (float)(i + (j == 1 || j == 2)) / AROUND, w = j < 2 ? r : r + 0.10f, p[3] = {w * cosf(an), 0.62f + w * sinf(an), z};
                aura_put(&a, p, j < 2 ? col[1] : col[0], j < 2 ? al : 0.0f);
            }
            aura_quad(&a, v);
        }
    }
    const float feet[3] = {0, 0.15f, 0};
    em_glow(&a, feet, right, up, 0.55f, col[0], 0.45f * on);
    aura_submit(f, transform, first, -1, 0);
}
/* ---- the slot, under the rings: what he holds in the game's leaning frame, the Y button beside it; a new one flies there from the middle ---- */
static void item_hud_draw(GxFrame* f, VoteBase base, int insert, int item, uint32_t since) {
    static int pic[2][ITEMS], tried[2][ITEMS];
    char path[64], small[64];
    if (item <= 0 || item >= ITEMS || base.cmd < 0) return;
    snprintf(path, sizeof path, "items/%s.png", item_file(item));
    snprintf(small, sizeof small, "items/%s-slot.png", item_file(item));
    const int tex = chaos_picture(path, &pic[0][item], &tried[0][item], 1, 0), slot = chaos_picture(small, &pic[1][item], &tried[1][item], 1, 0), white = chaos_white();
    if (white < 0) return;
    g_mode_nlater = 0;
    const float in = em_ease((float)since / 10.0f), fly = em_ease(((float)since - 34.0f) / 16.0f), beat = 0.5f + 0.5f * sinf((float)(race_clock_ns() / 1000000ull % 900ull) * (6.2831853f / 900.0f));
    /* one player: under the rings; two (a view shows 240 of the layout's 480 from the bottom) and four (its middle 458, 343 high): clear of their own panels */
    const int views = g_gauge_views;
    const float sx = views > 2 ? (g_gauge_vx < 0.0f ? 300.0f : 316.0f) : views > 1 ? 132.0f : 66.0f, sy = views > 2 ? 262.0f : views > 1 ? 362.0f : 168.0f,
                px = 320.0f, py = views > 2 ? 250.0f : views > 1 ? 330.0f : 175.0f, big = views > 1 ? 40.0f : 52.0f, small_ = views > 1 ? 21.0f : 26.0f;
    const float x = px + (sx - px) * fly, y = py + (sy - py) * fly, r = (big + (small_ - big) * fly) * (0.3f + 0.7f * in) * (1.0f + 0.10f * sinf(3.1415927f * in));
    const float rim[4] = {0.96f, 0.78f, 0.20f, 0.95f * fly}, dark[4] = {0.05f, 0.05f, 0.14f, 0.72f * fly}, full[4] = {1, 1, 1, in};
    g_gauge_tex = white;
    chaos_piece(f, &base, x - r - 8.0f, x + r - 2.0f, y - r - 1.5f, y + r + 1.5f, rim);
    chaos_piece(f, &base, x - r - 6.4f, x + r - 3.6f, y - r, y + r, dark);
    chaos_image(f, &base, fly < 0.5f || slot < 0 ? tex : slot, x - r + 6.0f, y - r + 1.0f, x + r + 4.0f, y + r - 1.0f, full);  /* the whole monitor, then its screen */
    if (fly > 0.5f) {
        const float h = 9.5f + 0.9f * beat, w = h * (float)TURB_Y_W / (float)TURB_Y_H, cx = x + r + 17.0f, cy = y + r - 8.0f;
        chaos_image(f, &base, prompt_texture(0), cx - w, cy - h, cx + w, cy + h, full);
    }
    g_gauge_tex = -1;
    gauge_insert(f, insert);
}
