/* Zero Gravity's Course Select behind R in Track Select (zg_menu.c): what the drawing (gx_zg_menu.h) gets each picture. */
#pragma once
#include <stdint.h>

typedef struct { float x, y, u, v; uint8_t c[4]; } ZgVertex;        /* 640 x 480, y down */
typedef struct { int tex; uint32_t first, count; int wide; } ZgBatch; /* tex: gx_texture_get's number; wide: over the whole screen, sides too */
typedef struct { const ZgVertex* v; const ZgBatch* b; uint32_t nb; } ZgPicture;

int zg_menu_picture(ZgPicture* out);     /* once a picture, 1 = there is something to draw */
int zg_menu_there(void);                 /* worth looking for pieces in this frame at all */
void zg_menu_button(int k, int tex, float u0, float v0, float u1, float v1);  /* the game's own picture of A (0), B (1) or R (2) */
