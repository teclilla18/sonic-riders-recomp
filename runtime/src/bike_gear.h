#ifndef BIKE_GEAR_H
#define BIKE_GEAR_H
#include <stdint.h>
enum { BIKE_ROW = 73 };
/* one racer's look on an added bike this draw: w how much the rider's own clips show (0 = the game's motion), the row, the
 * wheels' turn and the fork's angle */
typedef struct { float w, row[BIKE_ROW], spin, steer; } BikeLook;
int bike_gear_on(uint32_t racer);                          /* rides an added gear with kind = bike and its own ride.rrbike */
const BikeLook* bike_look(uint32_t racer);                 /* once a draw, before the pose is built */
/* parts.txt, against gear.glb (left side; the right is its mirror image) */
typedef struct {
    float native[3];             /* from the copied bike's place to ours in the game's own motion */
    float held[3];               /* there: his wrist when his hand is on the copied bike's grip */
    float hold[3], turn[4];      /* on ours: his wrist, and his hand's turn from its rest */
    float foot[3], lift;         /* his ankle on the peg; how much higher our seat is */
    float rest[3];               /* where the copied bike's node rests in its rider's own file */
} BikeFit;
const BikeFit* bike_fit(uint32_t racer);
#endif
