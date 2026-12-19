/* Host input: SDL keyboard and gamepads -> GameCube controllers 1-4 (keyboard + first gamepad =
 * port 1, further gamepads = ports 2-4; ports 2-4 exist only while their gamepad is attached). Pumped on the render thread (which
 * owns SDL's event loop); read by the SI model on guest threads.
 *
 * Each port can also be given a device by the player (F1 menu, Controls: Automatic / Keyboard / Controller 1-4 /
 * None; saves/controls.ini "pN.device=") and has its own key and button map. With every port on Automatic (the
 * default) the paragraph above is exactly what happens. The choice is local offline play only: online play,
 * recordings, replays and SR_PADS runs always use the automatic order (ports_custom()).
 *
 * Keyboard: arrows = main stick, I/J/K/L = C stick, T/F/G/H = D-pad, X = A, Z = B, S = X, A = Y,
 *           Enter = START, Q = L, W = R, E = Z.
 * Gamepad (SDL layout): A/B/X/Y, Start, left stick, right stick = C, triggers = L/R (analog, click calibrated
 *           per pad: trigger()), RB = Z, D-pad.
 * Testing: SR_INPUT scripts buttons (input_script.c).
 *          SR_PADS=N connects ports 1..N even without gamepads (scripted multiplayer tests). */
#include <SDL.h>
#include <stdatomic.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "overlay.h"
#include "runtime.h"

enum { B_LEFT = 0x1, B_RIGHT = 0x2, B_DOWN = 0x4, B_UP = 0x8, B_Z = 0x10, B_R = 0x20, B_L = 0x40,
       B_A = 0x100, B_B = 0x200, B_X = 0x400, B_Y = 0x800, B_START = 0x1000 };

#define PORTS 4
static _Atomic uint64_t g_pad[PORTS];  /* packed GcPad per port */
static _Atomic int g_attached[PORTS];
static SDL_GameController* g_ctl[PORTS];
static volatile int g_rumble[PORTS];
static int g_forced_ports = 1;  /* SR_PADS */

static uint64_t pack(const GcPad* p) {
    return (uint64_t)p->buttons | (uint64_t)p->stick_x << 16 | (uint64_t)p->stick_y << 24 | (uint64_t)p->c_x << 32 |
           (uint64_t)p->c_y << 40 | (uint64_t)p->trig_l << 48 | (uint64_t)p->trig_r << 56;
}
static void unpack(uint64_t v, GcPad* p) {
    p->buttons = (uint16_t)v; p->stick_x = (uint8_t)(v >> 16); p->stick_y = (uint8_t)(v >> 24);
    p->c_x = (uint8_t)(v >> 32); p->c_y = (uint8_t)(v >> 40); p->trig_l = (uint8_t)(v >> 48); p->trig_r = (uint8_t)(v >> 56);
}

static uint8_t axis8(int v, int range) {  /* SDL axis -> GameCube 0x80 +- range */
    int r = 0x80 + v * range / 32767;
    return (uint8_t)(r < 1 ? 1 : r > 255 ? 255 : r);
}

/* an SDL stick -> GameCube stick (0x80 +- 100), leaving the keyboard's value alone while centred.
 * Round dead zone of 25% of the throw, and the rest rescaled to start from zero: the game's menus
 * move the cursor from about 20 of 100 and repeat fast while it is held, so with the old 12% square
 * dead zone (which jumped straight to 12) a light touch on a loose pad stick raced through menus.
 * A full push still gives the full range. */
#define STICK_DEAD 0.25
static void stick8(int x, int y, uint8_t* ox, uint8_t* oy) {
    double fx = x / 32767.0, fy = -y / 32767.0, m = sqrt(fx * fx + fy * fy);
    if (m <= STICK_DEAD) return;
    double s = (m - STICK_DEAD) / (1.0 - STICK_DEAD);
    if (s > 1.0) s = 1.0;
    s *= 100.0 / m;
    *ox = axis8((int)lround(fx * s * 32767.0 / 100.0), 100);
    *oy = axis8((int)lround(fy * s * 32767.0 / 100.0), 100);
}

static void controls_load(void);

void input_init(void) {
    input_script_init();
    controls_load();
    const char* n = getenv("SR_PADS");
    if (n) {
        g_forced_ports = atoi(n);
        if (g_forced_ports < 1) g_forced_ports = 1;
        if (g_forced_ports > PORTS) g_forced_ports = PORTS;
        rt_log("[input] SR_PADS: ports 1-%d connected", g_forced_ports);
    }
    GcPad p = {0, 0x80, 0x80, 0x80, 0x80, 0, 0};
    for (int i = 0; i < PORTS; i++) atomic_store(&g_pad[i], pack(&p));
}

static const GcPad k_neutral = {0, 0x80, 0x80, 0x80, 0x80, 0, 0};

/* Analog triggers. A GameCube trigger is analog for most of its travel and clicks (the digital L / R
 * that Sonic Riders' drift reads) only at the bottom. Pads report different maximums (an Xbox Series X
 * pad over Bluetooth on Android did not always reach the old fixed 29000 of 32767, so a full press
 * sometimes gave a weak or no drift). So each pad's trigger peak is learned while playing: the analog
 * value is scaled so the peak is 255, and the click comes at TRIG_CLICK of the peak. Until a peak is
 * seen, TRIG_PEAK0 is assumed (a full press then always clicks; a deeper one only raises the peak). */
