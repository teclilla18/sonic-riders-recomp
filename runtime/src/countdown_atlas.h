/* Optional PC countdown artwork. The guest still selects and animates each cell. */
#ifndef COUNTDOWN_ATLAS_H
#define COUNTDOWN_ATLAS_H

#include <math.h>

static float countdown_segment_distance(float x, float y, const float line[4]) {
    const float dx = line[2] - line[0], dy = line[3] - line[1];
    const float along = ((x - line[0]) * dx + (y - line[1]) * dy) / (dx * dx + dy * dy);
    const float t = fminf(1.0f, fmaxf(0.0f, along));
    return hypotf(x - line[0] - t * dx, y - line[1] - t * dy);
}

/* Draw a new, angular score-display face into the six existing integer cells.
 * Other atlas pixels remain the unpacked game pixels, including the hundredths. */
static void countdown_atlas_sharpen(GxTexture* tex) {
    enum { SOURCE = 512, SIDE = 1024, TOP = 212, LEFT = 464, CELL_H = 50 };
    static const float strokes[7][4] = {
        {14, 7, 34, 7}, {38, 11, 38, 21}, {38, 29, 38, 39},
        {14, 43, 34, 43}, {10, 29, 10, 39}, {10, 11, 10, 21}, {14, 25, 34, 25}
    };
    static const unsigned char digits[6] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d};
    uint8_t* pixels = realloc(tex->rgba, (size_t)SIDE * SIDE * 4);
    if (!pixels) return;

    /* Expand backwards since source and destination share their allocation. */
    for (int y = SIDE - 1; y >= 0; y--)
        for (int x = SIDE - 1; x >= 0; x--) {
            const size_t old = (size_t)((y / 2) * SOURCE + x / 2) * 4;
            const size_t dst = (size_t)(y * SIDE + x) * 4;
            memmove(pixels + dst, pixels + old, 4);
        }

    for (int y = 2 * TOP; y < SIDE; y++)
        for (int x = 2 * LEFT; x < SIDE; x++) {
            const int row = y - 2 * TOP;
            const int digit = 5 - row / (2 * CELL_H);
            const float px = (x - 2 * LEFT + 0.5f) / 2.0f;
            const float py = (row % (2 * CELL_H) + 0.5f) / 2.0f;
            const float sample_x = digit == 1 ? px + 14.0f : px;
            float distance = 100.0f;
            for (int j = 0; j < 7; j++)
                if (digits[digit] & (1u << j))
                    distance = fminf(distance, countdown_segment_distance(sample_x, py, strokes[j]));
            uint8_t* rgba = pixels + (size_t)(y * SIDE + x) * 4;
            const float edge = fminf(1.0f, fmaxf(0.0f, 4.5f - distance));
            const float inner = fminf(1.0f, fmaxf(0.0f, 3.1f - distance));
            rgba[0] = (uint8_t)(16 + 225 * inner);
            rgba[1] = (uint8_t)(48 + 207 * inner);
            rgba[2] = (uint8_t)(78 + 177 * inner);
            rgba[3] = (uint8_t)(255 * edge);
        }
    tex->rgba = pixels;
    tex->width = tex->height = SIDE;
}

#endif
