/* The settings menu and FPS counter (overlay.h): Dear ImGui, laid out like SwitchWakerHD's settings
 * overlay (a centred panel with tabs; L / R switch tabs; a gold controller cursor; teal-style section
 * headings and grey notes; a short explanation on the selected option; Close and Quit Game on every
 * tab, Quit asking first; the Switch has no Quit: HOME closes games there), in Sonic colours.
 * ImGui runs on the render thread (which pumps input). When its picture changes, the draw lists are
 * copied and drawn in software (menu_raster.cpp) by a low-priority helper thread into the image that
 * is not on screen, so the render thread never waits for it; the image is then swapped in. */
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(__SWITCH__) && !defined(SR_PS5)
#include <SDL.h>
#endif
#ifdef SR_PS5  /* the PS5 build has no SDL (ps5/): text comes from the system keyboard (ps5/src/keyboard_ps5.c) */
[[maybe_unused]] static inline void SDL_StartTextInput(void) {}
[[maybe_unused]] static inline void SDL_StopTextInput(void) {}
typedef struct SDL_Rect { int x, y, w, h; } SDL_Rect;
[[maybe_unused]] static inline void SDL_SetTextInputRect(const SDL_Rect*) {}
extern "C" int ps5_kbd_open(int digits, const char* title, const char* initial, int max_len);
extern "C" int ps5_kbd_poll(int ticket, char* out, int cap);
extern "C" void ps5_kbd_close(int ticket);
#endif

#include "imgui.h"
#include "imgui_internal.h"  /* ClearActiveID: touch scrolling (phones) */
#include <string>
#include <vector>
#include "menu_raster.h"
#include "overlay.h"
#include <time.h>
#include "runtime.h"
#include "settings.h"
#include "pictest.h"
#include "achievements.h"
#include "running_shoes.h"
#include "pc_picture.h"
#include "lan_lobby.h"
#include "inet.h"
#include "relay.h"
#include "online_boot.h"
#include "net_compat.h"
#ifdef __SWITCH__
#include <switch.h>
#endif

#include "drop_report.h"
#include "mods_kind.h"

extern "C" {
extern const char g_build_version[];
#ifdef _WIN32
int render_pc_graphics_status(void);
#endif
#if defined(__ANDROID__)
const char* render_vk_paths(void); /* render_vk.c: graphics chip and the drawing paths that are off */
#endif
void platform_share_drop_report(const char* path); /* platform_host.c; Switch: none, the path is shown */
int mods_count(void);
const char* mods_title(int i);
int mods_enabled(int i);
const char* input_chat_key(void); /* input_sdl.c */
void mods_set_enabled(int i, int on);
#ifdef SR_IOS
const char* ios_bundle_id(void); /* ios_scene.m */
#endif
/* phones (Android, iOS): always full screen, touch controls, no PC picture options */
#if defined(__ANDROID__) || defined(SR_IOS)
#define SR_PHONE 1
/* the touch buttons' layout (platform/android/touch_android.c) */
#include <SDL.h>
enum { TOUCH_STANDARD, TOUCH_SIMPLE, TOUCH_LEFT_HANDED, TOUCH_OWN };
void touch_layout_get(int* preset, int* size, int* see, int* big, int* own);
void touch_layout_set(int preset, int size, int see);
void touch_layout_save(void);
void touch_layout_code(char* out, size_t size);
int touch_layout_use_code(const char* text);
void touch_edit_begin(void);
const char* touch_edit_selected(int* hidden, int* can_hide);
void touch_edit_resize(int step);
void touch_edit_hide(void);
#endif
/* picture options (Display tab): each one shows only on platforms whose renderer does it
 * (docs/notes/picture-options-port.md). PC and Linux: render_gl.c has them all. */
#if !defined(__SWITCH__) && !defined(SR_PHONE) && !defined(SR_PS5)
#define PIC_SCALE_SLIDER 1  /* 1x-4x */
#define PIC_MSAA 1
#define PIC_FSR 1
#define PIC_BLOOM 1
#define PIC_GRADE 1
#define PIC_CHARLIGHT 1
#define PIC_WINDOW 1
#define PIC_TEXFILTER 1  /* render_gl.c bind_textures: mipmaps + anisotropic filtering (setting aniso) */
#define PIC_AO 1         /* render_gl.c ao_pass (setting ao) */
#endif
#if defined(__SWITCH__)
#define PIC_RES_RADIO 1  /* 1x / 1.5x / 2x (the EFB is allocated at 2x) */
#define PIC_FSR 1        /* render_deko.c */
#define PIC_BLOOM 1
#define PIC_GRADE 1
#endif
#if defined(__ANDROID__) || defined(SR_IOS) || defined(SR_PS5)  /* render_vk.c (iOS: on MoltenVK; PS5: on RADV) */
#define PIC_RES_RADIO 1
#define PIC_FSR 1
#define PIC_BLOOM 1
#define PIC_GRADE 1
#endif
#if !defined(__SWITCH__) && !defined(SR_PHONE) && !defined(SR_PS5)
#define HAVE_BUG_REPORT 1
int platform_bug_report(char* name, size_t n);  /* platform_host.c */
void platform_open_game_folder(void);
#endif
#ifdef _WIN32
const char* update_available(void);  /* update_check.c: the newer release's tag, or NULL */
const char* update_unbuilt(void);    /* update_check.c: a newer version unpacked here but not built, or NULL */
const char* update_notes(void);      /* its release notes, or NULL */
int SDL_OpenURL(const char* url);
#define UPDATE_PAGE "https://github.com/teclilla18/sonic-riders-recomp/releases/latest"
#define DISCORD_PAGE "https://discord.gg/nUuvcCXcRj"
#endif
}

namespace {

constexpr uint64_t kHoldTicks = 40500000ull / 2;  /* Minus / Back / F1 held this long opens the menu (0.5 s) */
constexpr float kFontSize = 19.0f;

/* two images: g_front is shown, the other is drawn by the helper thread; each with its content
 * rectangle (x0, y0, x1, y1; empty when x0 >= x1), outside which it is transparent */
uint8_t g_img[2][OVERLAY_PIX_W * OVERLAY_PIX_H * 4];
int g_box[2][4];
int g_front;
unsigned g_version;
bool g_open, g_gate, g_quit_popup;
bool g_leave_popup;  /* the quit confirmation page asks about leaving an online room instead (page_home) */
unsigned g_prev;
uint64_t g_menu_since;
std::atomic<int> g_fps10{0};
int g_shown_fps10 = -1;
int g_tab, g_select_tab = -1;
int g_page = -1;  /* the menu panel: -1 = Home, else the page (settings_window) */
bool g_popup_shown;  /* a dialog (quit confirmation, a code pad) is open over the panel */
bool g_mods_changed;
int g_shot_request, g_pads_request, g_quit_request;
bool g_just_opened;
bool g_ready;
uint64_t g_last_ns;
uint64_t g_last_hash;
bool g_had_image;
/* overlay_set_banner: a message across the top (online play: desync, connection lost).
 * The mutexes here are never destroyed: threads still use them while exit() runs the static destructors,
 * and bionic aborts on a destroyed mutex (Android crash report at app exit, 2026-11-07). */
std::mutex& g_banner_lock = *new std::mutex;
char g_banner_next[256], g_banner[256];
char g_join_notice_next[128], g_join_notice[128];
uint64_t g_join_notice_until, g_join_notice_shown_until;
std::atomic<unsigned> g_banner_seq{0};
unsigned g_shown_banner_seq;

struct ChatLine {
    char name[RELAY_NAME];
    char text[ROOM_CHAT_BYTES + 1];
};
std::mutex& g_chat_lock = *new std::mutex;
std::atomic<uint32_t> g_chat_room{0};
std::atomic<uint64_t> g_chat_notice_until{0};
std::atomic<uint64_t> g_chat_last_ns{0};       /* the last message came, for the chat box */
std::atomic<uint32_t> g_chat_seq{0};
ChatLine g_chat_lines[24];
unsigned g_chat_count;
char g_chat_pending[ROOM_CHAT_BYTES + 1], g_chat_status[96];
bool g_chat_open, g_chat_focus, g_chat_type_focus, g_chat_muted;
bool g_chat_notice, g_chat_send_requested;
#ifdef __SWITCH__
bool g_chat_use_plus;
#endif
uint32_t g_chat_view_room;
char g_chat_draft[ROOM_CHAT_BYTES + 1];
#if !defined(__SWITCH__) && !defined(__SWITCH2__)
bool g_chat_ime;
#endif

/* the helper thread's job: a copy of one frame's draw lists */
struct Job {
    ImDrawData dd;
    int buf;
    int box[4];
    double ms;
    bool open;  /* the picture shows the settings menu */
    int chat;   /* g_front_chat */
};
bool g_front_open;  /* g_front's picture shows the settings menu */
int g_front_chat;   /* how much of g_front's picture belongs to the screen's left edge for the chat box (0 = it is not there) */
std::mutex& g_mx = *new std::mutex;
/* never destroyed: the helper thread waits on it for the whole run, and glibc's destructor waits for
 * the waiters, so exit() (window closed, perf test done) hung forever on Linux */
std::condition_variable& g_cv = *new std::condition_variable;
Job* g_job;        /* waiting for the helper (render thread -> helper) */
Job* g_done;       /* drawn (helper -> render thread) */
bool g_busy;       /* a job is out (render thread only) */
bool g_retry;      /* a changed picture waits for the helper */
bool g_worker_started;
bool g_worker_stopping, g_worker_stopped;
#if defined(__ANDROID__) || defined(SR_IOS)
SDL_Thread* g_raster_thread;
#endif

void job_free(Job* j) {
    for (ImDrawList* l : j->dd.CmdLists) IM_DELETE(l);
    delete j;
}

/* the area the draw lists cover: their vertices, inside their clip rectangles */
void content_box(const ImDrawData* dd, int box[4]) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (const ImDrawList* l : dd->CmdLists)
        for (const ImDrawCmd& c : l->CmdBuffer) {
            if (c.UserCallback || !c.ElemCount) continue;
            float vx0 = 1e9f, vy0 = 1e9f, vx1 = -1e9f, vy1 = -1e9f;
            const ImDrawIdx* ix = l->IdxBuffer.Data + c.IdxOffset;
            const ImDrawVert* v = l->VtxBuffer.Data + c.VtxOffset;
            for (unsigned i = 0; i < c.ElemCount; i++) {
                const ImVec2 p = v[ix[i]].pos;
                vx0 = fminf(vx0, p.x), vy0 = fminf(vy0, p.y), vx1 = fmaxf(vx1, p.x), vy1 = fmaxf(vy1, p.y);
            }
            vx0 = fmaxf(vx0, c.ClipRect.x), vy0 = fmaxf(vy0, c.ClipRect.y);
            vx1 = fminf(vx1, c.ClipRect.z), vy1 = fminf(vy1, c.ClipRect.w);
            if (vx0 >= vx1 || vy0 >= vy1) continue;
            x0 = fminf(x0, vx0), y0 = fminf(y0, vy0), x1 = fmaxf(x1, vx1), y1 = fmaxf(y1, vy1);
        }
    box[0] = (int)fmaxf(0.0f, floorf(x0) - 1);
    box[1] = (int)fmaxf(0.0f, floorf(y0) - 1);
    box[2] = (int)fminf((float)OVERLAY_PIX_W, ceilf(x1) + 1);
    box[3] = (int)fminf((float)OVERLAY_PIX_H, ceilf(y1) + 1);
    if (box[0] >= box[2] || box[1] >= box[3]) box[0] = box[1] = box[2] = box[3] = 0;
}

void clear_box(uint8_t* img, const int b[4]) {
    for (int y = b[1]; y < b[3]; y++) memset(img + ((size_t)y * OVERLAY_PIX_W + b[0]) * 4, 0, (size_t)(b[2] - b[0]) * 4);
}

/* off the game's core and below the GP thread there (gx_fifo.c): it only uses spare time */
int raster_thread(void*) {
    rt_thread_pin(2);
    rt_thread_lower_priority();
    rt_thread_lower_priority();
    for (;;) {
        Job* j;
        {
            std::unique_lock<std::mutex> lk(g_mx);
            g_cv.wait(lk, [] { return g_job != nullptr || g_worker_stopping; });
            if (g_worker_stopping) break;
            j = g_job;
            g_job = nullptr;
        }
        uint64_t t0 = platform_now_ns();
        uint8_t* img = g_img[j->buf];
        clear_box(img, g_box[j->buf]);
        menu_raster(&j->dd, img, OVERLAY_PIX_W, OVERLAY_PIX_H);
        j->ms = (platform_now_ns() - t0) / 1e6;
        std::lock_guard<std::mutex> lk(g_mx);
        g_done = j;
    }
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_worker_stopped = true;
    }
    g_cv.notify_all();
    return 0;
}

const ImVec4 kAccentAudio(0.30f, 0.66f, 1.00f, 1.0f);
/* ---- Sonic colours ---- */
const ImVec4 kGold(1.00f, 0.82f, 0.18f, 1.0f);    /* rings */
const ImVec4 kNote(0.72f, 0.79f, 0.92f, 1.0f);
const ImVec4 kWarn(1.00f, 0.42f, 0.32f, 1.0f);    /* Sonic's shoes */

void setup_style() {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 10;
    s.ChildRounding = 6;
    s.FrameRounding = 5;
    s.PopupRounding = 6;
    s.GrabRounding = 5;
    s.TabRounding = 6;
    s.WindowPadding = ImVec2(16, 14);
    s.FramePadding = ImVec2(10, 6);
    s.ItemSpacing = ImVec2(10, 8);
    s.WindowBorderSize = 1;
    s.FrameBorderSize = 1;
    s.WindowTitleAlign = ImVec2(0.5f, 0.5f);
    s.SeparatorTextBorderSize = 2;
    s.AntiAliasedLinesUseTex = false;  /* the software renderer samples without filtering (menu_raster.cpp) */
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = ImVec4(0.96f, 0.97f, 1.00f, 1.0f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.56f, 0.70f, 1.0f);
    c[ImGuiCol_WindowBg] = ImVec4(0.02f, 0.05f, 0.17f, 1.00f);   /* deep navy (opaque: plain stores in menu_raster.cpp) */
    c[ImGuiCol_ChildBg] = ImVec4(0.03f, 0.07f, 0.22f, 1.00f);    /* the page area, a shade lighter */
    c[ImGuiCol_PopupBg] = ImVec4(0.03f, 0.08f, 0.24f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(0.20f, 0.46f, 1.00f, 0.55f);     /* Sonic blue */
    c[ImGuiCol_TitleBg] = ImVec4(0.06f, 0.20f, 0.62f, 1.0f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.08f, 0.30f, 0.86f, 1.0f);
    c[ImGuiCol_FrameBg] = ImVec4(0.08f, 0.16f, 0.42f, 0.85f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.12f, 0.27f, 0.64f, 0.90f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.16f, 0.35f, 0.80f, 1.0f);
    c[ImGuiCol_Button] = ImVec4(0.10f, 0.32f, 0.88f, 0.90f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.47f, 1.00f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.30f, 0.56f, 1.00f, 1.0f);
    c[ImGuiCol_Header] = ImVec4(0.10f, 0.32f, 0.88f, 0.70f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.47f, 1.00f, 0.85f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.30f, 0.56f, 1.00f, 1.0f);
    c[ImGuiCol_Tab] = ImVec4(0.06f, 0.18f, 0.52f, 0.90f);
    c[ImGuiCol_TabHovered] = ImVec4(0.22f, 0.47f, 1.00f, 1.0f);
    c[ImGuiCol_TabSelected] = ImVec4(0.14f, 0.38f, 0.96f, 1.0f);
    c[ImGuiCol_TabSelectedOverline] = kGold;
    c[ImGuiCol_CheckMark] = kGold;
    c[ImGuiCol_SliderGrab] = ImVec4(0.95f, 0.75f, 0.12f, 1.0f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.00f, 0.86f, 0.28f, 1.0f);
    c[ImGuiCol_Separator] = ImVec4(0.20f, 0.46f, 1.00f, 0.40f);
    c[ImGuiCol_NavCursor] = kGold;  /* the controller cursor: gold, easy to follow */
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.05f, 0.55f);
}

void setup_fonts() {
    ImGuiIO& io = ImGui::GetIO();
#ifdef __SWITCH__
    /* the console's own font, as SwitchWakerHD (its overlay_switch.cpp) */
    static bool pl;
    if (!pl && R_SUCCEEDED(plInitialize(PlServiceType_User))) pl = true;
    PlFontData font;
    if (pl && R_SUCCEEDED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) {
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;  /* the system's shared memory */
        if (io.Fonts->AddFontFromMemoryTTF(font.address, (int)font.size, kFontSize, &cfg)) {
            rt_log("[menu] font: the system font");
            return;
        }
    }
#else
    static const char* const candidates[] = {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf",
                                             "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"};
    for (const char* path : candidates) {
        if (FILE* f = fopen(path, "rb")) {
            fclose(f);
            if (io.Fonts->AddFontFromFileTTF(path, kFontSize)) {
                rt_log("[menu] font: %s", path);
                return;
            }
        }
    }
#endif
    ImFontConfig cfg;
    cfg.SizePixels = kFontSize;
    io.Fonts->AddFontDefault(&cfg);
    rt_log("[menu] font: Dear ImGui's default");
}

static void load_ach_fonts();
void init() {
    if (g_ready) return;
    g_ready = true;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(OVERLAY_W, OVERLAY_H);
    io.DisplayFramebufferScale = ImVec2(OVERLAY_DENSITY, OVERLAY_DENSITY);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NoMouseCursorChange;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad | ImGuiBackendFlags_RendererHasTextures;
    io.BackendRendererName = "sonicriders-software";
    io.ConfigNavCursorVisibleAlways = true;
    setup_style();
    setup_fonts();
    load_ach_fonts();
    g_last_ns = platform_now_ns();
}

/* ---- widgets (2026-12-10 revamp): one row style for everything, as the Switch's Ultrahand lists. A section
 * title, then full-width rows: a choice (dot at the left, filled when chosen), an on / off option ("On" / "Off" at
 * the right), a full-width slider under its label. The selected row's explanation shows at the bottom. ---- */
const ImVec4 kAccent(0.30f, 0.66f, 1.00f, 1.0f);  /* Sonic blue: values, section titles, the title's second word */
const ImVec4 kDim(0.55f, 0.60f, 0.70f, 1.0f);
void help(const char* text);
void heading(const char* text) {
    ImGui::Dummy(ImVec2(0, 8.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y), ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y), IM_COL32(77, 168, 255, 110));
    ImGui::Dummy(ImVec2(0, 3.0f));
}
void note(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, kNote);
    ImGui::SetWindowFontScale(ImGui::GetCurrentWindow()->FontWindowScale * 0.90f);
    ImGui::TextWrapped("%s", text);
    ImGui::SetWindowFontScale(ImGui::GetCurrentWindow()->FontWindowScale / 0.90f);
    ImGui::PopStyleColor();
}
void warn(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}
/* one full-width row. marker: 0 none, 1 an empty dot, 2 a filled dot (choices). right: text at the right edge. */
bool base_row(const char* id, const char* right, const ImVec4& right_col, const char* tip, int marker, float pad, bool focus = false) {
    char shown[128];
    snprintf(shown, sizeof shown, "%s", id);
    if (char* cut = strstr(shown, "##")) *cut = 0;  /* "Label##id": the part after ## only tells rows apart */
    const float h = ImGui::GetTextLineHeight() + pad;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushID(id);
    if (focus) ImGui::SetKeyboardFocusHere();
    bool hit = ImGui::Selectable("##row", false, 0, ImVec2(w, h));
    const bool selected = ImGui::IsItemFocused() || ImGui::IsItemHovered();
    const ImGuiID row_id = ImGui::GetItemID();
    ImGui::PopID();
    if (tip) help(tip);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float ty = p.y + (h - ImGui::GetTextLineHeight()) * 0.5f;
    float tx = p.x + 12.0f;
    if (marker >= 3) {  /* 3: a folded section (arrow right), 4: an open one (arrow down) */
        const ImVec2 c(p.x + 18.0f, p.y + h * 0.5f);
        const ImU32 col = ImGui::GetColorU32(marker == 4 ? kAccent : kDim);
        if (marker == 3) dl->AddTriangleFilled(ImVec2(c.x - 4, c.y - 6), ImVec2(c.x - 4, c.y + 6), ImVec2(c.x + 5, c.y), col);
        else dl->AddTriangleFilled(ImVec2(c.x - 6, c.y - 4), ImVec2(c.x + 6, c.y - 4), ImVec2(c.x, c.y + 5), col);
        tx = p.x + 36.0f;
    } else if (marker) {
        const ImVec2 c(p.x + 18.0f, p.y + h * 0.5f);
        dl->AddCircle(c, 7.0f, ImGui::GetColorU32(marker == 2 ? kAccent : kDim), 20, 1.6f);
        if (marker == 2) dl->AddCircleFilled(c, 4.0f, ImGui::GetColorU32(kAccent), 16);
        tx = p.x + 36.0f;
    }
    const bool off = ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled;
    /* a label longer than the room left of the value: cut with "..." and, while the row is selected, slid slowly
     * across and back (user, 2026-12-11: the Chaos Emerald row ran into "On") */
    const float right_w = right && *right ? ImGui::CalcTextSize(right).x + 16.0f : 0.0f;
    const float room = p.x + w - 12.0f - right_w - tx;
    const float text_w = ImGui::CalcTextSize(shown).x;
    const ImU32 text_col = ImGui::GetColorU32(off ? ImGuiCol_TextDisabled : ImGuiCol_Text);
    if (text_w <= room || room <= 20.0f) {
        dl->AddText(ImVec2(tx, ty), text_col, shown);
    } else if (selected) {
        static ImGuiID slide_id;
        static double slide_start;
        const double now = ImGui::GetTime();
        if (slide_id != row_id) { slide_id = row_id; slide_start = now; }
        const float over = text_w - room, speed = 40.0f, hold = 1.2f;  /* pixels a second; pause at each end */
        const float run = over / speed, cycle = 2.0f * (hold + run);
        float t = fmodf((float)(now - slide_start), cycle), x;
        if (t < hold) x = 0.0f;
        else if (t < hold + run) x = (t - hold) * speed;
        else if (t < 2.0f * hold + run) x = over;
        else x = over - (t - 2.0f * hold - run) * speed;
        dl->PushClipRect(ImVec2(tx, p.y), ImVec2(tx + room, p.y + h), true);
        dl->AddText(ImVec2(tx - x, ty), text_col, shown);
        dl->PopClipRect();
    } else {
        const float dots = ImGui::CalcTextSize("...").x;
        size_t n = strlen(shown);
        while (n > 0 && ImGui::CalcTextSize(shown, shown + n).x + dots > room) n--;
        while (n > 0 && ((unsigned char)shown[n] & 0xC0) == 0x80) n--;  /* not inside a UTF-8 letter */
        while (n > 0 && shown[n - 1] == ' ') n--;
        snprintf(shown + n, sizeof shown - n, "...");
        dl->AddText(ImVec2(tx, ty), text_col, shown);
    }
    if (right && *right)
        dl->AddText(ImVec2(p.x + w - 12.0f - ImGui::CalcTextSize(right).x, ty), ImGui::GetColorU32(off ? kDim : right_col), right);
    dl->AddLine(ImVec2(p.x, p.y + h + 2.0f), ImVec2(p.x + w, p.y + h + 2.0f), IM_COL32(255, 255, 255, 28));
    ImGui::Dummy(ImVec2(0, 1.0f));
    return hit;
}
const char* g_help_next;  /* the focused item's explanation: drawn at the bottom of the panel (settings_window) */
void help(const char* text) {
    if (ImGui::IsItemFocused() || ImGui::IsItemHovered()) g_help_next = text;
}
/* a choice: the row with the filled dot is the one in use */
bool radio(const char* label, bool active, const char* tip = nullptr) {
    return base_row(label, active ? "selected" : "", kAccent, tip, active ? 2 : 1, 14.0f) && !active;
}
/* on / off */
bool check(const char* label, int* value, const char* tip = nullptr) {
    bool hit = base_row(label, *value ? "On" : "Off", *value ? kAccent : kDim, tip, 0, 16.0f);
    if (hit) *value = !*value;
    return hit;
}
#ifdef PIC_WINDOW
/* PC window mode (setting fullscreen, #106): a window, a borderless window the size of the screen (no
 * display mode change, instant Alt+Tab) or exclusive fullscreen */
static bool window_mode_rows(int* v) {
    static const char* const names[FS_MODES] = {"Window", "Borderless fullscreen", "Exclusive fullscreen"};
    static const char* const tips[FS_MODES] = {
        "A normal window you can move and resize.",
        "A window without borders that covers the whole screen. The display is not switched to another mode: "
        "no black screen when the game starts or when you Alt+Tab. F11 or Alt+Enter switch to it.",
        "The display is handed to the game alone. Some screens go black for a moment when it starts or when you "
        "Alt+Tab. Pick this only if Borderless fullscreen gives you trouble."};
    bool hit = false;
    for (int i = 0; i < FS_MODES; i++)
        if (radio(names[i], *v == i, tips[i])) { *v = i; hit = true; }
    return hit;
}
#endif

void tip_menu_closed();
#ifdef SR_PHONE
bool g_touch_edit;  /* the menu's panel is away: the player moves the touch buttons (touch_bar) */
constexpr ImVec2 kTouchBarMin(300, 8), kTouchBarMax(980, 178);
#endif
void close_menu() {
#ifdef SR_PHONE
    if (g_touch_edit) touch_layout_save();
    g_touch_edit = false;
#endif
    tip_menu_closed();
    g_page = -1;
    g_open = false;
    g_gate = true;
    g_quit_popup = g_leave_popup = false;
}

#ifdef SR_PHONE
/* phones: a finger drag up or down scrolls the page (ImGui has no touch scrolling). Once the drag is clearly
 * vertical, whatever it started on (a radio button, a slider) is let go, so it is not changed or pressed. */
static void touch_scroll() {
    static bool scrolling;
    if (!ImGui::IsMouseDown(0)) {
        scrolling = false;
        return;
    }
    if (!scrolling) {
        ImVec2 d = ImGui::GetMouseDragDelta(0, 0.0f);
        if (fabsf(d.y) > ImGui::GetFontSize() * 0.6f && fabsf(d.y) > fabsf(d.x) * 1.5f &&
            ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            scrolling = true;
            ImGui::ClearActiveID();
            ImGui::SetScrollY(ImGui::GetScrollY() - d.y);  /* the movement so far */
        }
        return;
    }
    ImGui::SetScrollY(ImGui::GetScrollY() - ImGui::GetIO().MouseDelta.y);
}
#endif

/* ---- tabs ---- */
#ifdef PIC_SCALE_SLIDER
/* ---- PC Picture page (2026-12-14 revamp, user: "completely revamp the Picture category and make it user friendly
 * in every way possible, inspired by AAA games"). Layout as in modern PC games: one-click presets at the top, a live
 * GPU-time bar, then folding sections (one open at a time) with a summary of each on its closed row. Every option's
 * explanation says what it does and what it costs (GPU time measured on an RTX 3060, build/audit). Options that only
 * work together with another one switch that one on by themselves instead of silently showing nothing. ---- */
static int g_pic_open = -1;  /* the open section, -1 none */
static bool section_row(int id, const char* name, const char* summary, const char* tip) {
    const bool open = g_pic_open == id;
    ImGui::Dummy(ImVec2(0, 2.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, open ? kAccent : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    if (base_row(name, summary, kDim, tip, open ? 4 : 3, 18.0f)) g_pic_open = open ? -1 : id;
    ImGui::PopStyleColor();
    return g_pic_open == id;
}
static void pslider(const char* id, int* v, int lo, int hi, const char* fmt, const char* tip, int* also = nullptr, int also_v = 0) {
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SliderInt(id, v, lo, hi, fmt);
    help(tip);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        if (also && *v && !*also) *also = also_v;  /* switch on what this option needs */
        settings_apply();
    }
}
static void sub(const char* text) {  /* a small group title inside a section */
    ImGui::Dummy(ImVec2(0, 4.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::SetWindowFontScale(ImGui::GetCurrentWindow()->FontWindowScale * 0.86f);
    ImGui::TextUnformatted(text);
    ImGui::SetWindowFontScale(ImGui::GetCurrentWindow()->FontWindowScale / 0.86f);
    ImGui::PopStyleColor();
}

static void tab_picture_pc() {
    static bool test_open;  /* testing: SR_TEST_PICSEC=<n> starts with that section open (page pictures) */
    if (!test_open) { test_open = true; if (const char* t = getenv("SR_TEST_PICSEC")) g_pic_open = atoi(t); }
    Settings& s = g_settings;
    const PcPictureInfo* pc = render_pc_picture_info();
    /* photo mode: removed from the menu (user, 2026-12-18) until it is rethought */

    /* ---- 1. presets ---- */
    heading("Graphics quality");
    static bool can_undo;
    struct P { int id; const char* tip; };
    static const P presets[] = {
        {PC_ORIGINAL, "The game as it was, drawn at 2x. Nothing added."},
        {PC_PERFORMANCE, "For weak graphics cards and laptops. Drawn at 1x and sharpened, with only the nearly free "
                         "upgrades: sharp textures, better skies, a touch of modern light and glow. Faster than Original."},
        {PC_BALANCED, "Full size with FSR 3.1 or DLSS. Modern lighting on the world and the racers, bloom, sun rays and "
                      "light in the air, soft contact shade, wet streets and neon at night. Light on any recent card."},
        {PC_HIGH, "Medium plus sun shadows, fuller ambient occlusion and light bouncing off walls. "
                  "The recommended setting for graphics cards from the last few years."},
        {PC_ULTRA, "Everything at its highest: ray-traced sun shadows and occlusion (Windows), sunbeams cut by the "
                   "buildings, the strongest light, glow and reflections. For fast graphics cards."},
    };
    int match = PC_CUSTOM;
    for (const P& p : presets) if (settings_pc_preset_matches(p.id)) match = p.id;
    ImGui::PushID("pc_presets");
    {   /* one row, as other games have it: left and right step through the presets */
        int at = match == PC_CUSTOM ? -1 : match - PC_ORIGINAL, show = at < 0 ? PC_HIGH - PC_ORIGINAL : at;
        char fmt[64];
        snprintf(fmt, sizeof fmt, "Preset: %s%s", match == PC_CUSTOM ? "Custom" : pc_preset_names[match], match == PC_HIGH ? "  (recommended)" : "");
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt("##preset", &show, 0, PC_ULTRA - PC_ORIGINAL, fmt, ImGuiSliderFlags_NoInput) && show != at) {
            settings_pc_preset(PC_CUSTOM);  /* from the settings before any preset, so Undo goes back to them */
            settings_pc_preset(PC_ORIGINAL + show);
            can_undo = true;
            match = PC_ORIGINAL + show;
        }
        help(match == PC_CUSTOM ? "Your own mix of the settings below. Move left or right to pick a preset." : presets[match - PC_ORIGINAL].tip);
        if (ImGui::IsItemDeactivatedAfterEdit()) settings_apply();
    }
    if (can_undo) {
        if (base_row(settings_pc_comparing() ? "Compare: showing your old picture" : "Compare with your old picture",
                     "", kAccent, "Switch between the picture before the preset and the new one.", 0, 14.0f)) {
            settings_pc_compare();
            settings_apply();
        }
        if (base_row("Undo the preset", "", kDim, "Go back to the settings you had before picking a look.", 0, 14.0f)) {
            settings_pc_preset(PC_CUSTOM);
            can_undo = false;
            settings_apply();
        }
    }
    ImGui::PopID();

    /* live cost: green fits 60 FPS easily, yellow is close, red will drop frames */
    if (pc->samples) {
        const float ms = pc->gpu_ms, frac = ms / 16.7f > 1.0f ? 1.0f : ms / 16.7f;
        const ImVec4 col = ms < 12.0f ? ImVec4(0.35f, 0.85f, 0.45f, 1) : ms < 15.5f ? ImVec4(0.95f, 0.80f, 0.25f, 1) : ImVec4(1.0f, 0.38f, 0.32f, 1);
        char txt[96];
        snprintf(txt, sizeof txt, "Graphics card load %.1f ms of 16.7 (60 FPS)", ms);
        ImGui::Dummy(ImVec2(0, 4.0f));
        ImGui::TextUnformatted(txt);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + 8), IM_COL32(255, 255, 255, 30), 4.0f);
        dl->AddRectFilled(p, ImVec2(p.x + w * frac, p.y + 8), ImGui::GetColorU32(col), 4.0f);
        ImGui::Dummy(ImVec2(0, 12.0f));
        if (pc->recommendation != match && pc->recommendation > PC_CUSTOM) {
            char sug[96];
            snprintf(sug, sizeof sug, "Suggested for this graphics card: %s", pc_preset_names[pc->recommendation]);
            note(sug);
        }
    } else note("Race with this menu closed for a few seconds to see how hard the graphics card is working.");

    /* ---- Display: right under the presets and the graphics load (user, 2026-12-24) ---- */
    char dsum[64];
    snprintf(dsum, sizeof dsum, "%dx  %s", s.pc_scale, s.screen == SCREEN_FIT ? "Fit to screen" : s.screen == SCREEN_WIDE ? "16:9" : "4:3");
    if (section_row(0, "Display", dsum, "Window, screen shape, camera width and how sharp the game is drawn.")) {
#ifdef PIC_WINDOW
        sub("WINDOW");
        if (window_mode_rows(&s.fullscreen)) settings_apply();
#endif
        sub("SCREEN SHAPE");
        static const int modes[3] = {SCREEN_4_3, SCREEN_WIDE, SCREEN_FIT};
        static const char* const tips[3] = {
            "The original 4:3 picture with black bars at the sides.",
            "Always a 16:9 picture, drawn wider, not stretched, HUD at its edges. On an ultrawide monitor it has black "
            "bars at the sides, handy for recording 16:9 videos.",
            "The cameras see as wide as your screen (16:9, 21:9 ultrawide, 32:9), drawn wider, not stretched. "
            "The HUD moves to the edges."};
        for (int i = 0; i < 3; i++)
            if (radio(settings_screen_name(modes[i]), s.screen == modes[i], tips[i])) { s.screen = modes[i]; settings_apply(); }
        if (settings_wide_k_fixed() && !netplay_in_session()) note("The camera shape is fixed for this recording or replay.");
        sub("RESOLUTION");
        char fmt[48];
        snprintf(fmt, sizeof fmt, "%%dx  (%dx%d)", 640 * s.pc_scale, 528 * s.pc_scale);
        pslider("##pcscale", &s.pc_scale, PC_SCALE_MIN, PC_SCALE_MAX, fmt,
                "The size the game is drawn at, in times the GameCube's 640x528. 2x suits 1080p, 3x 1440p, 4x 4K. "
                "Cost: the biggest of all. With DLSS or FSR the game draws smaller and rebuilds this size.");
        sub("CAMERA WIDTH");
        pslider("##fov", &s.fov, FOV_MIN, FOV_MAX, "Field of view %d%%",
                "How much the cameras see; 100% is the game's own view. Cost: none.");
        pslider("##shoes_fov", &s.shoes_fov, FOV_MIN, FOV_MAX, "With Running Gear %d%%",
                "In a race with Running Gear the camera uses this width instead. 120% shows the runners best.");
    }

    /* ---- 2. quality: one level per group, as in other games' graphics menus ---- */
    heading("Quality");
    for (int g = 0; g < PG_GROUPS; g++) {
#ifndef _WIN32
        (void)0;
#endif
        int level = settings_pc_group_get(g), top = settings_pc_group_levels(g) - 1, show = level < 0 ? 0 : level;
        char id[24], fmt[80];
        snprintf(id, sizeof id, "##pg%d", g);
        snprintf(fmt, sizeof fmt, "%s: %s", settings_pc_group_name(g), level < 0 ? "Custom" : settings_pc_group_level_name(g, level));
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt(id, &show, 0, top, fmt, ImGuiSliderFlags_NoInput) && show != level) {
            settings_pc_group_set(g, show);
            can_undo = false;
        }
        help(settings_pc_group_tip(g));
        if (ImGui::IsItemDeactivatedAfterEdit()) settings_apply();
        if (g == PG_REFLECT) {  /* right under the level it belongs to (it sat in another section, and a level change switched it off) */
            int all = !s.neon_auto;
            if (check("    On day tracks too##neonall", &all,
                      "Wet streets, neon and rain on every track, in daylight too. Off: only on night tracks. "
                      "Your Reflections level stays as it is. Cost: low.")) {
                s.neon_auto = !all;
                if (all && settings_pc_group_get(PG_REFLECT) == 0) settings_pc_group_set(PG_REFLECT, 2);  /* nothing to show at Off */
                can_undo = false;
                settings_apply();
            }
        }
    }
    note("Left and right change a level.");