#define TRIG_PEAK0 26000
#define TRIG_CLICK 0.85
static int g_trig_peak[PORTS][2];
static int g_trig_press[PORTS][2];   /* the deepest point of the press going on (0: released) */
static int g_trig_logged[PORTS][2];  /* the deepest press logged so far */

/* the button map: a key and a controller button for each GameCube input. Defaults below; saves/controls.ini
 * (written by the PC launcher's Controls page) changes them: "key.A=J" (SDL key names), "pad.A=a" (SDL controller
 * button names, plus lefttrigger / righttrigger, or none). Controller sticks stay the sticks. */
enum { IN_A, IN_B, IN_X, IN_Y, IN_Z, IN_L, IN_R, IN_START, IN_DUP, IN_DDOWN, IN_DLEFT, IN_DRIGHT, IN_PADS,
       IN_SUP = IN_PADS, IN_SDOWN, IN_SLEFT, IN_SRIGHT, IN_CUP, IN_CDOWN, IN_CLEFT, IN_CRIGHT, IN_COUNT };
static const char* const k_in_name[IN_COUNT] = {
    "A", "B", "X", "Y", "Z", "L", "R", "START", "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT",
    "STICK_UP", "STICK_DOWN", "STICK_LEFT", "STICK_RIGHT", "C_UP", "C_DOWN", "C_LEFT", "C_RIGHT"};
static const uint16_t k_in_mask[IN_PADS] = {B_A, B_B, B_X, B_Y, B_Z, B_L, B_R, B_START, B_UP, B_DOWN, B_LEFT, B_RIGHT};
/* one map per port. Port 1 = the keys this port always had; port 2 = the number pad (used only when port 2 is set to
 * Keyboard); ports 3 and 4 have no keys until the player picks some. */
#define KEYS_PORT1 \
    SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L, SDL_SCANCODE_I, SDL_SCANCODE_P, SDL_SCANCODE_U, SDL_SCANCODE_O, \
    SDL_SCANCODE_RETURN, SDL_SCANCODE_T, SDL_SCANCODE_G, SDL_SCANCODE_F, SDL_SCANCODE_H, \
    SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, \
    SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT
#define KEYS_PORT2 \
    SDL_SCANCODE_KP_0, SDL_SCANCODE_KP_PERIOD, SDL_SCANCODE_KP_PLUS, SDL_SCANCODE_KP_MINUS, SDL_SCANCODE_KP_MULTIPLY, \
    SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_9, SDL_SCANCODE_KP_ENTER, 0, 0, 0, 0, \
    SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_5, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_6, 0, 0, 0, 0
static const SDL_Scancode k_key_default[PORTS][IN_COUNT] = {{KEYS_PORT1}, {KEYS_PORT2}};
static SDL_Scancode g_key[PORTS][IN_COUNT] = {{KEYS_PORT1}, {KEYS_PORT2}};
static SDL_Scancode g_chat_key = SDL_SCANCODE_SLASH;
enum { PAD_NONE = -1, PAD_LT = 100, PAD_RT = 101 };  /* besides SDL_GameControllerButton values */
#define PADS_DEFAULT \
    SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y, \
    SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PAD_LT, PAD_RT, SDL_CONTROLLER_BUTTON_START, \
    SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT, \
    SDL_CONTROLLER_BUTTON_DPAD_RIGHT
static const int k_padsrc_default[IN_PADS] = {PADS_DEFAULT};
static int g_padsrc[PORTS][IN_PADS] = {{PADS_DEFAULT}, {PADS_DEFAULT}, {PADS_DEFAULT}, {PADS_DEFAULT}};
/* the device of each port: 0 Automatic, 1 Keyboard, 2-5 Controller 1-4 (in the order they were connected), 6 None */
enum { DEV_AUTO, DEV_KEYBOARD, DEV_PAD1, DEV_PAD4 = DEV_PAD1 + PORTS - 1, DEV_NONE, DEV_COUNT };
static int g_dev[PORTS];
static const char* const k_dev_id[DEV_COUNT] = {"auto", "keyboard", "controller1", "controller2", "controller3",
                                                "controller4", "none"};

static void controls_path(char* file, size_t size) {
    snprintf(file, size, "%s", platform_settings_path());
    char* slash = strrchr(file, '/');
    snprintf(slash ? slash + 1 : file, size - (size_t)(slash ? slash + 1 - file : 0), "controls.ini");
}

static int pad_from_name(const char* v) {
    return !strcmp(v, "none") ? PAD_NONE : !strcmp(v, "lefttrigger") ? PAD_LT : !strcmp(v, "righttrigger") ? PAD_RT
         : (int)SDL_GameControllerGetButtonFromString(v);
}
static const char* pad_to_name(int b) {
    const char* n = b == PAD_LT ? "lefttrigger" : b == PAD_RT ? "righttrigger"
                  : b >= 0 ? SDL_GameControllerGetStringForButton((SDL_GameControllerButton)b) : NULL;
    return n ? n : "none";
}

/* controls.ini: "key.A=J" / "pad.A=a" are port 1 (the only lines of files written before the ports had their own
 * maps, and the ones the launcher's Controls page edits); a "pad." line also applies to every port without its own
 * "pN.pad." line, as one controller map used to serve all controllers. "pN.key.A=", "pN.pad.A=" and
 * "pN.device=" (N = 1-4) are per port. */
