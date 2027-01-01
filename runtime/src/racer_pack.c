/* Racer packs of added characters (docs/notes/custom-characters.md, "Native-pack characters").
 *
 * An added character supplied as a native racer pack (a Riders archive: type 0 = model + texture archive, type 9 =
 * shadow) built on a native character's 71-node skeleton runs on that base character's own animations. Its pack is
 * completed here, on the player's machine, from the base character's own packs on the player's disc:
 *   - the gear: every mesh on the gear node (2) of the base's pack for that gear (with its materials, vertex lists,
 *     display lists and textures) is added, so the character rides the same board the base would;
 *   - gear worn on the body (skates): a pack with nothing on the gear node carries its gear as mesh sets on the leg
 *     bones, drawn with a texture the base's reference pack (its first board's) does not have. Those sets are added
 *     too, their skin matrix slots renumbered to the character's own (same skeleton, other slot numbers);
 *   - rebinds: meshes on a node the base's animations use for something else move to another node (that node takes
 *     the old node's matrix slot), e.g. Amy's motions carry her hammer on node 28.
 * The result is an unpacked pack: the game reads unpacked packs as they are (header word without the packed bit).
 *
 * Ninja model file: chunks NGIF (pointer base = its end), NGTL (texture list), NGOB (object), NOF0 (offsets of every
 * pointer, base-relative), NFN0, NEND; chunk sizes little endian, data big endian. Object: centre[3], radius, then
 * nMat pMat nVtx pVtx nPrim pPrim nNode depth pNode nPal nSub pSub nTex; arrays of {type, ptr}; node 0x80 bytes
 * (+4 s16 matrix slot); sub-object {type, nSet, pSet, nTex, pTex}; mesh set 0x24 bytes {centre[3], radius, node,
 * matrix slot, material, vertex list, primitive}. Texture archive: u16 count, u16 flags, u32 offset each, names,
 * then per texture GCIX {size LE, index BE, 0} + GVRT. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "racer_pack.h"
#include "runtime.h"

#define GEAR_NODE 2

static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wle32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* ---- growable byte buffer and pointer list ---- */
typedef struct { uint8_t* p; size_t n, cap; int bad; } Buf;
static void need(Buf* b, size_t more) {
    if (b->n + more <= b->cap) return;
    size_t cap = b->cap * 2 + more + 4096;
    uint8_t* q = realloc(b->p, cap);
    if (!q) { b->bad = 1; return; }
    b->p = q;
    b->cap = cap;
}
static void put(Buf* b, const void* src, size_t n) {
    need(b, n);
    if (b->bad) return;
    if (src) memcpy(b->p + b->n, src, n); else memset(b->p + b->n, 0, n);
    b->n += n;
}
static void pad_to(Buf* b, size_t align, size_t phase) {
    while (!b->bad && b->n % align != phase % align) put(b, NULL, 1);
}
static void put32(Buf* b, uint32_t v) { uint8_t t[4]; wr32(t, v); put(b, t, 4); }
typedef struct { uint32_t* v; size_t n, cap; } List;
static void add(List* l, uint32_t v) {
    if (l->n == l->cap) {
        l->cap = l->cap * 2 + 256;
        l->v = realloc(l->v, l->cap * sizeof *l->v);
        if (!l->v) { l->n = l->cap = 0; return; }
    }
    l->v[l->n++] = v;
}
static int cmp_u32(const void* a, const void* b) {
    uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
    return x < y ? -1 : x > y;
}

/* ---- archive ---- */
int racer_pack_parts(const uint8_t* f, size_t n, RacerPart* out, int max) {
    if (n < 8) return 0;
    uint32_t groups = rd32(f);
    if (!groups || groups > 64) return 0;
    size_t index = (groups + 7) & ~3u, total = 0;
    for (uint32_t g = 0; g < groups; g++) total += f[4 + g];
    size_t offs = index + 4 * groups;
    if (offs + 4 * total > n) return 0;
    int k = 0;
    for (uint32_t g = 0; g < groups; g++) {
        unsigned first = rd16(f + index + 2 * g), type = rd16(f + index + 2 * (groups + g));
        for (unsigned s = 0; s < f[4 + g] && k < max; s++) {
            if (first + s >= total) return 0;
            uint32_t o = rd32(f + offs + 4 * (first + s));
            size_t end = n;
            for (size_t i = 0; i < total; i++) {
                uint32_t e = rd32(f + offs + 4 * i);
                if (e > o && e < end) end = e;
            }
            if (o > n) return 0;
            out[k++] = (RacerPart){type, s, o ? f + o : NULL, o ? end - o : 0};
        }
    }
    return k;
}

static const RacerPart* part_of(const RacerPart* p, int n, unsigned type, unsigned slot) {
    for (int i = 0; i < n; i++)
        if (p[i].type == type && p[i].slot == slot && p[i].data) return &p[i];
    return NULL;
}

static uint8_t* write_archive(const RacerPart* parts, int n, size_t* outn) {
    /* groups in first-seen type order, parts in slot order */
    unsigned types[16], counts[16], ng = 0;
    for (int i = 0; i < n; i++) {
        unsigned g = 0;
        while (g < ng && types[g] != parts[i].type) g++;
        if (g == ng) { if (ng == 16) return NULL; types[ng] = parts[i].type; counts[ng++] = 0; }
        counts[g]++;
    }
    size_t index = (ng + 7) & ~3u, total = (size_t)n;
    Buf b = {0};
    put(&b, NULL, index + 4 * ng + 4 * total);
    if (b.bad) return NULL;
    wr32(b.p, ng);
    unsigned first = 0;
    for (unsigned g = 0; g < ng; g++) {
        b.p[4 + g] = (uint8_t)counts[g];
        wr16(b.p + index + 2 * g, (uint16_t)first);
        wr16(b.p + index + 2 * (ng + g), (uint16_t)types[g]);
        first += counts[g];
    }
    unsigned k = 0;
    for (unsigned g = 0; g < ng; g++)
        for (int i = 0; i < n; i++) {
            if (parts[i].type != types[g]) continue;
            pad_to(&b, 0x20, 0);
            if (b.bad) return NULL;
            wr32(b.p + index + 4 * ng + 4 * k++, parts[i].data ? (uint32_t)b.n : 0);
            put(&b, parts[i].data, parts[i].size);
        }
    if (b.bad) { free(b.p); return NULL; }
    *outn = b.n;
    return b.p;
}

/* ---- Ninja file ---- */
typedef struct {
    const uint8_t* f;
    size_t n, base, data_end, tail;  /* data = f[base, data_end); tail = chunks after NOF0 */
    size_t ngtl, ngob;               /* chunk offsets, base-relative */
    List ptrs;                       /* pointer positions, base-relative */
} Ninja;