#ifdef _WIN32
    if ((s.rt_shadows || s.rt_ao || s.pc_volume) && render_pc_graphics_status() != 0 && !(render_pc_graphics_status() > 0 && (render_pc_graphics_status() & 2)))
        note("Ray tracing is not available here (graphics module missing, or a card without it): the ray-traced part of "
             "Shadows, Ambient occlusion and Volumetric light on High and Ultra is not drawn.");
#endif

    /* ---- 3. sections ---- */
    heading("More settings");
    static const bool kAllSliders = false;  /* see below: the single sliders behind the Quality levels */
    static const char* const taa_names[] = {"Off", "TAA", "Temporal upscale", "DLSS", "FSR 3.1"};
    char sum[64];

    snprintf(sum, sizeof sum, "%s", s.taa ? taa_names[s.taa < 5 ? s.taa : 0] : s.msaa > 1 ? "MSAA" : "Off");
    if (section_row(1, "Upscaling and sharpness", sum, "Smooth moving edges with TAA, FSR or DLSS, sharpen the picture, and keep 60 FPS by itself.")) {
        sub("SMOOTH EDGES WHILE MOVING");
        static const char* const taa_tips[] = {
            "No smoothing over time. Use MSAA below for clean edges instead.",
            "Smooths moving edges using the previous pictures. Can soften fine detail. Cost: low.",
            "Draws smaller and rebuilds the full size from previous pictures. Works on any graphics card. Cost: low.",
            "NVIDIA's AI smoothing for RTX cards: clean, steady edges at speed. Needs the Windows graphics module "
            "(falls back to Temporal upscale). Cost: medium.",
            "AMD FSR 3.1: sharp and steady, works on any modern card. Needs the Windows graphics module (falls back "
            "to Temporal upscale). Cost: low."};
        for (int i = 0; i < 5; i++) {
#ifndef _WIN32
            if (i >= 3) break;
#endif
            char l[40];
            snprintf(l, sizeof l, "%s##taa", taa_names[i]);
            if (radio(l, s.taa == i, taa_tips[i])) { s.taa = i; settings_apply(); }
        }
#ifdef _WIN32
        if (s.taa >= 3 && render_pc_graphics_status() < 0)
            note("The Windows graphics module is missing or did not start on this graphics card: Temporal upscale is used instead.");
#endif
        if (kAllSliders) {  /* MSAA: nearly invisible at 2x and above, and off under every upscaler */
        sub("CLASSIC EDGE SMOOTHING (MSAA)");
        if (s.taa >= 2 && s.pc_scale > 1) note("Off while an upscaler (Temporal upscale, DLSS or FSR) is on.");
        static const int samples[4] = {1, 2, 4, 8};
        static const char* const ms[4] = {"Off##msaa", "2x##msaa", "4x##msaa", "8x##msaa"};
        for (int i = 0; i < 4; i++)
            if (radio(ms[i], s.msaa == samples[i], i ? "Smooths jagged edges of 3D models. Cost: low (8x: medium)." : "No MSAA."))
                { s.msaa = samples[i]; settings_apply(); }
        }
        sub("SHARPNESS");
        pslider("##sharp", &s.sharpness, 0, 100, s.sharpness ? "Sharpen %d%%" : "Sharpen: off",
                "AMD FSR 1 sharpening of the final picture. 30% suits DLSS and FSR. Cost: low.");
        sub("DYNAMIC RESOLUTION");
        {
            int on = s.pc_adapt != 0;
            if (check("Keep 60 FPS by drawing smaller when needed##ad", &on,
                      "When the graphics card is overloaded for a while the game is drawn smaller and rebuilt to full size, "
                      "and goes back when there is room. Works with Temporal upscale, DLSS or FSR. Effects are never "
                      "switched off. The HUD stays sharp.")) {
                s.pc_adapt = on;
                if (on && s.taa < 2) s.taa = 2;  /* it needs an upscaler: the one that works on every card */
                settings_apply();
            }
            if (s.pc_adapt && s.taa < 2) note("Needs Temporal upscale, DLSS or FSR above: it does nothing with them off.");
        }
        ImGui::TextWrapped("%s", pc->gpu);
        ImGui::Text("%dx drawn   %dx shown   ~%d MiB", pc->scale, pc->output, pc->targets_mb);
        if (pc->samples && pc->level) ImGui::TextUnformatted("Now: drawn smaller to keep up");
    }

    int lit = !!s.remaster + !!s.auto_exposure + !!s.bloom + !!s.sun_rays + !!s.pc_scatter + !!s.sun_shadows +
              !!s.rt_shadows + !!s.pc_volume + !!s.ao + !!s.rt_ao + !!s.gi;
    snprintf(sum, sizeof sum, "%d of 11 on", lit);
    /* 2026-12-18 (user: remove settings that are redundant or do nothing visible): the single sliders behind the
     * Quality levels are no longer listed one by one; the levels set them. kAllSliders brings the old lists back. */
    if (kAllSliders && section_row(2, "Lighting and shadows", sum, "Modern light, glow, sun rays, shadows and light bouncing off walls.")) {
        sub("LIGHT");
        pslider("##remaster", &s.remaster, 0, 100, s.remaster ? "Remaster light %d%%" : "Remaster light: off",
                "Film-style light like modern remasters: bright parts glow, colours richer and slightly warmer. Cost: low.");
        pslider("##autoexp", &s.auto_exposure, 0, 100, s.auto_exposure ? "Auto exposure %d%%" : "Auto exposure: off",
                "Like your eyes adjusting: very bright moments do not turn white. Turns on Remaster light if needed. Cost: low.",
                &s.remaster, 50);
        pslider("##bloom", &s.bloom, 0, 100, s.bloom ? "Glow %d%%" : "Glow: off",
                "A soft glow around bright parts (lights, signs, boost). Strongest at night. Cost: low.");
        pslider("##sunrays", &s.sun_rays, 0, 100, s.sun_rays ? "Sun rays %d%%" : "Sun rays: off",
                "Beams of light around buildings when the sun is on screen or just past its edge. Cost: low.");
        pslider("##scatter", &s.pc_scatter, 0, 100, s.pc_scatter ? "Light scattering %d%%" : "Light scattering: off",
                "Glow and sun rays spread softly into the distance, like light in air. Turns on Glow if needed. Cost: low.",
                &s.bloom, 35);
        sub("SUN");
        static const char* const sp[4] = {"Sun: the game's own##sp", "Sun: low, ahead##sp", "Sun: low, to the side##sp", "Sun: low, behind##sp"};
        static const char* const sptip[4] = {
            "The game's sun, high overhead on most tracks: short shadows.",
            "A low evening sun in front of you: long shadows towards you and strong sun rays. Best with shadows on.",
            "A low sun from the right: long shadows across the track.",
            "A low sun behind you: racers lit from the camera side, shadows ahead."};
        for (int i = 0; i < 4; i++) if (radio(sp[i], s.sun_pos == i, sptip[i])) { s.sun_pos = i; settings_apply(); }
        sub("SHADOWS");
#ifdef _WIN32
        pslider("##rtshadow", &s.rt_shadows, 0, 100, s.rt_shadows ? "Ray-traced sun shadows %d%%" : "Ray-traced sun shadows: off",
                "Real shadows of buildings, rails and racers from the sun (hardware ray tracing: RTX / RX 6000 and newer). "
                "Replaces screen sun shadows. Cost: high.");
        pslider("##rtvolume", &s.pc_volume, 0, 100, s.pc_volume ? "Volumetric sunlight %d%%" : "Volumetric sunlight: off",
                "Visible sunbeams through gaps between buildings. Turns on Ray-traced sun shadows if needed. Cost: low on top of them.",
                &s.rt_shadows, 60);
#endif
        if (!s.rt_shadows)
            pslider("##sunshadows", &s.sun_shadows, 0, 100, s.sun_shadows ? "Sun shadows %d%%" : "Sun shadows: off",
                    "Shadows in the sun's direction from what is on screen (works on any card). Cost: medium.");
#ifdef _WIN32
        pslider("##rtao", &s.rt_ao, 0, 100, s.rt_ao ? "Ray-traced contact shading %d%%" : "Ray-traced contact shading: off",
                "Soft shadows where things meet, traced with hardware rays. Replaces screen contact shading. Cost: high.");
#endif
        if (!s.rt_ao)
            pslider("##ao", &s.ao, 0, 100, s.ao ? "Contact shading %d%%" : "Contact shading: off",
                    "Soft shadows under your racer, along rails and walls, in corners. Cost: low.");
        pslider("##gi", &s.gi, 0, 100, s.gi ? "Light bounce %d%%" : "Light bounce: off",
                "Light bounces off what is on screen: neon signs tint the walls, bright ground lights racers from below. Cost: medium.");
#ifdef _WIN32
        if (s.taa >= 3 || s.rt_shadows || s.rt_ao) {
            int st = render_pc_graphics_status();
            if (st < 0) warn("The Windows graphics module could not start: ray tracing, DLSS and FSR 3.1 are off.");
            else if (st == 1 && (s.rt_shadows || s.rt_ao)) warn("This graphics card has no ray tracing: ray-traced options do nothing.");
            else if (!st) note("The graphics module starts in a race.");
        }
#endif
    }

#ifdef _WIN32
    snprintf(sum, sizeof sum, "%s", s.pc_sky && (s.pc_day_clouds || s.pc_night_stars) ? "Custom skies" : "Original skies");
    if (kAllSliders && section_row(3, "Sky and weather", sum, "Custom skies, night city effects, wet streets and rain.")) {
        sub("SKIES");
        if (check("Metal City clouds", &s.pc_day_clouds, "A real daytime cloud sky on Metal City. Cost: none.")) {
            if (s.pc_day_clouds && !s.pc_sky) s.pc_sky = 100;
            settings_apply();
        }
        if (s.pc_day_clouds && check("Moving clouds", &s.pc_cloud_drift, "The clouds drift slowly during the race."))
            settings_apply();
        if (check("Night Chase stars", &s.pc_night_stars, "A real starry night sky on Night Chase. Cost: none.")) {
            if (s.pc_night_stars && !s.pc_sky) s.pc_sky = 100;
            settings_apply();
        }
        if (s.pc_night_stars) {
            if (check("Milky Way", &s.pc_galaxy, "On: the Milky Way. Off: a calmer starry sky.")) settings_apply();
            pslider("##nightsky", &s.pc_night_sky, 10, 100, "Night sky brightness %d%%", "Try 35% for a darker sky.");
        }
        if (s.pc_day_clouds || s.pc_night_stars)
            pslider("##citysky", &s.pc_sky, 1, 100, "Sky blend %d%%", "How much of the new sky replaces the game's own. Single view only.");
        sub("NIGHT AND WEATHER");
        {
            int all = !s.neon_auto;
            if (check("Extra details everywhere##neonall2", &all,
                      "Off: neon, wet streets and rain appear only on dark (night) tracks. On: on every track.")) {
                s.neon_auto = !all;
                settings_apply();
            }
        }
        pslider("##neon", &s.neon, 0, 100, s.neon ? "Neon night %d%%" : "Neon night: off",
                "City-at-night mood: signs and lights glow, teal shadows and warm highlights. Cost: low.");
        pslider("##wet", &s.wet, 0, 100, s.wet ? "Wet streets %d%%" : "Wet streets: off",
                "The road shines like after rain and reflects lights, signs and racers. Cost: low.");
        pslider("##rough", &s.pc_rough, 0, 100, s.pc_rough ? "Road roughness %d%%" : "Road roughness: off",
                "Softer, more natural road reflections. Turns on Wet streets if needed. Cost: low.", &s.wet, 50);
        pslider("##rain", &s.rain, 0, 100, s.rain ? "Rain %d%%" : "Rain: off",
                "Rain falling in front of the camera, lit by the lights behind it. Cost: low.");
        if (s.neon_auto && (s.neon || s.wet || s.rain)) note("These show on night tracks only (Extra details everywhere is off).");
    }
#endif

    snprintf(sum, sizeof sum, "%d of 5 on", !!s.speed_blur + !!s.far_blur + !!s.lens + !!s.haze + !!s.pc_clarity);
    if (kAllSliders && section_row(4, "Camera effects", sum, "Speed blur, distance haze, lens touches.")) {
        pslider("##speedblur", &s.speed_blur, 0, 100, s.speed_blur ? "Speed blur %d%%" : "Speed blur: off",
                "The edges of the picture streak past from 120 km/h and more while boosting. Your racer and the road "
                "ahead stay sharp. Cost: low.");
        pslider("##haze", &s.haze, 0, 100, s.haze ? "Distance haze %d%%" : "Distance haze: off",
                "Far-away parts of the track fade softly into the sky colour. Cost: none.");
        pslider("##clarity", &s.pc_clarity, 0, 100, s.pc_clarity ? "Distance clarity %d%%" : "Distance clarity: off",
                "Keeps far signs and buildings clear at speed (less speed and far blur in the distance). Cost: low.");
        pslider("##farblur", &s.far_blur, 0, 100, s.far_blur ? "Depth blur %d%%" : "Depth blur: off",
                "Blurs distant scenery like a camera lens. For pictures; off is best for racing. Cost: none.");
        pslider("##lens", &s.lens, 0, 100, s.lens ? "Lens %d%%" : "Lens: off",
                "Slightly darker corners, faint colour fringes at the edges, light film grain. Cost: low.");
    }

    snprintf(sum, sizeof sum, "%s", s.char_light == 2 ? "Modern" : s.char_light ? "Smooth" : "Original");
    if (kAllSliders && section_row(5, "Characters", sum, "How racers and boards are lit.")) {
        static const char* const cl[3] = {"Original##cl", "Smooth##cl", "Modern: shine and rim light##cl"};
        static const char* const cltip[3] = {
            "Lighting as on the GameCube.",
            "Lighting for every pixel: smoother shading on racers and boards. A small difference.",
            "Smooth lighting plus a sun shine and a light edge around racers, like modern Sonic games. Cost: low."};
        for (int i = 0; i < 3; i++) if (radio(cl[i], s.char_light == i, cltip[i])) { s.char_light = i; settings_apply(); }
        pslider("##city", &s.pc_lights, 0, 100, s.pc_lights ? "Nearby glow %d%%" : "Nearby glow: off",
                "Racers pick up the colour of lights and signs around them. Switches to Modern if needed. Cost: low.",
                &s.char_light, 2);
        pslider("##roadfx", &s.pc_effects, 0, 100, s.pc_effects ? "Speed trails and ripples %d%%" : "Speed trails and ripples: off",
                "Light trails at the sides as you gain speed; ripples on wet streets in the rain. Cost: low.");
    }

    snprintf(sum, sizeof sum, "%d of 3 on", !!s.far_blur + !!s.lens + !!s.rain);
    if (section_row(2, "Camera and weather", sum, "Depth of field, lens touches and rain. A matter of taste: presets leave them as you set them.")) {
        pslider("##farblur", &s.far_blur, 0, 100, s.far_blur ? "Depth of field %d%%" : "Depth of field: off",
                "The far distance goes softly out of focus, like a camera. Cost: low.");
        pslider("##lens", &s.lens, 0, 100, s.lens ? "Lens effects %d%%" : "Lens effects: off",
                "Slightly darker corners, faint colour fringes at the edges, light film grain. Cost: low.");
        pslider("##rain", &s.rain, 0, 100, s.rain ? "Rain %d%%" : "Rain: off",
                "Rain falling in front of the camera, lit by the lights behind it, where the sky is open. Cost: low.");
        if (s.rain && s.neon_auto)
            note("Rain falls on night tracks only. Turn on \"On day tracks too\" under Reflections (Quality) for rain everywhere.");
    }

#ifdef PIC_GRADE
    snprintf(sum, sizeof sum, "%s", s.grade_sat == 100 && s.grade_contrast == 100 && !s.grade_bright && !s.grade_warm ? "Original" : "Changed");
    if (section_row(6, "Colours", sum, "Brightness, contrast, colour strength and warmth.")) {
        struct G { const char* name; int b, c, sa, w; const char* tip; };
        static const G g[] = {{"Original##g", 0, 100, 100, 0, "The game's own colours."},
                              {"Vivid##g", 0, 118, 160, 0, "Much stronger colours and more contrast."},
                              {"Warm##g", 8, 110, 120, 45, "Sunnier, red-orange."},
                              {"Cool##g", 0, 112, 110, -45, "Crisper, blue."}};
        for (const G& p : g)
            if (radio(p.name, s.grade_bright == p.b && s.grade_contrast == p.c && s.grade_sat == p.sa && s.grade_warm == p.w, p.tip)) {
                s.grade_bright = p.b, s.grade_contrast = p.c, s.grade_sat = p.sa, s.grade_warm = p.w;
                settings_apply();
            }
        pslider("##gbright", &s.grade_bright, -50, 50, "Brightness %+d", "Lighter or darker 3D picture.");
        pslider("##gcontrast", &s.grade_contrast, 50, 150, "Contrast %d%%", "Difference between dark and light.");
        pslider("##gsat", &s.grade_sat, 0, 200, "Colour strength %d%%", "0% is black and white.");
        pslider("##gwarm", &s.grade_warm, -50, 50, "Warmth %+d", "Bluer (left) or redder (right).");
        if (pc->race) {
            char l[40];
            snprintf(l, sizeof l, "This track's brightness %%+d");
            pslider("##stage", &s.track_light[pc->track], -50, 50, l, "Extra brightness for the track you are racing on only.");
        }
    }
#endif

}
#endif

void tab_display() {
#ifdef PIC_SCALE_SLIDER
    tab_picture_pc();  /* PC: the revamped page above; the code below stays for consoles and phones */
    return;
#endif
    {   /* Graphics quality on consoles and phones (2026-12-18): the same idea as the PC presets, over the upgrades
         * these devices have: sharpening, richer colours, glow and modern light on the racers. The resolution and
         * edge smoothing below stay as chosen: they are what costs frames here. */
        struct Q { const char* name; int sharp, bloom, sat, contrast, light; const char* tip; };
        static const Q q[] = {
            {"Original", 0, 0, 100, 100, 0, "The game as it was. Nothing added."},
            {"Low", 30, 0, 108, 104, 0, "A sharper picture and slightly richer colours. No cost worth measuring."},
            {"Medium", 30, 40, 108, 104, 1, "Low plus a soft glow round lights and boosts, and softer light on the racers. Small cost."},
            {"High", 35, 50, 110, 106, 2, "The strongest glow and modern lighting on the racers. Try Medium if races slow down."},
        };
        Settings& g = g_settings;
        int at = -1;
        for (int i = 0; i < 4; i++)
            if (g.sharpness == q[i].sharp && g.bloom == q[i].bloom && g.grade_sat == q[i].sat && g.grade_contrast == q[i].contrast &&
                g.char_light == q[i].light && !g.grade_bright && !g.grade_warm) at = i;
        heading("Graphics quality");
        int show = at < 0 ? 0 : at;
        char fmt[48];
        snprintf(fmt, sizeof fmt, "Preset: %s", at < 0 ? "Custom" : q[at].name);
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt("##devq", &show, 0, 3, fmt, ImGuiSliderFlags_NoInput) && show != at) {
            g.sharpness = q[show].sharp; g.bloom = q[show].bloom; g.grade_sat = q[show].sat; g.grade_contrast = q[show].contrast;
            g.char_light = q[show].light; g.grade_bright = g.grade_warm = 0;
            at = show;
        }
        help(at < 0 ? "Your own mix of the options on the Look page. Move left or right to pick a preset." : q[at].tip);
        if (ImGui::IsItemDeactivatedAfterEdit()) settings_apply();
    }
#ifdef PIC_WINDOW
    /* first on the page (user, 2026-12-10) */
    heading("Window");
    if (window_mode_rows(&g_settings.fullscreen)) settings_apply();
#endif
    heading("Screen shape");
    static const int modes[3] = {SCREEN_4_3, SCREEN_WIDE, SCREEN_FIT};
    static const char* const tips[3] = {
        "The original 4:3 picture with black bars at the sides.",
        "Always a 16:9 picture, drawn wider, not stretched, with the HUD at its edges. On an ultrawide monitor it "
        "has black bars at the sides, handy for recording a 16:9 video.",
        "The cameras see as wide as your window or screen (from 4:3 up to 32:9: 16:9, 16:10, 21:9 ultrawide, 32:9), "
        "drawn wider, not stretched. The HUD moves to the edges of the screen."};
    for (int i = 0; i < 3; i++) {
        if (radio(settings_screen_name(modes[i]), g_settings.screen == modes[i], tips[i])) {
            g_settings.screen = modes[i];
            settings_apply();
        }
    }
    if (settings_wide_k_fixed() && !netplay_in_session())
        note("The camera shape is fixed for this recording or replay.");
    heading("Camera width (field of view)");
    ImGui::SetNextItemWidth(-90.0f);
    ImGui::SliderInt("##fov", &g_settings.fov, FOV_MIN, FOV_MAX, "%d%%");
    help("How much the cameras see; 100% is the game's own view. Higher shows more around you.");
    if (ImGui::IsItemDeactivatedAfterEdit()) settings_apply();
    ImGui::SameLine();
    if (ImGui::Button("Reset") && g_settings.fov != 100) {
        g_settings.fov = 100;
        settings_apply();
    }
#ifdef SR_PHONE
    heading("Sky");
    {   /* render_vk.c sky_draw: the local daytime panorama, as the PC's custom sky (2026-12-18) */
        int on = g_settings.pc_sky > 0 && g_settings.pc_day_clouds;
        if (check("Custom sky", &on, "A real daytime cloud sky on Metal City, Splash Canyon and SEGA Carnival, from the sky file "
                                     "that comes with the app. Costs a little more graphics work in those races.")) {
            g_settings.pc_sky = on ? 100 : 0;
            if (on) g_settings.pc_day_clouds = 1;
            settings_apply();
        }
        if (on && check("Moving clouds", &g_settings.pc_cloud_drift, "The clouds drift slowly during the race."))
            settings_apply();
    }
#endif
#ifdef PIC_RES_RADIO
    heading("Resolution");
#ifdef __SWITCH2__
    ImGui::BeginDisabled();
#endif
#if defined(__ANDROID__)
    static const int order[] = {RES_0_5X, RES_0_75X, RES_1X, RES_1_25X, RES_1_5X, RES_2X};  /* smallest first */
#else
    static const int order[] = {RES_1X, RES_1_25X, RES_1_5X, RES_2X};
#endif
    for (int i = 0; i < (int)(sizeof order / sizeof order[0]); i++) {
        const int r = order[i];
        static const char* const names[RES_MODES] = {"1x  (640x528)", "1.5x  (960x792)", "2x  (1280x1056)",
                                                     "1.25x  (800x660)", "0.75x  (480x396)", "0.5x  (320x264)"};
#if defined(SR_PS5)
        static const char* const tips[RES_MODES] = {
            "The GameCube's own resolution.", "Sharper.", "Sharp: the PS5 keeps full speed here.",
            "A little sharper than 1x.", "", ""};
#elif defined(__SWITCH__)
        static const char* const tips[RES_MODES] = {
            "The GameCube's own resolution: the fastest, best for playing without an overclock.",
            "Sharper; needs more from the graphics chip.",
            "Sharpest; needs an overclocked console in busy races.",
            "A little sharper than 1x; lighter than 1.5x in busy races.", "", ""};
#else
        static const char* const tips[RES_MODES] = {
            "The GameCube's own resolution: the fastest and easiest on the battery.",
            "Sharper; needs more from the graphics chip.",
            "Sharpest; needs a fast phone in busy races.",
            "A little sharper than 1x; lighter than 1.5x in busy races.",
            "Softer picture, faster: for phones that cannot hold the speed at 1x.",
            "The fastest and the softest: for the slowest phones."};
#endif
#ifdef SR_PS5
        if (radio(names[r], g_settings.resolution == r && !(r == RES_2X && g_settings.pc_scale >= 3), tips[r])) {
            g_settings.pc_scale = 2;  /* 3x / 4x below off */
#else
        if (radio(names[r], g_settings.resolution == r, tips[r])) {
#endif
            g_settings.resolution = r;
            settings_apply();
        }
    }
#ifdef SR_PS5
    for (int s = 3; s <= 4; s++) {  /* render_vk.c vk_scale: the PS5's EFB is allocated at 4x */
        char label[40];
        snprintf(label, sizeof label, "%dx  (%dx%d)", s, 640 * s, 528 * s);
        if (radio(label, g_settings.resolution == RES_2X && g_settings.pc_scale == s,
                  s == 3 ? "Very sharp: a good match for a 4K TV." : "The sharpest: four times the GameCube's picture each way.")) {
            g_settings.resolution = RES_2X;
            g_settings.pc_scale = s;
            settings_apply();
        }
    }
#endif
 #ifdef __SWITCH2__
    ImGui::EndDisabled();
    note("Switch 2 Alpha: live resolution changes are disabled. Fresh default: 2x. Close the game, edit resolution in settings.ini (0=1x, 2=2x), then restart. Existing saved choices are retained.");
#endif
    note("Higher resolutions make the picture sharper but can lower the frame rate in races.");
#if defined(__ANDROID__)
    {   /* render_vk.c safe_setup: the drawing paths some graphics drivers cannot take (#42, #56, #57) */
        heading("Drawing speed");
        static const char* const modes[3] = {"Automatic", "Safe (slowest)", "Choose by hand"};
        static const char* const mode_tips[3] = {
            "The game uses the fast ways to draw and checks by itself that this phone's graphics chip is fine with them.",
            "Everything fast is off. Use it if the game closes by itself in races.",
            "For testing: pick each fast way yourself. If the game closes, it goes back to Safe."};
        for (int m = 0; m < 3; m++)
            if (radio(modes[m], g_settings.vk_mode == m, mode_tips[m])) {
                g_settings.vk_mode = m;
                settings_apply();
            }
        if (g_settings.vk_mode == 2) {
            static const char* const names[5] = {"Two-colour blending", "Quick texture switching", "Fast shaders (biggest gain)",
                                                 "Saved shader file", "Shader warm-up at start"};
            for (int b = 2; b != 5; b = b == 4 ? 1 : b == 1 ? 0 : b == 0 ? 5 : b + 1) {
                int on = !(g_settings.vk_off & (1 << b));
                if (check(names[b], &on)) {
                    g_settings.vk_off = on ? g_settings.vk_off & ~(1 << b) : g_settings.vk_off | (1 << b);
                    settings_apply();
                }
            }
        }
        note("Changes here start working the next time you open the game.");
        note(render_vk_paths());
    }
#endif
#endif
#ifdef PIC_SCALE_SLIDER
    heading("PC picture presets");
    ImGui::PushID("pc_presets");
    static bool can_restore_picture;
    static const char* const preset_tips[] = {
        "Return to the custom settings you had before trying a preset.",
        "Original resolution and lighting. Keeps your screen shape and field of view.",
        "For weak graphics cards: drawn smaller and sharpened, only the nearly free upgrades.",
        "Full size with FSR or DLSS, modern lighting, bloom and night reflections.",
        "Medium plus sun shadows, ambient occlusion and bounced light.",
        "Ray-traced shadows and shading, sunbeams, every effect at its highest."
    };
    for (int i = PC_ORIGINAL; i < PC_PRESETS; ++i) {
        if ((i - 1) % 3) ImGui::SameLine();
        if (ImGui::Button(pc_preset_names[i])) {
            settings_pc_preset(i);
            can_restore_picture = true;
            settings_apply();
        }
        help(preset_tips[i]);
    }
    if (can_restore_picture) {
        if (ImGui::Button(settings_pc_comparing() ? "Show after" : "Show before")) {
            settings_pc_compare();
            settings_apply();
        }
        help("Switch between your original picture and your edited preset. The visible settings are saved.");
        ImGui::SameLine();
        if (ImGui::Button("Custom / Undo preset")) {
            settings_pc_preset(PC_CUSTOM);
            can_restore_picture = false;
            settings_apply();
        }
        help(preset_tips[0]);
    }
    ImGui::PopID();
    note("Presets update the picture and save immediately. Undo before quitting. Adjust individual controls for a custom look.");
    heading("Automatic quality");
    static const char* const adaptation[] = {"Fixed quality", "Adaptive shading", "Shading and resolution"};
    for (int i = 0; i < 3; ++i)
        if (radio(adaptation[i], g_settings.pc_adapt == i, i == 0 ? "Keep your selected picture settings." :
                i == 1 ? "Trim light bounce, contact shading and rays under sustained GPU load. Restore them when there is room." :
                "Also allow the 3x temporal upscalers to drop from 2x to 1x input. Keeps the HUD at 3x.")) {
            g_settings.pc_adapt = i;
            settings_apply();
        }
    note("Targets 60 FPS. Reduces shading first. Dynamic resolution needs 3x with Temporal upscale, DLSS or FSR 3.1.");
    const PcPictureInfo* pc = render_pc_picture_info();
    ImGui::TextWrapped("%s", pc->gpu);
    ImGui::Text("%dx input   %dx output   ~%d MiB main buffers", pc->scale, pc->output, pc->targets_mb);
    help("Estimate for active colour, depth, MSAA, velocity and temporal buffers. Excludes textures, driver and other working memory.");
    if (pc->samples) {
        static const char* const current[] = {"Full", "Light bounce and ray AO off", "Reduced shading", "Lower input resolution"};
        ImGui::TextWrapped("Recent GPU time %.1f ms   %s", pc->gpu_ms, current[pc->level]);
        ImGui::Text("Suggested preset for this load   %s", pc_preset_names[pc->recommendation]);
    } else note("Race with the menu closed for a few seconds to measure GPU time and get a suggestion.");
    note("Biggest costs include higher resolution, hardware contact shading and light bounce. Colour grading is inexpensive.");
    heading("Resolution");
    {
        char fmt[48];
        snprintf(fmt, sizeof fmt, "%%dx  (%dx%d)", 640 * g_settings.pc_scale, 528 * g_settings.pc_scale);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##pcscale", &g_settings.pc_scale, PC_SCALE_MIN, PC_SCALE_MAX, fmt);
        help("The size the game is drawn at, in times the GameCube's 640x528. 2x was the only choice before. "
             "Higher is sharper and needs a stronger graphics card; 3x suits 1440p, 4x suits 4K (the most).");
        if (ImGui::IsItemDeactivatedAfterEdit()) settings_apply();
    }
#endif
#ifdef PIC_MSAA
    heading("Smooth edges (anti-aliasing)");
    if (g_settings.taa >= 2 && g_settings.pc_scale > 1)
        note("Temporal upscaling replaces MSAA during races. Switch to TAA or Off to compare MSAA.");
    for (int i = 0; i < 4; i++) {
        static const int samples[4] = {1, 2, 4, 8};
        static const char* const names[4] = {"Off", "2x MSAA", "4x MSAA", "8x MSAA"};
        if (radio(names[i], g_settings.msaa == samples[i],
                  i ? "Smooths jagged edges of 3D models; more samples are smoother and cost more."
                    : "No smoothing (the game's own look).")) {
            g_settings.msaa = samples[i];
            settings_apply();
        }
    }
#endif
    /* bloom and colour grading (post-processing): the 3D picture only, the HUD stays as drawn */
    auto slider = [](const char* id, int* v, int lo, int hi, const char* fmt, const char* tip) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt(id, v, lo, hi, fmt);
        help(tip);
        if (ImGui::IsItemDeactivatedAfterEdit()) settings_apply();
    };
    (void)slider;
#ifdef PIC_FSR
    heading("Sharpen (AMD FSR 1)");
    slider("##sharp", &g_settings.sharpness, 0, 100, g_settings.sharpness ? "%d%%" : "Off",
           "Sharpens the final picture (FSR 1 RCAS). When the screen is bigger than the resolution above, FSR also "
           "does the upscaling (EASU) instead of a plain stretch. Up to 50% is AMD's own range; above 50% adds extra, "
           "stronger sharpening. Off = the picture as before.");
#endif
#ifdef PIC_TEXFILTER
    heading("Temporal anti-aliasing");
    if (radio("Off##taa", !g_settings.taa, "Show each picture on its own.")) {
        g_settings.taa = 0;
        settings_apply();
    }
    if (radio("TAA##taa", g_settings.taa == 1, "Smooth moving edges using previous race pictures. Can soften fine detail.")) {
        g_settings.taa = 1;
        settings_apply();
    }
    if (radio("Temporal upscale##taa", g_settings.taa == 2,
              "Draw the race at a lower resolution and reconstruct up to the selected scale. At 1x uses TAA. Replaces MSAA above 1x.")) {
        g_settings.taa = 2;
        settings_apply();
    }
#ifdef _WIN32
    if (radio("NVIDIA DLSS##taa", g_settings.taa == 3,
              "Needs an RTX GPU and the optional Windows graphics module. Falls back to temporal scaling if unavailable.")) {
        g_settings.taa = 3;
        settings_apply();
    }
    if (radio("AMD FSR 3.1##taa", g_settings.taa == 4,
              "Needs the optional Windows Vulkan graphics module. Falls back to temporal scaling if unavailable.")) {
        g_settings.taa = 4;
        settings_apply();
    }
    heading("Hardware ray tracing");
    slider("##rtshadow", &g_settings.rt_shadows, 0, 100, g_settings.rt_shadows ? "Sun shadows %d%%" : "Sun shadows off",
           "Cast shadows from 3D race geometry. Needs the Windows graphics module and Vulkan ray queries.");
    slider("##rtvolume", &g_settings.pc_volume, 0, 100, "Volumetric sunlight %d%%",
           "Sample sunlight through race geometry. Requires hardware Sun shadows and the updated Windows module. Adaptive shading can pause this effect.");
    if (g_settings.pc_volume && !g_settings.rt_shadows) note("Turn on hardware Sun shadows for volumetric sunlight.");
    slider("##rtao", &g_settings.rt_ao, 0, 100, g_settings.rt_ao ? "Contact shading %d%%" : "Contact shading off",
           "Trace six short rays per sample and soften contact shadows using nearby surfaces at the same depth.");
    if (g_settings.taa >= 3 || g_settings.rt_shadows || g_settings.rt_ao) {
        int status = render_pc_graphics_status();
        if (status < 0) ImGui::TextWrapped("Vulkan unavailable. Using OpenGL without hardware rays.");
        else if (status == 1 && (g_settings.rt_shadows || g_settings.rt_ao))
            ImGui::TextWrapped("This GPU does not support Vulkan ray queries.");
        else if (!status) ImGui::TextWrapped("The graphics module starts in a race.");
    }
#endif
    heading("Distant textures");
    {
        struct Mode { const char* name; int v; const char* tip; };
        static const Mode modes[] = {
            {"Original##aniso", 0, "Textures filtered as on the GameCube: far track surfaces shimmer while you move."},
            {"Sharp (8x)##aniso", 8, "Far textures stay steady and sharp, even at steep angles (mipmaps + 8x anisotropic filtering)."},
            {"Sharpest (16x)##aniso", 16, "The same at 16x: the sharpest road and walls far ahead. Costs very little."},
        };
        for (const Mode& md : modes)
            if (radio(md.name, g_settings.aniso == md.v, md.tip)) {
                g_settings.aniso = md.v;
                settings_apply();
            }
    }