static void controls_load(void) {
    char file[512];
    controls_path(file, sizeof file);
    FILE* f = fopen(file, "r");
    if (!f) return;
    char line[160];
    int changed = 0;
    unsigned char own_pad[PORTS][IN_PADS] = {{0}};
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char* eq = strchr(line, '=');
        if (!eq || line[0] == '#') continue;
        const char* l = line;
        int port = -1;  /* -1: a line without a port */
        if (l[0] == 'p' && l[1] >= '1' && l[1] < '1' + PORTS && l[2] == '.') {
            port = l[1] - '1';
            l += 3;
        }
        *eq = 0;
        const char* v = eq + 1;
        if (port >= 0 && !strcmp(l, "device")) {
            int d;
            for (d = 0; d < DEV_COUNT && strcmp(v, k_dev_id[d]); d++) {}
            if (d < DEV_COUNT) { g_dev[port] = d; changed++; }
            else rt_log("[input] controls.ini: unknown device \"%s\" for port %d", v, port + 1);
            continue;
        }
        int pad = !strncmp(l, "pad.", 4);
        if (!pad && strncmp(l, "key.", 4)) continue;
        if (!pad && port < 0 && !strcmp(l + 4, "CHAT")) {
            SDL_Scancode sc = SDL_GetScancodeFromName(v);
            if (sc != SDL_SCANCODE_UNKNOWN || !strcmp(v, "none")) {
                g_chat_key = sc;
                changed++;
            } else rt_log("[input] controls.ini: unknown chat key \"%s\"", v);
            continue;
        }
        for (int i = 0; i < IN_COUNT; i++) {
            if (strcmp(l + 4, k_in_name[i])) continue;
            if (!pad) {
                SDL_Scancode sc = SDL_GetScancodeFromName(v);
                if (sc != SDL_SCANCODE_UNKNOWN || !strcmp(v, "none")) { g_key[port < 0 ? 0 : port][i] = sc; changed++; }
                else rt_log("[input] controls.ini: unknown key \"%s\" for %s", v, k_in_name[i]);
            } else if (i < IN_PADS) {
                int b = pad_from_name(v);
                if (b == SDL_CONTROLLER_BUTTON_INVALID)
                    rt_log("[input] controls.ini: unknown controller button \"%s\" for %s", v, k_in_name[i]);
                else if (port >= 0) { g_padsrc[port][i] = b; own_pad[port][i] = 1; changed++; }
                else {
                    for (int q = 0; q < PORTS; q++)
                        if (!own_pad[q][i]) g_padsrc[q][i] = b;
                    changed++;
                }
            }
        }
    }
    fclose(f);
    rt_log("[input] %s: %d entries", file, changed);
}

/* the whole file again, after a change in the F1 menu. Port 1 keeps the old line names, so the launcher's Controls
 * page and older versions read it; a port's controller line is written only where it differs from port 1's. */
static void controls_save(void) {
    char file[512];
    controls_path(file, sizeof file);
    FILE* f = fopen(file, "w");
    if (!f) {
        rt_log("[input] cannot write %s", file);
        return;
    }
    fputs("# Button map for the PC version. key.* = SDL key names, pad.* = SDL controller buttons (a b x y\n"
          "# leftshoulder rightshoulder lefttrigger righttrigger start back leftstick rightstick dpup dpdown dpleft\n"
          "# dpright) or none: these are port 1. pN.key.* / pN.pad.* = ports 2 to 4; pN.device = auto, keyboard,\n"
          "# controller1 to controller4, or none. Delete this file for the defaults.\n", f);
    for (int i = 0; i < IN_COUNT; i++)
        fprintf(f, "key.%s=%s\n", k_in_name[i], g_key[0][i] == SDL_SCANCODE_UNKNOWN ? "none" : SDL_GetScancodeName(g_key[0][i]));
    fprintf(f, "key.CHAT=%s\n", g_chat_key == SDL_SCANCODE_UNKNOWN ? "none" : SDL_GetScancodeName(g_chat_key));
    for (int i = 0; i < IN_PADS; i++) fprintf(f, "pad.%s=%s\n", k_in_name[i], pad_to_name(g_padsrc[0][i]));
    for (int p = 1; p < PORTS; p++) {
        for (int i = 0; i < IN_COUNT; i++)
            fprintf(f, "p%d.key.%s=%s\n", p + 1, k_in_name[i],
                    g_key[p][i] == SDL_SCANCODE_UNKNOWN ? "none" : SDL_GetScancodeName(g_key[p][i]));
        for (int i = 0; i < IN_PADS; i++)
            if (g_padsrc[p][i] != g_padsrc[0][i]) fprintf(f, "p%d.pad.%s=%s\n", p + 1, k_in_name[i], pad_to_name(g_padsrc[p][i]));
    }
    for (int p = 0; p < PORTS; p++) fprintf(f, "p%d.device=%s\n", p + 1, k_dev_id[g_dev[p]]);
    fclose(f);
}

/* the players' device choices count: local offline play only, and only once a port is off Automatic. Online play,
 * recordings, replays and SR_PADS tests keep the automatic order (the same test as si.c's fixed ports), and so do
 * the phones (touch controls are port 1). */
static int ports_custom(void) {
#if defined(__ANDROID__) || defined(SR_IOS)
    return 0;
#else
    static int fixed_env = -1;
    if (fixed_env < 0)
        fixed_env = getenv("SR_PADS") || getenv("SR_RECORD") || getenv("SR_REPLAY") || getenv("SR_NET");
    if (fixed_env || netplay_in_session()) return 0;
    for (int i = 0; i < PORTS; i++)
        if (g_dev[i] != DEV_AUTO) return 1;
    return 0;
#endif
}

