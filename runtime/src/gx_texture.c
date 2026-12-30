/* GX textures: decoding the tiled big-endian formats to RGBA8, TLUTs in a TMEM model, and a cache
 * keyed by (address, format, size, palette) plus a hash of the bytes, so textures the game rewrites
 * are decoded again. EFB copies made to an address are found here too (gx_texture_set_copy).
 * Formats: YAGCD "Texture formats", Dolphin's TextureDecoder. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#include "gx.h"
#include "gx_render.h"
#include "runtime.h"
#if !defined(__SWITCH__) && !defined(__ANDROID__) && !defined(SR_IOS)
#include "countdown_atlas.h"
#endif

static uint8_t g_tmem[0x100000];  /* 1 MiB: TLUTs are loaded into the upper half */
const uint8_t* gx_tmem(void) { return g_tmem; }  /* gx_dff.c */

#define MAX_TEX 65536
static GxTexture* g_tex[MAX_TEX];
static int g_ntex;
/* ids freed by the backend (render thread), reused by new_texture (GX thread) */
static int g_free_ids[MAX_TEX];
static int g_nfree_ids;
static mtx_t g_ids_lock;
static once_flag g_ids_once = ONCE_FLAG_INIT;
static void ids_init(void) { mtx_init(&g_ids_lock, mtx_plain); }

typedef struct Entry {
    uint64_t key, hash, full;
    int id, valid, pal;  /* pal: palette format (keyed by its palette) */
    uint32_t frame;
    void* pending;
} Entry;
#define CACHE_SIZE 8192
static Entry g_cache[CACHE_SIZE];

/* EFB copy targets by destination address */
#define MAX_COPIES 256
static struct { uint32_t addr, w, h, seq; int id; } g_copies[MAX_COPIES];
static int g_ncopies;
/* A copy sampled as a larger texture at its address (the game copies 320x240 into a 512-pixel-wide
 * layout and samples 512x256, the speed-blur overlays): a texture of the sampled size holding the
 * copy in its top left corner, refreshed by a GXC_TEXBLIT before a draw when the copy changed. Before,
 * the lookup missed (sizes compared exactly) and decoded stale RAM there: dark screen edges and a
 * darker, bluer picture overall (#11). */
#define MAX_PADDED 32
static struct { uint32_t addr, w, h, seq; int id, src; } g_padded[MAX_PADDED];
static int g_npadded;
static struct { int src, dst; uint32_t w, h; } g_blits[8];
static int g_nblits;
int gx_texture_take_blit(int* src, int* dst, uint32_t* w, uint32_t* h) {
    if (!g_nblits) return 0;
    g_nblits--;
    *src = g_blits[g_nblits].src; *dst = g_blits[g_nblits].dst; *w = g_blits[g_nblits].w; *h = g_blits[g_nblits].h;
    return 1;
}

static uint32_t g_frame;

GxTexture* gx_texture_get(int id) { return id >= 0 && id < g_ntex ? g_tex[id] : NULL; }

/* backend: the frame that retired `id` is done */
void gx_texture_free(int id) {
    if (id < 0 || id >= g_ntex || !g_tex[id]) return;
    free(g_tex[id]->rgba);
    free(g_tex[id]);
    g_tex[id] = NULL;
    call_once(&g_ids_once, ids_init);
    mtx_lock(&g_ids_lock);
    g_free_ids[g_nfree_ids++] = id;
    mtx_unlock(&g_ids_lock);
}

/* textures alive (allocated and not yet freed by the backend), for the [perf] line */
int gx_texture_live(void) {
    call_once(&g_ids_once, ids_init);
    mtx_lock(&g_ids_lock);
    int n = g_ntex - g_nfree_ids;
    mtx_unlock(&g_ids_lock);
    return n;
}

/* textures decoded so far (count, RGBA bytes), for the [hitch] lines */
static unsigned long long g_decoded, g_decoded_bytes;
void gx_texture_decode_stats(unsigned long long* count, unsigned long long* bytes) {
    *count = g_decoded;
    *bytes = g_decoded_bytes;
}

static GxTexture* new_texture(uint32_t w, uint32_t h, int is_copy, uint8_t* pixels) {
    call_once(&g_ids_once, ids_init);
    mtx_lock(&g_ids_lock);
    int id = g_nfree_ids ? g_free_ids[--g_nfree_ids] : -1;
    mtx_unlock(&g_ids_lock);
    if (id < 0) {
        if (g_ntex >= MAX_TEX) rt_fatal("too many textures");
        id = g_ntex++;
    }
    GxTexture* t = calloc(1, sizeof *t);
    t->id = id;
    t->width = t->game_w = w;
    t->height = t->game_h = h;
    t->is_copy = is_copy;
    t->is_replacement = pixels != NULL;
    if (!is_copy) t->rgba = pixels ? pixels : malloc((size_t)w * h * 4);
    g_tex[id] = t;
    return t;
}

/* Host pictures for placeholder textures (char_slots.c: an added character's Player Entry picture). The game draws a
 * small RGBA8 texture at a fixed guest address; a texture read from there is made from the registered host image
 * instead, at the image's own size (render only: nothing the game reads changes). */
