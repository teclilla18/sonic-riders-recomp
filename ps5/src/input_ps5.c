/*
 * Sonic Riders for the PlayStation 5 - DualSense controllers as GameCube ports 1-4. Pumped on the render
 * thread (render_vk.c), as the Switch's input_hid.c.
 *
 * Players are the console's: each signed-in user's controller (src/platform.c). Player 1 is the user who
 * started the game; ports 2-4 report a controller only while that player has one, so the game's PAD library
 * sees it plugged in or out. The layout is the PC build's PlayStation one (platform/host/input_sdl.c):
 *
 *   Cross = A, Circle = B, Square = X, Triangle = Y, R1 = Z, Options = START, D-pad = D-pad,
 *   left stick = main stick, right stick = C stick, L2 / R2 = L / R (analog, the click at the bottom).
 *
 * The settings menu: click the touch pad (player 1). In the menu: D-pad or left stick to move, Cross to
 * choose, Circle to go back, L1 / R1 to change tabs. The PS button and Create belong to the system.
 *
 * SPDX-License-Identifier: MIT
 */
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "overlay.h"
#include "platform.h"
#include "runtime.h"

enum { B_LEFT = 0x1, B_RIGHT = 0x2, B_DOWN = 0x4, B_UP = 0x8, B_Z = 0x10, B_R = 0x20, B_L = 0x40,
       B_A = 0x100, B_B = 0x200, B_X = 0x400, B_Y = 0x800, B_START = 0x1000 };

#define PORTS 4
#define TRIGGER_CLICK 230 /* of 255: the GameCube's digital L / R at the bottom of the travel */

static _Atomic uint64_t g_state[PORTS];
static _Atomic int g_connected[PORTS];
static _Atomic int g_rumble[PORTS];
static int g_rumbling[PORTS];
static struct pad_reading g_last[PORTS]; /* the newest reading that was input for the game */
static int g_have[PORTS];
static int g_opened;
int ps5_kbd_active(void);  /* keyboard_ps5.c */
static uint32_t g_prev_buttons;

static const GcPad k_neutral = {0, 0x80, 0x80, 0x80, 0x80, 0, 0};

static uint64_t
pack(const GcPad *p)
{
   return (uint64_t)p->buttons | (uint64_t)p->stick_x << 16 | (uint64_t)p->stick_y << 24 | (uint64_t)p->c_x << 32 |
          (uint64_t)p->c_y << 40 | (uint64_t)p->trig_l << 48 | (uint64_t)p->trig_r << 56;
}

static uint8_t
axis8(double v)
{
   long r = 0x80 + lround(v * 100.0);
   return (uint8_t)(r < 1 ? 1 : r > 255 ? 255 : r);
}

/* A stick (0..255 a side, 128 at rest, y down-positive) -> GameCube (0x80 +- 100, y up-positive). A round
 * dead zone of 25% of the throw and the rest rescaled, as the PC build does: the game's menus move from about
 * 20 of 100 and repeat fast while held, so a loose stick must read zero. */
#define STICK_DEAD 0.25
static void
stick8(uint8_t x, uint8_t y, uint8_t *ox, uint8_t *oy)
{
   const double fx = ((double)x - 128.0) / 127.0, fy = (128.0 - (double)y) / 127.0;
   const double m = sqrt(fx * fx + fy * fy);
   if (m <= STICK_DEAD) {
      *ox = *oy = 0x80;
      return;
   }
   double s = (m - STICK_DEAD) / (1.0 - STICK_DEAD);
   if (s > 1.0)
      s = 1.0;
   s /= m;
   *ox = axis8(fx * s);
   *oy = axis8(fy * s);
}

static void
trigger(uint8_t v, uint8_t *analog, uint16_t *buttons, uint16_t click)
{
   if (v <= 8)
      return;
   *analog = v;
   if (v >= TRIGGER_CLICK) {
      *buttons |= click;
      *analog = 255; /* as on a GameCube, a click is the bottom of the travel */
   }
}

static GcPad
gamecube(const struct pad_reading *r)
{
   GcPad p = k_neutral;
   const uint32_t b = r->buttons;
   if (b & PAD_CROSS)
      p.buttons |= B_A;
   if (b & PAD_CIRCLE)
      p.buttons |= B_B;
   if (b & PAD_SQUARE)
      p.buttons |= B_X;
   if (b & PAD_TRIANGLE)
      p.buttons |= B_Y;
   if (b & PAD_R1)
      p.buttons |= B_Z;
   if (b & PAD_OPTIONS)
      p.buttons |= B_START;
   if (b & PAD_UP)
      p.buttons |= B_UP;
   if (b & PAD_DOWN)
      p.buttons |= B_DOWN;
   if (b & PAD_LEFT)
      p.buttons |= B_LEFT;
   if (b & PAD_RIGHT)
      p.buttons |= B_RIGHT;
   stick8(r->left_x, r->left_y, &p.stick_x, &p.stick_y);
   stick8(r->right_x, r->right_y, &p.c_x, &p.c_y);
   trigger(r->l2, &p.trig_l, &p.buttons, B_L);
   trigger(r->r2, &p.trig_r, &p.buttons, B_R);
   return p;
}

