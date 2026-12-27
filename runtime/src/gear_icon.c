/* gear_icon.c: Extreme Gear pictures rendered at run time from a racer model in the player's own game data.
 *
 * The first user is Sonic's Shoes: its Player Entry picture is the pair of shoes of Sonic's own racer model (the
 * feet of his skinned body plus the rigid toe and heel pieces), with their own textures, drawn at a three-quarter
 * angle like the built-in gear pictures. Nothing is stored in our files: the model is read from the player's disc
 * (or a mod that replaces it) each time, so a changed model gives a changed picture.
 *
 * The racer file, after unpacking (USA rev 0 PS00, 133088 bytes, [confirmed] 2026-12-04):
 *   chunks "NGIF" (file info), "NGTL" (texture names), "NGOB" (object), "NOF0", "NEND"; chunk sizes little endian,
 *   data big endian; pointers relative to the end of the NGIF chunk;
 *   then a texture archive: per texture "GCIX" {u32 size LE, u32 index BE, u32 0} and "GVRT" {u32 size LE,
 *   u16 0, u8 flags, u8 GX format, u16 w, u16 h, data}.
 *   NGOB +8: the object. Object: centre[3], radius, nMaterial, pMaterial, nVtxList, pVtxList, nPrim, pPrim,
 *   nNode, depth, pNode, nPalette, nSubobj, pSubobj, nTex (4 bytes each).
 *   Material list {type, ptr}; a textured material holds 0x400C0101 followed by its texture index.
 *   Vertex list {type, ptr} -> 7 attribute slots {u16 kind, u16 count, ptr}: 0 position (kind 1: f32 xyz),
 *   1 normal (kind 3: s8 xyz, 1/64), 3 texture coordinate (kind 2: s16 st, 1/256).
 *   Primitive list {type, ptr} -> {u32, display list, size, 0}: a GX display list (CP vertex descriptor, then
 *   indexed draws). Sub-object {type, nMeshset, pMeshset, nTex, pTex}; mesh set 0x24 bytes {centre[3], radius,
 *   node, palette, material, vertex list, primitive}.
 * The gear board is in the same file: one large mesh set at ground level, left out by size. */
#include "gear_icon.h"
#include "game_addrs.h"
#include "running_shoes.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#include "runtime.h"

#define CGLTF_IMPLEMENTATION
#include "third_party/cgltf.h"
#include "third_party/stb_image.h"

void gx_decode_guest(uint8_t* out, uint32_t addr, int fmt, uint32_t w, uint32_t h);

typedef struct {
    uint32_t ea, size, base;  /* file in guest memory; base: pointer origin (file offset) */
    int bad;
} File;

static uint32_t f32u(File* f, uint32_t off) {  /* u32 at a file offset */
    if (off > f->size || f->size - off < 4) { f->bad = 1; return 0; }
    return ld32(f->ea + off);
}
static uint32_t p32(File* f, uint32_t ptr) { return f32u(f, f->base + ptr); }  /* u32 at a pointer */
static uint8_t p8(File* f, uint32_t ptr) {
    uint32_t off = f->base + ptr;
    if (off >= f->size) { f->bad = 1; return 0; }
    return ld8(f->ea + off);
}
static uint16_t p16(File* f, uint32_t ptr) { return (uint16_t)(p8(f, ptr) << 8 | p8(f, ptr + 1)); }
static float pf(File* f, uint32_t ptr) {
    uint32_t u = p32(f, ptr);
    float x;
    memcpy(&x, &u, 4);
    return x;
}
static uint32_t le32(File* f, uint32_t off) {
    uint32_t u = f32u(f, off);
    return u >> 24 | (u >> 8 & 0xFF00u) | (u << 8 & 0xFF0000u) | u << 24;
}

/* ---- textures (decoded on demand) ---- */
#define MAX_TEX 16
typedef struct {
    int w, h;
    uint8_t* px;
} Tex;

static int find_texture(File* f, uint32_t after, int index, Tex* t) {
    for (uint32_t off = after & ~3u; off + 0x30 <= f->size; off += 4) {
        if (f32u(f, off) != 0x47434958u) continue;  /* "GCIX" */
        uint32_t gl = le32(f, off + 4);
        if ((int)f32u(f, off + 8) != index || gl > 0x40) continue;
        uint32_t g = off + 8 + gl;
        if (f32u(f, g) != 0x47565254u) return 0;  /* "GVRT" */
        uint32_t fmtw = f32u(f, g + 8), wh = f32u(f, g + 12);
        int fmt = (int)(fmtw & 0xFF), w = (int)(wh >> 16), h = (int)(wh & 0xFFFF);
        if (w < 8 || h < 8 || w > 1024 || h > 1024 || fmt == 8 || fmt == 9 || fmt == 10 || fmt > 14) return 0;
        if (f->bad || g + 16 > f->size) return 0;
        t->px = (uint8_t*)malloc((size_t)w * h * 4);
        if (!t->px) return 0;
        gx_decode_guest(t->px, f->ea + g + 16, fmt, (uint32_t)w, (uint32_t)h);
        t->w = w;
        t->h = h;
        return 1;
    }
    return 0;
}

static void tex_sample(const Tex* t, float u, float v, float out[3]) {
    if (!t->px) { out[0] = out[1] = out[2] = 200; return; }
    float x = u * t->w - 0.5f, y = v * t->h - 0.5f;
    float fx = floorf(x), fy = floorf(y), ax = x - fx, ay = y - fy;
    int ix = (int)fx, iy = (int)fy;
    for (int k = 0; k < 3; k++) {
        float c[4];
        for (int j = 0; j < 4; j++) {
            int xx = ((ix + (j & 1)) % t->w + t->w) % t->w, yy = ((iy + (j >> 1)) % t->h + t->h) % t->h;
            c[j] = t->px[(yy * t->w + xx) * 4 + k];
        }
        float a = c[0] + (c[1] - c[0]) * ax, b = c[2] + (c[3] - c[2]) * ax;
        out[k] = a + (b - a) * ay;
    }
}

/* ---- vertex lists ---- */
typedef struct {
    uint32_t pos, nrm, tex;
    uint32_t npos, nnrm, ntex;
    int ok;
} VList;

static VList read_vlist(File* f, uint32_t p) {
    VList v = {0};
    uint32_t a0 = p32(f, p), a1 = p32(f, p + 8), a3 = p32(f, p + 24);
    if (a0 >> 16 != 1 || (a1 && a1 >> 16 != 3) || (a3 && a3 >> 16 != 2)) return v;
    v.npos = a0 & 0xFFFF; v.pos = p32(f, p + 4);
    v.nnrm = a1 ? (a1 & 0xFFFF) : 0; v.nrm = a1 ? p32(f, p + 12) : 0;
    v.ntex = a3 ? (a3 & 0xFFFF) : 0; v.tex = a3 ? p32(f, p + 28) : 0;
    v.ok = !f->bad;
    return v;
}