static int ninja_open(Ninja* m, const uint8_t* f, size_t n) {
    memset(m, 0, sizeof *m);
    if (n < 0x40 || memcmp(f, "NGIF", 4)) return 0;
    m->f = f;
    m->n = n;
    m->base = 8 + le32(f + 4);
    size_t p = 0, nof0 = 0;
    m->ngtl = m->ngob = (size_t)-1;
    while (p + 8 <= n) {
        uint32_t len = le32(f + p + 4);
        if (!memcmp(f + p, "NGTL", 4)) m->ngtl = p - m->base;
        if (!memcmp(f + p, "NGOB", 4)) m->ngob = p - m->base;
        if (!memcmp(f + p, "NOF0", 4)) { nof0 = p; m->tail = p + 8 + len; }
        if (!memcmp(f + p, "NEND", 4)) break;
        p += 8 + len;
    }
    if (!nof0 || m->ngob == (size_t)-1 || m->ngtl == (size_t)-1 || nof0 < m->base) return 0;
    m->data_end = nof0;
    uint32_t cnt = rd32(f + nof0 + 8);
    if (nof0 + 16 + 4ull * cnt > n) return 0;
    for (uint32_t i = 0; i < cnt; i++) add(&m->ptrs, rd32(f + nof0 + 16 + 4 * i));
    return 1;
}
static const uint8_t* D(const Ninja* m, uint32_t off) { return m->f + m->base + off; }
static size_t data_len(const Ninja* m) { return m->data_end - m->base; }
static uint32_t obj_of(const Ninja* m) { return rd32(D(m, (uint32_t)m->ngob + 8)); }
#define OH(obj, k) ((obj) + 0x10u + 4u * (k))  /* object header word k after centre and radius */

/* texture list of NGTL: count and entries (0x14 bytes, +4 name pointer) */
typedef struct { const uint8_t* entry; const char* name; } Tex;
static int textures(const Ninja* m, Tex* out, int max) {
    uint32_t lst = rd32(D(m, (uint32_t)m->ngtl + 8)), cnt = rd32(D(m, lst)), ents = rd32(D(m, lst + 4));
    int k = 0;
    for (uint32_t i = 0; i < cnt && k < max; i++) {
        const uint8_t* e = D(m, ents + 0x14 * i);
        out[k].entry = e;
        out[k++].name = (const char*)D(m, rd32(e + 4));
    }
    return k;
}

/* texture archive entries */
typedef struct { const char* name; const uint8_t* blob; size_t size; } TexFile;
static int tex_files(const uint8_t* t, size_t n, TexFile* out, int max) {
    if (n < 4) return 0;
    unsigned cnt = rd16(t), flags = rd16(t + 2);
    if (cnt > (unsigned)max || 4 + 4ull * cnt > n) return 0;
    size_t p = 4 + 4 * cnt + (flags ? cnt : 0);
    for (unsigned i = 0; i < cnt; i++) {
        out[i].name = (const char*)t + p;
        p += strnlen((const char*)t + p, n - p) + 1;
        uint32_t o = rd32(t + 4 + 4 * i), e = i + 1 < cnt ? rd32(t + 4 + 4 * (i + 1)) : (uint32_t)n;
        if (o > n || e > n || e < o) return 0;
        out[i].blob = t + o;
        out[i].size = e - o;
    }
    return (int)cnt;
}
static void write_tex_files(Buf* b, const TexFile* t, int n) {
    put(b, NULL, 4 + 4 * (size_t)n);
    if (b->bad) return;
    wr16(b->p, (uint16_t)n);
    for (int i = 0; i < n; i++) put(b, t[i].name, strlen(t[i].name) + 1);
    for (int i = 0; i < n; i++) {
        pad_to(b, 0x20, 0);
        if (b->bad) return;
        wr32(b->p + 4 + 4 * i, (uint32_t)b->n);
        size_t at = b->n;
        put(b, t[i].blob, t[i].size);
        if (!b->bad && t[i].size >= 12 && !memcmp(b->p + at, "GCIX", 4)) wr32(b->p + at + 8, (uint32_t)i);
    }
}

static int material_texture_at(const uint8_t* mat) {
    for (int w = 0; w < 28; w++)
        if (rd32(mat + 4 * w) == 0x400C0101u) return w + 1;
    return -1;
}

/* ---- compose ---- */
/* the character's matrix slot for the node that has slot `gs` in the gear pack; a node without one gets the next free */
static int worn_slot(Buf* o, uint32_t obj, const Ninja* g, uint32_t gobj, int gs) {
    const uint32_t g_nnode = rd32(D(g, OH(gobj, 6))), g_pnode = rd32(D(g, OH(gobj, 8)));
    const uint32_t nnode = rd32(o->p + OH(obj, 6)), pnode = rd32(o->p + OH(obj, 8));
    for (uint32_t n = 0; n < g_nnode && n < nnode; n++) {
        if ((int16_t)rd16(D(g, g_pnode + 0x80 * n + 4)) != gs) continue;
        int16_t cs = (int16_t)rd16(o->p + pnode + 0x80 * n + 4);
        if (cs < 0) {
            uint32_t npal = rd32(o->p + OH(obj, 9));
            if (npal > 250) return -1;
            cs = (int16_t)npal;
            wr16(o->p + pnode + 0x80 * n + 4, (uint16_t)cs);
            wr32(o->p + OH(obj, 9), npal + 1);
        }
        return cs;
    }
    return -1;
}

/* the gear pack's node that has matrix slot `gs`, -1 = none */
static int slot_node(const Ninja* g, uint32_t gobj, int gs) {
    const uint32_t g_nnode = rd32(D(g, OH(gobj, 6))), g_pnode = rd32(D(g, OH(gobj, 8)));
    for (uint32_t n = 0; n < g_nnode; n++)
        if ((int16_t)rd16(D(g, g_pnode + 0x80 * n + 4)) == gs) return (int)n;
    return -1;
}
static float rdf(const uint8_t* p) { uint32_t u = rd32(p); float f; memcpy(&f, &u, 4); return f; }
static void wrf(uint8_t* p, float f) { uint32_t u; memcpy(&u, &f, 4); wr32(p, u); }
/* A character's bones stand where the base's do, but a bone that carries the body has its bind matrix moved onto the
 * body's joint. Worn gear was modelled for the base's own bind matrices: fix = (character's bind)^-1 x (gear pack's
 * bind) puts a point of the gear where the base's bone would have it (node +0x30: 3 x 4 floats, rows). */