#define MAX_HOST_IMAGES 32
static struct { uint32_t addr, w, h; const uint8_t* rgba; } g_host_images[MAX_HOST_IMAGES];
static int g_nhost_images;
void gx_host_image(uint32_t addr, const uint8_t* rgba, uint32_t w, uint32_t h) {
    addr &= 0x01FFFFFFu;
    int i = 0;
    while (i < g_nhost_images && g_host_images[i].addr != addr) i++;
    if (i == MAX_HOST_IMAGES) return;
    g_host_images[i].w = w;
    g_host_images[i].h = h;
    g_host_images[i].rgba = rgba;
    g_host_images[i].addr = addr;
    if (i == g_nhost_images) g_nhost_images++;
}
static uint8_t* host_image_copy(uint32_t addr, int fmt, uint32_t* w, uint32_t* h) {
    if (fmt != 6) return NULL;
    for (int i = 0; i < g_nhost_images; i++)
        if (g_host_images[i].addr == addr && g_host_images[i].rgba) {
            size_t n = (size_t)g_host_images[i].w * g_host_images[i].h * 4;
            uint8_t* px = malloc(n);
            if (!px) return NULL;
            memcpy(px, g_host_images[i].rgba, n);
            *w = g_host_images[i].w;
            *h = g_host_images[i].h;
            return px;
        }
    return NULL;
}

/* Host pictures painted into cells of a known texture sheet when it is decoded (char_slots.c: an added character's
 * face on the race / results face sheet). The sheet is known by its Dolphin name (data + palette), so any other
 * sheet (a modded disc's) is left as it is. Render only. */
#define MAX_SHEET_PATCHES 16
static struct { char name[64]; int x, y, w, h; const uint8_t* rgba; } g_sheet_patches[MAX_SHEET_PATCHES];
static int g_nsheet_patches;
void gx_sheet_overlay(const char* name, int x, int y, int w, int h, const uint8_t* rgba) {
    for (int i = 0; i < g_nsheet_patches; i++)
        if (!strcmp(g_sheet_patches[i].name, name) && g_sheet_patches[i].x == x && g_sheet_patches[i].y == y) {
            g_sheet_patches[i].rgba = rgba;
            return;
        }
    if (g_nsheet_patches == MAX_SHEET_PATCHES) return;
    snprintf(g_sheet_patches[g_nsheet_patches].name, sizeof g_sheet_patches[0].name, "%s", name);
    g_sheet_patches[g_nsheet_patches].x = x;
    g_sheet_patches[g_nsheet_patches].y = y;
    g_sheet_patches[g_nsheet_patches].w = w;
    g_sheet_patches[g_nsheet_patches].h = h;
    g_sheet_patches[g_nsheet_patches].rgba = rgba;
    g_nsheet_patches++;
}

/* A sheet may also be repainted by code after it is decoded (char_slots.c: an added character's name on the results
 * list, built from the sheet's own letters). gx_sheet_changed() makes such sheets decode again on their next use. */
static struct { char name[64]; void (*paint)(uint8_t* rgba, int w, int h); } g_sheet_painters[4];
static int g_nsheet_painters;
static uint32_t g_sheet_gen;
void gx_sheet_painter(const char* name, void (*paint)(uint8_t* rgba, int w, int h)) {
    for (int i = 0; i < g_nsheet_painters; i++)
        if (!strcmp(g_sheet_painters[i].name, name)) { g_sheet_painters[i].paint = paint; return; }
    if (g_nsheet_painters == 4) return;
    snprintf(g_sheet_painters[g_nsheet_painters].name, sizeof g_sheet_painters[0].name, "%s", name);
    g_sheet_painters[g_nsheet_painters++].paint = paint;
}
void gx_sheet_changed(void) { g_sheet_gen++; }

/* Living fire. A texture whose first four texels are magenta, green, magenta, green (the mark tools/zg_refit_racer.py
 * puts on the fire picture of a re-fitted character's attack props) is repainted every frame with flowing flame
 * colours, so the prop it covers burns instead of showing a still picture. Render only. */