#endif
#ifdef PIC_AO
    heading("Ray-traced light bounce");
    slider("##gi", &g_settings.gi, 0, 100, g_settings.gi ? "%d%%" : "Off",
           "Light bounces off what is on screen onto nearby surfaces: neon signs tint the walls, bright ground lights "
           "the racers from below. Uses only objects visible on screen.");
    heading("Contact shading (screen space)");
#ifdef _WIN32
    if (g_settings.rt_ao && render_pc_graphics_status() == 3)
        note("Hardware contact shading is selected. For better speed, leave this slider off.");
#endif
    slider("##ao", &g_settings.ao, 0, 100, g_settings.ao ? "%d%%" : "Off",
           "Soft shadows where things meet: under your racer, along rails and walls, in corners. Makes the 3D look less "
           "flat. The HUD is not shaded.");
#endif
#ifdef PIC_AO
    heading("Speed blur");
    slider("##speedblur", &g_settings.speed_blur, 0, 100, g_settings.speed_blur ? "%d%%" : "Off",
           "The edges of the picture streak past when you go fast (from 120 km/h) and more while boosting. Your racer, "
           "the road ahead and the HUD stay sharp. Off in split screen.");
#endif
#ifdef PIC_AO
    heading("Remaster look");
    slider("##remaster", &g_settings.remaster, 0, 100, g_settings.remaster ? "Light %d%%" : "Light: off",
           "Film-style light like modern remasters: bright parts glow, colours are richer and slightly warmer.");
    note("Auto exposure needs Light above zero.");
    slider("##autoexp", &g_settings.auto_exposure, 0, 100, g_settings.auto_exposure ? "Auto exposure %d%%" : "Auto exposure: off",
           "Like your eyes adjusting: very bright moments (sun, turbulence, white flashes) are brought down so they do not "
           "turn white; dark places stay dark. Works together with the light above.");
    slider("##haze", &g_settings.haze, 0, 100, g_settings.haze ? "Distance haze %d%%" : "Distance haze: off",
           "Far-away parts of the track fade softly into the colour of the sky, so the world feels bigger.");
    slider("##farblur", &g_settings.far_blur, 0, 100, g_settings.far_blur ? "Far blur %d%%" : "Far blur: off",
           "Softens distant scenery most at the edges. Set to Off to keep distant signs sharp.");
#ifdef PIC_SCALE_SLIDER
    slider("##scatter", &g_settings.pc_scatter, 0, 100, "Light scattering %d%%",
           "Spread bloom into the distance and shade sun rays by depth. Use with Bloom or Sun rays.");
    slider("##rough", &g_settings.pc_rough, 0, 100, "Road roughness %d%%",
           "Soften reflected lights along the road. Requires Wet streets.");
    slider("##clarity", &g_settings.pc_clarity, 0, 100, "Distance clarity %d%%",
           "Keep distant signs and buildings clearer at speed. Reduces far and speed blur in the distance.");
#ifdef _WIN32
    if (check("Metal City clouds", &g_settings.pc_day_clouds, "Use the local daytime panorama on Metal City.")) {
        if (g_settings.pc_day_clouds && !g_settings.pc_sky) g_settings.pc_sky = 100;
        settings_apply();
    }
    if (g_settings.pc_day_clouds && check("Cloud drift", &g_settings.pc_cloud_drift,
            "Slowly rotate the Metal City panorama during the race. The default sky stays still."))
        settings_apply();
    if (check("Night Chase stars", &g_settings.pc_night_stars, "Use the selected night panorama on Night Chase.")) {
        if (g_settings.pc_night_stars && !g_settings.pc_sky) g_settings.pc_sky = 100;
        settings_apply();
    }
    if (g_settings.pc_day_clouds || g_settings.pc_night_stars)
        slider("##citysky", &g_settings.pc_sky, 1, 100, "City skies %d%%",
               "Blend the enabled panoramas into the game. Requires local sky files and a single view.");
    if (g_settings.pc_night_stars) {
        if (check("Milky Way", &g_settings.pc_galaxy, "Use Rogland Clear Night. Turn off to use Qwantani Night."))
            settings_apply();
        slider("##nightsky", &g_settings.pc_night_sky, 10, 100, "Night sky brightness %d%%",
               "Night Chase only. Try 35% for a darker sky.");
    }
#endif
#endif
    if (g_settings.neon_auto)
        note("Wet streets, Neon night and Rain only appear on dark tracks. Turn on Extra details everywhere to see them on every track.");
    slider("##wet", &g_settings.wet, 0, 100, g_settings.wet ? "Wet streets %d%%" : "Wet streets: off",
           "The road shines like after rain: lights, signs and racers reflect in it (what is on screen).");
    slider("##neon", &g_settings.neon, 0, 100, g_settings.neon ? "Neon night %d%%" : "Neon night: off",
           "City-at-night mood: coloured signs and lights glow, the haze takes their colour, teal shadows and warm "
           "highlights. Best on night tracks.");
    {
        int all = !g_settings.neon_auto;
        if (check("Extra details everywhere##neonall", &all,
                  "Apply neon, wet streets and rain everywhere. When off, the game uses the stage lighting to detect night tracks.")) {
            g_settings.neon_auto = !all;
            settings_apply();
        }
    }
    slider("##rain", &g_settings.rain, 0, 100, g_settings.rain ? "Rain %d%%" : "Rain: off",
           "Rain falling in front of the camera, lit by the lights behind it. Pairs well with wet streets.");
    slider("##lens", &g_settings.lens, 0, 100, g_settings.lens ? "Lens %d%%" : "Lens: off",
           "Camera touches: slightly darker corners, faint colour fringes at the edges, a light film grain.");
    heading("Sun position");
    {
        struct Pos { const char* name; int v; const char* tip; };
        static const Pos pos[] = {
            {"Original##sunpos", 0, "The game's own sun (high overhead on most tracks)."},
            {"Low, ahead##sunpos", 1, "A low evening sun in front of you: long shadows towards you, strong sun rays."},
            {"Low, to the side##sunpos", 2, "A low sun from the right: long shadows across the track."},
            {"Low, behind##sunpos", 3, "A low sun behind you: racers lit from the back camera side, shadows ahead."},
        };
        for (const Pos& ps : pos)
            if (radio(ps.name, g_settings.sun_pos == ps.v, ps.tip)) {
                g_settings.sun_pos = ps.v;
                settings_apply();
            }
        note("Lights the racers, boards and objects that the game lights live; light painted into the track stays.");
    }
    heading("Sun shadows (screen space)");
#ifdef _WIN32
    if (g_settings.rt_shadows && render_pc_graphics_status() == 3)
        note("Hardware shadows are selected. For better speed, leave this slider off.");
#endif
    slider("##sunshadows", &g_settings.sun_shadows, 0, 100, g_settings.sun_shadows ? "%d%%" : "Off",
           "Shadows cast in the sun's direction by what is on screen: your racer onto the track, rails, signs, bridges.");
    heading("Sun rays");
    slider("##sunrays", &g_settings.sun_rays, 0, 100, g_settings.sun_rays ? "%d%%" : "Off",
           "Beams of light from the sun around buildings and objects, when the sun is on screen or just past its edge.");
#endif
#ifdef PIC_BLOOM
    heading("Glow (bloom)");
    slider("##bloom", &g_settings.bloom, 0, 100, g_settings.bloom ? "%d%%" : "Off",
           "A soft glow around bright parts of the picture (sky, lights, boost). The HUD does not glow.");
#endif
#ifdef PIC_GRADE
    heading("Colours");
    {
        struct Preset { const char* name; int bright, contrast, sat, warm; const char* tip; };
        static const Preset presets[] = {
            /* the user found the first set barely noticeable (2026-11-07): about twice as strong */
            {"Original", 0, 100, 100, 0, "The game's own colours."},
            {"Vivid", 0, 118, 160, 0, "Much stronger colours and more contrast."},
            {"Warm", 8, 110, 120, 45, "Sunnier, red-orange."},
            {"Cool", 0, 112, 110, -45, "Crisper, blue."},
        };
        ImGui::PushID("grade");  /* "Original" is also a Character lighting choice: separate IDs */
        for (int i = 0; i < 4; i++) {
            const Preset& p = presets[i];
            int on = g_settings.grade_bright == p.bright && g_settings.grade_contrast == p.contrast &&
                     g_settings.grade_sat == p.sat && g_settings.grade_warm == p.warm;
                if (radio(p.name, on, p.tip)) {
                g_settings.grade_bright = p.bright, g_settings.grade_contrast = p.contrast;
                g_settings.grade_sat = p.sat, g_settings.grade_warm = p.warm;
                settings_apply();
            }
        }
        ImGui::PopID();
    }
    slider("##gbright", &g_settings.grade_bright, -50, 50, "Brightness %+d", "Lighter or darker 3D picture.");
    slider("##gcontrast", &g_settings.grade_contrast, 50, 150, "Contrast %d%%", "Difference between dark and light.");
    slider("##gsat", &g_settings.grade_sat, 0, 200, "Saturation %d%%", "Colour strength; 0% is black and white.");
    slider("##gwarm", &g_settings.grade_warm, -50, 50, "Warmth %+d", "Bluer (left) or redder (right).");
#endif
#ifdef PIC_CHARLIGHT
    heading("Character lighting");
#ifdef PIC_SCALE_SLIDER
    slider("##roadfx", &g_settings.pc_effects, 0, 100, "Speed trails and ripples %d%%",
           "Light trails at the sides as you gain speed. Rain adds ripples to wet streets.");
    slider("##city", &g_settings.pc_lights, 0, 100, "Nearby glow %d%%",
           "Tint lit racers and boards with nearby screen lights. Use Modern lighting and Bloom or Neon night.");
    if (render_pc_picture_info()->race) {
        int stage = render_pc_picture_info()->track;
        ImGui::Text("Track %02X lighting", stage);
        slider("##stage", &g_settings.track_light[stage], -50, 50, "Track exposure %+d",
               "Extra brightness for this course only. Zero uses your normal colour grade.");
    }
#endif
    if (radio("Original##light", !g_settings.char_light, "Lighting worked out at the corners of each triangle, as on the GameCube.")) {
        g_settings.char_light = 0;
        settings_apply();
    }
    if (radio("Smooth (per pixel)##light", g_settings.char_light == 1,
              "Lighting worked out for every pixel: smoother shading on characters and boards. Close to the original "
              "on most models, so the difference is small.")) {
        g_settings.char_light = 1;
        settings_apply();
    }
    if (radio("Modern (shine and rim light)##light", g_settings.char_light == 2,
              "Smooth lighting plus a soft shine from the sun and a light edge around racers and boards, like modern "
              "Sonic games. Only things the game lights itself; the tracks stay as drawn.")) {
        g_settings.char_light = 2;
        settings_apply();
    }
#endif
}

#if defined(__APPLE__) && !defined(SR_IOS)
#define SR_MAC 1  /* macOS: the phones' frame rate choices (Auto / 30 / 60), no in-between pictures */
#endif
#if !defined(__SWITCH__) && !defined(SR_PHONE) && !defined(SR_MAC)
/* PC: frame rate presets. 30 = the game's 30 fps mode, 60 = the game's own pacing, the others draw in-between
 * pictures (render_gl.c; the game itself always runs 60 steps a second) */
static void pc_frame_rate() {
    int cur = g_settings.framerate == FR_30 ? 30 : g_settings.pc_fps == 0 ? 60 : g_settings.pc_fps;
    for (int i = 0; settings_pc_fps_presets[i]; i++) {
        int v = settings_pc_fps_presets[i];
        char label[32];
        if (v == PC_FPS_UNLIMITED) snprintf(label, sizeof label, "Unlimited");
        else snprintf(label, sizeof label, "%d fps", v);
        const char* tip = v == 30   ? "Sonic Riders' own 30 fps mode, at full speed."
                          : v == 60 ? "The game's own frame rate, as on the GameCube."
                          : v == PC_FPS_UNLIMITED
                              ? "As many pictures as the PC can draw, without vsync (the picture may tear)."
                              : "The game still runs at 60 steps a second; the PC draws extra pictures in between "
                                "for smoother motion. Vsync is used when the display runs at this rate.";
        if (netplay_in_session() && (v == 30 || v == 45))
            tip = "Limit the pictures displayed on this PC. The race stays on the shared simulation clock.";
        if (radio(label, cur == v, tip)) {
            if (v == 30) {
                g_settings.framerate = FR_30;
                g_settings.pc_fps = 0;
            } else {
                if (g_settings.framerate == FR_30) g_settings.framerate = FR_AUTO;
                g_settings.pc_fps = v == 60 ? 0 : v;
            }
            settings_apply();
        }
    }
    static int custom_fps = 90;
    static int last_limit;
    if (cur != last_limit && cur > 60) custom_fps = cur;
    last_limit = cur;
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SliderInt("##pc_limit", &custom_fps, 61, 360, "Custom limit   %d fps");
    help("Choose a picture limit above 60. Does not speed up the game clock.");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        g_settings.pc_fps = custom_fps;
        if (g_settings.framerate == FR_30) g_settings.framerate = FR_AUTO;
        settings_apply();
    }
#ifdef _WIN32
    heading("Windows display");
    const PcPictureInfo* display = render_pc_picture_info();
    if (check("HDR output", &g_settings.pc_hdr,
              "Expand bright colours into scRGB on a Windows HDR screen. Requires the optional display module."))
        settings_apply();
    if (g_settings.pc_hdr) {
        if (display->display & 1) ImGui::Text("HDR active   Peak %d nits", display->peak);
        else note("SDR active. Check Windows HDR and the display module.");
        if (!g_settings.pc_white) g_settings.pc_white = 160;
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##white", &g_settings.pc_white, 80, 350, "Paper white %d nits");
        if (ImGui::IsItemDeactivatedAfterEdit()) settings_apply();
        help("Brightness of neutral white in HDR.");
    }
    if (check("NVIDIA Reflex (experimental)", &g_settings.pc_reflex,
              "Driver low latency pacing before host input. Needs NVIDIA and the optional Windows display module."))
        settings_apply();
    if (g_settings.pc_reflex) note((display->display & 2) ? "NVIDIA driver pacing active." :
                                   "Driver pacing unavailable. Check the GPU and display module.");
#endif
    heading("Display timing");
    static const char* const modes[] = {"Automatic sync", "VSync on", "VSync off / driver VRR"};
    for (int i = 0; i < 3; ++i)
        if (radio(modes[i], g_settings.pc_sync == i, i == 0 ? "Use VSync at the game rate or when the display matches the selected limit." :
              i == 1 ? "Match swaps to the display. A slower display can limit the picture rate." :
              "For a variable refresh display enabled in your driver. Set the cap below its maximum refresh. May tear without VRR.")) {
            g_settings.pc_sync = i;
            settings_apply();
        }
    if (check("Short GPU queue", &g_settings.pc_low_queue,
              "Wait briefly for the previous picture before submitting more GPU work. Can reduce latency at a cost to FPS."))
        settings_apply();
    note("Above 60 fps the PC draws extra pictures between the game's own; a display that refreshes at least that "
         "fast shows them. The game's speed and timing do not change. If the counter stays below the choice, lower the "
         "resolution or anti-aliasing (Picture).");
}
#endif

void tab_performance() {
    /* first on the page (user, 2026-12-10) */
    if (check("Online chat box", &g_settings.chat_box,
              "In online rooms, the chat stays on the left edge of the screen: how to open it and the last messages. It is see-through, and solid for five seconds when "
              "somebody writes. Off: only a new message shows, for seven seconds.")) settings_apply();
    if (check("FPS counter", &g_settings.show_fps, "Shows the frames drawn per second in the top left corner."))
        settings_apply();
    heading("Frame rate");
#if !defined(__SWITCH__) && !defined(SR_PHONE) && !defined(SR_MAC)
    pc_frame_rate();
#else
    static const char* const tips[FR_MODES] = {
        "60 fps while the console keeps up. In scenes too busy for that it switches to a steady 30 fps at full "
        "speed, and back to 60 once the scene allows it.",
        "60 fps while the console keeps up; when it cannot, frames are left out instead, so races keep their real speed.",
        "Sonic Riders' own 30 fps mode: a steady 30 fps at full speed. The smoothest choice on a console that is not overclocked."};
    const int order[FR_MODES] = {FR_AUTO, FR_30, FR_60};
    for (int k = 0; k < FR_MODES; k++) {
        int m = order[k];
        if (radio(settings_framerate_name(m), g_settings.framerate == m, tips[m])) {
            g_settings.framerate = m;
#ifdef __SWITCH2__
            if (m == FR_30) g_settings.pc_fps = 0;
#endif
            settings_apply();
        }
    }
    note("All three keep the game at its real speed. If Auto looks uneven, 60 fps or 30 fps is steadier.");
#ifdef __SWITCH2__
    heading("Smoother pictures");
    {
        static const int rates[] = {60, 90, 120};
        int cur = g_settings.pc_fps == 0 ? 60 : g_settings.pc_fps;
        for (int i = 0; i < 3; i++) {
            char label[24];
            snprintf(label, sizeof label, rates[i] == 60 ? "60 fps (game)" : "%d fps", rates[i]);
            if (radio(label, cur == rates[i],
                      rates[i] == 60 ? "The game's own frame rate. The default."
                                     : "The game still runs at 60 steps a second; the console draws extra pictures in "
                                       "between for smoother motion. Best on a 120 Hz screen.")) {
                g_settings.pc_fps = rates[i] == 60 ? 0 : rates[i];
                if (rates[i] != 60 && g_settings.framerate == FR_30) g_settings.framerate = FR_AUTO;
                settings_apply();
            }
        }
        note("90 and 120 fps add in-between pictures; the game's speed and timing do not change. Not used in the 30 fps mode.");
    }
#if 0  /* the old Unlimited switch (removed 2026-11-20) */
    heading("Personal rendering option");
    int unlimited = g_settings.pc_fps == PC_FPS_UNLIMITED;
    if (check("Unlimited rendering (experimental)", &unlimited,
              "Removes the software render cap using in-between pictures. Game timing remains unchanged. Display refresh, presentation mode and GPU speed can still limit output.")) {
        g_settings.pc_fps = unlimited ? PC_FPS_UNLIMITED : 0;
        if (unlimited) g_settings.framerate = FR_AUTO;
        settings_apply();
    }
    note("Off keeps the normal game frame rate (default 60). This personal feature is unvalidated on hardware; immediate presentation may tear.");
#endif  /* old Unlimited switch */
#endif
#endif
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    heading("Handheld graphics");
    if (check("Nintendo's 384 MHz graphics setting in handheld", &g_settings.handheld_gpu,
              "One of the clock settings Nintendo offers its own games (the system's default is 307 MHz). "
              "Not an overclock; docked play is not changed."))
        settings_apply();
#endif
}

void tab_controls() {
#ifdef __SWITCH__
    heading("Controllers");
    int pads = 0;
    for (int c = 0; c < 4; c++) pads += c == 0 || input_connected(c);
    ImGui::Text("Connected: %d", pads);
    if (ImGui::Button("Set up controllers")) {
        close_menu();
        g_pads_request = 1;
    }
    help("The system's controller screen: pair or split Joy-Cons and change the player order.");
    heading("Buttons");
    note("A B X Y = A B X Y,  + = START,  ZL / ZR = L / R,  R = Z,  sticks = control stick and C-stick, "
         "D-pad = D-pad. A single Joy-Con held sideways works as a small controller.");
#elif defined(SR_PS5)
    heading("Controllers");
    note("A DualSense is player 1. Each signed-in user's controller is the next player (2 to 4): the console pairs "
         "controllers with users, so sign in a user on each extra controller.");
    heading("Buttons");
    note("Cross Circle Square Triangle = A B X Y,  Options = START,  left stick = control stick,  right stick = "
         "C-stick,  L2 / R2 = L / R (pressed fully they click, as on a GameCube),  R1 = Z,  D-pad = D-pad. "
         "Click the touch pad to open or close this menu; L1 / R1 switch its tabs.");
#elif defined(SR_PHONE)
    heading("Touch buttons");
    {
        static const char* const names[] = {"Standard", "Simple", "Left-handed", "My own"};
        static const char* const tips[] = {
            "Every button of the GameCube controller.",
            "Only five big buttons: jump, boost, drift, tornado and START.",
            "The standard layout mirrored: the stick on the right, the buttons on the left.",
            "The layout you made with Move the buttons, or a pasted one."};
        static const char* result;
        int preset, size, see, big, own;
        touch_layout_get(&preset, &size, &see, &big, &own);
        for (int i = 0; i < 4; i++) {
            if (i == TOUCH_OWN && !own) continue;
            if (radio(names[i], preset == i, tips[i])) { touch_layout_set(i, size, see); touch_layout_save(); }
        }
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt("##touchsize", &size, 50, 150, "Size: %d%%", ImGuiSliderFlags_AlwaysClamp)) touch_layout_set(-1, size, see);
        help("How big all touch buttons and the stick are.");
        if (ImGui::IsItemDeactivatedAfterEdit()) touch_layout_save();
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt("##touchsee", &see, 20, 150, "Visibility: %d%%", ImGuiSliderFlags_AlwaysClamp)) touch_layout_set(-1, size, see);
        help("How clearly the buttons show over the game: lower is more see-through.");
        if (ImGui::IsItemDeactivatedAfterEdit()) touch_layout_save();
        if (base_row("Move the buttons", ">", kDim, "Drag every button to where your thumbs want it, make single ones bigger or smaller, hide the ones you don't use.", 0, 16.0f)) {
            g_touch_edit = true;
            touch_edit_begin();
        }
        if (base_row("Copy my layout", "", kDim, "Copies your layout as a short code. Paste it in a chat, and others can use your layout.", 0, 16.0f)) {
            char code[300];
            touch_layout_code(code, sizeof code);
            result = SDL_SetClipboardText(code) == 0 ? "Copied. Paste it in any chat to share it." : "Could not copy.";
        }
        if (base_row("Paste a layout", "", kDim, "First copy someone's layout code (it starts with RRPAD1), then tap here.", 0, 16.0f)) {
            char* text = SDL_GetClipboardText();
            result = touch_layout_use_code(text) ? "Layout added." : "No complete layout code was copied. Copy the whole code, then try again.";
            SDL_free(text);
        }
        if (base_row("Back to standard", "", kDim, "The standard layout, size and visibility.", 0, 16.0f)) {
            touch_layout_set(TOUCH_STANDARD, 100, 100);
            touch_layout_save();
            result = "Standard layout.";
        }
        static const char* shown;
        static uint64_t since;
        if (result) { shown = result; since = platform_now_ns(); result = nullptr; }
        if (shown && platform_now_ns() - since < 8000000000ull) ImGui::TextColored(kAccent, "%s", shown);
        note(big ? "This layout is for this big screen. On a folding phone, the outer screen keeps its own."
                 : "On a folding phone, the big inner screen keeps its own layout.");
        note("Hold A to charge a jump. Slide your thumb between buttons without lifting it.");
    }
    heading("Controllers");
    note("Any Bluetooth or USB controller works (Xbox, PlayStation, Switch Pro and others): it is player 1, more "
         "controllers are players 2 to 4. Using one hides the touch controls; touch the screen to bring them back.");
    note("A B X Y = A B X Y,  Start = START,  left stick = control stick,  right stick = C-stick,  "
         "triggers = L / R (pressed fully they click, as on a GameCube),  right shoulder = Z,  D-pad = D-pad. "
         "Hold Back (View / Select / Share) or press the phone's Back to open this menu.");
#else
    /* each GameCube port (player) has its own device and its own keys and buttons (input_sdl.c; saved at once in
     * saves/controls.ini) */
    static int s_port;
    char label[96], value[96];
    heading("Player");
    for (int p = 0; p < 4; p++) {
        snprintf(label, sizeof label, "Player %d", p + 1);
        if (radio(label, s_port == p, "Pick the player whose device, keys and buttons you want to see or change below."))
            s_port = p;
    }
    snprintf(label, sizeof label, "Player %d plays with", s_port + 1);
    heading(label);
    const int dev = input_port_device(s_port);
    for (int d = 0; d < 7; d++) {
        const char* tip = nullptr;
        if (d == 0) {
            snprintf(label, sizeof label, "Automatic");
            tip = "Player 1: the keyboard and the first controller. Players 2 to 4: the next controllers. "
                  "A keyboard or controller you give to another player by name is left out.";
        } else if (d == 1) {
            snprintf(label, sizeof label, "Keyboard");
            tip = "Only the keyboard, with this player's own keys (below). Two players can share one keyboard: "
                  "give each of them Keyboard and different keys.";
        } else if (d == 6) {
            snprintf(label, sizeof label, "Nothing");
            tip = "This player has no keyboard and no controller.";
        } else {
            const char* name = input_controller_name(d - 2);
            snprintf(label, sizeof label, "Controller %d (%s)", d - 1, name ? name : "not connected");
            tip = "Controllers are numbered in the order they were connected.";
        }
        if (radio(label, dev == d, tip)) input_port_set_device(s_port, d);
    }
    if (input_ports_automatic_only())
        note("Online play and recordings always use Automatic. Your choices come back in offline play.");
    int w_port = -1, w_row = -1, w_pad = -1;
    const bool waiting = input_remap_waiting(&w_port, &w_row, &w_pad) != 0;
    const char *gc, *key, *pad;
    snprintf(label, sizeof label, "Player %d: keyboard keys", s_port + 1);
    heading(label);
    note("Pick a row, then press the new key. Esc = keep the old one, Delete = no key.");
    for (int i = 0; input_map_row_port(s_port, i, &gc, &key, &pad); i++) {
        snprintf(label, sizeof label, "%s##key%d", gc, i);
        const bool mine = waiting && w_port == s_port && w_row == i && !w_pad;
        snprintf(value, sizeof value, "%s", mine ? "press a key..." : key[0] == '-' && !key[1] ? "no key" : key);
        if (base_row(label, value, mine ? kAccent : kDim, nullptr, 0, 14.0f) && !waiting) input_remap_begin(s_port, i, 0);
    }
    snprintf(label, sizeof label, "Player %d: controller buttons", s_port + 1);
    heading(label);
    note("Pick a row, then press the new button on any controller. Esc = keep the old one, Delete = no button. "
         "The sticks stay the sticks.");
    for (int i = 0; i < 12 && input_map_row_port(s_port, i, &gc, &key, &pad); i++) {
        snprintf(label, sizeof label, "%s##pad%d", gc, i);
        const bool mine = waiting && w_port == s_port && w_row == i && w_pad;
        snprintf(value, sizeof value, "%s", mine ? "press a button..." : pad[0] == '-' && !pad[1] ? "no button" : pad);
        if (base_row(label, value, mine ? kAccent : kDim, nullptr, 0, 14.0f) && !waiting) input_remap_begin(s_port, i, 1);
    }
    snprintf(label, sizeof label, "Reset player %d's keys and buttons", s_port + 1);
    if (base_row(label, "", kDim, "Back to the keys and buttons this player started with.", 0, 22.0f) && !waiting)
        input_controls_reset(s_port);
    note("F1 held = this menu (Q / E switch its tabs), F11 = fullscreen. On a controller, hold Back (View) to open "
         "this menu. This menu itself always uses player 1's keys.");
    heading("Background");
    if (check("Controllers work in the background", &g_settings.pad_background,
              "Controllers keep playing while another window has focus (a second screen, a chat window). "
              "Turn off to ignore them then."))
        settings_apply();
#endif
}

/* Limit Break's parts (super_tuning.h), under the Limit Break switch: each can be turned off on its own */
static void limit_break_parts() {
    ImGui::Indent();
    ImGui::BeginDisabled(!g_settings.super_classic);
    if (check("Higher speeds", &g_settings.lb_speed,
              "Limit Break's speeds: up to 240 km/h, boost up to 330 km/h. Levels 4 and 5 come at 200 and 300 rings "
              "instead of 120 and 180. Off: the balanced speeds."))
        settings_apply();
    if (check("Held boost", &g_settings.lb_hold,
              "Keep B (or X) held and the boost goes on, climbing to 350 km/h. Needs Hold to boost. Off: no held "
              "boost with the Chaos Emerald."))
        settings_apply();
    if (check("More ring rewards", &g_settings.lb_rings,
              "Rings also come back from grinding, flying, smashed objects and spin turns, and tricks pay more. "
              "Needs Ring Replenish. Off: the balanced rewards."))
        settings_apply();
    if (check("Cheaper boost", &g_settings.lb_cost,
              "A boost costs about 18 rings, as in the original game. Off: 25 rings (40 with the 25-ring boost off)."))
        settings_apply();
    ImGui::EndDisabled();
    ImGui::Unindent();
}

/* one line for the room's rules: the Chaos Emerald's start rings and boost cost, and Limit Break's parts when some are off */
static void emerald_rules_line(char* line, size_t n) {
    unsigned o = settings_super_opts();
    int len = snprintf(line, n, "Chaos Emerald: starts with %s rings, a boost costs %s", settings_emerald_start_60() ? "60" : "30",
                       settings_limit_break(SUPER_OPT_LB_COST) ? "about 18 rings" :
                       settings_emerald_boost_25() ? "25 rings" : "40 rings");
    if (len < 0 || (size_t)len >= n || !settings_super_classic() || (o & SUPER_OPT_LB_ALL) == SUPER_OPT_LB_ALL) return;
    snprintf(line + len, n - (size_t)len, "  -  Limit Break parts: speeds %s, held boost %s, ring rewards %s, cheaper boost %s",
             o & SUPER_OPT_LB_SPEED ? "on" : "off", o & SUPER_OPT_LB_HOLD ? "on" : "off",
             o & SUPER_OPT_LB_RINGS ? "on" : "off", o & SUPER_OPT_LB_COST ? "on" : "off");
}

void tab_gameplay() {
    const bool online = netplay_in_session() != 0;
    if (online) {
        heading("This room's rules (set by the host)");
        char line[200];
        snprintf(line, sizeof line, "Riders Rebuilt %s  -  Hold to boost %s  -  Turbulence with Y %s  -  Ring Replenish %s  -  Super Sonic: %s  -  Flight %s",
                 settings_ring_cap() == 999 ? "on" : "off", settings_boost_hold() ? "on" : "off", settings_turb_button() ? "on" : "off",
                 settings_ring_replenish() ? "on" : "off", settings_super_classic() ? "Limit Break" : "balanced",
                 settings_super_flight() ? "on" : "off");
        note(line);
        snprintf(line, sizeof line, "Computer racers: %s", settings_cpu_level() == 3 ? "Unfair" : settings_cpu_level() == 2 ? "Expert" : settings_cpu_level() == 1 ? "Hard" : "Original");
        note(line);
        emerald_rules_line(line, sizeof line);
        note(line);
        heading("Your own helper");
        ImGui::BeginDisabled(settings_ring_cap() == 100);
        if (check("Auto spin", &g_settings.auto_spin, "Spins the stick for you in the spin sections. Only your own racer.")) settings_apply();
        ImGui::EndDisabled();
        return;
    }
    heading("Super Sonic and Super Shadow");
    if (check("Unlock the Chaos Emerald (Super Sonic, Super Shadow)", &g_settings.chaos_emerald,
              "On: the Chaos Emerald is in the gear list at once (no Shop). Pick it for Sonic to ride as Super Sonic, "
              "or for Shadow to ride as Super Shadow. Off: earn it in the game as usual. Nothing else is unlocked."))
        settings_apply();

    heading("Rules");
    if (check("Riders Rebuilt rules", &g_settings.ring_cap_999,
              "On: the new rules. A hit takes 100 rings instead of all, dash panels and Speed Shoes add speed, a jump "
              "charge keeps your speed for 0.45 seconds, and the options below. Off: the original game's rules."))
        settings_apply();
    ImGui::BeginDisabled(!g_settings.ring_cap_999);
    if (check("Computer racers use items", &g_settings.items_cpu,
              "On: in Party Race (and in Story Mode or World Grand Prix with Items on) the computer racers pick up items from the "
              "capsules and use them too. Off: only players get items."))
        settings_apply();
    if (check("Fair 100-ring capsules", &g_settings.fair_capsules,
              "On: the gold 100-ring capsule comes back almost at once, so the racer behind the leader gets it too, and "
              "each racer can take one once per lap. Off: it comes back after 25 seconds. Online, the host's choice "
              "counts for the room."))
        settings_apply();
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!g_settings.ring_cap_999);
    if (check("Hold up to 999 rings", &g_settings.rings_999,
              "On: a racer holds up to 999 rings. Off: 100 at most, like the original games; the other Riders "
              "Rebuilt rules stay. Online, rooms always use 999."))
        settings_apply();
    ImGui::BeginDisabled(!g_settings.rings_999);
    if (check("Gear levels 4 and 5", &g_settings.levels_45,
              "On: Lv. 4 at 140 rings and Lv. 5 at 200 rings, faster than Lv. 3. Off: Lv. 3 is the highest, like "
              "the original games. Needs 999 rings. Online, rooms always have them."))
        settings_apply();
    ImGui::EndDisabled();
    if (check("Hold to boost", &g_settings.boost_hold,
              "Keep B (or X) held after boosting and the boost goes on, taking air, until you let go or run out. "
              "A quick tap is still the normal boost. Online, the host's choice is used."))
        settings_apply();
    if (check("Auto spin", &g_settings.auto_spin,
              "In the automatic trails that ask you to spin the stick, it is spun for you at a fast player's pace. "
              "Only your own racers, never the CPUs."))
        settings_apply();
    ImGui::EndDisabled();
    if (!g_settings.ring_cap_999) note("The four options above need the Riders Rebuilt rules.");
    if (check("No wrong-way respawn", &g_settings.ww_no_fall,
              "On (default): riding the wrong way never sends you back onto the track, so you keep your rings and "
              "level, and there is no turn-around sign or warning sound. Off: after about 5 seconds the wrong way "
              "you are put back on the track and lose your rings, as in the original. Offline races only."))
        settings_apply();
    if (check("Turbulence with Y", &g_settings.turb_button,
              "On: you are no longer pulled into another racer's turbulence. A Y button shows while you "
              "could ride it; press Y to go in. Off (default): you go in by yourself, as in the original. Computer racers "
              "always go in by themselves. Online, the host's choice is used."))
        settings_apply();
    if (check("One-tap grind", &g_settings.one_tap_grind,
              "Off (default): press A to jump and A again in the air, as in the original. On: the jump is enough. A racer "
              "who can grind lands on the rail and holds on, as in Zero Gravity. After a ramp, still press A once in "
              "the air. Computer racers are not changed. Online, each player has their own choice."))
        settings_apply();
    if (check("Choose story character", &g_settings.story_choose,
              "Story Mode asks for your character and Extreme Gear before the story starts, and you race the story "
              "with them. Up to four players can join there: split screen, and any of you can win the race. "
              "The story scenes stay as they are. Off (default): the story's own racer. Offline only."))
        settings_apply();
    if (check("Prize rings", &g_settings.prize_rings,
              "After a race you get rings for the Shop by your place: 1st 200, 2nd 140, 3rd 100, 4th 60, 5th to "
              "8th 20. Not in Time Attack. Offline only."))
        settings_apply();

    heading("Chaos Emerald (Super Sonic, Super Shadow)");
    ImGui::BeginDisabled(!g_settings.ring_cap_999);
    if (check("Ring Replenish", &g_settings.ring_replenish,
              "With the Chaos Emerald, rings are your air. On: you also gain rings from tricks, rails, smashed "
              "objects and air boxes. Online, the host's choice is used."))
        settings_apply();
    if (check("25-ring boost", &g_settings.emerald_boost_25,
              "On (default): a boost costs 25 rings. Off: 40 rings, as before. Online, the host's choice is used."))
        settings_apply();
    if (check("Start with 60 rings", &g_settings.emerald_start_60,
              "On (default): a race starts with 60 rings. Off: 50 rings offline and 30 online, as before. Online, "
              "the host's choice is used."))
        settings_apply();
    if (check("Limit Break", &g_settings.super_classic,
              "Off: balanced, fair in races (boost 270 to 300 km/h). On: the overpowered version, much faster, for "
              "fun; pick its parts below. Online, the host's choices are used."))
        settings_apply();
    limit_break_parts();
    if (check("Flight", &g_settings.super_flight,
              "Super Sonic and Super Shadow fly off the board, except on rails, in tricks and in spin sections. "
              "Online, the host's choice is used."))
        settings_apply();
    ImGui::EndDisabled();
}