/* ---- the scene: triangles in model space ---- */
typedef struct {
    float p[3][3], n[3][3], uv[3][2];
    int tex;
    int side;
    int cuff, soap;
} Tri;
#define MAX_TRIS 16384
typedef struct {
    Tri* t;
    int n;
} Scene;

static void add_tri(Scene* s, File* f, const VList* vl, const uint16_t idx[3][3], int tex) {
    if (s->n >= MAX_TRIS) return;
    Tri* t = &s->t[s->n];
    for (int k = 0; k < 3; k++) {
        uint32_t pi = idx[k][0], ni = idx[k][1], ti = idx[k][2];
        if (pi >= vl->npos) return;
        for (int c = 0; c < 3; c++) t->p[k][c] = pf(f, vl->pos + pi * 12 + 4 * (uint32_t)c);
        for (int c = 0; c < 3; c++) t->n[k][c] = ni < vl->nnrm ? (int8_t)p8(f, vl->nrm + ni * 3 + (uint32_t)c) / 64.0f : 0;
        for (int c = 0; c < 2; c++) t->uv[k][c] = ti < vl->ntex ? (int16_t)p16(f, vl->tex + ti * 4 + 2 * (uint32_t)c) / 256.0f : 0;
    }
    t->tex = tex;
    if (!f->bad) s->n++;
}

/* One GX display list: the vertex descriptor (CP 0x50 / 0x60) and indexed draws. Only indexed position, normal
 * and first texture coordinate are supported (matrix indices are skipped); anything else ends the list. */
static void read_dlist(Scene* s, File* f, const VList* vl, uint32_t dl, uint32_t size, int tex) {
    uint32_t vlo = 0, vhi = 0, o = dl, e = dl + size;
    while (o < e && !f->bad) {
        uint8_t c = p8(f, o);
        if (c == 0x00) { o++; continue; }
        if (c == 0x08) {
            uint8_t reg = p8(f, o + 1);
            uint32_t val = p32(f, o + 2);
            if (reg == 0x50) vlo = val;
            if (reg == 0x60) vhi = val;
            o += 6;
            continue;
        }
        if (c == 0x10) { o += 5 + 4 * ((uint32_t)p16(f, o + 1) + 1); continue; }
        if (c == 0x61) { o += 5; continue; }
        uint8_t kind = c & 0xF8;
        if (kind < 0x80 || kind > 0xB8) return;  /* not a draw: stop */
        uint32_t cnt = p16(f, o + 1);
        o += 3;
        /* attribute sizes: matrix indices (direct, 1 byte), then pos, nrm, col0, col1, tex0..7 */
        int mtx = (int)(vlo & 1) + 0;
        for (int b = 1; b <= 8; b++) mtx += (int)(vlo >> b & 1);
        int at[12], stride = mtx;
        for (int i = 0; i < 4; i++) at[i] = (int)(vlo >> (9 + 2 * i) & 3);
        for (int i = 0; i < 8; i++) at[4 + i] = (int)(vhi >> (2 * i) & 3);
        for (int i = 0; i < 12; i++) {
            if (at[i] == 1) return;  /* direct data: not handled */
            stride += at[i] == 2 ? 1 : at[i] == 3 ? 2 : 0;
        }
        if (cnt > 0x4000) return;
        uint16_t (*v)[3] = (uint16_t(*)[3])malloc(sizeof *v * (cnt ? cnt : 1));
        if (!v) return;
        for (uint32_t i = 0; i < cnt; i++) {
            uint32_t q = o + mtx;
            int slot[12];
            for (int a = 0; a < 12; a++) {
                slot[a] = 0;
                if (at[a] == 2) { slot[a] = p8(f, q); q += 1; }
                else if (at[a] == 3) { slot[a] = p16(f, q); q += 2; }
            }
            v[i][0] = (uint16_t)slot[0]; v[i][1] = (uint16_t)slot[1]; v[i][2] = (uint16_t)slot[4];
            o += (uint32_t)stride;
        }
        uint16_t tri[3][3];
#define EMIT(a, b, cc) do { memcpy(tri[0], v[a], 6); memcpy(tri[1], v[b], 6); memcpy(tri[2], v[cc], 6); \
                            add_tri(s, f, vl, (const uint16_t(*)[3])tri, tex); } while (0)
        if (kind == 0x90) for (uint32_t i = 0; i + 2 < cnt; i += 3) EMIT(i, i + 1, i + 2);
        else if (kind == 0x98) for (uint32_t i = 0; i + 2 < cnt; i++) { if (i & 1) EMIT(i + 1, i, i + 2); else EMIT(i, i + 1, i + 2); }
        else if (kind == 0xA0) for (uint32_t i = 1; i + 1 < cnt; i++) EMIT(0, i, i + 1);
        else if (kind == 0x80) for (uint32_t i = 0; i + 3 < cnt; i += 4) { EMIT(i, i + 1, i + 2); EMIT(i, i + 2, i + 3); }
#undef EMIT
        free(v);
    }
}

static int material_texture(File* f, uint32_t pmat, uint32_t nmat, uint32_t m) {
    if (m >= nmat) return -1;
    uint32_t p = p32(f, pmat + 8 * m + 4);
    for (uint32_t k = 0; k < 28; k++)
        if (p32(f, p + 4 * k) == 0x400C0101u) return (int)p32(f, p + 4 * k + 4);
    return -1;
}

/* ---- rasteriser ---- */
#define SS 3
static void rot(const GearIconView* v, const float in[3], float out[3]) {
    const float d = 3.14159265f / 180;
    float x = in[0], y = in[1], z = in[2], c, s, t;
    c = cosf(v->yaw * d); s = sinf(v->yaw * d);
    t = c * x + s * z; z = -s * x + c * z; x = t;
    c = cosf(v->pitch * d); s = sinf(v->pitch * d);
    t = c * y - s * z; z = s * y + c * z; y = t;
    c = cosf(v->roll * d); s = sinf(v->roll * d);
    t = c * x - s * y; y = s * x + c * y; x = t;
    out[0] = x; out[1] = y; out[2] = z;
}

static void read_mesh(Scene* scene, File* f, uint32_t mesh, uint32_t nmat, uint32_t pmat,
                      uint32_t nvl, uint32_t pvl, uint32_t nprim, uint32_t pprim) {
    uint32_t mat = p32(f, mesh + 24), vli = p32(f, mesh + 28), pri = p32(f, mesh + 32);
    if (vli >= nvl || pri >= nprim) return;
    VList vl = read_vlist(f, p32(f, pvl + 8 * vli + 4));
    if (!vl.ok) return;
    uint32_t pr = p32(f, pprim + 8 * pri + 4);
    read_dlist(scene, f, &vl, p32(f, pr + 4), p32(f, pr + 8), material_texture(f, pmat, nmat, mat));
}

