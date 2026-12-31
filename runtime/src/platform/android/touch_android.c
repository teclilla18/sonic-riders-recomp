/* Touch controls for phones (docs/ANDROID_PLAN.md section 7), drawn by render_vk.c (vk_touch.frag).
 *
 * Sonic Riders' controls (GameCube): stick = steer / tricks in the air, A = jump (hold to charge),
 * B or X = boost, L or R = drift (held), L+R = tornado (or leave turbulence), START = pause.
 * Layout, in units of the screen height H (so it scales with the phone), mirrored for the thumbs:
 *   left half: a floating stick that appears where the thumb lands (base radius 0.16 H; dead zone 12% in
 *     races, 35% with a gentler start in the game's menus: stick_value),
 *     and whose base follows the thumb when it is dragged far past the edge;
 *   right: JUMP (the largest, where the thumb rests), BOOST to its left, DRIFT above it, TORNADO between;
 *     a thumb can slide from one to another without lifting (the button under it is the one pressed);
 *   top corners: PAUSE (a circle with START in it) on the right, MENU (the settings overlay) on the left, small and out of the
 *     way; both clear of the camera cutout (side margin 0.09 H).
 * The whole GameCube pad (user, 2026-12-18, with the maintainer's button pictures): around A (JUMP) as on the pad,
 *   B lower left, X right (switches the Riders / Soap Shoes on a Shoes card), Y above; L+R (TORNADO) left of Y;
 *   R high above the right cluster and Z between R and X; L high on the left above the stick's thumb; START at the
 *   bottom middle. Sizes: A 0.105 U, the others 0.058-0.085 U (iPhone: U = 340 pt, so the smallest drawn ~6.4 mm and
 *   ~8 mm with the 1.25x hit margin, above Apple's 44 pt and Google's 48 dp minimum touch targets).
 * The player's own layout (Controls page, 2026-12-30): ready-made layouts, size, visibility, every button moved by finger, shared as
 *   a short text code; one for phone-shaped screens and one for big ones (an unfolded phone, a tablet): touch_layout.ini.
 * While the menu is open, fingers act on it (overlay_pointer). Using a gamepad hides the controls until
 * the screen is touched again. */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "overlay.h"
#include "touch_android.h"

enum { B_Z = 0x10, B_R = 0x20, B_L = 0x40, B_A = 0x100, B_B = 0x200, B_X = 0x400, B_Y = 0x800, B_START = 0x1000 };
enum { C_JUMP, C_BOOST, C_DRIFT, C_TORNADO, C_PAUSE, C_MENU, C_SWITCH, C_Y, C_L, C_Z, C_COUNT };

typedef struct { float cx, cy, r; int icon; uint16_t buttons; float tint[3]; int hidden; } Control;

#define MAX_FINGERS 10
typedef struct {
    SDL_FingerID id;
    int used;
    int role;      /* 0 stick, 1 buttons, 2 the open menu, 3 menu button, 4 moves a button (the editor) */
    float x, y;    /* pixels */
} Finger;

static Control g_c[C_COUNT];
static int g_w, g_h;
static Finger g_f[MAX_FINGERS];
static int g_visible = 1;
static int g_stick_finger = -1;
static float g_base_x, g_base_y;       /* the stick's centre while held */
static float g_stick_vx, g_stick_vy;   /* thumb from the base, in base radii (up to 1.6), y down */
static unsigned g_pressed;             /* bit per control */
static uint64_t g_start_until;         /* PAUSE held at least this long (the game polls once a frame) */
static uint64_t g_tap_until[C_COUNT];  /* X, Y, Z likewise: a quick tap still reaches the game */
static float g_ov[4] = {0, 0, 1, 1};   /* the menu image on screen */

/* g_u: the size unit of the controls: the screen height (Android). On iOS a fixed physical size, 340 points
 * (~55 mm) on the iPhone, 390 on an iPad (user, 2026-11-08: smaller, sized for fingers of kids and adults): A
 * ~13.5 mm across, B/R ~10 mm, L+R and START ~7.5 mm drawn, ~9 mm with the 1.25x hit margin (thumb-target
 * minimum in the touch literature: 9-10 mm). Never larger than the screen height. */
static float g_u;
static float g_sx, g_sy, g_sr;  /* the stick: where it rests, its radius */