/* Infinite air / Infinite rings (cheats.c; the user, 2026-12-12): offline only, off by default */
void cheat_air_rings() {
    if (check("Infinite air", &g_settings.inf_air,
              "Off by default. Your air tank stays full: boost, attack and run as much as you like. With the Chaos "
              "Emerald you never drop below 100 rings. Offline races only."))
        settings_apply();
    if (check("Infinite rings", &g_settings.inf_rings,
              "Off by default. Your rings stay at the most you can hold (999 with \"999 rings\" on, else 100), so you "
              "reach the top gear level at once. Offline races only."))
        settings_apply();
}

/* Cheats (the user, 2026-11-20: their own tab). Each is off by default and never used in online races,
 * recordings or replays. */
/* a volume: a slider for mouse and touch; with a controller or the keyboard, left / right change it at once in
 * steps of 5 while the cursor is on it (as Ultrahand's track bars) */
static bool volume(const char* label, int* v, const char* tip) {
    int before = *v;
    ImGui::TextUnformatted(label);
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("100%").x);
    char pct[8];
    snprintf(pct, sizeof pct, "%d%%", *v);
    ImGui::TextColored(kAccentAudio, "%s", pct);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SliderInt("##v", v, 0, 100, "", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
    if (ImGui::IsItemFocused() && !ImGui::IsItemActive()) {
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true)) *v -= 5;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) || ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) *v += 5;
    }
    ImGui::PopID();
    help(tip);
    if (*v < 0) *v = 0;
    if (*v > 100) *v = 100;
    ImGui::Dummy(ImVec2(0, 4.0f));
    return *v != before;
}

void tab_audio() {
    bool changed = false;
    changed |= volume("Master", &g_settings.vol_master, "Everything at once. Left / right change a volume by 5.");
    changed |= volume("Music", &g_settings.vol_music, "The stage and menu music, and the music of the movies.");
    changed |= volume("Sound effects", &g_settings.vol_effects, "Gear, rings, tricks, attacks, menu sounds.");
    changed |= volume("Voices", &g_settings.vol_voices, "The characters' and the announcer's lines.");
    if (changed) settings_apply();
    ImGui::Spacing();
    note("These volumes are for this device only. In online races every player keeps their own.");
}

/* Running Shoes (user, 2026-12-14: every character's Running Shoes in one place, one switch for all of them).
 * The characters come from the table in running_shoes.c. */
void tab_running_shoes() {
    heading("Everyone's Running Gear");
    if (check("Running Gear", &g_settings.running_shoes,
              "On: every character below can pick their Running Gear at Player Entry, next to the Extreme Gear. Off: nobody "
              "has it. Used from the next start of the game. Online rooms always have it."))
        settings_apply();
    if ((g_settings.running_shoes != 0) != (rs_enabled() != 0))
        note(g_settings.running_shoes ? "Restart the game to turn it on." : "Restart the game to turn it off.");
    heading("Characters");
    for (int row = 0; row < rs_count(); ++row) {
        static int found[16][2], looked;
        char path[512];
        if (!looked && row < 16) {
            found[row][0] = rs_path(row, "shoes.glb", path, sizeof path) != nullptr;
            found[row][1] = rs_path(row, "skate.rrskate", path, sizeof path) != nullptr;
        }
        if (row == rs_count() - 1) looked = 1;
        const int* f = found[row < 16 ? row : 15];
        ImGui::BulletText("%s  -  %s", rs_row(row)->gear_name,
                          f[0] && f[1] ? "model and animations found" : f[0] ? "model found, animations missing"
                          : f[1] ? "animations found, model missing" : "model and animations missing");
    }
    note("The files are in the running-shoes folder of the game, one folder per character. A mod can bring its "
         "own in the same layout.");
    heading("How it plays");
    if (check("Auto Accelerate", &g_settings.shoes_auto_accel,
              "On: the racer runs at full pace by himself, like any other gear, and you only steer; L or R brakes. "
              "Off: push the stick up to run, further up is faster, and pull back to brake. Offline races."))
        settings_apply();
    {
        int custom_drift = !g_settings.shoes_plain_drift;
        if (check("Sonic's drift animation", &custom_drift,
                  "On: Sonic shows his own drift pose while L or R is held. Off: he keeps running through the "
                  "drift. Only the picture changes.")) {
            g_settings.shoes_plain_drift = !custom_drift;
            settings_apply();
        }
    }
    heading("Camera width");
    ImGui::SetNextItemWidth(-90.0f);
    ImGui::SliderInt("##shoes_fov", &g_settings.shoes_fov, FOV_MIN, FOV_MAX, "%d%%");
    help("In a race with Running Gear the camera uses this width instead. 120% shows the runners best.");
    if (ImGui::IsItemDeactivatedAfterEdit()) settings_apply();
    ImGui::SameLine();
    if (ImGui::Button("Reset##shoes_fov") && g_settings.shoes_fov != 120) {
        g_settings.shoes_fov = 120;
        settings_apply();
    }
}

void tab_cheats() {
    heading("Cheats (offline only)");
    cheat_air_rings();
    if (check("Keep gear level", &g_settings.keep_level,
              "On: a gear level you reached stays for the rest of the race, even after you lose rings. Off: you "
              "drop a level when your rings fall under it. Offline races only."))
        settings_apply();
    if (check("No ring decrease (Chaos Emerald)", &g_settings.no_ring_drain,
              "Off by default. While using the Chaos Emerald offline, boosting, hits, falls and the steady drain "
              "cost nothing. Ring pickups still count."))
        settings_apply();
    note("Cheats are never used in online races.");
}

/* one on/off row per mod of a kind (mods_kind: sorted by what the mod folder holds); returns how many */
static int mod_rows(int kind, const char* tip) {
    int shown = 0;
    for (int i = 0; i < mods_count(); i++) {
        if (mods_kind(i) != kind) continue;
        int on = mods_enabled(i) != 0;
        char label[160];
        snprintf(label, sizeof label, "%s##mod%d", mods_title(i), i);
        if (check(label, &on, tip)) {
            mods_set_enabled(i, on);
            g_mods_changed = true;
        }
        shown++;
    }
    return shown;
}

/* Mods by kind (user, 2026-12-12: one long list of texture packs, songs and gear was a jumble). Music packs are on
 * the Music page. Every kind keeps its heading, so players see where a new mod would show up. */
void tab_mods() {
    static const struct { int kind; const char* title; const char* empty; const char* tip; } kKinds[] = {
        {MOD_KIND_TEXTURES, "Textures", "No texture packs. HD packs made for Dolphin work: add one in the launcher's Mods page, or put it in the mods folder.",
         "A texture pack: new pictures for the game's textures. When two packs change the same texture, the one lower in the launcher's list wins."},
        {MOD_KIND_GEAR, "Characters and gear", "No character or gear mods.",
         "Changes characters, Extreme Gear models or gear stats."},
        {MOD_KIND_STAGES, "Stages", "No stage mods.", "Changes the stages."},
        {MOD_KIND_OTHER, nullptr, nullptr, "Other changes: game data, codes or files."},
    };
    for (const auto& k : kKinds) {
        bool any = false;
        for (int i = 0; i < mods_count() && !any; i++) any = mods_kind(i) == k.kind;
        if (!k.title && !any) continue;  /* "Other" only when there is one */
        heading(k.title ? k.title : "Other");
        if (!mod_rows(k.kind, k.tip)) note(k.empty);
    }
    ImGui::Spacing();
    if (g_mods_changed) warn("Restart the game to apply the changes.");
    else note("Turned on or off here, a mod changes the next time the game starts. Song packs are on the Music page.");
}

/* the Music page's song packs: mods holding songs (My Music and any others) */
static void music_packs() {
    bool any = false;
    for (int i = 0; i < mods_count() && !any; i++) any = mods_kind(i) == MOD_KIND_MUSIC;
    if (!any) return;
    heading("Song packs");
    mod_rows(MOD_KIND_MUSIC, "A pack of songs. Off: its songs do not play. Applies the next time the game starts.");
    if (g_mods_changed) warn("Restart the game to apply the changes.");
}

void tab_about() {
    heading("Riders Rebuilt");
    ImGui::Text("Version: %s", g_build_version);
#ifdef _WIN32
    if (const char* unpacked = update_unbuilt()) {
        char line[160];
        snprintf(line, sizeof line, "%.*s is unpacked in this folder but not installed yet.", (int)strcspn(unpacked, " "), unpacked);
        warn(line);
        help("Quit the game, open SonicRidersLauncher.exe and press FINISH UPDATE (or run Install Sonic Riders (PC).bat). "
             "Your saves and settings stay.");
    }
    if (const char* latest = update_available()) {
        char line[96];
        snprintf(line, sizeof line, "Update available: %s", latest);
        warn(line);
        if (const char* notes = update_notes()) {  /* what's new, scrollable */
            ImGui::BeginChild("##notes", ImVec2(0, 170), ImGuiChildFlags_Borders);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(notes);
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
        }
        if (ImGui::Button("Open the download page")) SDL_OpenURL(UPDATE_PAGE);
        help("Opens the newest release on GitHub in your browser. The launcher's Update page downloads and installs it for you.");
    }
    if (getenv("RECOMPLAUNCHER")) {  /* RecompLauncher installs the updates (no check, no banner) */
        ImGui::TextUnformatted("RecompLauncher keeps this up to date.");
    } else {
        if (::check("Check for updates at start-up", &g_settings.update_check,
                    "Asks GitHub once at start-up whether a newer version exists and says so at the top of the "
                    "screen. Only the version number is downloaded."))
            settings_apply();
        if (g_settings.update_check &&
            ::check("Install updates by themselves", &g_settings.auto_update,
                    "A new version is downloaded and installed when you start the game, or after you close it. Never during a race. "
                    "Your saves, settings and mods stay."))
            settings_apply();
    }
#endif
#ifdef SR_IOS
    {
        /* one app ID per player: net.srnative.sonicriders.<10-character team ID> (the Mac's builds and Sideloadly's
         * default settings); older installs (no suffix, .t<hash>) renew into a second, empty app with Sideloadly's
         * default, so say how to move (tools/ios_run.py install moves them, docs/notes/ios.md) */
        const char* id = ios_bundle_id();
        const char* base = "net.srnative.sonicriders.";
        size_t n = strlen(base), len = strlen(id);
        bool standard = len == n + 10 && strncmp(id, base, n) == 0;
        for (size_t i = n; standard && i < len; i++)
            standard = (id[i] >= 'A' && id[i] <= 'Z') || (id[i] >= '0' && id[i] <= '9');
        ImGui::Text("App ID: %s", id);
        help("The ID iOS knows this app by. Renewing every 7 days must reach the same ID, or the device gets a "
             "second, empty Sonic Riders.");
        if (!standard)
            warn("Older app ID. To move to the standard one (saves and disc image come along): connect this device "
                 "to your Mac, open the Sonic Riders launcher, Install. Until then, renew with Sideloadly's Advanced "
                 "Options > \"Use automatic bundle ID\" unticked.");
    }
#endif
    note("A fan-made native port built from your own disc. Not affiliated with SEGA or Nintendo.");
    heading("Community");
    ImGui::TextUnformatted("Discord: discord.gg/nUuvcCXcRj");
#ifdef _WIN32
    ImGui::SameLine();
    if (ImGui::Button("Open Discord")) SDL_OpenURL(DISCORD_PAGE);
#endif
    help("The official Riders Rebuilt server: find races, get help and follow updates.");
}

/* its own page (user, 2026-12-10): everything for telling us about a problem */
void tab_report() {
    note("Something wrong? Save a report here, then send it on our Discord or attach it to an issue on GitHub.");
    heading("Bug report");
    if (ImGui::Button("Save screenshot")) {
        close_menu();
        g_shot_request = 1;
    }
    help("Saves the next picture next to the game's log, for bug reports.");
#ifdef HAVE_BUG_REPORT
    note("While playing, press F9 the moment something looks or runs wrong: the game saves that picture and "
         "notes the moment in its log. Then save a bug report here: it takes everything along.");
#endif
#ifdef HAVE_BUG_REPORT
    static char report[64];
    static int report_failed;
    if (ImGui::Button("Save a bug report")) {
        report_failed = platform_bug_report(report, sizeof report) != 0;
        if (!report_failed) platform_open_game_folder();
    }
    help("Puts the game's log, the setup log, your settings and system information into one .zip in the game's "
         "folder and opens that folder. Attach the .zip (and screenshots) to your report on GitHub. It holds "
         "folder names from your PC (in the logs): look through it first if that matters to you.");
    if (report_failed) note("Could not write the bug report in the game's folder.");
    else if (report[0]) {
        char line[160];
        snprintf(line, sizeof line, "Saved %s in the game's folder (the folder is open now).", report);
        note(line);
    }
#endif
    heading("FPS drops");
    if (::check("Save a report when the frame rate drops", &g_settings.drop_reports,
              "In races: when the game slows down or stutters, the last 5 seconds are saved to a small text file "
              "(at most one every 30 seconds). Nothing is sent anywhere unless you share it."))
        settings_apply();
    const char* drop = drop_report_last();
    if (drop[0]) {
#ifndef __SWITCH__
        if (ImGui::Button("Share the last FPS drop report")) platform_share_drop_report(drop);
#endif
#ifdef __ANDROID__
        help("Opens Android's share menu: send it on Discord or attach it on GitHub. A copy is also in "
             "Download/SonicRiders.");
#elif defined(__SWITCH__)
        help("Copy the file from the SD card (the path is below) and send it on Discord or attach it on GitHub.");
#else
        help("Opens the folder with the reports. Send the newest one on Discord or attach it on GitHub.");
#endif
        char line[200];
        snprintf(line, sizeof line, "%d saved this session. Newest: %s", drop_report_count(), drop);
        if (!drop_report_count()) snprintf(line, sizeof line, "Newest (from an earlier game): %s", drop);
        note(line);
    } else if (g_settings.drop_reports) {
        note("No FPS drop saved this session yet.");
    }
}

/* Up / Down wrap (the user, 2026-11-20): Up on the tab row jumps to the Close / Quit row with the page scrolled to its
 * bottom; Down on the Close / Quit row jumps to the tab row with the page scrolled to its top. ImGui's own wrapping
 * picked whatever page item was on screen and left the page where it was. */
enum { WRAP_NONE, WRAP_BOTTOM, WRAP_TOP };
static int g_wrap;

/* Time Attack leaderboards (time_trial.c, run_upload.c, docs/notes/leaderboards.md). */
extern "C" {
int run_upload_supported(void);
void run_upload_link(void);
void run_upload_unlink(void);
int run_upload_status(char* linked, size_t nl, char* code, size_t nc, char* msg, size_t nm, int* waiting);
const char* run_upload_page(void);
int time_trial_on(void);
const char* time_trial_last(void);
}

void tab_leaderboards() {
    heading("Time Attack leaderboards");
    ImGui::TextWrapped("Upload your Time Attack times (three laps, one player) to the leaderboards on the Riders "
                       "Rebuilt website.");
#if !defined(__SWITCH__) && !defined(__ANDROID__) && !defined(SR_IOS) && !defined(SR_PS5)
    if (ImGui::Button("Open the Leaderboards page")) SDL_OpenURL(run_upload_page());
#else
    ImGui::TextUnformatted("teclilla18.github.io/sonic-riders-recomp/leaderboards.html");
#endif
    if (!run_upload_supported()) {
        note("Uploading works on PC (Windows and Linux) in this version. Phones and consoles come in a later update.");
        return;
    }
    ImGui::Spacing();
    if (check("Upload my Time Attack runs", &g_settings.upload_runs,
              "Off by default. Uploads use the same fixed timing as online races (the game runs at 60 steps a "
              "second; frame rate options above 60 stay off). Starts the next time the game opens."))
        settings_apply();
    if (g_settings.upload_runs && !time_trial_on()) warn("Restart the game to start uploading runs.");
    if (!g_settings.upload_runs && time_trial_on()) warn("Uploads stop when the game restarts.");
    char user[64], code[16], msg[200];
    int waiting = 0;
    bool linked = run_upload_status(user, sizeof user, code, sizeof code, msg, sizeof msg, &waiting) != 0;
    heading("Your account");
    if (linked) {
        ImGui::Text("Linked to %s.", user);
        if (ImGui::Button("Unlink this game")) run_upload_unlink();
    } else if (code[0]) {
        ImGui::TextUnformatted("Your code:");
        ImGui::SetWindowFontScale(2.0f);
        ImGui::TextUnformatted(code);
        ImGui::SetWindowFontScale(1.0f);
        ImGui::TextWrapped("Sign in on the website's Leaderboards page and type this code there.");
    } else {
        ImGui::TextWrapped("Link this game to your Riders Rebuilt website account (sign in with Discord there).");
        if (ImGui::Button("Link this game")) run_upload_link();
    }
    if (msg[0]) ImGui::TextWrapped("%s", msg);
    if (time_trial_last()[0]) ImGui::TextWrapped("Last run: %s", time_trial_last());
    if (waiting) ImGui::Text("%d run%s waiting to upload.", waiting, waiting == 1 ? "" : "s");
    note("Runs with gameplay mods or cheats are not counted. On the website you choose whether others see your times.");
}

/* an RGBA picture scaled with an area filter to the size it is drawn at (the overlay rasterizer samples the nearest texel) */
static ImTextureData* scaled_texture(const unsigned char* src, int w, int h, int tw, int th) {
    ImTextureData* tex = IM_NEW(ImTextureData)();
    tex->Create(ImTextureFormat_RGBA32, tw, th);
    unsigned char* dst = (unsigned char*)tex->Pixels;
    for (int y = 0; y < th; y++) {
        const int y0 = y * h / th, y1 = (y + 1) * h / th > y0 ? (y + 1) * h / th : y0 + 1;
        for (int x = 0; x < tw; x++) {
            const int x0 = x * w / tw, x1 = (x + 1) * w / tw > x0 ? (x + 1) * w / tw : x0 + 1;
            double r = 0, g = 0, b = 0, a = 0;  /* premultiplied while averaging: no dark fringes */
            for (int sy = y0; sy < y1; sy++)
                for (int sx = x0; sx < x1; sx++) {
                    const unsigned char* p = src + ((size_t)sy * w + sx) * 4;
                    const double pa = p[3];
                    r += p[0] * pa; g += p[1] * pa; b += p[2] * pa; a += pa;
                }
            unsigned char* d = dst + ((size_t)y * tw + x) * 4;
            const double cnt = (double)(x1 - x0) * (y1 - y0);
            d[0] = a > 0 ? (unsigned char)(r / a + 0.5) : 0;
            d[1] = a > 0 ? (unsigned char)(g / a + 0.5) : 0;
            d[2] = a > 0 ? (unsigned char)(b / a + 0.5) : 0;
            d[3] = (unsigned char)(a / cnt + 0.5);
        }
    }
    tex->SetTexID((ImTextureID)(uintptr_t)tex);
    tex->SetStatus(ImTextureStatus_OK);
    return tex;
}
/* an achievement's own picture at `size` units, in greys while locked; NULL when it has none (achievements.c) */
static ImTextureData* badge_texture(int number, bool locked, int size) {
    struct Entry { int number, size; bool locked; ImTextureData* tex; };
    static std::vector<Entry> made;
    for (const Entry& e : made) if (e.number == number && e.size == size && e.locked == locked) return e.tex;
    const unsigned char* px = ach_picture(number);
    if (!px) return nullptr;
    std::vector<unsigned char> grey;
    if (locked) {
        grey.assign(px, px + ACH_PIC * ACH_PIC * 4);
        for (size_t i = 0; i < grey.size(); i += 4)
            grey[i] = grey[i + 1] = grey[i + 2] = (unsigned char)((grey[i] * 54 + grey[i + 1] * 183 + grey[i + 2] * 19) * 5 >> 11);  /* 62 % as bright */
        px = grey.data();
    }
    made.push_back({number, size, locked, scaled_texture(px, ACH_PIC, ACH_PIC, size * OVERLAY_DENSITY, size * OVERLAY_DENSITY)});
    return made.back().tex;
}

static ImFont* g_ach_bold;
/* an achievement's badge: its picture, or a ring with its number while it has none; grey while locked */
static void own_badge(ImDrawList* dl, ImVec2 at, float size, int number, bool locked) {
    if (ImTextureData* tex = badge_texture(number, locked, (int)size)) {
        dl->AddImage(ImTextureRef((ImTextureID)(uintptr_t)tex), at, ImVec2(at.x + size, at.y + size));
        return;
    }
    /* a ring with its number */
    const ImU32 ring = locked ? IM_COL32(92, 104, 122, 255) : IM_COL32(255, 190, 24, 255);
    const ImU32 shine = locked ? IM_COL32(140, 152, 170, 255) : IM_COL32(255, 238, 150, 255);
    const ImVec2 c(at.x + size * 0.5f, at.y + size * 0.5f);
    dl->AddCircleFilled(c, size * 0.47f, IM_COL32(6, 10, 20, 255), 40);
    dl->AddCircleFilled(c, size * 0.44f, ring, 40);
    dl->AddCircle(c, size * 0.40f, shine, 40, size * 0.035f);
    dl->AddCircleFilled(c, size * 0.32f, locked ? IM_COL32(30, 38, 54, 255) : IM_COL32(16, 48, 120, 255), 40);
    char text[8];
    snprintf(text, sizeof text, "%d", number);
    ImFont* f = g_ach_bold ? g_ach_bold : ImGui::GetFont();
    const float fs = size * 0.34f;
    const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, text);
    dl->AddText(f, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), locked ? IM_COL32(160, 170, 186, 255) : IM_COL32(255, 255, 255, 255), text);
}
/* one page section: what is still to get, then the earned ones */
static void ach_rows(const AchItem* items, int n) {
    for (int pass_ = 0; pass_ < 2; pass_++) {
        int count = 0;
        for (int i = 0; i < n; i++) count += (items[i].unlocked != 0) == pass_;
        if (!count) continue;
        char head[48];
        snprintf(head, sizeof head, "%s (%d)", pass_ ? "Unlocked" : "Still to get", count);
        heading(head);
        for (int i = 0; i < n; i++) {
            if ((items[i].unlocked != 0) != pass_) continue;
            ImGui::PushID((int)items[i].id);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float size = 64, row = size + 8;  /* the badge's own size: never stretched */
            ImGui::Indent(size + 8);
            base_row(items[i].title, items[i].progress, pass_ ? kAccent : kDim, items[i].text, 0, row - ImGui::GetTextLineHeight());
            ImGui::Unindent(size + 8);
            const ImVec2 b0(floorf(at.x), floorf(at.y + (row - size) * 0.5f)), b1(b0.x + size, b0.y + size);
            if (ImGui::IsRectVisible(b0, b1))  /* only the pictures on screen are loaded */
                own_badge(ImGui::GetWindowDrawList(), b0, size, items[i].number, !items[i].unlocked);
            ImGui::PopID();
        }
    }
}

void tab_achievements() {
    static AchItem items[256];
    AchOwn own;
    ach_own_view(&own);
    heading("Achievements");
    if (!own.slot) note("Load or make a save in the game to earn achievements. Every save has its own list.");
    else {
        ImGui::Text("Save %d: %d of %d unlocked.", own.slot, own.unlocked, own.total);
        note("Every save has its own list. A new save starts from zero.");
        if (own.paused[0]) warn(own.paused);
    }
    if (own.slot) ach_rows(items, ach_own_items(items, 256));
}
/* The achievements' look: the game's own menus (its slanted blue plates, white letters with a dark edge, the pause menu's
 * yellow). Titles in Russo One (OFL), the same on every device; the small text in the menu's font. */
#include "font_russo.h"
static ImFont* g_ach_font;
static void load_ach_fonts() {
    g_ach_font = g_ach_bold = ImGui::GetIO().Fonts->Fonts[0];
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    if (ImFont* f = ImGui::GetIO().Fonts->AddFontFromMemoryTTF((void*)k_russo_ttf, (int)sizeof k_russo_ttf, kFontSize, &cfg)) g_ach_bold = f;
}
const ImU32 kAchWhite = IM_COL32(255, 255, 255, 255), kAchDim = IM_COL32(172, 186, 208, 255), kAchGold = IM_COL32(255, 212, 48, 255),
            kAchPause = IM_COL32(246, 242, 24, 255), kAchEdge = IM_COL32(6, 10, 20, 255), kAchIce = IM_COL32(151, 236, 255, 255);

/* one plate as the game's menu rows: upright-left corner and lower-right corner rounded into a slant of s units */
static void ach_plate_shape(ImDrawList* dl, float x0, float y0, float x1, float y1, float s, ImU32 col) {
    dl->PathClear();
    dl->PathLineTo(ImVec2(x0, y1));
    dl->PathBezierQuadraticCurveTo(ImVec2(x0 + s * 0.55f, y0), ImVec2(x0 + s * 1.5f, y0), 10);
    dl->PathLineTo(ImVec2(x1, y0));
    dl->PathBezierQuadraticCurveTo(ImVec2(x1 - s * 0.55f, y1), ImVec2(x1 - s * 1.5f, y1), 10);
    dl->PathFillConvex(col);
}
enum { PLATE_ROW, PLATE_CHOSEN, PLATE_GOLD };
static void ach_plate(ImDrawList* dl, float x0, float y0, float x1, float y1, float s, int kind) {
    const ImU32 rim = kind == PLATE_CHOSEN ? IM_COL32(214, 230, 244, 255) : kind == PLATE_GOLD ? IM_COL32(255, 214, 70, 255) : IM_COL32(70, 104, 160, 255);
    const ImU32 body = kind == PLATE_CHOSEN ? IM_COL32(74, 104, 146, 255) : kind == PLATE_GOLD ? IM_COL32(136, 92, 8, 255) : IM_COL32(28, 50, 98, 255);
    ach_plate_shape(dl, x0, y0, x1, y1, s, kAchEdge);
    ach_plate_shape(dl, x0 + 2.5f, y0 + 2, x1 - 3, y1 - 2, s, rim);
    ach_plate_shape(dl, x0 + 4.5f, y0 + 3.5f, x1 - 5.5f, y1 - 3.5f, s, body);
    /* the light on the upper half */
    const float my = y0 + (y1 - y0) * 0.42f;
    dl->AddRectFilledMultiColor(ImVec2(x0 + s * 1.5f, y0 + 3.5f), ImVec2(x1 - s * 0.9f, my), IM_COL32(190, 220, 255, 72), IM_COL32(190, 220, 255, 0),
                                IM_COL32(190, 220, 255, 0), IM_COL32(190, 220, 255, 0));
}
/* letters with a dark edge, as the game's */
static void ach_edged(ImDrawList* dl, ImFont* f, float size, ImVec2 at, ImU32 col, const char* text) {
    const float e = size >= 22 ? 2.0f : 1.4f;
    for (int i = 0; i < 9; i++)
        if (i != 4) dl->AddText(f, size, ImVec2(at.x + (i % 3 - 1) * e, at.y + (i / 3 - 1) * e), kAchEdge, text);
    dl->AddText(f, size, at, col, text);
}
static unsigned g_ach_list_shown;
static unsigned ach_list_key() {  /* another number whenever the picture changes */
    int focus;
    const int place = ach_menu_list(&focus);
    if (!place) return 0;
    AchOwn own;
    ach_own_view(&own);
    unsigned h = 2166136261u;
    for (unsigned x : {(unsigned)place, (unsigned)own.unlocked, (unsigned)own.slot, (unsigned)focus, (unsigned)ach_menu_row(),
                       ach_list_serial(), (unsigned)(own.paused[0] != 0), (unsigned)(settings_picture_right() * OVERLAY_W)})
        h = (h ^ x) * 16777619u;
    return h | 1;
}
/* text cut to `lines` lines of width w, "..." at the end when it is longer */
static void ach_text(ImDrawList* dl, ImFont* f, float size, ImVec2 at, ImU32 col, const char* text, float w, int lines, bool edged = false) {
    char s[260];
    snprintf(s, sizeof s - 4, "%s", text);
    const float most = size * (lines + 0.5f);
    for (size_t n = strlen(s); n > 1 && f->CalcTextSizeA(size, FLT_MAX, lines > 1 ? w : 0, s).y > most; ) {
        while (n > 1 && (s[n - 1] & 0xC0) == 0x80) n--;  /* a whole UTF-8 letter */
        snprintf(s + --n, 4, "...");
    }
    if (lines == 1)
        for (size_t n = strlen(s); n > 1 && f->CalcTextSizeA(size, FLT_MAX, 0, s).x > w; ) {
            while (n > 1 && (s[n - 1] & 0xC0) == 0x80) n--;
            snprintf(s + --n, 4, "...");
        }
    if (edged) ach_edged(dl, f, size, at, col, s);
    else dl->AddText(f, size, at, col, s, nullptr, lines > 1 ? w : 0.0f);
}
/* the first row on screen when `rows` of n fit and row `at` must be seen */
static int ach_first(int first, int at, int n, int rows) {
    first = std::max(0, std::min(std::min(first, at), n - rows));
    return at >= first + rows ? at - rows + 1 : first;
}
/* the list stays on screen beside the open F1 menu, under its panel and dialogs (user, 2026-12-24) */
static ImDrawList* ach_layer() { return g_open ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList(); }
static void ach_bar(ImDrawList* dl, float x, float y, float h, int first, int n, int rows) {  /* where in the list */
    if (n <= rows) return;
    const float bar = std::max(16.0f, h * rows / n), pos = (h - bar) * first / (n - rows);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 5, y + h), IM_COL32(6, 10, 20, 200), 2.f);
    dl->AddRectFilled(ImVec2(x + 1, y + pos), ImVec2(x + 4, y + pos + bar), kAchIce, 1.5f);
}
/* The small list right of the game's pause box, in that box's look: one line each, the chosen one's text underneath. */
static void ach_pause_box(bool focus) {
    static AchItem items[256];
    AchOwn own;
    ach_own_view(&own);
    const int n = ach_own_items(items, 256);
    if (!n) return;
    ImDrawList* dl = ach_layer();
    const int rows = 6;
    const float edge = floorf(settings_picture_right() * OVERLAY_W);  /* never over a black bar (user, 2026-12-24) */
    const float x = edge < 1264 ? 812 : 872, w = std::min(380.0f, edge - 10 - x), y = 246, pad = 12, row = 28, top = y + 38, foot = top + row * rows + 3, h = foot + 42 - y;
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), kAchEdge);
    dl->AddRectFilledMultiColor(ImVec2(x + 2, y + 2), ImVec2(x + w - 2, y + 30), IM_COL32(52, 66, 128, 255), IM_COL32(52, 66, 128, 255),
                                IM_COL32(18, 24, 60, 255), IM_COL32(18, 24, 60, 255));
    const ImU32 steel = focus ? IM_COL32(206, 236, 246, 255) : IM_COL32(120, 158, 176, 255);
    dl->AddRectFilled(ImVec2(x + 2, y + 32), ImVec2(x + w - 2, y + h - 2), steel);
    dl->AddRectFilled(ImVec2(x + 6, y + 36), ImVec2(x + w - 6, y + h - 6), IM_COL32(0, 0, 0, 255));
    ach_edged(dl, g_ach_bold, 19, ImVec2(x + pad, y + 5), kAchPause, "Achievements");
    char text[64];
    snprintf(text, sizeof text, "%s%d of %d", own.paused[0] ? "Paused   " : "", own.unlocked, own.total);
    ach_edged(dl, g_ach_bold, 15, ImVec2(x + w - pad - g_ach_bold->CalcTextSizeA(15, FLT_MAX, 0, text).x, y + 8), kAchWhite, text);
    static int first;
    const int at = std::min(ach_menu_row(), n - 1);
    first = ach_first(first, at, n, rows);
    for (int i = first; i < n && i < first + rows; i++) {
        const AchItem& a = items[i];
        const float ry = top + (i - first) * row, right = x + w - 24;
        const bool here = focus && i == at;
        if (here) ach_plate_shape(dl, x + 8, ry, x + w - 16, ry + row, 9, IM_COL32(40, 84, 160, 255));
        own_badge(dl, ImVec2(x + 18, ry + 2), 24, a.number, !a.unlocked);
        const float pw = g_ach_font->CalcTextSizeA(14, FLT_MAX, 0, a.progress).x;
        dl->AddText(g_ach_font, 14, ImVec2(right - pw, ry + 6), kAchDim, a.progress);
        ach_text(dl, g_ach_bold, 16, ImVec2(x + 50, ry + 5), a.unlocked ? kAchGold : here ? kAchWhite : IM_COL32(150, 150, 150, 255), a.title, right - pw - 8 - x - 50, 1);
    }
    ach_bar(dl, x + w - 13, top, row * rows, first, n, rows);
    dl->AddLine(ImVec2(x + 8, foot), ImVec2(x + w - 8, foot), IM_COL32(60, 90, 130, 255));
    ach_text(dl, g_ach_font, 14, ImVec2(x + pad, foot + 2), focus ? kAchWhite : kAchDim,
             focus ? items[at].text : "Press right to look through the list.", w - pad * 2, 2);
}
/* The list on Mode Select: four at a time, as plates like the game's own rows, inside the blue middle (164-508 of 720). */
static void ach_list_box() {
    int focus;
    if (!g_ach_list_shown || !g_ach_font) return;
    const int place = ach_menu_list(&focus);
    if (place == 2) ach_pause_box(focus != 0);
    if (place != 1) return;
    static AchItem items[256];
    ImDrawList* dl = ach_layer();
    const float w = 486, edge = floorf(settings_picture_right() * OVERLAY_W);  /* never over a black bar (user, 2026-12-24) */
    const float x = std::min(edge - 8, OVERLAY_W - 32.0f) - w, y = 162;
    AchOwn own;
    ach_own_view(&own);
    const int n = ach_own_items(items, 256), rows = 4;
    ach_edged(dl, g_ach_bold, 26, ImVec2(x + 14, y), kAchWhite, "Achievements");
    dl->AddRectFilledMultiColor(ImVec2(x + 8, y + 33), ImVec2(x + w - 10, y + 36), kAchIce, IM_COL32(151, 236, 255, 40), IM_COL32(151, 236, 255, 40), kAchIce);
    if (!n) {
        ach_plate(dl, x, y + 42, x + w - 8, y + 112, 16, PLATE_ROW);
        ach_text(dl, g_ach_font, 17, ImVec2(x + 30, y + 54), kAchWhite, "Load or make a save to earn achievements. Every save has its own list.", w - 80, 2);
        return;
    }
    char text[64];
    snprintf(text, sizeof text, "%s%d of %d", own.paused[0] ? "Paused   " : "", own.unlocked, own.total);
    ach_edged(dl, g_ach_bold, 19, ImVec2(x + w - 14 - g_ach_bold->CalcTextSizeA(19, FLT_MAX, 0, text).x, y + 7), kAchPause, text);
    static int first;
    const int at = std::min(ach_menu_row(), n - 1);
    first = ach_first(first, at, n, rows);
    const float top = y + 42, row = 76, ph = 73;
    for (int i = first; i < n && i < first + rows; i++) {
        const AchItem& a = items[i];
        const float ry = top + (i - first) * row, tx = x + 100, right = x + w - 40;
        const bool here = focus && i == at;
        ach_plate(dl, x, ry, x + w - 8, ry + ph, 16, here ? PLATE_CHOSEN : PLATE_ROW);
        ach_plate_shape(dl, x + 4.5f, ry + 3.5f, x + 96, ry + ph - 3.5f, 16, kAchEdge);  /* a row's dark left end */
        own_badge(dl, ImVec2(x + 18, ry + (ph - 64) * 0.5f), 64, a.number, !a.unlocked);
        const float pw = g_ach_bold->CalcTextSizeA(15, FLT_MAX, 0, a.progress).x;
        if (pw > 0) ach_edged(dl, g_ach_bold, 15, ImVec2(right - pw, ry + 9), a.unlocked ? kAchGold : kAchIce, a.progress);
        ach_text(dl, g_ach_bold, 19, ImVec2(tx, ry + 7), a.unlocked ? kAchGold : here ? kAchWhite : IM_COL32(200, 208, 222, 255), a.title, right - pw - 8 - tx, 1, true);
        ach_text(dl, g_ach_font, 15, ImVec2(tx, ry + 32), a.unlocked || here ? kAchWhite : kAchDim, a.text, right - tx, 2);
    }
    ach_bar(dl, x + w - 5, top, row * rows - 3, first, n, rows);
}
/* an unlock or a message, bottom centre for a few seconds */
static unsigned g_ach_toast_shown;
static unsigned ach_toast_key() {  /* changes with every picture of the slide, stands still between */
    AchToast t;
    if (!ach_toast(&t)) return 0;
    const float out = ACH_TOAST_S - ACH_TOAST_SLIDE_S;
    const unsigned step = t.age < ACH_TOAST_SLIDE_S ? 1 + (unsigned)(t.age * 60.0f)
                        : t.age < out ? 100 : 101 + (unsigned)((t.age - out) * 60.0f);
    return t.serial << 8 | step;
}
/* The pop-up: it slides up from under the screen in 0.8 s, slowing down, stays, and leaves the same way after 5 s (the
 * movement follows RAIntegration's, MIT, README credits); a plate of the game's menus, gold for the last one. In the
 * middle: the race's lap and record stand at the left. */
