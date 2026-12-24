/* The achievements' shared part (the pop-ups, the Mode Select button and its list) and RetroAchievements.
 *
 * Our own achievements (own_ach.c) work everywhere; Mode Select lists them, or RetroAchievements' set while one is running.
 *
 * RetroAchievements for the PC game, through the Recomp Achievements library (third_party/rl_achievements), SR_RETROACH only.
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#define MKDIR(p) mkdir(p, 0777)
#endif
#include "game_addrs.h"
#include "own_ach.h"
#ifdef SR_RETROACH
#include "rl_achievements.h"
#include "rl_retroachievements.h"
#endif
#include "runtime.h"
#include <stdatomic.h>
#include "settings.h"

#define GAME_FRAME_MODE_30 0x8021BB7Cu  /* != 0: the game's own 30 fps mode (frame_pacing.c) */
#define MAX_ITEMS 256
#define MAX_TOASTS 8
#define TOAST_NS ((uint64_t)(ACH_TOAST_S * 1e9f))
#define BADGE_WAIT_NS 2000000000ull  /* a pop-up waits this long for its picture */
#define MAX_BADGES 512

extern const char g_build_version[];
int netplay_in_session(void);
int ppc_detclock(void);
uint8_t console_byte(uint32_t a);
const char* mods_replace_name(void);  /* the first mod in use that replaces game files, or NULL */
int mods_data_changes(void);

static mtx_t g_lock;                 /* everything below up to g_on */
static AchView g_view;
static AchItem g_items[MAX_ITEMS];
static int g_nitems;
static AchToast g_toasts[MAX_TOASTS];
static int g_ntoasts;
static unsigned g_serial;
static uint64_t g_toast_start, g_toast_asked;
static int g_toast_sound;
static char g_icon[160];  /* the game's own picture, for the finished set */
static char g_dir[256], g_test_host[64];

typedef struct { char url[160]; unsigned char* rgba; int state; } Badge;  /* state: 1 on its way, 2 here, 3 failed */
static Badge g_badges[MAX_BADGES];
static int g_nbadges, g_loading;
static atomic_uint g_badge_serial;
static char g_req_user[64], g_req_pass[128];
static int g_req;                    /* 1 sign in, 2 sign out */

static int g_on, g_ready;            /* RetroAchievements is on; ach_init has run */
#define MAX_OWN 64
static AchItem g_own_items[MAX_OWN]; /* our own list (own_ach.c) */
static int g_own_n;
static AchOwn g_own;
#ifdef SR_RETROACH
static int g_list_due, g_held = -1;
#endif

static void push_toast(int kind, const char* title, const char* text, unsigned points, const char* image) {
    if (g_ntoasts == MAX_TOASTS) return;
    AchToast* t = &g_toasts[g_ntoasts++];
    t->serial = ++g_serial;
    t->kind = kind;
    t->points = points;
    snprintf(t->image, sizeof t->image, "%s", image);
    snprintf(t->title, sizeof t->title, "%s", title);
    snprintf(t->text, sizeof t->text, "%s", text);
}

void ach_push_own(int kind, const char* title, const char* text, int id) {
    char image[24] = "";
    if (id) snprintf(image, sizeof image, "own:%d", id);
    mtx_lock(&g_lock);
    push_toast(kind, title, text, 0, image);
    mtx_unlock(&g_lock);
}

/* our own list, copied for the menu */
static void copy_own(void) {
    static unsigned seen;
    const unsigned now = own_ach_serial();
    if (now == seen) return;
    seen = now;
    mtx_lock(&g_lock);
    g_own_n = own_ach_items(g_own_items, MAX_OWN);
    g_own.slot = own_ach_slot();
    g_own.total = g_own_n;
    g_own.unlocked = 0;
    for (int i = 0; i < g_own_n; i++) g_own.unlocked += g_own_items[i].unlocked != 0;
    snprintf(g_own.paused, sizeof g_own.paused, "%s", own_ach_paused());
    g_badge_serial++;
    mtx_unlock(&g_lock);
}

#ifdef SR_RETROACH
static uint32_t read_mem(uint32_t at, uint8_t* out, uint32_t n, void* ud) {
    (void)ud;
    if (at >= 0x01800000u || n > 0x01800000u - at) return 0;
    for (uint32_t i = 0; i < n; i++) out[i] = console_byte(0x80000000u + at + i);
    return n;
}

