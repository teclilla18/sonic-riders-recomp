/* Renderer interface: the guest side (gx_render.c, on whichever thread writes the GX FIFO) turns the
 * GX command stream into per-frame command lists; a backend (render_gl.c on the desktop, deko3d on the
 * Switch) executes them on its own render thread. Shading is done by one "ubershader" pair that reads
 * the raw XF/BP register state (GxUniforms), so the backend stays thin and the GLSL is shared. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GX_XR_TK 0x72        /* 1 while an object held by telekinesis is drawn (silver_tk.c): a cyan rim round it */
#define GX_XR_GRADE 0x73     /* a track's colour lift in races, 0 = none (gx.frag; bytes: saturation, contrast, brightness %, warmth %) */
#define GX_XR_MODE_ROW 0x74 /* Mode Select: normal, online, later row, cursor */
#define GX_XR_ENTRY_CARD 0x75  /* 1..8 card or 17..24 cursor */
#define GX_XR_RACER 0x76     /* 1 while a racer's model is drawn (rr_anim_draw .. _end): PC Modern lighting */
#define GX_XR_SHADOW_COLORS 0x77 /* guest object address for the generated Super Shadow variant */
#define GX_XR_VOTE 0x78     /* native Track Select vote: 0 off, else 0x80000000 | view generation (netplay.c) */
#define GX_XR_STANDINGS 0x79 /* native shared final results table */
#define GX_XR_ENTRY_PREVIEW 0x7A /* Player Entry character or board in a menu card */
#define GX_ENTRY_PREVIEW_PLACED 2u /* the authored Shoes preview uses its own card framing */
#define GX_ENTRY_PREVIEW_ORTHO 3u /* card-local orthographic Shoes preview */
#define GX_ENTRY_PREVIEW_AIR_SHOES 0x100u /* share the native card panel projection */
#define GX_ENTRY_PREVIEW_SEAT_SHIFT 2 /* one-based local seat in the upper bits */
#define GX_XR_HUD_SEAT 0x7B   /* host FIFO marker: 0 outside the personal solo HUD, else seat + 1 */
#define GX_HUD_HEAD_SEAT(v) ((v) >> 8 & 0x0Fu) /* + this << 8: the tag over the racer of player 5-8 (netplay.c online_head_tag) */
#define GX_HUD_SEAT_QUARTER 0x10u /* + this: placed from the racer's split view (netplay.c online_racer_tag) */
#define GX_HUDTASK_MAP 2u         /* XF 0x1078: drawn by the course map's task (gx_fifo.c gx_hudtask_check, rooms of two) */
#define GX_HUD_REAR_ICON 0x20u    /* + this: a rear-view icon, laid out on its view's ruler (netplay.c hud_rear_icon) */
#define EFB_WIDTH 640
#define EFB_HEIGHT 528

/* Wide screen modes (settings_wide_k): two unused XF registers of each state carry the frame's EFB
 * width factor k (float bits; 0 or 1 = the original 640) and flags, for the backends (viewport,
 * scissor and copy X times k) and the vertex shader (gx.vert: 2D kept at 4:3 in the middle). A third
 * carries the field of view setting. The game's writes to them are ignored (gx_fifo.c). */
#define GX_XR_ASPECT 0x7C     /* game camera k / this screen's k (float bits; 0 or 1 = none): gx.vert narrows the
                               * perspective views when the room's camera is wider than this screen (online) */
#define GX_XR_FOV 0x7D        /* field of view scale (float bits; 0 or 1 = the game's): gx.vert */
#define GX_XR_WIDE_K 0x7E
#define GX_XR_WIDE_FLAGS 0x7F
#define GX_WIDE_HUD_43 1u     /* orthographic draws placed per draw (gx_render.c wide_anchor), not stretched */
#define GX_WIDE_HUD_EDGES 2u  /* ... and those left or right of the middle moved to that screen edge */
/* per draw, in every vertex's nrm[3] (gx.vert): 4:3 in the middle, moved to the left / right edge, or
 * stretched to the width (draws spanning the whole width: fades, backgrounds, screen effects) */
enum { GX_ANCHOR_MIDDLE, GX_ANCHOR_LEFT, GX_ANCHOR_RIGHT, GX_ANCHOR_STRETCH };

/* one decoded vertex: raw attributes as floats (the XF stage runs in the vertex shader) */
typedef struct GxVertex {
    float pos[4];      /* xyz, w = position/normal matrix index (row address / 4... see gx_render.c) */
    float nrm[4];      /* xyz, w unused */
    float col[2][4];   /* color0, color1 (RGBA 0..1); white when the vertex has none */
    float tex[8][2];   /* texture coordinates 0..7 */
    float tmtx[8];     /* texture matrix index per coordinate */
} GxVertex;

/* XF memory 0x000-0x67F (matrices, lights) as chunks of 64 words: each frame keeps a pool of chunk
 * copies (GxFrame.xchunks); a state names the pool entry of each chunk (GxUniforms.xtab), so a state
 * change copies only the chunks the game rewrote. */
#define GX_XFM_CHUNK 64
#define GX_XFM_CHUNKS 26

/* the register state the shaders read, std140-compatible (uniform buffer binding 0); a new one only
 * when a BP or XF register changed */
typedef struct GxUniforms {
    uint32_t bp[256];         /* BP registers */
    uint32_t xfr[128];        /* XF registers 0x1000-0x107F */
    uint32_t konst[8];        /* TEV konstant colors (raw BP values) */
} GxUniforms;