/* The settings menu's buttons from player 1's controller (overlay.h) */
static unsigned
menu_buttons(const struct pad_reading *r, const GcPad *p)
{
   unsigned o = 0;
   const uint32_t b = r->buttons;
   if (b & PAD_UP)
      o |= OV_UP;
   if (b & PAD_DOWN)
      o |= OV_DOWN;
   if (b & PAD_LEFT)
      o |= OV_LEFT;
   if (b & PAD_RIGHT)
      o |= OV_RIGHT;
   if (p->stick_y > 0x80 + 50)
      o |= OV_UP;
   if (p->stick_y < 0x80 - 50)
      o |= OV_DOWN;
   if (p->stick_x < 0x80 - 50)
      o |= OV_LEFT;
   if (p->stick_x > 0x80 + 50)
      o |= OV_RIGHT;
   if (b & PAD_CROSS)
      o |= OV_ACCEPT;
   if (b & PAD_CIRCLE)
      o |= OV_BACK;
   if (b & PAD_L1)
      o |= OV_TAB_L;
   if (b & PAD_R1)
      o |= OV_TAB_R;
   if (b & PAD_TRIANGLE)
      o |= OV_CHAT_SPACE;
   if (b & PAD_SQUARE)
      o |= OV_CHAT_BACKSPACE | OV_GAME_X;
   if (b & PAD_OPTIONS)
      o |= OV_CHAT_SEND;
   if (b & PAD_L3)            /* pressed twice in a room: the chat (menu.cpp) */
      o |= OV_CHAT_OPEN;
   return o;
}

void
input_init(void)
{
   input_script_init();
   g_opened = pad_open();
   rt_log("[input] DualSense: %s", g_opened ? "player 1's controller open" : "no controller yet (a user signs in later)");
}

void
input_pump(void)
{
   struct pad unused;
   pad_poll(&unused);
   const uint32_t players = pad_players();
   GcPad p[PORTS];
   unsigned ov = 0;
   /* while the system keyboard is up the presses are its own: every port at rest, and so until the buttons pressed on
    * it are let go (the Cross that confirms it must not also press A in the menu behind it) */
   static int kbd_hold;
   if (ps5_kbd_active())
      kbd_hold = 1;
   for (int i = 0; i < PORTS; i++) {
      const struct pad_reading *r;
      const int n = pad_player_readings(i, &r);
      for (int k = 0; k < n; k++) {
         if (!r[k].connected)
            continue;
         /* while the system has the controller (the PS button's menu, the keyboard) the game sees it at rest */
         if (i == 0 && kbd_hold && !ps5_kbd_active() && !(r[k].buttons & ~PAD_INTERCEPTED))
            kbd_hold = 0;
         if ((r[k].buttons & PAD_INTERCEPTED) || kbd_hold) {
            memset(&g_last[i], 0, sizeof(g_last[i]));
            g_last[i].left_x = g_last[i].left_y = g_last[i].right_x = g_last[i].right_y = 128;
         } else {
            g_last[i] = r[k];
         }
         g_have[i] = 1;
      }
      const int connected = (players >> i) & 1;
      if (!connected)
         g_have[i] = 0;
      p[i] = g_have[i] ? gamecube(&g_last[i]) : k_neutral;
      if (i == 0) {
         ov = g_have[0] ? menu_buttons(&g_last[0], &p[0]) : 0;
         /* the touch pad's click opens and closes the menu at once */
         const uint32_t b = g_have[0] ? g_last[0].buttons : 0;
         if ((b & PAD_TOUCH_PAD) && !(g_prev_buttons & PAD_TOUCH_PAD))
            overlay_menu_toggle();
         g_prev_buttons = b;
      }
      if (i > 0 && atomic_load(&g_connected[i]) != connected) {
         atomic_store(&g_connected[i], connected);
         rt_log("[input] player %d: controller %s", i + 1, connected ? "connected" : "gone");
      }
      const int rumble = atomic_load(&g_rumble[i]);
      if (rumble != g_rumbling[i]) {
         g_rumbling[i] = rumble;
         pad_player_vibrate(i, rumble ? 0.5f : 0.0f, rumble ? 0.5f : 0.0f);
      }
   }
   /* the settings menu is driven by player 1; while it is open every port is at rest */
   ov |= input_script_menu();
   const int menu = overlay_input(ov);
   for (int i = 0; i < PORTS; i++)
      atomic_store(&g_state[i], pack(menu ? &k_neutral : &p[i]));
}

/* Port 1 always has a controller (the game waits for one there); ports 2-4 while their player has one. */
int
input_connected(int chan)
{
   if (chan == 0)
      return 1;
   return chan > 0 && chan < PORTS && atomic_load(&g_connected[chan]);
}

void
input_get_pad(int chan, GcPad *out)
{
   const uint64_t v = atomic_load(&g_state[chan & 3]);
   out->buttons = (uint16_t)v;
   out->stick_x = (uint8_t)(v >> 16);
   out->stick_y = (uint8_t)(v >> 24);
   out->c_x = (uint8_t)(v >> 32);
   out->c_y = (uint8_t)(v >> 40);
   out->trig_l = (uint8_t)(v >> 48);
   out->trig_r = (uint8_t)(v >> 56);
   input_script_apply(chan, out);
}

/* The game's rumble (on / off); the pump hands it to the controller. */
void
input_set_rumble(int chan, int motor)
{
   if (chan >= 0 && chan < PORTS)
      atomic_store(&g_rumble[chan], motor != 0);
}

/* Row i of the button map, for the menu (its quit shortcut names the game's X button): the DualSense layout above,
 * fixed. No keyboard. */
int
input_map_row(int i, const char **gc, const char **key, const char **pad)
{
   static const char *const k_gc[12] = {"A", "B", "X", "Y", "Z", "L", "R", "START",
                                         "D-pad up", "D-pad down", "D-pad left", "D-pad right"};
   static const char *const k_ds[12] = {"Cross", "Circle", "Square", "Triangle", "R1", "L2", "R2", "Options",
                                         "D-pad up", "D-pad down", "D-pad left", "D-pad right"};
   if (i < 0 || i >= 12)
      return 0;
   *gc = k_gc[i];
   *key = "-";
   *pad = k_ds[i];
   return 1;
}