static void message(const char* text) { snprintf(g_view.message, sizeof g_view.message, "%s", text); }

static void on_notice(const rl_ra_notice_t* n, void* ud) {
    (void)ud;
    rt_log("[ra] notice %d: %s | %s", n->kind, n->title, n->text);
    mtx_lock(&g_lock);
    switch (n->kind) {
    case RL_RA_NOTICE_SIGNED_IN: message(""); break;
    case RL_RA_NOTICE_SIGN_IN_FAILED:
    case RL_RA_NOTICE_SIGN_IN_AGAIN:
    case RL_RA_NOTICE_SERVER_ERROR: message(n->text); break;
    case RL_RA_NOTICE_GAME_NOT_FOUND: 
        /* the site knows the disc, but nobody has made its set work with that version (the USA disc, 2026-12-23) */
        message(!strncmp(n->title, "Unsupported Game Version", 24)
                    ? "RetroAchievements does not support this version of the disc yet: its Sonic Riders achievements are for the European disc."
                    : "RetroAchievements has no achievements for this disc image.");
        break;
    case RL_RA_NOTICE_GAME_READY: message(""); 
        snprintf(g_icon, sizeof g_icon, "%s", n->image_url);
        push_toast(ACH_TOAST_MESSAGE, n->title, n->text, 0, n->image_url);
        break;
    case RL_RA_NOTICE_UNLOCK: push_toast(ACH_TOAST_UNLOCK, n->title, n->text, n->points, n->image_url); break;
    case RL_RA_NOTICE_COMPLETED: push_toast(ACH_TOAST_COMPLETE, n->title, n->text, 0, n->image_url[0] ? n->image_url : g_icon); break;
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
    snprintf(i->image, sizeof i->image, "%s", a->image_url);
}

/* locked first, then the unlocked, each in the set's own order */
static void sort_items(void) {
    static AchItem done[MAX_ITEMS];
    int n = 0, k = 0;
    for (int i = 0; i < g_nitems; i++) {
        if (g_items[i].unlocked) done[k++] = g_items[i];
        else { if (n != i) g_items[n] = g_items[i]; n++; }
    }
    memcpy(g_items + n, done, (size_t)k * sizeof *done);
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
        sort_items();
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
    static char text[160];
    static unsigned tick;
    if (mods < 0 || tick++ % 300 == 0) {
        const char* name = mods_replace_name();
        mods = name || mods_data_changes();
        snprintf(text, sizeof text, name ? "Paused: the mod \"%.80s\" changes the game. Turn it off on the Mods page and restart."
                                         : "Paused: a mod that changes the game is on.", name ? name : "");
    }
    if (netplay_in_session()) return "Paused in online rooms.";
    if (settings_inf_air() || settings_inf_rings() || settings_no_ring_drain() || settings_keep_level())
        return "Paused: a cheat is on.";
    if (mods) return text;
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

#endif  /* SR_RETROACH */

static int list_count(void) { return g_view.status == ACH_ACTIVE && g_nitems ? g_nitems : g_own_n; }

/* Where the list is: 1 Mode Select, right of the rows; 2 the race's pause menu, right of its box (the list alone, small;
 * its rows only use up and down). The pause task: 8193637C, state 4 while its rows take presses, 5 in a question. */
static int list_place(void) {
    int mode_select_plain(void);
    int netplay_pause_rows(void);
    if (!g_on && !own_ach_on()) return 0;
    return mode_select_plain() ? 1 : !netplay_in_session() && netplay_pause_rows() ? 2 : 0;
}

/* The Mode Select button. Its presses are taken from the controller before the game reads it, so the game's own cursor
 * stays where it is; after leaving the button the pad stays quiet until the stick and A / B are let go. */
static atomic_int g_btn_shown, g_btn_focus, g_btn_row;
static unsigned g_btn_sound;
void ach_menu_pad(int port, GcPad* p) {
    static uint8_t quiet[4], held[4];
    static uint64_t again[4];  /* a held stick goes on through the list */
    if (port < 0 || port > 3) return;
    static unsigned open_for[4];
    const int place = list_place(), top = place == 2;  /* top: the first row (Mode Select: 0, the button) */
    open_for[port] = place ? open_for[port] + 1 : 0;
    int show = open_for[port] > (place == 2 ? 2 : 40) ? place : 0;  /* once the rows have slid in */
    if (port && open_for[port] && !show) return;
    g_btn_shown = show;
    if (!show) { g_btn_focus = 0; quiet[port] = 0; held[port] = 1; return; }
    int right = p->stick_x > 0x80 + 48 || (p->buttons & 0x2), left = p->stick_x < 0x80 - 48 || (p->buttons & 0x1);
    int vert = p->stick_y > 0x80 + 48 || p->stick_y < 0x80 - 48 || (p->buttons & 0xC);
    int down = right || left || vert || (p->buttons & 0x300);
    int press = down && !held[port];
    const uint64_t now = platform_now_ns();
    int step = vert && !(p->buttons & 0x300) ? (p->stick_y > 0x80 + 48 || (p->buttons & 0x8) ? -1 : 1) : 0;
    if (press) again[port] = now + 350000000ull;
    else if (step && now >= again[port]) again[port] = now + 90000000ull;
    else step = 0;
    held[port] = (uint8_t)down;
    if (!down) quiet[port] = 0;
    if (!g_btn_focus) {
        if (press && right && !vert && (place == 1 || list_count())) { g_btn_focus = place; g_btn_sound = 0xA9000000u; }
    } else if (step) {
        const int n = list_count(), at = g_btn_focus == 2 ? g_btn_row + 1 : 0,   /* 0 = the button */
                  to = at + step < top ? n : at + step > n ? top : at + step;  /* round and round */
        if (press || (to == at + step && to > 0)) {  /* a held stick stops at both ends */
            g_btn_focus = to ? 2 : 1;
            g_btn_row = to ? to - 1 : 0;
            g_btn_sound = 0xA9000000u;
        }
    } else if (press && g_btn_focus == 1 && (p->buttons & 0x100)) {
        g_settings.original_rules = !g_settings.original_rules;
        settings_apply();
        rt_log("[ra] Original rules %s (Mode Select)", g_settings.original_rules ? "on" : "off");
        g_btn_sound = 0xA9000100u;
    } else if (press && (left || (p->buttons & 0x200))) {
        g_btn_focus = 0;
        quiet[port] = 1;
        g_btn_sound = p->buttons & 0x200 ? 0xA9000200u : 0xA9000000u;
    }
    if (g_btn_focus || quiet[port]) {  /* START too: it accepts a row like A; the pause menu it closes, as always */
        p->buttons &= (uint16_t)(place == 2 ? ~0x030Fu : ~0x130Fu);
        p->stick_x = p->stick_y = 0x80;
    }
}
int ach_menu_button(int* focused) { *focused = g_btn_focus; return g_btn_shown; }
int ach_menu_row(void) { return g_btn_row; }
unsigned ach_badge_serial(void) { return g_badge_serial; }
unsigned ach_menu_sound(void) { unsigned s = g_btn_sound; g_btn_sound = 0; return s; }
void f_80089120(Cpu* c);
void ach_pause_sound(Cpu* c) {  /* patches.txt, the pause task */
    unsigned id = g_btn_shown == 2 ? ach_menu_sound() : 0;
    if (!id) return;
    Cpu s = *c;
    s.r[3] = id;
    f_80089120(&s);
}

static void saves_dir(char* out, size_t n) {
    const char* s = platform_settings_path();
    const char* slash = strrchr(s, '/');
    if (slash) snprintf(out, n, "%.*s", (int)(slash - s), s);
    else snprintf(out, n, ".");
}

#ifdef SR_RETROACH
static void ra_init(const char* disc) {
    char dir[256], version[32];
    size_t n = 0;
    if (getenv("SR_REPLAY") || getenv("SR_NET") || getenv("SR_PERFTEST")) return;
    saves_dir(dir, sizeof dir);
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
    snprintf(g_dir, sizeof g_dir, "%s", dir);
    if (getenv("SR_RA_HOST")) {  /* tests: a pretend server on this PC */
        snprintf(g_test_host, sizeof g_test_host, "%s/", getenv("SR_RA_HOST"));
        rl_ra_set_host(getenv("SR_RA_HOST"));
    }
    g_on = rl_ra_enable("RidersRebuilt", n ? version : "0.0.1");
    if (!g_on) { rt_log("[ra] RetroAchievements could not start"); return; }
    rl_ra_load_game_file(disc);  /* waits for the sign-in */
    rt_log("[ra] ready as %s", rl_ra_user_agent());
    if (getenv("SR_RA_HOST") && getenv("SR_RA_LOGIN")) ach_sign_in(getenv("SR_RA_LOGIN"), "test");  /* tests, with SR_RA_HOST only */
    copy_state();
}

static void ra_frame(void) {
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

#endif

void ach_init(const char* disc) {
    char dir[256];
    mtx_init(&g_lock, mtx_plain);
    g_ready = 1;
    saves_dir(dir, sizeof dir);
    own_ach_init(dir);
#ifdef SR_RETROACH
    ra_init(disc);
#else
    (void)disc;
#endif
}

void ach_frame(void) {
    own_ach_frame();
    copy_own();
#ifdef SR_RETROACH
    ra_frame();
#endif
}

int ach_supported(void) { return g_on; }

void ach_own_view(AchOwn* v) {
    if (!g_ready) { memset(v, 0, sizeof *v); return; }
    mtx_lock(&g_lock);
    *v = g_own;
    mtx_unlock(&g_lock);
}

int ach_own_items(AchItem* out, int max) {
    if (!g_ready) return 0;
    mtx_lock(&g_lock);
    int n = g_own_n < max ? g_own_n : max;
    memcpy(out, g_own_items, (size_t)n * sizeof *out);
    mtx_unlock(&g_lock);
    return n;
}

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

#ifdef SR_RETROACH
/* ---- badges: small PNG pictures from the site, kept in saves/achievements/ ---- */
unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* comp, int req_comp);
void stbi_image_free(void* p);
void rl__ra_http_builtin(const char* url, const char* post_data, const char* content_type, const char* user_agent,
                         rl_ra_http_done_fn done, void* token, void* ud);  /* the library's own downloader (rl_ra_http.c) */

static int badge_path(const char* url, char* out, size_t n) {  /* .../Badge/00234_lock.png -> <saves>/achievements/00234_lock.png */
    const char* name = strrchr(url, '/');
    if (!name || !name[1] || strlen(++name) > 40) return 0;
    for (const char* p = name; *p; p++)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '_' || *p == '-' || *p == '.'))
            return 0;
    snprintf(out, n, "%s/achievements/%s", g_dir, name);
    return 1;
}