static int render_scene(Scene sc, const GearIconView* view, int crop, int pose_shoes,
                        Tex tex[MAX_TEX], File* texture_source, uint32_t nend,
                        uint8_t* out, int w, int h) {
    float ycut = 0.0f;
    if (crop) {
        /* The feet are the triangles wholly below cut x body height. */
        float y0 = 1e9f, y1 = -1e9f;
        for (int i = 0; i < sc.n; i++)
            for (int k = 0; k < 3; k++) { y0 = fminf(y0, sc.t[i].p[k][1]); y1 = fmaxf(y1, sc.t[i].p[k][1]); }
        ycut = y0 + view->cut * (y1 - y0);
    }
    float center[2][2] = {{0}};
    int samples[2] = {0};
    if (pose_shoes && view->toe_in != 0.0f) {
        for (int i = 0; i < sc.n; i++) {
            const Tri* t = &sc.t[i];
            if (crop && (t->p[0][1] > ycut || t->p[1][1] > ycut || t->p[2][1] > ycut)) continue;
            int left = crop ? t->p[0][0] + t->p[1][0] + t->p[2][0] < 0 : t->side;
            for (int k = 0; k < 3; k++) {
                center[left][0] += t->p[k][0];
                center[left][1] += t->p[k][2];
                samples[left]++;
            }
        }
        for (int side = 0; side < 2; side++) {
            if (!samples[side]) continue;
            center[side][0] /= samples[side];
            center[side][1] /= samples[side];
        }
    }
    const float toe_angle = view->toe_in * (3.14159265f / 180.0f);
    const float toe_cos = cosf(toe_angle), toe_sin = sinf(toe_angle);
    int nkeep = 0;
    for (int i = 0; i < sc.n; i++) {
        Tri* t = &sc.t[i];
        if (crop && (t->p[0][1] > ycut || t->p[1][1] > ycut || t->p[2][1] > ycut)) continue;
        int stagger = pose_shoes && (crop ? t->p[0][0] + t->p[1][0] + t->p[2][0] < 0 : t->side);
        for (int k = 0; k < 3; k++) {
            float m[3] = {t->p[k][0], t->p[k][1], t->p[k][2]};
            if (samples[stagger]) {
                float sin_yaw = stagger ? toe_sin : -toe_sin;
                float x = m[0] - center[stagger][0], z = m[2] - center[stagger][1];
                m[0] = center[stagger][0] + toe_cos * x + sin_yaw * z;
                m[2] = center[stagger][1] - sin_yaw * x + toe_cos * z;
                x = t->n[k][0]; z = t->n[k][2];
                t->n[k][0] = toe_cos * x + sin_yaw * z;
                t->n[k][2] = -sin_yaw * x + toe_cos * z;
            }
            if (stagger) { m[0] += view->dx; m[2] += view->dz; }
            rot(view, m, t->p[k]);
            float nn[3];
            rot(view, t->n[k], nn);
            memcpy(t->n[k], nn, sizeof nn);
        }
        sc.t[nkeep++] = *t;
    }
    sc.n = nkeep;
    if (crop && nkeep < 8) { rt_log("[gearicon] no feet below the cut"); return 0; }
    /* framing */
    float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
    for (int i = 0; i < sc.n; i++)
        for (int k = 0; k < 3; k++) {
            bx0 = fminf(bx0, sc.t[i].p[k][0]); bx1 = fmaxf(bx1, sc.t[i].p[k][0]);
            by0 = fminf(by0, sc.t[i].p[k][1]); by1 = fmaxf(by1, sc.t[i].p[k][1]);
        }
    float span = fmaxf(bx1 - bx0, by1 - by0);
    if (!(span > 0.0f) || !isfinite(span)) { return 0; }
    int W = w * SS, H = h * SS;
    float scale = view->fill * (float)(W < H ? W : H) / span;
    float mx = (bx0 + bx1) / 2, my = (by0 + by1) / 2;
    float* zb = (float*)malloc(sizeof(float) * W * H);
    uint8_t* cb = (uint8_t*)calloc((size_t)W * H, 4);
    float* nb = (float*)calloc((size_t)W * H * 3, sizeof(float));  /* surface normal per sample, for creases */
    if (!zb || !cb || !nb) { free(zb); free(cb); free(nb); return 0; }
    for (int i = 0; i < sc.n; i++) {
        int k = sc.t[i].tex;
        if (texture_source && k >= 0 && k < MAX_TEX && !tex[k].px && !tex[k].w) {
            if (!find_texture(texture_source, nend, k, &tex[k])) tex[k].w = -1;  /* missing: drawn plain */
        }
    }
    for (int i = 0; i < W * H; i++) zb[i] = -1e9f;
    float L[3] = {-0.4f, 0.6f, 0.7f}, ll = sqrtf(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
    for (int k = 0; k < 3; k++) L[k] /= ll;
    for (int i = 0; i < sc.n; i++) {
        const Tri* t = &sc.t[i];
        float X[3], Y[3], Z[3];
        for (int k = 0; k < 3; k++) {
            X[k] = (t->p[k][0] - mx) * scale + W * (0.5f + view->ox);
            Y[k] = H * (0.5f + view->oy) - (t->p[k][1] - my) * scale;
            Z[k] = t->p[k][2];
        }
        float area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
        /* The model can mix material cull modes. In the icon the nearer surface wins regardless of winding. */
        if (fabsf(area) <= 1e-9f) continue;
        int x0 = (int)fmaxf(0, floorf(fminf(X[0], fminf(X[1], X[2]))));
        int x1 = (int)fminf((float)W - 1, ceilf(fmaxf(X[0], fmaxf(X[1], X[2]))));
        int yy0 = (int)fmaxf(0, floorf(fminf(Y[0], fminf(Y[1], Y[2]))));
        int yy1 = (int)fminf((float)H - 1, ceilf(fmaxf(Y[0], fmaxf(Y[1], Y[2]))));
        const Tex* tx = t->tex >= 0 && t->tex < MAX_TEX ? &tex[t->tex] : NULL;
        for (int y = yy0; y <= yy1; y++)
            for (int x = x0; x <= x1; x++) {
                float px = x + 0.5f, py = y + 0.5f;
                float w0 = ((X[1] - px) * (Y[2] - py) - (X[2] - px) * (Y[1] - py)) / area;
                float w1 = ((X[2] - px) * (Y[0] - py) - (X[0] - px) * (Y[2] - py)) / area;
                float w2 = 1 - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float z = w0 * Z[0] + w1 * Z[1] + w2 * Z[2];
                if (z <= zb[y * W + x]) continue;
                zb[y * W + x] = z;
                float u = w0 * t->uv[0][0] + w1 * t->uv[1][0] + w2 * t->uv[2][0];
                float v = w0 * t->uv[0][1] + w1 * t->uv[1][1] + w2 * t->uv[2][1];
                float c[3] = {200, 200, 200};
                if (tx && tx->px) tex_sample(tx, u, v, c);
                float n[3], nl = 0;
                for (int k = 0; k < 3; k++) { n[k] = w0 * t->n[0][k] + w1 * t->n[1][k] + w2 * t->n[2][k]; nl += n[k] * n[k]; }
                float lam = nl > 0 ? (n[0] * L[0] + n[1] * L[1] + n[2] * L[2]) / sqrtf(nl) : 0;
                if (nl > 0) for (int k = 0; k < 3; k++) nb[(y * W + x) * 3 + k] = n[k] / sqrtf(nl);
                float shade = 0.8f + 0.3f * fmaxf(0, lam);
                uint8_t* d = cb + (y * W + x) * 4;
                for (int k = 0; k < 3; k++) d[k] = (uint8_t)fminf(255, c[k] * shade);
                d[3] = 255;
            }
    }
    if (view->ink > 0.0f) {
        /* Line art like the built-in gear pictures: a dark line on the outline (half of it outside the model),
         * and thinner lines where one surface passes in front of another or the surface folds sharply. */
        uint8_t* edge = (uint8_t*)calloc((size_t)W * H, 1);  /* 1 = outline / depth step, 2 = crease */
        uint8_t* ink = (uint8_t*)calloc((size_t)W * H, 1);
        if (edge && ink) {
            float dz = 0.06f * span;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    int i = y * W + x;
                    if (!cb[i * 4 + 3]) continue;
                    static const int nx[4] = {1, -1, 0, 0}, ny[4] = {0, 0, 1, -1};
                    for (int d = 0; d < 4 && edge[i] != 1; d++) {
                        int xx = x + nx[d], yy = y + ny[d];
                        if (xx < 0 || yy < 0 || xx >= W || yy >= H) { edge[i] = 1; break; }
                        int j = yy * W + xx;
                        if (!cb[j * 4 + 3]) { edge[i] = 1; break; }
                        if (zb[j] - zb[i] > dz) { edge[i] = 1; break; }  /* the nearer surface keeps its line */
                        const float* a = nb + i * 3; const float* b = nb + j * 3;
                        if (a[0] * b[0] + a[1] * b[1] + a[2] * b[2] < view->crease) edge[i] = 2;
                    }
                }
            float ro = view->ink * SS, ri = view->ink * 0.6f * SS;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    int e = edge[y * W + x];
                    if (!e) continue;
                    float r = e == 1 ? ro : ri;
                    int R = (int)ceilf(r);
                    for (int j = -R; j <= R; j++)
                        for (int k = -R; k <= R; k++) {
                            int xx = x + k, yy = y + j;
                            if (xx < 0 || yy < 0 || xx >= W || yy >= H || j * j + k * k > r * r) continue;
                            if (e == 2 && !cb[(yy * W + xx) * 4 + 3]) continue;  /* creases stay inside */
                            ink[yy * W + xx] = 1;
                        }
                }
            for (int i = 0; i < W * H; i++)
                if (ink[i]) { cb[i * 4] = 28; cb[i * 4 + 1] = 30; cb[i * 4 + 2] = 40; cb[i * 4 + 3] = 255; }
        }
        free(edge);
        free(ink);
    }
    /* down-sample: coverage is alpha, colour averaged over covered samples */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int acc[4] = {0};
            for (int j = 0; j < SS; j++)
                for (int i = 0; i < SS; i++) {
                    const uint8_t* s = cb + ((y * SS + j) * W + x * SS + i) * 4;
                    if (!s[3]) continue;
                    acc[0] += s[0]; acc[1] += s[1]; acc[2] += s[2]; acc[3]++;
                }
            uint8_t* d = out + (y * w + x) * 4;
            if (!acc[3]) continue;
            for (int k = 0; k < 3; k++) d[k] = (uint8_t)(acc[k] / acc[3]);
            d[3] = (uint8_t)(acc[3] * 255 / (SS * SS));
        }
    if (view->shadow > 0.0f) {
        /* the model's own outline, blurred and moved down to the right, behind it */
        const int dx = (2 * w + 64) / 128, dy = (3 * h + 64) / 128, R = (w + 32) / 64 > 0 ? (w + 32) / 64 : 1;
        uint8_t* a = (uint8_t*)malloc((size_t)w * h);
        if (a) {
            for (int i = 0; i < w * h; i++) a[i] = out[i * 4 + 3];
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    int sum = 0;
                    for (int j = -R; j <= R; j++)
                        for (int i = -R; i <= R; i++) {
                            const int xx = x - dx + i, yy = y - dy + j;
                            if (xx >= 0 && yy >= 0 && xx < w && yy < h) sum += a[yy * w + xx];
                        }
                    const float sh = view->shadow * (float)sum / (255.0f * (float)((2 * R + 1) * (2 * R + 1)));
                    uint8_t* d = out + (y * w + x) * 4;
                    const float al = (float)d[3] / 255.0f, under = (1.0f - al) * sh, both = al + under;
                    if (under <= 0.0f || both <= 0.0f) continue;
                    static const float dark[3] = {22.0f, 26.0f, 46.0f};
                    for (int k = 0; k < 3; k++) d[k] = (uint8_t)(((float)d[k] * al + dark[k] * under) / both);
                    d[3] = (uint8_t)(255.0f * both + 0.5f);
                }
            free(a);
        }
    }
    free(zb);
    free(cb);
    free(nb);
    return 1;
}

