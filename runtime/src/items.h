/* Items out of the random capsules (items.c; user, 2026-12-30: capsules that act like Mario Kart's items, with Sonic's things). Append only: the numbers are used
 * by tests; k_items in items.c has the row of each, items/<name>.png its picture. */
#pragma once
#include <stdint.h>
enum { ITEM_NONE, ITEM_FLAME, ITEM_THUNDER, ITEM_AQUA, ITEM_SPIKES, ITEM_SPRING, ITEM_MISSILE, ITEM_HOMING, ITEM_SWAP, ITEM_LIGHTNING, ITEM_EGGMAN, ITEM_ROCKET, ITEM_GHOST, ITEM_BOMB, ITEMS };
typedef struct { int kind, by; uint32_t born, hit; float at[3], up[3], go[3]; } ItemTrap;   /* what lies on the road; hit: step + 1 it was last driven into */
#ifdef __cplusplus
extern "C" {
#endif
const char* item_file(int item);                      /* its files' name */
int item_held(unsigned seat, uint32_t* since);        /* what a player holds, 0 = nothing; since: steps since it was got */
int items_shield(uint32_t racer, uint32_t* left, uint32_t* burst);   /* the shield he has, its steps left; burst: steps since one broke, ~0 = none */
int items_guard(uint32_t racer, uint32_t state);       /* patches.txt 818D1AAC: the game is about to crash or knock him down; 1 = his shield takes it */
void items_hit(int by, uint32_t victim);              /* an item of player `by` (0..) has struck: HIT! on his part of the screen, if the victim is down */
int item_count(unsigned seat);                       /* how many of it: a missile comes as three */
uint32_t items_rocket_all(uint32_t racer);            /* how long his Orange Rocket lasts in all */
int missile_after(unsigned seat);                     /* chaos_shadow.c: 1 = a homing missile is after him */
uint32_t items_hit_since(unsigned seat);              /* steps since that, ~0 = long ago */
int items_seen(void);
int items_form(uint32_t racer);   /* 1 = he is the rocket, 2 = the ghost (his own body is not drawn), 0 = himself */
int items_fx(uint32_t racer, uint32_t* bolt, uint32_t* rocket);   /* bolt: steps since lightning struck him, ~0 = none; rocket: steps of it left */
enum { ITEM_TRAPS = 24 };
const ItemTrap* items_trap(int i);                    /* 0 = nothing there */
int items_block(uint32_t victim, uint32_t attacker);  /* 1 = a shield takes this hit (attacker 0: nobody near) */
#ifdef __cplusplus
}
#endif