static struct { int id, kind; GxTexture* t; uint64_t used; } g_fire_tex[12];  /* used: the frame it was last drawn in */
static uint64_t fire_now;  /* kind 1: mark M G M G; 2: M G G M (flames only); 3: G M M G (a small ball of flames) */
static void fire_texture_check(GxTexture* t) {
    if (!t || !t->rgba || t->width < 8 || t->height < 8) return;
    static const uint8_t mark[3][4][3] = {{{255, 0, 255}, {0, 255, 0}, {255, 0, 255}, {0, 255, 0}}, {{255, 0, 255}, {0, 255, 0}, {0, 255, 0}, {255, 0, 255}},
                                          {{0, 255, 0}, {255, 0, 255}, {255, 0, 255}, {0, 255, 0}}};
    int kind = 0;
    for (int m = 0; m < 3 && !kind; m++) {
        int ok = 1;
        for (int i = 0; i < 4; i++)
            if (abs(t->rgba[i * 4] - mark[m][i][0]) > 12 || abs(t->rgba[i * 4 + 1] - mark[m][i][1]) > 12 || abs(t->rgba[i * 4 + 2] - mark[m][i][2]) > 12) ok = 0;
        if (ok) kind = m + 1;
    }
    if (!kind) return;
    int slot = 0;
    for (int i = 0; i < 12; i++) {
        if (g_fire_tex[i].t == t) return;
        if (!g_fire_tex[i].t || gx_texture_get(g_fire_tex[i].id) != g_fire_tex[i].t) slot = i;
    }
    g_fire_tex[slot].id = t->id;
    g_fire_tex[slot].kind = kind;
    g_fire_tex[slot].t = t;
    g_fire_tex[slot].used = fire_now;
}
static float fire_noise(float x, float y) {  /* smooth value noise that repeats every 4 (the texture tiles), 0..1 */
    float fx = floorf(x), fy = floorf(y), tx = x - fx, ty = y - fy;
    int ix = (int)fx & 3, iy = (int)fy & 3;
    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
    float c[2][2];
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) {
            uint32_t h = (uint32_t)((ix + i) & 3) * 374761393u + (uint32_t)((iy + j) & 3) * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            c[j][i] = (float)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
        }
    float a = c[0][0] + (c[0][1] - c[0][0]) * tx, b = c[1][0] + (c[1][1] - c[1][0]) * tx;
    return a + (b - a) * ty;
}
int gx_texture_is_fire(int id) {
    for (int i = 0; i < 12; i++) if (g_fire_tex[i].t && g_fire_tex[i].id == id) { g_fire_tex[i].used = fire_now; return g_fire_tex[i].kind; }
    return 0;
}
static void fire_textures_frame(void) {
    int settings_gpu_is_weak(void);
    fire_now++;
    const float s = (float)g_frame / 60.0f;
    for (int k = 0; k < 12; k++) {
        GxTexture* t = g_fire_tex[k].t;
        if (!t) continue;
        if (gx_texture_get(g_fire_tex[k].id) != t || !t->rgba) { g_fire_tex[k].t = NULL; continue; }
        /* only while it is seen: a texture stays in memory ten seconds after its last use, and one of 128 x 128 is a millisecond
         * or more on a phone. A weak chip gets every third picture of it. */
        if (fire_now - g_fire_tex[k].used > 2 || (settings_gpu_is_weak() && fire_now % 3)) continue;
        const uint32_t w = t->width, h = t->height;
        for (uint32_t y = 0; y < h; y++) {
            const float v = (float)y / (float)h * 6.2831853f;
            for (uint32_t x = 0; x < w; x++) {
                const float u = (float)x / (float)w * 6.2831853f;
                /* soft noise that rises (two sizes, the finer one faster), bent sideways by a slow wave: tongues of
                 * flame, from deep orange through yellow to a nearly white heart; never dark */
                const float bend = 0.35f * sinf(2.0f * v + s * 1.3f);
                float n = 0.62f * fire_noise(u * 0.63662f + bend, v * 0.63662f + s * 1.9f) + 0.38f * fire_noise(u * 1.27324f - bend, v * 1.27324f + s * 3.4f);
                float heat = (n - 0.22f) * 1.75f;
                heat = heat < 0 ? 0 : heat > 1 ? 1 : heat;
                heat = heat * heat * (3.0f - 2.0f * heat);
                uint8_t* p = t->rgba + ((size_t)y * w + x) * 4;
                float g = 0.34f + heat * 0.64f, b = (heat - 0.55f) * 1.7f;
                p[0] = 255;
                p[1] = (uint8_t)(255.0f * (g > 1 ? 1 : g));
                p[2] = (uint8_t)(255.0f * (b < 0 ? 0 : b > 1 ? 1 : b));
                p[3] = 255;
            }
        }
        t->gen++;
    }
}

/* Ownership of the decoded pixels transfers to GX. */
int gx_texture_from_rgba(uint32_t w, uint32_t h, uint8_t* rgba) {
    /* A number of its own: made in a race it may get the id of a picture that has gone, and with the same number the renderer kept showing that one
     * (a capsule with another item's picture, 2026-12-30). */
    static uint32_t made = 0x40000000u;
    GxTexture* t = new_texture(w, h, 0, rgba);
    mtx_lock(&g_ids_lock);
    t->gen = made++;
    mtx_unlock(&g_ids_lock);
    return t->id;
}

static uint64_t hash_bytes(const uint8_t* p, size_t n) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t v;
        memcpy(&v, p + i, 8);
        h = (h ^ v) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 29;
    }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

/* a cheap per-frame check: 512 8-byte samples spread over the texture (all of it when small) */
static uint64_t hash_sampled(const uint8_t* p, size_t n) {
    if (n <= 4096) return hash_bytes(p, n);
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
    size_t step = (n - 8) / 511;
    for (int i = 0; i < 512; i++) {
        uint64_t v;
        memcpy(&v, p + (size_t)i * step, 8);
        h = (h ^ v) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 29;
    }
    return h;
}

static const int k_bw[16] = {8, 8, 8, 4, 4, 4, 4, 0, 8, 8, 4, 0, 0, 0, 8, 0};
static const int k_bh[16] = {8, 4, 4, 4, 4, 4, 4, 0, 8, 4, 4, 0, 0, 0, 8, 0};

uint32_t gx_texture_size(int fmt, uint32_t w, uint32_t h) {
    if (fmt > 15 || !k_bw[fmt]) return 0;
    uint32_t bx = (w + k_bw[fmt] - 1) / k_bw[fmt], by = (h + k_bh[fmt] - 1) / k_bh[fmt];
    return bx * by * (fmt == 6 ? 64 : 32);
}