int gear_icon_render(uint32_t ea, uint32_t size, const GearIconView* view,
                     const GearIconMesh* meshes, size_t mesh_count, uint8_t* out, int w, int h) {
    memset(out, 0, (size_t)w * h * 4);
    if ((meshes == NULL) != (mesh_count == 0) || mesh_count > 16 * 256) return 0;
    File f = {ea, size, 0, 0};
    uint32_t ngif = 0;
    for (; ngif + 0x40 <= size; ngif += 0x10)
        if (f32u(&f, ngif) == 0x4E474946u) break;  /* "NGIF" */
    if (ngif + 0x40 > size) { rt_log("[gearicon] no model in the racer file"); return 0; }
    f.base = ngif + 8 + le32(&f, ngif + 4);
    uint32_t ngob = f.base, nend = 0;
    while (ngob + 16 <= size && f32u(&f, ngob) != 0x4E474F42u) {  /* "NGOB" */
        uint32_t l = le32(&f, ngob + 4);
        if (!l || l > size) { ngob = size; break; }
        ngob += 8 + l;
    }
    if (ngob + 16 > size) { rt_log("[gearicon] no object chunk in the racer file"); return 0; }
    for (nend = ngob; nend + 8 <= size && f32u(&f, nend) != 0x4E454E44u;) {  /* "NEND" */
        uint32_t l = le32(&f, nend + 4);
        if (!l || l > size) break;
        nend += 8 + l;
    }
    uint32_t ob = f32u(&f, ngob + 8);
    float radius = pf(&f, ob + 12), cy = pf(&f, ob + 4);
    uint32_t nmat = p32(&f, ob + 16), pmat = p32(&f, ob + 20), nvl = p32(&f, ob + 24), pvl = p32(&f, ob + 28);
    uint32_t nprim = p32(&f, ob + 32), pprim = p32(&f, ob + 36), nsub = p32(&f, ob + 56), psub = p32(&f, ob + 60);
    if (f.bad || nmat > 64 || nvl > 16 || nprim > 512 || nsub > 16 || (!meshes && !(radius > 0))) {
        rt_log("[gearicon] object header not understood");
        return 0;
    }
    Scene sc = {(Tri*)malloc(sizeof(Tri) * MAX_TRIS), 0};
    if (!sc.t) return 0;
    size_t found = 0;
    for (uint32_t s = 0; s < nsub; s++) {
        uint32_t nms = p32(&f, psub + 20 * s + 4), pms = p32(&f, psub + 20 * s + 8);
        for (uint32_t m = 0; m < nms && m < 256; m++) {
            uint32_t q = pms + 0x24 * m;
            if (meshes) {
                size_t i = 0;
                while (i < mesh_count && (meshes[i].subobject != s || meshes[i].meshset != m)) i++;
                if (i == mesh_count) continue;
            } else if (pf(&f, q + 12) > 0.6f * radius && pf(&f, q + 4) < cy) {
                continue;  /* the gear board: one big mesh at ground level */
            }
            int before = sc.n;
            read_mesh(&sc, &f, q, nmat, pmat, nvl, pvl, nprim, pprim);
            found += sc.n > before;
        }
    }
    if (meshes && (f.bad || found != mesh_count || sc.n == MAX_TRIS)) {
        rt_log("[gearicon] mesh selection could not be decoded (%zu of %zu meshes)", found, mesh_count);
        free(sc.t);
        return 0;
    }
    Tex tex[MAX_TEX] = {0};
    int ok = render_scene(sc, view, !meshes, !meshes, tex, &f, nend, out, w, h);
    for (int k = 0; k < MAX_TEX; k++) free(tex[k].px);
    free(sc.t);
    return ok;
}
static int glb_attribute(const cgltf_accessor* a, cgltf_type type) {
    return a && a->type == type && a->component_type == cgltf_component_type_r_32f &&
           !a->is_sparse && a->buffer_view && !a->buffer_view->has_meshopt_compression;
}