/* for the F1 menu's Controls tab: the map as it is now, with Xbox button names */
int input_map_row_port(int port, int i, const char** gc, const char** key, const char** pad) {
    static const char* const k_gc[IN_COUNT] = {
        "A", "B", "X", "Y", "Z", "L", "R", "START", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
        "Stick up", "Stick down", "Stick left", "Stick right", "C-stick up", "C-stick down", "C-stick left",
        "C-stick right"};
    static const char* const k_xbox[SDL_CONTROLLER_BUTTON_MAX] = {
        "A", "B", "X", "Y", "View", "Guide", "Menu", "Left stick click", "Right stick click", "LB", "RB",
        "D-pad up", "D-pad down", "D-pad left", "D-pad right", "Share", "Paddle 1", "Paddle 2", "Paddle 3",
        "Paddle 4", "Touchpad"};
    if (i < 0 || i >= IN_COUNT || port < 0 || port >= PORTS) return 0;
    *gc = k_gc[i];
    *key = g_key[port][i] == SDL_SCANCODE_UNKNOWN ? "-" : SDL_GetScancodeName(g_key[port][i]);
    if (i >= IN_PADS) *pad = i < IN_CUP ? "Left stick" : "Right stick";
    else {
        int s = g_padsrc[port][i];
        *pad = s == PAD_NONE ? "-" : s == PAD_LT ? "LT" : s == PAD_RT ? "RT"
             : s >= 0 && s < SDL_CONTROLLER_BUTTON_MAX && k_xbox[s] ? k_xbox[s] : "?";
    }
    return 1;
}
int input_map_row(int i, const char** gc, const char** key, const char** pad) {
    return input_map_row_port(0, i, gc, key, pad);
}

/* ---- the F1 menu's Controls page: a device per port and "press a key / button" ---- */
int input_port_device(int port) { return port >= 0 && port < PORTS ? g_dev[port] : 0; }
void input_port_set_device(int port, int dev) {
    if (port < 0 || port >= PORTS || dev < 0 || dev >= DEV_COUNT || g_dev[port] == dev) return;
    g_dev[port] = dev;
    controls_save();
}
/* 1 while the device choices are not used (online play, a recording, a test run) */
int input_ports_automatic_only(void) {
    for (int i = 0; i < PORTS; i++)
        if (g_dev[i] != DEV_AUTO) return !ports_custom();
    return 0;
}
/* the name of controller 1-4 (slot 0-3), or NULL when none is connected there */
const char* input_controller_name(int slot) {
    if (slot < 0 || slot >= PORTS || !g_ctl[slot]) return NULL;
    const char* n = SDL_GameControllerName(g_ctl[slot]);
    return n ? n : "Controller";
}
void input_controls_reset(int port) {
    if (port < 0 || port >= PORTS) return;
    memcpy(g_key[port], k_key_default[port], sizeof g_key[port]);
    memcpy(g_padsrc[port], k_padsrc_default, sizeof g_padsrc[port]);
    controls_save();
}
/* the next key (pad = 0) or controller button (pad = 1) pressed becomes port's input `row` (input_map_row order).
 * Esc cancels, Delete leaves the input without a key / button; it gives up after 8 seconds. */
static struct { int state, port, row, pad; uint32_t t0; } g_remap;  /* state: 0 idle, 1 wait for release, 2 listening, 3 release after */
void input_remap_begin(int port, int row, int pad) {
    if (port < 0 || port >= PORTS || row < 0 || row >= (pad ? IN_PADS : IN_COUNT)) return;
    g_remap.state = 1; g_remap.port = port; g_remap.row = row; g_remap.pad = pad;
    g_remap.t0 = SDL_GetTicks();
}
int input_remap_waiting(int* port, int* row, int* pad) {
    if (g_remap.state != 1 && g_remap.state != 2) return 0;
    if (port) *port = g_remap.port;
    if (row) *row = g_remap.row;
    if (pad) *pad = g_remap.pad;
    return 1;
}

static int key_down(const Uint8* k, int port, int in) {
    if (overlay_text_typing()) return 0;  /* the keyboard is typing text (online name, room code, chat): no game buttons */
    return g_key[port][in] != SDL_SCANCODE_UNKNOWN && k[g_key[port][in]];
}
/* the keyboard as port's keys map it */
static void read_keyboard(const Uint8* k, int port, GcPad* p) {
    int sx = key_down(k, port, IN_SRIGHT) - key_down(k, port, IN_SLEFT), sy = key_down(k, port, IN_SUP) - key_down(k, port, IN_SDOWN);
    int cx = key_down(k, port, IN_CRIGHT) - key_down(k, port, IN_CLEFT), cy = key_down(k, port, IN_CUP) - key_down(k, port, IN_CDOWN);
    p->stick_x = (uint8_t)(0x80 + sx * 100); p->stick_y = (uint8_t)(0x80 + sy * 100);
    p->c_x = (uint8_t)(0x80 + cx * 100); p->c_y = (uint8_t)(0x80 + cy * 100);
    for (int i = 0; i < IN_PADS; i++)
        if (key_down(k, port, i)) p->buttons |= k_in_mask[i];
    if (key_down(k, port, IN_L)) p->trig_l = 0xFF;
    if (key_down(k, port, IN_R)) p->trig_r = 0xFF;
}

/* a trigger's axis value (0..32767). Some Android handhelds (in some controller modes) send their triggers only as
 * the on/off keys L2 / R2, with no trigger axis: SDL's Android mapping then has no triggers at all and drifting
 * was impossible. SDL numbers those keys as joystick buttons 15 / 16, so they stand in for a fully pressed axis. */
