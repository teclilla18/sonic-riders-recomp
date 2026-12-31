/* the "CPU Difficulty" button of Track Select and the Story menu (cpu_menu.c) */
#ifndef CPU_MENU_H
#define CPU_MENU_H
int cpu_menu_state(int* on, int* level, int* count);  /* 0 none, 1 Free Race, 2 World Grand Prix, 3 Story, 4 a room's Mode Select; the cursor: 0 not on them, 1 the level, 2 the
                                                       * number; the level 0-3; the number of computer racers 0-7, -1 = no such button there */
#endif
