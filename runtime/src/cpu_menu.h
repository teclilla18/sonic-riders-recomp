/* the "CPU Difficulty" button of Track Select and the Story menu (cpu_menu.c) */
#ifndef CPU_MENU_H
#define CPU_MENU_H
int cpu_menu_state(int* on, int* level);  /* 0 none, 1 Free Race, 2 World Grand Prix, 3 Story; the cursor is on it; 0-3 */
int cpu_menu_items(int* lit, int* value);  /* 1 = the Items switch is on the screen (Story menu, World Grand Prix); lit: the cursor is on it; value: on */
#endif