static int trig_axis(SDL_GameController* c, int side) {
    SDL_GameControllerAxis ax = side ? SDL_CONTROLLER_AXIS_TRIGGERRIGHT : SDL_CONTROLLER_AXIS_TRIGGERLEFT;
#ifdef __ANDROID__
    if (!SDL_GameControllerHasAxis(c, ax)) {
        SDL_Joystick* j = SDL_GameControllerGetJoystick(c);
        int b = side ? 16 : 15;
        return j && b < SDL_JoystickNumButtons(j) && SDL_JoystickGetButton(j, b) ? 32767 : 0;
    }
#endif
    return SDL_GameControllerGetAxis(c, ax);
}

/* a trigger's axis value (0..32767). Some Android handhelds (in some controller modes) send their triggers only as
 * the on/off keys L2 / R2, with no trigger axis: SDL's Android mapping then has no triggers at all and drifting
 * was impossible. SDL numbers those keys as joystick buttons 15 / 16, so they stand in for a fully pressed axis. */
static int trig_axis(SDL_GameController* c, int side) {
    SDL_GameControllerAxis ax = side ? SDL_CONTROLLER_AXIS_TRIGGERRIGHT : SDL_CONTROLLER_AXIS_TRIGGERLEFT;
#ifdef __ANDROID__
    if (!SDL_GameControllerHasAxis(c, ax)) {
        SDL_Joystick* j = SDL_GameControllerGetJoystick(c);
        int b = side ? 16 : 15;
        return j && b < SDL_JoystickNumButtons(j) && SDL_JoystickGetButton(j, b) ? 32767 : 0;
    }
#endif
    return SDL_GameControllerGetAxis(c, ax);
}

static void trigger(int port, int side, int v, uint8_t* analog, uint16_t* buttons, uint16_t click) {
    int* peak = &g_trig_peak[port][side];
    int* press = &g_trig_press[port][side];
    if (*peak < TRIG_PEAK0) *peak = TRIG_PEAK0;
    if (v > *peak) *peak = v;
    if (v > 1000 && v > *press) *press = v;
    if (v <= 1000 && *press) {  /* released: a press deeper than any before goes to the log */
        if (*press > g_trig_logged[port][side]) {
            rt_log("[input] port %d %s trigger: pressed to %d of 32767 (peak %d, click from %d)", port + 1,
                   side ? "right" : "left", *press, *peak, (int)(*peak * TRIG_CLICK));
            g_trig_logged[port][side] = *press;
        }
        *press = 0;
    }
    if (v <= 1000) return;
    int a = (int)((long)v * 255 / *peak);
    *analog = (uint8_t)(a > 255 ? 255 : a);
    if (v >= (int)(*peak * TRIG_CLICK)) {
        *buttons |= click;
        *analog = 255;  /* as on a GameCube, a click is the bottom of the travel */
    }
}

/* one gamepad's state added into *p */
/* a GameCube input's mapped controller button held (a trigger half way down counts); for the settings menu, so
 * the phones' on-screen buttons merged into the pad do not switch its tabs */
static int pad_mapped_down(SDL_GameController* c, int in) {
    int src = g_padsrc[0][in];
    if (src == PAD_NONE) return 0;
    if (src == PAD_LT || src == PAD_RT)
        return trig_axis(c, src == PAD_RT) > 16000;
    return SDL_GameControllerGetButton(c, (SDL_GameControllerButton)src);
}
static int any_pad_mapped_down(int in) {
    for (int pad = 0; pad < PORTS; pad++)
        if (g_ctl[pad] && pad_mapped_down(g_ctl[pad], in)) return 1;
    return 0;
}

/* slot: where the controller sits in g_ctl (its trigger calibration); port: the GameCube port it plays (button
 * map, rumble). The same number unless the player gave the ports their devices. */
static void read_gamepad(SDL_GameController* c, int slot, int port, GcPad* p) {
    int lx = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX), ly = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY);
    int rx = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTX), ry = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTY);
    stick8(lx, ly, &p->stick_x, &p->stick_y);
    stick8(rx, ry, &p->c_x, &p->c_y);
    int tv[2] = {trig_axis(c, 0), trig_axis(c, 1)};
    for (int i = 0; i < IN_PADS; i++) {  /* the button map (controls_load) */
        int src = g_padsrc[port][i];
        if (src == PAD_NONE) continue;
        uint8_t* analog = i == IN_L ? &p->trig_l : i == IN_R ? &p->trig_r : NULL;
        if (src == PAD_LT || src == PAD_RT) {
            int side = src == PAD_RT;
            if (analog) trigger(slot, side, tv[side], analog, &p->buttons, k_in_mask[i]);
            else if (tv[side] > 16000) p->buttons |= k_in_mask[i];
        } else if (SDL_GameControllerGetButton(c, (SDL_GameControllerButton)src)) {
            p->buttons |= k_in_mask[i];
            if (analog) *analog = 255;
        }
    }
    static int rumbling[PORTS];
    if (g_rumble[port] != rumbling[slot]) {
        rumbling[slot] = g_rumble[port];
        int r = rumbling[slot];
        SDL_GameControllerRumble(c, r ? 0x8000 : 0, r ? 0x8000 : 0, r ? 1000 : 0);
    }
}

