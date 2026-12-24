/* RetroAchievements for the PC game, through the Recomp Achievements library (third_party/rl_achievements).
 *
 * The set's rules read the GameCube's memory: RetroAchievements address 0 is 0x80000000. The port keeps the same byte
 * order and addresses, except the game's module (_Main.rel: most of the race's data), which lies elsewhere: the reader
 * shows every address as the console has it (mods_data.c console_byte). Nothing here writes game state.
 *
 * RetroAchievements' rules for recomps: casual mode only (the library has no other), the set as it is, a User-Agent of our
 * own ("RidersRebuilt/<version>"), and their credit on the page. Checking stops for cheats, online rooms and mods that
 * change the game (pause_reason). It goes on only outside a race, and from a fresh start
 * (rl_ra_reset): a race begun under other rules never counts, even when they are switched off before the goal.
 *
 * Notes: docs/notes/retroachievements.md. */
#include "achievements.h"

#ifndef SR_RETROACH

void ach_init(const char* disc) { (void)disc; }
void ach_frame(void) {}
int ach_supported(void) { return 0; }
void ach_view(AchView* v) { *v = (AchView){0}; }
int ach_items(AchItem* out, int max) { (void)out, (void)max; return 0; }
void ach_sign_in(const char* user, const char* password) { (void)user, (void)password; }
void ach_sign_out(void) {}
int ach_toast(AchToast* t) { (void)t; return 0; }
int ach_menu_button(int* focused) { *focused = 0; return 0; }
unsigned ach_menu_sound(void) { return 0; }

#else

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include "game_addrs.h"
#include "rl_achievements.h"
#include "rl_retroachievements.h"
#include "runtime.h"
#include <stdatomic.h>
#include "settings.h"

#define GAME_FRAME_MODE_30 0x8021BB7Cu  /* != 0: the game's own 30 fps mode (frame_pacing.c) */
#define MAX_ITEMS 256
#define MAX_TOASTS 8
#define TOAST_NS 6000000000ull

extern const char g_build_version[];
int netplay_in_session(void);
int ppc_detclock(void);
uint8_t console_byte(uint32_t a);
int mods_replace_files(void);
int mods_data_changes(void);

static mtx_t g_lock;                 /* everything below up to g_on */
static AchView g_view;
static AchItem g_items[MAX_ITEMS];
static int g_nitems;
static AchToast g_toasts[MAX_TOASTS];
static int g_ntoasts;
static unsigned g_serial;
static uint64_t g_toast_until;
static char g_req_user[64], g_req_pass[128];
static int g_req;                    /* 1 sign in, 2 sign out */

static int g_on, g_list_due, g_held = -1;

static uint32_t read_mem(uint32_t at, uint8_t* out, uint32_t n, void* ud) {
    (void)ud;
    if (at >= 0x01800000u || n > 0x01800000u - at) return 0;
    for (uint32_t i = 0; i < n; i++) out[i] = console_byte(0x80000000u + at + i);
    return n;
}

static void message(const char* text) { snprintf(g_view.message, sizeof g_view.message, "%s", text); }

static void push_toast(const char* title, const char* text, unsigned points) {
    if (g_ntoasts == MAX_TOASTS) return;
    AchToast* t = &g_toasts[g_ntoasts++];
    t->serial = ++g_serial;
    t->points = points;
    snprintf(t->title, sizeof t->title, "%s", title);
    snprintf(t->text, sizeof t->text, "%s", text);
}

static void on_notice(const rl_ra_notice_t* n, void* ud) {
    (void)ud;
    rt_log("[ra] notice %d: %s | %s", n->kind, n->title, n->text);
    mtx_lock(&g_lock);
    switch (n->kind) {
    case RL_RA_NOTICE_SIGNED_IN: message(""); break;
    case RL_RA_NOTICE_SIGN_IN_FAILED:
    case RL_RA_NOTICE_SIGN_IN_AGAIN:
    case RL_RA_NOTICE_SERVER_ERROR: message(n->text); break;
    case RL_RA_NOTICE_GAME_NOT_FOUND: message("RetroAchievements does not know this disc image."); break;
    case RL_RA_NOTICE_GAME_READY: message(""); push_toast("RetroAchievements", n->text, 0); break;
    case RL_RA_NOTICE_UNLOCK: push_toast(n->title, n->text, n->points ? n->points : 1); break;
    case RL_RA_NOTICE_COMPLETED: push_toast(n->title, n->text, 0); break;
    case RL_RA_NOTICE_DISCONNECTED: message("No connection. What you unlock is kept and sent later."); break;
    case RL_RA_NOTICE_RECONNECTED: message(""); break;
    default: break;
    }
    mtx_unlock(&g_lock);
    g_list_due = 1;
}

static void on_log(const char* line, void* ud) { (void)ud; rt_log("[ra] %s", line); }

