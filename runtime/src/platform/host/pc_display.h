#pragma once
/* Optional Windows display module. All calls belong to the GL render thread. */
enum { RR_DISPLAY_OPEN, RR_DISPLAY_INPUT, RR_DISPLAY_ACQUIRE, RR_DISPLAY_PRESENT, RR_DISPLAY_CLOSE };
enum { RR_HDR = 1, RR_REFLEX = 2, RR_HDR_PROBE = 4, RR_DISPLAY_CHECK = 8 };
typedef struct {
    unsigned size, requested, active, texture;
    int width, height, vsync, paper_white;
    float peak;
    void (*log)(const char*, ...);
} RrDisplay;
typedef int (*RrDisplayRun)(RrDisplay*, int);
