/* Party Race (party.c): the row under Free Race where the items and the Running Gear's Special Abilities are on */
#ifndef PARTY_H
#define PARTY_H
#ifdef __cplusplus
extern "C" {
#endif
int party_active(void);   /* 1 = this is Party Race (from its row until Mode Select is back); never in a room */
int party_items(void);    /* 1 = the capsules hold items: Party Race, or Story / World Grand Prix with their "Items" switch on (cpu_menu.c) */
int party_theme(void);    /* 1 = the menus are drawn in Party Race's blue */
int party_menu_state(int* sel);   /* for the picture: 1 = the Normal Race page is up; sel: the cursor is on Party Race */
#ifdef __cplusplus
}
#endif
#endif