/* gamepads -> ports in the order they were opened; a detached one frees its port */
static void update_gamepads(void) {
    static int off = -1;  /* SR_NOGAMEPADS=1: never open real gamepads (scripted tests: no rumble, no stray input) */
    if (off < 0) off = getenv("SR_NOGAMEPADS") && atoi(getenv("SR_NOGAMEPADS")) == 1;
    if (off) return;
    for (int i = 0; i < PORTS; i++)
        if (g_ctl[i] && !SDL_GameControllerGetAttached(g_ctl[i])) {
            rt_log("[input] port %d: gamepad detached", i + 1);
            SDL_GameControllerClose(g_ctl[i]);
            g_ctl[i] = NULL;
        }
    static uint32_t last_scan;
    uint32_t now = SDL_GetTicks();
    if (now - last_scan < 1000 && last_scan) return;
    last_scan = now;
    for (int j = 0; j < SDL_NumJoysticks(); j++) {
        if (!SDL_IsGameController(j)) continue;
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(j);
        int used = 0, free_port = -1;
        for (int i = 0; i < PORTS; i++) {
            if (g_ctl[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_ctl[i])) == id) used = 1;
            if (!g_ctl[i] && free_port < 0) free_port = i;
        }
        if (used || free_port < 0) continue;
        if ((g_ctl[free_port] = SDL_GameControllerOpen(j))) {
            SDL_GameController* gc = g_ctl[free_port];
            char* map = SDL_GameControllerMapping(gc);
            rt_log("[input] port %d: gamepad %s (triggers: %s)", free_port + 1, SDL_GameControllerName(gc),
                   SDL_GameControllerHasAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERLEFT) ? "analog" : "on/off keys");
            if (map) { rt_log("[input]   mapping %.300s", map); SDL_free(map); }
            memset(g_trig_peak[free_port], 0, sizeof g_trig_peak[free_port]);  /* a new pad learns its own peaks */
            memset(g_trig_press[free_port], 0, sizeof g_trig_press[free_port]);
            memset(g_trig_logged[free_port], 0, sizeof g_trig_logged[free_port]);
        }
    }
}

/* any button of a gamepad down (triggers half pressed count too) */
static int pad_any_button(SDL_GameController* c) {
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++)
        if (SDL_GameControllerGetButton(c, (SDL_GameControllerButton)b)) return 1;
    return trig_axis(c, 0) > 16000 || trig_axis(c, 1) > 16000;
}

/* #86: the controller you press first becomes player 1. Windows can keep listing a switched-off controller (its
 * Bluetooth link) as connected; it took port 1, the controller in the player's hands port 2, and menus and races
 * only read port 1. While port 1's controller has not pressed anything, the first other controller that does
 * swaps places with it. Once port 1's controller has been used, the order stays for the session. Local only:
 * online play sends the player's inputs, not port numbers. SR_PADORDER=0 turns it off. */
static void first_press_is_player1(void) {
    static int locked = -1;
    if (locked < 0) locked = getenv("SR_PADORDER") && atoi(getenv("SR_PADORDER")) == 0;
    if (locked || !g_ctl[0]) return;
    if (pad_any_button(g_ctl[0])) {
        locked = 1;
        return;
    }
    for (int i = 1; i < PORTS; i++) {
        if (!g_ctl[i] || !pad_any_button(g_ctl[i])) continue;
        SDL_GameController* t = g_ctl[0];
        g_ctl[0] = g_ctl[i];
        g_ctl[i] = t;
        int tp[2];
        memcpy(tp, g_trig_peak[0], sizeof tp); memcpy(g_trig_peak[0], g_trig_peak[i], sizeof tp); memcpy(g_trig_peak[i], tp, sizeof tp);
        memcpy(tp, g_trig_press[0], sizeof tp); memcpy(g_trig_press[0], g_trig_press[i], sizeof tp); memcpy(g_trig_press[i], tp, sizeof tp);
        memcpy(tp, g_trig_logged[0], sizeof tp); memcpy(g_trig_logged[0], g_trig_logged[i], sizeof tp); memcpy(g_trig_logged[i], tp, sizeof tp);
        const char* name = SDL_GameControllerName(g_ctl[0]);
        rt_log("[input] port 1 had not been used; %s (port %d) pressed first and is now player 1", name ? name : "a controller", i + 1);
        char msg[160];
        snprintf(msg, sizeof msg, "%s is now player 1", name ? name : "This controller");
        overlay_join_notice(msg);
        locked = 1;
        return;
    }
}

/* "press a key / button" for the Controls page (input_remap_begin). Returns 1 while it owns the input: nothing
 * reaches the menu then, so the press that is being learned does not also move the cursor. */
static int remap_pump(const Uint8* k) {
    if (!g_remap.state) return 0;
    int nkeys = 0, any = 0, key = -1, btn = PAD_NONE;
    if (k) {
        (void)SDL_GetKeyboardState(&nkeys);
        for (int sc = 1; sc < nkeys; sc++)  /* keys without a name cannot be saved; F1 is the menu */
            if (k[sc]) { any = 1; if (key < 0 && sc != SDL_SCANCODE_F1 && SDL_GetScancodeName((SDL_Scancode)sc)[0]) key = sc; }
    }
    for (int i = 0; i < PORTS; i++) {
        if (!g_ctl[i]) continue;
        if (pad_any_button(g_ctl[i])) any = 1;
        if (btn != PAD_NONE) continue;
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++)
            if (SDL_GameControllerGetButton(g_ctl[i], (SDL_GameControllerButton)b)) { btn = b; break; }
        if (btn == PAD_NONE && trig_axis(g_ctl[i], 0) > 16000) btn = PAD_LT;
        if (btn == PAD_NONE && trig_axis(g_ctl[i], 1) > 16000) btn = PAD_RT;
    }
    if (g_remap.state == 3) {
        if (!any) g_remap.state = 0;
        return 1;
    }
    if (SDL_GetTicks() - g_remap.t0 > 8000) { g_remap.state = any ? 3 : 0; return 1; }
    if (g_remap.state == 1) {
        if (!any) g_remap.state = 2;
        return 1;
    }
    if (key == SDL_SCANCODE_ESCAPE) { g_remap.state = 3; return 1; }
    const int clear = key == SDL_SCANCODE_DELETE;
    if (g_remap.pad) {
        if (!clear && btn == PAD_NONE) return 1;
        g_padsrc[g_remap.port][g_remap.row] = clear ? PAD_NONE : btn;
    } else {
        if (key < 0) return 1;
        g_key[g_remap.port][g_remap.row] = clear ? SDL_SCANCODE_UNKNOWN : (SDL_Scancode)key;
    }
    g_remap.state = 3;
    controls_save();
    return 1;
}