static int glb_texture(const cgltf_data* glb, const cgltf_primitive* p, Tex tex[MAX_TEX]) {
    if (!p->material || !p->material->has_pbr_metallic_roughness) return -1;
    const cgltf_texture_view* base = &p->material->pbr_metallic_roughness.base_color_texture;
    if (base->texcoord || base->has_transform || !base->texture || !base->texture->image) return -1;
    const cgltf_image* image = base->texture->image;
    int index = (int)(image - glb->images);
    if (index < 0 || index >= MAX_TEX || !image->buffer_view || !image->mime_type ||
        strcmp(image->mime_type, "image/png")) return -1;
    Tex* t = &tex[index];
    if (t->px) return index;
    const unsigned char* data = cgltf_buffer_view_data(image->buffer_view);
    int length = (int)image->buffer_view->size, w, h;
    if (!data || !stbi_info_from_memory(data, length, &w, &h, NULL) ||
        w <= 0 || h <= 0 || w > 2048 || h > 2048) return -1;  /* (a board painted on one 2048 map; 1024 left it without a card picture) */
    t->px = stbi_load_from_memory(data, length, &t->w, &t->h, NULL, 4);
    return t->px ? index : -1;
}

static int glb_shoe(const cgltf_data* glb, const cgltf_node* node, int side, Scene* sc, Tex tex[MAX_TEX]) {
    float m[16];
    cgltf_node_transform_local(node, m);
    for (int i = 0; i < 16; ++i) if (!isfinite(m[i]) || fabsf(m[i]) > 100.0f) return 0;
    // Cofactors transform normals correctly even when the object has a nonuniform scale.
    float n[9] = {
        m[5]*m[10]-m[6]*m[9], m[6]*m[8]-m[4]*m[10], m[4]*m[9]-m[5]*m[8],
        m[9]*m[2]-m[10]*m[1], m[10]*m[0]-m[8]*m[2], m[8]*m[1]-m[9]*m[0],
        m[1]*m[6]-m[2]*m[5], m[2]*m[4]-m[0]*m[6], m[0]*m[5]-m[1]*m[4],
    };
    const float det = m[0]*n[0] + m[1]*n[1] + m[2]*n[2];
    if (fabsf(det) < 1e-10f) return 0;
    for (int i = 0; i < 9; ++i) n[i] /= det;

    int before = sc->n;
    for (size_t k = 0; k < node->mesh->primitives_count; ++k) {
        const cgltf_primitive* p = &node->mesh->primitives[k];
        if (p->type != cgltf_primitive_type_triangles || p->has_draco_mesh_compression || p->targets_count) return 0;
        const cgltf_accessor* pos = cgltf_find_accessor(p, cgltf_attribute_type_position, 0);
        const cgltf_accessor* normal = cgltf_find_accessor(p, cgltf_attribute_type_normal, 0);
        const cgltf_accessor* uv = cgltf_find_accessor(p, cgltf_attribute_type_texcoord, 0);
        if (!glb_attribute(pos, cgltf_type_vec3) || !glb_attribute(normal, cgltf_type_vec3) ||
            !glb_attribute(uv, cgltf_type_vec2) ||
            pos->count != normal->count || pos->count != uv->count) return 0;
        const cgltf_accessor* indices = p->indices;
        if (indices && (!indices->buffer_view || indices->is_sparse ||
                        indices->buffer_view->has_meshopt_compression)) return 0;
        size_t count = indices ? indices->count : pos->count;
        if (!count || count % 3 || count / 3 > (size_t)(MAX_TRIS - sc->n)) return 0;
        int texture = glb_texture(glb, p, tex);
        if (texture < 0) return 0;
        for (size_t i = 0; i < count; i += 3) {
            Tri* t = &sc->t[sc->n++];
            t->side = side;
            t->soap = p->material->name && !strcmp(p->material->name, "Soap Shoes PS00");
            t->cuff = p->material->name && !strcmp(p->material->name, "Air Shoe cuffs");
            t->tex = texture;
            for (size_t v = 0; v < 3; ++v) {
                size_t ix = indices ? cgltf_accessor_read_index(indices, i+v) : i+v;
                float pp[3], nn[3];
                if (ix >= pos->count || !cgltf_accessor_read_float(pos, ix, pp, 3) ||
                    !cgltf_accessor_read_float(normal, ix, nn, 3) ||
                    !cgltf_accessor_read_float(uv, ix, t->uv[v], 2)) return 0;
                for (int a = 0; a < 3; ++a) {
                    t->p[v][a] = m[a]*pp[0] + m[4+a]*pp[1] + m[8+a]*pp[2] + m[12+a];
                    t->n[v][a] = n[a]*nn[0] + n[3+a]*nn[1] + n[6+a]*nn[2];
                    if (!isfinite(t->p[v][a]) || fabsf(t->p[v][a]) > 100.0f ||
                        !isfinite(t->n[v][a]) || fabsf(t->n[v][a]) > 10000.0f) return 0;
                }
                for (int a = 0; a < 2; ++a)
                    if (!isfinite(t->uv[v][a]) || fabsf(t->uv[v][a]) > 100.0f) return 0;
            }
        }
    }
    return sc->n > before;
}

