/* Achievements: the list and the pop-ups (achievements.c), what is earned and when (own_ach.c). Offline, every platform.
 * The game thread owns them; the menu reads copies, so the ach_* calls below are safe from any thread. */
#ifndef ACHIEVEMENTS_H
#define ACHIEVEMENTS_H
#ifdef __cplusplus
extern "C" {
#endif

enum { ACH_TOAST_MESSAGE, ACH_TOAST_UNLOCK, ACH_TOAST_COMPLETE };
#define ACH_TOAST_S 5.0f       /* a pop-up's whole time and its slide in / out */
#define ACH_TOAST_SLIDE_S 0.8f

typedef struct {
    unsigned id;
    int number;          /* place in the whole list, 1 and up: the coin's number, and for ach_picture */
    int unlocked;
    char title[96], text[256], progress[32];
} AchItem;

typedef struct {
    unsigned serial;     /* changes with every pop-up */
    int kind;            /* ACH_TOAST_* */
    int number;          /* as AchItem's, 0 = none */
    float age;           /* seconds since it came up */
    char title[96], text[256];
} AchToast;

typedef struct {
    int slot;            /* the loaded save's number, 0 = no save loaded: nothing can be earned */
    int unlocked, total;
    char paused[160];    /* why unlocks are paused right now ("" = they are not) */
} AchOwn;
void ach_own_view(AchOwn* v);
int ach_own_items(AchItem* out, int max);   /* still to get first, then the unlocked */

void ach_init(void);               /* game thread, after settings_load */
void ach_frame(void);              /* game thread, once per game step */

/* "Original rules" on the game's own Mode Select, right of the rows: stick right reaches it, A switches it. */
int ach_menu_button(int* focused);          /* 1 while it is on screen, 2: the small list beside the pause menu; focused: 0 the game's rows, 1 the button, 2 the list */
int ach_menu_row(void);                     /* the list's row under it (down / up) */
unsigned ach_list_serial(void);             /* changes with the list */
unsigned ach_menu_sound(void);              /* the game's menu sound to play now, 0 = none (netplay.c) */

int ach_toast(AchToast* t);        /* 1 while a pop-up is showing */
int ach_toast_sound(void);         /* game thread: 1 once as an unlock comes up */
void ach_push_own(int kind, const char* title, const char* text, int number);  /* game thread: a pop-up */

/* An achievement's own picture, ACH_PIC x ACH_PIC RGBA (the pointer stays good), or NULL while it has none (then a coin
 * with its number). From the achievements folder beside the game: "First Gust.png" or "1.png" (docs/notes/
 * achievements-list.md). For the thread that draws the menu. */
#define ACH_PIC 128
const unsigned char* ach_picture(int number);

#ifdef __cplusplus
}
#endif
#endif
