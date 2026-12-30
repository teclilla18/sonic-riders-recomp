#ifndef BIKE_GEAR_H
#define BIKE_GEAR_H
#include <stdint.h>
#include "mech_pose.h"
enum { BIKE_ROW = 73 };
/* one racer's look on an added bike this draw: w how much the rider's own clips show (0 = the game's motion), the row, the
 * wheels' turn, the fork's angle and how far the bike stands up on its rear wheel in a boost (radians) */
typedef struct { float w, row[BIKE_ROW], spin, steer, rear_up, lean, trail, turn; MechIn mech; float part[MECH_ROWS][12]; /* a machine's (fit->mech) */ } BikeLook;  /* radians: lean into the bend; how far the rear wheel's course is behind his; the bike's own turn */
int bike_gear_on(uint32_t racer);                          /* rides an added gear with kind = bike and its own ride.rrbike */
const BikeLook* bike_look(uint32_t racer);                 /* once a draw, before the pose is built */
/* parts.txt, against gear.glb (left side; the right is its mirror image) */
typedef struct {
    float native[3];             /* from the copied bike's place to ours in the game's own motion */
    float held[3];               /* there: his wrist when his hand is on the copied bike's grip */
    float hold[3], turn[4];      /* on ours: his wrist, and his hand's turn from its rest */
    float foot[3], lift, pipe[3];         /* his ankle on the peg; how much higher our seat is */
    float fork[6], rear[3];      /* the line the handlebar turns about; where the rear wheel meets the road */
    const Mech* mech;            /* it moves by itself and carries him in a seat (mech_pose.h); NULL = a bike */
    float hips[3];               /* his hips there as it drives */
    float rest[3];               /* where the copied bike's node rests in its rider's own file */
} BikeFit;
const BikeFit* bike_fit(uint32_t racer);
/* the fire it leaves on the road: where its rear tyre stood, a point a step (written as the racer is drawn, read by gx_bike_fire.h) */
enum { BIKE_TRAIL_POINTS = 128, BIKE_TRAIL_STEPS = 84 };   /* a flame burns 1.4 s */
typedef struct { float p[3], up[3], k; uint32_t step; int first; } BikeTrailPoint;
typedef struct { BikeTrailPoint at[BIKE_TRAIL_POINTS]; volatile uint32_t head; } BikeTrail;
const BikeTrail* bike_trail(int seat);
/* after the bike is drawn: racer = the racer's place in the view, bike = the bike's (3 x 4, rows) */
void bike_fire_send(uint32_t racer, const float racer_in_view[12], const float bike_in_view[12]);
#endif
