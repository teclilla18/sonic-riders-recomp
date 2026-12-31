/* Soft round glows and rays of light out of plain triangles, part of gx_render.c */
enum { EM_GLOW_SIDES = 20 };
static float em_ease(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
static void em_glow(AuraCtx* a, const float c[3], const float right[3], const float up[3], float r, const float rgb[3], float al) {
    for (int s = 0; s < EM_GLOW_SIDES; s++) {
        const uint32_t v = a->f->nverts;
        for (int q = 0; q < 4; q++) {
            const float an = 6.2831853f * (float)(s + (q == 2 || q == 3)) / EM_GLOW_SIDES, l = q == 1 || q == 2 ? r : 0.0f;
            float p[3];
            for (int k = 0; k < 3; k++) p[k] = c[k] + l * (cosf(an) * right[k] + sinf(an) * up[k]);
            aura_put(a, p, rgb, l > 0 ? 0.0f : al);
        }
        aura_quad(a, v);
    }
}
static void em_ray(AuraCtx* a, const float p[3], const float q[3], const float eye[3], float w0, float w1, const float rgb0[3], const float rgb1[3], float a0, float a1) {
    float d[3], n[3];
    for (int k = 0; k < 3; k++) d[k] = q[k] - p[k];
    n[0] = d[1] * eye[2] - d[2] * eye[1]; n[1] = d[2] * eye[0] - d[0] * eye[2]; n[2] = d[0] * eye[1] - d[1] * eye[0];
    rr_norm3(n);
    for (int half = 0; half < 2; half++) {  /* bright along its middle */
        const uint32_t v = a->f->nverts;
        const float s = half ? -1.0f : 1.0f;
        float o0[3], o1[3];
        for (int k = 0; k < 3; k++) { o0[k] = p[k] + s * w0 * n[k]; o1[k] = q[k] + s * w1 * n[k]; }
        aura_put(a, p, rgb0, a0); aura_put(a, q, rgb1, a1); aura_put(a, o1, rgb1, 0.0f); aura_put(a, o0, rgb0, 0.0f);
        aura_quad(a, v);
    }
}