static int bind_fix(const uint8_t* cnode, const uint8_t* gnode, float fix[12]) {
    float c[12], gm[12];
    for (int i = 0; i < 12; i++) { c[i] = rdf(cnode + 0x30 + 4 * i); gm[i] = rdf(gnode + 0x30 + 4 * i); }
    float det = c[0] * (c[5] * c[10] - c[6] * c[9]) - c[1] * (c[4] * c[10] - c[6] * c[8]) + c[2] * (c[4] * c[9] - c[5] * c[8]);
    if (det > -1e-9f && det < 1e-9f) return 0;
    float inv[9] = {(c[5] * c[10] - c[6] * c[9]) / det, (c[2] * c[9] - c[1] * c[10]) / det, (c[1] * c[6] - c[2] * c[5]) / det,
                    (c[6] * c[8] - c[4] * c[10]) / det, (c[0] * c[10] - c[2] * c[8]) / det, (c[2] * c[4] - c[0] * c[6]) / det,
                    (c[4] * c[9] - c[5] * c[8]) / det, (c[1] * c[8] - c[0] * c[9]) / det, (c[0] * c[5] - c[1] * c[4]) / det};
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) fix[4 * r + k] = inv[3 * r] * gm[k] + inv[3 * r + 1] * gm[4 + k] + inv[3 * r + 2] * gm[8 + k];
        fix[4 * r + 3] = inv[3 * r] * (gm[3] - c[3]) + inv[3 * r + 1] * (gm[7] - c[7]) + inv[3 * r + 2] * (gm[11] - c[11]);
    }
    return 1;
}
static void fix_point(const float fix[12], const float v[3], float out[3]) {
    for (int r = 0; r < 3; r++) out[r] = fix[4 * r] * v[0] + fix[4 * r + 1] * v[1] + fix[4 * r + 2] * v[2] + fix[4 * r + 3];
}