static cgltf_data* load_embedded_glb(const char* path, unsigned char** storage) {
    FILE* file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END)) { fclose(file); return NULL; }
    long size = ftell(file);
    if (size <= 0 || size > 8*1024*1024) { fclose(file); return NULL; }
    rewind(file);
    unsigned char* bytes = malloc((size_t)size);
    if (!bytes) { fclose(file); return NULL; }
    size_t got = fread(bytes, 1, (size_t)size, file);
    fclose(file);
    cgltf_data* glb = NULL;
    cgltf_options options = {0};
    if (got != (size_t)size || cgltf_parse(&options, bytes, got, &glb) != cgltf_result_success ||
        glb->file_type != cgltf_file_type_glb || glb->extensions_required_count || !glb->bin ||
        glb->buffers_count != 1 || glb->buffers[0].uri ||
        cgltf_load_buffers(&options, glb, NULL) != cgltf_result_success ||
        cgltf_validate(glb) != cgltf_result_success) {
        cgltf_free(glb);
        free(bytes);
        return NULL;
    }
    *storage = bytes;
    return glb;
}

static uint8_t* aura_pixels(const cgltf_texture_view* view, int* w, int* h) {
    if (view->texcoord || view->has_transform || !view->texture || !view->texture->image) return NULL;
    const cgltf_buffer_view* buffer = view->texture->image->buffer_view;
    if (!buffer || buffer->has_meshopt_compression) return NULL;
    const uint8_t* data = cgltf_buffer_view_data(buffer);
    int length = (int)buffer->size;
    if (!data || !stbi_info_from_memory(data, length, w, h, NULL) ||
        *w <= 0 || *h <= 0 || *w > 2048 || *h > 2048) return NULL;
    return stbi_load_from_memory(data, length, w, h, NULL, 4);
}

int gear_icon_load_boost_aura(const char* path, ShoesAura* aura) {
    enum { MAX_VERTICES = 8192 };
    unsigned char* bytes;
    cgltf_data* glb = load_embedded_glb(path, &bytes);
    if (!glb) return 0;
    ShoesAura result = {0};
    result.vertices = malloc(MAX_VERTICES * sizeof *result.vertices);
    const cgltf_material* material = NULL;
    int ok = 0;
    if (!result.vertices) goto done;
    for (size_t i = 0; i < glb->nodes_count; ++i) {
        const cgltf_node* node = &glb->nodes[i];
        if (!node->mesh) continue;
        if (node->skin || node->has_mesh_gpu_instancing) goto done;
        float transform[16];
        cgltf_node_transform_world(node, transform);
        for (size_t j = 0; j < node->mesh->primitives_count; ++j) {
            const cgltf_primitive* prim = &node->mesh->primitives[j];
            if (!material) material = prim->material;
            if (!material || prim->material != material || prim->type != cgltf_primitive_type_triangles ||
                prim->has_draco_mesh_compression || prim->targets_count) goto done;
            const cgltf_accessor* pos = cgltf_find_accessor(prim, cgltf_attribute_type_position, 0);
            const cgltf_accessor* uv = cgltf_find_accessor(prim, cgltf_attribute_type_texcoord, 0);
            if (!glb_attribute(pos, cgltf_type_vec3) || !glb_attribute(uv, cgltf_type_vec2) ||
                pos->count != uv->count) goto done;
            const cgltf_accessor* indices = prim->indices;
            if (indices && (!indices->buffer_view || indices->is_sparse ||
                            indices->buffer_view->has_meshopt_compression)) goto done;
            size_t count = indices ? indices->count : pos->count;
            if (count % 3 || count > MAX_VERTICES - result.count) goto done;
            for (size_t k = 0; k < count; ++k) {
                size_t index = indices ? cgltf_accessor_read_index(indices, k) : k;
                ShoesAuraVertex* vertex = &result.vertices[result.count++];
                float local[3];
                if (index >= pos->count || !cgltf_accessor_read_float(pos, index, local, 3) ||
                    !cgltf_accessor_read_float(uv, index, vertex->uv, 2) ||
                    !isfinite(vertex->uv[0]) || !isfinite(vertex->uv[1])) goto done;
                for (int axis = 0; axis < 3; ++axis) {
                    vertex->pos[axis] = transform[axis] * local[0] + transform[4 + axis] * local[1] +
                                        transform[8 + axis] * local[2] + transform[12 + axis];
                    if (!isfinite(vertex->pos[axis]) || fabsf(vertex->pos[axis]) > 20.0f) goto done;
                }
            }
        }
    }
    if (!result.count || !material->has_pbr_metallic_roughness || material->alpha_mode != cgltf_alpha_mode_mask ||
        !isfinite(material->alpha_cutoff)) goto done;
    result.rgba = aura_pixels(&material->pbr_metallic_roughness.base_color_texture, &result.width, &result.height);
    if (!result.rgba) goto done;
    int ew, eh;
    uint8_t* emission = aura_pixels(&material->emissive_texture, &ew, &eh);
    if (!emission) goto done;
    for (int y = 0; y < result.height; ++y) {
        for (int x = 0; x < result.width; ++x) {
            uint8_t* base = result.rgba + 4 * (y * result.width + x);
            const uint8_t* light = emission + 4 * ((y * eh / result.height) * ew + x * ew / result.width);
            if (base[3] / 255.0f < material->alpha_cutoff) base[3] = 0;
            for (int c = 0; c < 3; ++c) {
                int rgb = base[c] + light[c];
                base[c] = rgb > 255 ? 255 : rgb;
            }
        }
    }
    stbi_image_free(emission);
    *aura = result;
    ok = 1;
done:
    if (!ok) {
        free(result.vertices);
        stbi_image_free(result.rgba);
    }
    cgltf_free(glb);
    free(bytes);
    return ok;
}

