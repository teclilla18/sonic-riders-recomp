/* The achievements' shared part: the pop-ups, the copies the menu draws from, their pictures, and the Original Rules
 * button and the list on Mode Select and beside the pause menu. What is earned, and when: own_ach.c.
 *
 * Notes: docs/notes/achievements-list.md. */
#include "achievements.h"

#include <ctype.h>
#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include "game_addrs.h"
#include "own_ach.h"
#include "runtime.h"
#include "settings.h"

#define MAX_TOASTS 8
#define TOAST_NS ((uint64_t)(ACH_TOAST_S * 1e9f))
#define MAX_OWN 128

int netplay_in_session(void);

static mtx_t g_lock;                 /* everything below up to g_ready */
static AchToast g_toasts[MAX_TOASTS];
static int g_ntoasts;
static unsigned g_serial;
static uint64_t g_toast_start;
static int g_toast_sound;
static AchItem g_own_items[MAX_OWN];
static int g_own_n;
static AchOwn g_own;
static atomic_uint g_list_serial;
static int g_ready;                  /* ach_init has run */

void ach_push_own(int kind, const char* title, const char* text, int number) {
    mtx_lock(&g_lock);
    if (g_ntoasts < MAX_TOASTS) {
        AchToast* t = &g_toasts[g_ntoasts++];
        t->serial = ++g_serial;
        t->kind = kind;
        t->number = number;
        snprintf(t->title, sizeof t->title, "%s", title);
        snprintf(t->text, sizeof t->text, "%s", text);
    }
    mtx_unlock(&g_lock);
}

/* the list, copied for the menu */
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
    g_list_serial++;
    mtx_unlock(&g_lock);
}

/* Where the list is: 1 Mode Select, right of the rows; 2 the race's pause menu, right of its box (the list alone, small;
 * its rows only use up and down). The pause task: 8193637C, state 4 while its rows take presses, 5 in a question. */