uint8_t* racer_pack_compose(const uint8_t* chr, size_t chn, const uint8_t* gear, size_t gn, const uint8_t* ref, size_t refn,
                            const RacerRebind* rebind, int nrebind, size_t* outn, char* report, size_t rn) {
    RacerPart cp[8], gp[8];
    int ncp = racer_pack_parts(chr, chn, cp, 8), ngp = gear ? racer_pack_parts(gear, gn, gp, 8) : 0;
    const RacerPart* cm = part_of(cp, ncp, 0, 0);
    const RacerPart* ct = part_of(cp, ncp, 0, 1);
    const RacerPart* gm = ngp ? part_of(gp, ngp, 0, 0) : NULL;
    const RacerPart* gt = ngp ? part_of(gp, ngp, 0, 1) : NULL;
    Ninja c, g;
    if (!cm || !ct || !ninja_open(&c, cm->data, cm->size)) { snprintf(report, rn, "not a racer pack"); return NULL; }
    int have_gear = gm && gt && ninja_open(&g, gm->data, gm->size);

    Tex ctex[64], gtex[64];
    TexFile cfile[64], gfile[64];
    int nct = textures(&c, ctex, 64), ncf = tex_files(ct->data, ct->size, cfile, 64);
    int ngt = have_gear ? textures(&g, gtex, 64) : 0, ngf = have_gear ? tex_files(gt->data, gt->size, gfile, 64) : 0;
    if (nct != ncf || (have_gear && ngt != ngf)) { snprintf(report, rn, "texture list and archive differ"); return NULL; }

    Buf o = {0};
    List ptrs = {0};
    /* 1. NGTL: the character's textures, then the gear pack's */
    const int ntex = nct + (have_gear ? ngt : 0);
    put(&o, "NGTL", 4);
    put(&o, NULL, 8);
    size_t ents = o.n;
    put(&o, NULL, 0x14 * (size_t)ntex);
    size_t lst = o.n;
    put32(&o, (uint32_t)ntex);
    put32(&o, (uint32_t)ents);
    add(&ptrs, (uint32_t)lst + 4);
    for (int i = 0; i < ntex && !o.bad; i++) {
        const Tex* t = i < nct ? &ctex[i] : &gtex[i - nct];
        memcpy(o.p + ents + 0x14 * i, t->entry, 0x14);
        wr32(o.p + ents + 0x14 * i + 4, (uint32_t)o.n);
        add(&ptrs, (uint32_t)(ents + 0x14 * i + 4));
        put(&o, t->name, strlen(t->name) + 1);
    }
    /* the character's object data keeps its alignment (GX arrays and display lists are 32-byte aligned) */
    const size_t c_from = c.ngob;
    pad_to(&o, 0x20, c_from);
    if (o.bad) goto fail;
    wr32(o.p + 8, (uint32_t)lst);
    wle32(o.p + 4, (uint32_t)(o.n - 8));
    const uint32_t delta = (uint32_t)(o.n - c_from);
    size_t cstart = o.n;
    put(&o, D(&c, (uint32_t)c_from), data_len(&c) - c_from);
    if (o.bad) goto fail;
    for (size_t i = 0; i < c.ptrs.n; i++) {
        uint32_t p = c.ptrs.v[i];
        if (p < c_from) continue;
        uint32_t v = rd32(o.p + cstart + (p - c_from));
        if (v < c_from) { snprintf(report, rn, "pointer into the texture list"); goto fail; }
        wr32(o.p + cstart + (p - c_from), v + delta);
        add(&ptrs, p + delta);
    }
    const uint32_t obj = rd32(o.p + cstart + 8) + delta;
    wr32(o.p + cstart + 8, obj);
#define OB(k) rd32(o.p + OH(obj, k))
    char log[256] = "";
    /* 2. rebinds */
    for (int r = 0; r < nrebind; r++) {
        uint32_t nnode = OB(6), pnode = OB(8), nsub = OB(10), psub = OB(11);
        int a = rebind[r].from, to = rebind[r].to, moved = 0;
        if (a < 0 || to < 0 || (uint32_t)a >= nnode || (uint32_t)to >= nnode) continue;
        for (uint32_t k = 0; k < nsub; k++) {
            uint32_t sub = psub + 0x14 * k, nset = rd32(o.p + sub + 4), pset = rd32(o.p + sub + 8);
            for (uint32_t m = 0; m < nset; m++)
                if ((int32_t)rd32(o.p + pset + 0x24 * m + 0x10) == a) { wr32(o.p + pset + 0x24 * m + 0x10, (uint32_t)to); moved++; }
        }
        int16_t sa = (int16_t)rd16(o.p + pnode + 0x80 * a + 4), sb = (int16_t)rd16(o.p + pnode + 0x80 * to + 4);
        if (moved && sa >= 0 && sb < 0) {
            wr16(o.p + pnode + 0x80 * to + 4, (uint16_t)sa);
            wr16(o.p + pnode + 0x80 * a + 4, 0xFFFF);
        }
        size_t l = strlen(log);
        snprintf(log + l, sizeof log - l, "node %d -> %d: %d meshes; ", a, to, moved);
    }

    /* 3. the gear: mesh sets on the gear node, with the data blocks they reach */
    int gear_sets = 0;
    if (have_gear) {
        const uint32_t gobj = rd32(D(&g, (uint32_t)g.ngob + 8));
        const uint32_t gp_mat = rd32(D(&g, OH(gobj, 1))), gp_vtx = rd32(D(&g, OH(gobj, 3))), gp_prim = rd32(D(&g, OH(gobj, 5)));
        const uint32_t g_nsub = rd32(D(&g, OH(gobj, 10))), g_psub = rd32(D(&g, OH(gobj, 11)));
        /* block boundaries: every pointer value, the data end */
        List bounds = {0};
        for (size_t i = 0; i < g.ptrs.n; i++) add(&bounds, rd32(D(&g, g.ptrs.v[i])));
        add(&bounds, (uint32_t)data_len(&g));
        qsort(bounds.v, bounds.n, 4, cmp_u32);
        List ptrpos = {0};
        for (size_t i = 0; i < g.ptrs.n; i++) add(&ptrpos, g.ptrs.v[i]);
        qsort(ptrpos.v, ptrpos.n, 4, cmp_u32);
        /* picked sets and the entries they use */
        typedef struct { uint32_t sub; int worn; uint8_t rec[0x24]; } Pick;
        Pick picks[32];
        int np = 0;
        int mats[32], vtxs[32], prims[32], nm = 0, nv = 0, npr = 0;
        /* gear worn on the body: only in a pack with nothing on the gear node, and only with the base's reference
         * pack to tell the gear's textures from the body's */
        int on_gear_node = 0, worn_sets = 0;
        for (uint32_t k = 0; k < g_nsub; k++) {
            uint32_t sub = g_psub + 0x14 * k, nset = rd32(D(&g, sub + 4)), pset = rd32(D(&g, sub + 8));
            for (uint32_t m = 0; m < nset; m++) on_gear_node += (int32_t)rd32(D(&g, pset + 0x24 * m + 0x10)) == GEAR_NODE;
        }
        Ninja rf;
        Tex rtex[64];
        int nrt = -1;
        if (!on_gear_node && ref && rd32(D(&g, OH(gobj, 6))) == OB(6)) {
            RacerPart rp[8];
            int nrp = racer_pack_parts(ref, refn, rp, 8);
            const RacerPart* rm = part_of(rp, nrp, 0, 0);
            if (rm && ninja_open(&rf, rm->data, rm->size)) nrt = textures(&rf, rtex, 64);
        }
        for (uint32_t k = 0; k < g_nsub; k++) {
            uint32_t sub = g_psub + 0x14 * k, nset = rd32(D(&g, sub + 4)), pset = rd32(D(&g, sub + 8));
            for (uint32_t m = 0; m < nset && np < 32; m++) {
                const uint8_t* r = D(&g, pset + 0x24 * m);
                uint32_t to_sub = k;
                int worn = 0;
                if ((int32_t)rd32(r + 0x10) != GEAR_NODE) {
                    if (nrt < 0) continue;
                    /* its texture: one the reference pack does not name */
                    const uint8_t* mat = D(&g, rd32(D(&g, gp_mat + 8 * rd32(r + 0x18) + 4)));
                    int w = material_texture_at(mat);
                    uint32_t t = w < 0 ? 0xFFFFFFFFu : rd32(mat + 4 * w);
                    if (t >= (uint32_t)ngt) continue;
                    int body = 0;
                    for (int q = 0; q < nrt; q++) body |= !strcmp(rtex[q].name, gtex[t].name);
                    if (body) continue;
                    /* a vertex list of the kinds renumbered below, and a sub-object of the same kind to go into */
                    const uint8_t* ve = D(&g, gp_vtx + 8 * rd32(r + 0x1C));
                    unsigned kw = rd16(D(&g, rd32(ve + 4) + 40));
                    if (rd32(ve) != 1 || kw > 1 || rd16(D(&g, rd32(ve + 4))) != 1) continue;  /* float points only */
                    uint32_t c_nsub = OB(10), c_psub = OB(11), kind = rd32(D(&g, sub));
                    for (to_sub = 0; to_sub < c_nsub; to_sub++)
                        if (rd32(o.p + c_psub + 0x14 * to_sub) == kind) break;
                    if (to_sub == c_nsub) continue;
                    worn = 1;
                }
                picks[np].sub = to_sub;
                picks[np].worn = worn;
                worn_sets += worn;
                memcpy(picks[np++].rec, r, 0x24);
                int idx[3] = {(int)rd32(r + 0x18), (int)rd32(r + 0x1C), (int)rd32(r + 0x20)};
                int* lists[3] = {mats, vtxs, prims};
                int* counts[3] = {&nm, &nv, &npr};
                for (int q = 0; q < 3; q++) {
                    int seen = 0;
                    for (int j = 0; j < *counts[q]; j++) seen |= lists[q][j] == idx[q];
                    if (!seen && *counts[q] < 32) lists[q][(*counts[q])++] = idx[q];
                }
            }
        }
        /* copy the closure of blocks reachable from the picked entries */
        typedef struct { uint32_t from, to, at; } Block;
        Block* blocks = NULL;
        size_t nb = 0, cb = 0, head = 0;
        uint32_t roots[96];
        int nroots = 0;
        for (int j = 0; j < nm; j++) roots[nroots++] = rd32(D(&g, gp_mat + 8 * (uint32_t)mats[j] + 4));
        for (int j = 0; j < nv; j++) roots[nroots++] = rd32(D(&g, gp_vtx + 8 * (uint32_t)vtxs[j] + 4));
        for (int j = 0; j < npr; j++) roots[nroots++] = rd32(D(&g, gp_prim + 8 * (uint32_t)prims[j] + 4));
#define FIND_BLOCK(v, idx) do { idx = (size_t)-1; for (size_t _b = 0; _b < nb; _b++) if (blocks[_b].from == (v)) { idx = _b; break; } } while (0)
        for (int j = 0; j < nroots; j++) {
            size_t bi;
            FIND_BLOCK(roots[j], bi);
            if (bi != (size_t)-1) continue;
            if (nb == cb) { cb = cb * 2 + 64; blocks = realloc(blocks, cb * sizeof *blocks); }
            uint32_t v = roots[j], end = (uint32_t)data_len(&g);
            for (size_t q = 0; q < bounds.n; q++) if (bounds.v[q] > v) { end = bounds.v[q]; break; }
            blocks[nb++] = (Block){v, end, 0};
        }
        for (head = 0; head < nb; head++) {
            Block bk = blocks[head];
            for (size_t q = 0; q < ptrpos.n; q++) {
                uint32_t p = ptrpos.v[q];
                if (p < bk.from || p >= bk.to) continue;
                uint32_t v = rd32(D(&g, p));
                size_t bi;
                FIND_BLOCK(v, bi);
                if (bi != (size_t)-1) continue;
                if (nb == cb) { cb = cb * 2 + 64; blocks = realloc(blocks, cb * sizeof *blocks); }
                uint32_t end = (uint32_t)data_len(&g);
                for (size_t r = 0; r < bounds.n; r++) if (bounds.v[r] > v) { end = bounds.v[r]; break; }
                blocks[nb++] = (Block){v, end, 0};
            }
        }
        size_t copied = 0;
        for (size_t i = 0; i < nb; i++) {
            pad_to(&o, 0x20, blocks[i].from);
            blocks[i].at = (uint32_t)o.n;
            put(&o, D(&g, blocks[i].from), blocks[i].to - blocks[i].from);
            copied += blocks[i].to - blocks[i].from;
        }
        if (o.bad) goto fail;
        for (size_t i = 0; i < nb; i++)
            for (size_t q = 0; q < ptrpos.n; q++) {
                uint32_t p = ptrpos.v[q];
                if (p < blocks[i].from || p >= blocks[i].to) continue;
                uint32_t v = rd32(D(&g, p)), at = blocks[i].at + (p - blocks[i].from);
                size_t bi;
                FIND_BLOCK(v, bi);
                wr32(o.p + at, blocks[bi].at);
                add(&ptrs, at);
            }
        /* new {type, ptr} arrays: the character's entries, then the gear's */
        int map_m[32], map_v[32], map_p[32];
        uint32_t heads[3][2];
        const int* lists[3] = {mats, vtxs, prims};
        int counts[3] = {nm, nv, npr};
        const uint32_t gptrs[3] = {gp_mat, gp_vtx, gp_prim};
        int* maps[3] = {map_m, map_v, map_p};
        int own_lists = 0;  /* a worn set on one bone gets its own copy of its vertex list (see below) */
        for (int j = 0; j < np; j++) own_lists += picks[j].worn && (int32_t)rd32(picks[j].rec + 0x14) >= 0;
        uint32_t vtx_at = 0, vtx_n = 0;
        for (int q = 0; q < 3; q++) {
            uint32_t n_old = OB(2 * q), p_old = OB(2 * q + 1);
            pad_to(&o, 4, 0);
            uint32_t at = (uint32_t)o.n;
            put(&o, NULL, 8 * ((size_t)n_old + (size_t)counts[q] + (q == 1 ? (size_t)own_lists : 0)));
            if (o.bad) goto fail;
            memcpy(o.p + at, o.p + p_old, 8 * (size_t)n_old);
            for (uint32_t i = 0; i < n_old; i++) add(&ptrs, at + 8 * i + 4);
            for (int j = 0; j < counts[q]; j++) {
                const uint8_t* e = D(&g, gptrs[q] + 8 * (uint32_t)lists[q][j]);
                size_t bi;
                FIND_BLOCK(rd32(e + 4), bi);
                wr32(o.p + at + 8 * (n_old + j), rd32(e));
                wr32(o.p + at + 8 * (n_old + j) + 4, blocks[bi].at);
                add(&ptrs, at + 8 * (n_old + (uint32_t)j) + 4);
                maps[q][j] = (int)n_old + j;
            }
            heads[q][0] = n_old + (uint32_t)counts[q];
            heads[q][1] = at;
            if (q == 1) { vtx_at = at; vtx_n = heads[q][0]; }
        }
        for (int q = 0; q < 3; q++) { wr32(o.p + OH(obj, 2 * q), heads[q][0]); wr32(o.p + OH(obj, 2 * q + 1), heads[q][1]); }
        /* Worn gear, its points: moved by each bone's fix (bind_fix). A set on one bone gets its own copy of its vertex
         * list's points (the base's body and its skates share one list, each bone's set using some of the points). A
         * skinned list is changed in place, each point by its two bones' fixes mixed by its weight (exact in the bind
         * pose), and its weights' matrix slots renumbered to the character's. */
        const uint32_t g_pnode = rd32(D(&g, OH(gobj, 8))), g_nnode = rd32(D(&g, OH(gobj, 6)));
        int own_list[32];
        for (int j = 0; j < np; j++) {
            own_list[j] = -1;
            int gs = (int32_t)rd32(picks[j].rec + 0x14);
            if (!picks[j].worn || gs < 0) continue;
            int node = slot_node(&g, gobj, gs);
            size_t bi;
            FIND_BLOCK(rd32(D(&g, gp_vtx + 8 * rd32(picks[j].rec + 0x1C) + 4)), bi);
            float fix[12];
            if (node < 0 || bi == (size_t)-1 || !bind_fix(o.p + OB(8) + 0x80 * (uint32_t)node, D(&g, g_pnode + 0x80 * (uint32_t)node), fix)) continue;
            /* the list's header again (its pointers as in the first copy), then its points */
            const uint32_t hlen = blocks[bi].to - blocks[bi].from;
            pad_to(&o, 0x20, blocks[bi].from);
            const uint32_t hat = (uint32_t)o.n;
            put(&o, NULL, hlen);
            if (o.bad) goto fail;
            memcpy(o.p + hat, o.p + blocks[bi].at, hlen);
            for (size_t q = 0; q < ptrpos.n; q++)
                if (ptrpos.v[q] >= blocks[bi].from && ptrpos.v[q] < blocks[bi].to) add(&ptrs, hat + (ptrpos.v[q] - blocks[bi].from));
            const uint32_t cnt = rd16(o.p + hat + 2), src = rd32(o.p + hat + 4);
            if ((size_t)src + 12ull * cnt > o.n) continue;
            pad_to(&o, 0x20, 0);
            const uint32_t pat = (uint32_t)o.n;
            put(&o, NULL, 12 * (size_t)cnt);
            if (o.bad) goto fail;
            for (uint32_t v = 0; v < cnt; v++) {
                float in[3] = {rdf(o.p + src + 12 * v), rdf(o.p + src + 12 * v + 4), rdf(o.p + src + 12 * v + 8)}, out[3];
                fix_point(fix, in, out);
                for (int k = 0; k < 3; k++) wrf(o.p + pat + 12 * v + 4 * k, out[k]);
            }
            wr32(o.p + hat + 4, pat);
            wr32(o.p + vtx_at + 8 * vtx_n, 1);
            wr32(o.p + vtx_at + 8 * vtx_n + 4, hat);
            add(&ptrs, vtx_at + 8 * vtx_n + 4);
            own_list[j] = (int)vtx_n++;
        }
        heads[1][0] = vtx_n;
        wr32(o.p + OH(obj, 2), vtx_n);
        for (int j = 0; worn_sets && j < nv; j++) {
            int used = 0;
            for (int q = 0; q < np; q++) used |= picks[q].worn && (int32_t)rd32(picks[q].rec + 0x14) < 0 && (int)rd32(picks[q].rec + 0x1C) == vtxs[j];
            size_t bi;
            FIND_BLOCK(rd32(D(&g, gp_vtx + 8 * (uint32_t)vtxs[j] + 4)), bi);
            if (!used || bi == (size_t)-1 || rd16(o.p + blocks[bi].at + 40) != 1) continue;
            uint32_t cnt = rd16(o.p + blocks[bi].at + 42), wp = rd32(o.p + blocks[bi].at + 44);
            uint32_t pcnt = rd16(o.p + blocks[bi].at + 2), pp = rd32(o.p + blocks[bi].at + 4);
            for (uint32_t v = 0; v < cnt && (size_t)wp + 4 * v + 4 <= o.n; v++) {
                uint8_t* wv = o.p + wp + 4 * v;
                if (v < pcnt && (size_t)pp + 12 * v + 12 <= o.n) {
                    float w = (float)rd16(wv + 2) / 16384.0f, in[3], out[3] = {0, 0, 0};
                    if (w > 1.0f) w = 1.0f;
                    for (int k = 0; k < 3; k++) in[k] = rdf(o.p + pp + 12 * v + 4 * k);
                    for (int c = 0; c < 2; c++) {
                        float part = c ? 1.0f - w : w, fix[12], moved[3];
                        int node = slot_node(&g, gobj, wv[c]);
                        if (part <= 0.0f) continue;
                        if (node < 0 || (uint32_t)node >= g_nnode ||
                            !bind_fix(o.p + OB(8) + 0x80 * (uint32_t)node, D(&g, g_pnode + 0x80 * (uint32_t)node), fix))
                            memcpy(moved, in, sizeof moved);
                        else fix_point(fix, in, moved);
                        for (int k = 0; k < 3; k++) out[k] += part * moved[k];
                    }
                    for (int k = 0; k < 3; k++) wrf(o.p + pp + 12 * v + 4 * k, out[k]);
                }
                for (int c = 0; c < 2; c++) {
                    int cs = worn_slot(&o, obj, &g, gobj, wv[c]);
                    if (cs >= 0) wv[c] = (uint8_t)cs;
                }
            }
        }
        /* the gear materials' texture indices follow the character's textures. A material names its textures in
         * entries of five words from the first one on {flags 0x40......, index, ...} to the end of its block: the
         * colour texture (flags 0x400C0101) and, on most gears, a second one for the shine (0x400C2004). Until
         * 2026-12-25 only the first was moved on, so the shine of a gear on an added character came from one of the
         * character's own textures: "metallic and discoloured" gears (testers). */
        int used_tex[64], nut = 0;
        for (int j = 0; j < nm; j++) {
            size_t bi;
            FIND_BLOCK(rd32(D(&g, gp_mat + 8 * (uint32_t)mats[j] + 4)), bi);
            int w = material_texture_at(o.p + blocks[bi].at);
            if (w < 0) continue;
            const int words = (int)((blocks[bi].to - blocks[bi].from) / 4);
            for (int e = w - 1; e + 1 < words && nut < 64; e += 5) {
                if (rd32(o.p + blocks[bi].at + 4 * e) >> 24 != 0x40u) break;
                const uint32_t old = rd32(o.p + blocks[bi].at + 4 * (e + 1));
                if (old >= (uint32_t)ngt) break;
                const uint32_t t = old + (uint32_t)nct;
                wr32(o.p + blocks[bi].at + 4 * (e + 1), t);
                used_tex[nut++] = (int)t;
            }
        }
        wr32(o.p + OH(obj, 12), (uint32_t)ntex);
        /* mesh sets: gear sets first in their sub-object (the native order), then the character's */
        uint32_t nsub = OB(10), psub = OB(11);
        for (uint32_t k = 0; k < nsub; k++) {
            int add_n = 0;
            for (int j = 0; j < np; j++) add_n += picks[j].sub == k;
            if (!add_n) continue;
            uint32_t sub = psub + 0x14 * k, nset = rd32(o.p + sub + 4), pset = rd32(o.p + sub + 8);
            pad_to(&o, 4, 0);
            uint32_t at = (uint32_t)o.n;
            put(&o, NULL, 0x24 * ((size_t)nset + (size_t)add_n));
            if (o.bad) goto fail;
            uint32_t w = at;
            for (int j = 0; j < np; j++) {
                if (picks[j].sub != k) continue;
                uint8_t* r = o.p + w;
                memcpy(r, picks[j].rec, 0x24);
                int mi = (int)rd32(r + 0x18), vi = (int)rd32(r + 0x1C), pi = (int)rd32(r + 0x20);
                for (int q = 0; q < nm; q++) if (mats[q] == mi) wr32(r + 0x18, (uint32_t)map_m[q]);
                for (int q = 0; q < nv; q++) if (vtxs[q] == vi) wr32(r + 0x1C, (uint32_t)map_v[q]);
                if (own_list[j] >= 0) wr32(r + 0x1C, (uint32_t)own_list[j]);
                for (int q = 0; q < npr; q++) if (prims[q] == pi) wr32(r + 0x20, (uint32_t)map_p[q]);
                if (picks[j].worn && (int32_t)rd32(r + 0x14) >= 0) {
                    int cs = worn_slot(&o, obj, &g, gobj, (int)rd32(r + 0x14));
                    if (cs >= 0) wr32(r + 0x14, (uint32_t)cs);
                }
                w += 0x24;
            }
            memcpy(o.p + w, o.p + pset, 0x24 * (size_t)nset);
            wr32(o.p + sub + 4, nset + (uint32_t)add_n);
            wr32(o.p + sub + 8, at);
            /* the sub-object's texture list gets the gear's textures */
            uint32_t nt = rd32(o.p + sub + 0xC), pt = rd32(o.p + sub + 0x10);
            pad_to(&o, 4, 0);
            uint32_t at2 = (uint32_t)o.n;
            put(&o, o.p ? NULL : NULL, 4 * ((size_t)nt + (size_t)nut));
            if (o.bad) goto fail;
            memcpy(o.p + at2, o.p + pt, 4 * (size_t)nt);
            uint32_t total = nt;
            for (int j = 0; j < nut; j++) {
                int seen = 0;
                for (uint32_t i = 0; i < total; i++) seen |= rd32(o.p + at2 + 4 * i) == (uint32_t)used_tex[j];
                if (!seen) wr32(o.p + at2 + 4 * total++, (uint32_t)used_tex[j]);
            }
            wr32(o.p + sub + 0xC, total);
            wr32(o.p + sub + 0x10, at2);
            gear_sets += add_n;
        }
        size_t l = strlen(log);
        snprintf(log + l, sizeof log - l, "gear: %d meshes%s, %zu blocks (%zu bytes), %d textures", gear_sets,
                 worn_sets ? " (worn on the body)" : "", nb, copied, ngt);
        if (nrt >= 0) free(rf.ptrs.v);
        free(blocks);
        free(bounds.v);
        free(ptrpos.v);
#undef FIND_BLOCK
    }
#undef OB
    pad_to(&o, 0x20, 0);
    if (o.bad) goto fail;
    wle32(o.p + cstart + 4, (uint32_t)(o.n - cstart - 8));  /* NGOB runs to the end of the data */

    /* 4. the model file: NGIF, data, NOF0, the character's tail (NFN0, NEND) */
    qsort(ptrs.v, ptrs.n, 4, cmp_u32);
    Buf mf = {0};
    put(&mf, c.f, c.base);
    size_t data_at = mf.n;
    put(&mf, o.p, o.n);
    size_t nof0 = mf.n;
    put(&mf, "NOF0", 4);
    put(&mf, NULL, 4);
    put32(&mf, (uint32_t)ptrs.n);
    put32(&mf, 0);
    for (size_t i = 0; i < ptrs.n; i++) put32(&mf, ptrs.v[i]);
    pad_to(&mf, 0x20, 0);
    if (mf.bad) { free(mf.p); goto fail; }
    wle32(mf.p + nof0 + 4, (uint32_t)(mf.n - nof0 - 8));
    wr32(mf.p + 8 + 8, (uint32_t)(nof0 - data_at));
    wr32(mf.p + 8 + 12, (uint32_t)nof0);
    wr32(mf.p + 8 + 16, (uint32_t)(mf.n - nof0));
    put(&mf, c.f + c.tail, c.n - c.tail);
    /* texture archive */
    TexFile all[128];
    int na = 0;
    for (int i = 0; i < ncf; i++) all[na++] = cfile[i];
    for (int i = 0; have_gear && i < ngf; i++) all[na++] = gfile[i];
    Buf tf = {0};
    write_tex_files(&tf, all, na);
    /* archive: the character's parts with model and textures replaced */
    RacerPart outp[8];
    for (int i = 0; i < ncp; i++) {
        outp[i] = cp[i];
        if (cp[i].type == 0 && cp[i].slot == 0) { outp[i].data = mf.p; outp[i].size = mf.n; }
        if (cp[i].type == 0 && cp[i].slot == 1) { outp[i].data = tf.p; outp[i].size = tf.n; }
    }
    uint8_t* res = (mf.bad || tf.bad) ? NULL : write_archive(outp, ncp, outn);
    snprintf(report, rn, "%s%s", log, res ? "" : " (out of memory)");
    free(mf.p);
    free(tf.p);
    free(o.p);
    free(ptrs.v);
    free(c.ptrs.v);
    if (have_gear) free(g.ptrs.v);
    return res;
fail:
    if (!report[0]) snprintf(report, rn, "out of memory");
    free(o.p);
    free(ptrs.v);
    free(c.ptrs.v);
    if (have_gear) free(g.ptrs.v);
    return NULL;
}