static void add_item(const rl_ra_achievement_t* a, void* ud) {
    (void)ud;
    if (g_nitems == MAX_ITEMS) return;
    AchItem* i = &g_items[g_nitems++];
    i->id = a->id;
    i->points = a->points;
    i->unlocked = a->unlocked;
    snprintf(i->title, sizeof i->title, "%s", a->title);
    snprintf(i->text, sizeof i->text, "%s", a->description);
    snprintf(i->progress, sizeof i->progress, "%s", a->progress);
}

static void copy_state(void) {
    int s = rl_ra_status();
    mtx_lock(&g_lock);
    g_view.status = s == RL_RA_OFF ? ACH_OFF : s == RL_RA_SIGNED_OUT ? ACH_SIGNED_OUT : s == RL_RA_SIGNING_IN ? ACH_SIGNING_IN :
                    s == RL_RA_ACTIVE ? ACH_ACTIVE : s == RL_RA_NO_GAME ? ACH_NO_GAME : ACH_LOADING;
    snprintf(g_view.user, sizeof g_view.user, "%s", rl_ra_user());
    if (g_list_due || s != RL_RA_ACTIVE) {
        g_nitems = 0;
        if (s == RL_RA_ACTIVE) rl_ra_list(add_item, NULL);
        g_view.total = g_nitems;
        g_view.unlocked = 0;
        for (int i = 0; i < g_nitems; i++) g_view.unlocked += g_items[i].unlocked != 0;
        g_list_due = 0;
    }
    mtx_unlock(&g_lock);
}

static int in_race(void) { return GAME_MODE() != GAME_TOP_MODE_MENUS; }

/* Why unlocks are paused right now, or NULL. Riders Rebuilt's own rules, options and Shoes do not pause them: casual mode
 * allows them, and console_byte shows the set what the original game would have. Cheats do (user's rule), so do online
 * rooms (seat 1 may be another player) and mods that change the game (nobody knows what they move). */
static const char* pause_reason(void) {
    static int mods = -1;
    static unsigned tick;
    if (mods < 0 || tick++ % 300 == 0) mods = mods_replace_files() || mods_data_changes();
    if (netplay_in_session()) return "Paused in online rooms.";
    if (settings_inf_air() || settings_inf_rings() || settings_no_ring_drain() || settings_keep_level())
        return "Paused: a cheat is on.";
    if (mods) return "Paused: a mod that changes the game is on.";
    return NULL;
}

static void hold_step(void) {
    const char* why = pause_reason();
    int hold = why != NULL;
    if (!hold && g_held == 1 && in_race()) {
        why = "Paused until this race is over: it began while they were paused.";
        hold = 1;
    }
    if (hold != g_held) {
        rl_ra_hold(hold);
        if (!hold) rl_ra_reset();  /* nothing half done under the other rules counts */
        if (hold) rl_ach_casual("rules");
        rt_log("[ra] checking %s%s%s", hold ? "paused" : "on", hold ? ": " : "", hold ? why : "");
        g_held = hold;
    }
    if (strcmp(g_view.paused, why ? why : "")) {  /* only this thread writes it */
        mtx_lock(&g_lock);
        snprintf(g_view.paused, sizeof g_view.paused, "%s", why ? why : "");
        mtx_unlock(&g_lock);
    }
}

/* The Mode Select button. Its presses are taken from the controller before the game reads it, so the game's own cursor
 * stays where it is; after leaving the button the pad stays quiet until the stick and A / B are let go. */
static atomic_int g_btn_shown, g_btn_focus;
static unsigned g_btn_sound;
void ach_menu_pad(int port, GcPad* p) {
    int mode_select_plain(void);
    static uint8_t quiet[4], held[4];
    if (port < 0 || port > 3) return;
    static unsigned open_for[4];
    open_for[port] = g_on && mode_select_plain() ? open_for[port] + 1 : 0;
    int show = open_for[port] > 40;  /* once the rows have slid in */
    if (port && open_for[port] && !show) return;
    g_btn_shown = show;
    if (!show) { g_btn_focus = 0; quiet[port] = 0; held[port] = 1; return; }
    int right = p->stick_x > 0x80 + 48 || (p->buttons & 0x2), left = p->stick_x < 0x80 - 48 || (p->buttons & 0x1);
    int vert = p->stick_y > 0x80 + 48 || p->stick_y < 0x80 - 48 || (p->buttons & 0xC);
    int down = right || left || vert || (p->buttons & 0x300);
    int press = down && !held[port];
    held[port] = (uint8_t)down;
    if (!down) quiet[port] = 0;
    if (!g_btn_focus) {
        if (press && right && !vert) { g_btn_focus = 1; g_btn_sound = 0xA9000000u; }
    } else if (press && (p->buttons & 0x100)) {
        g_settings.original_rules = !g_settings.original_rules;
        settings_apply();
        rt_log("[ra] Original rules %s (Mode Select)", g_settings.original_rules ? "on" : "off");
        g_btn_sound = 0xA9000100u;
    } else if (press && (left || (p->buttons & 0x200))) {
        g_btn_focus = 0;
        quiet[port] = 1;
        g_btn_sound = p->buttons & 0x200 ? 0xA9000200u : 0xA9000000u;
    }
    if (g_btn_focus || quiet[port]) {  /* START too: it accepts a row like A */
        p->buttons &= (uint16_t)~0x130Fu;
        p->stick_x = p->stick_y = 0x80;
    }
}
int ach_menu_button(int* focused) { *focused = g_btn_focus; return g_btn_shown; }
unsigned ach_menu_sound(void) { unsigned s = g_btn_sound; g_btn_sound = 0; return s; }

