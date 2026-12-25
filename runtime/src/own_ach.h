/* Our own achievements (own_ach.c). All on the game thread; achievements.c hands copies to the menu. */
#pragma once
#include <stdint.h>
#include "achievements.h"
void own_ach_init(const char* saves_dir);
void own_ach_frame(void);
int own_ach_on(void);
const char* own_ach_title(int number);  /* by place in the list, 1 and up; NULL past its end */
int own_ach_slot(void);             /* the loaded save's number, 0 = none */
unsigned own_ach_serial(void);      /* changes with anything the list shows */
const char* own_ach_paused(void);
int own_ach_items(AchItem* out, int max);
void ach_push_own(int kind, const char* title, const char* text, int id);  /* achievements.c: a pop-up */