/* ---- unpacking with the game's own decompressor (no REL data needed: it runs before the game starts) ---- */
void f_81959DB8(Cpu* c);
void f_819594F4(Cpu* c);
#define UP_STACK 0x81B3E000u
#define UP_STATE 0x81B3F000u
#define UP_SRC 0x81B40000u
#define UP_SRC_CAP 0x40000u
#define UP_DST 0x81B80000u
#define UP_DST_CAP 0x80000u

/* The same by ourselves, for a file too large for that scratch area (a riding set): bits, most significant first: 0 + 8 bits = a byte,
 * 1 + 8 bits distance + 8 bits length = a copy from that far back. */
static uint8_t* unpack_large(const uint8_t* raw, size_t size, size_t out) {
    uint8_t* d = out <= 0x400000u ? malloc(out + 1) : NULL;
    uint64_t acc = 0;
    size_t n = 0, i = 0x20;
    unsigned have = 0;
    while (d && n < out) {
        while (have < 17 && i < size) { acc = acc << 8 | raw[i++]; have += 8; }
        const int copy = have && (acc >> (have - 1) & 1u);
        const unsigned take = copy ? 17u : 9u;
        if (have < take) { free(d); return NULL; }
        have -= take;
        const unsigned v = (unsigned)(acc >> have) & (copy ? 0xFFFFu : 0xFFu);
        if (!copy) { d[n++] = (uint8_t)v; continue; }
        const unsigned back = v >> 8, len = v & 0xFFu;
        if (!back || back > n || n + len > out) { free(d); return NULL; }
        for (unsigned k = 0; k < len; k++, n++) d[n] = d[n - back];
    }
    return d;
}