static void ach_toast_box() {
    AchToast t;
    if (!ach_toast(&t)) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* f = g_ach_font ? g_ach_font : ImGui::GetFont();
    ImFont* bold = g_ach_bold ? g_ach_bold : f;
    const bool done = t.kind == ACH_TOAST_COMPLETE;
    const float w = 620, h = 88, badge = 68, slant = 24, tx0 = 118, tw = w - tx0 - 44;
    const float gone = t.age < ACH_TOAST_SLIDE_S ? 1.0f - t.age / ACH_TOAST_SLIDE_S
                     : t.age > ACH_TOAST_S - ACH_TOAST_SLIDE_S ? 1.0f - (ACH_TOAST_S - t.age) / ACH_TOAST_SLIDE_S : 0.0f;
    const float x = (OVERLAY_W - w) * 0.5f, y = OVERLAY_H - 40 - h + (h + 44) * gone * gone;
    char head[128];
    if (done) snprintf(head, sizeof head, "All achievements unlocked!");
    else snprintf(head, sizeof head, "%s", t.kind == ACH_TOAST_UNLOCK ? "Achievement unlocked!" : "Riders Rebuilt");
    ach_plate(dl, x, y, x + w, y + h, slant, done ? PLATE_GOLD : PLATE_ROW);
    /* the menu's thin bright lines, fading out to the right */
    const ImU32 line0 = done ? IM_COL32(255, 230, 130, 70) : IM_COL32(120, 190, 255, 70), line1 = line0 & ~IM_COL32_A_MASK;
    for (float ly = y + 8; ly < y + h - 8; ly += 6)
        dl->AddRectFilledMultiColor(ImVec2(x + tx0 - 14, ly), ImVec2(x + tx0 + 250, ly + 2), line0, line1, line1, line0);
    /* the dark left end of a menu row, with the picture on it */
    ach_plate_shape(dl, x + 4.5f, y + 3.5f, x + tx0 - 8, y + h - 3.5f, slant, kAchEdge);
    const ImVec2 b0(x + 24, y + (h - badge) * 0.5f);
    if (t.number) own_badge(dl, b0, badge, t.number, false);
    else {  /* no picture: a gold ring */
        const ImVec2 c(b0.x + badge * 0.5f, b0.y + badge * 0.5f);
        dl->AddCircle(c, badge * 0.34f, IM_COL32(255, 190, 24, 255), 32, 12.0f);
        dl->AddCircle(c, badge * 0.34f + 3, IM_COL32(255, 238, 150, 255), 32, 2.0f);
    }
    /* one line each; a long one is made smaller, never cut */
    auto line = [&](ImFont* font, float size, float ly, ImU32 col, const char* text) {
        const float need = font->CalcTextSizeA(size, FLT_MAX, 0, text).x;
        if (need > tw) { ly += size * (1 - tw / need) * 0.5f; size *= tw / need; }
        ach_edged(dl, font, size, ImVec2(x + tx0, y + ly), col, text);
    };
    line(bold, 16, 8, kAchPause, head);
    line(bold, 25, 27, kAchWhite, t.title);
    line(f, 17, 60, IM_COL32(214, 232, 255, 255), t.text);
}

/* Internet races: a number pad for invite codes (10 or 15 digits), the code screen, approval and input delay. */
#ifdef SR_PHONE  /* fingers: keys about 2.3x the PC size (the S23 showed 5 mm keys), bigger digits */
#define PAD_KEY ImVec2(150,110)
#define PAD_WIDE ImVec2(200,110)
#define PAD_FONT 1.8f
#else
#define PAD_KEY ImVec2(64,48)
#define PAD_WIDE ImVec2(100,48)
#define PAD_FONT 1.0f
#endif
static bool code_pad(const char* title,char* typed,size_t cap,bool room=false) {
    bool ok=false;
    bool open=ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize);
#if !defined(__SWITCH__) && !defined(SR_PHONE)
    {   /* PC: SDL sends typed digits only with text input on; on while any code pad is open (both pads share it) */
        static int last_open=-10; static bool on;
        int f=ImGui::GetFrameCount();
        if (open) { last_open=f; if (!on) { SDL_StartTextInput(); on=true; } }
        else if (on && last_open<f-1) { SDL_StopTextInput(); on=false; }
    }
#endif
    if (open) {
        ImGui::SetWindowFontScale(PAD_FONT);
        char pretty[40]; inet_code_pretty(typed,pretty,sizeof pretty);
        ImGui::TextWrapped(room?"Type the room code: 10 numbers.":"Type the numbers your friend sees (11 or 16; older codes have 10 or 15).");
        const size_t most=room?10:16;
        ImGui::Text("%s_",pretty);
        {   /* PC keyboard: the number row and the number pad type (SDL text input, overlay_text), Backspace deletes */
            ImGuiIO& io=ImGui::GetIO();
            for (int k=0;k<io.InputQueueCharacters.Size;k++) {
                ImWchar c=io.InputQueueCharacters[k]; size_t n=strlen(typed);
                if (c>='0' && c<='9' && n<most && n+1<cap) { typed[n]=(char)c; typed[n+1]=0; }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) { size_t n=strlen(typed); if (n) typed[n-1]=0; }
        }
        const char* keys="1234567890";
        for (int i=0;keys[i];i++) {
            ImGui::PushID(2000+i); char label[2]={keys[i],0};
            if (ImGui::Button(label,PAD_KEY)) { size_t n=strlen(typed); if (n<most && n+1<cap) { typed[n]=keys[i]; typed[n+1]=0; } }
            if (i%3!=2 && i!=9) ImGui::SameLine();
            ImGui::PopID();
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete",PAD_WIDE)) { size_t n=strlen(typed); if (n) typed[n-1]=0; }
#ifndef __SWITCH__
        ImGui::SameLine();
        if (ImGui::Button("Paste",PAD_WIDE)) {
            char d[24]; const char* c=ImGui::GetClipboardText(); /* O = 0, I/L = 1, other characters dropped */
            char clean[64]; size_t k=0;
            for (; c && *c && k+1<sizeof clean; c++) if (strchr("0123456789OoIiLl",*c)) clean[k++]=*c;
            clean[k]=0;
            int n=inet_code_digits(clean,d,sizeof d); if (n<0) n=0; if (n>(int)most) n=(int)most;
            snprintf(typed,cap,"%.*s",n,d);
        }
#endif
        ImGui::BeginDisabled(room?strlen(typed)!=10:!inet_code_complete(typed));
        if (ImGui::Button("OK",PAD_WIDE)) { ok=true; ImGui::CloseCurrentPopup(); }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel",PAD_WIDE) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false)) ImGui::CloseCurrentPopup();
        ImGui::SetWindowFontScale(1.0f);
        ImGui::EndPopup();
    }
    return ok;
}
static void show_code(const char* label,const char* code) {
    char pretty[40]; inet_code_pretty(code,pretty,sizeof pretty);
    ImGui::Text("%s",label);
    ImGui::SetWindowFontScale(2.0f); ImGui::Text("%s",pretty); ImGui::SetWindowFontScale(1.0f);
#ifndef __SWITCH__
    ImGui::SameLine();
    ImGui::PushID(label);
    if (ImGui::Button("Copy")) ImGui::SetClipboardText(code);
    ImGui::PopID();
#endif
}
static void internet_lobby(const LanLobby* v,bool focus_start) {
    static char typed[24];
    if (v->state==LAN_IDLE) {
        ImGui::TextWrapped("Race a friend anywhere. One of you hosts and sends the invite code; the other types it.");
        ImGui::BeginDisabled(!g_settings.online_name[0]);
        if (ImGui::Button("Host an internet race")) { settings_apply(); lan_lobby_host_inet(g_settings.online_name); }
        ImGui::SameLine();
        if (ImGui::Button("Join with a code")) { typed[0]=0; ImGui::OpenPopup("Friend's code"); }
        if (code_pad("Friend's code",typed,sizeof typed)) { settings_apply(); lan_lobby_join_inet(typed,g_settings.online_name); }
        ImGui::EndDisabled();
        ImGui::Spacing();
        ImGui::TextWrapped("A code contains your internet address. Share it only with the friend you race.");
        return;
    }
    for (int i=0;i<v->players;i++) ImGui::Text("Player %d: %s",i+1,v->names[i]);
    if (v->state==LAN_HOSTING) {
        if (!v->inet_ready) ImGui::TextWrapped("Getting your invite code...");
        else if (v->players<lan_room_limit()) {
            show_code("Your invite code:",v->my_code);
            if (v->note[0]) ImGui::TextWrapped("%s",v->note);
            if (v->pending) {
                ImGui::Separator();
                ImGui::TextWrapped("%s wants to join.",v->pending_name);
                if (ImGui::Button("Let them in")) lan_lobby_answer(1);
                ImGui::SameLine();
                if (ImGui::Button("Say no")) lan_lobby_answer(0);
            } else ImGui::TextWrapped(v->punching?"Opening a path to your friend...":"Friends can join with this code.");
            if (ImGui::Button("Add friend's code")) { typed[0]=0; ImGui::OpenPopup("Your friend's own code"); }
            if (code_pad("Your friend's own code",typed,sizeof typed)) lan_lobby_add_code(typed);
            ImGui::TextWrapped("Only if they can't get in: ask for the code on their screen and add it here.");
        }
        if (v->players>=2) {
            ImGui::Text("Ping %d ms, jitter %d ms",v->rtt_ms,v->jitter_ms);
            ImGui::Text("Input delay: %d frames (%s)",v->delay,v->delay_manual?"chosen by hand":"automatic");
            ImGui::SameLine();
            if (ImGui::Button("-")) lan_lobby_set_delay((v->delay_manual?v->delay_manual:v->delay)-1<1?1:(v->delay_manual?v->delay_manual:v->delay)-1);
            ImGui::SameLine();
            if (ImGui::Button("+")) lan_lobby_set_delay((v->delay_manual?v->delay_manual:v->delay)+1);
            ImGui::SameLine();
            if (ImGui::Button("Auto")) lan_lobby_set_delay(0);
            if (focus_start) ImGui::SetKeyboardFocusHere();
            if (ImGui::Button("Start race")) lan_lobby_start();
        }
    } else if (v->state==LAN_JOINING) {
        ImGui::TextWrapped(v->waiting?"Connected. Waiting for the host to let you in...":"Connecting to your friend's race...");
        if (v->inet_ready && v->my_code[0]) show_code("Your own code (only if the host asks for it):",v->my_code);
    } else if (v->state==LAN_JOINED) {
        ImGui::TextWrapped("Waiting for the host to start...");
        ImGui::Text("Ping %d ms",v->rtt_ms);
    } else ImGui::TextWrapped("Starting...");
    if (v->state!=LAN_STARTING && ImGui::Button("Leave race")) lan_lobby_leave();
}

