/* Achievements (achievements.c): our own (own_ach.c, every platform, offline), and the game's existing set on
 * retroachievements.org in casual mode: PC builds only (configure.py defines SR_RETROACH); elsewhere those calls do nothing. The game thread runs the library; the menu
 * reads copies, so the ach_* calls below are safe from any thread. */
#ifndef ACHIEVEMENTS_H
#define ACHIEVEMENTS_H
#ifdef __cplusplus
extern "C" {
#endif

enum { ACH_OFF, ACH_SIGNED_OUT, ACH_SIGNING_IN, ACH_LOADING, ACH_ACTIVE, ACH_NO_GAME };

enum { ACH_TOAST_MESSAGE, ACH_TOAST_UNLOCK, ACH_TOAST_COMPLETE };
#define ACH_TOAST_S 5.0f       /* a pop-up's whole time and its slide in / out: as RetroAchievements' own (RAIntegration) */
#define ACH_TOAST_SLIDE_S 0.8f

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
    char image[160];     /* the badge's address, for ach_badge */
} AchItem;

typedef struct {
    unsigned serial;     /* changes with every pop-up */
    int kind;            /* ACH_TOAST_* */
    unsigned points;
    float age;           /* seconds since it came up */
    char title[96], text[256], image[160];
} AchToast;

typedef struct {
    int slot;            /* the loaded save's number, 0 = no save loaded: nothing can be earned */
    int unlocked, total;
    char paused[160];
} AchOwn;
void ach_own_view(AchOwn* v);
int ach_own_items(AchItem* out, int max);   /* image: "own:<place in the list>", with "_lock" while it is locked */

void ach_init(const char* disc);   /* game thread, after settings_load */
void ach_frame(void);              /* game thread, once per game step */

/* "Original rules" on the game's own Mode Select, right of the rows: stick right reaches it, A switches it. */
int ach_menu_button(int* focused);          /* 1 while it is on screen, 2: the small list beside the pause menu; focused: 0 the game's rows, 1 the button, 2 the list */
int ach_menu_row(void);                     /* the list's row under it (down / up): what is still locked, then the unlocked */
unsigned ach_badge_serial(void);            /* changes when a badge has arrived */
unsigned ach_menu_sound(void);              /* the game's menu sound to play now, 0 = none (netplay.c) */

int ach_supported(void);
void ach_view(AchView* v);
int ach_items(AchItem* out, int max);
void ach_sign_in(const char* user, const char* password);   /* the password is only passed on, never kept */
void ach_sign_out(void);
int ach_toast(AchToast* t);        /* 1 while a pop-up is showing */
int ach_toast_sound(void);         /* game thread: 1 once as an unlock comes up */
/* A badge, 64 x 64 RGBA (the pointer stays good), or NULL while it is not here: the first call fetches it, from
 * saves/achievements/ or the site. */
const unsigned char* ach_badge(const char* url);

#ifdef __cplusplus
}
#endif
#endif