uint8_t* racer_pack_unpack(const uint8_t* raw, size_t size, size_t* outn) {
    if (size < 0x40) return NULL;
    uint32_t h0 = rd32(raw), out = rd32(raw + 4);
    if (!(h0 & 0x80000000u)) {  /* already unpacked */
        uint8_t* copy = malloc(size);
        if (copy) memcpy(copy, raw, size);
        *outn = size;
        return copy;
    }
    if (size > UP_SRC_CAP || out > UP_DST_CAP) {
        uint8_t* own = h0 == 0x80000001u ? unpack_large(raw, size, out) : NULL;
        if (own) *outn = out;
        return own;
    }
    mem_write_bytes(UP_SRC, raw, (uint32_t)size);
    for (uint32_t i = 0; i < 0x50; i += 4) st32(UP_STATE + i, 0);
    st32(UP_STATE + 0x40, (uint32_t)size);
    /* This runs while the disc is opened, before the game thread exists: on the Switch the generated code takes the
     * guest memory base from a register only a guest thread has set (ppc.h), so the game's decompressor wrote to a
     * wild address and the console closed the game at start-up as soon as an added character's files were on the
     * card (OLED, 2026-12-24). Set here; a no-op on the other platforms. */
    ppc_enter_guest_thread();
    Cpu g;
    memset(&g, 0, sizeof g);
    g.r[1] = UP_STACK;
    g.r[3] = UP_STATE; g.r[4] = UP_DST; g.r[5] = h0 & 3; g.r[6] = out;
    f_81959DB8(&g);
    memset(&g, 0, sizeof g);
    g.r[1] = UP_STACK;
    g.r[3] = UP_STATE; g.r[4] = UP_SRC + 0x20; g.r[5] = (uint32_t)size - 0x20; g.r[6] = UP_STATE + 0x40;
    g.r[7] = UP_STATE + 0x44;
    f_819594F4(&g);
    uint32_t done = ld32(UP_STATE + 4) - ld32(UP_STATE);
    uint8_t* res = done == out ? malloc(out) : NULL;
    if (res)
        for (uint32_t i = 0; i < out; i++) res[i] = *mem_phys((UP_DST + i) & 0x3FFFFFFF);
    /* leave the scratch area as it was (zero) */
    for (uint32_t i = 0; i < size; i += 4) st32(UP_SRC + i, 0);
    for (uint32_t i = 0; i < out; i += 4) st32(UP_DST + i, 0);
    for (uint32_t i = 0; i < 0x1000; i += 4) st32(UP_STACK - 0x1000 + i, 0);
    for (uint32_t i = 0; i < 0x50; i += 4) st32(UP_STATE + i, 0);
    *outn = out;
    return res;
}