static void room_code_text(const char* code,char* out,size_t cap) { /* 12345-67890 */
    snprintf(out,cap,"%.5s-%.5s",code,strlen(code)>5?code+5:"");
}
/* Through the online server (relay.c): nobody types an address, nobody's address is shown to anyone. */
/* how the chat opens on this device, in few words */
static void chat_how(char* out, size_t n) {
    if (g_chat_muted) { snprintf(out, n, "Chat is muted"); return; }
#ifdef __SWITCH__
    snprintf(out, n, "Press %s twice to chat", g_chat_use_plus ? "PLUS" : "MINUS");
#elif defined(SR_PHONE)
    snprintf(out, n, "Tap the bubble to chat");
#elif defined(SR_PS5)
    snprintf(out, n, "Press the left stick (L3)\ntwice to chat");
#else
    const char* key = input_chat_key();
    if (key) snprintf(out, n, "Press %s to chat\nController: BACK twice", key);
    else snprintf(out, n, "To chat, press BACK twice\non a controller");
#endif
}
static void lobby_chat_box() {
    if (!g_chat_room.load()) return;
#ifdef __SWITCH__
    const char* shortcut = g_chat_use_plus ? "Double-tap PLUS will open Game Chat" :
                                             "Double-tap MINUS will open Game Chat";
#elif defined(__ANDROID__) || defined(SR_IOS)
    constexpr const char* shortcut = "Tap the chat bubble to open Game Chat";
#else
    constexpr const char* shortcut = "Press \"/\" key for keyboard or double-tap \"BACK\" on controller to open Game Chat";
#endif
    {
    const ImVec4 gold(1.0f, 0.82f, 0.27f, 1.0f);
    ImGui::SetWindowFontScale(1.25f);
    ImGui::TextColored(gold, "%s", shortcut);
    // The console supplies a regular font. Offset a second pass to give the shortcut extra weight.
    ImVec2 emphasized = ImGui::GetItemRectMin();
    emphasized.x += 0.8f;
    ImGui::GetWindowDrawList()->AddText(emphasized, ImGui::GetColorU32(gold), shortcut);
    ImGui::SetWindowFontScale(1.0f);
    }
    ChatLine latest{};
    {
        std::lock_guard<std::mutex> lock(g_chat_lock);
        if (g_chat_count && !g_chat_muted) latest = g_chat_lines[g_chat_count - 1];
    }
    ImGui::BeginChild("Lobby chat", ImVec2(0, ImGui::GetFrameHeightWithSpacing() +
                      2 * ImGui::GetTextLineHeightWithSpacing() + 2 * ImGui::GetStyle().WindowPadding.y),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (ImGui::Button("Room chat")) overlay_chat_open();
    if (latest.text[0]) ImGui::TextWrapped("%s: %s", latest.name, latest.text);
    else ImGui::TextDisabled("%s", g_chat_muted ? "Room chat is muted." : "Messages from this room appear here.");
    ImGui::EndChild();
}

// The room handshake runs before synchronized frame zero. Use the game's
// cross-platform UI renderer here, without loading anything from a race.
enum class OnlinePage { Home, Browse, Create, Private, Options, Local, Direct };
static OnlinePage online_page = OnlinePage::Home;
static bool online_focus = true;

static void online_title(ImDrawList* dl, float x, float y, float size, ImU32 color, const char* title) {
    ImFont* font=ImGui::GetFont();
    for (int i=-2;i<=2;i+=2)
        for (int j=-2;j<=2;j+=2)
            dl->AddText(font,size,ImVec2(x+i,y+j),IM_COL32(5,18,37,255),title);
    dl->AddText(font,size,ImVec2(x,y),color,title);
    dl->AddText(font,size,ImVec2(x+1,y),color,title);
}

static void online_frame(const char* title, const char* hint) {
    auto* dl=ImGui::GetBackgroundDrawList();
    const ImU32 blue=IM_COL32(53,111,170,255), sky=IM_COL32(120,178,231,255);
    const ImU32 ink=IM_COL32(32,41,54,255), ice=IM_COL32(151,236,255,255);
    dl->AddRectFilledMultiColor({0,0},{1280,720},sky,sky,blue,blue);
    for (int i=0;i<720;i+=5)
        dl->AddLine({0,float(i)},{1280,float(i)},IM_COL32(222,248,255,33));
    for (float r : {258.f,276.f,350.f})
        dl->AddCircle({1050,415},r,IM_COL32(220,250,255,52),96,8);
    for (int i=0;i<6;i++) {
        float x=710+i*44.f;
        dl->AddQuadFilled({x,580},{x+24,580},{x+306,115},{x+282,115},IM_COL32(222,248,255,34));
    }
    dl->AddRectFilled({0,0},{1280,106},ink);
    dl->AddTriangleFilled({540,99},{790,38},{790,99},blue);
    dl->AddQuadFilled({680,98},{788,42},{1280,42},{1280,98},IM_COL32(46,81,124,255));
    dl->AddRectFilled({0,99},{1280,103},ice);
    online_title(dl,84,39,48,IM_COL32_WHITE,title);
    for (int i=0;i<2;i++) {
        float x=858+183.f*i;
        dl->AddCircleFilled({x,70},19,i?IM_COL32(196,45,45,255):IM_COL32(0,173,163,255));
        dl->AddCircle({x,70},19,IM_COL32_WHITE,0,2);
        online_title(dl,x-9,56,27,IM_COL32_WHITE,i?"B":"A");
        online_title(dl,x+31,57,26,IM_COL32_WHITE,i?"Back":"Select");
    }
    dl->AddRectFilled({0,625},{1280,720},ink);
    dl->AddRectFilled({0,625},{1280,629},ice);
    dl->AddRectFilledMultiColor({0,632},{1280,706},IM_COL32(69,90,112,255),IM_COL32(69,90,112,255),ink,ink);
    online_title(dl,80,653,27,IM_COL32_WHITE,hint);
}

static void online_home(const LanLobby* v, const RelayInfo* r) {
    const char* choices[]={"Quick Race","Open Rooms","Create Open Room","Create Private Room",
                           "Join by Code","Race Settings","Local Network","Direct Connection"};
    const char* help[]={"Find a race automatically with other players online.",
        "Browse public rooms and choose who to race with.",
        "Host a public race. Anyone with the same version can join.",
        "Host an unlisted race. Share your room code with friends.",
        "Enter the ten digits from a friend's private room.",
        "Change your name, room size and racing rules.",
        "Race with other devices on the same network.",
        "Connect directly using a friend's connection code."};
    static char typed[24];
    static int selected;
    int action=-1;
    auto* dl=ImGui::GetWindowDrawList();
    bool connected=lan_lobby_relay() && r->state==RELAY_ONLINE;
    bool looking=connected && r->searching;
    const ImU32 ice=IM_COL32(138,247,255,255);
    ImGui::PushStyleColor(ImGuiCol_NavCursor,IM_COL32(0,0,0,0));
    int hover=-1;
    for (int i=0;i<8;i++) {
        float y=135+i*58.f;
        ImGui::SetCursorScreenPos({86,y});
        ImGui::PushID(i);
        if (online_focus && i==selected) { ImGui::SetKeyboardFocusHere(); online_focus=false; }
        if (ImGui::InvisibleButton("choice",{542,52},ImGuiButtonFlags_EnableNav)) action=i;
        if (ImGui::IsItemFocused()) selected=i;
        if (ImGui::IsItemHovered()) hover=i;
        ImGui::PopID();
    }
    ImGui::PopStyleColor();
    if (hover>=0) selected=hover;
    for (int i=0;i<8;i++) {
        float y=135+i*58.f;
        bool active=i==selected;
        float x=active?106:86;
        auto plate=[&](float inset,ImU32 color) {
            dl->AddQuadFilled({x+24+inset,y+inset},{x+520-inset,y+inset},
                              {x+496-inset,y+52-inset},{x+inset,y+52-inset},color);
        };
        plate(0,IM_COL32(6,24,49,255));
        plate(2,active?IM_COL32_WHITE:IM_COL32(145,188,225,255));
        plate(4,active?IM_COL32(12,162,201,255):IM_COL32(26,65,117,255));
        dl->AddQuadFilled({x+28,y+5},{x+512,y+5},{x+502,y+25},{x+18,y+25},IM_COL32(203,244,255,62));
        if (active) dl->AddTriangleFilled({x-20,y+9},{x+7,y+26},{x-20,y+43},ice);
        online_title(dl,x+44,y+9,32,active?ice:IM_COL32_WHITE,i==0 && looking?"Cancel Search":choices[i]);
    }
    online_frame("Online",looking?"Searching for racers. Select Cancel Search to stop.":help[selected]);
    dl->AddRectFilled({691,166},{1190,532},IM_COL32(15,42,79,236),12);
    dl->AddRect({691,166},{1190,532},IM_COL32(181,217,255,255),12,2.f);
    online_title(dl,725,191,28,ice,connected?"CONNECTED":v->error[0]?"OFFLINE":"CONNECTING...");
    dl->AddLine({725,235},{1150,235},ice,2);
    ImGui::SetCursorScreenPos({726,255});
    ImGui::BeginGroup();
    ImGui::SetWindowFontScale(1.25f);
    ImGui::Text("%s",g_settings.online_name);
    ImGui::Spacing();
    if (connected && r->counts_ok) {
        ImGui::Text("%d online     %d racing",r->players_online,r->players_racing);
        ImGui::Text("Open rooms    %d",r->public_rooms);
    }
    ImGui::Text("Room limit      %d players",lan_room_limit());
    ImGui::SetWindowFontScale(1);
    ImGui::Spacing(); ImGui::Spacing();
    ImGui::PushTextWrapPos(1090);
    if (v->error[0]) {
        ImGui::TextWrapped("%s",v->error);
        if (ImGui::Button("Reconnect")) lan_lobby_relay_open(g_settings.online_name);
    } else if (connected && r->error[0]) ImGui::TextWrapped("%s",r->error);
    else if (looking) ImGui::TextUnformatted("Looking for a race...");
    else if (!connected) ImGui::TextUnformatted("Local Network is available while offline.");
    else ImGui::TextUnformatted("Choose Race Settings to change your name or racing rules.");
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    if (action>=0 && action<5 && !connected) {
        if (v->error[0]) lan_lobby_relay_open(g_settings.online_name);
        action=-1;
    }
    if (action>0 && looking) lan_lobby_relay_quick(0);
    switch (action) {
    case 0: lan_lobby_relay_quick(!looking); break;
    case 1: online_page=OnlinePage::Browse; lan_lobby_relay_list(0); break;
    case 2: online_page=OnlinePage::Create; break;
    case 3: online_page=OnlinePage::Private; break;
    case 4: typed[0]=0; ImGui::OpenPopup("Room code"); break;
    case 5: online_page=OnlinePage::Options; break;
    case 6: online_page=OnlinePage::Local; break;
    case 7: online_page=OnlinePage::Direct; break;
    }
    if (action>=5 && lan_lobby_relay()) lan_lobby_leave();
    if (code_pad("Room code",typed,sizeof typed,true)) lan_lobby_relay_join(typed);
}

static void server_lobby(const LanLobby* v,bool focus_start) {
    static uint64_t last_list;
    const RelayInfo* r=relay_info();
    if (v->state==LAN_IDLE) {
        if (!lan_lobby_relay() && !v->error[0] && g_settings.online_name[0]) lan_lobby_relay_open(g_settings.online_name);
        if (!g_settings.online_name[0]) { ImGui::TextWrapped("Choose your online name first."); return; }
        if (!lan_lobby_relay()) {
            if (ImGui::Button("Try again")) lan_lobby_relay_open(g_settings.online_name);
            return;
        }
        if (r->state!=RELAY_ONLINE) { ImGui::TextWrapped("Connecting to the online server..."); return; }
        if (r->in_room && r->room_state == RELAY_ROOM_RETURNING) {
            ImGui::TextWrapped("Your seat is saved. Waiting for your party to return...");
            if (ImGui::Button("Leave party")) relay_leave();
            return;
        }
        if (r->counts_ok)
            ImGui::Text("%d %s online  |  %d open %s  |  %d racing",r->players_online,r->players_online==1?"player":"players",
                        r->public_rooms,r->public_rooms==1?"room":"rooms",r->players_racing);
        if (r->error[0]) ImGui::TextWrapped("%s",r->error);
        ImGui::Spacing();
        heading("Open rooms");
        uint64_t now=platform_now_ns();
        if (now-last_list>3000000000ull) { last_list=now; lan_lobby_relay_list(0); }
        int shown=0;
        for (int i=0;i<r->rooms_n;i++) {
            const auto& room = r->rooms[i];
            ImGui::PushID(static_cast<int>(room.id));
            const bool full = room.players >= room.seats;
            const bool can_request = room.same && room.racing && room.join_notices && !full;
            const char* why = !room.same ? "another version" : full ? "full" : room.racing ? "racing" : nullptr;
            ImGui::BeginDisabled(why && !can_request);
            if (ImGui::Button(can_request ? "Request to join" : "Join")) {
                if (can_request) relay_request_join(room.id);
                else lan_lobby_relay_join_room(room.id);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Text("%s's room    %d/%d    %d ms    %s",room.host,room.players,room.seats,room.ping,why?why:"Open");
            if (can_request && r->notified_room == room.id)
                ImGui::TextWrapped("Request sent. If the host opens a new room, join it here.");
            ImGui::PopID();
            shown++;
        }
        if (!shown) ImGui::TextWrapped("No open rooms right now. Create one, or press Quick race.");
        return;
    }
    ImGui::SetWindowFontScale(1.3f);
    ImGui::Text("Players   %d / %d",r->count,r->seats);
    if (r->code[0] && v->state==LAN_HOSTING) {
        char code[16]; room_code_text(r->code,code,sizeof code);
        ImGui::SameLine(350);
        ImGui::TextColored({.45f,.96f,1,1},"Private code    %s",code);
    }
    if (r->rtt_ms>=0) { ImGui::SameLine(875); ImGui::Text("Server   %d ms",r->rtt_ms); }
    ImGui::SetWindowFontScale(1);
    ImGui::Spacing();
    // Keep every seat and both race actions visible together on a handheld.
    static const ImU32 colors[]={
        IM_COL32(21,68,208,255), IM_COL32(228,202,18,255), IM_COL32(213,33,47,255), IM_COL32(13,162,89,255),
        IM_COL32(19,21,25,255), IM_COL32(125,53,187,255), IM_COL32(176,190,209,255), IM_COL32(241,118,19,255)
    };
    int guests=0, ready=0;
    ImVec2 origin=ImGui::GetCursorScreenPos();
    auto* dl=ImGui::GetWindowDrawList();
    for (int i=0;i<r->seats && i<RELAY_SEATS;i++) {
        float x=origin.x+(i%2)*550, y=origin.y+(i/2)*47;
        bool used=r->used[i];
        if (used && i) { guests++; ready+=r->ready[i]!=0; }
        dl->AddRectFilled({x,y},{x+539,y+41},used?IM_COL32(54,103,160,255):IM_COL32(32,64,103,255),5);
        dl->AddRectFilled({x,y},{x+65,y+41},colors[i],5);
        char seat[8]; snprintf(seat,sizeof seat,"%dP",i+1);
        online_title(dl,x+18,y+8,24,IM_COL32_WHITE,seat);
        dl->PushClipRect({x+72,y},{x+404,y+41},true);
        dl->AddText({x+79,y+10},used?IM_COL32_WHITE:IM_COL32(170,195,221,255),used?r->names[i]:"Open seat");
        dl->PopClipRect();
        if (used) {
            const char* state=!i?"Host":r->ready[i]?"Ready":"Waiting";
            char status[32]; snprintf(status,sizeof status,"%s%s",i==r->seat?"You  /  ":"",state);
            dl->AddText({x+522-ImGui::CalcTextSize(status).x,y+10},IM_COL32(165,245,255,255),status);
        }
    }
    ImGui::Dummy({1090,188});
    if (v->state==LAN_HOSTING) {
        if (v->players<2) ImGui::TextUnformatted("Waiting for another player...");
        else {
            if (focus_start) ImGui::SetKeyboardFocusHere();
            if (ImGui::Button(ready<guests?"Start anyway":"Start race",{200,44})) lan_lobby_start();
            ImGui::SameLine();
            ImGui::Text("%d of %d guests ready",ready,guests);
        }
    } else if (v->state==LAN_JOINING) ImGui::TextUnformatted("Joining the room...");
    else if (v->state==LAN_JOINED) {
        bool me_ready=r->seat>0 && r->seat<RELAY_SEATS && r->ready[r->seat];
        if (ImGui::Button(me_ready?"Not ready":"I'm ready",{200,44})) relay_set_ready(!me_ready);
        ImGui::SameLine();
        ImGui::TextUnformatted(me_ready?"Waiting for the host to start...":"Ready up when you want to race.");
    } else ImGui::TextUnformatted("Starting...");
    if (v->state!=LAN_STARTING) {
        ImGui::SameLine(920);
        if (ImGui::Button("Leave room",{180,44})) lan_lobby_leave();
    }
    lobby_chat_box();
}

void lobby_window() {
    static bool initialized;
    if (!initialized) { lan_lobby_open(); initialized=true; }
    const LanLobby* v=lan_lobby_poll();
    static int previous_players;
    bool focus_start=v->state==LAN_HOSTING && v->players>=2 && previous_players<2;
    previous_players=v->players;
    /* Repeatable two-copy lobby tests: the same actions as the buttons, never a direct SR_NET bypass. */
    if (const char* test=getenv("SR_LOBBY_TEST")) {
        static uint64_t since=platform_now_ns();
        int target=getenv("SR_NET_PLAYERS")?atoi(getenv("SR_NET_PLAYERS")):2;
        if (platform_now_ns()-since>2000000000ull) {
            if (!strcmp(test,"host")) {
                if (v->state==LAN_IDLE) lan_lobby_host("Test host");
                else if (v->state==LAN_HOSTING && v->players==target) lan_lobby_start();
            } else if (!strncmp(test,"join:",5) && v->state==LAN_IDLE && !v->error[0]) {
                lan_lobby_join(test+5,g_settings.online_name[0]?g_settings.online_name:"Test joiner");
            } else if (!strcmp(test,"join") && v->state==LAN_IDLE) {
                for (int i=0;i<v->count;i++) if (v->found[i].open && v->found[i].compatible) {
                    rt_log("[lobby] test joined discovered race: %s",v->found[i].name);
                    lan_lobby_join(v->found[i].ip,"Test joiner"); break;
                }
            } else if (!strcmp(test,"inet-host")) {  /* lets the first asker in, starts after 3 s of ping samples */
                if (v->state==LAN_IDLE) lan_lobby_host_inet("Test host");
                else if (v->state==LAN_HOSTING && v->pending) lan_lobby_answer(1);
                else if (v->state==LAN_HOSTING && v->players==target && v->samples>=12) lan_lobby_start();
            } else if (!strncmp(test,"inet-join:",10) && v->state==LAN_IDLE && !v->error[0]) {
                lan_lobby_join_inet(test+10,g_settings.online_name[0]?g_settings.online_name:"Test joiner");
            } else if (!strncmp(test,"relay-",6)) {  /* through the online server (SR_RELAY=host:port) */
                const RelayInfo* r=relay_info();
                static uint64_t asked;
                uint64_t now=platform_now_ns();
                const char* nm=g_settings.online_name[0]?g_settings.online_name:"Test player";
                if (!lan_lobby_relay() && v->state==LAN_IDLE && !v->error[0]) lan_lobby_relay_open(nm);
                else if (lan_lobby_relay() && r->state==RELAY_ONLINE && v->state==LAN_IDLE && !r->in_room &&
                         now-asked>2000000000ull) {
                    asked=now;
                    if (!strcmp(test,"relay-host")) lan_lobby_relay_create(0);
                    else if (!strcmp(test,"relay-public")) lan_lobby_relay_create(1);
                    else if (!strncmp(test,"relay-join:",11)) lan_lobby_relay_join(test+11);
                    else if (!strcmp(test,"relay-quick")) { if (!r->searching) lan_lobby_relay_quick(1); }
                    else if (!strcmp(test,"relay-browse")) {
                        int joined=0;
                        for (int i=0;i<r->rooms_n && !joined;i++) if (r->rooms[i].same && !r->rooms[i].racing &&
                                r->rooms[i].players<r->rooms[i].seats) { lan_lobby_relay_join_room(r->rooms[i].id); joined=1; }
                        if (!joined) lan_lobby_relay_list(0);
                    }
                } else if (v->state==LAN_HOSTING && v->players==target && v->samples>=12) lan_lobby_start();
            } else if (!strcmp(test,"offline")) {
                lan_lobby_leave(); lan_lobby_close(); online_lobby_finish(nullptr,nullptr,nullptr);
            }
        }
    }
    static bool first=true;
    if (first) {
        if (!g_settings.online_name[0]) online_page=OnlinePage::Options;
        else if (!relay_default_server()[0]) online_page=OnlinePage::Local;
        first=false;
    }
    bool idle=v->state==LAN_IDLE;
    static bool was_seated;
    if (idle && was_seated) {
        online_page=OnlinePage::Home;
        online_focus=true;
    }
    was_seated=!idle;
    const RelayInfo* r=relay_info();
    bool server=online_page!=OnlinePage::Local && online_page!=OnlinePage::Direct && online_page!=OnlinePage::Options;
    if (idle && server && !lan_lobby_relay() && !v->error[0] && g_settings.online_name[0] && !getenv("SR_LOBBY_TEST"))
        lan_lobby_relay_open(g_settings.online_name);
    bool returning=lan_lobby_relay() && r->in_room && r->room_state==RELAY_ROOM_RETURNING;
    static bool was_home;
    bool home=idle && !returning && online_page==OnlinePage::Home;
    if (was_home!=home) { online_focus=true; was_home=home; }
    bool create=online_page==OnlinePage::Private || online_page==OnlinePage::Create;
    bool options=online_page==OnlinePage::Options;
    bool back=!g_chat_open && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId) &&
              !ImGui::GetIO().WantTextInput &&
              (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false) || ImGui::IsKeyPressed(ImGuiKey_Escape,false));
    const char* title=!idle || returning?"Race Room":options?"Race Settings":create?
        (online_page==OnlinePage::Private?"Create Private Room":"Create Open Room"):
        online_page==OnlinePage::Local?"Local Network":online_page==OnlinePage::Direct?"Direct Connection":"Open Rooms";
    if (!home) online_frame(title,!idle?"The host starts the race when everyone is here.":
        options?"Choose a name and set the rules for races you host.":"Select an option or go back to Online.");
    ImGui::SetNextWindowPos({60,120},ImGuiCond_Always);
    ImGui::SetNextWindowSize({1160,490},ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg,IM_COL32(12,38,78,237));
    ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(32,94,158,255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(0,131,168,255));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(15,8));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(24,16));
    ImGui::Begin("Riders Rebuilt Online",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoMove|
        ImGuiWindowFlags_NoSavedSettings|(home?ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse:0));
    if (home) {
        ImGui::SetScrollY(0);
        online_home(v,r);
        ImGui::SetCursorScreenPos({995,542});
        if (ImGui::Button("Back to Offline",{195,43})) back=true;
    } else {
        static int last=-1;
        int current=idle?(int)online_page:100+(int)v->state;
        if (last!=current || online_focus) {
            ImGui::SetScrollY(0);
            ImGui::SetKeyboardFocusHere();
            last=current;
        }
        online_focus=false;
        if (idle && options) {
            ImGui::SetNextItemWidth(380);
            ImGui::BeginDisabled(v->state!=LAN_IDLE);
#ifdef __SWITCH2__
            ImGui::Text("Your name: %s",g_settings.online_name[0]?g_settings.online_name:"Choose a name");
            if (ImGui::Button("Change name")) ImGui::OpenPopup("Your online name");
            if (ImGui::BeginPopupModal("Your online name",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::Text("%s",g_settings.online_name);
                const char* keys="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
                for (int i=0;keys[i];i++) {
                    ImGui::PushID(i); char label[2]={keys[i],0};
                    if (ImGui::Button(label,ImVec2(48,40))) {
                        size_t n=strlen(g_settings.online_name);
                        if (n<20) { g_settings.online_name[n]=keys[i]; g_settings.online_name[n+1]=0; }
                    }
                    if (i%10!=9 && keys[i+1]) ImGui::SameLine();
                    ImGui::PopID();
                }
                if (ImGui::Button("Delete")) { size_t n=strlen(g_settings.online_name); if(n) g_settings.online_name[n-1]=0; }
                ImGui::SameLine();
                if (ImGui::Button("Done")) { settings_apply(); ImGui::CloseCurrentPopup(); }
                ImGui::EndPopup();
            }
#elif defined(SR_PS5)
            ImGui::Text("Your name: %s", g_settings.online_name[0] ? g_settings.online_name : "Choose a name");
            {   /* the system keyboard (ps5/src/keyboard_ps5.c): it answers a few frames later */
                static int naming;
                if (!naming && ImGui::Button("Change name"))
                    naming = ps5_kbd_open(0, "Your online name", g_settings.online_name, 20);
                if (naming) {
                    char name[128];
                    int r = ps5_kbd_poll(naming, name, (int)sizeof name);
                    if (r) {
                        naming = 0;
                        if (r > 0 && name[0]) { lan_clean_name(g_settings.online_name, name); settings_apply(); }
                    }
                }
            }
#elif defined(__SWITCH__)
            ImGui::Text("Your name: %s",g_settings.online_name[0]?g_settings.online_name:"Choose a name");
            if (ImGui::Button("Change name")) {
                SwkbdConfig kb;
                if (R_SUCCEEDED(swkbdCreate(&kb,0))) {
                    swkbdConfigMakePresetDefault(&kb);
                    swkbdConfigSetHeaderText(&kb,"Your online name");
                    swkbdConfigSetInitialText(&kb,g_settings.online_name);
                    swkbdConfigSetStringLenMax(&kb,20);
                    char name[128]={0};
                    if (R_SUCCEEDED(swkbdShow(&kb,name,sizeof name))) { lan_clean_name(g_settings.online_name,name); settings_apply(); }
                    swkbdClose(&kb);
                }
            }
#else
            if (ImGui::InputTextWithHint("Your name","Choose a name",g_settings.online_name,sizeof g_settings.online_name,ImGuiInputTextFlags_CharsNoBlank)) settings_apply();
            static bool typing;
            bool want=ImGui::IsItemActive();
            if (want!=typing) { if (want) SDL_StartTextInput(); else SDL_StopTextInput(); typing=want; }
#endif
            ImGui::EndDisabled();
            if (v->state == LAN_IDLE) {
                int seats = lan_room_limit();
                ImGui::SetNextItemWidth(260);
                if (ImGui::SliderInt("Room size when hosting", &seats, 2, LAN_MAX_PLAYERS, "%d players",
                                     ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput))
                    lan_set_room_limit(seats);
                if (check("CPU racers", &g_settings.online_cpus, "Fill empty places with computer racers. With five or more players, empty places are always filled.")) settings_apply();
                if (check("100-ring capsules", &g_settings.online_ring_capsules, "On: the gold capsules that give 100 rings are on the course. Off: they are removed (the air capsules stay). If you host, this applies to the whole room.")) settings_apply();
            }
            if (v->state == LAN_IDLE && ImGui::TreeNode("Gameplay settings")) {
                ImGui::TextWrapped("If you host, these rules apply to everyone until the room closes.");
                if (check("Riders Rebuilt", &g_settings.ring_cap_999, "999 rings and gear levels 4 and 5.")) settings_apply();
                ImGui::BeginDisabled(!g_settings.ring_cap_999);
                if (check("Ring Replenish", &g_settings.ring_replenish, "Super Sonic gains rings from air rewards.")) settings_apply();
                if (check("25-ring boost", &g_settings.emerald_boost_25, "With the Chaos Emerald a boost costs 25 rings. Off: 40 rings.")) settings_apply();
                if (check("Start with 60 rings", &g_settings.emerald_start_60, "With the Chaos Emerald a race starts with 60 rings. Off: 30 rings online.")) settings_apply();
                if (check("Limit Break Super Sonic", &g_settings.super_classic, "Off: balanced Super Sonic for fair races. On: the overpowered one from v0.9.0, for fun; pick its parts below.")) settings_apply();
                limit_break_parts();
                if (check("Super Sonic flight (experimental)", &g_settings.super_flight, "Use the flying pose while riding.")) settings_apply();
                ImGui::EndDisabled();
                if (check("Auto Spin on this device", &g_settings.auto_spin, "Assist this controller in spin sections when the room enables Riders Rebuilt.")) settings_apply();
                ImGui::TextUnformatted("Hold to boost follows the host. Super Sonic only gets it with Limit Break.");
                ImGui::TreePop();
            }
            char clean[LAN_NAME];
            lan_clean_name(clean,g_settings.online_name);
            if (!clean[0]) ImGui::TextWrapped("Enter a name to continue.");
            ImGui::BeginDisabled(!clean[0]);
            if (ImGui::Button("Continue to Online",{250,48})) back=true;
            ImGui::EndDisabled();
        }
        if (idle && create && !returning) {
            bool priv=online_page==OnlinePage::Private;
            ImGui::TextWrapped("%s",priv?"Only players with your ten-digit code can join.":"Your room will be listed in Open Rooms.");
            int seats=lan_room_limit();
            ImGui::SetNextItemWidth(420);
            if (ImGui::SliderInt("Room size",&seats,2,LAN_MAX_PLAYERS,"%d players",
                                 ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_NoInput)) lan_set_room_limit(seats);
            ImGui::Text("Host: %s",g_settings.online_name);
            ImGui::BeginDisabled(!lan_lobby_relay() || r->state!=RELAY_ONLINE);
            if (ImGui::Button(priv?"Get room code":"Open room",{260,50})) lan_lobby_relay_create(!priv);
            ImGui::EndDisabled();
            if (r->error[0]) ImGui::TextWrapped("%s",r->error);
        } else if (returning || (!idle && lan_lobby_relay()) || (idle && online_page==OnlinePage::Browse))
            server_lobby(v,focus_start);
        else if (!options && (online_page==OnlinePage::Direct || (!idle && v->inet))) internet_lobby(v,focus_start);
        else if (!options && idle) {
            ImGui::BeginDisabled(!g_settings.online_name[0]);
            if (ImGui::Button("Host a race")) { settings_apply(); lan_lobby_host(g_settings.online_name); }
            heading("Races on your network");
            if (!v->count) ImGui::TextWrapped("Searching... Ask the other player to choose Host a race. Guest Wi-Fi may block discovery.");
            for (int i=0;i<v->count;i++) {
                const LanFound& f=v->found[i]; ImGui::PushID(i);
                ImGui::Text("%s's race  %d/%d",f.name,f.players,f.max_players); ImGui::SameLine();
                ImGui::BeginDisabled(!f.open || !f.compatible);
                if (ImGui::Button("Join")) { settings_apply(); lan_lobby_join(f.ip,g_settings.online_name); }
                ImGui::EndDisabled();
                if (!f.compatible) ImGui::TextWrapped("Install the same Online Beta on both devices.");
                ImGui::PopID();
            }
            /* Fallback when the network hides rooms (some routers drop console broadcasts): type the host's address. */
            static char typed[48];
            if (ImGui::Button("Join by address")) {
                const char* dot=v->my_ip[0]?strrchr(v->my_ip,'.'):nullptr; /* start with this network's first three numbers */
                if (dot) snprintf(typed,sizeof typed,"%.*s",(int)(dot-v->my_ip+1),v->my_ip); else typed[0]=0;
                ImGui::OpenPopup("Host's address");
            }
            if (ImGui::BeginPopupModal("Host's address",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::TextWrapped("Type the address shown on the host's screen.");
                ImGui::Text("%s_",typed);
                const char* keys="123456789.0";
                for (int i=0;keys[i];i++) {
                    ImGui::PushID(1000+i); char label[2]={keys[i],0};
                    if (ImGui::Button(label,ImVec2(64,48))) { size_t n=strlen(typed); if (n<15) { typed[n]=keys[i]; typed[n+1]=0; } }
                    if (i%3!=2 && keys[i+1]) ImGui::SameLine();
                    ImGui::PopID();
                }
                ImGui::SameLine();
                if (ImGui::Button("Delete",ImVec2(100,48))) { size_t n=strlen(typed); if (n) typed[n-1]=0; }
                if (ImGui::Button("Join",ImVec2(100,48))) { settings_apply(); lan_lobby_join(typed,g_settings.online_name); ImGui::CloseCurrentPopup(); }
                ImGui::SameLine();
                if (ImGui::Button("Cancel",ImVec2(100,48))) ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
            ImGui::EndDisabled();
        } else if (!idle) {
            for (int i=0;i<v->players;i++) ImGui::Text("Player %d: %s",i+1,v->names[i]);
            if (v->state==LAN_HOSTING) {
                if (v->players<2) ImGui::TextWrapped("Waiting for a player to join...");
                if (v->players<2 && v->my_ip[0]) ImGui::TextWrapped("If they can't see your race, they can choose Join by address and type: %s",v->my_ip);
                ImGui::BeginDisabled(v->players<2);
                if (focus_start) ImGui::SetKeyboardFocusHere();
                if (ImGui::Button("Start race")) lan_lobby_start();
                ImGui::EndDisabled();
            } else ImGui::TextWrapped(v->state==LAN_JOINING?"Joining the race...":"Waiting for the host to start...");
            if (v->state!=LAN_STARTING && ImGui::Button("Leave race")) lan_lobby_leave();
        }
    }
    if (v->state!=LAN_STARTING && !home) {
        if (v->error[0]) ImGui::TextWrapped("%s",v->error);
        if (idle && !returning && ImGui::Button(options && !g_settings.online_name[0]?"Back to Offline":"Back")) back=true;
    }
    if (back && !v->ready && v->state!=LAN_STARTING) {
        if (idle && options) {
            lan_clean_name(g_settings.online_name,g_settings.online_name);
            settings_apply();
#if !defined(__SWITCH__) && !defined(__SWITCH2__)
            SDL_StopTextInput();
#endif
        }
        if (home && r->searching) lan_lobby_relay_quick(0);
        else if (home || (idle && options && !g_settings.online_name[0])) {
            lan_lobby_leave(); lan_lobby_close(); online_lobby_finish(nullptr,nullptr,nullptr);
        } else {
            if (!idle || returning || !server) lan_lobby_leave();
            online_page=relay_default_server()[0]?OnlinePage::Home:OnlinePage::Local;
            online_focus=true;
        }
    }
    if (v->ready) {
        rt_log("[lobby] starting with %d players",v->players);
        const char* spec=v->inet?(v->me==0?"inet:host":"inet:join"):(v->me==0?"lan:host":"lan:join");
        const char* name=lan_lobby_local_name();
        const char* peer=v->me!=0?v->names[0]:v->players==2?v->names[1]:"the other players";
        lan_lobby_handoff();
        lan_lobby_close(); online_loading_set(1); online_lobby_finish(spec,name,peer);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
}

extern "C" int netplay_returning(const char** why);
/* an online session ended: the game walks back to the main menu behind this */
void returning_screen() {
    const char* why = "";
    netplay_returning(&why);
    ImDrawList* dl=ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(0,0),ImVec2(OVERLAY_W,OVERLAY_H),IM_COL32(0,0,0,255));
    const char* title="Returning to main menu";
    ImVec2 size=ImGui::CalcTextSize(title);
    dl->AddText(ImVec2((OVERLAY_W-size.x)/2,320),IM_COL32(255,255,255,255),title);
    size=ImGui::CalcTextSize(why);
    dl->AddText(ImVec2((OVERLAY_W-size.x)/2,360),IM_COL32(255,150,150,255),why);
}

void loading_screen() {
    ImDrawList* dl=ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(0,0),ImVec2(OVERLAY_W,OVERLAY_H),IM_COL32(0,0,0,255));
    const char* title="Loading online multiplayer";
    ImVec2 size=ImGui::CalcTextSize(title);
    dl->AddText(ImVec2((OVERLAY_W-size.x)/2,320),IM_COL32(255,255,255,255),title);
    char progress[128]; const char* peer=getenv("SR_NET_PEER");
    snprintf(progress,sizeof progress,"Getting ready with %s...",peer&&*peer?peer:"the other players");
    size=ImGui::CalcTextSize(progress);
    dl->AddText(ImVec2((OVERLAY_W-size.x)/2,360),IM_COL32(180,190,210,255),progress);
}

/* ---- The menu panel, in the manner of the Switch's Ultrahand / Tesla overlays (user, 2026-12-10): a see-through
 * black panel down the left side with the game still visible beside it, a title with a clock, one list per page,
 * the selected item's explanation and the buttons at the bottom. Home lists the pages; A opens one, B goes back
 * (and closes from Home), L / R step through the pages. ---- */
constexpr float kPanelW =
#ifdef SR_PHONE
    640.0f;  /* fingers need wider rows */
#else
    520.0f;
#endif
int g_focus_home = -1;    /* Home row to put the cursor on (after B from a page) */
bool g_page_entered;      /* the page was just opened: cursor on its first item, scrolled to the top */

void tab_audio();
void tab_report();
void tab_music();
void tab_saves();
struct Page {
    const char* name;
    const char* about;
    void (*draw)();
};
/* Home and L / R use the same ordered list of page indices */
const Page kPages[] = {{"Picture", "Graphics quality, resolution, lighting, shadows and colours", tab_display},
                       {"Frame rate", "How many pictures a second, and the counter", tab_performance},
                       {"Controls", "Buttons, sticks and controllers", tab_controls},
                       {"Game rules", "Riders Rebuilt rules, Chaos Emerald", tab_gameplay},
                       {"Cheats", "Infinite air, infinite rings and more, for offline races", tab_cheats},
                       {"Mods", "Textures, characters and gear, stages: turn them on or off", tab_mods},
                       {"About", "Version and updates", tab_about},
                       {"Sound", "Volume of music, sound effects and voices", tab_audio},
                       {"Report a problem", "Save a bug report, a screenshot or a frame rate report", tab_report},
                       {"Music", "Your own songs and song packs, for each stage and menu", tab_music},
                       {"Leaderboards", "Upload your Time Attack times to the website", tab_leaderboards},
                       {"Saves", "Import a downloaded save, for example a 100% save", tab_saves},
                       {"Running Gear", "Every character's Running Gear: on or off, how it plays, camera", tab_running_shoes},
                       {"Achievements", "What you can earn and what you have", tab_achievements}};
constexpr int kNPages = (int)(sizeof kPages / sizeof kPages[0]);
constexpr int kHomeOrder[] = {0, 7, 9, 1, 2, 3, 4, 12, 5, 13, 10, 11, 8, 6};  /* Cheats, then Running Shoes, right after Game rules */
constexpr int kNHome = (int)(sizeof kHomeOrder / sizeof kHomeOrder[0]);
constexpr bool valid_home_order() {
    bool seen[kNPages] = {};
    for (int page : kHomeOrder) {
        if (page < 0 || page >= kNPages || seen[page]) return false;
        seen[page] = true;
    }
    return kNHome == kNPages;
}
static_assert(valid_home_order(), "Home must list every settings page exactly once");

/* the buttons of the device in use, for the footer and the start-up tip */
#if defined(__SWITCH__)
#define BTN_OK "A"
#define BTN_BACK "B"
#define BTN_PAGE "L / R"
#define BTN_MENU "Hold  -  (Minus)"
#define BTN_SKIP "Press A or +"
#define BTN_QUIT "X"
#elif defined(SR_PHONE)
#define BTN_OK "Tap"
#define BTN_BACK "Back"
#define BTN_PAGE "LB / RB"
#define BTN_MENU "Tap the menu button, or hold Back / Select on a controller"
#define BTN_SKIP "Tap the screen, or press A / Start"
#define BTN_QUIT "X"
#else
#define BTN_OK "A / Enter"
#define BTN_BACK "B / Esc"
#define BTN_PAGE "LB RB / Q E"
#define BTN_MENU "Hold F1 on the keyboard, or Back / View on a controller"
#define BTN_SKIP "Press A / Start, or Enter"
#define BTN_QUIT "X"
#endif

/* what the game's X button is on this device (the quit shortcut), for the footer */
const char* quit_button_name() {
#if defined(__SWITCH__)
    return BTN_QUIT;
#else
    static char name[48];
    const char *gc, *key, *pad;
    if (!input_map_row(2, &gc, &key, &pad)) return BTN_QUIT;  /* row 2 = X */
#if defined(SR_PHONE)
    snprintf(name, sizeof name, "%s", pad);
#else
    snprintf(name, sizeof name, "%s / %s", pad, key);
#endif
    return name;
#endif
}

/* a Home row: label left, value right */
bool row(const char* label, const char* value, const char* tip = nullptr, bool focus = false) {
    return base_row(label, value, kAccent, tip, 0, 22.0f, focus);
}

/* The quit confirmation, inside the panel like every other page (user, 2026-12-10: the centred dialog was "the old
 * one"). Cancel is selected first; B also cancels (overlay input: g_quit_popup). */
bool g_quit_enter;
extern "C" int netplay_online_place(void);
extern "C" void netplay_online_exit(void);
void quit_confirm() {
    if (g_leave_popup) {
        heading("Return to the main menu?");
        const int place = netplay_online_place();
        note(place == 2 ? "You will be disconnected from this race. The others carry on without you."
                        : "You will leave this room. It stays open for the others.");
        ImGui::Spacing();
        const bool first = g_quit_enter;
        g_quit_enter = false;
        if (row("Cancel", BTN_BACK, "Stay in the room.", first)) {
            g_quit_popup = g_leave_popup = false;
            g_focus_home = -2;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
        if (row("Leave", "", "Disconnect and go back to the main menu.")) {
            g_quit_popup = g_leave_popup = false;
            close_menu();
            netplay_online_exit();
        }
        ImGui::PopStyleColor();
        return;
    }
    heading("Quit Sonic Riders?");
    note("Progress since your last save in the game is lost.");
    ImGui::Spacing();
    const bool first = g_quit_enter;
    g_quit_enter = false;
    if (row("Cancel", BTN_BACK, "Go back to the menu.", first)) {
        g_quit_popup = false;
        g_focus_home = -2;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
    if (row("Quit", "", "Close Sonic Riders now.")) {
        g_quit_popup = false;
        close_menu();
        g_quit_request = 1;
    }
    ImGui::PopStyleColor();
}

/* Music (music.c): your own songs for each stage and menu, how often each plays, shuffle. Changes are saved at once
 * (music.ini next to settings.ini) and apply the next time that music starts. Categories 0-15 are the stages, then
 * the menus. Two views: the list of stages and menus, then one of them (g_music_cat). */
extern "C" {
int music_cat_count(void);
int music_cat_is_menu(int c);
const char* music_cat_name(int c);
int music_songs(int c);
const char* music_song_title(int c, int i);
const char* music_song_pack(int c, int i);
int music_song_weight(int c, int i);
void music_set_song_weight(int c, int i, int w);
int music_shuffle(int c);
void music_set_shuffle(int c, int on);
int music_original(int c);
void music_set_original(int c, int w);
int music_fixed(int c);
void music_set_fixed(int c, int i);
int music_chance(int c, int i);
const char* music_off_reason(void);
int platform_open_music(void);  /* platform_host.c: Android's "add songs" screen */
}
int g_music_cat = -1;   /* the stage or menu shown, -1 the list */
int g_music_focus = -1; /* list row to put the cursor on after "All stages and menus" */
/* one song: A steps through Off, Rare, Normal, Often; the value shows the word and its chance */
static bool how_often_row(const char* label, int w, int chance, int* out) {
    static const char* const words[4] = {"Off", "Rare", "Normal", "Often"};
    char value[48];
    if (w) snprintf(value, sizeof value, "%s  %d%%", words[w & 3], chance);
    else snprintf(value, sizeof value, "Off");
    const bool hit = base_row(label, value, w ? kAccent : kDim, "How often this song plays. Press " BTN_OK " to change: Off, Rare, Normal, Often. "
                              "The number is its chance in each race.", 0, 16.0f);
    if (hit) *out = (w + 1) & 3;
    return hit;
}
/* a song name for a row: cut to "..." so it never runs into the value at the right (reserve: that value's room) */
static void song_label(char* out, size_t n, const char* title, float reserve, const char* id, int i) {
    const float room = ImGui::GetContentRegionAvail().x - reserve - 24.0f;
    std::string t = title;
    if (ImGui::CalcTextSize(t.c_str()).x > room) {
        while (t.size() > 1 && ImGui::CalcTextSize((t + "...").c_str()).x > room) {
            t.pop_back();
            while (!t.empty() && ((unsigned char)t.back() & 0xC0) == 0x80) t.pop_back();  /* whole UTF-8 letters */
        }
        while (!t.empty() && t.back() == ' ') t.pop_back();
        t += "...";
    }
    snprintf(out, n, "%s##%s%d", t.c_str(), id, i);
}
extern "C" {
const char* save_import_result(void);  /* save_import.c: what this start imported from saves/import */
const char* platform_save_path(void);
int platform_open_save_import(void);   /* platform_host.c: Android's Import save screen */
}
/* Import save (user, 2026-12-11): a downloaded Sonic Riders (USA) save onto this device's memory card */
void tab_saves() {
    if (const char* r = save_import_result()) {
        heading("Imported when the game started");
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(r);
        ImGui::PopTextWrapPos();
    }
    heading("Import a save");
#if defined(__ANDROID__)
    if (row("Import save", ">", "Pick a Sonic Riders (USA) save from your phone: a .gci or .gcs file, or a whole memory "
                                "card (.raw). The game restarts to put it in. Your old memory card is kept as a backup."))
        platform_open_save_import();
    note("Only the Sonic Riders save is replaced (game data, and ghost data if the file has it). Online races always "
         "use their own save.");
#elif defined(_WIN32)
    note("Close the game, open the launcher and press Import save on the Play page. It also works for a Switch SD "
         "card in this PC. Your old memory card is kept as a backup.");
#else
    char dir[1024], text[1400];
    snprintf(dir, sizeof dir, "%s", platform_save_path());
    char* cut = strrchr(dir, '/');
    if (cut) *cut = 0; else snprintf(dir, sizeof dir, "saves");
    snprintf(text, sizeof text,
             "Copy the save file (.gci, .gcs or a memory card .raw, Sonic Riders USA) into\n%s/import/\nand start the "
             "game again: it goes onto the memory card. Your old card is kept as a backup. A PC can do it for a Switch "
             "SD card: the launcher's Import save button.", dir);
    note(text);
#endif
}

void tab_music() {
    const int ncat = music_cat_count();
    int with_songs = 0;
    for (int c = 0; c < ncat; c++) with_songs += music_songs(c) > 0;
    if (const char* why = music_off_reason()) {
        warn(why);
        ImGui::Spacing();
    }
    if (g_music_cat >= 0 && (g_music_cat >= ncat || !music_songs(g_music_cat))) g_music_cat = -1;
    if (g_page_entered) g_music_cat = -1;
    {  /* SR_TEST_MUSIC=<category 1-19>[:step] (tests): open that stage or menu; "step": one press on its first song */
        static bool tested;
        const char* t = tested ? nullptr : getenv("SR_TEST_MUSIC");
        tested = true;
        if (t && atoi(t) >= 1 && atoi(t) <= ncat && music_songs(atoi(t) - 1)) {
            g_music_cat = atoi(t) - 1;
            if (strstr(t, ":step")) music_set_song_weight(g_music_cat, 0, (music_song_weight(g_music_cat, 0) + 1) & 3);
        }
    }
    if (g_music_cat < 0) {
#if defined(__ANDROID__)
        heading("Your own songs");
        if (row("Add songs", ">", "Choose songs from your phone (MP3, OGG, FLAC, WAV or ADX) for a stage or a menu. "
                                  "New songs play after you close the game and start it again."))
            platform_open_music();
        if (!with_songs) {
            note("No songs added yet. No songs come with the game: add music you own or downloaded yourself.");
            music_packs();
            return;
        }
#endif
        if (!with_songs) {
            heading("Your own songs");
#if defined(_WIN32)
            note("No songs added yet. Close the game, open the launcher and choose Custom Music: drop your songs on a "
                 "stage there. No songs come with the game.");
#else
            char text[420];
            snprintf(text, sizeof text,
                     "No songs added yet. Copy your songs (MP3, OGG, FLAC, WAV or ADX) into a stage's folder in\n%s/My Music/music/\n"
                     "(for example \"01 Metal City\" or \"Main menu\"), then start the game again. No songs come with the game.",
                     platform_mods_dir());
            note(text);
#endif
            music_packs();
            return;
        }
        for (int group = 0; group < 2; group++) {
            bool any = false;
            for (int c = 0; c < ncat; c++) {
                const int n = music_songs(c);
                if (!n || music_cat_is_menu(c) != group) continue;
                if (!any) heading(group ? "Menus" : "Stages");
                any = true;
                char label[96], value[64];
                snprintf(label, sizeof label, "%s##cat%d", music_cat_name(c), c);
                snprintf(value, sizeof value, "%d song%s%s  >", n, n == 1 ? "" : "s", music_shuffle(c) ? ", shuffle" : "");
                if (row(label, value, "Choose which of your songs play here, and how often.", g_music_focus == c)) g_music_cat = c;
            }
        }
        g_music_focus = -1;
        ImGui::Spacing();
        note("Stages and menus without songs of yours play the game's own music. Changes apply the next time the music starts.");
        music_packs();
        return;
    }
    const int c = g_music_cat, n = music_songs(c);
    if (row("All stages and menus", "<", "Back to the list.")) {
        g_music_focus = c;
        g_music_cat = -1;
        return;
    }
    heading(music_cat_name(c));
    int sh = music_shuffle(c);
    if (check("Shuffle every race", &sh,
              "On: a new song each time, each as often as you set it, never the same one twice in a row. "
              "Off: always the one song you choose."))
        music_set_shuffle(c, sh);
    char label[220];
    int w;
    if (sh) {
        heading("How often each song plays");
        if (how_often_row("Original game song##orig", music_original(c), music_chance(c, -1), &w)) music_set_original(c, w);
        for (int i = 0; i < n; i++) {
            song_label(label, sizeof label, music_song_title(c, i), ImGui::CalcTextSize("Normal  100%").x, "song", i);
            if (how_often_row(label, music_song_weight(c, i), music_chance(c, i), &w)) music_set_song_weight(c, i, w);
        }
    } else {
        heading("The song that plays");
        const int fixed = music_fixed(c);
        if (radio("Original game song##orig", fixed < 0, "The game's own music.")) music_set_fixed(c, -1);
        for (int i = 0; i < n; i++) {
            song_label(label, sizeof label, music_song_title(c, i), ImGui::CalcTextSize("selected").x + 24.0f, "song", i);
            if (radio(label, fixed == i, "Always play this song here.")) music_set_fixed(c, i);
        }
    }
    ImGui::Spacing();
    if (!music_cat_is_menu(c) && n > 1)
        note("Tip: hold a direction on the D-pad while the race loads to pick song 1 to 4 yourself.");
}

void page_home() {
    char value[48];
    if (g_quit_popup) { quit_confirm(); return; }
    const bool quit_focus = g_focus_home == -2;  /* back from the quit confirmation */
    if (quit_focus) g_focus_home = -1;
    bool first = g_just_opened || g_page_entered;
    if (netplay_online_place()) {  /* only while in an online room or race: the way out */
        ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
        if (row("Return to Main Menu", "", "Leave this online room or race and go back to the main menu.")) {
            g_quit_popup = g_leave_popup = true;
            g_quit_enter = true;
        }
        ImGui::PopStyleColor();
    }
    if (row("Resume", BTN_BACK, "Close this menu and go back to the game.", first && g_focus_home < 0)) close_menu();
    for (int k = 0; k < kNHome; k++) {
        const int i = kHomeOrder[k];
        value[0] = 0;
        if (i == 0) snprintf(value, sizeof value, "%s", g_settings.screen == SCREEN_4_3 ? "4:3" : g_settings.screen == SCREEN_WIDE ? "16:9" : "Fit to screen");
        else if (i == 7) snprintf(value, sizeof value, "%d%%", g_settings.vol_master);
        else if (i == 5) snprintf(value, sizeof value, "%d", mods_count());
        else if (i == 9) {
            int songs = 0;
            for (int c = 0; c < music_cat_count(); c++) songs += music_songs(c);
            if (songs) snprintf(value, sizeof value, "%d song%s", songs, songs == 1 ? "" : "s");
        }
        else if (i == 3) snprintf(value, sizeof value, "%s", g_settings.ring_cap_999 ? "Riders Rebuilt" : "Original");
        else if (i == 1) snprintf(value, sizeof value, "%s", g_settings.framerate == FR_30 ? "30 fps" : g_settings.pc_fps > 0 ? "smoother" : g_settings.pc_fps < 0 ? "unlimited" : "60 fps");
        if (row(kPages[i].name, value[0] ? value : ">", kPages[i].about, g_focus_home == i)) {
            g_select_tab = i;  /* opened at the start of the next frame (settings_window) */
        }
    }
    g_focus_home = -1;
#if !(defined(__SWITCH__) && !defined(__SWITCH2__))  /* games on the Switch are closed from the HOME menu */
    ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
    if (row("Quit Game", "", "Close Sonic Riders. Progress since your last save in the game is lost.", quit_focus)) {
        g_quit_popup = true;
        g_quit_enter = true;
    }
    ImGui::PopStyleColor();
#endif
}

/* The handmade logo (logo_embed.c) decoded once and scaled down with an area filter to the asked width (tip screen, menu panel title)
 * (the overlay rasterizer samples the nearest texel). NULL when it cannot be read: the text title is drawn instead. */
extern "C" const unsigned char* sr_logo_png(size_t* size);
extern "C" unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* comp, int req_comp);
extern "C" void stbi_image_free(void* retval_from_stbi_load);
static ImTextureData* logo_texture(int tw) {
    static ImTextureData* cache[2];
    static int cache_w[2], failed;
    for (int i = 0; i < 2; i++)
        if (cache[i] && cache_w[i] == tw) return cache[i];
    if (failed) return nullptr;
    size_t n = 0;
    const unsigned char* png = sr_logo_png(&n);
    int w = 0, h = 0, comp = 0;
    unsigned char* src = n ? stbi_load_from_memory(png, (int)n, &w, &h, &comp, 4) : nullptr;
    if (!src || w <= 0 || h <= 0) {
        rt_log("[menu] Riders Rebuilt logo not readable (%zu bytes): text title instead", n);
        if (src) stbi_image_free(src);
        failed = 1;
        return nullptr;
    }
    const int th = (int)((double)h * tw / w + 0.5);
    const int slot = cache[0] ? 1 : 0;
    if (cache[slot]) { stbi_image_free(src); return cache[slot]; }  /* two sizes only */
    ImTextureData* tex = scaled_texture(src, w, h, tw, th);
    stbi_image_free(src);
    rt_log("[menu] Riders Rebuilt logo %dx%d shown as %dx%d", w, h, tw, th);
    cache[slot] = tex;
    cache_w[slot] = tw;
    return tex;
}

#ifdef SR_PHONE
/* the panel makes room for the buttons being moved (touch_android.c drags them); only this bar stays */
static void touch_bar() {
    ImGui::SetNextWindowPos(kTouchBarMin, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(kTouchBarMax.x - kTouchBarMin.x, kTouchBarMax.y - kTouchBarMin.y), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.86f));
    if (ImGui::Begin("touch buttons", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        int hidden = 0, can_hide = 0;
        const char* const name = touch_edit_selected(&hidden, &can_hide);
        if (name) ImGui::TextColored(kAccent, "%s%s", name, hidden ? "  (hidden)" : "");
        else ImGui::TextUnformatted("Drag a button to where you want it. Tap one to change it.");
        const float gap = ImGui::GetStyle().ItemSpacing.x, w = (ImGui::GetContentRegionAvail().x - 4.0f * gap) / 5.0f;
        const ImVec2 key(w, ImGui::GetContentRegionAvail().y);
        ImGui::BeginDisabled(!name);
        if (ImGui::Button("Smaller", key)) touch_edit_resize(-1);
        ImGui::SameLine();
        if (ImGui::Button("Bigger", key)) touch_edit_resize(1);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!name || !can_hide);
        if (ImGui::Button(hidden ? "Show###hide" : "Hide###hide", key)) touch_edit_hide();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Start over", key)) { touch_layout_set(TOUCH_STANDARD, 100, 100); touch_edit_begin(); }
        ImGui::SameLine();
        if (ImGui::Button("Done", key)) { touch_layout_save(); g_touch_edit = false; }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}
#endif

void settings_window() {
#ifdef SR_PHONE
    if (g_touch_edit) { touch_bar(); g_popup_shown = false; return; }
#endif
    ImGuiStyle& st = ImGui::GetStyle();
    /* the cursor's outline runs through the rainbow like Ultrahand's (12 steps a second: the picture is drawn in
     * software, only when it changes) */
    {
        float hue = (float)((platform_now_ns() / 83000000ull) % 48) / 48.0f, r, g, b;
        ImGui::ColorConvertHSVtoRGB(hue, 0.45f, 1.0f, r, g, b);
        st.Colors[ImGuiCol_NavCursor] = ImVec4(r, g, b, 1.0f);
    }
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(kPanelW, (float)OVERLAY_H), ImGuiCond_Always);
    if (g_just_opened) ImGui::SetNextWindowFocus();
    if (g_select_tab >= 0) {  /* SR_TEST_MENU, L / R */
        g_page = g_select_tab % kNPages;
        g_select_tab = -1;
        g_page_entered = true;
    }
    g_tab = g_page < 0 ? 0 : g_page;
    g_wrap = WRAP_NONE;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22, 16));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.86f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(1, 1, 1, 0.08f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(1, 1, 1, 0.10f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.30f, 0.66f, 1.00f, 0.35f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(1, 1, 1, 0.10f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(1, 1, 1, 0.16f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.30f, 0.66f, 1.00f, 0.40f));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1, 1, 1, 0.12f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.66f, 1.00f, 0.45f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.30f, 0.66f, 1.00f, 0.70f));
    ImGui::PushStyleColor(ImGuiCol_Separator, ImVec4(1, 1, 1, 0.20f));
    ImGui::PushStyleColor(ImGuiCol_CheckMark, kAccent);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, kAccent);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, ImVec4(0.55f, 0.80f, 1.00f, 1.0f));
    const int ncol = 15;
    const ImGuiWindowFlags fl = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar |
                                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (ImGui::Begin("Riders Rebuilt menu", nullptr, fl)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        /* ---- title, version, clock ---- */
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            float title_h;
            if (ImTextureData* logo = logo_texture(150)) {  /* the handmade logo as the title */
                const ImVec2 sz((float)logo->Width, (float)logo->Height);
                ImGui::Image(ImTextureRef((ImTextureID)(uintptr_t)logo), sz);
                title_h = sz.y;
            } else {
                ImGui::SetWindowFontScale(1.75f);
                ImGui::TextUnformatted("Riders");
                ImGui::SameLine(0, 7);
                ImGui::TextColored(kAccent, "Rebuilt");
                title_h = ImGui::GetTextLineHeight();
            }
            ImGui::SetWindowFontScale(0.80f);
            ImGui::PushStyleColor(ImGuiCol_Text, kNote);
            ImGui::TextUnformatted(g_build_version);
            ImGui::PopStyleColor();
            ImGui::SetWindowFontScale(1.0f);
            char clock[16] = "";
            time_t now = time(nullptr);
            if (struct tm* lt = localtime(&now)) strftime(clock, sizeof clock, "%a %H:%M", lt);
            const ImVec2 cs = ImGui::CalcTextSize(clock);
            const float right = p.x + ImGui::GetContentRegionAvail().x;
            const ImVec2 a(right - cs.x - 28.0f, p.y + (title_h - cs.y - 14.0f) * 0.5f), b2(right, a.y + cs.y + 14.0f);
            dl->AddRect(a, b2, IM_COL32(255, 255, 255, 150), (b2.y - a.y) * 0.5f, 0, 1.5f);
            dl->AddText(ImVec2(a.x + 14.0f, a.y + 7.0f), ImGui::GetColorU32(ImGuiCol_Text), clock);
        }
        ImGui::Spacing();
        /* ---- where we are ---- */
        if (g_page < 0) {
            ImGui::TextColored(kAccent, "Menu");
        } else {
            ImGui::PushItemFlag(ImGuiItemFlags_NoNavDefaultFocus, true);  /* a page opens with the cursor on its first option */
            /* A click on Back leaves the page: the name is taken first. Reading it after g_page became -1 used
             * kPages[-1] and crashed in the text formatter (user's crash, 2026-12-10: mouse click on "< Back"). */
            const char* const page_name = kPages[g_page].name;
            const bool back = ImGui::SmallButton("< Back");
            ImGui::PopItemFlag();
            ImGui::SameLine();
            ImGui::TextColored(kAccent, "%s", page_name);
            if (back) {
                g_focus_home = g_page;
                g_page = -1;
            }
        }
        ImGui::Separator();
        /* ---- the list ---- */
        const float foot = ImGui::GetTextLineHeightWithSpacing() * 5.0f + 14.0f;
        g_help_next = nullptr;
        ImGui::BeginChild("page", ImVec2(0, -foot), ImGuiChildFlags_NavFlattened);
        ImGuiWindow* const list = ImGui::GetCurrentWindow();
        if (const char* ts = getenv("SR_TEST_MENU_SCROLL")) ImGui::SetScrollY((float)atof(ts));  /* testing: page pictures */
        ImGui::SetWindowFontScale(1.08f);
