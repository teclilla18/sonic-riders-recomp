/* where a homing missile was, a point a step (homing_missiles.h writes it, gx_missiles.h draws from it) */
#ifndef MISSILE_TRAIL_H
#define MISSILE_TRAIL_H
#include <stdint.h>
enum { MISSILE_POINTS = 80, MISSILE_SMOKE = 74, MISSILES = 4 /* a player: 0, 1 the Cyclone's; 2, 3 out of capsules */ };
typedef struct { float p[3], go[3]; uint32_t step; } MissilePoint;
typedef struct { MissilePoint at[MISSILE_POINTS]; volatile uint32_t head, hit; int flies; } MissileTrail;
const MissileTrail* missile_trail(int seat, int k);
#endif