/* The site's badges are 64 x 64 and stay as they are, pixel for pixel; its game icons are 96 x 96: averaged down to 64. */
static unsigned char* badge_decode(const void* png, size_t len) {
    int w = 0, h = 0, comp;
    if (len < 8 || len > 1u << 20) return NULL;
    unsigned char* px = stbi_load_from_memory(png, (int)len, &w, &h, &comp, 4);
    unsigned char* out = px && w > 0 && h > 0 ? malloc(64 * 64 * 4) : NULL;
    for (int i = 0; out && i < 64 * 64; i++) {
        /* source pixels under this one, weighted by the part covered (in 1/64 of a source pixel) */
        const int x0 = i % 64 * w, x1 = x0 + w, y0 = i / 64 * h, y1 = y0 + h;
        uint64_t sum[4] = {0};
        for (int y = y0 / 64; y * 64 < y1; y++)
            for (int x = x0 / 64; x * 64 < x1; x++) {
                const int cw = (x1 < x * 64 + 64 ? x1 : x * 64 + 64) - (x0 > x * 64 ? x0 : x * 64);
                const int ch = (y1 < y * 64 + 64 ? y1 : y * 64 + 64) - (y0 > y * 64 ? y0 : y * 64);
                for (int c = 0; c < 4; c++) sum[c] += (uint64_t)px[((size_t)y * w + x) * 4 + c] * (unsigned)(cw * ch);
            }
        for (int c = 0; c < 4; c++) out[i * 4 + c] = (unsigned char)((sum[c] + (uint64_t)w * h / 2) / ((uint64_t)w * h));
    }
    stbi_image_free(px);
    return out;
}

