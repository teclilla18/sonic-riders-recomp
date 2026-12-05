/* gear_icon.h: Extreme Gear pictures rendered at run time from a racer model in the player's own game data. */
#pragma once
#include <stdint.h>

typedef struct {
    float yaw, pitch, roll;  /* degrees: turn about the up axis, tilt toward the camera, turn in the picture plane */
    float cut;               /* keep triangles below this fraction of the body height (the feet) */
    float dx, dz;            /* moves the shoe on the -x side, so the pair is staggered instead of side by side */
    float fill;              /* fraction of the picture the pair spans */
} GearIconView;

/* Renders the feet of the racer model in an unpacked racer file (guest memory ea, size bytes) into out (w x h
 * straight RGBA). Returns 1 on success; 0 when the file is not a model this renderer understands (out is then
 * cleared). Nothing is changed in guest memory. */
int gear_icon_feet(uint32_t ea, uint32_t size, const GearIconView* v, uint8_t* out, int w, int h);