#ifdef PIC_SCALE_SLIDER
        /* Never leave a paused camera running behind another settings page. */
        if (g_page != 0) render_pc_photo()->active = 0;
#endif
        if (g_page < 0) page_home();
        else {
            static int settle;
            if (g_page_entered) {
                ImGui::SetScrollY(0.0f);
                /* cursor on the page's first item that can take it (pages start with headings and labels, which a
                 * plain focus request would be lost on) */
                {
                    /* NavInitWindow wants the window that has the cursor (it asserts otherwise: a page opened
                     * straight at start-up crashed test builds). The panel and this list are one navigation area. */
                    ImGuiContext& g = *GImGui;
                    ImGuiWindow* here = ImGui::GetCurrentWindow();
                    if (!g.NavWindow || g.NavWindow->RootWindow != here->RootWindow) ImGui::FocusWindow(here);
                    if (g.NavWindow) ImGui::NavInitWindow(g.NavWindow, true);
                }
                settle = 3;
            }
            kPages[g_page].draw();
            /* a page whose first item is a slider: the cursor request also "grabs" it (no cursor shown, the D-pad
             * would drag it). Let go again, the cursor stays on it. */
            if (settle && --settle == 0 && ImGui::GetActiveID() && !ImGui::IsMouseDown(0)) ImGui::ClearActiveID();
        }
        g_page_entered = false;
#ifdef SR_PHONE
        touch_scroll();
#endif
        ImGui::EndChild();
        /* ---- the selected item's explanation, then the buttons ---- */
        ImGui::Separator();
        ImGui::BeginChild("help", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 4.0f), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNav);
        ImGui::PushStyleColor(ImGuiCol_Text, kNote);
        ImGui::SetWindowFontScale(0.88f);
        ImGui::TextWrapped("%s", g_help_next ? g_help_next : "");
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::TextColored(kAccent, BTN_BACK);
        ImGui::SameLine(0, 6);
        ImGui::TextUnformatted(g_page < 0 ? "Close" : "Back");
        ImGui::SameLine(0, 22);
        ImGui::TextColored(kAccent, BTN_OK);
        ImGui::SameLine(0, 6);
        ImGui::TextUnformatted("OK");
        if (g_page >= 0) {
            ImGui::SameLine(0, 22);
            ImGui::TextColored(kAccent, BTN_PAGE);
            ImGui::SameLine(0, 6);
            ImGui::TextUnformatted("Page");
        }
#if !(defined(__SWITCH__) && !defined(__SWITCH2__))
        if (!g_quit_popup) {
            ImGui::SameLine(0, 22);
            ImGui::TextColored(kAccent, "%s", quit_button_name());
            ImGui::SameLine(0, 6);
            ImGui::TextUnformatted("Quit");
        }
#endif
        g_just_opened = false;
        g_popup_shown = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        /* up from the first item goes to the last and down from the last to the first (user, 2026-12-10) */
        /* ImGui's own wrapping looks at this window's size, but the list scrolls inside a child: the cursor left
         * the visible rows without scrolling. Done here: an up / down press that found nothing further is sent
         * again from far below / above the list, which lands on its last / first item and scrolls to it. */
        if (!g_quit_popup) {
            ImGuiContext& g = *GImGui;
            ImGuiWindow* win = ImGui::GetCurrentWindow();
            if (g.NavWindow && g.NavWindow->RootWindow == win && g.NavLayer == ImGuiNavLayer_Main && ImGui::NavMoveRequestButNoResultYet() &&
                !(g.NavMoveFlags & ImGuiNavMoveFlags_Forwarded) && (g.NavMoveDir == ImGuiDir_Up || g.NavMoveDir == ImGuiDir_Down)) {
                ImRect r = g.NavWindow->NavRectRel[ImGuiNavLayer_Main];
                r.Min.y = r.Max.y = g.NavMoveDir == ImGuiDir_Up ? 100000.0f : -100000.0f;
                g.NavWindow->NavRectRel[ImGuiNavLayer_Main] = r;
                /* with the cursor on the Back button (outside the list) only the list's visible rows count, so the
                 * list is scrolled to its end / start first: the repeated press, a frame later, finds the real
                 * last / first row (user, 2026-12-10: wrapping broke on pages that scroll) */
                ImGui::SetScrollY(list, g.NavMoveDir == ImGuiDir_Up ? list->ScrollMax.y : 0.0f);
                ImGui::NavMoveRequestForward(g.NavMoveDir, g.NavMoveClipDir, g.NavMoveFlags | ImGuiNavMoveFlags_WrapY, g.NavMoveScrollFlags);
            }
        }
        /* the panel's right edge */
        dl->AddLine(ImVec2(kPanelW - 1.0f, 0), ImVec2(kPanelW - 1.0f, (float)OVERLAY_H), IM_COL32(255, 255, 255, 60));
    }
    ImGui::End();
    ImGui::PopStyleColor(ncol);
    ImGui::PopStyleVar(3);
}

/* ---- the start-up tip (user, 2026-12-10): a black screen when the game starts offline, saying how to open this
 * menu on the device in use. It cannot be skipped for 3 seconds; after that A / START (Enter, a tap) closes it, and
 * it closes by itself after 15 seconds. The game boots behind it and sees no buttons meanwhile. SR_NOTIP=1: none. */
constexpr uint64_t kTipLockNs = 3000000000ull, kTipEndNs = 15000000000ull;
uint64_t g_tip_from;  /* 0 = not decided, 1 = no tip (or closed), else when it began */
/* 0 = no tip, 1 = showing and locked, 2 = showing, may be skipped */
int tip_phase();
void tip_skip() {
    if (g_open || tip_phase() != 2) return;
    g_tip_from = 1;
    rt_log("[menu] start-up tip closed by the player");
}
bool tip_active() {
    if (g_tip_from == 0) {
        const char* e = getenv("SR_NOTIP");
        bool online = online_lobby_visible() || online_loading() || getenv("SR_NET") || netplay_in_session();
        g_tip_from = (e && *e && *e != '0') || online ? 1 : platform_now_ns();
    }
    if (g_tip_from <= 1) return false;
    if (g_open) return true;  /* the menu is open over it (user, 2026-12-24): it waits underneath */
    if (platform_now_ns() - g_tip_from < kTipEndNs) return true;
    g_tip_from = 1;  /* over: opening the menu later must not bring it back */
    return false;
}
/* the menu over the tip was closed: the tip is there again and may be skipped at once; its closing time starts anew */
void tip_menu_closed() {
    if (g_open && g_tip_from > 1) g_tip_from = platform_now_ns() - kTipLockNs;
}
int tip_phase() { return !tip_active() ? 0 : platform_now_ns() - g_tip_from < kTipLockNs ? 1 : 2; }
void tip_window() {
    /* with the menu open over it: only the logo, in the middle of the space beside the panel */
    const float mid = g_open ? (kPanelW + (float)OVERLAY_W) * 0.5f : (float)OVERLAY_W * 0.5f;
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)OVERLAY_W, (float)OVERLAY_H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 1));
    if (ImGui::Begin("tip", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
        auto centred = [](const char* text, float y, float scale, const ImVec4& col) {
            ImGui::SetWindowFontScale(scale);
            ImGui::SetCursorPos(ImVec2((OVERLAY_W - ImGui::CalcTextSize(text).x) * 0.5f, y));
            ImGui::TextColored(col, "%s", text);
            ImGui::SetWindowFontScale(1.0f);
        };
        if (ImTextureData* logo = logo_texture(500)) {  /* the handmade logo, drawn at its prepared size */
            const float x = mid - (float)logo->Width * 0.5f, y = 330.0f - (float)logo->Height;
            ImGui::GetWindowDrawList()->AddImage(ImTextureRef((ImTextureID)(uintptr_t)logo), ImVec2(x, y),
                                                 ImVec2(x + (float)logo->Width, y + (float)logo->Height));
        } else {
            ImGui::SetWindowFontScale(2.6f);
            const float w1 = ImGui::CalcTextSize("Riders").x, w2 = ImGui::CalcTextSize("Rebuilt").x;
            ImGui::SetCursorPos(ImVec2(mid - (w1 + w2 + 10.0f) * 0.5f, 250.0f));
            ImGui::TextUnformatted("Riders");
            ImGui::SameLine(0, 10);
            ImGui::TextColored(kAccent, "Rebuilt");
            ImGui::SetWindowFontScale(1.0f);
        }
        if (!g_open) {
            centred("Tip", 360.0f, 1.0f, kAccent);
            centred(BTN_MENU " to open the Riders Rebuilt menu.", 390.0f, 1.25f, ImVec4(1, 1, 1, 1));
            centred("Volume, display, controls and more are in there, at any time.", 432.0f, 1.0f, kNote);
            if (tip_phase() == 2) centred(BTN_SKIP " to continue", 560.0f, 1.0f, kAccent);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

/* ---- an update is being installed (update_check.c): the start-up logo on black, "Updating..." fading in and out, and a bar that shows how much is
 * really done (the maintainer, 2026-12-30). The game stands still meanwhile (render_gl.c update_loop), without sound; the menu cannot be opened. */
int update_key() {  /* what the picture shows, as one number: redrawn about 20 times a second for the fading */
    return update_screen(nullptr, nullptr, nullptr) ? 1 + (int)(platform_now_ns() / 50000000ull % 1000000ull) : 0;
}
void update_window() {
    char what = 'D', left[64] = "", right[64] = "";
    long long a = 0, b = 0;
    update_screen(&what, &a, &b);
    const float mid = (float)OVERLAY_W * 0.5f;
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)OVERLAY_W, (float)OVERLAY_H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 1));
    if (ImGui::Begin("updating", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                              ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (ImTextureData* logo = logo_texture(500)) {  /* where the start-up tip has it */
            const float x = mid - (float)logo->Width * 0.5f, y = 330.0f - (float)logo->Height;
            dl->AddImage(ImTextureRef((ImTextureID)(uintptr_t)logo), ImVec2(x, y), ImVec2(x + (float)logo->Width, y + (float)logo->Height));
        }
        /* slowly: from clear to faint and back in 2.4 s */
        const float t = (float)(platform_now_ns() % 2400000000ull) / 2.4e9f, glow = 0.25f + 0.75f * (0.5f + 0.5f * cosf(t * 6.2831853f));
        ImGui::SetWindowFontScale(1.9f);
        const char* word = "Updating...";
        ImGui::SetCursorPos(ImVec2(mid - ImGui::CalcTextSize(word).x * 0.5f, 408.0f));
        ImGui::TextColored(ImVec4(1, 1, 1, glow), "%s", word);
        ImGui::SetWindowFontScale(1.0f);
        const float x0 = mid - 280.0f, x1 = mid + 280.0f, y0 = 492.0f, y1 = 514.0f;
        const float part = b > 0 ? (float)((double)(a < b ? a : b) / (double)b) : what == 'I' ? 1.0f : 0.0f;  /* putting in place: a moment, still full */
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(255, 255, 255, 30), 11.0f);
        if (part > 0.0f) {  /* never narrower than its round ends */
            const float w = (x1 - x0) * part;
            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + (w < 22.0f ? 22.0f : w), y1), ImGui::GetColorU32(kAccent), 11.0f);
        }
        dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(255, 255, 255, 90), 11.0f, 0, 1.5f);
        if (what == 'D') {
            snprintf(left, sizeof left, "Downloading");
            if (b > 0) snprintf(right, sizeof right, "%.1f of %.1f MB   %d%%", (double)a / 1048576.0, (double)b / 1048576.0, (int)(part * 100.0f));
        } else if (what == 'B') {
            snprintf(left, sizeof left, "Building the new version");
            if (b > 0) snprintf(right, sizeof right, "%d%%", (int)(part * 100.0f));
        } else snprintf(left, sizeof left, "Installing");
        const float small = 1.25f, size = ImGui::GetFontSize() * small;
        dl->AddText(ImGui::GetFont(), size, ImVec2(x0 + 4.0f, y1 + 10.0f), ImGui::GetColorU32(kNote), left);
        dl->AddText(ImGui::GetFont(), size, ImVec2(x1 - 4.0f - ImGui::CalcTextSize(right).x * small, y1 + 10.0f), ImGui::GetColorU32(kNote), right);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void fps_counter() {
    if (!g_settings.show_fps || g_shown_fps10 < 0) return;
    char t[32];
    snprintf(t, sizeof t, "%d.%d FPS", g_shown_fps10 / 10, g_shown_fps10 % 10);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 ts = ImGui::CalcTextSize(t);
    dl->AddRectFilled(ImVec2(8, 8), ImVec2(24 + ts.x, 16 + ts.y + 4), IM_COL32(2, 10, 40, 190), 6.0f);
    dl->AddRect(ImVec2(8, 8), ImVec2(24 + ts.x, 16 + ts.y + 4), IM_COL32(50, 118, 255, 200), 6.0f);
    dl->AddText(ImVec2(16, 12), IM_COL32(255, 210, 46, 255), t);
}

static int g_conn_shown_key = -1;
static int conn_key_now() {  /* what the indicator shows, as one number; -1 = nothing */
    int rtt, delay, level, bars;
    if (g_settings.hide_connection || !netplay_connection(&rtt, &delay, &level, &bars)) return -1;
    int r = rtt < 0 ? 999 : (rtt + 2) / 5 * 5;  /* shown in steps of 5 ms: fewer redraws */
    if (r > 999) r = 999;
    return level | bars << 2 | (delay & 63) << 5 | r << 11;
}
#if PICTEST_UI
/* test builds: the number on the screen, and with the menu open the button to the next one */
void pictest_box() {
    const int now = g_settings.pic_test ? g_settings.pic_test : 1;
    ImGuiIO& io = ImGui::GetIO();
    char t[48];
    snprintf(t, sizeof t, "Picture test %d of %d", now, (int)PT_COUNT);
    if (!g_open) {
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        ImVec2 ts = ImGui::CalcTextSize(t);
        const float x = (io.DisplaySize.x - ts.x) * 0.5f, y = io.DisplaySize.y - ts.y - 14;
        dl->AddRectFilled(ImVec2(x - 10, y - 5), ImVec2(x + ts.x + 10, y + ts.y + 5), IM_COL32(2, 10, 40, 220), 6.0f);
        dl->AddText(ImVec2(x, y), IM_COL32(255, 210, 46, 255), t);
        return;
    }
    /* right half: the menu's picture is only kept up to date in its own column and there */
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.75f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::Begin("##pictest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::TextUnformatted(t);
    ImGui::TextUnformatted("The game restarts by itself.");
    if (ImGui::Button(now < PT_COUNT ? "Next picture test" : "Back to test 1", ImVec2(300, 64))) {
        g_settings.pic_test = now < PT_COUNT ? now + 1 : 1;
        settings_save();
        remove("pictest.running");
        platform_restart_online();
    }
    ImGui::End();
}
#endif
void connection_box() {
    int k = g_conn_shown_key;
    if (k < 0) return;
    int level = k & 3, bars = k >> 2 & 7, delay = k >> 5 & 63, rtt = k >> 11;
    ImU32 col = level == 3 ? IM_COL32(70, 220, 90, 255) : level == 2 ? IM_COL32(255, 205, 40, 255) : IM_COL32(255, 70, 60, 255);
    char t[48];
    if (rtt >= 999) snprintf(t, sizeof t, "-- ms  %df", delay);
    else snprintf(t, sizeof t, "%d ms  %df", rtt, delay);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 ts = ImGui::CalcTextSize(t);
    float y = g_settings.show_fps && g_shown_fps10 >= 0 ? 16 + ts.y + 12 : 8;  /* under the frame counter */
    float w = 4 * 7 + 10 + ts.x + 16, h = ts.y + 12;
    dl->AddRectFilled(ImVec2(8, y), ImVec2(8 + w, y + h), IM_COL32(2, 10, 40, 190), 6.0f);
    dl->AddRect(ImVec2(8, y), ImVec2(8 + w, y + h), IM_COL32(50, 118, 255, 200), 6.0f);
    for (int i = 0; i < 4; i++) {  /* four bars, rising */
        float bh = (h - 10) * (i + 1) / 4.0f, x = 16 + i * 7.0f;
        dl->AddRectFilled(ImVec2(x, y + h - 5 - bh), ImVec2(x + 5, y + h - 5), i < bars ? col : IM_COL32(90, 100, 130, 160));
    }
    dl->AddText(ImVec2(16 + 4 * 7 + 6, y + 6), IM_COL32(255, 255, 255, 255), t);
}

/* Stage voting at Track Select (netplay.c vote_frame): every player picks with Left / Right and A on their own
 * controller; the panel sits over the game's description line, under the track pictures. */
/* stage numbers 1-16: Metal City 1, Night Chase 9, Ice Factory 11, Babylon Guardian 15, SEGA Illusion 16 seen on
 * Track Select (2026-11-28); 10, 12, 13, 14 follow the same pairs [likely] */
static const char* const k_vote_tracks[16] = {"Metal City", "Splash Canyon", "Egg Factory", "Green Cave",
                                              "Sand Ruins", "Babylon Garden", "Digital Dimension", "SEGA Carnival",
                                              "Night Chase", "Red Canyon", "Ice Factory", "White Cave",
                                              "Dark Desert", "Sky Road", "Babylon Guardian", "SEGA Illusion"};
static int g_vote_shown_key = -1;
void vote_box() {
    int secs, cursor, mine, result, votes[LAN_MAX_PLAYERS], players, me;
    if (g_vote_shown_key < 0 || !netplay_vote(&secs, &cursor, &mine, &result, votes, LAN_MAX_PLAYERS, &players, &me)) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    char head[96], line[96];
    if (result >= 1 && result <= 16) snprintf(head, sizeof head, "Next track: %s", k_vote_tracks[result - 1]);
    else snprintf(head, sizeof head, "Vote for the next track  (%d s)", secs);
    if (result) snprintf(line, sizeof line, "Your vote: %s", mine ? k_vote_tracks[mine - 1] : "none");
    else snprintf(line, sizeof line, "<  %s  >   %s", k_vote_tracks[cursor - 1], mine == cursor ? "your vote" : "A: vote");
    float w = 760, x0 = (OVERLAY_W - w) * 0.5f, fs = ImGui::GetFontSize() * 1.4f, lh = fs + 8;
    float h = 20 + lh * (2 + (players + 1) / 2);
    float y0 = OVERLAY_H - std::max(200.0f, h + 8.0f);
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(2, 10, 40, 220), 8.0f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(50, 118, 255, 230), 8.0f, 0, 2.0f);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(x0 + 16, y0 + 10), IM_COL32(255, 210, 46, 255), head);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(x0 + 16, y0 + 10 + lh), IM_COL32(255, 255, 255, 255), line);
    for (int p = 0; p < players && p < LAN_MAX_PLAYERS; p++) {
        char t[64];
        snprintf(t, sizeof t, "P%d%s: %s", p + 1, p == me ? " (you)" : "", votes[p] >= 1 && votes[p] <= 16 ? k_vote_tracks[votes[p] - 1] : "...");
        dl->AddText(ImGui::GetFont(), fs, ImVec2(x0 + 16 + (p % 2) * (w / 2), y0 + 10 + lh * (2 + p / 2)),
                    votes[p] ? IM_COL32(120, 230, 140, 255) : IM_COL32(170, 180, 200, 255), t);
    }
}

void banner_box() {
    const bool error = g_banner[0] != 0;
    const char* message = error ? g_banner : g_join_notice;
    if (!message[0]) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 ts = ImGui::CalcTextSize(message, nullptr, false, OVERLAY_W - 160.0f);
    float x0 = (OVERLAY_W - ts.x) * 0.5f - 20, y0 = 40;
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + ts.x + 40, y0 + ts.y + 24),
                      error ? IM_COL32(60, 6, 10, 225) : IM_COL32(12, 24, 62, 225), 8.0f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + ts.x + 40, y0 + ts.y + 24),
                error ? IM_COL32(255, 80, 80, 230) : IM_COL32(90, 145, 255, 230), 8.0f, 0, 2.0f);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x0 + 20, y0 + 12), IM_COL32(255, 240, 240, 255), message,
                nullptr, OVERLAY_W - 160.0f);
}

void close_room_chat() {
    g_chat_open = g_chat_send_requested = false;
    g_chat_notice_until.store(0);
    g_gate = true;
#if !defined(__SWITCH__) && !defined(__SWITCH2__)
    if (g_chat_ime) SDL_StopTextInput();
    g_chat_ime = false;
#endif
}

bool queue_room_chat(const char* text) {
    if (!text[strspn(text, " \t")]) return false;
    std::lock_guard<std::mutex> lock(g_chat_lock);
    if (g_chat_room.load() != g_chat_view_room || g_chat_pending[0]) return false;
    snprintf(g_chat_pending, sizeof g_chat_pending, "%s", text);
    g_chat_status[0] = 0;
    return true;
}

void append_chat_key(char key) {
    const size_t len = strlen(g_chat_draft);
    if (len >= ROOM_CHAT_BYTES) return;
    g_chat_draft[len] = key;
    g_chat_draft[len + 1] = 0;
}

void erase_chat_key() {
    size_t len = strlen(g_chat_draft);
    if (!len) return;
    do { --len; } while (len && (g_chat_draft[len] & 0xc0) == 0x80);
    g_chat_draft[len] = 0;
}

#if !defined(__SWITCH__) && !defined(__SWITCH2__)
bool room_chat_input(bool focus) {
    /* user (2026-12-16): after sending, typing goes on in the box (Enter ends the field's editing in ImGui,
     * so it is focused again the next frame) */
    static bool refocus = false;
#ifdef __ANDROID__
    (void)focus;
    refocus = false;
#else
    if (focus || refocus) ImGui::SetKeyboardFocusHere();
    refocus = false;
#endif
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 64);
    const bool send = ImGui::InputTextWithHint("##RoomMessage", "Message the room", g_chat_draft,
                                               sizeof g_chat_draft, ImGuiInputTextFlags_EnterReturnsTrue);
    const bool active = ImGui::IsItemActive();
    if (active != g_chat_ime) {
        if (active) {
#ifdef __ANDROID__
            if (SDL_Window* win = SDL_GetKeyboardFocus()) {
                int w, h;
                SDL_GetWindowSize(win, &w, &h);
                const ImVec2 pos = ImGui::GetItemRectMin(), size = ImGui::GetItemRectSize();
                const SDL_Rect rect = {int(pos.x * w / OVERLAY_W), int(pos.y * h / OVERLAY_H),
                                       int(size.x * w / OVERLAY_W), int(size.y * h / OVERLAY_H)};
                SDL_SetTextInputRect(&rect);
            }
#endif
            SDL_StartTextInput();
        } else {
            SDL_StopTextInput();
        }
        g_chat_ime = active;
    }
    ImGui::SameLine();
    const bool sent = ImGui::Button("Send") || send;
    if (sent) refocus = true;
    return sent;
}
#endif

#ifndef __ANDROID__
void room_chat_keyboard() {
#if defined(__SWITCH__) || defined(__SWITCH2__)
    ImGui::SetNextItemOpen(true, ImGuiCond_Appearing);
#endif
    if (!ImGui::TreeNode("Keyboard")) return;
#if defined(__SWITCH__) || defined(__SWITCH2__)
    ImGui::TextWrapped("%s", g_chat_draft[0] ? g_chat_draft : "Type a message");
#endif
    static bool caps = false;
    static const char* rows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm", "!?.,'-"};
    for (const char* row : rows) {
        for (const char* key = row; *key; ++key) {
            if (key != row) ImGui::SameLine();
            char label[] = {caps && *key >= 'a' && *key <= 'z' ? (char)(*key - 'a' + 'A') : *key, 0};
            if (ImGui::Button(label, ImVec2(38, 0))) append_chat_key(label[0]);
        }
    }
    ImGui::Checkbox("Caps", &caps);
    ImGui::SameLine();
    if (ImGui::Button("Space (Y)", ImVec2(170, 0))) append_chat_key(' ');
    ImGui::SameLine();
    if (ImGui::Button("Backspace (X)")) erase_chat_key();
    ImGui::TreePop();
}
#endif

void room_chat_window() {
    if (!g_chat_open) return;
    const bool focus = g_chat_focus;
    const bool controller_send = g_chat_send_requested;
    g_chat_send_requested = false;
#if !defined(__ANDROID__) && !defined(__SWITCH__) && !defined(__SWITCH2__)
    const bool type_focus = g_chat_type_focus;
#endif
    g_chat_focus = g_chat_type_focus = false;
#ifdef __ANDROID__
    ImGui::SetNextWindowPos(ImVec2(108, 18), ImGuiCond_Always);
#else
    ImGui::SetNextWindowPos(ImVec2(26, OVERLAY_H - 28), ImGuiCond_Always, ImVec2(0, 1));
#endif
    ImGui::SetNextWindowSize(ImVec2(540, 0), ImGuiCond_Always);
    if (focus) ImGui::SetNextWindowFocus();
    ImGui::Begin("Room chat", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    ChatLine lines[24];
    char status[sizeof g_chat_status];
    unsigned count;
    {
        std::lock_guard<std::mutex> lock(g_chat_lock);
        count = g_chat_count;
        for (unsigned i = 0; i < count; i++) lines[i] = g_chat_lines[i];
        memcpy(status, g_chat_status, sizeof status);
    }
#ifdef __ANDROID__
    const bool send = !g_chat_muted && room_chat_input(false);
    constexpr float history_height = 100;
#else
    constexpr float history_height = 154;
#endif
    ImGui::BeginChild("Messages", ImVec2(0, history_height), ImGuiChildFlags_Borders);
    const bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4;
    if (g_chat_muted) ImGui::TextDisabled("Room chat is muted.");
    else if (!count) ImGui::TextDisabled("Messages from this room appear here.");
    for (unsigned i = 0; i < count && !g_chat_muted; i++)
        ImGui::TextWrapped("%s: %s", lines[i].name, lines[i].text);
    if (at_bottom) ImGui::SetScrollHereY(1);
    ImGui::EndChild();
    if (status[0] && !g_chat_muted) ImGui::TextWrapped("%s", status);
    if (!g_chat_muted) {
#if defined(__SWITCH__) || defined(__SWITCH2__)
        room_chat_keyboard();
        const bool send = ImGui::Button("Send");
#elif !defined(__ANDROID__)
        const bool send = room_chat_input(type_focus);
        room_chat_keyboard();
#endif
        if ((send || controller_send) && queue_room_chat(g_chat_draft)) {
            g_chat_draft[0] = 0;
#if !defined(__ANDROID__) && !defined(__SWITCH__) && !defined(__SWITCH2__)
            g_chat_type_focus = g_chat_ime;
#endif
        }
        if (ImGui::TreeNode("Quick chat")) {
            static const char* phrases[] = {"Ready!", "Good luck!", "Nice trick!", "Close race!",
                                             "Well played!", "Thanks!", "My bad!", "One more?"};
            for (unsigned i = 0; i < sizeof phrases / sizeof *phrases; i++) {
                if (i % 3) ImGui::SameLine();
                if (ImGui::Button(phrases[i], ImVec2(128, 0))) queue_room_chat(phrases[i]);
            }
            ImGui::TreePop();
        }
    }
    if (ImGui::Button(g_chat_muted ? "Unmute chat" : "Mute chat")) {
        g_chat_muted = !g_chat_muted;
#if !defined(__SWITCH__) && !defined(__SWITCH2__)
        if (g_chat_muted && g_chat_ime) {
            SDL_StopTextInput();
            g_chat_ime = false;
        }
#endif
    }
    ImGui::SameLine();
    if (ImGui::Button("Close")) close_room_chat();
    ImGui::End();
}

#ifdef SR_PHONE
constexpr ImVec2 kChatBubbleMin(31, 122);
constexpr ImVec2 kChatBubbleMax(89, 180);

bool chat_bubble_visible() {
    return g_chat_room.load() && !g_open && !g_chat_open && !online_loading();
}

void room_chat_bubble() {
    if (!chat_bubble_visible()) return;
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(kChatBubbleMin, kChatBubbleMax, IM_COL32(35, 35, 35, 155), 15);
    const ImU32 ink = IM_COL32(255, 255, 255, 224);
    draw->AddRect(ImVec2(43, 137), ImVec2(77, 158), ink, 5, 2);
    draw->AddLine(ImVec2(49, 158), ImVec2(47, 165), ink, 2);
    draw->AddLine(ImVec2(47, 165), ImVec2(56, 158), ink, 2);
    for (int x = 52; x <= 68; x += 8) draw->AddCircleFilled(ImVec2((float)x, 147), 1.7f, ink);
}
#endif

extern "C" int shoes_charge_meter(unsigned seat, float* needle, float* lo, float* hi);
extern "C" unsigned shoes_charge_local_seat(void);
extern "C" int gx_charge_gauge_native(void);

/* Running characters, race countdown: the start charge meter (hold A; needle in the green at GO = spin dash).
 * A curved-free plain bar in the game's HUD colours, bottom centre. Player 1's on one screen. */
void start_charge_meter() {
    float n, lo, hi;
    if (!shoes_charge_meter(shoes_charge_local_seat(), &n, &lo, &hi)) return;
    return;  /* user, 2026-12-17: never the plain bar; the gauge is the race HUD's own pieces (gx_render.c) */
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float w = OVERLAY_W * 0.30f, h = OVERLAY_H * 0.030f;
    const float x = (OVERLAY_W - w) * 0.5f, y = OVERLAY_H * 0.90f;  /* under the racer, clear of the HUD corners */
    const bool in = n >= lo && n <= hi;
    dl->AddRectFilled(ImVec2(x - 4, y - 4), ImVec2(x + w + 4, y + h + 4), IM_COL32(8, 16, 40, 215), 6.0f);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32(40, 56, 96, 255), 3.0f);
    dl->AddRectFilled(ImVec2(x + w * hi, y), ImVec2(x + w, y + h), IM_COL32(196, 48, 48, 255), 3.0f);
    dl->AddRectFilled(ImVec2(x + w * lo, y), ImVec2(x + w * hi, y + h),
                      in ? IM_COL32(96, 255, 120, 255) : IM_COL32(40, 190, 80, 255));
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w * (n < lo ? n : lo), y + h), IM_COL32(64, 150, 255, 255), 3.0f);
    const float nx = x + w * n;
    dl->AddRectFilled(ImVec2(nx - 3, y - 8), ImVec2(nx + 3, y + h + 8), IM_COL32(255, 255, 255, 255), 2.0f);
    dl->AddRect(ImVec2(nx - 3, y - 8), ImVec2(nx + 3, y + h + 8), IM_COL32(0, 0, 0, 255), 2.0f);
    const char* text = in ? "Hold it there!" : "Hold or tap B: keep the needle in the green";
    const ImVec2 ts = ImGui::CalcTextSize(text);
    dl->AddText(ImVec2((OVERLAY_W - ts.x) * 0.5f + 1, y - ts.y - 9), IM_COL32(0, 0, 0, 255), text);
    dl->AddText(ImVec2((OVERLAY_W - ts.x) * 0.5f, y - ts.y - 10), IM_COL32(255, 255, 255, 255), text);
}

void room_chat_notice() {
    if (!g_chat_notice || online_lobby_visible() || g_settings.chat_box) return;  /* the chat box shows it */
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    char message[sizeof(ChatLine) + 4];
    {
        std::lock_guard<std::mutex> lock(g_chat_lock);
        if (!g_chat_count || g_chat_notice_until.load() <= platform_now_ns()) return;
        const ChatLine& line = g_chat_lines[g_chat_count - 1];
        snprintf(message, sizeof message, "%s: %s", line.name, line.text);
    }
    const float pad = 10.0f;
    const float wrap = OVERLAY_W * 0.24f;
    const ImVec2 size = ImGui::CalcTextSize(message, nullptr, false, wrap);
    const ImVec2 pos(26.0f, (OVERLAY_H - size.y) * 0.5f - pad);
    draw->AddRectFilled(pos, ImVec2(pos.x + size.x + 2 * pad, pos.y + size.y + 2 * pad),
                        IM_COL32(43, 43, 43, 178), 5.0f);
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(pos.x + pad, pos.y + pad),
                  IM_COL32(255, 255, 255, 255), message, nullptr, wrap);
}

/* The chat box (the maintainer, 2026-12-30: "make it like Rocket League does it"): in every online room, on the screen's left edge at half height, how to
 * open the chat and the last messages. See-through, and solid for five seconds after a new message. The picture is drawn again only when
 * something in it changes; the backends put its left strip on the screen's real edge in every shape (overlay_left_panel). */