/* ---- the player's own layout ---- */
#define P_COUNT (C_COUNT + 1)  /* the controls, then the stick */
typedef struct { int8_t side, hidden; float x, y, r; } Place;  /* side 0 left, 1 middle, 2 right edge; in units of g_u */
typedef struct { int preset, size, see, own; Place at[P_COUNT]; } Pad;  /* own: at[] is filled (kept while a ready-made one is used) */
static Pad g_pad[2] = {{TOUCH_STANDARD, 100, 100, 0, {{0}}}, {TOUCH_STANDARD, 100, 100, 0, {{0}}}};  /* phone shape, big screen */
static int g_big, g_loaded, g_sel = -1;
static float g_grab_x, g_grab_y;
static Pad* pad(void) { return &g_pad[g_big]; }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The code: "RRPAD1-" and base32 (A-Z 2-7: chat programs leave it alone) of size, visibility, for each control flags, x, y (1/1000
 * unit) and r (1/500), then a check sum. */
#define CODE_HEAD "RRPAD1-"
#define CODE_BYTES (2 + P_COUNT * 6 + 2)
static unsigned code_sum(const uint8_t* b, int n) {
    unsigned h = 0x9E37u;
    for (int i = 0; i < n; i++) h = (h * 33u + b[i]) & 0xFFFFu;
    return h;
}
static void code_make(const Pad* p, char* out, size_t size) {
    uint8_t b[CODE_BYTES];
    int n = 0;
    b[n++] = (uint8_t)p->size;
    b[n++] = (uint8_t)p->see;
    for (int i = 0; i < P_COUNT; i++) {
        const int x = clampi((int)lroundf(p->at[i].x * 1000.0f), -32000, 32000), y = clampi((int)lroundf(p->at[i].y * 1000.0f), -32000, 32000);
        b[n++] = (uint8_t)(p->at[i].side | (p->at[i].hidden ? 4 : 0));
        b[n++] = (uint8_t)(x >> 8); b[n++] = (uint8_t)x;
        b[n++] = (uint8_t)(y >> 8); b[n++] = (uint8_t)y;
        b[n++] = (uint8_t)clampi((int)lroundf(p->at[i].r * 500.0f), 0, 255);
    }
    const unsigned sum = code_sum(b, n);
    b[n++] = (uint8_t)(sum >> 8); b[n++] = (uint8_t)sum;
    size_t o = (size_t)snprintf(out, size, "%s", CODE_HEAD);
    unsigned acc = 0;
    for (int i = 0; i < n * 8; i += 5) {
        for (int k = 0; k < 5; k++) acc = acc << 1 | (i + k < n * 8 ? (unsigned)(b[(i + k) >> 3] >> (7 - ((i + k) & 7))) & 1u : 0u);
        if (o + 1 < size) out[o++] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"[acc & 31u];
    }
    out[o < size ? o : size - 1] = 0;
}
/* a code anywhere in the text (a whole chat message may be pasted; line breaks inside the code are skipped); 0 = none or damaged */
static int code_read(const char* text, Pad* p) {
    const char* c = NULL;
    for (const char* t = text; *t && !c; t++) {
        size_t k = 0;
        while (CODE_HEAD[k] && toupper((unsigned char)t[k]) == CODE_HEAD[k]) k++;
        if (!CODE_HEAD[k]) c = t + k;
    }
    if (!c) return 0;
    uint8_t b[CODE_BYTES];
    int n = 0, bits = 0;
    unsigned acc = 0;
    for (; *c && n < CODE_BYTES; c++) {
        const int u = toupper((unsigned char)*c);
        if (u == ' ' || u == '\n' || u == '\r' || u == '\t') continue;
        const int v = u >= 'A' && u <= 'Z' ? u - 'A' : u >= '2' && u <= '7' ? u - '2' + 26 : -1;
        if (v < 0) return 0;
        acc = (acc << 5 | (unsigned)v) & 0xFFFFu;
        bits += 5;
        if (bits >= 8) { bits -= 8; b[n++] = (uint8_t)(acc >> bits); }
    }
    if (n != CODE_BYTES || code_sum(b, n - 2) != ((unsigned)b[n - 2] << 8 | b[n - 1])) return 0;
    Pad q = {TOUCH_OWN, clampi(b[0], 50, 150), clampi(b[1], 20, 150), 1, {{0}}};
    for (int i = 0; i < P_COUNT; i++) {
        const uint8_t* e = b + 2 + i * 6;
        q.at[i].side = (int8_t)clampi(e[0] & 3, 0, 2);
        q.at[i].hidden = i != C_MENU && i != C_COUNT && (e[0] & 4);
        q.at[i].x = (float)(int16_t)(e[1] << 8 | e[2]) / 1000.0f;
        q.at[i].y = (float)(int16_t)(e[3] << 8 | e[4]) / 1000.0f;
        q.at[i].r = clampf((float)e[5] / 500.0f, 0.03f, 0.30f);
    }
    *p = q;
    return 1;
}