/* the gear joint of `pack` rests where `from` has it (its place, turn, scale and inverse bind): motions made for that gear may leave it */
int racer_pack_gear_rest(uint8_t* pack, size_t n, const uint8_t* from, size_t fn) {
    RacerPart a[32], b[32];
    const int na = racer_pack_parts(pack, n, a, 32), nb = racer_pack_parts(from, fn, b, 32);
    const RacerPart *pa = na > 0 ? part_of(a, na, 0, 0) : NULL, *pb = nb > 0 ? part_of(b, nb, 0, 0) : NULL;
    Ninja ma, mb;
    if (!pa || !pb || !ninja_open(&ma, pa->data, pa->size)) return 0;
    if (!ninja_open(&mb, pb->data, pb->size)) { free(ma.ptrs.v); return 0; }
    uint8_t* ba = pack + (pa->data - pack) + ma.base;
    const uint8_t* bb = from + (pb->data - from) + mb.base;
    const uint32_t oa = obj_of(&ma), ob = obj_of(&mb);
    const int ok = rd32(ba + OH(oa, 6)) > GEAR_NODE && rd32(bb + OH(ob, 6)) > GEAR_NODE;
    if (ok) memcpy(ba + rd32(ba + OH(oa, 8)) + 0x80 * GEAR_NODE + 0x0C, bb + rd32(bb + OH(ob, 8)) + 0x80 * GEAR_NODE + 0x0C, 0x60 - 0x0C);
    free(ma.ptrs.v);
    free(mb.ptrs.v);
    return ok;
}
/* The pack without its gear: every mesh set on the gear node (2) is taken out of its sub-object's list, in place (no
 * size change; the unused records and blocks stay in the file). For gears drawn from their own model file
 * (gear/<Name>/gear.glb): the racer file must not bring a board of its own. Returns the sets removed, -1 = not a pack. */
