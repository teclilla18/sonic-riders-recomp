/* The road under a place, from the stage's collision mesh. For a file that has rf, get3, dot3, guest and ld*; the same result on every machine. */
enum { ROAD_MESH = 0x81A16FE4 };
/* The road at p: the nearest surface that carries, from `above` over it to `below` under it. 1 found, 0 none or a place where one falls. */
static int road(const float p[3], float above, float below, float hit[3], float normal[3]) {
    const uint32_t m = ld32(ROAD_MESH);
    if (!guest(m) || ld16(m) != 0x0101u) return 0;
    const uint32_t n = ld16(m + 4);
    const float far = above + below;
    float best = 1e9f;
    uint32_t kind = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t e = m + 8 + 0x30u * i, type = ld32(e + 0x14) >> 16;
        if (type == 1u || type == 8u) continue;              /* walls, a half-pipe's edge */
        const float c[3] = {rf(e) - p[0], rf(e + 4) - p[1], rf(e + 8) - p[2]}, r2 = rf(e + 12);
        if (dot3(c, c) > r2 + 2.0f * far * sqrtf(r2) + far * far) continue;
        uint32_t lists = ld32(e + 0x10), v = ld32(e + 0x1C), at = ld32(e + 0x20);
        if (!guest(lists)) { lists += m; v += m; at += m; }
        if (!guest(lists) || !guest(v) || !guest(at)) continue;
        /* its lists: u16 kind, u16 triangles; kind bit 0 = a strip (two points more than triangles), else three points each.
         * A normal for every triangle, one list after the other. */
        for (uint32_t k = 0; k < ld8(e + 0x24); k++) {
            const uint32_t strip = ld16(lists + 4 * k) & 1u, tris = ld16(lists + 4 * k + 2);
            for (uint32_t t = 0; t < tris; t++) {
                const uint32_t tri = v + 12 * (strip ? t : 3 * t);
                float a[3], nn[3], b[3], g[3];
                get3(at + 12 * t, nn);
                if (!(nn[1] > 0.6f)) continue;               /* too steep to stand on */
                get3(tri, a);
                const float w[3] = {p[0] - a[0], p[1] - a[1], p[2] - a[2]}, s = dot3(nn, w) / nn[1];
                if (s < -above || s > below || fabsf(s) >= fabsf(best)) continue;
                int left = 1, right = 1;
                for (uint32_t i = 0; i < 3; i++) {           /* seen from above; a strip's triangles turn both ways */
                    get3(tri + 12 * i, b);
                    get3(tri + 12 * ((i + 1) % 3), g);
                    const float x = (g[2] - b[2]) * (p[0] - b[0]) - (g[0] - b[0]) * (p[2] - b[2]);
                    left &= x > -0.05f;
                    right &= x < 0.05f;
                }
                if (!left && !right) continue;
                best = s;
                kind = type;
                hit[0] = p[0]; hit[1] = p[1] - s; hit[2] = p[2];
                memcpy(normal, nn, 12);
            }
            v += 12 * (strip ? tris + 2 : 3 * tris);
            at += 12 * tris;
        }
    }
    return best < 1e8f && kind != 2u;
}

