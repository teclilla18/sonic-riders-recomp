/* Items out of the random capsules (items.c; user, 2026-12-30: capsules that act like Mario Kart's items, with Sonic's things). Append only: the numbers are used
 * by tests; k_items in items.c has the row of each, items/<name>.png its picture. */
#pragma once
#include <stdint.h>
enum { ITEM_NONE, ITEM_FLAME, ITEM_THUNDER, ITEM_AQUA, ITEM_STARS, ITEM_SNEAKERS, ITEMS };
#ifdef __cplusplus
extern "C" {
#endif
const char* item_file(int item);                      /* its files' name */
int item_held(unsigned seat, uint32_t* since);        /* what a player holds, 0 = nothing; since: steps since it was got */
int items_shield(uint32_t racer, uint32_t* left, uint32_t* burst);   /* the shield he has, its steps left; burst: steps since one broke, ~0 = none */
int items_seen(void);
int items_timed(uint32_t racer, int item);             /* steps left of the stars or the sneakers, 0 = not on */
int items_block(uint32_t victim, uint32_t attacker);  /* 1 = a shield takes this hit (attacker 0: nobody near) */
#ifdef __cplusplus
}
#endif