int racer_pack_rest(const uint8_t* pack, size_t n, float* out, int max) {
    RacerPart parts[32];
    const int np = racer_pack_parts(pack, n, parts, 32);
    const RacerPart* mp = np > 0 ? part_of(parts, np, 0, 0) : NULL;
    Ninja m;
    if (!mp || !ninja_open(&m, mp->data, mp->size)) return 0;
    const uint32_t obj = obj_of(&m), nnode = rd32(D(&m, OH(obj, 6))), pnode = rd32(D(&m, OH(obj, 8)));
    const int ok = nnode > 0 && nnode <= (uint32_t)max && pnode + 0x80u * nnode <= data_len(&m);
    for (uint32_t i = 0; ok && i < nnode * 12u; i++) out[i] = rdf(D(&m, pnode + 0x80u * (i / 12u) + 0x30u + 4u * (i % 12u)));
    free(m.ptrs.v);
    return ok ? (int)nnode : 0;
}
int racer_pack_strip_gear(uint8_t* pack, size_t n) {
    RacerPart parts[32];
    int np = racer_pack_parts(pack, n, parts, 32);
    const RacerPart* mp = np > 0 ? part_of(parts, np, 0, 0) : NULL;
    Ninja m;
    if (!mp || !ninja_open(&m, mp->data, mp->size)) return -1;
    uint8_t* base = pack + (mp->data - pack) + m.base;
    uint32_t obj = obj_of(&m), nsub = rd32(base + OH(obj, 10)), psub = rd32(base + OH(obj, 11));
    int removed = 0;
    if (nsub > 64) { free(m.ptrs.v); return -1; }
    for (uint32_t k = 0; k < nsub; k++) {
        uint8_t* sub = base + psub + 0x14 * k;
        uint32_t nset = rd32(sub + 4), pset = rd32(sub + 8), w = 0;
        if (nset > 4096) continue;
        for (uint32_t i = 0; i < nset; i++) {
            uint8_t* r = base + pset + 0x24 * i;
            if ((int32_t)rd32(r + 0x10) == GEAR_NODE) { removed++; continue; }
            if (w != i) memmove(base + pset + 0x24 * w, r, 0x24);
            w++;
        }
        wr32(sub + 4, w);
    }
    free(m.ptrs.v);
    return removed;
}

static const RacerPart* start_part(const RacerPart* p, int n) {
    static const char tail[] = "_start.gnm";
    for (int i = 0; i < n; i++) {
        if (!p[i].data || p[i].size < 32 || memcmp(p[i].data, "NGIF", 4)) continue;
        for (size_t k = p[i].size - (sizeof tail - 1); k > 0; k--) if (p[i].data[k] == '_' && !memcmp(p[i].data + k, tail, sizeof tail - 1)) return &p[i];
    }
    return NULL;
}
uint8_t* racer_pack_swap_start(const uint8_t* set, size_t n, const uint8_t* from, size_t fn, size_t* outn) {
    RacerPart* a = malloc(2 * 512 * sizeof *a);
    uint8_t* out = NULL;
    if (!a) return NULL;
    const int na = racer_pack_parts(set, n, a, 512), nb = racer_pack_parts(from, fn, a + 512, 512);
    const RacerPart *ours = start_part(a, na), *theirs = start_part(a + 512, nb);
    if (ours && theirs) {                    /* it takes the old one's place, or goes behind everything when it is larger */
        const size_t at = theirs->size <= ours->size ? (size_t)(ours->data - set) : (n + 31u) & ~(size_t)31u;
        *outn = theirs->size <= ours->size ? n : at + theirs->size;
        if ((out = calloc(1, *outn)) != NULL) {
            memcpy(out, set, n);
            if (at < n) memset(out + at, 0, ours->size);
            memcpy(out + at, theirs->data, theirs->size);
            const uint32_t groups = rd32(set);
            size_t offs = ((groups + 7) & ~3u) + 4 * groups, total = 0;
            for (uint32_t g = 0; g < groups; g++) total += set[4 + g];
            for (size_t i = 0; i < total; i++) if (rd32(set + offs + 4 * i) == (uint32_t)(ours->data - set)) wr32(out + offs + 4 * i, (uint32_t)at);
        }
    }
    free(a);
    return out;
}
