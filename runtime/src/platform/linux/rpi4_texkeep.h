/* rpi4_texkeep.h: palette textures in use for more than one frame keep the normal eviction age on the Raspberry Pi 4
 * build (SR_RPI4; included by gx_texture.c only, after the cache and the eviction ages).
 *
 * A palette texture the game has not drawn with for EVICT_PAL_AFTER (30) frames is released, because an animated
 * palette makes a new texture (a new key) every frame. Static palette textures were released too and decoded again
 * with the same contents when the game came back to them (Metal City replay, 2026-12-16: 850 reloads of identical
 * contents in 23,581 frames). The HUD atlas (512x512 C8, decoded and then given the Lv. 4/5 digits) took 13.7 ms on
 * the GP thread at every race start after the first; a 512x256 C8 one was decoded again 25 times, 1.3-1.7 ms each.
 *
 * Here a palette entry drawn with on a frame after the one that made it is static: it keeps EVICT_AFTER (600) like
 * the other textures. An animated palette's texture is used on its own frame only and still goes after 30 frames.
 * Pixels are the same either way (the key and the hashes still decide when a texture is made again).
 *
 * SR_NO_TEXKEEP=1: as before, every palette texture after 30 frames. */
#ifndef RPI4_TEXKEEP_H
#define RPI4_TEXKEEP_H
#include <stdint.h>
#include <stdlib.h>

static uint32_t g_texkeep_born[CACHE_SIZE];  /* GX thread: the frame that made each cache entry's texture */
static int g_texkeep_on = -1;                /* -1: SR_NO_TEXKEEP not read yet */

static inline int texkeep_on(void) {
    if (g_texkeep_on < 0) {
        const char* v = getenv("SR_NO_TEXKEEP");
        g_texkeep_on = !(v && atoi(v) == 1);
    }
    return g_texkeep_on;
}
/* a new texture in cache entry i */
static inline void texkeep_made(int i, uint32_t frame) { g_texkeep_born[i] = frame; }
/* palette entry i, unused for `idle` frames: keep it (static palette, younger than EVICT_AFTER)? */
static inline int texkeep_keep(int i, const Entry* e, uint32_t idle) {
    return texkeep_on() && e->frame != g_texkeep_born[i] && idle <= EVICT_AFTER;
}
#endif
