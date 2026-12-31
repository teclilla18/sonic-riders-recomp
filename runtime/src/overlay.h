/* The settings menu and FPS counter drawn over the game's picture (runtime/src/menu.cpp: Dear ImGui,
 * laid out like SwitchWakerHD's settings, in Sonic colours). Hold Minus (Switch) / Back or F1
 * (desktop) for half a second to open it; while it is open the game sees no buttons. L / R switch
 * tabs, the D-pad moves, A chooses, B goes back or closes.
 * The image is drawn in software (menu_raster.cpp) and composited by the backend over the presented
 * picture, scaled to the whole screen. Everything here runs on the render thread (which also pumps
 * input), except overlay_set_fps. On the Switch the menu has no Quit Game (HOME closes games). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OVERLAY_W 1280
#define OVERLAY_H 720
/* Keep input and layout in logical coordinates. */
#ifdef _WIN32
#define OVERLAY_DENSITY 2
#else
#define OVERLAY_DENSITY 1
#endif
#define OVERLAY_PIX_W (OVERLAY_W * OVERLAY_DENSITY)
#define OVERLAY_PIX_H (OVERLAY_H * OVERLAY_DENSITY)

enum { OV_UP = 1, OV_DOWN = 2, OV_LEFT = 4, OV_RIGHT = 8, OV_ACCEPT = 16, OV_BACK = 32, OV_MENU = 64, OV_TAB_L = 128, OV_TAB_R = 256, OV_CHAT_SPACE = 512, OV_CHAT_BACKSPACE = 1024, OV_CHAT_SEND = 2048, OV_CHAT_OPEN = 4096,
       OV_GAME_X = 8192 /* the game's X button as the player has it mapped (the menu's quit shortcut) */ };

/* each input poll, with the OV_* buttons held: 1 while the game must see a neutral controller */
int overlay_input(unsigned held);
/* 1 while a menu text box has the keyboard (letter keys are then text, not menu buttons) */
int overlay_text_typing(void);
/* the overlay image (OVERLAY_PIX_W x OVERLAY_PIX_H RGBA, premultiplied alpha) or NULL when there is nothing to
 * show; *version changes whenever the pixels do. box (may be NULL) gets the rectangle x0, y0, x1, y1
 * outside which the image is transparent (all 0: nothing to draw) */
const uint8_t* overlay_image(unsigned* version, int box[4]);
void overlay_set_fps(float fps);  /* any thread */
/* a message across the top of the screen until replaced; NULL or "" removes it (any thread) */
void overlay_set_banner(const char* text);
void overlay_join_notice(const char* text);
enum { ROOM_CHAT_BYTES = 160 };
void overlay_chat_room(uint32_t room);              /* network owner: zero closes and clears chat */
void overlay_chat_receive(const char* name, const char* text);
void overlay_chat_error(const char* text);
int overlay_chat_take(uint32_t room, char text[ROOM_CHAT_BYTES + 1]);
void overlay_chat_open(void);                       /* render thread */
void overlay_chat_open_keyboard(void);              /* desktop typing shortcut */
#ifdef __SWITCH__
void overlay_chat_use_plus(int use_plus);            /* a single sideways right Joy-Con */
#endif
#if defined(__ANDROID__) || defined(SR_IOS)
int overlay_chat_touch(float x, float y);           /* consumes a tap on the chat bubble */
#endif
/* the menu's "Save screenshot": 1 once after it was chosen (the backend saves the next picture) */
int overlay_take_screenshot_request(void);
void overlay_request_screenshot(void);
/* the menu's "Controllers": 1 once after it was chosen (Switch: show the system's controller screen) */
int overlay_take_controllers_request(void);
/* the menu's "Quit game" (PC): 1 once after it was confirmed (the platform exits as when the window closes) */
int overlay_take_quit_request(void);
/* quit as if the window closed: the render thread exits at the end of its frame, never while it draws */
void overlay_request_quit(void);
/* Render thread only, after its last overlay call: stop the raster helper before ImGui/SDL teardown. */
void overlay_shutdown(void);
int overlay_menu_open(void);
/* wide screens: width (overlay pixels) of the settings panel strip the backend draws at the screen's left edge, 0 = none */
int overlay_left_panel(void);
/* update_check.c: an update is being installed behind the logo screen? what: 'D' downloading (a of b bytes), 'I' putting in place, 'B' building (a of b steps) */
int update_screen(char* what, long long* a, long long* b);
int overlay_covers_screen(void);                   /* 1 = black out the whole screen under the picture (start-up tip) */
void overlay_from_screen(float x, float y, float w, float h, float* ox, float* oy);  /* screen point -> overlay pixels */
/* phones, moving the touch buttons (menu.cpp touch_bar): on?; a point on its bar (overlay pixels)?; the Controls page is open? */
int overlay_touch_edit(void);
int overlay_touch_bar(float x, float y);
int overlay_touch_preview(void);
void overlay_menu_toggle(void);                    /* touch controls: open/close the menu at once */
void overlay_pointer(float x, float y, int down);  /* touch on the open menu (overlay pixels) */
/* PC mouse on the open menu (overlay pixels; button 0 left, 1 right, 2 middle; wheel in lines, + = up) */
void overlay_mouse_pos(float x, float y);
void overlay_mouse_button(int button, int down);
void overlay_mouse_wheel(float dx, float dy);
void overlay_text(const char* text); /* SDL_TEXTINPUT, for online name and room chat */
void overlay_edit_key(int backspace, int enter, int down);

#ifdef __cplusplus
}
#endif