enum { CHAT_BOX_STRIP = 256 };                      /* narrower than what stands in the middle of the picture (banners from 260 on) */
constexpr uint64_t kChatSolid = 5000000000ull, kChatFade = 600000000ull, kChatRise = 120000000ull;
constexpr int kChatSteps = 8;
int chat_box_state() {                              /* -1 = not there, else 0 (see-through) .. kChatSteps (solid) */
    if (!g_settings.chat_box || !g_chat_room.load() || g_open || g_chat_open || online_lobby_visible() || online_loading() || netplay_returning(nullptr) ||
        tip_active() || update_screen(nullptr, nullptr, nullptr)) return -1;
    const uint64_t last = g_chat_last_ns.load(), now = platform_now_ns();
    if (!last || g_chat_muted || now < last) return 0;
    const uint64_t d = now - last;
    if (d < kChatRise) return 1 + (int)(d * (kChatSteps - 1) / kChatRise);
    if (d < kChatSolid) return kChatSteps;
    return d < kChatSolid + kChatFade ? kChatSteps - 1 - (int)((d - kChatSolid) * (kChatSteps - 1) / kChatFade) : 0;
}
int chat_box_key() {
    const int s = chat_box_state();
    return s < 0 ? -1 : (int)(g_chat_seq.load() << 5 & 0x3FFFFFFFu) | (g_chat_muted ? 16 : 0) | s;
}
void room_chat_box() {
    const int state = chat_box_state();
    if (state < 0) return;
    ChatLine lines[24];
    unsigned count = 0;
    if (!g_chat_muted) {
        std::lock_guard<std::mutex> lock(g_chat_lock);
        count = g_chat_count;
        for (unsigned i = 0; i < count; i++) lines[i] = g_chat_lines[i];
    }
    char hint[96];
    chat_how(hint, sizeof hint);
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize() * 0.92f, pad = 10.0f, w = CHAT_BOX_STRIP - 10.0f, wrap = w - 2 * pad, most = size * 9.5f, mid = OVERLAY_H * 0.49f;
    char text[24][sizeof(ChatLine) + 4];
    float high[24], sum = 0;
    unsigned first = count;
    while (first) {                                 /* the newest ones that fit */
        const ChatLine& l = lines[first - 1];
        snprintf(text[first - 1], sizeof text[0], "%s: %s", l.name, l.text);
        const float h = font->CalcTextSizeA(size, FLT_MAX, wrap, text[first - 1]).y + 3.0f;
        if (sum + h > most && first != count) break;
        high[--first] = h;
        sum += h;
    }
    const float hh = font->CalcTextSizeA(size, FLT_MAX, wrap, hint).y, tall = pad + sum + (sum > 0 ? 6.0f : 0.0f) + hh + pad, y0 = mid - 0.5f * tall;
    const float a = (float)state / kChatSteps;
    const auto col = [a](int r, int g, int b, float idle, float solid) { return IM_COL32(r, g, b, (int)(255.0f * (idle + (solid - idle) * a))); };
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(0, y0), ImVec2(w, y0 + tall), col(4, 12, 40, 0.38f, 0.82f), 8.0f, ImDrawFlags_RoundCornersRight);
    dl->AddRectFilled(ImVec2(0, y0), ImVec2(3, y0 + tall), col(77, 168, 255, 0.45f, 1.0f));
    const auto put = [&](float y, ImU32 c, const char* from, const char* to) {
        dl->AddText(font, size, ImVec2(pad + 1, y + 1), col(0, 0, 0, 0.60f, 0.85f), from, to, wrap);
        dl->AddText(font, size, ImVec2(pad, y), c, from, to, wrap);
    };
    float y = y0 + pad;
    for (unsigned i = first; i < count; i++) {
        put(y, col(255, 255, 255, 0.78f, 1.0f), text[i], nullptr);
        dl->AddText(font, size, ImVec2(pad, y), col(255, 209, 69, 0.78f, 1.0f), text[i], text[i] + strlen(lines[i].name) + 1, wrap);  /* who */
        y += high[i];
    }
    if (sum > 0) { dl->AddLine(ImVec2(pad, y + 2), ImVec2(w - pad, y + 2), col(120, 170, 255, 0.25f, 0.55f)); y += 6.0f; }
    put(y, col(190, 215, 255, 0.85f, 1.0f), hint, nullptr);
}

uint64_t draw_hash(const ImDrawData* dd) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        size_t i = 0;
        for (; i + 8 <= n; i += 8) {
            uint64_t v;
            memcpy(&v, b + i, 8);
            h = (h ^ v) * 1099511628211ull;
        }
        for (; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
    };
    for (const ImDrawList* l : dd->CmdLists) {
        mix(l->VtxBuffer.Data, (size_t)l->VtxBuffer.Size * sizeof(ImDrawVert));
        mix(l->IdxBuffer.Data, (size_t)l->IdxBuffer.Size * sizeof(ImDrawIdx));
        for (const ImDrawCmd& c : l->CmdBuffer) mix(&c.ClipRect, sizeof c.ClipRect);
    }
    return h;
}

/* a finished image becomes the shown one */
void collect() {
    Job* j;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        j = g_done;
        g_done = nullptr;
    }
    if (!j) return;
    memcpy(g_box[j->buf], j->box, sizeof j->box);
    g_front = j->buf;
    g_front_open = j->open;
    g_front_chat = j->chat;
    g_version++;
    g_busy = false;
    static int logged;
    if (logged < 3 && g_open) {
        logged++;
        rt_log("[menu] picture drawn in %.2f ms (helper thread)", j->ms);
    }
    job_free(j);
}

/* one ImGui frame; the image is drawn again only when ImGui's output changed */
void frame() {
    g_retry = false;
    init();
    ImGuiIO& io = ImGui::GetIO();
    uint64_t now = platform_now_ns();
    float dt = (float)((now - g_last_ns) / 1e9);
    g_last_ns = now;
    io.DeltaTime = dt > 0.0f && dt < 0.5f ? dt : 1.0f / 60.0f;
    ImGui::NewFrame();
    if (online_lobby_visible()) lobby_window();
    else if (online_loading()) loading_screen();
    else if (netplay_returning(nullptr)) returning_screen();
    else if (update_screen(nullptr, nullptr, nullptr)) update_window();
    else if (tip_active()) {
        tip_window();
        if (g_open) settings_window();
        else banner_box();
    }
    else {
        if (g_open) settings_window();
        fps_counter();
        connection_box();
#if PICTEST_UI
        pictest_box();
#endif
        vote_box();
        ach_list_box();
        ach_toast_box();
        if (!g_open) banner_box();  /* drawn beside the open menu it came out cut in two (user picture, 2026-12-17) */
        start_charge_meter();
    }
    if (!online_loading()) {
        room_chat_window();
        room_chat_box();
        room_chat_notice();
#ifdef SR_PHONE
        room_chat_bubble();
#endif
    }
    ImGui::Render();
    ImDrawData* dd = ImGui::GetDrawData();
    uint64_t h = draw_hash(dd);
    bool tex_pending = false;
    if (dd->Textures)
        for (ImTextureData* t : *dd->Textures) tex_pending |= t->Status != ImTextureStatus_OK && t->Status != ImTextureStatus_Destroyed;
    if (h == g_last_hash && g_had_image && !tex_pending) return;
    if (g_busy) {  /* the helper is still drawing: this picture is looked at again next frame */
        g_retry = true;
        return;
    }
    /* texture requests (the font atlas) are answered here, while the helper is idle: it reads the
     * pixels of textures in use, and ImGui frees a texture's pixels only after it was answered */
    if (tex_pending) menu_raster_textures(dd);
    g_last_hash = h;
    g_had_image = true;
    Job* j = new Job();
    j->dd.Valid = true;
    j->dd.DisplayPos = dd->DisplayPos;
    j->dd.DisplaySize = dd->DisplaySize;
    j->dd.FramebufferScale = dd->FramebufferScale;
    j->dd.Textures = nullptr;
    for (ImDrawList* l : dd->CmdLists) j->dd.CmdLists.push_back(l->CloneOutput());
    j->dd.CmdListsCount = j->dd.CmdLists.Size;
    j->buf = g_front ^ 1;
    j->open = g_open;
    j->chat = chat_box_state() >= 0 ? CHAT_BOX_STRIP : 0;
#ifdef SR_PHONE
    j->open = g_open && !g_touch_edit;
#endif
#if OVERLAY_DENSITY > 1
    j->dd.ScaleClipRects(j->dd.FramebufferScale);
    for (ImDrawList* list : j->dd.CmdLists)
        for (ImDrawVert& v : list->VtxBuffer) {
            v.pos.x *= OVERLAY_DENSITY;
            v.pos.y *= OVERLAY_DENSITY;
        }
#endif
    content_box(&j->dd, j->box);
    if (!g_worker_started) {
        g_worker_started = true;
#if defined(__ANDROID__) || defined(SR_IOS)
        g_raster_thread = SDL_CreateThreadWithStackSize(raster_thread, "menu-raster", 8u << 20, nullptr);
        if (!g_raster_thread) rt_fatal("[menu] cannot create raster thread: %s", SDL_GetError());
#else
        rt_thread_start(raster_thread, nullptr);
#endif
    }
    g_busy = true;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_job = j;
    }
    g_cv.notify_one();
}

void feed(ImGuiKey k, unsigned held, unsigned changed, unsigned bit) {
    if (changed & bit) ImGui::GetIO().AddKeyEvent(k, (held & bit) != 0);
}

}  // namespace

extern "C" {

void overlay_set_fps(float fps) { g_fps10.store((int)(fps * 10.0f + 0.5f)); }

void overlay_set_banner(const char* text) {
    std::lock_guard<std::mutex> l(g_banner_lock);
    snprintf(g_banner_next, sizeof g_banner_next, "%s", text ? text : "");
    g_banner_seq.fetch_add(1);
}

void overlay_join_notice(const char* text) {
    std::lock_guard<std::mutex> l(g_banner_lock);
    snprintf(g_join_notice_next, sizeof g_join_notice_next, "%s", text);
    g_join_notice_until = platform_now_ns() + 7000000000ull;
    g_banner_seq.fetch_add(1);
}

void overlay_chat_room(uint32_t room) {
    std::lock_guard<std::mutex> lock(g_chat_lock);
    if (g_chat_room.load() == room) return;
    g_chat_count = 0;
    g_chat_notice_until.store(0);
    g_chat_pending[0] = g_chat_status[0] = 0;
    g_chat_last_ns.store(0);
    g_chat_seq.fetch_add(1);
    g_chat_room.store(room);
}

void overlay_chat_receive(const char* name, const char* text) {
    std::lock_guard<std::mutex> lock(g_chat_lock);
    if (!g_chat_room.load()) return;
    if (g_chat_count == sizeof g_chat_lines / sizeof *g_chat_lines) {
        memmove(g_chat_lines, g_chat_lines + 1, sizeof g_chat_lines - sizeof *g_chat_lines);
        g_chat_count--;
    }
    ChatLine& line = g_chat_lines[g_chat_count++];
    snprintf(line.name, sizeof line.name, "%s", name);
    snprintf(line.text, sizeof line.text, "%s", text);
    g_chat_seq.fetch_add(1);
    g_chat_last_ns.store(platform_now_ns());
    g_chat_notice_until.store(platform_now_ns() + 7000000000ull);
}

void overlay_chat_error(const char* text) {
    std::lock_guard<std::mutex> lock(g_chat_lock);
    snprintf(g_chat_status, sizeof g_chat_status, "%s", text);
}

int overlay_chat_take(uint32_t room, char text[ROOM_CHAT_BYTES + 1]) {
    std::lock_guard<std::mutex> lock(g_chat_lock);
    {   /* SR_AUTO_CHAT=<seconds> (tests): this player says something that often */
        static int every = -1; static uint64_t next; static unsigned k;
        if (every < 0) { const char* e = getenv("SR_AUTO_CHAT"); every = e ? atoi(e) : 0; }
        if (every > 0 && room && room == g_chat_room.load() && platform_now_ns() >= next) {
            static const char* const say[] = {"Ready!", "Good luck everybody, this is going to be a close one", "Nice trick!", "One more?"};
            if (next) snprintf(g_chat_pending, sizeof g_chat_pending, "%s", say[k++ % 4]);
            next = platform_now_ns() + (uint64_t)every * 1000000000ull;
        }
    }
    if (room != g_chat_room.load() || !g_chat_pending[0]) return 0;
    memcpy(text, g_chat_pending, sizeof g_chat_pending);
    g_chat_pending[0] = 0;
    return 1;
}

void overlay_chat_open(void) {
    const uint32_t room = g_chat_room.load();
    if (!room || online_loading()) return;
    if (room != g_chat_view_room) g_chat_draft[0] = 0;
    g_chat_view_room = room;
    g_chat_notice_until.store(0);
    if (g_open) close_menu();
    g_chat_open = g_chat_focus = true;
}

void overlay_chat_open_keyboard(void) {
    overlay_chat_open();
    g_chat_type_focus = g_chat_open;
}

#ifdef __SWITCH__
void overlay_chat_use_plus(int use_plus) { g_chat_use_plus = use_plus != 0; }
#endif

#ifdef SR_PHONE
int overlay_chat_touch(float x, float y) {
    if (!chat_bubble_visible() || x < kChatBubbleMin.x || x > kChatBubbleMax.x ||
        y < kChatBubbleMin.y || y > kChatBubbleMax.y) return 0;
    overlay_chat_open();
    return 1;
}
#endif

int overlay_take_controllers_request(void) {
    int r = g_pads_request;
    g_pads_request = 0;
    return r;
}

void overlay_request_screenshot(void) { g_shot_request = 1; }  /* SR_SHOTSTEP (frame_pacing.c) */

/* Switch and Android draw the overlay from the helper thread's last finished picture, which can still be the
 * menu's for a frame or two after "Save screenshot" closed it (seen with the FPS counter on: shot_1756, v0.5.3
 * OLED). The request waits until the shown picture is one drawn with the menu closed. */
int overlay_take_screenshot_request(void) {
    if (g_shot_request && (g_open || g_front_open)) return 0;
    int r = g_shot_request;
    g_shot_request = 0;
    return r;
}

int overlay_menu_open(void) { return g_open || g_chat_open || online_lobby_visible(); }

/* The settings panel sits at the overlay picture's left edge. On a screen wider than 16:9 the backend draws that
 * strip at the screen's own left edge and the rest of the picture in the 16:9 middle as before (user, 2026-12-10:
 * in Fit to screen on an ultrawide monitor the panel floated inside the middle). 0 = no panel in the picture. */
int overlay_left_panel(void) {
#ifdef SR_PHONE
    if (g_touch_edit && !g_front_open) return 0;
#endif
    if (!((g_open || g_front_open) && !online_lobby_visible() && !online_loading())) return !online_lobby_visible() && !online_loading() ? g_front_chat : 0;
    /* with a dialog open the whole picture is drawn from the left edge, so the dialog is not cut in two between the
     * strip and the middle (user, 2026-12-10: the quit confirmation on an ultrawide screen) */
    return g_popup_shown ? OVERLAY_W : (int)kPanelW;
}
/* the start-up tip is a black screen: the backend blacks out the screen outside the 16:9 middle too */
int overlay_covers_screen(void) { return tip_phase() != 0 || update_screen(nullptr, nullptr, nullptr); }
/* a point of the screen (x, y in pixels of a w x h screen) -> overlay pixels, the way the backends place the
 * picture: 16:9 in the middle, the panel strip at the left edge */
void overlay_from_screen(float x, float y, float w, float h, float* ox, float* oy) {
    float vw = w, vh = w * 9.0f / 16.0f;
    if (vh > h) { vh = h; vw = h * 16.0f / 9.0f; }
    if (vw < 1.0f) vw = 1.0f;
    if (vh < 1.0f) vh = 1.0f;
    if (h < 1.0f) h = 1.0f;
    const float scale = (float)OVERLAY_W / vw, left = (float)overlay_left_panel();
    /* the panel strip: the screen's full height, from the left edge (user, 2026-12-10: "always the full top and
     * bottom of the left side", also in a 4:3 window) */
    const float strip = (float)OVERLAY_H / h;
    if (left > 0.0f && x * strip < left) { *ox = x * strip; *oy = y * strip; return; }
    *oy = (y - (h - vh) * 0.5f) * (float)OVERLAY_H / vh;
    *ox = (x - (w - vw) * 0.5f) * scale;
    if (left > 0.0f && *ox < left) *ox = left;  /* the middle's copy of the strip is not drawn */
}

int overlay_touch_edit(void) {
#ifdef SR_PHONE
    return g_open && g_touch_edit;
#else
    return 0;
#endif
}
int overlay_touch_bar(float x, float y) {
#ifdef SR_PHONE
    return x >= kTouchBarMin.x && x <= kTouchBarMax.x && y >= kTouchBarMin.y && y <= kTouchBarMax.y;
#else
    (void)x; (void)y;
    return 0;
#endif
}
int overlay_touch_preview(void) { return g_open && g_page >= 0 && kPages[g_page].draw == tab_controls; }

/* a touch control's menu button: open or close at once (no hold) */
void overlay_menu_toggle(void) {
    if (g_chat_open) { close_room_chat(); return; }
    if (online_lobby_visible() || online_loading()) return;
    if (g_open) {
        close_menu();
        return;
    }
    g_open = g_just_opened = true;
    if (g_ready) ImGui::GetIO().ClearInputKeys();
}

/* a finger on the open menu, in overlay pixels (OVERLAY_W x OVERLAY_H); down = 0 when lifted */
void overlay_pointer(float x, float y, int down) {
    if (down) tip_skip();  /* a tap closes the start-up tip once it may be skipped */
    init();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
    io.AddMousePosEvent(x, y);
    io.AddMouseButtonEvent(0, down != 0);
    if (!down) io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);  /* no hover left behind after the finger lifts */
}

/* the PC mouse (render_gl.c, the render thread, like the menu itself): point, click, drag sliders,
 * scroll; events while the menu is closed are dropped, except releases (no button left held) */
void overlay_mouse_pos(float x, float y) {
    if (!overlay_menu_open()) return;
    init();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
    io.AddMousePosEvent(x, y);
}

void overlay_mouse_button(int button, int down) {
    if ((!overlay_menu_open() && down) || button < 0 || button > 2) return;
    init();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
    io.AddMouseButtonEvent(button, down != 0);
}

void overlay_mouse_wheel(float dx, float dy) {
    if (!overlay_menu_open()) return;  /* the F1 menu or the online lobby (was F1 only: no scrolling online) */
    init();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
    io.AddMouseWheelEvent(dx, dy);
}

/* ---- The device's own keyboard for the in-game Online menu (native_lobby.inc: player name, room code, address).
 * The game's menu has no text entry, so its rows offered one character each. Now, while such a row list is open:
 * PC: what is typed on the keyboard goes into the field (Enter = Done, Backspace = delete, or back when empty);
 * Android: the phone's keyboard opens; Switch: the console's keyboard opens with the text so far. The rows stay as
 * the way in for a controller on a PC. Typed text waits in a small queue the game thread empties each frame:
 * plain characters, '\b' backspace, '\n' done, '\r'text'\n' = the whole text at once, 0x1B = cancelled. */
static std::atomic<int> g_nedit{0}, g_nedit_req{0};
static std::atomic_flag g_nedit_lock = ATOMIC_FLAG_INIT;
static char g_nedit_q[128], g_nedit_init[LAN_ADDRESS];
static int g_nedit_n;
static void nedit_push(const char* s) {
    while (g_nedit_lock.test_and_set()) {}
    for (; *s && g_nedit_n < (int)sizeof g_nedit_q - 1; ++s)
        if ((unsigned char)*s < 0x80) g_nedit_q[g_nedit_n++] = *s;
    g_nedit_lock.clear();
}
void nedit_test_type(const char* s) { nedit_push(s); }  /* SR_AUTO_LOCAL (tests): as if typed */
void overlay_native_edit(int kind, const char* initial) {  /* game thread; kind 0 = the field closed */
    while (g_nedit_lock.test_and_set()) {}
    snprintf(g_nedit_init, sizeof g_nedit_init, "%s", initial ? initial : "");
    g_nedit_n = 0;
    g_nedit_lock.clear();
    g_nedit_req.store(kind);
}
int overlay_native_edit_take(char* out, int cap) {  /* game thread: what was typed since the last call */
    while (g_nedit_lock.test_and_set()) {}
    int n = g_nedit_n < cap ? g_nedit_n : cap;
    memcpy(out, g_nedit_q, (size_t)n);
    memmove(g_nedit_q, g_nedit_q + n, (size_t)(g_nedit_n - n));
    g_nedit_n -= n;
    g_nedit_lock.clear();
    return n;
}
static void native_edit_service() {  /* the overlay's thread, every frame */
    static int active;
    int want = g_nedit_req.load();
#ifdef SR_PS5
    static int ticket;  /* the system keyboard open for the field being edited (ps5/src/keyboard_ps5.c) */
    if (ticket) {
        char text[128];
        int r = ps5_kbd_poll(ticket, text, (int)sizeof text);
        if (r) {  /* answered: the text replaces the field's and is Done; cancelled or empty closes the field */
            ticket = 0;
            if (r > 0 && text[0]) { nedit_push("\r"); nedit_push(text); nedit_push("\n"); }
            else nedit_push("\x1b");
        }
    }
#endif
    if (want == active) return;
    active = want;
    g_nedit.store(want);
#if defined(__SWITCH__)
    if (want) {
        SwkbdConfig kb;
        int ok = 0;
        if (R_SUCCEEDED(swkbdCreate(&kb, 0))) {
            swkbdConfigMakePresetDefault(&kb);
            if (want == 2 || want == 4) swkbdConfigSetType(&kb, SwkbdType_NumPad);
            swkbdConfigSetHeaderText(&kb, want == 1 ? "Your online name" : want == 3 ? "The host's address" : "Room code");
            swkbdConfigSetInitialText(&kb, g_nedit_init);
            swkbdConfigSetStringLenMax(&kb, want == 2 ? 10 : want == 3 ? LAN_ADDRESS - 1 : 20);
            char text[128] = {0};
            if (R_SUCCEEDED(swkbdShow(&kb, text, sizeof text)) && text[0]) {
                nedit_push("\r"); nedit_push(text); nedit_push("\n");
                ok = 1;
            }
            swkbdClose(&kb);
        }
        if (!ok) nedit_push("\x1b");
    }
#elif defined(SR_PS5)
    if (ticket) { ps5_kbd_close(ticket); ticket = 0; }
    if (want) {
        ticket = ps5_kbd_open(want == 2 || want == 4,
                              want == 1 ? "Your online name" : want == 3 ? "The host's address" : "Room code",
                              g_nedit_init, want == 2 ? 10 : want == 3 ? LAN_ADDRESS - 1 : 20);
        if (!ticket) nedit_push("\x1b");  /* no keyboard: the field closes again (the log says why) */
    }
#elif !defined(SR_NO_SDL_TEXT)
    if (want) SDL_StartTextInput(); else SDL_StopTextInput();
#endif
}

void overlay_text(const char* text) {
    if (g_nedit.load()) { nedit_push(text); return; }
    if (!online_lobby_visible() && !g_chat_open) return;
    init(); ImGui::GetIO().AddInputCharactersUTF8(text);
}
void overlay_edit_key(int backspace, int enter, int down) {
    if (g_nedit.load()) { if (down) { if (backspace) nedit_push("\b"); else if (enter) nedit_push("\n"); } return; }
    if (!online_lobby_visible() && !g_chat_open) return;
    if (backspace || (enter && g_chat_open)) {
        init();
        ImGui::GetIO().AddKeyEvent(backspace ? ImGuiKey_Backspace : ImGuiKey_Enter, down != 0);
    }
}

void overlay_request_quit(void) { g_quit_request = 1; }

void overlay_shutdown(void) {
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_worker_stopping) return;
        g_worker_stopping = true;
    }
    g_cv.notify_all();
#if defined(__ANDROID__) || defined(SR_IOS)
    if (g_raster_thread) {
        SDL_WaitThread(g_raster_thread, nullptr);
        g_raster_thread = nullptr;
    }
#else
    if (g_worker_started) {
        std::unique_lock<std::mutex> lk(g_mx);
        g_cv.wait(lk, [] { return g_worker_stopped; });
    }
#endif
    /* No worker can retain an ImDrawList or font-atlas pointer after this point. */
    if (g_job) job_free(g_job);
    if (g_done) job_free(g_done);
    g_job = g_done = nullptr;
    g_busy = g_open = g_had_image = false;
    if (g_ready) ImGui::DestroyContext();
    g_ready = false;
}

extern "C" int game_menu_screen(void);
/* 1 while the keyboard is typing text and must not press game buttons. Only where text can be typed: the in-game
 * Online menu's fields (Mode Select, screen 0x0F), the old lobby window, or the open Game Chat. Outside those a
 * leftover text focus must never take the keyboard away from the game (user, 2026-12-18: in an online race the
 * keyboard did nothing after the controller was switched off). */
int overlay_text_typing(void) {
    if (g_nedit.load() && game_menu_screen() == 0x0F) return 1;
    if (!online_lobby_visible() && !g_chat_open) return 0;
    return ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput;
}

int overlay_take_quit_request(void) {
    int r = g_quit_request;
    g_quit_request = 0;
    return r;
}

int overlay_input(unsigned held) {
    if (online_loading()) return 1;
    if (update_screen(nullptr, nullptr, nullptr)) {  /* installing an update: nothing to press */
        if (g_open) close_menu();
        g_prev = held;
        g_gate = true;
        return 1;
    }
    if (int tp = g_open ? 0 : tip_phase()) {  /* the start-up tip: the game sees nothing; A / START closes it once it may be skipped */
        if (tp == 2 && (held & ~g_prev & (OV_ACCEPT | OV_CHAT_SEND))) {
            tip_skip();
            g_gate = true;  /* the button that closed it stays away from the game until it is let go */
        }
        if (held & OV_MENU) {  /* the menu button, held as in the game, opens the menu over it, also while the tip is locked */
            const uint64_t now = rt_ticks();
            if (!g_menu_since) g_menu_since = now;
            if (now - g_menu_since >= kHoldTicks) {
                g_menu_since = 0;
                overlay_menu_toggle();
                rt_log("[menu] opened over the start-up tip");
            }
        } else {
            g_menu_since = 0;
        }
        g_prev = held;
        return 1;
    }
    const uint32_t room = g_chat_room.load();
#if defined(__SWITCH__) || defined(__ANDROID__) || defined(SR_IOS)
    constexpr unsigned chat_button = OV_MENU;
#else
    constexpr unsigned chat_button = OV_CHAT_OPEN;
#endif
    static uint64_t menu_tap_ns;
    static uint32_t tap_room;
    if (g_open || g_chat_open || !room || room != tap_room) menu_tap_ns = 0;
    if (!g_open && !g_chat_open && room && (held & ~g_prev & chat_button)) {
        const uint64_t now = platform_now_ns();
        if (menu_tap_ns && now - menu_tap_ns <= 330000000ull) {
            overlay_chat_open();
            g_menu_since = menu_tap_ns = 0;
            g_prev = held;
            return 1;
        }
        menu_tap_ns = now;
        tap_room = room;
    }
    if (g_chat_open || online_lobby_visible()) {
        init();
        unsigned changed = held ^ g_prev;
        g_prev = held;
        if (g_chat_open && ((changed & held & (OV_BACK | OV_MENU)) || g_chat_view_room != g_chat_room.load())) {
            close_room_chat();
            return 1;
        }
        if (g_chat_open && !g_chat_muted) {
            const unsigned pressed = changed & held;
            if (pressed & OV_CHAT_SEND) g_chat_send_requested = true;
#if !defined(__SWITCH__) && !defined(__SWITCH2__)
            if (g_chat_ime) {
                ImGuiIO& io = ImGui::GetIO();
                if (pressed & OV_CHAT_SPACE) io.AddInputCharacter(' ');
                if (pressed & OV_CHAT_BACKSPACE) {
                    io.AddKeyEvent(ImGuiKey_Backspace, true);
                    io.AddKeyEvent(ImGuiKey_Backspace, false);
                }
            } else
#endif
            {
                if (pressed & OV_CHAT_SPACE) append_chat_key(' ');
                if (pressed & OV_CHAT_BACKSPACE) erase_chat_key();
            }
        }
        feed(ImGuiKey_GamepadDpadUp, held, changed, OV_UP);
        feed(ImGuiKey_GamepadDpadDown, held, changed, OV_DOWN);
        feed(ImGuiKey_GamepadDpadLeft, held, changed, OV_LEFT);
        feed(ImGuiKey_GamepadDpadRight, held, changed, OV_RIGHT);
        feed(ImGuiKey_GamepadFaceDown, held, changed, OV_ACCEPT);
        feed(ImGuiKey_GamepadFaceRight, held, changed, OV_BACK);
        return 1;
    }
    static int tested;
    static int test_calls;  /* SR_TEST_MENU_AT=<n>: open it only at the n-th input poll (a picture in a race) */
    const char* test_at = getenv("SR_TEST_MENU_AT");
    if (!tested && getenv("SR_TEST_MENU") && (!test_at || ++test_calls >= atoi(test_at)) && ++tested) {  /* debugging: start with the menu open (=N: on tab N) */
        g_open = g_just_opened = true;
        /* Keep existing test scripts' tab numbers. The removed Online tab opens Home. */
        const int tab = atoi(getenv("SR_TEST_MENU"));
        g_select_tab = tab == 6 ? -1 : tab > 6 ? tab - 1 : tab;
    }
    unsigned pressed = held & ~g_prev;
    unsigned changed = held ^ g_prev;
    g_prev = held;
    if (!g_open) {
        if (g_gate) {  /* closed, but buttons still held from the menu: kept from the game */
            if (held) return 1;
            g_gate = false;
        }
        if (held & OV_MENU) {
            uint64_t now = rt_ticks();
            if (!g_menu_since) g_menu_since = now;
            if (now - g_menu_since >= kHoldTicks) {
                g_open = g_just_opened = true;
                g_menu_since = 0;
                g_prev = held | OV_MENU;  /* the held Minus does not close it again */
                if (g_ready) {
                    /* start from a clean input state */
                    ImGuiIO& io = ImGui::GetIO();
                    io.ClearInputKeys();
                }
                return 1;
            }
        } else {
            g_menu_since = 0;
        }
        return 0;
    }
    init();
    if ((pressed & OV_MENU) && !g_quit_popup) {
        close_menu();
        return 1;
    }
#if !(defined(__SWITCH__) && !defined(__SWITCH2__))
    /* The game's X button (the GameCube X, wherever the player has it on this device): straight to the quit
     * confirmation, from Home or any page (user, 2026-12-10). Not while a code pad or another dialog is open, or
     * while typing. */
    if ((pressed & OV_GAME_X) && !g_quit_popup && !overlay_text_typing() &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        g_page = -1;
        g_quit_popup = true;
        g_quit_enter = true;
    }
#endif
#ifdef SR_PHONE
    if ((pressed & OV_BACK) && g_touch_edit) {  /* the phone's Back or a controller's B: like Done */
        touch_layout_save();
        g_touch_edit = false;
    } else
#endif
    if (pressed & OV_BACK) {
        if (g_quit_popup) { g_quit_popup = g_leave_popup = false; g_focus_home = -2; }  /* back to the Home list, on Quit Game */
        else if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
            if (g_page >= 0) {  /* from a page back to Home, cursor on that page's row */
                g_focus_home = g_page;
                g_page = -1;
            } else {
                close_menu();
                return 1;
            }
        }
    }
    if (!g_quit_popup && g_page >= 0) {  /* L / R: the next page, in Home's order */
        int at = 0;
        for (int k = 0; k < kNHome; k++) if (kHomeOrder[k] == g_page) at = k;
        if (pressed & OV_TAB_L) g_select_tab = kHomeOrder[(at + kNHome - 1) % kNHome];
        if (pressed & OV_TAB_R) g_select_tab = kHomeOrder[(at + 1) % kNHome];
    }
    feed(ImGuiKey_GamepadDpadUp, held, changed, OV_UP);
    feed(ImGuiKey_GamepadDpadDown, held, changed, OV_DOWN);
    feed(ImGuiKey_GamepadDpadLeft, held, changed, OV_LEFT);
    feed(ImGuiKey_GamepadDpadRight, held, changed, OV_RIGHT);
    feed(ImGuiKey_GamepadFaceDown, held, changed, OV_ACCEPT);  /* ImGui's "activate" */
    return 1;
}

const uint8_t* overlay_image(unsigned* version, int box[4]) {
    static bool party_restart_attempted;
    if (relay_party_return_ready() && !party_restart_attempted) {
        party_restart_attempted = true;
        close_menu();
        close_room_chat();
        overlay_set_banner("Reopening your party's lobby...");
        if (!platform_restart_online())
            overlay_set_banner("Your seat is saved. Close the game and reopen Sonic Riders Online to rejoin your party.");
    }
    if (g_chat_open && g_chat_view_room != g_chat_room.load()) close_room_chat();
    static bool was_chat;
    bool chat_changed = was_chat != g_chat_open;
    was_chat = g_chat_open;
    static uint64_t shown_notice_until;
    const uint64_t notice_until = g_chat_notice_until.load();
    const bool notice = !g_chat_muted && !g_chat_open && !g_open && notice_until > platform_now_ns();
    static int was_box = -1;
    const int box_now = chat_box_key();
    chat_changed |= box_now != was_box;
    was_box = box_now;
    chat_changed |= notice != g_chat_notice || (notice && notice_until != shown_notice_until);
    g_chat_notice = notice;
    shown_notice_until = notice ? notice_until : 0;
    int fps10 = g_settings.show_fps ? g_fps10.load() : -1;
    bool fps_changed = fps10 != g_shown_fps10;
    g_shown_fps10 = fps10;
    unsigned bseq = g_banner_seq.load();
    bool banner_changed = bseq != g_shown_banner_seq;
    if (banner_changed) {
        std::lock_guard<std::mutex> l(g_banner_lock);
        memcpy(g_banner, g_banner_next, sizeof g_banner);
        memcpy(g_join_notice, g_join_notice_next, sizeof g_join_notice);
        g_join_notice_shown_until = g_join_notice_until;
        g_shown_banner_seq = bseq;
    }
    {   /* an error message stays 15 seconds (user, 2026-12-17), not until the next one */
        static uint64_t banner_until;
        static char banner_shown[sizeof g_banner];
        if (strcmp(banner_shown, g_banner)) {
            memcpy(banner_shown, g_banner, sizeof banner_shown);
            banner_until = platform_now_ns() + 15000000000ull;
        }
        if (g_banner[0] && platform_now_ns() >= banner_until) {
            std::lock_guard<std::mutex> l(g_banner_lock);
            g_banner[0] = 0;
            g_banner_next[0] = 0;
            banner_shown[0] = 0;
            banner_changed = true;
        }
    }
    if (g_join_notice[0] && platform_now_ns() >= g_join_notice_shown_until) {
        g_join_notice[0] = 0;
        banner_changed = true;
    }
    static bool was_open;
    bool online = online_lobby_visible() || online_loading() || netplay_returning(nullptr);
    static bool was_online;
    int conn = conn_key_now();
    bool conn_changed = conn != g_conn_shown_key;
    g_conn_shown_key = conn;
    int vote = netplay_vote_key();
    conn_changed = conn_changed || vote != g_vote_shown_key;
    g_vote_shown_key = vote;
    static int was_tip;
    const int tip = online ? 0 : update_key() ? 100 + update_key() : tip_phase();
    const bool tip_changed = tip != was_tip;
    was_tip = tip;
    const unsigned ach = ach_toast_key();
    const unsigned ach_list_now = ach_list_key();
    const bool ach_changed = ach != g_ach_toast_shown || ach_list_now != g_ach_list_shown;
    g_ach_list_shown = ach_list_now;
    g_ach_toast_shown = ach;
    bool shown = g_open || g_chat_open || g_chat_notice || box_now >= 0 || g_settings.show_fps || g_banner[0] || g_join_notice[0] ||
                 online || conn >= 0 || vote >= 0 || tip || ach || ach_list_now;
    static int was_charge = -1;
    int charge = -1;
    { float n, lo, hi; if (shoes_charge_meter(shoes_charge_local_seat(), &n, &lo, &hi)) charge = (int)(n * 4096.0f); }
    const bool charge_changed = charge != was_charge;  /* the start charge meter: redraw while its needle moves */
    was_charge = charge;
    charge = -1;  /* the overlay draws nothing for the charge any more */
    shown |= charge >= 0;
#ifdef SR_PHONE
    static bool was_bubble;
    const bool bubble = chat_bubble_visible();
    chat_changed |= was_bubble != bubble;
    was_bubble = bubble;
    shown |= bubble;
#endif
    native_edit_service();
    /* the menu runs every frame while open (navigation, tooltips); the counter only when it changes */
    collect();
    /* a picture left waiting because the helper was busy is made again too */
    bool open_before = g_open;
    if (online || was_online != online || g_open || g_chat_open || chat_changed || fps_changed || conn_changed ||
        banner_changed || was_open != g_open || g_retry || tip_changed || charge_changed || ach_changed) frame();
    was_online = online;
    /* a touch on Close (or Quit) closes the menu inside frame(): that picture still shows the menu,
     * so the next call draws again without it */
    was_open = open_before;
    *version = g_version;
    if (box) memcpy(box, g_box[g_front], sizeof g_box[g_front]);
    return shown && g_had_image ? g_img[g_front] : nullptr;
}

}  // extern "C"