const char* platform_settings_path(void);
static void pad_path(char* out, size_t n) {
    const char *sp = platform_settings_path(), *slash = strrchr(sp, '/');
    snprintf(out, n, "%.*stouch_layout.ini", slash ? (int)(slash - sp + 1) : 0, sp);
}
static void pad_load(void) {
    if (g_loaded) return;
    g_loaded = 1;
    char path[512], line[400], code[300];
    pad_path(path, sizeof path);
    FILE* f = fopen(path, "r");
    if (!f) return;
    Pad* p = NULL;
    int v;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "[phone]", 7)) p = &g_pad[0];
        else if (!strncmp(line, "[big]", 5)) p = &g_pad[1];
        else if (!p) continue;
        else if (sscanf(line, "layout = %d", &v) == 1 && v >= 0 && (v < TOUCH_OWN || (v == TOUCH_OWN && p->own))) p->preset = v;
        else if (sscanf(line, "size = %d", &v) == 1) p->size = clampi(v, 50, 150);
        else if (sscanf(line, "visible = %d", &v) == 1) p->see = clampi(v, 20, 150);
        else if (sscanf(line, "own = %299s", code) == 1 && !code_read(code, p)) rt_log("[touch] touch_layout.ini: a layout could not be read, standard used");
    }
    fclose(f);
}
void touch_layout_save(void) {
    char path[512], code[300];
    pad_path(path, sizeof path);
    FILE* f = fopen(path, "w");
    if (!f) { rt_log("[touch] cannot write %s", path); return; }
    fprintf(f, "# Touch buttons (menu > Controls). Delete this file for the standard layout.\n");
    for (int k = 0; k < 2; k++) {
        const Pad* p = &g_pad[k];
        fprintf(f, "[%s]\n", k ? "big" : "phone");
        if (p->own) { code_make(p, code, sizeof code); fprintf(f, "own = %s\n", code); }
        fprintf(f, "layout = %d\nsize = %d\nvisible = %d\n", p->preset, p->size, p->see);
    }
    fclose(f);
}

#ifdef __ANDROID__
/* Android: the screen's height, but at most 430 dp (~7 cm; phones are 360-430 dp high in landscape), as iOS does with points: on an
 * unfolded phone or a tablet the buttons were up to twice as big as thumbs need (a player's Z Fold, 2026-12-30). */
