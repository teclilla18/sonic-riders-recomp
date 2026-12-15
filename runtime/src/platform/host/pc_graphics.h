/* Private ABI for the optional Windows graphics module. Render thread only.
 * The host fills the first three shared GL textures before submitting. */
#pragma once
#include <stdint.h>
#define RR_GRAPHICS_ABI 2
typedef struct {
    uint32_t abi, mode, w, h, ow, oh, reset;
    uint32_t textures[5];  /* linear RGBA16F, RG16F motion, R32F depth, RGBA16F result, R8 reactive mask
                            * (1 = see-through effect: trust this picture, not the history) */
    float jitter[2], milliseconds;
    float projection[4], depth[4], sun[4]; /* sun.w < 0 requests volumetric sunlight */
    float shadows, ao;
    const float* triangles;  /* tightly packed eye-space xyz triples */
    uint32_t count;
    void (*log)(const char*, ...);
} RrPicture;

typedef int (*RrGraphics)(RrPicture*, int submit);