/* called on the render thread after SDL events were pumped */
void input_pump(void) {
    GcPad p = {0, 0x80, 0x80, 0x80, 0x80, 0, 0};
    const Uint8* k = SDL_GetKeyboardState(NULL);
    static int chat_held;
    const int chat_down = k && g_chat_key != SDL_SCANCODE_UNKNOWN && k[g_chat_key];
    if (chat_down && !chat_held && !overlay_text_typing()) overlay_chat_open_keyboard();
    chat_held = chat_down;
#ifdef SR_IOS
    /* iPadOS also sends a controller's buttons to the app as UIKit presses, and SDL turns those into keys (A/Cross =
     * Select = Enter, B = Menu = Escape, D-pad = arrows). Enter is START here, so A paused the race. While a
     * controller is open, the keyboard is ignored. */
    update_gamepads();
    for (int i = 0; i < PORTS; i++)
        if (g_ctl[i]) k = NULL;
#endif
    if (k) {
        /* keyboard (default WASD stick, arrows C-stick, J/K/L/I = A/B/X/Y, U/O/P = L/R/Z, Enter START, T/G/F/H the
         * D-pad; controls_load) */
        read_keyboard(k, 0, &p);
    }
    update_gamepads();
    const int custom = ports_custom();
    if (!custom) first_press_is_player1();  /* with devices chosen by the player, the order is theirs */
    GcPad pads[PORTS];
    int has_dev[PORTS];  /* the port has a controller (or, chosen by the player, the keyboard) */
#if defined(__ANDROID__) || defined(SR_IOS)
    { void touch_apply(GcPad* p); touch_apply(&p); }  /* the touch controls (platform/android/touch_android.c) */
#endif
    if (!custom) {
        pads[0] = p;
        for (int i = 1; i < PORTS; i++) pads[i] = k_neutral;
        for (int i = 0; i < PORTS; i++) {
            has_dev[i] = g_ctl[i] != NULL;
            if (g_ctl[i]) read_gamepad(g_ctl[i], i, i, &pads[i]);
        }
    } else {
        /* the player's choices. A device given to a port by name is that port's alone; ports left on Automatic
         * share what is left: the keyboard goes to port 1 (if port 1 is Automatic), the controllers nobody
         * named go to the Automatic ports in order. */
        int kb_named = 0, slot_named[PORTS] = {0}, next = 0;
        for (int i = 0; i < PORTS; i++) {
            if (g_dev[i] == DEV_KEYBOARD) kb_named = 1;
            if (g_dev[i] >= DEV_PAD1 && g_dev[i] <= DEV_PAD4) slot_named[g_dev[i] - DEV_PAD1] = 1;
        }
        for (int i = 0; i < PORTS; i++) {
            const int d = g_dev[i];
            int slot = -1;
            pads[i] = k_neutral;
            has_dev[i] = 0;
            if (d == DEV_KEYBOARD) {
                if (k) read_keyboard(k, i, &pads[i]);
                has_dev[i] = 1;
            } else if (d >= DEV_PAD1 && d <= DEV_PAD4) {
                /* player 1 with a controller chosen by name: the keyboard still plays player 1 as well, unless the
                 * keyboard was given to a player by name (user, 2026-12-18: with "controller 1" on player 1 the
                 * keyboard did nothing in the game, also after that controller was switched off) */
                if (i == 0 && !kb_named && k) read_keyboard(k, 0, &pads[i]);
                slot = d - DEV_PAD1;
            } else if (d == DEV_AUTO) {
                if (i == 0 && !kb_named && k) read_keyboard(k, 0, &pads[i]);
                while (next < PORTS && (slot_named[next] || !g_ctl[next])) next++;
                if (next < PORTS) slot = next++;
            }
            if (slot >= 0 && g_ctl[slot]) {
                read_gamepad(g_ctl[slot], slot, i, &pads[i]);
                has_dev[i] = 1;
            }
        }
    }
    /* the settings menu (overlay.h): F1 or the controller's Back held opens it */
    unsigned ov = 0;
    if (k) {
        /* while a menu text box is being typed in (online name), letters are text, not menu buttons */
        const int letters = !overlay_text_typing();
        if (k[SDL_SCANCODE_F1]) ov |= OV_MENU;
        if (k[SDL_SCANCODE_UP] || (letters && k[SDL_SCANCODE_W])) ov |= OV_UP;
        if (k[SDL_SCANCODE_DOWN] || (letters && k[SDL_SCANCODE_S])) ov |= OV_DOWN;
        if (k[SDL_SCANCODE_LEFT] || (letters && k[SDL_SCANCODE_A])) ov |= OV_LEFT;
        if (k[SDL_SCANCODE_RIGHT] || (letters && k[SDL_SCANCODE_D])) ov |= OV_RIGHT;
        if (k[SDL_SCANCODE_RETURN] || (letters && k[SDL_SCANCODE_J])) ov |= OV_ACCEPT;
        if (k[SDL_SCANCODE_ESCAPE] || (letters && k[SDL_SCANCODE_K])) ov |= OV_BACK;
        if ((letters && k[SDL_SCANCODE_Q]) || k[SDL_SCANCODE_PAGEUP]) ov |= OV_TAB_L;
        if ((letters && k[SDL_SCANCODE_E]) || k[SDL_SCANCODE_PAGEDOWN]) ov |= OV_TAB_R;
    }
    /* Every connected controller works the menu, not only the one on port 1: with two controllers plugged in the
     * order changes from start to start, and Back did nothing on the one that landed on port 2 (user, 2026-12-10). */
    for (int pad = 0; pad < PORTS; pad++) {
        SDL_GameController* const ctl = g_ctl[pad];
        if (!ctl) continue;
        static const struct { SDL_GameControllerButton b; unsigned m; } om[] = {
            {SDL_CONTROLLER_BUTTON_BACK, OV_MENU}, {SDL_CONTROLLER_BUTTON_DPAD_UP, OV_UP},
            {SDL_CONTROLLER_BUTTON_DPAD_DOWN, OV_DOWN}, {SDL_CONTROLLER_BUTTON_DPAD_LEFT, OV_LEFT},
            {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, OV_RIGHT}, {SDL_CONTROLLER_BUTTON_A, OV_ACCEPT},
            {SDL_CONTROLLER_BUTTON_B, OV_BACK}, {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, OV_TAB_L},
            {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, OV_TAB_R}, {SDL_CONTROLLER_BUTTON_Y, OV_CHAT_SPACE},
            {SDL_CONTROLLER_BUTTON_X, OV_CHAT_BACKSPACE}, {SDL_CONTROLLER_BUTTON_START, OV_CHAT_SEND}};
#if !defined(__ANDROID__) && !defined(SR_IOS)
        if (SDL_GameControllerGetButton(ctl, SDL_CONTROLLER_BUTTON_BACK)) ov |= OV_CHAT_OPEN;
#endif
        for (size_t i = 0; i < sizeof om / sizeof om[0]; i++)
            if (SDL_GameControllerGetButton(ctl, om[i].b)) ov |= om[i].m;
        if (overlay_menu_open()) {
            const int threshold = 16000;
            int x = SDL_GameControllerGetAxis(ctl, SDL_CONTROLLER_AXIS_LEFTX);
            int y = SDL_GameControllerGetAxis(ctl, SDL_CONTROLLER_AXIS_LEFTY);
            if (x < -threshold) ov |= OV_LEFT;
            if (x >  threshold) ov |= OV_RIGHT;
            if (y < -threshold) ov |= OV_UP;
            if (y >  threshold) ov |= OV_DOWN;
        }
    }
    /* the game's own L / R as the player mapped them (a controller's triggers, the keyboard's U / O by default)
     * switch tabs too, like L / R / ZL / ZR on the Switch */
    if (any_pad_mapped_down(IN_L) || (k && key_down(k, 0, IN_L))) ov |= OV_TAB_L;
    if (any_pad_mapped_down(IN_R) || (k && key_down(k, 0, IN_R))) ov |= OV_TAB_R;
    /* the game's X (GameCube X) as mapped: the menu's quit shortcut */
    if (any_pad_mapped_down(IN_X) || (k && key_down(k, 0, IN_X))) ov |= OV_GAME_X;
    if (remap_pump(k)) ov = 0;  /* the Controls page is learning a key or button */
    /* the first input changes go to the log (bug reports: does a controller/F1 reach the game?) */
    static int logged;
    static uint16_t prev_btn[PORTS];
    static unsigned prev_ov;
    for (int i = 0; i < PORTS && logged < 40; i++)
        if (has_dev[i] && pads[i].buttons != prev_btn[i]) {
            rt_log("[input] port %d buttons %04X stick %02X %02X", i + 1, pads[i].buttons, pads[i].stick_x, pads[i].stick_y);
            prev_btn[i] = pads[i].buttons;
            logged++;
        }
    if ((ov & OV_MENU) != (prev_ov & OV_MENU) && logged < 40) {
        rt_log("[input] menu button (F1 / Back) %s", ov & OV_MENU ? "down" : "up");
        logged++;
    }
    prev_ov = ov;
    ov |= input_script_menu();  /* SR_INPUT "M." steps (tests) */
    int menu = overlay_input(ov);
    (void)overlay_take_controllers_request();  /* nothing to set up on the desktop */
    for (int i = 0; i < PORTS; i++) {
        atomic_store(&g_pad[i], pack(menu ? &k_neutral : &pads[i]));
        atomic_store(&g_attached[i], i < g_forced_ports || has_dev[i]);
    }
}

int input_connected(int chan) {
    return chan >= 0 && chan < PORTS && atomic_load(&g_attached[chan]);
}

void input_get_pad(int chan, GcPad* out) {
    chan &= 3;
    unpack(atomic_load(&g_pad[chan]), out);
    input_script_apply(chan, out);
}

void input_set_rumble(int chan, int motor) {
    g_rumble[chan & 3] = motor == 1;
}