static int load_shoe_scene(const char* path, Scene* scene, Tex tex[MAX_TEX]) {
    unsigned char* bytes;
    cgltf_data* glb = load_embedded_glb(path, &bytes);
    if (!glb) return 0;
    Scene sc = {NULL, 0};
    if (glb->nodes_count != 2) goto done;

    sc.t = malloc(sizeof(Tri) * MAX_TRIS);
    if (!sc.t) goto done;
    unsigned sides = 0;
    for (size_t i = 0; i < glb->nodes_count; ++i) {
        const cgltf_node* node = &glb->nodes[i];
        if (!node->name || node->parent || !node->mesh || node->skin) goto done;
        int side = !strcmp(node->name, "shoe_R");
        if ((!side && strcmp(node->name, "shoe_L")) || (sides & (1u << side)) ||
            !glb_shoe(glb, node, side, &sc, tex)) goto done;
        sides |= 1u << side;
    }

    *scene = sc;
    cgltf_free(glb);
    free(bytes);
    return sides == 3;
done:
    free(sc.t);
    cgltf_free(glb);
    free(bytes);
    return 0;
}

static int shoe_glb_now(const char* path, const GearIconView* view, uint8_t* out, int w, int h) {
    Scene scene;
    Tex textures[MAX_TEX] = {0};
    int ok = load_shoe_scene(path, &scene, textures);
    if (ok) {
        memset(out, 0, (size_t)w * h * 4);
        ok = render_scene(scene, view, 0, 1, textures, NULL, 0, out, w, h);
        if (ok) rt_log("[gearicon] user GLB rendered: %d triangles", scene.n);
        free(scene.t);
    }
    for (int k = 0; k < MAX_TEX; ++k) stbi_image_free(textures[k].px);
    return ok;
}

/* Any rigid GLB (an added gear's gear.glb, char_slots.c): every node's mesh as it stands, no shoe posing. */
static int glb_now(const char* path, const GearIconView* view, uint8_t* out, int w, int h) {
    unsigned char* bytes;
    cgltf_data* glb = load_embedded_glb(path, &bytes);
    if (!glb) return 0;
    Tex textures[MAX_TEX] = {0};
    Scene sc = {malloc(sizeof(Tri) * MAX_TRIS), 0};
    int ok = sc.t != NULL;
    for (size_t i = 0; ok && i < glb->nodes_count; ++i) {
        const cgltf_node* node = &glb->nodes[i];
        if (!node->mesh || node->skin) continue;
        ok = glb_shoe(glb, node, 0, &sc, textures);
    }
    if (ok && sc.n) {
        memset(out, 0, (size_t)w * h * 4);
        ok = render_scene(sc, view, 0, 0, textures, NULL, 0, out, w, h);
    } else ok = 0;
    free(sc.t);
    for (int k = 0; k < MAX_TEX; ++k) stbi_image_free(textures[k].px);
    cgltf_free(glb);
    free(bytes);
    return ok;
}

/* Pictures drawn ahead of time by the start-up helper (char_slots.c preload_thread): Player Entry's first opening drew all
 * of them on the game's thread, 1.4 s without a picture or a sound on a Switch, 2 s at its stock clocks (2026-12-26). One picture at
 * a time under the lock, so Player Entry waits for one at most; one that is not there is drawn at once, as before. */
enum { AHEAD_MAX = 24 };
static struct { char path[512]; GearIconView view; int shoe, w, h, ok; uint8_t* px; } g_ahead[AHEAD_MAX];
static int g_nahead;
static mtx_t g_icon_lock;
static once_flag g_icon_once = ONCE_FLAG_INIT;
static void icon_lock_init(void) { mtx_init(&g_icon_lock, mtx_plain); }
static int icon_glb(int shoe, const char* path, const GearIconView* view, uint8_t* out, int w, int h) {
    call_once(&g_icon_once, icon_lock_init);
    mtx_lock(&g_icon_lock);
    int ok = -1;
    for (int k = 0; k < g_nahead && ok < 0; k++)
        if (g_ahead[k].shoe == shoe && g_ahead[k].w == w && g_ahead[k].h == h && !strcmp(g_ahead[k].path, path) &&
            !memcmp(&g_ahead[k].view, view, sizeof *view)) {
            ok = g_ahead[k].ok;
            if (ok) memcpy(out, g_ahead[k].px, (size_t)w * (size_t)h * 4);
        }
    if (ok < 0) ok = shoe ? shoe_glb_now(path, view, out, w, h) : glb_now(path, view, out, w, h);
    mtx_unlock(&g_icon_lock);
    return ok;
}
int gear_icon_render_shoe_glb(const char* path, const GearIconView* view, uint8_t* out, int w, int h) { return icon_glb(1, path, view, out, w, h); }
int gear_icon_render_glb(const char* path, const GearIconView* view, uint8_t* out, int w, int h) { return icon_glb(0, path, view, out, w, h); }
void gear_icon_ahead(int shoe, const char* path, const GearIconView* view, int w, int h) {
    call_once(&g_icon_once, icon_lock_init);
    uint8_t* px = calloc((size_t)w * (size_t)h, 4);
    if (!px || strlen(path) >= sizeof g_ahead[0].path) { free(px); return; }
    mtx_lock(&g_icon_lock);
    if (g_nahead < AHEAD_MAX) {
        const int ok = shoe ? shoe_glb_now(path, view, px, w, h) : glb_now(path, view, px, w, h);
        snprintf(g_ahead[g_nahead].path, sizeof g_ahead[0].path, "%s", path);
        g_ahead[g_nahead].view = *view; g_ahead[g_nahead].shoe = shoe; g_ahead[g_nahead].w = w; g_ahead[g_nahead].h = h;
        g_ahead[g_nahead].ok = ok; g_ahead[g_nahead].px = px;
        g_nahead++;
        px = NULL;
    }
    mtx_unlock(&g_icon_lock);
    free(px);
}

static ShoesAura shoe_meshes[3][2];
static float air_jet_positions[2][5][3];
static int air_jets_ready;

static JetProfile* jet_profile;
const JetProfile* gear_jet_profile(void) { return jet_profile; }