/* the XF memory chunk table (uniform buffer binding 1, vertex stage): pool index of chunk i; a new one
 * whenever the game loaded matrices or lights, typically once per object */
typedef struct GxXTab {
    uint32_t xtab[32];        /* GX_XFM_CHUNKS used */
} GxXTab;

/* GXC_TEXBLIT: copy[0] source texture (an EFB copy), copy[1] destination (an EFB-copy texture of the size
 * the game samples it at), copy[2]/copy[3] the source's size in EFB pixels: into the destination's top
 * left corner (gx_texture.c gx_texture_lookup) */
enum { GXC_STATE, GXC_DRAW, GXC_COPY, GXC_PRESENT, GXC_TEXBLIT };
enum { GXP_TRIANGLES, GXP_LINES, GXP_POINTS };

typedef struct GxCmd {
    uint8_t type;
    uint8_t prim;             /* GXC_DRAW: GXP_* */
    uint16_t pad;
    uint32_t a, b;            /* DRAW: first index, index count. STATE: uniforms index, chunk table index */
    int32_t tex[8];           /* DRAW: texture ids per texmap (-1: none) */
    uint32_t copy[13];        /* COPY: see gx_render.c efb_copy */
} GxCmd;

/* a decoded texture, created on the guest side, uploaded by the backend */
/* Swatches in the generated Shadow atlas, in texels. */
enum { SHADOW_ATLAS_SIZE = 128, SHADOW_FUR_Y = 96, SHADOW_SWATCH_SIZE = 8,
       SHADOW_SKIN_Y = 112, SHADOW_PATCH_X = 44, SHADOW_CHARCOAL_Y = 64,
       SHADOW_APRICOT_Y = 72 };

typedef struct GxTexture {
    int id;
    uint32_t width, height;
    uint32_t game_w, game_h;  /* the size the game gave it: a texture pack's picture is larger. What recognises a sheet asks this */
    uint8_t* rgba;            /* width*height*4, owned by the cache; NULL for EFB-copy targets */
    int is_copy;              /* render target filled by an EFB copy */
    int is_replacement;       /* texture pack replacement */
    int shadow_atlas;         /* carries the generated Super Shadow swatches */
    uint32_t gen;             /* bumped when the pixels change (backend re-uploads) */
    unsigned bc7_levels;      /* nonzero: rgba owns BC7 blocks, largest mip first (Windows GL) */
} GxTexture;

typedef struct GxFrame {
    GxCmd* cmds; uint32_t ncmds, cap_cmds;
    GxVertex* verts; uint32_t nverts, cap_verts;     /* each decoded vertex once */
    uint32_t* idx; uint32_t nidx, cap_idx;           /* triangle/line/point lists (quads, strips, fans expanded) */
    GxUniforms* unis; uint32_t nunis, cap_unis;
    uint32_t* xchunks; uint32_t nxchunks, cap_xchunks;  /* XF memory chunk copies (GX_XFM_CHUNK words) */
    GxXTab* xtabs; uint32_t nxtabs, cap_xtabs;
    int* retired; uint32_t nretired, cap_retired;  /* texture ids to free after this frame */
    float wide_k;                                  /* EFB width factor of this frame (settings_wide_k) */
    unsigned picture_tick;                         /* PC effect time before interpolation */
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)  /* the optional sky panoramas: SDL platforms (2026-12-18) */
    float sky_basis[9];                              /* view rotation for the optional panorama */
    int sky_view;
#endif
    unsigned char stage;                           /* per-track PC picture adjustment */
    int in_race;                                   /* the game is in a race (PC bloom: races only) */
    float shock;                                   /* a rail boost's shockwave across the picture: 0..1, below 0 = none */
    float speed_blur;                              /* PC speed blur amount 0..~1.4 this frame (0 = none) */
    int has_sun; float sun[4], sun_l2;
    float ambient;                                 /* PC night test: brightness of the lit draws' ambient (0 = none) */                     /* PC sun rays: a far light of a lit 3D draw (eye space, unit) +
                                                    * its colour's brightness 0..1 */
} GxFrame;

/* backend (render_gl.c / render_deko.c) */
extern volatile int g_render_counts_fps;      /* the backend reports the presented rate */
int gx_online_picture_limit(int pc_cap);      /* local cap while the online game keeps its simulation clock */
int gx_take_display_copy(int limit);          /* the render thread only; EFB work is never skipped */
void render_start(void);                      /* creates the window and the render thread */
void render_submit(GxFrame* f);               /* hands a finished frame over; blocks while the
                                                 previous one is still being drawn */
GxFrame* render_take_free_frame(void);        /* an empty frame to fill */
/* A backend with a fixed room per picture (Vulkan, deko3d) keeps points and index lists in one buffer of `room` bytes:
 * how many of the picture's points go in (all of them, beside the lists, when they fit), and whether a draw has all of
 * its points there. A picture over the limit loses the draws at its end, not everything: Blaze's burning flight figure
 * took a phone's pictures just over it, nothing was drawn at all and the screen was the sky's blue (players, 2026-12-27).
 * SR_VERTROOM=<points> (tests): a smaller room. */
uint32_t gx_points_fit(const GxFrame* f, uint32_t room);
int gx_draw_fits(const GxFrame* f, const GxCmd* c, uint32_t npoints);
GxTexture* gx_texture_get(int id);            /* backend side lookup */
void gx_texture_free(int id);                 /* backend: a retired texture is no longer in use */
int render_poll_quit(void);

#ifdef __cplusplus
}
#endif