static float android_unit(float H) {
    float dpi = 0.0f;
    const char* t = getenv("SR_TOUCH_DPI");  /* testing: the screen's density */
    if (t && atof(t) > 0) dpi = (float)atof(t);
    else if (SDL_GetDisplayDPI(0, &dpi, NULL, NULL) != 0) dpi = 0.0f;
    const float most = 430.0f * dpi / 160.0f;
    return dpi >= 100.0f && most < H ? most : H;
}
#endif
static float g_lift;  /* iOS: the bottom controls sit this much higher (user: "slightly up", 2026-11-08) */
static void layout(int w, int h) {
    if (w == g_w && h == g_h) return;
    if (g_w && g_sel >= 0) g_sel = -1;
    g_w = w;
    g_h = h;
    pad_load();
    float H = (float)h, W = (float)w, U = H;
    g_big = W < 1.65f * H;
    const Pad* const own = pad();
#ifdef __ANDROID__
    U = android_unit(H);
#endif
#ifdef SR_IOS
    SDL_Rect r;
    if (SDL_GetDisplayBounds(0, &r) == 0 && r.w > 0 && r.h > 0) {
        float short_pt = (float)(r.w < r.h ? r.w : r.h), px_per_pt = (float)(w < h ? w : h) / short_pt;
        float unit_pt = short_pt >= 600.0f ? 390.0f : 340.0f;  /* iPad: a bit bigger (user, 2026-11-08) */
        if (unit_pt * px_per_pt < U) U = unit_pt * px_per_pt;
    }
#endif
#ifdef SR_IOS  /* ~5 mm on the iPhone, ~2.5 cm on an iPad (more spare height, thumbs rest higher) */
    g_lift = 0.04f * H + 0.2f * (H - U);
#else
    g_lift = 0.2f * (H - U);  /* none on a phone */
#endif
    U *= (float)own->size / 100.0f;
    g_u = U;
    float mx = 0.09f * U, by = H - g_lift;  /* by: the bottom edge the lower controls are placed from */
    /* the right group's A: 0.21 U in from the right margin (user, 2026-12-18: X and Z were too close to the edge) */
    float jx = W - mx - 0.21f * U, jy = by - 0.21f * U;
#ifdef SR_IOS
    jx -= 0.07f * U;  /* the right-hand buttons a little in from the edge (~4 mm; user, 2026-11-08) */
#endif
    {   /* the whole right cluster another ~4 mm in (user, 2026-12-27); less on a squarer screen, where B would reach START */
        float in = jx - (0.5f * W + 0.36f * U);
        jx -= in < 0.0f ? 0.0f : in < 0.06f * U ? in : 0.06f * U;
    }
    /* the pad's right side around A (centre distances: B 0.22, X 0.15, Y 0.16, Z 0.29, R 0.40 U; Y-Z 0.19, Z-R 0.16, seen on the S23) */
    g_c[C_JUMP] = (Control){jx, jy, 0.105f * U, 1, B_A, {0.35f, 0.75f, 1.0f}};
    g_c[C_BOOST] = (Control){jx - 0.205f * U, jy + 0.075f * U, 0.072f * U, 2, B_B, {1.0f, 0.70f, 0.25f}};
    g_c[C_SWITCH] = (Control){jx + 0.145f * U, jy - 0.045f * U, 0.075f * U, 0, B_X, {0.8f, 0.8f, 0.85f}};
    g_c[C_Y] = (Control){jx - 0.035f * U, jy - 0.16f * U, 0.085f * U, 0, B_Y, {0.8f, 0.8f, 0.85f}};
    g_c[C_TORNADO] = (Control){jx - 0.235f * U, jy - 0.13f * U, 0.058f * U, 4, B_L | B_R, {0.85f, 0.60f, 1.0f}};
    g_c[C_Z] = (Control){jx + 0.135f * U, jy - 0.255f * U, 0.075f * U, 0, B_Z, {0.7f, 0.6f, 0.9f}};
    g_c[C_DRIFT] = (Control){jx + 0.03f * U, jy - 0.40f * U, 0.13f * U, 3, B_R, {0.55f, 1.0f, 0.55f}};
    /* L: the same height on the left, above where the steering thumb rests (stick_home) */
    g_c[C_L] = (Control){mx + 0.17f * U, jy - 0.40f * U, 0.13f * U, 0, B_L, {0.8f, 0.8f, 0.85f}};
    /* START at the bottom middle, as on the pad (and away from the iPhone's Control Center corner) */
    g_c[C_PAUSE] = (Control){0.5f * W, by - 0.075f * U, 0.055f * U, 5, B_START, {0.9f, 0.9f, 0.9f}};
    g_c[C_MENU] = (Control){mx + 0.05f * U, 0.085f * U, 0.05f * U, 6, 0, {0.9f, 0.9f, 0.9f}};
    /* the stick at rest: a little north-east of the first layout (user, 2026-11-03) */
    g_sx = 0.36f * U;
    g_sy = by - 0.31f * U;
    g_sr = 0.16f * U;
    if (own->preset == TOUCH_SIMPLE) {  /* the first layout (to 2026-12-17): five big buttons */
        jx = W - mx - 0.15f * U;
        g_c[C_JUMP].cx = jx; g_c[C_JUMP].cy = jy; g_c[C_JUMP].r = 0.12f * U;
        g_c[C_BOOST].cx = jx - 0.28f * U; g_c[C_BOOST].cy = by - 0.13f * U; g_c[C_BOOST].r = 0.09f * U;
        g_c[C_DRIFT].cx = jx + 0.01f * U; g_c[C_DRIFT].cy = jy - 0.28f * U; g_c[C_DRIFT].r = 0.13f * U;
        g_c[C_TORNADO].cx = jx - 0.25f * U; g_c[C_TORNADO].cy = jy - 0.24f * U; g_c[C_TORNADO].r = 0.075f * U;
        g_c[C_SWITCH].hidden = g_c[C_Y].hidden = g_c[C_Z].hidden = g_c[C_L].hidden = 1;
    } else if (own->preset == TOUCH_LEFT_HANDED) {  /* mirrored; START and the menu button stay */
        for (int i = 0; i < C_COUNT; i++)
            if (i != C_PAUSE && i != C_MENU) g_c[i].cx = W - g_c[i].cx;
        g_sx = W - g_sx;
    } else if (own->preset == TOUCH_OWN) {
        for (int i = 0; i < P_COUNT; i++) {
            const Place* a = &own->at[i];
            const float x = 0.5f * W * (float)a->side + a->x * U, y = (i == C_MENU ? 0.0f : by) + a->y * U, rad = a->r * U;
            if (i == C_COUNT) { g_sx = x; g_sy = y; g_sr = rad; }
            else { g_c[i].cx = x; g_c[i].cy = y; g_c[i].r = rad; g_c[i].hidden = a->hidden; }
        }
    }
    for (int i = 0; i < C_COUNT; i++) {  /* always whole on the screen, whatever the size or the device the code came from */
        const float rad = g_c[i].r;
        g_c[i].cx = clampf(g_c[i].cx, rad, W - rad);
        g_c[i].cy = clampf(g_c[i].cy, rad, H - rad);
    }
    g_sx = clampf(g_sx, g_sr, W - g_sr);
    g_sy = clampf(g_sy, g_sr, H - g_sr);
    rt_log("[touch] layout %d for %dx%d (%s, unit %.0f px, lifted %.0f px)", own->preset, w, h, g_big ? "big" : "phone", U, g_lift);
}

