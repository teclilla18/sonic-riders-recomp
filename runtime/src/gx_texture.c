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
    t->width = w;
    t->height = h;
    t->is_copy = is_copy;
    t->is_replacement = pixels != NULL;
    if (!is_copy) t->rgba = pixels ? pixels : malloc((size_t)w * h * 4);
    g_tex[id] = t;
    return t;
}

/* Ownership of the decoded pixels transfers to GX. */
int gx_texture_from_rgba(uint32_t w, uint32_t h, uint8_t* rgba) {
    return new_texture(w, h, 0, rgba)->id;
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
uint8_t* texpack_load(const char* name, int has_tlut, uint32_t* w, uint32_t* h, void** pending);
uint8_t* texpack_take(void* pending, uint32_t* w, uint32_t* h);
void texpack_new_frame(void);
void texpack_dump(const char* name, const uint8_t* rgba, uint32_t w, uint32_t h);

/* The racer tag sheet (the "1P"-"4P" / "COM" tags over the racers; Dolphin name
 * tex1_256x256_d8d7b29f19324bf2_843adf87433cfe86_9, the file GXSRTE blanks). Its texture ids, so the one-picture
 * online view can leave the tags out: the game places them per split-screen quarter (gx_render.c solo_camera_frame). */
#define TAG_IDS 8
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

#ifdef SR_LINUX_VK
/* SBC Vulkan: the game's own mip chain. A texture whose TexMode0 has a mip filter keeps its smaller levels right
 * after level 0 in memory (each one half the size, block-padded); TexMode1's max LOD (u4.4) says how many are used.
 * Dolphin's rule: (max_lod + 15) / 16 + 1 levels, at most log2(max(w, h)) + 1. The backend samples them with the
 * game's mip filter, LOD bias and min/max LOD. SR_NO_MIPMAP=1: level 0 only, as before. */
static uint32_t mip_levels(uint32_t mode0, uint32_t mode1, uint32_t w, uint32_t h) {
    static int off = -1;
    if (off < 0) {
        const char* e = getenv("SR_NO_MIPMAP");
        off = e && atoi(e) > 0;
    }
    if (off || !((mode0 >> 5) & 3)) return 1;
    uint32_t n = (((mode1 >> 8) & 0xFF) + 15) / 16 + 1, m = w > h ? w : h, most = 1;
    while (m > 1) m >>= 1, most++;
    return n < most ? n : most;
}
static uint32_t mip_bytes(int fmt, uint32_t w, uint32_t h, uint32_t levels) {  /* the whole chain in guest memory */
    uint32_t total = 0;
    for (uint32_t l = 0; l < levels; l++)
        total += gx_texture_size(fmt, w >> l ? w >> l : 1, h >> l ? h >> l : 1);
    return total;
}
/* levels 1.. decoded after level 0 (already in t->rgba) */
static void mip_decode(GxTexture* t, const uint8_t* src, int fmt, uint32_t levels, const uint8_t* tlut, int tfmt) {
    size_t px = 0;
    for (uint32_t l = 0; l < levels; l++) {
        uint32_t lw = t->width >> l, lh = t->height >> l;
        px += (size_t)(lw ? lw : 1) * (lh ? lh : 1);
    }
    uint8_t* rgba = realloc(t->rgba, px * 4);
    if (!rgba) return;
    t->rgba = rgba;
    size_t out = (size_t)t->width * t->height * 4;
    src += gx_texture_size(fmt, t->width, t->height);
    for (uint32_t l = 1; l < levels; l++) {
        uint32_t lw = t->width >> l ? t->width >> l : 1, lh = t->height >> l ? t->height >> l : 1;
        decode(rgba + out, src, fmt, lw, lh, tlut, tfmt);
        out += (size_t)lw * lh * 4;
        src += gx_texture_size(fmt, lw, lh);
    }
    t->levels = levels;
}

/* SBC Vulkan: CMPR kept compressed. CMPR is DXT1 in 8x8 tiles of four 4x4 sub-blocks, big-endian colours and
 * 2-bit indices first pixel in the high bits; BC1 is the same block in raster order, little-endian, first pixel in
 * the low bits. Only a reorder: the GPU interpolates the palette (1/3 and 2/3, or 1/2 and transparent black when
 * c0 <= c1, as decode() does). 8x less texture memory and bandwidth, no RGBA decode. The backend says whether it
 * samples BC1 (vk_tex_bc1_ok); SR_NO_BC1=1: RGBA as before. */
int vk_tex_bc1_ok(void);  /* platform/linux/render_vk.c */
static int bc1_on(void) {
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("SR_NO_BC1");
        on = !(e && atoi(e) > 0);
    }
    return on && vk_tex_bc1_ok();
}
static uint32_t bc1_bytes(uint32_t w, uint32_t h) { return ((w + 3) / 4) * ((h + 3) / 4) * 8; }
static uint8_t* bc1_level(uint8_t* out, const uint8_t* src, uint32_t w, uint32_t h) {
    uint32_t bx_n = (w + 3) / 4, by_n = (h + 3) / 4, tiles_w = (w + 7) / 8;
    for (uint32_t by = 0; by < by_n; by++)
        for (uint32_t bx = 0; bx < bx_n; bx++, out += 8) {
            const uint8_t* s = src + (((by >> 1) * tiles_w + (bx >> 1)) * 4 + (by & 1) * 2 + (bx & 1)) * 8;
            uint32_t idx;
            memcpy(&idx, s + 4, 4);
            idx = ((idx & 0x33333333u) << 2) | ((idx >> 2) & 0x33333333u);  /* reverse the four 2-bit fields of */
            idx = ((idx & 0x0F0F0F0Fu) << 4) | ((idx >> 4) & 0x0F0F0F0Fu);  /* each byte (row) */
            out[0] = s[1]; out[1] = s[0]; out[2] = s[3]; out[3] = s[2];
            memcpy(out + 4, &idx, 4);
        }
    return out;
}
/* t->rgba becomes the BC1 chain of `levels` levels (CMPR source, block-padded levels one after another) */
static void bc1_convert(GxTexture* t, const uint8_t* src, uint32_t levels) {
    uint32_t total = 0;
    for (uint32_t l = 0; l < levels; l++)
        total += bc1_bytes(t->width >> l ? t->width >> l : 1, t->height >> l ? t->height >> l : 1);
    uint8_t* blocks = malloc(total);
    if (!blocks) return;  /* stays RGBA (level 0 decoded, or the chain) */
    uint8_t* o = blocks;
    for (uint32_t l = 0; l < levels; l++) {
        uint32_t lw = t->width >> l ? t->width >> l : 1, lh = t->height >> l ? t->height >> l : 1;
        o = bc1_level(o, src, lw, lh);
        src += gx_texture_size(14, lw, lh);
    }
    free(t->rgba);
    t->rgba = blocks;
    t->levels = levels;
    t->bc1 = 1;
}
#endif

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
#ifdef SR_RPI4
#include "platform/linux/rpi4_texkeep.h"  /* static palette textures keep EVICT_AFTER (SR_NO_TEXKEEP=1: as below) */
#endif
void gx_texture_new_frame(void) {
    g_frame++;
    texpack_new_frame();
    if (g_frame % 16) return;
    int full = g_frame % 64 == 0;
    for (int i = 0; i < CACHE_SIZE; i++) {
        Entry* e = &g_cache[i];
        if (!e->valid || (!full && !e->pal)) continue;
#ifdef SR_RPI4
        if (e->pal && texkeep_keep(i, e, g_frame - e->frame)) continue;
#endif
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
    uint32_t levels = 1, chain = size;  /* chain: bytes hashed (level 0, or the whole mip chain) */
#ifdef SR_LINUX_VK
    levels = mip_levels(g_gx.bp[(hi ? 0xA0 : 0x80) + i], g_gx.bp[(hi ? 0xA4 : 0x84) + i], w, h);
    if (levels > 1) chain = mip_bytes((int)fmt, w, h, levels);
    if (levels > 1 && addr + chain > GUEST_RAM_SIZE) levels = 1, chain = size;
#endif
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
    const int shadow_colors = g_gx.xf_reg[GX_XR_SHADOW_COLORS] && w == SHADOW_ATLAS_SIZE && h == SHADOW_ATLAS_SIZE && !tlut;
    if (shadow_colors) key ^= UINT64_C(1) << 63;
    if (shadow_colors) levels = 1, chain = size;  /* recoloured in level 0 only */
    if (levels > 1) key ^= (uint64_t)levels * 0x6A09E667F3BCC909ull;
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
    uint64_t hsh = hash_sampled(src, chain) ^ th;
    if (e->valid && e->key == key && e->hash == hsh) {
        if (((g_frame + (uint32_t)(key >> 5)) & 15) || (hash_bytes(src, chain) ^ th) == e->full) {
            if (e->pending) {
                uint32_t pw, ph;
                uint8_t* pixels = texpack_take(e->pending, &pw, &ph);
                if (pixels) {
                    GxTexture* replacement = new_texture(pw, ph, 0, pixels);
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
    if (pack) {
        uint32_t mode0 = g_gx.bp[(hi ? 0xA0 : 0x80) + i];
        int has_tlut, mip = ((mode0 >> 5) & 3) != 0;  /* TexMode0 mipmap filter: Dolphin's "_m" */
        texpack_name(pack_name, sizeof pack_name, src, size, (int)fmt, w, h, mip, tlut, tlut_bytes, &has_tlut);
        uint32_t pw, ph;
        uint8_t* px = texpack_load(pack_name, has_tlut, &pw, &ph, &pending);
        if (px) t = new_texture(pw, ph, 0, px);
    }
    if (!t) {
        t = new_texture(w, h, 0, NULL);
        g_decoded++;
        g_decoded_bytes += (unsigned long long)w * h * 4;
#ifdef SR_LINUX_VK
        t->gx_fmt = 1 + (fmt | (uint32_t)tfmt << 4);
        /* BC1 only where nothing reads or edits the RGBA after the decode: no pack dump, SR_DUMPTEX or Shadow
         * recolour; a 512x512 one is decoded first for the HUD check below and kept RGBA if that edited it */
        static int dump = -1;
        if (dump < 0) dump = getenv("SR_DUMPTEX") != NULL;
        int bc1 = fmt == 14 && !pack && !dump && !shadow_colors && bc1_on();
        if (bc1 && !(w == 512 && h == 512)) bc1_convert(t, src, levels);
        if (!t->bc1) {
            decode(t->rgba, src, (int)fmt, w, h, tlut, tfmt);
            if (levels > 1) mip_decode(t, src, (int)fmt, levels, tlut, tfmt);
            uint64_t before = bc1 ? hash_bytes(t->rgba, (size_t)w * h * 4) : 0;
            lv_texture_decoded(t);  /* game_levels.c: the HUD's Lv. 4 / Lv. 5 digits */
            if (bc1 && hash_bytes(t->rgba, (size_t)w * h * 4) == before) bc1_convert(t, src, levels);
        }
#else
        decode(t->rgba, src, (int)fmt, w, h, tlut, tfmt);
        lv_texture_decoded(t);  /* game_levels.c: the HUD's Lv. 4 / Lv. 5 digits */
#endif
        dump_texture(t, (int)fmt, tfmt, addr);
        if (pack) texpack_dump(pack_name, t->rgba, w, h);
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
    e->full = hash_bytes(src, chain) ^ th;
    e->id = t->id;
    e->valid = 1;
    e->pal = tlut != NULL;
    e->frame = g_frame;
    e->pending = pending;
#ifdef SR_RPI4
    texkeep_made((int)(e - g_cache), g_frame);
#endif
    return t->id;
}
