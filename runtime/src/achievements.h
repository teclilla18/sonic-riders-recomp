/* RetroAchievements (achievements.c): the game's existing set on retroachievements.org, casual mode. PC builds only
 * (configure.py defines SR_RETROACH); elsewhere every call does nothing. The game thread runs the library; the menu
 * reads copies, so the ach_* calls below are safe from any thread. */
#ifndef ACHIEVEMENTS_H
#define ACHIEVEMENTS_H
#ifdef __cplusplus
extern "C" {
#endif

enum { ACH_OFF, ACH_SIGNED_OUT, ACH_SIGNING_IN, ACH_LOADING, ACH_ACTIVE, ACH_NO_GAME };

typedef struct {
    int status;          /* ACH_* */
    int unlocked, total;
    char user[64];
    char message[200];   /* the last thing to tell the player ("" = nothing) */
    char paused[160];    /* why unlocks are paused right now ("" = they are not) */
} AchView;

typedef struct {
    unsigned id, points;
    int unlocked;
    char title[96], text[256], progress[32];
} AchItem;

typedef struct {
    unsigned serial;     /* changes with every pop-up */
    unsigned points;     /* 0 = a message, not an unlock */
    char title[96], text[256];
} AchToast;

void ach_init(const char* disc);   /* game thread, after settings_load */
void ach_frame(void);              /* game thread, once per game step */

/* "Original rules" on the game's own Mode Select, right of the rows: stick right reaches it, A switches it. */
int ach_menu_button(int* focused);          /* 1 while it is on screen */
unsigned ach_menu_sound(void);              /* the game's menu sound to play now, 0 = none (netplay.c) */

int ach_supported(void);
void ach_view(AchView* v);
int ach_items(AchItem* out, int max);
void ach_sign_in(const char* user, const char* password);   /* the password is only passed on, never kept */
void ach_sign_out(void);
int ach_toast(AchToast* t);        /* 1 while a pop-up is showing */

#ifdef __cplusplus
}
#endif
#endif
