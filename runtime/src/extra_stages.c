/* Stages beyond the game's own (docs/notes/zg-tracks.md).
 *
 * SR_RACELOG=<steps> (tests): every <steps> race steps one [race] line with every racer's place, speed, course segment,
 * lap and state, to see where the game's own racers get stuck on a converted stage. */
#include "runtime.h"
#include "ppc.h"
#include <stdio.h>
#include <stdlib.h>

#define RACER(i) (0x81A0D740u + 0x1080u * (uint32_t)(i))
enum { SCENE_STEP = 0x8021BB64 };

static float guest_f32(uint32_t a) { union { uint32_t u; float f; } v = {ld32(a)}; return v.f; }

/* once per picture of a race (gx_render.c) */
void extra_stages_frame(void) {
    static int every = -1;
    static uint32_t last;
    if (every < 0) { const char* e = getenv("SR_RACELOG"); every = e ? atoi(e) : 0; }
    if (every <= 0) return;
    const uint32_t step = ld32(SCENE_STEP);
    if (step / (uint32_t)every == last) return;
    last = step / (uint32_t)every;
    char line[900];
    int n = 0;
    for (int i = 0; i < 8; i++) {
        const uint32_t r = RACER(i);
        n += snprintf(line + n, sizeof line - (size_t)n, " | %d %.0f,%.0f,%.0f v%.0f s%u l%u st%u", i, guest_f32(r + 0x1E4), guest_f32(r + 0x1E8),
                      guest_f32(r + 0x1EC), guest_f32(r + 0xAAC) * 216.0f, ld16(r + 0x5E6), ld8(r + 0x102B), ld8(r + 0x1034));
    }
    rt_log("[race] %u%s", step, line);
}
