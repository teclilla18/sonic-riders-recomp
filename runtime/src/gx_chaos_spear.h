/* Running Gear Shadow's Chaos Spear (chaos_shadow.c), part of gx_render.c: made of the emerald effects' glows and rays, no
 * pictures. Space: the bolt's head at 0, +z = the way it flies. word: bits 0-15 steps since the start, 16-17 what; bit 19: a bike's fire (gx_bike_fire.h); bit 18: the aura,
 * 20-21 of which ability, 24-31 how strong. */
enum { SPEAR_FLIES, SPEAR_HITS, SPEAR_LOCK, CHAOS_BLAST };
#include "gx_chaos_blast.h"
#include "gx_chaos_aura.h"
#include "gx_bike_fire.h"
#include "gx_psycho_smash.h"
#include "gx_axel_tornado.h"
static void missile_show(const uint32_t* transform, uint32_t now, int which, unsigned seat);   /* gx_missiles.h */
static void missile_sight_show(const uint32_t* transform, uint32_t tick, int which);
static void item_trap_show(const uint32_t* transform, uint32_t since, int spikes, float out, unsigned seat);
static void item_shield_show(const uint32_t* transform, uint32_t tick, int kind, float left, int burst);  /* gx_items.h */
static void item_fx_show(const uint32_t* transform, uint32_t tick, int what, float amount, unsigned seat);
static void chaos_spear_show(const uint32_t* transform, uint32_t word, unsigned seat) {
    enum { GLOWS = 26, RAYS = 40 };
    static const float white[3] = {1.0f, 1.0f, 0.88f}, gold[3] = {1.0f, 0.86f, 0.20f}, leaf[3] = {0.70f, 1.0f, 0.25f};
    const uint32_t tick = word & 0xFFFFu, what = word >> 16 & 3u;
    const float t = (float)tick;
    if (word >> 19 & 1u) {
        if (word >> 20 & 1u) bike_trail_show(transform, tick, word >> 21 & 7u);
        else if (word >> 18 & 1u) jet_flame_show(transform, tick, word >> 21 & 7u, (float)(word >> 24) / 255.0f);
        else bike_exhaust_show(transform, tick, word >> 21 & 7u, (float)(word >> 24) / 255.0f);
        return;
    }
    if ((word >> 20 & 15u) == 11u) { item_fx_show(transform, tick, (int)(word >> 24 & 15u), (float)(word >> 28) / 15.0f, seat); return; }
    if ((word >> 20 & 15u) == 4u) { missile_show(transform, tick, (int)(word >> 16 & 3u), seat); return; }
    if ((word >> 20 & 15u) == 12u) { missile_sight_show(transform, tick, 0); return; }
    if (word >> 18 & 1u) { chaos_aura_show(transform, tick, (int)(word >> 20 & 7u), (float)(word >> 24) / 255.0f); return; }
    if ((word >> 20 & 15u) == 9u || (word >> 20 & 15u) == 10u) { item_trap_show(transform, tick, word >> 20 & 1u, (float)(word >> 24) / 255.0f, seat); return; }
    if ((word >> 20 & 15u) == 8u) { item_shield_show(transform, tick, (int)(word >> 24 & 3u), (float)(word >> 26) / 63.0f, (int)(word >> 16 & 1u)); return; }
    if ((word >> 20 & 15u) == 15u) { axel_trail_show(transform, tick, (float)(word >> 24) / 255.0f, seat); return; }
    if ((word >> 20 & 7u) == 7u) { axel_tornado_show(transform, tick, (float)(word >> 24) / 255.0f); return; }
    if ((word >> 20 & 7u) == 6u) { chaos_gone_show(transform, tick, word >> 24 & 1u); return; }
    if ((word >> 20 & 7u) == 5u) { teleport_dash_show(transform, tick, 0.25f * (float)(word >> 24)); return; }
    if (word >> 20 & 1u) { psycho_smash_show(transform, tick, word >> 21 & 1u, (float)(word >> 24) / 255.0f); return; }
    if (what == CHAOS_BLAST) { chaos_blast_show(transform, tick); return; }
    float m[12], right[3], up[3], eye[3];
    memcpy(m, transform, sizeof m);
    for (int k = 0; k < 3; k++) { right[k] = m[k]; up[k] = m[4 + k]; eye[k] = m[8 + k]; }
    right[2] *= AURA_FWD; up[2] *= AURA_FWD; eye[2] *= AURA_FWD;  /* aura_put turns z */
    rr_norm3(right); rr_norm3(up); rr_norm3(eye);
    GxFrame* f = frame();
    const uint32_t quads = GLOWS * EM_GLOW_SIDES + 2 * RAYS;
    if (f->nverts + 4 * quads > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + 4 * quads, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + 6 * quads, sizeof *f->idx);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    if (what == SPEAR_FLIES) {
        const float grow_in = em_ease((t + 1.0f) / 4.0f), len = 3.6f * grow_in;
        const float head[3] = {0, 0, 0.9f}, waist[3] = {0, 0, -0.5f}, tail[3] = {0, 0, -len};
        em_ray(&a, waist, head, eye, 0.42f, 0.02f, gold, white, 0.95f, 1.0f);   /* the point, the shaft, both with a white core */
        em_ray(&a, waist, tail, eye, 0.42f, 0.04f, gold, leaf, 0.95f, 0.0f);
        em_ray(&a, waist, head, eye, 0.17f, 0.01f, white, white, 1.0f, 1.0f);
        em_ray(&a, waist, tail, eye, 0.17f, 0.02f, white, gold, 1.0f, 0.0f);
        for (int b = 0; b < 4; b++) {                                          /* lightning round it, new every other step */
            float p[3] = {0, 0, 0.5f};
            for (int k = 0; k < 6; k++) {
                const uint32_t seed = tick / 2u * 977u + (uint32_t)(b * 131 + k * 17);
                const float an = 6.2831853f * aura_hash(seed), r = 0.18f + 0.42f * aura_hash(seed + 5u);
                const float q[3] = {r * cosf(an), r * sinf(an), p[2] - len * 0.17f};
                em_ray(&a, p, q, eye, 0.045f, 0.035f, white, b & 1 ? leaf : gold, 0.9f, 0.55f);
                memcpy(p, q, sizeof p);
            }
        }
        for (int k = 0; k < 6; k++) {
            const float c[3] = {0, 0, 0.3f - 0.5f * (float)k};
            em_glow(&a, c, right, up, (0.95f - 0.11f * (float)k) * grow_in, k < 2 ? gold : leaf, 0.42f - 0.055f * (float)k);
        }
    } else if (what == SPEAR_HITS) {
        const float last = 22.0f, on = 1.0f - em_ease(t / last), out = em_ease(t / 9.0f), c[3] = {0, 0, 0};
        em_glow(&a, c, right, up, 1.2f + 3.2f * out, gold, 0.75f * on);
        em_glow(&a, c, right, up, 0.6f + 1.3f * out, white, on);
        for (int k = 0; k < 30; k++) {
            const uint32_t seed = (uint32_t)k * 409u + 77u;
            const float an = 6.2831853f * aura_hash(seed), h = 2.0f * aura_hash(seed + 3u) - 1.0f, w = sqrtf(1.0f - h * h), d[3] = {w * cosf(an), h, w * sinf(an)};
            const float r0 = 0.3f + 2.4f * out * (0.4f + 0.6f * aura_hash(seed + 9u)), r1 = r0 + (0.5f + 1.3f * aura_hash(seed + 11u)) * on;
            const float p[3] = {d[0] * r0, d[1] * r0, d[2] * r0}, q[3] = {d[0] * r1, d[1] * r1, d[2] * r1};
            em_ray(&a, p, q, eye, 0.09f * on + 0.01f, 0.01f, white, k & 1 ? leaf : gold, on, 0.1f);
        }
    } else {  /* the racer it would strike: four arcs that turn round him */
        const float turn = 0.05f * t, r = 1.55f + 0.10f * sinf(0.15f * t);
        for (int k = 0; k < 24; k++) {
            if (k % 6 > 3) continue;
            float p[3], q[3];
            const float a0 = turn + 6.2831853f * (float)k / 24.0f, a1 = turn + 6.2831853f * (float)(k + 1) / 24.0f;
            for (int i = 0; i < 3; i++) { p[i] = r * (cosf(a0) * right[i] + sinf(a0) * up[i]); q[i] = r * (cosf(a1) * right[i] + sinf(a1) * up[i]); }
            em_ray(&a, p, q, eye, 0.10f, 0.10f, gold, gold, 0.95f, 0.95f);
        }
    }
    aura_submit(f, transform, first, -1, 0);
}