static void badge_done(void* token, int status, const char* body, size_t len) {  /* the downloader's thread */
    Badge* b = token;
    char path[320];
    unsigned char* px = status == 200 && body ? badge_decode(body, len) : NULL;
    if (px && badge_path(b->url, path, sizeof path)) {
        FILE* f = fopen(path, "wb");
        if (f) { fwrite(body, 1, len, f); fclose(f); }
    }
    if (!px) rt_log("[ra] badge not loaded (%d): %s", status, b->url);
    mtx_lock(&g_lock);
    b->rgba = px;
    b->state = px ? 2 : 3;
    g_loading--;
    g_badge_serial++;
    mtx_unlock(&g_lock);
}

const unsigned char* ach_badge(const char* url) {
    static const char site[] = "https://media.retroachievements.org/";
    if (!g_on || !url[0] || (strncmp(url, site, sizeof site - 1) && !(g_test_host[0] && !strncmp(url, g_test_host, strlen(g_test_host)))))
        return NULL;
    Badge* b = NULL;
    mtx_lock(&g_lock);
    for (int i = 0; i < g_nbadges && !b; i++) if (!strcmp(g_badges[i].url, url)) b = &g_badges[i];
    int known = b != NULL;
    const unsigned char* px = known ? b->rgba : NULL;
    if (!known && g_nbadges < MAX_BADGES && g_loading < 4) {  /* a few at a time; the caller asks again */
        b = &g_badges[g_nbadges++];
        snprintf(b->url, sizeof b->url, "%s", url);
        b->state = 1;
        g_loading++;
    }
    mtx_unlock(&g_lock);
    if (known || !b) return px;
    char path[320];
    if (badge_path(url, path, sizeof path)) {
        FILE* f = fopen(path, "rb");
        if (f) {
            unsigned char buf[65536];
            size_t n = fread(buf, 1, sizeof buf, f);
            fclose(f);
            unsigned char* kept = badge_decode(buf, n);
            if (kept) {
                mtx_lock(&g_lock);
                b->rgba = kept;
                b->state = 2;
                g_loading--;
                mtx_unlock(&g_lock);
                return kept;
            }
        }
        snprintf(path, sizeof path, "%s/achievements", g_dir);
        MKDIR(path);
    }
    rl__ra_http_builtin(url, NULL, NULL, rl_ra_user_agent(), badge_done, b, NULL);
    return NULL;
}