static void load_jet_profile(void) {
    if (!air_jets_ready) return;
    FILE* file = fopen("shadow-air-shoes.rrjetfx", "rb");
    if (!file) return;
    JetProfile* p = calloc(1, sizeof *p);
    char tag[4];
    float anchors[2][5][3];
    int ok = p && fread(tag, 1, 4, file) == 4 && !memcmp(tag, "AJF1", 4) &&
             fread(anchors, sizeof anchors, 1, file) == 1 && !memcmp(anchors, air_jet_positions, sizeof anchors) &&
             fread(p->axis, sizeof p->axis, 1, file) == 1 && fread(p->contact, sizeof p->contact, 1, file) == 1 &&
             fread(p->toe, sizeof p->toe, 1, file) == 1 && fread(p->color, sizeof p->color, 1, file) == 1 &&
             fread(p->life, sizeof p->life, 1, file) == 1 && fread(p->mask, sizeof p->mask, 1, file) == 1;
    for (int s = 0; ok && s < 2; ++s) {
        ok = p->contact[s] >= 0 && p->contact[s] < 1 && p->toe[s] >= 0 && p->toe[s] < 1;
        for (int j = 0; ok && j < 5; ++j) {
            const float* a = p->axis[s][j];
            ok = fabsf(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]-1) < .01f && a[1] < -.5f;
        }
    }
    for (int k = 0; ok && k < 3; ++k) {
        ok = p->life[k] > .01f && p->life[k] <= 2;
        for (int l = 0; ok && l < 4; ++l) ok = p->color[l][k] >= 0 && p->color[l][k] <= 1;
    }
    for (int i = 0; ok && i < 3; ++i) {
        JetSample* s = &p->sound[i];
        uint32_t hdr[4];
        if (fread(hdr, sizeof hdr, 1, file) != 1) { ok = 0; break; }
        s->rate = hdr[0]; s->count = hdr[1]; s->start = hdr[2]; s->end = hdr[3];
        ok = s->rate >= 16000 && s->rate <= 48000 && s->count >= 1000 && s->count <= 192000 &&
             (i == 2 ? s->end <= s->count && s->start < s->end && s->end - s->start >= 128 : !s->start && !s->end);
        if (ok) {
            s->pcm = malloc(s->count * sizeof *s->pcm);
            ok = s->pcm && fread(s->pcm, sizeof *s->pcm, s->count, file) == s->count;
        }
    }
    ok = ok && fgetc(file) == EOF;
    fclose(file);
    if (ok) jet_profile = p;
    else if (p) {
        for (int i = 0; i < 3; ++i) free(p->sound[i].pcm);
        free(p);
    }
    rt_log("[jets] local profile %s", ok ? "ready" : "rejected");
}

static void load_air_jets(void) {
    FILE* file = rs_fopen(rs_row_of_character(GAME_CHAR_SHADOW), "shoes.rrjets");
    if (!file) return;
    char tag[4];
    int ok = fread(tag, 1, 4, file) == 4 && !memcmp(tag, "AJT1", 4) &&
             fread(air_jet_positions, sizeof air_jet_positions, 1, file) == 1 && fgetc(file) == EOF;
    fclose(file);
    for (unsigned side = 0; ok && side < 2; ++side)
        for (unsigned jet = 0; ok && jet < 5; ++jet)
            for (unsigned axis = 0; axis < 3; ++axis)
                if (!isfinite(air_jet_positions[side][jet][axis]) ||
                    fabsf(air_jet_positions[side][jet][axis]) > 2.0f) ok = 0;
    air_jets_ready = ok;
}

const float (*gear_air_jets(unsigned side))[3] {
    return air_jets_ready && side < 2 ? air_jet_positions[side] : NULL;
}

static const ShoesAura* fitted_shoes(int which) {  /* 0 the Air Shoes, 1 the Soap Shoes, 2 Sonic's usual shoes */
    static int status[3];
    const int sonic = which != 0;
    ShoesAura* air_shoes = shoe_meshes[which];
    int loaded = status[which];
    if (loaded) return loaded > 0 ? air_shoes : NULL;
    loaded = -1;
    Scene scene;
    Tex textures[MAX_TEX] = {0};
    char path[512];
    const char* glb = rs_path(rs_row_of_character(sonic ? 0 : GAME_CHAR_SHADOW), which == 2 ? "normal.glb" : sonic ? "soap.glb" : "shoes.glb", path, sizeof path);
    if (!glb || !load_shoe_scene(glb, &scene, textures)) goto done;
    int texture = scene.t[0].tex;
    unsigned counts[4] = {0};
    float bottom[2] = {1,1}, top[2] = {-1,-1};
    for (int i = 0; i < scene.n; ++i) {
        if ((sonic && !scene.t[i].soap) || scene.t[i].tex != texture) goto release_scene;
        if (sonic) {
            int side = scene.t[i].side;
            for (int k = 0; k < 3; ++k) {
                const float* v = scene.t[i].p[k];
                float x = side ? -v[0] : v[0];
                if (x < -.08f || x > .45f || v[1] < -.08f || v[1] > .42f ||
                    v[2] < -.30f || v[2] > .48f) goto release_scene;
                bottom[side] = fminf(bottom[side], v[1]);
                top[side] = fmaxf(top[side], v[1]);
            }
        }
        counts[scene.t[i].side + 2 * scene.t[i].cuff] += 3;
    }
    if (sonic && (bottom[0] > .05f || bottom[1] > .05f || top[0] < .23f || top[1] < .23f))
        goto release_scene;
    if (!counts[0] || !counts[1] || (!sonic && (!counts[2] || !counts[3]))) goto release_scene;
    for (int part = 0; part < 2; ++part) {
        ShoesAura* mesh = &air_shoes[part];
        mesh->vertices = malloc((counts[part] + counts[part + 2]) * sizeof *mesh->vertices);
        if (!mesh->vertices) goto release_scene;
        mesh->width = textures[texture].w;
        mesh->height = textures[texture].h;
        mesh->rgba = textures[texture].px;
    }
    for (int i = 0; i < scene.n; ++i) {
        const Tri* triangle = &scene.t[i];
        ShoesAura* mesh = &air_shoes[triangle->side];
        for (int v = 0; v < 3; ++v) {
            ShoesAuraVertex* vertex = &mesh->vertices[mesh->count++];
            memcpy(vertex->pos, triangle->p[v], sizeof vertex->pos);
            memcpy(vertex->uv, triangle->uv[v], sizeof vertex->uv);
            memcpy(vertex->normal, triangle->n[v], sizeof vertex->normal);
        }
    }
    textures[texture].px = NULL; /* shared by both shoes */
    if (!sonic) load_air_jets();
    if (!sonic) load_jet_profile();
    loaded = 1;
    rt_log("[shoes] replacement %s loaded (%u triangles)", which == 2 ? "usual shoes" : sonic ? "Soap Shoes" : "Air Shoes", scene.n);
release_scene:
    if (loaded < 0) {
        for (int part = 0; part < 2; ++part) free(air_shoes[part].vertices);
    }
    free(scene.t);
done:
    for (int k = 0; k < MAX_TEX; ++k) stbi_image_free(textures[k].px);
    status[which] = loaded;
    return loaded > 0 ? air_shoes : NULL;
}

const ShoesAura* gear_air_shoes(void) { return fitted_shoes(0); }
const ShoesAura* gear_soap_shoes(void) { return fitted_shoes(1); }
const ShoesAura* gear_usual_shoes(void) { return fitted_shoes(2); }