static void relayout(void) {
    const int w = g_w, h = g_h, sel = g_sel;
    if (!w) return;
    g_w = 0;
    layout(w, h);
    g_sel = sel;
}

/* what is on the screen now becomes the player's own layout */
static void take_places(void) {
    Pad* p = pad();
    const float W = (float)g_w, by = (float)g_h - g_lift;
    for (int i = 0; i < P_COUNT; i++) {
        const float x = i == C_COUNT ? g_sx : g_c[i].cx, y = i == C_COUNT ? g_sy : g_c[i].cy, rad = i == C_COUNT ? g_sr : g_c[i].r;
        /* held to its own side, so a group stays together on another screen; only what sits in the very middle (START) stays there */
        const int side = fabsf(x - 0.5f * W) < 0.05f * W ? 1 : x < 0.5f * W ? 0 : 2;
        p->at[i] = (Place){(int8_t)side, (int8_t)(i < C_COUNT && g_c[i].hidden), (x - 0.5f * W * (float)side) / g_u,
                           (y - (i == C_MENU ? 0.0f : by)) / g_u, rad / g_u};
    }
    p->preset = TOUCH_OWN;
    p->own = 1;
}

/* ---- the Controls page (menu.cpp) ---- */
void touch_layout_get(int* preset, int* size, int* see, int* big, int* own) {
    pad_load();
    *preset = pad()->preset; *size = pad()->size; *see = pad()->see; *big = g_big; *own = pad()->own;
}
void touch_layout_set(int preset, int size, int see) {
    Pad* p = pad();
    if (preset >= 0 && (preset < TOUCH_OWN || (preset == TOUCH_OWN && p->own))) p->preset = preset;
    p->size = clampi(size, 50, 150);
    p->see = clampi(see, 20, 150);
    relayout();
}
void touch_layout_code(char* out, size_t size) {
    const Pad keep = *pad();
    if (keep.preset != TOUCH_OWN && g_w) take_places();
    code_make(pad(), out, size);
    *pad() = keep;
}
int touch_layout_use_code(const char* text) {
    if (!text || !code_read(text, pad())) return 0;
    relayout();
    touch_layout_save();
    return 1;
}
void touch_edit_begin(void) { g_sel = -1; }
/* the button picked in the editor: its name (NULL = none yet), its size against the standard one, whether it is hidden */
const char* touch_edit_selected(int* hidden, int* can_hide) {
    static const char* const names[P_COUNT] = {"A (jump)", "B (boost)", "R (drift)", "L + R (tornado)", "START", "Menu", "X", "Y", "L", "Z", "Stick"};
    if (g_sel < 0) return NULL;
    *hidden = g_sel < C_COUNT && g_c[g_sel].hidden;
    *can_hide = g_sel != C_MENU && g_sel != C_COUNT;
    return names[g_sel];
}
void touch_edit_resize(int step) {
    if (g_sel < 0) return;
    float* r = g_sel == C_COUNT ? &g_sr : &g_c[g_sel].r;
    *r = clampf(*r * (step > 0 ? 1.1f : 1.0f / 1.1f), 0.035f * g_u, 0.28f * g_u);
    take_places();
    relayout();
}
void touch_edit_hide(void) {
    if (g_sel < 0 || g_sel == C_MENU || g_sel == C_COUNT) return;
    g_c[g_sel].hidden = !g_c[g_sel].hidden;
    take_places();
}

static float stick_r(void) { return g_sr; }
static void stick_home(float* x, float* y) { *x = g_sx; *y = g_sy; }  /* where the base is shown while no thumb is on it */