void ach_init(const char* disc) {
    char dir[256], version[32];
    size_t n = 0;
    mtx_init(&g_lock, mtx_plain);
    if (getenv("SR_REPLAY") || getenv("SR_NET") || getenv("SR_PERFTEST")) return;
    const char* s = platform_settings_path();
    const char* slash = strrchr(s, '/');
    if (slash) snprintf(dir, sizeof dir, "%.*s", (int)(slash - s), s);
    else snprintf(dir, sizeof dir, ".");
    for (const char* p = g_build_version; *p && n + 1 < sizeof version; p++) {  /* "v0.15.7-6-g... (...)" -> "0.15.7" */
        if (n == 0 && (*p < '0' || *p > '9')) continue;
        if ((*p < '0' || *p > '9') && *p != '.') break;
        version[n++] = *p;
    }
    version[n] = 0;
    rl_ra_on_log(on_log, NULL);
    rl_ra_on_notice(on_notice, NULL);
    rl_ach_init("gc", read_mem, NULL);
    rl_ra_set_data_dir(dir);
    if (getenv("SR_RA_HOST")) rl_ra_set_host(getenv("SR_RA_HOST"));  /* tests: a pretend server on this PC */
    g_on = rl_ra_enable("RidersRebuilt", n ? version : "0.0.1");
    if (!g_on) { rt_log("[ra] RetroAchievements could not start"); return; }
    rl_ra_load_game_file(disc);  /* waits for the sign-in */
    rt_log("[ra] ready as %s", rl_ra_user_agent());
    if (getenv("SR_RA_HOST") && getenv("SR_RA_LOGIN")) ach_sign_in(getenv("SR_RA_LOGIN"), "test");  /* tests, with SR_RA_HOST only */
    copy_state();
}

void ach_frame(void) {
    static unsigned frames;
    if (!g_on) return;
    char user[sizeof g_req_user], pass[sizeof g_req_pass];
    mtx_lock(&g_lock);
    int req = g_req;
    g_req = 0;
    if (req == 1) { memcpy(user, g_req_user, sizeof user); memcpy(pass, g_req_pass, sizeof pass); }
    memset(g_req_pass, 0, sizeof g_req_pass);
    if (req) message("");
    mtx_unlock(&g_lock);
    if (req == 1) rl_ra_login(user, pass);
    if (req == 2) rl_ra_logout();
    memset(pass, 0, sizeof pass);

    hold_step();
    rl_ach_frame();
    /* the rules count video frames, 60 a second: a step of the game's own 30 fps mode covers two */
    if (ld32(GAME_FRAME_MODE_30)) rl_ach_frame();
    if (++frames % 60 == 0) g_list_due = 1;  /* progress on counted achievements */
    if (req || g_list_due || frames % 15 == 0) copy_state();
}

int ach_supported(void) { return g_on; }

void ach_view(AchView* v) {
    if (!g_on) { *v = (AchView){0}; return; }
    mtx_lock(&g_lock);
    *v = g_view;
    mtx_unlock(&g_lock);
}

int ach_items(AchItem* out, int max) {
    if (!g_on) return 0;
    mtx_lock(&g_lock);
    int n = g_nitems < max ? g_nitems : max;
    memcpy(out, g_items, (size_t)n * sizeof *out);
    mtx_unlock(&g_lock);
    return n;
}

void ach_sign_in(const char* user, const char* password) {
    if (!g_on) return;
    mtx_lock(&g_lock);
    snprintf(g_req_user, sizeof g_req_user, "%s", user);
    snprintf(g_req_pass, sizeof g_req_pass, "%s", password);
    g_req = 1;
    mtx_unlock(&g_lock);
}

void ach_sign_out(void) {
    if (!g_on) return;
    mtx_lock(&g_lock);
    g_req = 2;
    mtx_unlock(&g_lock);
}

int ach_toast(AchToast* t) {
    if (!g_on) return 0;
    uint64_t now = platform_now_ns();
    mtx_lock(&g_lock);
    if (g_ntoasts && !g_toast_until) g_toast_until = now + TOAST_NS;
    if (g_ntoasts && now >= g_toast_until) {
        memmove(g_toasts, g_toasts + 1, (size_t)(--g_ntoasts) * sizeof *g_toasts);
        g_toast_until = g_ntoasts ? now + TOAST_NS : 0;
    }
    int on = g_ntoasts > 0;
    if (on) *t = g_toasts[0];
    mtx_unlock(&g_lock);
    return on;
}

#endif