static int list_place(void) {
    int mode_select_plain(void);
    int netplay_pause_rows(void);
    if (!own_ach_on()) return 0;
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
        if (press && right && !vert && (place == 1 || g_own_n)) { g_btn_focus = place; g_btn_sound = 0xA9000000u; }
    } else if (step) {
        const int n = g_own_n, at = g_btn_focus == 2 ? g_btn_row + 1 : 0,   /* 0 = the button */
                  to = at + step < top ? n : at + step > n ? top : at + step;  /* round and round */
        if (press || (to == at + step && to > 0)) {  /* a held stick stops at both ends */
            g_btn_focus = to ? 2 : 1;
            g_btn_row = to ? to - 1 : 0;
            g_btn_sound = 0xA9000000u;
        }
    } else if (press && g_btn_focus == 1 && (p->buttons & 0x100)) {
        g_settings.original_rules = !g_settings.original_rules;
        settings_apply();
        rt_log("[ach] Original rules %s (Mode Select)", g_settings.original_rules ? "on" : "off");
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
unsigned ach_list_serial(void) { return g_list_serial; }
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

void ach_init(void) {
    char dir[256];
    mtx_init(&g_lock, mtx_plain);
    g_ready = 1;
    saves_dir(dir, sizeof dir);
    own_ach_init(dir);
}

void ach_frame(void) {
    own_ach_frame();
    copy_own();
}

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

int ach_toast_sound(void) {
    if (!g_toast_sound) return 0;
    g_toast_sound = 0;
    return 1;
}

int ach_toast(AchToast* t) {
    if (!g_ready) return 0;
    const uint64_t now = platform_now_ns();
    mtx_lock(&g_lock);
    if (g_toast_start && now - g_toast_start >= TOAST_NS) {
        memmove(g_toasts, g_toasts + 1, (size_t)(--g_ntoasts) * sizeof *g_toasts);
        g_toast_start = 0;
    }
    if (g_ntoasts && !g_toast_start) {
        g_toast_start = now;
        if (g_toasts[0].kind != ACH_TOAST_MESSAGE) g_toast_sound = 1;
    }
    const int on = g_ntoasts > 0;
    if (on) {
        *t = g_toasts[0];
        t->age = (float)((double)(now - g_toast_start) * 1e-9);
    }
    mtx_unlock(&g_lock);
    return on;
}

/* ---- pictures ---- */
unsigned char* stbi_load(const char* path, int* x, int* y, int* comp, int req_comp);  /* texpack.c; PNG and JPEG */
int stbi_info(const char* path, int* x, int* y, int* comp);
void stbi_image_free(void* p);

/* A name to compare: letters and digits in lower case, without the ending and a number in front ("08 Excuse Me!.png" ->
 * "excuseme"): a file name cannot hold every letter of a title. *number: that number, 0 = none. */
static void plain_name(const char* name, int ending, char* out, size_t n, int* number) {
    const char* dot = ending ? strrchr(name, '.') : NULL;
    size_t k = 0;
    *number = 0;
    for (; isdigit((unsigned char)*name) && *number < 1000; name++) *number = *number * 10 + *name - '0';
    for (; *name && name != dot; name++)
        if (isalnum((unsigned char)*name) && k + 1 < n) out[k++] = (char)tolower((unsigned char)*name);
    out[k] = 0;
}

/* the middle square of any picture, averaged to ACH_PIC (alpha weighted: no dark fringes) */
static unsigned char* picture_load(const char* path) {
    int w = 0, h = 0, comp;
    if (!stbi_info(path, &w, &h, &comp) || w < 1 || h < 1 || w > 4096 || h > 4096) return NULL;
    unsigned char* px = stbi_load(path, &w, &h, &comp, 4);
    unsigned char* out = px ? malloc(ACH_PIC * ACH_PIC * 4) : NULL;
    const int side = w < h ? w : h, ox = (w - side) / 2, oy = (h - side) / 2;
    for (int i = 0; out && i < ACH_PIC * ACH_PIC; i++) {
        const int tx = i % ACH_PIC, ty = i / ACH_PIC;
        const int x0 = tx * side / ACH_PIC, y0 = ty * side / ACH_PIC;
        int x1 = (tx + 1) * side / ACH_PIC, y1 = (ty + 1) * side / ACH_PIC;
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        uint64_t sum[3] = {0}, a = 0;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                const unsigned char* p = px + ((size_t)(y + oy) * w + x + ox) * 4;
                for (int k = 0; k < 3; k++) sum[k] += (uint64_t)p[k] * p[3];
                a += p[3];
            }
        for (int k = 0; k < 3; k++) out[i * 4 + k] = a ? (unsigned char)((sum[k] + a / 2) / a) : 0;
        out[i * 4 + 3] = (unsigned char)(a / ((uint64_t)(x1 - x0) * (y1 - y0)));
    }
    stbi_image_free(px);
    return out;
}

const unsigned char* ach_picture(int number) {
    static struct { char file[96]; unsigned char* px; } pic[MAX_OWN + 1];  /* file: until it is loaded, or fails */
    static int listed;
    if (!listed) {
        listed = 1;
        DIR* d = opendir("achievements");
        int found = 0;
        for (struct dirent* e; d && (e = readdir(d));) {
            const char* dot = strrchr(e->d_name, '.');
            char name[96], title[96];
            int file_no, no;
            if (!dot || e->d_name[0] == '.' || strlen(e->d_name) >= sizeof pic[0].file) continue;
            const char kind = (char)tolower((unsigned char)dot[1]);
            if (kind != 'p' && kind != 'j') continue;
            plain_name(e->d_name, 1, name, sizeof name, &file_no);
            int at = 0;
            if (!name[0]) at = own_ach_title(file_no) ? file_no : 0;
            else for (int i = 1; !at && i <= MAX_OWN && own_ach_title(i); i++) {
                plain_name(own_ach_title(i), 0, title, sizeof title, &no);
                if (!strcmp(name, title)) at = i;
            }
            if (!at) { rt_log("[ach] no achievement is called \"%s\": picture not used", e->d_name); continue; }
            snprintf(pic[at].file, sizeof pic[at].file, "%s", e->d_name);
            found++;
        }
        if (d) closedir(d);
        rt_log("[ach] %d picture(s) in the achievements folder", found);
    }
    if (number < 1 || number > MAX_OWN) return NULL;
    if (pic[number].file[0]) {
        char path[128];
        snprintf(path, sizeof path, "achievements/%s", pic[number].file);
        pic[number].file[0] = 0;
        pic[number].px = picture_load(path);
        if (!pic[number].px) rt_log("[ach] %s: not a PNG or JPEG picture of at most 4096 x 4096", path);
    }
    return pic[number].px;
}
