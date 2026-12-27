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
 * While the menu is open, fingers act on it (overlay_pointer). Using a gamepad hides the controls until
 * the screen is touched again. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "game_addrs.h"
#include "overlay.h"
#include "touch_android.h"

enum { B_Z = 0x10, B_R = 0x20, B_L = 0x40, B_A = 0x100, B_B = 0x200, B_X = 0x400, B_Y = 0x800, B_START = 0x1000 };
enum { C_JUMP, C_BOOST, C_DRIFT, C_TORNADO, C_PAUSE, C_MENU, C_SWITCH, C_Y, C_L, C_Z, C_COUNT };

typedef struct { float cx, cy, r; int icon; uint16_t buttons; float tint[3]; } Control;

#define MAX_FINGERS 10
typedef struct {
    SDL_FingerID id;
    int used;
    int role;      /* 0 stick, 1 buttons, 2 the open menu, 3 menu button */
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
static float g_lift;  /* iOS: the bottom controls sit this much higher (user: "slightly up", 2026-11-08) */
static void layout(int w, int h) {
    if (w == g_w && h == g_h) return;
    g_w = w;
    g_h = h;
    float H = (float)h, W = (float)w, U = H;
#ifdef SR_IOS
    SDL_Rect r;
    if (SDL_GetDisplayBounds(0, &r) == 0 && r.w > 0 && r.h > 0) {
        float short_pt = (float)(r.w < r.h ? r.w : r.h), px_per_pt = (float)(w < h ? w : h) / short_pt;
        float unit_pt = short_pt >= 600.0f ? 390.0f : 340.0f;  /* iPad: a bit bigger (user, 2026-11-08) */
        if (unit_pt * px_per_pt < U) U = unit_pt * px_per_pt;
    }
#endif
    g_u = U;
#ifdef SR_IOS  /* ~5 mm on the iPhone, ~2.5 cm on an iPad (more spare height, thumbs rest higher) */
    g_lift = 0.04f * H + 0.2f * (H - U);
#endif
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
    rt_log("[touch] layout for %dx%d (unit %.0f px, lifted %.0f px)", w, h, U, g_lift);
}

static float stick_r(void) { return 0.16f * g_u; }
static void stick_home(float* x, float* y) {  /* where the base is shown while no thumb is on it (user: a */
    *x = 0.09f * g_u + 0.27f * g_u;              /* little north-east of the first layout, 2026-11-03) */
    *y = (float)g_h - g_lift - 0.31f * g_u;
}

/* the control under a point (generous: 1.25 x its radius), nearest centre first; -1 if none */
static int hit(float x, float y, int include_top) {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < C_COUNT; i++) {
        if (!include_top && (i == C_PAUSE || i == C_MENU)) continue;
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
#ifdef __ANDROID__
        if (overlay_chat_touch(ox, oy)) {
            g_f[s].role = 3;
        } else
#endif
        if (c == C_MENU) {
            g_f[s].role = 3;
            overlay_menu_toggle();
        } else if (overlay_menu_open() || overlay_covers_screen()) {  /* the menu, or the start-up tip (a tap closes it) */
            g_f[s].role = 2;
            overlay_pointer(ox, oy, 1);
        } else if (c >= 0) {
            g_f[s].role = 1;
        } else if (x < (float)win_w * 0.5f && y > 0.18f * (float)win_h && g_stick_finger < 0) {
            g_f[s].role = 0;
            g_stick_finger = s;
            /* the base where the thumb landed, kept fully on screen */
            float R = stick_r(), m = 0.09f * (float)win_h;
            g_base_x = x < m + R * 0.6f ? m + R * 0.6f : x;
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
    /* the button pictures (android/touch_icons), slightly see-through so the race stays visible; a pressed
     * one is more solid and a little smaller */
    static const int k_img[C_COUNT] = {TOUCH_IMG_JUMP, TOUCH_IMG_BOOST, TOUCH_IMG_SHOULDER_R, TOUCH_IMG_TORNADO, -1, -1,
                                       TOUCH_IMG_SWITCH_X, TOUCH_IMG_SWITCH_Y, TOUCH_IMG_SHOULDER_L, TOUCH_IMG_TRIGGER_Z};
    for (int i = 0; i < C_COUNT; i++) {
        if (menu && i != C_MENU) continue;  /* only the button that closes it while the menu is open */
        int pr = (g_pressed >> i) & 1;
        float r = g_c[i].r * (pr && k_img[i] >= 0 ? 0.93f : 1.0f);
        float a = k_img[i] >= 0 ? (pr ? 0.85f : 0.55f) : (pr ? 0.95f : 0.6f);
        out[n++] = (TouchShape){g_c[i].cx, g_c[i].cy, r, 0, g_c[i].icon, pr, k_img[i], a,
                                {g_c[i].tint[0], g_c[i].tint[1], g_c[i].tint[2]}};
    }
    if (!menu) {
        float bx, by, R = stick_r();
        if (g_stick_finger >= 0) {
            bx = g_base_x;
            by = g_base_y;
        } else {
            stick_home(&bx, &by);
        }
        int held = g_stick_finger >= 0;
        out[n++] = (TouchShape){bx, by, R, 1, 0, held, TOUCH_IMG_STICK_BASE, held ? 0.7f : 0.45f, {0.8f, 0.85f, 1.0f}};
        float kvx = g_stick_vx, kvy = g_stick_vy, km = sqrtf(kvx * kvx + kvy * kvy);
        if (km > 1.0f) kvx /= km, kvy /= km;  /* the knob follows the thumb and stays inside the gate */
        float kx = bx + kvx * R * 0.55f, ky = by + kvy * R * 0.55f;
        out[n++] = (TouchShape){kx, ky, 0.5f * R, 2, 0, held, TOUCH_IMG_STICK_KNOB, held ? 0.85f : 0.5f, {0.8f, 0.85f, 1.0f}};
    }
    return n;
}