static inline void put(uint8_t* o, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    o[0] = (uint8_t)r; o[1] = (uint8_t)g; o[2] = (uint8_t)b; o[3] = (uint8_t)a;
}
static inline void from565(uint8_t* o, uint16_t v) {
    uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    put(o, (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255);
}
static inline void from5a3(uint8_t* o, uint16_t v) {
    if (v & 0x8000) {
        uint32_t r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
        put(o, (r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 255);
    } else {
        uint32_t a = (v >> 12) & 7, r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
        put(o, r * 17, g * 17, b * 17, (a << 5) | (a << 2) | (a >> 1));
    }
}
static inline void from_tlut(uint8_t* o, uint16_t v, int tfmt) {
    if (tfmt == 0) put(o, v & 0xFF, v & 0xFF, v & 0xFF, v >> 8);   /* IA8: alpha high, intensity low */
    else if (tfmt == 1) from565(o, v);
    else from5a3(o, v);
}
static inline uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

void gx_frame_retire(int id);
void lv_texture_decoded(GxTexture* t);
/* texpack.c */
int texpack_active(void);
uint64_t texpack_xxh64(const uint8_t* p, size_t len);
void texpack_name(char* out, size_t n, const uint8_t* src, uint32_t size, int fmt, uint32_t w, uint32_t h, int mip,
                  const uint8_t* tlut, uint32_t tlut_bytes, int* has_tlut);
uint8_t* texpack_load(const char* name, int has_tlut, uint32_t* w, uint32_t* h, void** pending, unsigned* bc7);
uint8_t* texpack_take(void* pending, uint32_t* w, uint32_t* h, unsigned* bc7);
void texpack_new_frame(void);
void texpack_dump(const char* name, const uint8_t* rgba, uint32_t w, uint32_t h);

/* The racer tag sheet (the "1P"-"4P" / "COM" tags over the racers; Dolphin name
 * tex1_256x256_d8d7b29f19324bf2_843adf87433cfe86_9, the file GXSRTE blanks). Its texture ids, so the one-picture
 * online view can leave the tags out: the game places them per split-screen quarter (gx_render.c solo_camera_frame). */
#define TAG_IDS 16  /* the sheet (and its copies) and the four labels of players 5-8 (gx_render.c head_label) */
static int g_tag_ids[TAG_IDS], g_tag_n;
int gx_texture_is_racer_tag(int id) {
    for (int i = 0; i < g_tag_n; i++) if (g_tag_ids[i] == id) return 1;
    return 0;
}
/* a new texture under a remembered id: forget it (Retry, 2026-11-29: the HUD sheet reused the tag sheet's id and the
 * whole HUD was left out) */
static void forget_racer_tag(int id) {
    for (int i = 0; i < g_tag_n; i++)
        if (g_tag_ids[i] == id) { g_tag_ids[i] = g_tag_ids[--g_tag_n]; rt_log("[gx] texture %d is no longer the racer tag sheet", id); return; }
}
static void mark_racer_tag(int id) {
    if (gx_texture_is_racer_tag(id)) return;
    g_tag_ids[g_tag_n < TAG_IDS ? g_tag_n++ : TAG_IDS - 1] = id;
    rt_log("[gx] racer tag sheet is texture %d", id);
}

void gx_texture_mark_racer_tag(int id) { mark_racer_tag(id); }

/* SR_DUMPTEX: every decoded texture to build/tex/<id>_f<format>_t<tlut format>_<address>_<w>x<h>.tga
 * (debugging decode problems, desktop) */
static void dump_texture(const GxTexture* t, int fmt, int tfmt, uint32_t addr) {
    static int on = -1;
    if (on < 0) on = getenv("SR_DUMPTEX") != NULL;
    if (!on) return;
    char path[128];
    snprintf(path, sizeof path, "build/tex/%04d_f%d_t%d_%08X_%ux%u.tga", t->id, fmt, tfmt, addr, t->width, t->height);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    uint8_t hdr[18] = {0, 0, 2};
    hdr[12] = (uint8_t)t->width; hdr[13] = (uint8_t)(t->width >> 8);
    hdr[14] = (uint8_t)t->height; hdr[15] = (uint8_t)(t->height >> 8);
    hdr[16] = 32; hdr[17] = 0x28;  /* 32 bpp, top-left origin, 8 alpha bits */
    fwrite(hdr, 1, 18, f);
    for (uint32_t i = 0; i < t->width * t->height; i++) {
        const uint8_t* p = t->rgba + 4 * i;
        uint8_t bgra[4] = {p[2], p[1], p[0], p[3]};
        fwrite(bgra, 1, 4, f);
    }
    fclose(f);
}

static void decode(uint8_t* out, const uint8_t* src, int fmt, uint32_t w, uint32_t h, const uint8_t* tlut, int tfmt);
/* a texture in guest memory as RGBA (menu art put together from the game's own pictures, char_slots.c) */
void gx_texture_decode_rgba(uint8_t* out, uint32_t addr, int fmt, uint32_t w, uint32_t h, uint32_t tlut, int tfmt) {
    decode(out, mem_phys(addr & 0x1FFFFFFFu), fmt, w, h, tlut ? mem_phys(tlut & 0x1FFFFFFFu) : NULL, tfmt);
}
static void decode(uint8_t* out, const uint8_t* src, int fmt, uint32_t w, uint32_t h, const uint8_t* tlut, int tfmt) {
    int bw = k_bw[fmt], bh = k_bh[fmt];
    uint32_t bx_n = (w + bw - 1) / bw, by_n = (h + bh - 1) / bh;
    const uint8_t* s = src;
    for (uint32_t by = 0; by < by_n; by++)
        for (uint32_t bx = 0; bx < bx_n; bx++) {
            if (fmt == 6) {  /* RGBA8: 32 bytes of AR pairs, then 32 bytes of GB pairs */
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < 4; x++) {
                        uint32_t px = bx * 4 + x, py = by * 4 + y;
                        int i = y * 4 + x;
                        if (px < w && py < h)
                            put(out + (py * w + px) * 4, s[2 * i + 1], s[32 + 2 * i], s[32 + 2 * i + 1], s[2 * i]);
                    }
                s += 64;
                continue;
            }
            if (fmt == 14) {  /* CMPR: four DXT1 sub-blocks, big-endian */
                for (int sb = 0; sb < 4; sb++, s += 8) {
                    uint16_t c0 = be16(s), c1 = be16(s + 2);
                    uint8_t pal[4][4];
                    from565(pal[0], c0);
                    from565(pal[1], c1);
                    if (c0 > c1) {
                        for (int k = 0; k < 3; k++) {
                            pal[2][k] = (uint8_t)((2 * pal[0][k] + pal[1][k]) / 3);
                            pal[3][k] = (uint8_t)((pal[0][k] + 2 * pal[1][k]) / 3);
                        }
                        pal[2][3] = pal[3][3] = 255;
                    } else {
                        for (int k = 0; k < 3; k++) pal[2][k] = (uint8_t)((pal[0][k] + pal[1][k]) / 2);
                        pal[2][3] = 255;
                        memset(pal[3], 0, 4);
                    }
                    for (int y = 0; y < 4; y++) {
                        uint8_t bits = s[4 + y];
                        for (int x = 0; x < 4; x++) {
                            uint32_t px = bx * 8 + (sb & 1) * 4 + x, py = by * 8 + (sb >> 1) * 4 + y;
                            if (px < w && py < h) memcpy(out + (py * w + px) * 4, pal[(bits >> (6 - 2 * x)) & 3], 4);
                        }
                    }
                }
                continue;
            }
            for (int y = 0; y < bh; y++)
                for (int x = 0; x < bw; x++) {
                    uint32_t px = bx * bw + x, py = by * bh + y;
                    uint8_t* o = out + (py * w + px) * 4;
                    int i = y * bw + x;
                    uint8_t tmp[4];
                    if (px >= w || py >= h) o = tmp;
                    switch (fmt) {
                    case 0: { uint32_t v = (s[i >> 1] >> ((i & 1) ? 0 : 4)) & 15; v *= 17; put(o, v, v, v, v); break; }
                    case 1: put(o, s[i], s[i], s[i], s[i]); break;
                    case 2: { uint32_t a = (s[i] >> 4) * 17, v = (s[i] & 15) * 17; put(o, v, v, v, a); break; }
                    case 3: put(o, s[2 * i + 1], s[2 * i + 1], s[2 * i + 1], s[2 * i]); break;
                    case 4: from565(o, be16(s + 2 * i)); break;
                    case 5: from5a3(o, be16(s + 2 * i)); break;
                    case 8: { uint32_t idx = (s[i >> 1] >> ((i & 1) ? 0 : 4)) & 15; from_tlut(o, be16(tlut + 2 * idx), tfmt); break; }
                    case 9: from_tlut(o, be16(tlut + 2 * s[i]), tfmt); break;
                    case 10: { uint32_t idx = be16(s + 2 * i) & 0x3FFF; from_tlut(o, be16(tlut + 2 * idx), tfmt); break; }
                    default: put(o, 255, 0, 255, 255); break;
                    }
                }
            s += 32;
        }
}

/* a guest texture in a format without palette, decoded to RGBA (shoes_gear.c builds its Player Entry art) */
void gx_decode_guest(uint8_t* out, uint32_t addr, int fmt, uint32_t w, uint32_t h) {
    decode(out, mem_phys(addr & GX_PHYS_MASK), fmt, w, h, NULL, 0);
}

static uint32_t g_last_tlut_src[0x400];  /* per TMEM TLUT slot: the RAM address last loaded there */
/* BP 0x64/0x65: copy a TLUT from RAM into TMEM */
void gx_texture_load_tlut(void) {
    uint32_t src = ((g_gx.bp[0x64] & 0xFFFFFF) << 5) & GX_PHYS_MASK;
    uint32_t tmem = (g_gx.bp[0x65] & 0x3FF) << 9, count = ((g_gx.bp[0x65] >> 10) & 0x7FF) * 32;
    if (tmem + count > sizeof g_tmem) count = (uint32_t)sizeof g_tmem - tmem;
    g_last_tlut_src[(tmem >> 9) & 0x3FF] = src;  /* for SR_TEXWATCH */
    /* the palette as it was when the game issued the load (gx_fifo.c), else RAM now */
    int gx_tlut_snapshot_copy(uint32_t v64, uint32_t v65, uint8_t* dst, uint32_t len);
    if (gx_tlut_snapshot_copy(g_gx.bp[0x64], g_gx.bp[0x65], g_tmem + tmem, count)) return;
    { extern int g_dff_active; void gx_dff_memory(uint32_t, uint32_t); if (g_dff_active) gx_dff_memory(src, count); }
    if (src + count <= GUEST_RAM_SIZE) memcpy(g_tmem + tmem, mem_phys(src), count);
}

void gx_texture_set_copy(uint32_t addr, uint32_t w, uint32_t h, int id) {
    for (int i = 0; i < g_ncopies; i++)
        if (g_copies[i].addr == addr) {
            if (g_copies[i].id != id) gx_frame_retire(g_copies[i].id);  /* replaced by a copy of another size */
            g_copies[i].w = w; g_copies[i].h = h; g_copies[i].id = id;
            return;
        }
    if (g_ncopies < MAX_COPIES) {
        g_copies[g_ncopies].addr = addr; g_copies[g_ncopies].w = w; g_copies[g_ncopies].h = h;
        g_copies[g_ncopies].id = id; g_ncopies++;
    }
}

/* 1 if the game copied the EFB to addr (any size) */
int gx_texture_is_copy(uint32_t addr) {
    for (int i = 0; i < g_ncopies; i++)
        if (g_copies[i].addr == addr) return 1;
    return 0;
}

/* the EFB copy target texture for (addr, w, h), creating it if needed */
int gx_texture_copy_target(uint32_t addr, uint32_t w, uint32_t h) {
    for (int i = 0; i < g_ncopies; i++)
        if (g_copies[i].addr == addr && g_copies[i].w == w && g_copies[i].h == h) {
            g_copies[i].seq++;  /* new contents */
            return g_copies[i].id;
        }
    GxTexture* t = new_texture(w, h, 1, NULL);
    gx_texture_set_copy(addr, w, h, t->id);
    return t->id;
}

/* Cached textures the game has not drawn with for a while are released, so the backend's texture
 * memory holds roughly the working set (the Switch's image pool is fixed). */
#define EVICT_AFTER 600     /* frames */
#define EVICT_PAL_AFTER 30  /* palette textures: an animated palette makes a new one every frame */
void gx_texture_new_frame(void) {
    g_frame++;
    fire_textures_frame();
    texpack_new_frame();
    if (g_frame % 16) return;
    int full = g_frame % 64 == 0;
    for (int i = 0; i < CACHE_SIZE; i++) {
        Entry* e = &g_cache[i];
        if (!e->valid || (!full && !e->pal)) continue;
        if (g_frame - e->frame > (e->pal ? EVICT_PAL_AFTER : EVICT_AFTER)) {
            gx_frame_retire(e->id);
            e->valid = 0;
        }
    }
}

/* the texture bound to texmap `map` by the current BP state; -1 if none */
/* Shadow's stock atlas uses separate solid 8x8 swatches for fur and skin. Check both swatches
 * before using the palette so even another 128px texture in the same model draw keeps its colors. */
static int recolor_shadow_atlas(uint8_t* rgba) {
    enum { WIDTH = SHADOW_ATLAS_SIZE, FUR_Y = SHADOW_FUR_Y, SKIN_Y = SHADOW_SKIN_Y };
    const uint8_t* fur = rgba + (FUR_Y * WIDTH + 4) * 4;
    const uint8_t* skin = rgba + (SKIN_Y * WIDTH + 4) * 4;
    if (fur[0] < 36 || fur[0] > 46 || fur[1] < 40 || fur[1] > 50 || fur[2] < 36 || fur[2] > 46 ||
        skin[0] < 250 || skin[1] < 202 || skin[1] > 212 || skin[2] < 79 || skin[2] > 89)
        return 0;
    for (unsigned y = 0; y < SHADOW_SWATCH_SIZE; y++) {
        for (unsigned x = 0; x < SHADOW_SWATCH_SIZE; x++) {
            uint8_t* gold = rgba + ((FUR_Y + y) * WIDTH + x) * 4;
            uint8_t* cream = rgba + ((SKIN_Y + y) * WIDTH + x) * 4;
            uint8_t* charcoal = rgba + ((SHADOW_CHARCOAL_Y + y) * WIDTH + SHADOW_PATCH_X + x) * 4;
            uint8_t* apricot = rgba + ((SHADOW_APRICOT_Y + y) * WIDTH + SHADOW_PATCH_X + x) * 4;
            gold[0] = 0xF5; gold[1] = 0xE6; gold[2] = 0xB8;
            cream[0] = 255; cream[1] = 252; cream[2] = 244;
            charcoal[0] = 0x14; charcoal[1] = 0x16; charcoal[2] = 0x19;
            apricot[0] = 0xF5; apricot[1] = 0xBB; apricot[2] = 0x91;
        }
    }
    /* Darken the red iris in its own atlas region. Keep the pupil, rim and pale reflections. */
    for (unsigned y = 0; y < 84; y++) {
        for (unsigned x = 0; x < 30; x++) {
            uint8_t* pixel = rgba + (y * WIDTH + x) * 4;
            unsigned red = pixel[0];
            if (red < 64 || red <= 2 * pixel[1] || red <= 2 * pixel[2]) continue;
            pixel[0] = (red * 0x9E + 127) / 255;
            pixel[1] = pixel[2] = (red * 0x1B + 127) / 255;
        }
    }
    return 1;
}

/* Sonic turned Super (GX_XR_SHADOW_COLORS = 1 while his model is drawn): blue becomes gold, the green iris red.
 * By hue, so it works on any of his textures; the rest keeps its colours. */
static void recolor_super(uint8_t* rgba, uint32_t pixels) {
    int rr_emerald_body(void);
    const int own_eyes = rr_emerald_body();  /* his own head is drawn: green is only on the shoes now, which stay as they are */
    for (uint32_t i = 0; i < pixels; i++) {
        uint8_t* c = rgba + 4 * i;
        const int r = c[0], g = c[1], b = c[2], hi = r > g ? (r > b ? r : b) : (g > b ? g : b), lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
        if (hi < 24 || (hi - lo) * 4 < hi) continue;   /* black, white and grey */
        if (b == hi) {
            const int v = 235 + hi * 20 / 255;           /* the legs beside the body of super-sonic/body.rrbody: its fur colour */
            const int w = lo * 60 / hi;
            c[0] = (uint8_t)v; c[1] = (uint8_t)(v * 95 / 100); c[2] = (uint8_t)(v * (20 + w) / 100);
        } else if (!own_eyes && g == hi && r * 10 < g * 8) {
            c[0] = (uint8_t)g; c[1] = (uint8_t)(r / 3); c[2] = (uint8_t)(b / 3);
        }
    }
}

/* The menu sheet can be replaced by a compressed HD texture. Read the
 * original CI4 letters through the current palette in that case. */
uint8_t* gx_mode_original_sheet(void) {
    uint32_t addr=((g_gx.bp[0x94]&0xffffff)<<5)&GX_PHYS_MASK;
    uint32_t palette=g_gx.bp[0x98], offset=(palette&0x3ff)<<9;
    if ((g_gx.bp[0x88]&0xffffff)!=0x87fdff || addr+512*256>GUEST_RAM_SIZE ||
        offset+32>sizeof g_tmem) return NULL;
    uint8_t* pixels=malloc(512*512*4);
    if (pixels) decode(pixels,mem_phys(addr),8,512,512,g_tmem+offset,(palette>>10)&3);
    return pixels;
}

int gx_texture_lookup(int map) {
    int hi = map >= 4, i = map & 3;
    uint32_t img0 = g_gx.bp[(hi ? 0xA8 : 0x88) + i], img3 = g_gx.bp[(hi ? 0xB4 : 0x94) + i];
    uint32_t tlutr = g_gx.bp[(hi ? 0xB8 : 0x98) + i];
    uint32_t w = (img0 & 0x3FF) + 1, h = ((img0 >> 10) & 0x3FF) + 1, fmt = (img0 >> 20) & 15;
    uint32_t addr = ((img3 & 0xFFFFFF) << 5) & GX_PHYS_MASK;
    for (int k = 0; k < g_ncopies; k++) {  /* render-to-texture result at this address */
        if (g_copies[k].addr != addr) continue;
        if (g_copies[k].w == w && g_copies[k].h == h) return g_copies[k].id;
        if (g_copies[k].w > w || g_copies[k].h > h) continue;
        /* sampled larger than the copy: the padded texture, refreshed when the copy changed */
        int p = 0;
        while (p < g_npadded && !(g_padded[p].addr == addr && g_padded[p].w == w && g_padded[p].h == h)) p++;
        if (p == g_npadded) {
            if (g_npadded == MAX_PADDED) break;
            GxTexture* t = new_texture(w, h, 1, NULL);
            g_padded[p].addr = addr; g_padded[p].w = w; g_padded[p].h = h; g_padded[p].id = t->id;
            g_padded[p].src = -1;
            g_npadded++;
        }
        if ((g_padded[p].src != g_copies[k].id || g_padded[p].seq != g_copies[k].seq) && g_nblits < 8) {
            g_blits[g_nblits].src = g_copies[k].id; g_blits[g_nblits].dst = g_padded[p].id;
            g_blits[g_nblits].w = g_copies[k].w; g_blits[g_nblits].h = g_copies[k].h;
            g_nblits++;
            g_padded[p].src = g_copies[k].id;
            g_padded[p].seq = g_copies[k].seq;
        }
        return g_padded[p].id;
    }
    uint32_t size = gx_texture_size((int)fmt, w, h);
    if (!size || addr + size > GUEST_RAM_SIZE) {
        static int logged;
        if (logged++ < 20) rt_log("[tex] map %d: no texture (fmt %u %ux%u at %08X)", map, fmt, w, h, addr);
        return -1;
    }
    const uint8_t* src = mem_phys(addr);
    const uint8_t* tlut = NULL;
    int tfmt = 0;
    uint32_t tlut_bytes = 0;
    if (fmt == 8 || fmt == 9 || fmt == 10) {
        uint32_t toff = (tlutr & 0x3FF) << 9;
        tfmt = (tlutr >> 10) & 3;
        tlut_bytes = fmt == 8 ? 32 : fmt == 9 ? 512 : 32768;
        if (toff + tlut_bytes > sizeof g_tmem) return -1;
        tlut = g_tmem + toff;
    }
    /* the palette is part of the identity: the game draws one texture with several palettes in a
     * frame (UI pieces recoloured); keyed without it, the second draw got the first one's colours
     * (the "already checked this frame" shortcut skipped the palette) */
    uint64_t th = tlut ? hash_bytes(tlut, tlut_bytes) * 31 : 0;
    {   /* SR_TEXWATCH=<hex address>: log the palette used each time that texture is looked up (debugging) */
        static int on = -1;
        static uint32_t wa;
        static int n;
        if (on < 0) { const char* e = getenv("SR_TEXWATCH"); on = e != NULL; wa = e ? (uint32_t)strtoul(e, NULL, 16) : 0; }
        if (on && addr == wa && tlut && n < 60) {
            n++;
            uint32_t toff = (tlutr & 0x3FF);
            rt_log("[texwatch] %08X field %u: tlut slot %03X loaded from %08X; entries %04X %04X %04X %04X %04X %04X %04X %04X ... [128] %04X [255] %04X",
                   addr, vi_field_count(), toff, g_last_tlut_src[toff], be16(tlut), be16(tlut + 2), be16(tlut + 4), be16(tlut + 6),
                   be16(tlut + 8), be16(tlut + 10), be16(tlut + 12), be16(tlut + 14), be16(tlut + 256), be16(tlut + 510));
        }
    }
    uint64_t key = (uint64_t)addr << 32 ^ (uint64_t)fmt << 28 ^ (uint64_t)w << 14 ^ h ^ ((uint64_t)tfmt << 62) ^
                   th * 0xD6E8FEB86659FD93ull;
    if (g_nsheet_painters && (fmt == 8 || fmt == 9) && w == 256 && h == 256) key ^= (uint64_t)g_sheet_gen * 0xA24BAED4963EE407ull;
    const int super_colors = g_gx.xf_reg[GX_XR_SHADOW_COLORS] == 1u && g_gx.xf_reg[GX_XR_RACER];
    if (super_colors) key ^= UINT64_C(5) << 60;
    const int shadow_colors = g_gx.xf_reg[GX_XR_SHADOW_COLORS] > 1u && w == SHADOW_ATLAS_SIZE && h == SHADOW_ATLAS_SIZE && !tlut;
    if (shadow_colors) key ^= UINT64_C(1) << 63;
    /* two-way set: slots i and i ^ 1 of a well-mixed index; a miss replaces the free or older one */
    uint64_t m = key * 0x9E3779B97F4A7C15ull;
    m = (m ^ (m >> 31)) * 0xBF58476D1CE4E5B9ull;
    m ^= m >> 29;
    Entry* e = &g_cache[m % CACHE_SIZE];
    Entry* e2 = &g_cache[(m % CACHE_SIZE) ^ 1];
    if (!(e->valid && e->key == key) &&
        ((e2->valid && e2->key == key) || (e->valid && (!e2->valid || e2->frame < e->frame))))
        e = e2;
    if (e->valid && e->key == key && e->frame == g_frame) return e->id;  /* already checked this frame */
    /* changed? a sampled hash every frame, the full hash every 16th frame (staggered): textures the
     * game rewrites in part are noticed within 16 frames */
    uint64_t hsh = hash_sampled(src, size) ^ th;
    if (e->valid && e->key == key && e->hash == hsh) {
        if (((g_frame + (uint32_t)(key >> 5)) & 15) || (hash_bytes(src, size) ^ th) == e->full) {
            if (e->pending) {
                uint32_t pw, ph;
                unsigned bc7 = 0;
                uint8_t* pixels = texpack_take(e->pending, &pw, &ph, &bc7);
                if (pixels) {
                    GxTexture* replacement = new_texture(pw, ph, 0, pixels);
                    replacement->bc7_levels = bc7;
                    replacement->game_w = w;
                    replacement->game_h = h;
                    forget_racer_tag(replacement->id);
                    if (gx_texture_is_racer_tag(e->id)) mark_racer_tag(replacement->id);
                    gx_frame_retire(e->id);
                    replacement->gen++;
                    e->id = replacement->id;
                    e->pending = NULL;
                }
            }
            e->frame = g_frame;
            return e->id;
        }
    }
    /* contents changed: a new texture (the render thread may still be uploading the old one from the
     * frame in flight); the old one is retired with this frame and freed by the backend after it */
    if (e->valid) gx_frame_retire(e->id);  /* changed, or another texture in this slot */
    GxTexture* t = NULL;
    void* pending = NULL;
    char pack_name[96];
    int pack = texpack_active();  /* texpack.c: Dolphin-format texture packs in mods, SR_DUMPTEX_DOLPHIN */
    if (g_nhost_images) {
        uint32_t pw, ph;
        uint8_t* px = host_image_copy(addr, (int)fmt, &pw, &ph);
        if (px) t = new_texture(pw, ph, 0, px);
    }
    if (pack && !t && !super_colors) {
        uint32_t mode0 = g_gx.bp[(hi ? 0xA0 : 0x80) + i];
        int has_tlut, mip = ((mode0 >> 5) & 3) != 0;  /* TexMode0 mipmap filter: Dolphin's "_m" */
        texpack_name(pack_name, sizeof pack_name, src, size, (int)fmt, w, h, mip, tlut, tlut_bytes, &has_tlut);
        uint32_t pw, ph;
        unsigned bc7 = 0;
        uint8_t* px = texpack_load(pack_name, has_tlut, &pw, &ph, &pending, &bc7);
        if (px) {
            t = new_texture(pw, ph, 0, px);
            t->bc7_levels = bc7;
            t->game_w = w;
            t->game_h = h;
        }
    }
    if (!t) {
        t = new_texture(w, h, 0, NULL);
        g_decoded++;
        g_decoded_bytes += (unsigned long long)w * h * 4;
        decode(t->rgba, src, (int)fmt, w, h, tlut, tfmt);
        if ((g_nsheet_patches || g_nsheet_painters) && (fmt == 8 || fmt == 9) && ((w == 256 && h == 256) || (w == 512 && h == 512))) {  /* the face and name sheets, the race HUD's */
            uint32_t mode0 = g_gx.bp[(hi ? 0xA0 : 0x80) + i];
            int has_tlut, mip = ((mode0 >> 5) & 3) != 0;
            char name[96];
            texpack_name(name, sizeof name, src, size, (int)fmt, w, h, mip, tlut, tlut_bytes, &has_tlut);
            for (int k = 0; k < g_nsheet_painters; k++)
                if (!strcmp(name, g_sheet_painters[k].name) && g_sheet_painters[k].paint) g_sheet_painters[k].paint(t->rgba, (int)w, (int)h);
            for (int k = 0; k < g_nsheet_patches; k++) {
                if (strcmp(name, g_sheet_patches[k].name) || !g_sheet_patches[k].rgba) continue;
                for (int y = 0; y < g_sheet_patches[k].h && g_sheet_patches[k].y + y < (int)h; y++)
                    memcpy(t->rgba + ((size_t)(g_sheet_patches[k].y + y) * w + (size_t)g_sheet_patches[k].x) * 4,
                           g_sheet_patches[k].rgba + (size_t)y * (size_t)g_sheet_patches[k].w * 4, (size_t)g_sheet_patches[k].w * 4);
            }
        }
        fire_texture_check(t);
        lv_texture_decoded(t);  /* game_levels.c: the HUD's Lv. 4 / Lv. 5 digits */
        dump_texture(t, (int)fmt, tfmt, addr);
        if (pack) texpack_dump(pack_name, t->rgba, w, h);
        if (super_colors) recolor_super(t->rgba, w * h);
        if (shadow_colors) t->shadow_atlas = recolor_shadow_atlas(t->rgba);
#if !defined(__SWITCH__) && !defined(__ANDROID__) && !defined(SR_IOS)
        /* This GX C8 atlas contains the stock countdown cells for this supported disc. */
        static int sharp_countdown = -1;
        if (sharp_countdown < 0) {
            const char* option = getenv("SR_SHARP_COUNTDOWN");
            sharp_countdown = option && atoi(option) == 1;
        }
        if (sharp_countdown && fmt == 9 && w == 512 && h == 512 &&
            texpack_xxh64(src, size) == 0x6e2a2924575e9af0ull)
            countdown_atlas_sharpen(t);
#endif
    }
    forget_racer_tag(t->id);
    if (w == 256 && h == 256 && fmt == 9 && netplay_no_cpus()) {  /* online only; C8 256x256 sheets are few */
        uint32_t mode0 = g_gx.bp[(hi ? 0xA0 : 0x80) + i];
        int has_tlut, mip = ((mode0 >> 5) & 3) != 0;
        char name[96];
        texpack_name(name, sizeof name, src, size, (int)fmt, w, h, mip, tlut, tlut_bytes, &has_tlut);
        if (!strcmp(name, "tex1_256x256_d8d7b29f19324bf2_843adf87433cfe86_9")) mark_racer_tag(t->id);
    }
    t->gen++;
    e->key = key;
    e->hash = hsh;
    e->full = hash_bytes(src, size) ^ th;
    e->id = t->id;
    e->valid = 1;
    e->pal = tlut != NULL;
    e->frame = g_frame;
    e->pending = pending;
    return t->id;
}
