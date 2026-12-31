/* Sine, cosine and arc tangent with the same result on every device: a C library has its own last digits, and a room whose machines step the same
 * race would part. Only + - * / and remainderf (exact everywhere), and no fused multiply-add in the file that includes this. */
#pragma once
#include <math.h>
#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif
static inline float sm_sin(float x) {
    x = remainderf(x, 6.28318531f);
    if (!(x > -4.0f && x < 4.0f)) return 0.0f;             /* not a number */
    if (x > 1.57079633f) x = 3.14159265f - x;
    else if (x < -1.57079633f) x = -3.14159265f - x;
    const float s = x * x;
    float r = 2.7525562e-6f;
    r = r * s - 1.9840874e-4f; r = r * s + 8.3333310e-3f; r = r * s - 1.6666667e-1f;
    r = r * s; r = r * x;
    return x + r;
}
static inline float sm_cos(float x) { return sm_sin(remainderf(x, 6.28318531f) + 1.57079633f); }
static inline float sm_atan2(float y, float x) {
    const float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, big = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
    if (!(big > 0.0f)) return 0.0f;
    const float t = small / big, s = t * t;
    float r = 0.0028662257f;                                /* Abramowitz and Stegun 4.4.49: within 2e-8 */
    r = r * s - 0.0161657367f; r = r * s + 0.0429096138f; r = r * s - 0.0752896400f; r = r * s + 0.1065626393f;
    r = r * s - 0.1420889944f; r = r * s + 0.1999355085f; r = r * s - 0.3333314528f;
    r = r * s; r = r * t; r = r + t;
    if (ay > ax) r = 1.57079633f - r;
    if (x < 0) r = 3.14159265f - r;
    return y < 0 ? -r : r;
}