/* the control under a point (generous: 1.25 x its radius), nearest centre first; -1 if none */
static int hit(float x, float y, int include_top) {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < C_COUNT; i++) {
        if (!include_top && (i == C_PAUSE || i == C_MENU)) continue;
        if (g_c[i].hidden) continue;
        float dx = x - g_c[i].cx, dy = y - g_c[i].cy, d = dx * dx + dy * dy, rr = g_c[i].r * 1.25f;
        if (d <= rr * rr && d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static void recompute_buttons(void) {
    unsigned p = 0;
    for (int i = 0; i < MAX_FINGERS; i++) {
        if (!g_f[i].used || g_f[i].role != 1) continue;
        int c = hit(g_f[i].x, g_f[i].y, 1);
        if (c >= 0 && c != C_MENU) p |= 1u << c;
    }
    if ((p & (1u << C_PAUSE)) && !(g_pressed & (1u << C_PAUSE))) g_start_until = platform_now_ns() + 120000000ull;
    static const int tap[] = {C_SWITCH, C_Y, C_Z};
    for (int k = 0; k < 3; k++)
        if ((p & (1u << tap[k])) && !(g_pressed & (1u << tap[k]))) g_tap_until[tap[k]] = platform_now_ns() + 120000000ull;
    if ((p & ~g_pressed) & ((1u << C_JUMP) | (1u << C_BOOST) | (1u << C_DRIFT) | (1u << C_TORNADO)))
        ;  /* (haptic tick: later, with the phone's vibrator) */
    g_pressed = p;
}

static void stick_update(float x, float y) {
    float R = stick_r(), dx = x - g_base_x, dy = y - g_base_y, m = sqrtf(dx * dx + dy * dy);
    if (m > 1.6f * R) {  /* dragged far: the base follows the thumb */
        g_base_x = x - dx / m * 1.6f * R;
        g_base_y = y - dy / m * 1.6f * R;
        dx = x - g_base_x;
        dy = y - g_base_y;
    }
    g_stick_vx = dx / R;  /* in base radii; the dead zone is applied in touch_apply */
    g_stick_vy = dy / R;
}

/* the game's menus vs everything else (races, and modes not identified yet keep the race behaviour) */
static int game_in_race(void) {
    uint32_t m = GAME_MODE();
    static uint32_t last = 0xFFFFFFFFu;
    if (m != last) {
        rt_log("[touch] game mode %u (%s)", m, m == GAME_TOP_MODE_MENUS ? "menus: bigger stick dead zone" : "race");
        last = m;
    }
    return m != GAME_TOP_MODE_MENUS || !ld32(GAME_MENU_FLAG);  /* 1 is also a Time Attack's one racer */
}

/* The stick's dead zone, in base radii. Races: 12%, so steering answers at once. The game's menus move
 * the cursor from about 20 of 100 and repeat while held, so there a thumb resting on the stick wandered
 * through them (user, 2026-11-03): 35% there, and the first part of the travel past it counts less. */
#define STICK_DEAD_RACE 0.12f
#define STICK_DEAD_MENU 0.35f
static void stick_value(float* ox, float* oy) {
    float m = sqrtf(g_stick_vx * g_stick_vx + g_stick_vy * g_stick_vy);
    int menus = !game_in_race();
    float dead = menus ? STICK_DEAD_MENU : STICK_DEAD_RACE;
    *ox = *oy = 0;
    if (m <= dead) return;
    float s = (m - dead) / (1.0f - dead);
    if (s > 1.0f) s = 1.0f;
    if (menus) s = s * s;  /* gentle near the dead zone, full at the edge */
    *ox = g_stick_vx / m * s;
    *oy = g_stick_vy / m * s;
}

static int finger_slot(SDL_FingerID id, int make) {
    for (int i = 0; i < MAX_FINGERS; i++)
        if (g_f[i].used && g_f[i].id == id) return i;
    if (!make) return -1;
    for (int i = 0; i < MAX_FINGERS; i++)
        if (!g_f[i].used) {
            memset(&g_f[i], 0, sizeof g_f[i]);
            g_f[i].used = 1;
            g_f[i].id = id;
            return i;
        }
    return -1;
}

static int g_touch_w = 1, g_touch_h = 1;  /* the window, for overlay_from_screen */
static void to_overlay(float x, float y, float* ox, float* oy) {
    /* the same placement as render_vk.c draws: the settings panel's strip over the screen's full height at the left
     * edge, the rest of the picture in its 16:9 rectangle */
    float left = (float)overlay_left_panel(), strip = (float)OVERLAY_H / (float)(g_touch_h > 0 ? g_touch_h : 1);
    if (left > 0.0f && x * strip < left) { *ox = x * strip; *oy = y * strip; return; }
    *ox = (x - g_ov[0]) / (g_ov[2] - g_ov[0]) * OVERLAY_W;
    *oy = (y - g_ov[1]) / (g_ov[3] - g_ov[1]) * OVERLAY_H;
    if (left > 0.0f && *ox < left) *ox = left;
}

void touch_set_overlay_rect(float x0, float y0, float x1, float y1) {
    g_ov[0] = x0; g_ov[1] = y0; g_ov[2] = x1 > x0 ? x1 : x0 + 1; g_ov[3] = y1 > y0 ? y1 : y0 + 1;
}

/* the editor: the control or the stick under a finger, hidden ones too; -1 = none */
static int edit_hit(float x, float y) {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < P_COUNT; i++) {
        const float cx = i == C_COUNT ? g_sx : g_c[i].cx, cy = i == C_COUNT ? g_sy : g_c[i].cy, rr = (i == C_COUNT ? g_sr : g_c[i].r) * 1.2f;
        const float dx = x - cx, dy = y - cy, d = dx * dx + dy * dy;
        if (d <= rr * rr && d < bd) { bd = d; best = i; }
    }
    return best;
}
static void edit_drag(float x, float y) {
    if (g_sel < 0) return;
    float *cx = g_sel == C_COUNT ? &g_sx : &g_c[g_sel].cx, *cy = g_sel == C_COUNT ? &g_sy : &g_c[g_sel].cy;
    const float r = g_sel == C_COUNT ? g_sr : g_c[g_sel].r;
    *cx = clampf(x + g_grab_x, r, (float)g_w - r);
    *cy = clampf(y + g_grab_y, r, (float)g_h - r);
    take_places();
}

void touch_event(const SDL_Event* e, int win_w, int win_h) {
    if (win_w <= 0 || win_h <= 0) return;
    g_touch_w = win_w; g_touch_h = win_h;
    layout(win_w, win_h);
    if (e->type == SDL_CONTROLLERBUTTONDOWN || (e->type == SDL_CONTROLLERAXISMOTION && abs(e->caxis.value) > 16000)) {
        if (g_visible) rt_log("[touch] a controller is in use: touch controls hidden until the screen is touched");
        g_visible = 0;
        return;
    }
    if (e->type != SDL_FINGERDOWN && e->type != SDL_FINGERMOTION && e->type != SDL_FINGERUP) return;
    float x = e->tfinger.x * (float)win_w, y = e->tfinger.y * (float)win_h;
    if (e->type == SDL_FINGERDOWN) {
        if (!g_visible) rt_log("[touch] touch controls shown");
        g_visible = 1;
        int s = finger_slot(e->tfinger.fingerId, 1);
        if (s < 0) return;
        g_f[s].x = x;
        g_f[s].y = y;
        int c = hit(x, y, 1);
        float ox, oy;
        to_overlay(x, y, &ox, &oy);
#if defined(__ANDROID__) || defined(SR_IOS)
        if (!overlay_touch_edit() && overlay_chat_touch(ox, oy)) {
            g_f[s].role = 3;
        } else
#endif
        if (overlay_touch_edit()) {
            int busy = 0;
            for (int i = 0; i < MAX_FINGERS; i++) busy |= g_f[i].used && g_f[i].role == 4;
            const int k = busy || overlay_touch_bar(ox, oy) ? -1 : edit_hit(x, y);
            g_f[s].role = 3;
            if (k >= 0) {
                g_f[s].role = 4;
                g_sel = k;
                g_grab_x = (k == C_COUNT ? g_sx : g_c[k].cx) - x;
                g_grab_y = (k == C_COUNT ? g_sy : g_c[k].cy) - y;
            } else if (overlay_touch_bar(ox, oy)) {
                g_f[s].role = 2;
                overlay_pointer(ox, oy, 1);
            }
        } else if (c == C_MENU) {
            g_f[s].role = 3;
            overlay_menu_toggle();
        } else if (overlay_menu_open() || overlay_covers_screen()) {  /* the menu, or the start-up tip (a tap closes it) */
            g_f[s].role = 2;
            overlay_pointer(ox, oy, 1);
        } else if (c >= 0) {
            g_f[s].role = 1;
        } else if ((x < (float)win_w * 0.5f) == (g_sx < (float)win_w * 0.5f) && y > 0.18f * (float)win_h && g_stick_finger < 0) {
            g_f[s].role = 0;
            g_stick_finger = s;
            /* the base where the thumb landed, kept fully on screen */
            float R = stick_r(), m = 0.09f * g_u;
            g_base_x = clampf(x, m + R * 0.6f, (float)win_w - m - R * 0.6f);
            g_base_y = y > (float)win_h - R * 0.6f ? (float)win_h - R * 0.6f : y;
            stick_update(x, y);
        } else {
            g_f[s].role = 1;  /* the right side's empty space: a thumb may slide onto a button from here */
        }
    } else {
        int s = finger_slot(e->tfinger.fingerId, 0);
        if (s < 0) return;
        g_f[s].x = x;
        g_f[s].y = y;
        if (g_f[s].role == 0) {
            if (e->type == SDL_FINGERUP) {
                g_stick_finger = -1;
                g_stick_vx = g_stick_vy = 0;
            } else {
                stick_update(x, y);
            }
        } else if (g_f[s].role == 2) {
            float ox, oy;
            to_overlay(x, y, &ox, &oy);
            overlay_pointer(ox, oy, e->type != SDL_FINGERUP);
        } else if (g_f[s].role == 4 && overlay_touch_edit()) {
            edit_drag(x, y);
        }
        if (e->type == SDL_FINGERUP) g_f[s].used = 0;
    }
    recompute_buttons();
}

void touch_apply(GcPad* p) {
    if (!g_w) return;
    unsigned pressed = g_pressed;
    if (platform_now_ns() < g_start_until) pressed |= 1u << C_PAUSE;
    for (int k = 0; k < C_COUNT; k++)
        if (platform_now_ns() < g_tap_until[k]) pressed |= 1u << k;
    for (int i = 0; i < C_COUNT; i++)
        if (pressed & (1u << i)) p->buttons |= g_c[i].buttons;
    if (p->buttons & B_L) p->trig_l = 0xFF;
    if (p->buttons & B_R) p->trig_r = 0xFF;
    float vx, vy;
    if (g_stick_finger >= 0) stick_value(&vx, &vy);
    if (g_stick_finger >= 0 && (vx != 0 || vy != 0)) {
        int sx = 0x80 + (int)lroundf(vx * 100.0f), sy = 0x80 - (int)lroundf(vy * 100.0f);
        p->stick_x = (uint8_t)(sx < 1 ? 1 : sx > 255 ? 255 : sx);
        p->stick_y = (uint8_t)(sy < 1 ? 1 : sy > 255 ? 255 : sy);
    }
}

int touch_shapes(TouchShape* out, int max, int win_w, int win_h) {
    if (win_w <= 0 || win_h <= 0 || max < C_COUNT + 2) return 0;
    layout(win_w, win_h);
    int n = 0;
    int menu = overlay_menu_open();
    static int off = -1;  /* SR_TOUCH=0: never drawn (picture comparisons with PC captures) */
    if (off < 0) off = getenv("SR_TOUCH") && atoi(getenv("SR_TOUCH")) == 0;
    if ((!g_visible || off) && !menu) return 0;
    const int edit = overlay_touch_edit(), preview = !edit && overlay_touch_preview();
    /* the Controls page: the buttons beside the menu's panel are shown, so a slider can be judged at once */
    const float panel = (float)overlay_left_panel() * (float)win_h / (float)OVERLAY_H;
    const float see = (float)pad()->see / 100.0f;
    /* the button pictures (android/touch_icons), slightly see-through so the race stays visible; a pressed
     * one is more solid and a little smaller */
    static const int k_img[C_COUNT] = {TOUCH_IMG_JUMP, TOUCH_IMG_BOOST, TOUCH_IMG_SHOULDER_R, TOUCH_IMG_TORNADO, -1, -1,
                                       TOUCH_IMG_SWITCH_X, TOUCH_IMG_SWITCH_Y, TOUCH_IMG_SHOULDER_L, TOUCH_IMG_TRIGGER_Z};
    for (int i = 0; i < C_COUNT; i++) {
        if (menu && !edit && i != C_MENU && !(preview && g_c[i].cx - g_c[i].r > panel)) continue;  /* else only the button that closes it */
        if (g_c[i].hidden && !edit) continue;
        int pr = (g_pressed >> i) & 1;
        float r = g_c[i].r * (pr && k_img[i] >= 0 ? 0.93f : 1.0f);
        float a = k_img[i] >= 0 ? (pr ? 0.85f : 0.55f) : (pr ? 0.95f : 0.6f);
        a = i == C_MENU ? a : clampf(a * see, 0.0f, 1.0f);
        if (edit) a = i == g_sel ? 1.0f : g_c[i].hidden ? 0.15f : a < 0.35f ? 0.35f : a;
        out[n++] = (TouchShape){g_c[i].cx, g_c[i].cy, r, 0, g_c[i].icon, pr, k_img[i], a,
                                {g_c[i].tint[0], g_c[i].tint[1], g_c[i].tint[2]}};
    }
    if (!menu || edit || (preview && g_sx - g_sr > panel)) {
        float bx, by, R = stick_r();
        if (g_stick_finger >= 0) {
            bx = g_base_x;
            by = g_base_y;
        } else {
            stick_home(&bx, &by);
        }
        int held = g_stick_finger >= 0 || (edit && g_sel == C_COUNT);
        out[n++] = (TouchShape){bx, by, R, 1, 0, held, TOUCH_IMG_STICK_BASE, clampf((held ? 0.7f : 0.45f) * see, 0.0f, 1.0f), {0.8f, 0.85f, 1.0f}};
        float kvx = g_stick_vx, kvy = g_stick_vy, km = sqrtf(kvx * kvx + kvy * kvy);
        if (km > 1.0f) kvx /= km, kvy /= km;  /* the knob follows the thumb and stays inside the gate */
        float kx = bx + kvx * R * 0.55f, ky = by + kvy * R * 0.55f;
        out[n++] = (TouchShape){kx, ky, 0.5f * R, 2, 0, held, TOUCH_IMG_STICK_KNOB, clampf((held ? 0.85f : 0.5f) * see, 0.0f, 1.0f), {0.8f, 0.85f, 1.0f}};
    }
    return n;
}