static int badge_waiting(const char* url) {  /* with g_lock: still on its way */
    for (int i = 0; i < g_nbadges; i++) if (!strcmp(g_badges[i].url, url)) return g_badges[i].state == 1;
    return 0;
}

#else
const unsigned char* ach_badge(const char* url) { (void)url; return NULL; }
static int badge_waiting(const char* url) { (void)url; return 0; }
#endif

int ach_toast_sound(void) {
    if (!g_toast_sound) return 0;
    g_toast_sound = 0;
    return 1;
}

int ach_toast(AchToast* t) {
    char url[160] = "";
    if (!g_ready) return 0;
    uint64_t now = platform_now_ns();
    mtx_lock(&g_lock);
    if (g_toast_start && now - g_toast_start >= TOAST_NS) {
        memmove(g_toasts, g_toasts + 1, (size_t)(--g_ntoasts) * sizeof *g_toasts);
        g_toast_start = g_toast_asked = 0;
    }
    if (g_ntoasts && !g_toast_start && !g_toast_asked) {
        g_toast_asked = now;
        memcpy(url, g_toasts[0].image, sizeof url);
    }
    mtx_unlock(&g_lock);
    if (url[0]) ach_badge(url);  /* ask for the picture first, then slide in with it */
    mtx_lock(&g_lock);
    if (g_ntoasts && !g_toast_start && (!badge_waiting(g_toasts[0].image) || now - g_toast_asked > BADGE_WAIT_NS)) {
        g_toast_start = now;
        if (g_toasts[0].kind != ACH_TOAST_MESSAGE) g_toast_sound = 1;
    }
    int on = g_ntoasts && g_toast_start;
    if (on) {
        *t = g_toasts[0];
        t->age = (float)((double)(now - g_toast_start) * 1e-9);
    }
    mtx_unlock(&g_lock);
    return on;
}
