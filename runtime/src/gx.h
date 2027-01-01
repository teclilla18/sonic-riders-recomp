/* GX (Flipper graphics) state as seen through the command stream (gx_fifo.c), and the renderer
 * interface it feeds. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* RAM addresses in GX registers (texture images, TLUT sources, copy destinations) are physical: the
 * hardware ignores the bits above them. Sonic Riders sets bit 27 in some TLUT loads (088B6AC0 for
 * 008B6AC0): unmasked, the load was skipped as out of range and the texture got a stale palette
 * (the rainbow trick-rank letters). Dolphin masks the same way. */
#define GX_PHYS_MASK 0x01FFFFFFu

typedef struct GxState {
    uint32_t cp[256];         /* CP registers (VCD, VAT, array bases/strides, matrix indices) */
    uint32_t bp[256];         /* BP registers (24-bit values) */
    uint32_t bp_mask;
    uint32_t konst[8];        /* TEV konstant colors: BP 0xE0-0xE7 written with bit 23 set */
    uint32_t xf_mem[0x1000];  /* XF memory: position/normal/texture/post matrices, lights */
    uint32_t xf_reg[0x100];   /* XF registers 0x1000-0x10FF */
    uint32_t xfm_dirty;       /* XF memory chunks (64 words, GX_XFM_CHUNKS of them) changed since read */
    int regs_dirty;           /* a BP or XF register (or konst) was written since the last state snapshot */
    unsigned long long fifo_bytes, draws;
    unsigned bad_logged;
} GxState;

extern GxState g_gx;

void gx_init(void);
int gx_async(void);
void gx_pipe_idle(void);  /* flush the write-gather buffer: the game thread goes idle */  /* the FIFO is parsed on the GP thread (gx_fifo.c) */
int gx_vertex_size(int vat);

/* gx_fifo.c: device side */
void gx_pipe_write(uint32_t v, int size);
uint32_t gx_cp_read(uint32_t off, int size);
void gx_cp_write(uint32_t off, uint32_t v, int size);
uint32_t gx_pe_read(uint32_t off, int size);
void gx_pe_write(uint32_t off, uint32_t v, int size);
uint32_t gx_pi_read(uint32_t off, int size);
void gx_pi_write(uint32_t off, uint32_t v, int size);

/* renderer hooks (gx_render*.c) */
void gx_draw(int prim, int vat, uint32_t count, const uint8_t* vertices, uint32_t vertex_size);
/* Host-only XF command carrying a racer-to-view matrix and the race step. */
#define GX_XF_AIR_SHOE 0x10FDu
void gx_air_shoe(const float* transform, unsigned side, const float* bend);
void gx_draw_air_shoe(const uint32_t* transform, unsigned side, const uint32_t* bend);
#define GX_XF_BOOST_AURA 0x10FEu
#define GX_XF_TK_POINT 0x10FAu      /* where an object held by telekinesis is, in a view's space (silver_tk.c) */
void gx_tk_point(unsigned slot, unsigned total, const float* at);
void gx_draw_tk_point(unsigned slot, unsigned total, const uint32_t* at);
#define GX_XF_CUSTOM_POSE 0x10FBu   /* the base racer's live skeleton for an added character that follows it */
#define GX_XF_CUSTOM_RACER 0x10FCu  /* an added character drawn from its own model (gx_custom_racer.h) */
void gx_custom_racer(const float* board, const float* ground, unsigned racer, int anim_id, float time);
void gx_custom_racer_blend(const float* board, const float* ground, unsigned racer, int anim_id, float time, int anim_from,
                           float phase_from, float phase, float weight);
void gx_boost_aura(const float* transform, uint32_t step, unsigned racer, int gold, unsigned flags);
void gx_draw_boost_aura(const uint32_t* transform, uint32_t step, unsigned racer, int gold, unsigned flags);
void gx_shadow_colors(uint32_t object);
void gx_racer_tag(unsigned on);  /* the draws of a racer's model (PC Modern character lighting) */
void gx_bp_written(uint32_t reg, uint32_t value);  /* e.g. EFB copies (0x52), texture loads */

#ifdef __cplusplus
}
#endif
