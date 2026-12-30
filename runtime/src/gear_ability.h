/* gear_ability.c: the special abilities of the Running Gear, chosen on its Player Entry card */
#ifndef GEAR_ABILITY_H
#define GEAR_ABILITY_H
#include <stdint.h>
#include "runtime.h"

enum { ABILITY_NONE, ABILITY_EMERALDS, ABILITY_EXCALIBUR, ABILITY_CHAOS_CONTROL, ABILITY_CHAOS_SPEAR, ABILITY_CHAOS_BLAST, ABILITY_PSYCHO_SMASH /* character.ini smash */, ABILITY_TELEPORT_DASH /* teleport_dash */, ABILITY_AXEL_TORNADO /* tornado */, ABILITY_MISSILES /* an added gear's: gear.ini ability */, ABILITY_OWN_EMERALDS /* an added character's (character.ini super_model) */, ABILITIES };
typedef struct { const char *name, *picture; } Ability;  /* picture: 128 x 128, NULL = the "nothing" sign */

int abilities_enabled(void);
const Ability* ability_info(int id, int seat);
int ability_card(Cpu* c, unsigned seat, int row);  /* every frame that gear is browsed: the ability shown, -1 = the gear itself */
void ability_pad(int port, GcPad* p);              /* the pad on its way to the game */
int ability_on(int seat);                          /* the ability that player took */
int ability_on_racer(uint32_t racer);
int ability_age(int seat);                         /* frames since then */
/* What every special ability costs (user, 2026-12-30: 10 % of the stats of whoever takes one). Super forms do not pay it. */
enum { ABILITY_STAT_PERCENT = 90, ABILITY_AIR_PERCENT = 110 };
void ability_cost_blocks(uint32_t racer);  /* speeds, acceleration, drift dash, boost; air for riding, drifting, boosting */
void ability_cost_corner(uint32_t racer);
#endif
