#pragma once

#include <stdint.h>

/* Local preview transport shared by the game worker and the Windows launcher. */
#define MODKIT_PREVIEW_MAGIC 0x31504d52u /* RMP1 */
#define MODKIT_MAX_VERTICES 500000u
#define MODKIT_MAX_TEXTURES 256u

typedef struct {
    uint32_t magic;
    uint32_t meshes;
    uint32_t textures;
} ModkitPreviewHeader;

typedef struct {
    uint32_t width, height;
} ModkitPreviewTexture;

typedef struct {
    uint32_t vertices;
    int32_t texture;
    uint32_t alpha;
} ModkitPreviewMesh;

typedef struct {
    float position[3], normal[3], uv[2];
} ModkitPreviewVertex;
