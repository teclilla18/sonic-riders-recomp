#pragma once
#ifdef __cplusplus
extern "C" {
#endif
int online_boot_args(int argc, char** argv);
void online_boot_wait(void); /* main thread, before devices/netplay init; renders lobby without guest frames */
int online_lobby_visible(void);
int online_boot_requested(void); /* this start is an online one (lobby shown or finished) */
void online_lobby_finish(const char* spec, const char* name, const char* peer); /* render thread */
void online_present_blank(void); /* main thread only, before the guest starts */
void online_loading_set(int loading);
int online_loading(void);
/* Mode Select keeps navigation local until a service is requested. */
enum OnlineChoice {
    ONLINE_OPTIONS, ONLINE_QUICK, ONLINE_BROWSE, ONLINE_CREATE,  /* Race Settings first (user, 2026-12-18) */
    ONLINE_PRIVATE, ONLINE_CODE, ONLINE_LOCAL, ONLINE_DIRECT, ONLINE_CHOICES
};
/* GX Mode Select tag. Snapshot the options at draw time for the FIFO consumer. */
enum {
    ONLINE_PAGE = 0x1000, ONLINE_LIMIT = 0x2000, ONLINE_RULES = 0x4000,
    ONLINE_RULE_SHIFT = 16, ONLINE_SEATS_SHIFT = 24, ONLINE_RULE_COUNT = 7
};
enum { ONLINE_LIVE = 0x8000, ONLINE_OPENING = 0x0800,  /* OPENING: a new page fades in (step 10 -> 0) */
       ONLINE_CLOSING = 0x00800000 };                  /* CLOSING: B, the page fades out (gx_render.c choice_rows) */
typedef struct {
    unsigned selected, count;
    int seat[6];
    char text[6][32];
} OnlineRows;
void online_read_rows(unsigned id, OnlineRows* out);
/* the native Track Select vote (netplay.c vote_frame -> gx_render.c vote_layout_frame), presentation only:
 * stages 1-16 (k and its pair k + 8), 0 = none */
typedef struct {
    unsigned char cursor, result, highlight, players, me, seconds, landed;
    unsigned char votes[8];
} OnlineVote;
void online_read_vote(unsigned id, OnlineVote* out);
int platform_restart_online(void);
extern const char* g_launch_path;
#ifdef __cplusplus
}
#endif
