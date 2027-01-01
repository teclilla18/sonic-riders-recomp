/* Guest side of the renderer: decodes draws and EFB copies from the GX command stream into the
 * current frame's command list (gx_render.h). Runs on the guest thread that writes the FIFO. */
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#include "gx.h"
#include "ppc.h"
#include "game_addrs.h"
#include "gx_render.h"
#include "settings.h"
#include "overlay.h"
#include "runtime.h"
#include "drop_report.h"
#include "rr_anim.h"
#include "gear_icon.h"
#include "online_boot.h"
#include "running_shoes.h"
int gx_texture_from_rgba(uint32_t w, uint32_t h, uint8_t* rgba);

/* Only change RGB. Keep the game's vertex alpha, animated fades, sheet
 * highlights and shadows, including the translucent stripes on the bar. */
static const uint8_t entry_colors[4][3] = {
    {0, 0, 0}, {145, 53, 225}, {192, 200, 212}, {255, 113, 0}
};

static void entry_tint(GxVertex* v, int* tex, GxTexture* t, unsigned index, int cursor) {
    if (!t || index >= 4) return;
    const uint8_t* rgb = entry_colors[index];
    if (!cursor) {
        if (t->game_w != 512 || t->game_h != 256 ||
            fabsf(v[0].tex[0][1]*256 - 112) > 0.5f ||
            fabsf(v[2].tex[0][1]*256 - 136) > 0.5f) return;
        for (int i = 0; i < 4; i++) {
            float* c = v[i].col[0];
            float hi = fmaxf(c[0], fmaxf(c[1], c[2]));
            float lo = fminf(c[0], fminf(c[1], c[2]));
            for (int j = 0; j < 3; j++) c[j] = lo + (hi-lo)*rgb[j]/255.0f;
        }
        return;
    }
    if (t->width != 256 || t->height != 256 || !t->rgba || t->bc7_levels || t->is_replacement) return;
    int x = 72 + (index / 2) * 82, y = 86 + (index % 2) * 42;
    if (fabsf(v[0].tex[0][0]*256 - x) > 0.5f || fabsf(v[0].tex[0][1]*256 - y) > 0.5f) return;
    static int borders[4] = {-1,-1,-1,-1};
    if (borders[index] < 0) {
        uint8_t* pixels = malloc(82*42*4);
        if (!pixels) return;
        for (int j = 0; j < 42; j++) for (int i = 0; i < 82; i++) {
            uint8_t* dst = pixels + 4*(j*82+i);
            memcpy(dst, t->rgba + 4*((y+j)*256+x+i), 4);
            if (dst[0] != dst[1] || dst[1] != dst[2]) memcpy(dst, rgb, 3);
        }
        borders[index] = gx_texture_from_rgba(82, 42, pixels);
    }
    *tex = borders[index];
    for (int i = 0; i < 4; i++) {
        v[i].tex[0][0] = (v[i].tex[0][0]*256 - x)/82;
        v[i].tex[0][1] = (v[i].tex[0][1]*256 - y)/42;
    }
}

/* The two native sheets have different lettering. Keep the P from
 * the game's own sheet and draw the new numeral on that same pixel grid. */
static void entry_label(GxVertex* v, int* tex, unsigned index, int cursor) {
    static int ids[2][4] = {{-1,-1,-1,-1}, {-1,-1,-1,-1}};
    static const uint16_t digits[4][9] = {
        {510,510,384,508,510,  7,391,510,252},
        {126,254,448,508,510,391,391,254,124},
        {511,511,  7, 14, 28, 56,112,112,112},
        {254,511,387,254,254,387,387,511,254}
    };
    if (index >= 4) return;
    float x0 = 1, x1 = 0, y0 = 1, y1 = 0;
    for (int i = 0; i < 4; i++) {
        float x = v[i].tex[0][0], y = v[i].tex[0][1];
        x0 = fminf(x0, x); x1 = fmaxf(x1, x);
        y0 = fminf(y0, y); y1 = fmaxf(y1, y);
    }
    if (cursor) {
        if (fabsf((y1 - y0) * 256 - 13) > 1 || (x1 - x0) * 256 > 32) return;
    } else if (fabsf(x0 * 256 - 26 * index) > 2 || fabsf(y0 * 128 - 64) > 1 ||
               fabsf(y1 * 128 - 82) > 1) return;
    if (x1 <= x0 || y1 <= y0) return;
    int* id = &ids[cursor][index];
    if (*id < 0) {
        GxTexture* src = gx_texture_get(*tex);
        if (!src || !src->rgba || src->bc7_levels || src->is_replacement) return;
        int w = cursor ? 25 : 26, h = cursor ? 13 : 18;
        unsigned left = (unsigned)lroundf(x0 * src->width);
        unsigned top = (unsigned)lroundf(y0 * src->height);
        if (left + w > src->width || top + h > src->height) return;
        uint8_t* pixels = calloc(w * h, 4);
        if (!pixels) return;
        for (int y = 0; y < h; y++)
            memcpy(pixels + (y*w+12)*4, src->rgba + ((top+y)*src->width+left+12)*4, (w-12)*4);
        int radius = cursor ? 1 : 2;
        for (int layer = 0; layer < 2; layer++) {
            int b = layer ? 0 : radius;
            for (int j = 0; j < (cursor ? 7 : 9); j++) for (int i = 0; i < 9; i++) {
                int row = cursor ? (int[]){0,1,2,4,6,7,8}[j] : j;
                if (!(digits[index][row] & (256 >> i))) continue;
                int cx = 2 + i, cy = (cursor ? 3 : 4) + j;
                for (int y = cy-b; y <= cy+b; y++) for (int x = cx-b; x <= cx+b; x++) {
                    uint8_t* px = pixels + (y*w+x)*4;
                    if (!layer && px[3] && px[0] > 100) continue;
                    px[0] = px[1] = px[2] = layer ? 255 : 0;
                    px[3] = 255;
                }
            }
        }
        *id = gx_texture_from_rgba(w, h, pixels);
    }
    *tex = *id;
    for (int i = 0; i < 4; i++) {
        v[i].tex[0][0] = (v[i].tex[0][0] - x0) / (x1 - x0);
        v[i].tex[0][1] = (v[i].tex[0][1] - y0) / (y1 - y0);
    }
}

/* "5P" to "8P" over the racers of players 5-8, drawn like the game's own "1P".."4P" (bold rounded letters, a dark outline, an
 * arrow below; the sheet's cells are 36 x 30, this is twice that). White and grey as in the sheet: the game tints a label in
 * its character's colour, for every player alike (the maintainer, 2026-12-28). The game would show "COM" there. */
static float seg_dist(float px, float py, const float* a, const float* b) {
    float dx = b[0] - a[0], dy = b[1] - a[1], l = dx * dx + dy * dy;
    float t = l > 0 ? ((px - a[0]) * dx + (py - a[1]) * dy) / l : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - a[0] - t * dx, py - a[1] - t * dy);
}
void gx_texture_mark_racer_tag(int id);
static int head_label_texture(unsigned index) {
    enum { W = 72, H = 60, NP = 11 };
    static const float digits[4][NP][2] = {
        {{14.9f,4.5f},{5,4.5f},{5,9.4f},{13.4f,9.4f},{14.9f,10.9f},{14.9f,13.5f},{13.4f,15},{4.6f,15}},
        {{14.5f,4.5f},{6.1f,4.5f},{4.6f,6},{4.6f,13.5f},{6.1f,15},{13.4f,15},{14.9f,13.5f},{14.9f,10.9f},{13.4f,9.4f},{4.6f,9.4f}},
        {{4.6f,4.5f},{14.9f,4.5f},{14.9f,5.8f},{9,15}},
        {{13.6f,9.7f},{14.6f,8.4f},{14.6f,5.8f},{13.3f,4.5f},{6.2f,4.5f},{4.9f,5.8f},{4.9f,8.4f},{5.9f,9.7f},{13.6f,9.7f}}
    };
    static const int nd[4] = {8, 10, 4, 9};
    static const float eight[7][2] = {{13.6f,9.7f},{14.9f,11},{14.9f,13.7f},{13.6f,15},{5.9f,15},{4.6f,13.7f},{4.6f,11}};
    static const float eight_end[2] = {5.9f, 9.7f};
    static const float letter[7][2] = {{19.7f,15},{19.7f,4.5f},{28.9f,4.5f},{30.4f,6},{30.4f,9},{28.9f,10.5f},{19.7f,10.5f}};
    static const float line[3] = {0, 32, 96};
    uint8_t* px = calloc(W * H, 4);
    if (!px) return -1;
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
        float x = (i + 0.5f) / 2, y = (j + 0.5f) / 2, sx = x - (10 - y) * 0.1f, d = 99;
        for (int k = 0; k + 1 < nd[index]; k++) d = fminf(d, seg_dist(sx, y, digits[index][k], digits[index][k + 1]));
        if (index == 3) for (int k = 0; k < 7; k++) d = fminf(d, seg_dist(sx, y, eight[k], k < 6 ? eight[k + 1] : eight_end));
        for (int k = 0; k < 6; k++) d = fminf(d, seg_dist(sx, y, letter[k], letter[k + 1]));
        d -= 1.6f;
        float ax = fabsf(x - 17.2f), arrow = fmaxf(21.6f - y, (ax * 4.1f + (y - 21.6f) * 6.2f - 6.2f * 4.1f) / 7.43f);
        d = fminf(d, arrow);
        float in = 0.5f - d * 2, out = 0.5f - (d - 1.9f) * 2;
        in = in < 0 ? 0 : in > 1 ? 1 : in; out = out < 0 ? 0 : out > 1 ? 1 : out;
        float shade = y < 8 || y > 20 ? 1 : y > 16 ? 0.68f : 1 - (y - 8) * 0.04f;
        uint8_t* p = px + 4 * (j * W + i);
        for (int c = 0; c < 3; c++) p[c] = (uint8_t)(line[c] + (255 * shade - line[c]) * in);
        p[3] = (uint8_t)(255 * out);
    }
    int id = gx_texture_from_rgba(W, H, px);
    gx_texture_mark_racer_tag(id);  /* placed over the head as the game's own tags are (solo_camera_frame) */
    return id;
}
static void head_label(GxVertex* v, int* tex, unsigned index) {
    static int ids[4] = {-1, -1, -1, -1};
    if (index >= 4) return;
    if (ids[index] < 0) ids[index] = head_label_texture(index);
    if (ids[index] < 0) return;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < 4; i++) {
        x0 = fminf(x0, v[i].tex[0][0]); x1 = fmaxf(x1, v[i].tex[0][0]);
        y0 = fminf(y0, v[i].tex[0][1]); y1 = fmaxf(y1, v[i].tex[0][1]);
    }
    if (x1 <= x0 || y1 <= y0) return;
    *tex = ids[index];
    for (int i = 0; i < 4; i++) {
        v[i].tex[0][0] = (v[i].tex[0][0] - x0) / (x1 - x0);
        v[i].tex[0][1] = (v[i].tex[0][1] - y0) / (y1 - y0);
    }
}

void gx_texture_load_tlut(void);
int gx_texture_lookup(int map);
int gx_texture_copy_target(uint32_t addr, uint32_t w, uint32_t h);
int gx_texture_is_copy(uint32_t addr);
int gx_texture_live(void);
void gx_texture_decode_stats(unsigned long long* count, unsigned long long* bytes);
void gx_texture_new_frame(void);

static GxFrame* g_frame;
static int g_state_dirty = 1;

/* Card centers and interior bounds measured in the native 640x480 Player
 * Entry layout. The shader receives card-local orthographic x/y from the
 * matrix list. The backend still uses the game's viewport and scissor. */
static void shoes_preview_projection(GxUniforms* u, unsigned seat, float wide) {
    float vp[5];
    memcpy(vp, &u->xfr[0x1A], sizeof vp);
    if (vp[0] == 0.0f || vp[1] == 0.0f) return;
    float x = (seat & 1u) ? 548.0f : 253.25f;
    float y = (seat & 2u) ? 327.75f : 196.5f;
    if (wide < 1.0f) wide = 1.0f;
    float card_wide = (u->xfr[GX_XR_WIDE_FLAGS] & GX_WIDE_HUD_43) ? wide : 1.0f;
    x = 320.0f + (x - 320.0f) / card_wide;
    float vx = vp[3] - 2.0f * (float)(u->bp[0x59] & 0x3FF);
    float vy = vp[4] - 2.0f * (float)((u->bp[0x59] >> 10) & 0x3FF);
    const float projection[6] = {
        46.25f / (wide * vp[0]), (x - vx) / vp[0],
        -47.0f / vp[1], (y - vy) / vp[1],
        -1.0f / 999.9f, -1000.0f / 999.9f
    };
    memcpy(&u->xfr[0x20], projection, sizeof projection);
    u->xfr[0x26] = 1;
    u->xfr[GX_XR_WIDE_FLAGS] &= ~GX_WIDE_HUD_43;
}
static unsigned long long g_frames;

void gx_state_dirty(void) { g_state_dirty = 1; }

static void* grow(void* p, uint32_t* cap, uint32_t need, size_t elem) {
    if (need <= *cap) return p;
    uint32_t n = *cap ? *cap : 256;
    while (n < need) n *= 2;
    p = realloc(p, n * elem);
    if (!p) rt_fatal("out of memory (frame)");
    *cap = n;
    return p;
}

/* host time (timebase ticks) for the [perf] breakdown */
static uint64_t g_wait_ticks, g_tex_ticks;
static uint64_t g_wait_total, g_tex_total;  /* never reset ([hitch] deltas) */
uint64_t gx_render_wait_total(void) { return g_wait_total; }  /* read by the GP thread itself (gx_fifo.c) */
static unsigned long long g_verts_total;  /* vertices emitted (after primitive expansion) */
/* Online races, a device that cannot draw 60 pictures a second: lockstep made the whole room wait for it (two
 * Switches, 2026-12-11: 26 fps for everyone at the start line, the cost was draw processing). Such a device now leaves
 * out the DRAWING of some frames: the game still runs every step and writes every draw command (game memory and the
 * checksums are untouched), the host just does not process or present that frame. Host side only. */
static int g_drop;            /* this frame's draws are left out */
static int g_drop_row;        /* frames left out in a row */
static unsigned g_drop_hold;  /* frames until dropping is allowed again (a render-to-texture copy was seen) */
static double g_drop_work;    /* smoothed draw processing per drawn frame, ms */
static unsigned long long g_drop_count;
int gx_frame_dropping(void) { return g_drop; }
static uint64_t g_draw_total;              /* time in gx_draw (decode, state, lookups) */
static uint64_t g_decode_ticks, g_state_ticks;  /* parts of it: vertex decode, state snapshots ([perf]) */
static unsigned g_state_pushes;
static unsigned long long g_feat_ind, g_feat_fog, g_feat_ztex;  /* draws using unimplemented features */
static unsigned long long g_feat_copies, g_feat_copy_z;            /* EFB copies to textures, from depth */
static uint32_t g_feat_copy_fmts;                                   /* their target formats seen (bit per code) */

volatile int g_render_counts_fps;

int gx_online_picture_limit(int pc_cap) {
    if (!netplay_in_session()) return 0;
    if (g_settings.framerate == FR_30) return 30;
    return pc_cap;
}

int gx_take_display_copy(int limit) {
    static int old_limit;
    static uint64_t next, started;
    static unsigned displayed;
    uint64_t now = limit ? platform_now_ns() : 0;
    if (limit != old_limit) {
        old_limit = limit;
        next = started = now;
        displayed = 0;
    }
    if (!limit) return 1;
    if (now + 500000ull < next) return 0;
    uint64_t period = 1000000000ull / (uint64_t)limit;
    next = (now > next + period ? now : next) + period;
    displayed++;
    if (now - started >= 1000000000ull) {
        float fps = (float)(displayed * 1e9 / (double)(now - started));
        overlay_set_fps(fps);
        static uint64_t last_log;
        if (now - last_log >= 10000000000ull) {
            last_log = now;
            rt_log("[display] local online FPS: target %d, displaying %.1f/s", limit, fps);
        }
        displayed = 0;
        started = now;
    }
    return 1;
}
static uint32_t g_nanch;  /* 2D draws of this frame remembered for wide_anchor */
/* Player Entry's 3D models in a wide mode (#35, pe_models_frame): this frame's perspective draws and where they are */
static int g_pe_models;
static int g_sun_race;  /* Sun position applies in races only: menus (Player Entry) keep the game's light */
typedef struct { uint32_t cmd, n; float x, x43; unsigned panel; } PeDraw;

static PeDraw* g_pe;
static uint32_t g_npe, g_cap_pe;
static void pe_add(uint32_t cmd, uint32_t weight, float x, float x43, unsigned panel) {
    g_pe = grow(g_pe, &g_cap_pe, g_npe + 1, sizeof *g_pe);
    g_pe[g_npe++] = (PeDraw){cmd, weight, x, x43, panel};
}

static int air_shoes_card_panel(void) {
    unsigned entry = g_gx.xf_reg[GX_XR_ENTRY_PREVIEW];
    if (!(entry & GX_ENTRY_PREVIEW_AIR_SHOES)) return -1;
    unsigned seat = (entry & ~GX_ENTRY_PREVIEW_AIR_SHOES) >> GX_ENTRY_PREVIEW_SEAT_SHIFT;
    return seat >= 1 && seat <= 4 ? (int)seat - 1 : -1;
}
/* One picture (or two halves) shows a race of 1-2 players, for what is only drawn: the HUD at the screen edges, the race
 * light and effects. GAME_MODE() cannot say it: 8021B8C0 is the number of racers, 8 in a Free Race, but 1 in a Time
 * Attack and whatever a story, a mission or a cup asks for; with any count but 8 and 2 the HUD stood in the middle of a
 * wide screen (a player's pictures, 2026-12-26). A count of 1 is also what the menus hold, so there the first racer must be
 * in a race too: from its first moving state on until the menus are back (g_lone_race). Its state alone is not enough: the
 * scripted jump after a track's last button prompt puts it on 0 in the middle of a race, and a mission's HUD (one racer) went to
 * the middle until the landing (a player's videos, 2026-12-27). The callers leave after eight frames of the menu flag. Three and
 * four players split the screen: no. */
static int g_lone_race;  /* frame(): the first racer has been in a race since the menus */
static int race_shown(void) {
    if (GAME_MODE() == GAME_TOP_MODE_RACE) return 1;
    const uint32_t humans = ld32(GAME_HUMAN_COUNT), racers = ld32(GAME_TOP_MODE);
    if (ld32(GAME_MENU_FLAG) || humans < 1 || humans > 2 || racers < 1 || racers > 8) return 0;
    return racers > 1 || g_lone_race || ld8(GAME_PLAYERS + 0x1034u) != 0;
}
static GxFrame* frame(void) {
    if (!g_frame) {
        uint64_t t = rt_ticks();
        g_frame = render_take_free_frame();
        { uint64_t d = rt_ticks() - t; g_wait_ticks += d; g_wait_total += d; }
        g_frame->ncmds = g_frame->nverts = g_frame->nunis = g_frame->nretired = g_frame->nxchunks = g_frame->nxtabs = 0;
        g_frame->has_sun = 0;
        g_frame->ambient = 0.0f;
        g_frame->nidx = 0;
        /* the wide screen modes (gx_render.h GX_XR_WIDE_K): one factor for the whole frame */
        float k = settings_wide_k();
        g_frame->wide_k = k;
        memcpy(&g_gx.xf_reg[GX_XR_WIDE_K], &k, 4);
        /* fit window: the race HUD at the screen edges; menus stay 4:3 in the middle (their rows of
         * text and icons would come apart) */
        /* the menu flag blips to 1 for single frames during races: the HUD leaves the edges only after
         * 8 menu frames in a row */
        static unsigned menu_frames;
        /* after the finish line (results screen: menu flag 0) the rank/name/time rows must stay together. A mission can
         * end with nobody over the line: there the phase must have been something else in this race first */
        static int phase_moved;
        if (ld8(0x81A0D740u + 0x1034u) == 1) phase_moved = 0;  /* player 1 on the start line */
        if (ld32(GAME_RACE_PHASE) != GAME_RACE_FINISHED) phase_moved = 1;
        const int race_results = ld32(GAME_RACE_PHASE) == GAME_RACE_FINISHED && (phase_moved || race_phase_finished()) && !online_own_still_racing();
        menu_frames = ld32(GAME_MENU_FLAG) || race_results ? menu_frames + 1 : 0;
        /* not in a story: its staged scenes run with one racer and no menu between, and their texts stay in the middle */
        if (ld32(GAME_TOP_MODE) != 1u || ld32(0x81A16CA0u) == 100u) g_lone_race = 0;
        else if (ld32(GAME_MENU_FLAG)) { if (menu_frames >= 8) g_lone_race = 0; }
        else if (ld8(GAME_PLAYERS + 0x1034u) != 0) g_lone_race = 1;
        static int shown;  /* the menu flag blips in races: what was shown before it stands until menu_frames says so */
        if (!ld32(GAME_MENU_FLAG)) shown = race_shown(); else if (ld32(GAME_TOP_MODE) != 1u) shown |= race_shown();
        int racing = (shown ||
                      netplay_solo_count(ld32(GAME_HUMAN_COUNT))) && menu_frames < 8;
        /* bloom: races only. Mode 8 alone stays on in menus (character select / Player Entry after a race,
         * notes/game-addresses.md), so also the menu flag, 8 frames in a row to leave (it blips in races);
         * the results screen (menu flag 0) keeps it */
        static unsigned bloom_menu_frames;
        bloom_menu_frames = ld32(GAME_MENU_FLAG) ? bloom_menu_frames + 1 : 0;
        g_frame->picture_tick = (unsigned)g_frames;
        g_frame->stage = ld8(0x81A16CABu);  /* stage number, also used by time_trial.c */
        {
            int mods_stage_replaced(int n);
            if (mods_stage_replaced(g_frame->stage)) g_frame->stage = 0;  /* a mod's stage keeps its own sky and colours */
            void extra_stages_frame(void);
            extra_stages_frame();
        }
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)  /* the optional sky panoramas: SDL platforms (2026-12-18) */
        /* The intro uses camera zero. During online play follow the same viewport
         * as the full-screen picture, including the borrowed view for seats 5-8.
         * Local split-screen has no single rotation for a full-frame panorama. */
        int netplay_view_player(void);
        unsigned humans = ld32(GAME_HUMAN_COUNT);
        int sky_camera = humans == 1 ? 0 : netplay_view_player();
        g_frame->sky_view = sky_camera >= 0 && sky_camera < 4 && (unsigned)sky_camera < humans;
        if (g_frame->sky_view)
            for (unsigned j = 0; j < 9; j++)
                g_frame->sky_basis[j] = u32_as_f32(ld32(0x81A0583Cu + 0x30u * sky_camera + (j / 3 * 4 + j % 3) * 4));
#endif
        g_frame->in_race = shown && bloom_menu_frames < 8;
        {   /* not on Player Entry: the race flags stay set there, and the ready card's racer went dark */
            int game_menu_screen(void);
            g_sun_race = g_frame->in_race && game_menu_screen() != 0x18;
        }
        {   /* Metal City's sunlight (user, 2026-12-16: "pretty pale and a little gray ... could use some livening up"):
             * on every device, the race picture's 3D draws get a little more colour and contrast and a warmer, brighter
             * sun (gx.frag, GX_XR_GRADE). Render only; the HUD, menus and other tracks are unchanged. */
            uint32_t grade = 0;
            if (g_sun_race && g_frame->stage == 1)
                grade = 132u << 24 | 110u << 16 | 108u << 8 | 5u;  /* saturation 1.32, contrast 1.10, brightness 1.08, warmth 5 % */
            { int party_theme(void); if (!grade && !g_frame->in_race && party_theme()) grade = 1u; }   /* Party Race's menus in their dark mode (party.c) */
            if (g_gx.xf_reg[GX_XR_GRADE] != grade) { g_gx.xf_reg[GX_XR_GRADE] = grade; g_gx.regs_dirty = 1; }
        }
        /* speed blur (PC): from 120 km/h up to full at 270, a step more while boosting; eased so a boost starts
         * and ends smoothly (about 0.2 s) */
        {
            static float blur_now;
            float kmh = 0.0f, target = 0.0f;
            int boosting = 0;
            if ((g_settings.speed_blur > 0 || g_settings.pc_effects > 0) && g_frame->in_race && boost_hold_view_speed(&kmh, &boosting)) {
                target = (kmh - 120.0f) / 150.0f;
                target = target < 0.0f ? 0.0f : target > 1.0f ? 1.0f : target;
                if (boosting) target += 0.4f;
            }
            blur_now += (target - blur_now) * 0.15f;
            g_frame->speed_blur = blur_now < 0.005f ? 0.0f : blur_now;
            g_frame->shock = g_frame->in_race ? boost_hold_shock() : -1.0f;
        }
        /* the HUD goes to the edges whenever the picture is wide: Fit to screen, or an online session or recording
         * whose (host's) camera is wide on a machine set to 4:3 (the joiner's HUD stayed in the middle, 2026-11-14) */
        int fit = g_settings.screen == SCREEN_FIT || g_settings.screen == SCREEN_WIDE || (settings_wide_k_fixed() && k > 1.0f);
        g_gx.xf_reg[GX_XR_WIDE_FLAGS] =
            fit ? GX_WIDE_HUD_43 | (racing ? GX_WIDE_HUD_EDGES : 0u) : g_settings.hud_stretch ? 0u : GX_WIDE_HUD_43;
        {
            static uint32_t last_fl = ~0u;
            if (g_gx.xf_reg[GX_XR_WIDE_FLAGS] != last_fl && k > 1.0f)
                rt_log("[wide] frame %llu: game mode %u, menu flag %u, race phase %X, HUD flags %u", g_frames,
                       GAME_MODE(), ld32(GAME_MENU_FLAG), ld32(GAME_RACE_PHASE), g_gx.xf_reg[GX_XR_WIDE_FLAGS]);
            last_fl = g_gx.xf_reg[GX_XR_WIDE_FLAGS];
        }
        {
            int game_menu_screen(void);  /* netplay.c: the menu task's screen, 0x18 = Player Entry */
            g_pe_models = k > 1.0f && (g_gx.xf_reg[GX_XR_WIDE_FLAGS] & GX_WIDE_HUD_43) && !racing &&
                          game_menu_screen() == 0x18;
            g_npe = 0;
        }
        float shoes_charge_zoom(void);  /* shoes_gear.c: the start charge pulls the camera in */
        float fov = (float)g_fov_scale * boost_hold_fov() * shoes_charge_zoom();  /* Super Sonic's held boost widens the view */
        /* Running Shoes (Sonic's / Shadow's Shoes): their own field of view in a race, 120% by default (user, 2026-12-11:
         * they look best wide; the player can change it). Only when every view this screen shows is a Shoes racer:
         * online the own racer, offline every human racer. Picture only; other gears keep the player's setting. */
        int shoes_view_racers(void);
        if (racing && shoes_view_racers()) fov = (float)g_settings.shoes_fov / 100.0f * boost_hold_fov();
        memcpy(&g_gx.xf_reg[GX_XR_FOV], &fov, 4);
        float asp = settings_game_k() / k;  /* render the local view within the game's shared visibility */
        memcpy(&g_gx.xf_reg[GX_XR_ASPECT], &asp, 4);
        g_gx.regs_dirty = 1;
        g_gx.xfm_dirty = ~0u;  /* every chunk is copied into this frame's pool once */
        g_state_dirty = 1;
        gx_texture_new_frame();
        g_nanch = 0;
    }
    return g_frame;
}

/* every racer this screen shows rides Running Shoes (see the FOV above) */
int shoes_view_racers(void) {
    int shoes_racer_on(uint32_t racer), shadow_shoes_racer(uint32_t racer), netplay_view_player(void);
    int v = netplay_view_player();
    unsigned from = v >= 0 ? (unsigned)v : 0u, to = v >= 0 ? (unsigned)v + 1u : ld32(GAME_HUMAN_COUNT);
    if (to > 8u || from >= to) return 0;
    for (unsigned i = from; i < to; i++) {
        uint32_t r = GAME_PLAYERS + i * GAME_PLAYER_SIZE;
        if (!shoes_racer_on(r) && !shadow_shoes_racer(r)) return 0;
    }
    return 1;
}

void gx_frame_retire(int id) {
    GxFrame* f = frame();
    f->retired = grow(f->retired, &f->cap_retired, f->nretired + 1, sizeof(int));
    f->retired[f->nretired++] = id;
}

static GxCmd* push_cmd(int type) {
    GxFrame* f = frame();
    f->cmds = grow(f->cmds, &f->cap_cmds, f->ncmds + 1, sizeof(GxCmd));
    GxCmd* c = &f->cmds[f->ncmds++];
    memset(c, 0, sizeof *c);
    c->type = (uint8_t)type;
    return c;
}

/* Online play, each player's own view (docs/ONLINE.md): which halves of a two-player split screen this
 * frame drew 3D into: bit 0 the top, bit 1 the bottom (a full-width, half-height viewport with a
 * perspective projection). Read and cleared at the frame's XFB copy. */
static unsigned g_split_seen, g_quad_seen;
static int g_shared_standings;
static void note_split_view(void) {
    const uint32_t* xr = g_gx.xf_reg;
    if (xr[0x26] != 0) return;  /* orthographic: 2D (the HUD) */
    float xs, ys, yo;
    memcpy(&xs, &xr[0x1A], 4); memcpy(&ys, &xr[0x1B], 4); memcpy(&yo, &xr[0x1E], 4);
    if (xs < 0) xs = -xs;
    if (ys < 0) ys = -ys;
    if (ys != 120.0f) return;
    float vy = yo - ys - (float)(((g_gx.bp[0x59] >> 10) & 0x3FF) * 2);
    int row = fabsf(vy) < 1.0f ? 0 : fabsf(vy - 240.0f) < 1.0f ? 1 : -1;
    if (row < 0) return;
    if (xs == 320.0f) g_split_seen |= 1u << row;
    else if (xs == 160.0f) {
        float xo;
        memcpy(&xo, &xr[0x1D], 4);
        float vx = xo - xs - (float)((g_gx.bp[0x59] & 0x3FF) * 2);
        if (fabsf(vx) < 1.0f) g_quad_seen |= 1u << (2 * row);
        else if (fabsf(vx - 320.0f) < 1.0f) g_quad_seen |= 1u << (2 * row + 1);
    }
}

/* Sun position (PC picture option, setting sun_pos): the game's sun is a light placed far out (Metal City: about
 * 9,300 units overhead, in eye space). Without the game's world axes this tilts it relative to the camera, from the
 * original towards a low sun 25 degrees above the horizon: ahead (into the sun, like an evening run), to the right,
 * or behind. Only the copy the renderer draws with changes (lit racers, boards and objects, and the sun shadows and
 * rays follow); the track's painted-in light stays, and game memory is never touched. */
static void sun_tilt(float* p) {
    int mode = g_sun_race ? g_settings.sun_pos : 0;  /* a low sun behind the camera left Player Entry racers nearly black */
    float l2 = p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
    if (mode <= 0 || !(l2 > 1e6f) || l2 > 1e38f) return;
    float l = sqrtf(l2), u[3] = {p[0] / l, p[1] / l, p[2] / l};
    float fw[3] = {0.0f, 0.0f, -1.0f}, d = -u[2];  /* the camera looks down -z */
    float f[3] = {fw[0] - u[0] * d, fw[1] - u[1] * d, fw[2] - u[2] * d};
    float fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (fl < 1e-3f) return;
    f[0] /= fl, f[1] /= fl, f[2] /= fl;
    float r[3] = {u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]};
    const float* h = mode == 1 ? f : mode == 2 ? r : NULL;
    float hb[3] = {-f[0], -f[1], -f[2]};
    if (!h) h = hb;
    const float se = 0.4226f, ce = 0.9063f;  /* 25 degrees */
    for (int k = 0; k < 3; k++) p[k] = (u[k] * se + h[k] * ce) * l;
}

/* a state snapshot: copies of the XF memory chunks changed since the last one, a new chunk table
 * when any did, and a new register block only when a BP or XF register was written and differs.
 * A STATE command is pushed only when either changed. */
static void push_state(void) {
    GxFrame* f = frame();
    static uint32_t xtab[32];
    uint32_t dirty = g_gx.xfm_dirty & ((1u << GX_XFM_CHUNKS) - 1);
    for (int i = 0; i < GX_XFM_CHUNKS; i++) {
        if (!(dirty & (1u << i))) continue;
        f->xchunks = grow(f->xchunks, &f->cap_xchunks, (f->nxchunks + 1) * GX_XFM_CHUNK, sizeof(uint32_t));
        memcpy(f->xchunks + (size_t)f->nxchunks * GX_XFM_CHUNK, g_gx.xf_mem + i * GX_XFM_CHUNK, GX_XFM_CHUNK * 4);
        if (g_settings.sun_pos > 0)  /* lights 0-7 (0x600-0x67F) in this chunk: the far ones tilted */
            for (uint32_t a = 0x600; a < 0x680; a += 16) {
                uint32_t pa = a + 10;
                if (pa / GX_XFM_CHUNK != (uint32_t)i || (pa + 2) / GX_XFM_CHUNK != (uint32_t)i) continue;
                float* p = (float*)(f->xchunks + (size_t)f->nxchunks * GX_XFM_CHUNK + pa % GX_XFM_CHUNK);
                sun_tilt(p);
            }
        xtab[i] = f->nxchunks++;
    }
    g_gx.xfm_dirty = 0;
    g_state_dirty = 0;
    int new_tab = dirty || !f->nxtabs;
    if (new_tab) {
        f->xtabs = grow(f->xtabs, &f->cap_xtabs, f->nxtabs + 1, sizeof(GxXTab));
        memcpy(f->xtabs[f->nxtabs++].xtab, xtab, sizeof xtab);
    }
    int new_regs = 0;
    if (g_gx.regs_dirty) {
        g_gx.regs_dirty = 0;
        const uint32_t* xf = g_gx.xf_reg;
        uint32_t shadow_xf[sizeof g_gx.xf_reg / sizeof *xf];
        if (xf[GX_XR_SHADOW_COLORS] > 1u) {  /* 1 = Sonic in gold: textures only (gx_texture.c) */
            memcpy(shadow_xf, xf, sizeof shadow_xf);
            /* Keep the native lighting and alpha on the generated model. The lens
             * material reaches GX as teal with 70% opacity. */
            for (int channel = 0x0C; channel <= 0x0D; channel++) {
                if (xf[channel] >> 8 == 0xC0C0C0u)
                    shadow_xf[channel] = 0xF5F5F500u | (xf[channel] & 255u);
                else if (xf[channel] == 0x009678B2u)
                    shadow_xf[channel] = 0x1E8C3AB2u;
            }
            xf = shadow_xf;
        }
        const GxUniforms* p = f->nunis ? &f->unis[f->nunis - 1] : NULL;
        if (!p || memcmp(p->bp, g_gx.bp, sizeof p->bp) || memcmp(p->xfr, xf, sizeof p->xfr) ||
            memcmp(p->konst, g_gx.konst, sizeof p->konst)) {
            f->unis = grow(f->unis, &f->cap_unis, f->nunis + 1, sizeof(GxUniforms));
            GxUniforms* u = &f->unis[f->nunis++];
            memcpy(u->bp, g_gx.bp, sizeof u->bp);
            memcpy(u->xfr, xf, sizeof u->xfr);
            unsigned card = u->xfr[GX_XR_ENTRY_CARD] & ~32u;
            if (card && card <= 8 && u->xfr[0x26]) {
                /* All layers of the native card, including stats drawn outside the
                 * object matrix. Repack the two 2x2 banks into two rows of four. */
                unsigned i = card - 1;
                float p[4];
                memcpy(p, u->xfr + 0x20, sizeof p);
                /* Native centers (168,203.5) at 295 x 131 spacing.
                 * Use the available width, leaving space for the portraits
                 * above and below each card. The HUD shader divides X by k. */
                float k = fmaxf(1.0f, f->wide_k);
                float scale = fminf(0.88f, 0.52f * k);
                float sx = (u->xfr[GX_XR_WIDE_FLAGS] & GX_WIDE_HUD_43) ? scale : scale / k;
                float dx = (i & 2) ? 299.5f : -290.5f;
                float y = (i & 4) ? 336.0f : 209.0f;
                float old_y = (i & 2) ? 334.5f : 203.5f;
                p[0] *= sx;
                p[1] = sx * (p[1] + dx / 320.0f);
                p[2] *= scale;
                p[3] = scale * (p[3] - 1.0f + old_y / 240.0f) + 1.0f - y / 240.0f;
                memcpy(u->xfr + 0x20, p, sizeof p);
            }
            /* Menu models share the cards' coordinate system regardless of race FOV. */
            if (u->xfr[GX_XR_ENTRY_PREVIEW]) u->xfr[GX_XR_FOV] = 0;
            unsigned entry = u->xfr[GX_XR_ENTRY_PREVIEW];
            if ((entry & 3u) == GX_ENTRY_PREVIEW_ORTHO)
                shoes_preview_projection(u, (entry >> GX_ENTRY_PREVIEW_SEAT_SHIFT) - 1, f->wide_k);
            uint32_t char_slots_card_dy(void);
            const uint32_t card_dy = entry ? char_slots_card_dy() : 0;
            if (card_dy) {  /* the cards moved down for the added characters' tiles: their figures go with them */
                float p3;
                memcpy(&p3, &u->xfr[0x23], 4);
                p3 += (u->xfr[0x26] ? -1.0f : 1.0f) * (float)card_dy / 240.0f;
                memcpy(&u->xfr[0x23], &p3, 4);
            }
            memcpy(u->konst, g_gx.konst, sizeof u->konst);
            new_regs = 1;
            note_split_view();
        }
    }
    if (!new_tab && !new_regs) return;
    GxCmd* c = push_cmd(GXC_STATE);
    c->a = f->nunis - 1;
    c->b = f->nxtabs - 1;
}

/* ---- vertex decoding ---- */
static inline uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static float comp(const uint8_t** pp, int fmt, float scale) {
    const uint8_t* p = *pp;
    float v;
    switch (fmt) {
    case 0: v = p[0]; *pp += 1; break;
    case 1: v = (int8_t)p[0]; *pp += 1; break;
    case 2: v = rd16(p); *pp += 2; break;
    case 3: v = (int16_t)rd16(p); *pp += 2; break;
    default: { uint32_t u = rd32(p); memcpy(&v, &u, 4); *pp += 4; return v; }
    }
    return v * scale;
}

static void color(const uint8_t* p, int fmt, float* o) {
    uint32_t r, g, b, a = 255;
    switch (fmt) {
    case 0: { uint16_t v = rd16(p); r = (v >> 11) * 255 / 31; g = ((v >> 5) & 63) * 255 / 63; b = (v & 31) * 255 / 31; break; }
    case 1: case 2: r = p[0]; g = p[1]; b = p[2]; break;
    case 3: { uint16_t v = rd16(p); r = (v >> 12) * 17; g = ((v >> 8) & 15) * 17; b = ((v >> 4) & 15) * 17; a = (v & 15) * 17; break; }
    case 4: { uint32_t v = (uint32_t)p[0] << 16 | p[1] << 8 | p[2];
              r = ((v >> 18) & 63) * 255 / 63; g = ((v >> 12) & 63) * 255 / 63; b = ((v >> 6) & 63) * 255 / 63; a = (v & 63) * 255 / 63; break; }
    default: r = p[0]; g = p[1]; b = p[2]; a = p[3]; break;
    }
    o[0] = r / 255.0f; o[1] = g / 255.0f; o[2] = b / 255.0f; o[3] = a / 255.0f;
}

static const int k_csize[8] = {1, 1, 2, 2, 4, 0, 0, 0};
static const int k_colsize[8] = {2, 3, 4, 2, 3, 4, 0, 0};

/* Vertex decoding: everything derived from the CP registers (VCD, VAT, array bases, matrix indices)
 * is worked out once per draw, as it cannot change inside one; every output field is written
 * explicitly. Attribute data is direct (in the stream) or indexed into an array. */
typedef struct DAttr { int type, fmt, n; float scale; uint32_t base, stride; } DAttr;
typedef struct DecodePlan {
    float pnmtx, tmtx[8];       /* defaults from MATINDEX A/B */
    int pnmtx_direct, tmtx_direct[8];
    DAttr pos, nrm, col[2], tex[8];
    int nrm_direct_size, nrm_idx_extra;  /* NBT: the binormal/tangent bytes to skip */
} DecodePlan;

static void dattr(DAttr* d, int type, int arr) {
    d->type = type;
    d->base = g_gx.cp[0xA0 + arr] & 0x03FFFFFF;
    d->stride = g_gx.cp[0xB0 + arr] & 0xFF;
}

static void plan_init(DecodePlan* pl, int vat) {
    uint32_t lo = g_gx.cp[0x50], hi = g_gx.cp[0x60];
    uint32_t a = g_gx.cp[0x70 + vat], b = g_gx.cp[0x80 + vat], cc = g_gx.cp[0x90 + vat];
    uint32_t mia = g_gx.cp[0x30], mib = g_gx.cp[0x40];
    pl->pnmtx = (float)(mia & 63);
    pl->pnmtx_direct = lo & 1;
    for (int i = 0; i < 8; i++) {
        pl->tmtx[i] = (float)(i < 4 ? (mia >> (6 + 6 * i)) & 63 : (mib >> (6 * (i - 4))) & 63);
        pl->tmtx_direct[i] = (lo >> (1 + i)) & 1;
    }
    dattr(&pl->pos, (lo >> 9) & 3, 0);
    pl->pos.fmt = (a >> 1) & 7;
    pl->pos.n = (a & 1) ? 3 : 2;
    pl->pos.scale = 1.0f / (float)(1u << ((a >> 4) & 31));
    dattr(&pl->nrm, (lo >> 11) & 3, 1);
    pl->nrm.fmt = (a >> 10) & 7;
    pl->nrm.n = 3;
    pl->nrm.scale = pl->nrm.fmt == 1 ? 1.0f / 64 : pl->nrm.fmt == 3 ? 1.0f / 16384 : 1.0f;
    int nbt = (a >> 9) & 1, three_idx = nbt && ((a >> 31) & 1);
    pl->nrm_direct_size = (nbt ? 9 : 3) * k_csize[pl->nrm.fmt];
    pl->nrm_idx_extra = three_idx ? 2 * (pl->nrm.type == 2 ? 1 : 2) : 0;
    for (int c = 0; c < 2; c++) {
        dattr(&pl->col[c], (lo >> (13 + 2 * c)) & 3, 2 + c);
        pl->col[c].fmt = c == 0 ? (a >> 14) & 7 : (a >> 18) & 7;
    }
    static const struct { int word, cnt, fmt, shft; } tex[8] = {
        {0, 21, 22, 25}, {1, 0, 1, 4}, {1, 9, 10, 13}, {1, 18, 19, 22}, {1, 27, 28, -1}, {2, 5, 6, 9}, {2, 14, 15, 18}, {2, 23, 24, 27}};
    for (int i = 0; i < 8; i++) {
        dattr(&pl->tex[i], (hi >> (2 * i)) & 3, 4 + i);
        uint32_t w = tex[i].word == 0 ? a : tex[i].word == 1 ? b : cc;
        pl->tex[i].fmt = (w >> tex[i].fmt) & 7;
        pl->tex[i].n = ((w >> tex[i].cnt) & 1) ? 2 : 1;
        int shft = tex[i].shft >= 0 ? (int)((w >> tex[i].shft) & 31) : (int)(cc & 31);  /* TEX4SHFT is in VAT C */
        pl->tex[i].scale = 1.0f / (float)(1u << shft);
    }
}

static inline const uint8_t* pattr(const uint8_t** pp, const DAttr* d) {
    if (d->type == 1) return *pp;
    uint32_t idx = d->type == 2 ? (*pp)[0] : rd16(*pp);
    *pp += d->type == 2 ? 1 : 2;
    return mem_phys(d->base + idx * d->stride);
}

static void decode_planned(const uint8_t** pp, const DecodePlan* pl, GxVertex* v) {
    const uint8_t* p = *pp;
    v->pos[3] = pl->pnmtx_direct ? (float)*p++ : pl->pnmtx;
    for (int i = 0; i < 8; i++) v->tmtx[i] = pl->tmtx_direct[i] ? (float)*p++ : pl->tmtx[i];
    v->pos[0] = v->pos[1] = v->pos[2] = 0.0f;
    if (pl->pos.type) {
        const uint8_t* q = pattr(&p, &pl->pos);
        for (int k = 0; k < pl->pos.n; k++) v->pos[k] = comp(&q, pl->pos.fmt, pl->pos.scale);
        if (pl->pos.type == 1) p += pl->pos.n * k_csize[pl->pos.fmt];
    }
    v->nrm[0] = v->nrm[1] = v->nrm[2] = v->nrm[3] = 0.0f;
    if (pl->nrm.type) {
        const uint8_t* q = pattr(&p, &pl->nrm);
        for (int k = 0; k < 3; k++) v->nrm[k] = comp(&q, pl->nrm.fmt, pl->nrm.scale);
        if (pl->nrm.type == 1) p += pl->nrm_direct_size;
        else p += pl->nrm_idx_extra;
    }
    for (int c = 0; c < 2; c++) {
        if (!pl->col[c].type) { v->col[c][0] = v->col[c][1] = v->col[c][2] = v->col[c][3] = 1.0f; continue; }
        const uint8_t* q = pattr(&p, &pl->col[c]);
        color(q, pl->col[c].fmt, v->col[c]);
        if (pl->col[c].type == 1) p += k_colsize[pl->col[c].fmt];
    }
    for (int i = 0; i < 8; i++) {
        v->tex[i][0] = v->tex[i][1] = 0.0f;
        const DAttr* d = &pl->tex[i];
        if (!d->type) continue;
        const uint8_t* q = pattr(&p, d);
        for (int k = 0; k < d->n; k++) v->tex[i][k] = comp(&q, d->fmt, d->scale);
        if (d->type == 1) p += d->n * k_csize[d->fmt];
    }
    *pp = p;
}

/* ---- fast vertex decoding ----
 * The same results as decode_planned (bit for bit; SR_DECODECHECK=1 runs both and compares), with
 * the per-component format switches resolved once per draw: each attribute gets a reader for its
 * format and component count, colours convert through tables, and only the texture coordinates a
 * draw has are decoded. */
typedef void (*CompRd)(const uint8_t* q, float scale, float* o);
#define RD_FN(name, n, expr)                                                     \
    static void name(const uint8_t* q, float scale, float* o) {                 \
        (void)scale;                                                             \
        for (int k = 0; k < n; k++) o[k] = expr;                                 \
    }
RD_FN(rd_u8_1, 1, (float)q[k] * scale)
RD_FN(rd_u8_2, 2, (float)q[k] * scale)
RD_FN(rd_u8_3, 3, (float)q[k] * scale)
RD_FN(rd_s8_1, 1, (float)(int8_t)q[k] * scale)
RD_FN(rd_s8_2, 2, (float)(int8_t)q[k] * scale)
RD_FN(rd_s8_3, 3, (float)(int8_t)q[k] * scale)
RD_FN(rd_u16_1, 1, (float)rd16(q + 2 * k) * scale)
RD_FN(rd_u16_2, 2, (float)rd16(q + 2 * k) * scale)
RD_FN(rd_u16_3, 3, (float)rd16(q + 2 * k) * scale)
RD_FN(rd_s16_1, 1, (float)(int16_t)rd16(q + 2 * k) * scale)
RD_FN(rd_s16_2, 2, (float)(int16_t)rd16(q + 2 * k) * scale)
RD_FN(rd_s16_3, 3, (float)(int16_t)rd16(q + 2 * k) * scale)
static inline float rdf(const uint8_t* q) { uint32_t u = rd32(q); float f; memcpy(&f, &u, 4); return f; }
RD_FN(rd_f_1, 1, rdf(q + 4 * k))
RD_FN(rd_f_2, 2, rdf(q + 4 * k))
RD_FN(rd_f_3, 3, rdf(q + 4 * k))
static const CompRd k_rd[5][4] = {{NULL, rd_u8_1, rd_u8_2, rd_u8_3},     {NULL, rd_s8_1, rd_s8_2, rd_s8_3},
                                  {NULL, rd_u16_1, rd_u16_2, rd_u16_3},  {NULL, rd_s16_1, rd_s16_2, rd_s16_3},
                                  {NULL, rd_f_1, rd_f_2, rd_f_3}};  /* formats 4-7 read as float, as comp() does */
static CompRd rd_for(int fmt, int n) { return k_rd[fmt > 4 ? 4 : fmt][n]; }

/* colour channel tables: exactly color()'s integer expansion followed by / 255.0f */
static float g_lut4[16], g_lut5[32], g_lut6[64], g_lut8[256];
static void col_luts(void) {
    for (int i = 0; i < 16; i++) g_lut4[i] = (float)(uint32_t)(i * 17) / 255.0f;
    for (int i = 0; i < 32; i++) g_lut5[i] = (float)(uint32_t)(i * 255 / 31) / 255.0f;
    for (int i = 0; i < 64; i++) g_lut6[i] = (float)(uint32_t)(i * 255 / 63) / 255.0f;
    for (int i = 0; i < 256; i++) g_lut8[i] = (float)(uint32_t)i / 255.0f;
}
typedef void (*ColRd)(const uint8_t* p, float* o);
static void col_565(const uint8_t* p, float* o) {
    uint16_t v = rd16(p);
    o[0] = g_lut5[v >> 11]; o[1] = g_lut6[(v >> 5) & 63]; o[2] = g_lut5[v & 31]; o[3] = 1.0f;
}
static void col_888(const uint8_t* p, float* o) { o[0] = g_lut8[p[0]]; o[1] = g_lut8[p[1]]; o[2] = g_lut8[p[2]]; o[3] = 1.0f; }
static void col_4444(const uint8_t* p, float* o) {
    uint16_t v = rd16(p);
    o[0] = g_lut4[v >> 12]; o[1] = g_lut4[(v >> 8) & 15]; o[2] = g_lut4[(v >> 4) & 15]; o[3] = g_lut4[v & 15];
}
static void col_6666(const uint8_t* p, float* o) {
    uint32_t v = (uint32_t)p[0] << 16 | p[1] << 8 | p[2];
    o[0] = g_lut6[(v >> 18) & 63]; o[1] = g_lut6[(v >> 12) & 63]; o[2] = g_lut6[(v >> 6) & 63]; o[3] = g_lut6[v & 63];
}
static void col_8888(const uint8_t* p, float* o) { o[0] = g_lut8[p[0]]; o[1] = g_lut8[p[1]]; o[2] = g_lut8[p[2]]; o[3] = g_lut8[p[3]]; }
static const ColRd k_col[8] = {col_565, col_888, col_888, col_4444, col_6666, col_8888, col_8888, col_8888};

typedef struct FastAttr {
    int type, adv; float scale; uint32_t base, stride; CompRd rd;
    const uint8_t* host; uint32_t hlen;  /* indexed data read from a host copy instead (rr_anim_skin_map) */
} FastAttr;
typedef struct FastPlan {
    float pnmtx, tmtx[8];
    int pnmtx_direct, any_tmtx_direct, tmtx_direct[8];
    FastAttr pos, nrm, tex[8];
    int ntex, texi[8];  /* the texture coordinates present, in order */
    int col_type[2], col_adv[2];
    uint32_t col_base[2], col_stride[2];
    ColRd col[2];
    int nrm_skip;       /* bytes after the normal: NBT direct data or extra indices */
} FastPlan;

static void fast_attr(FastAttr* f, const DAttr* d, int n) {
    f->type = d->type; f->scale = d->scale; f->base = d->base; f->stride = d->stride;
    f->host = NULL; f->hlen = 0;
    f->rd = rd_for(d->fmt, n);
    f->adv = d->type == 1 ? n * k_csize[d->fmt] : d->type == 2 ? 1 : 2;  /* direct data, or the index */
}

static void fast_plan_init(FastPlan* fp, const DecodePlan* pl) {
    static int luts;
    if (!luts) { col_luts(); luts = 1; }
    fp->pnmtx = pl->pnmtx;
    fp->pnmtx_direct = pl->pnmtx_direct;
    fp->any_tmtx_direct = 0;
    for (int i = 0; i < 8; i++) {
        fp->tmtx[i] = pl->tmtx[i];
        fp->tmtx_direct[i] = pl->tmtx_direct[i];
        fp->any_tmtx_direct |= pl->tmtx_direct[i];
    }
    fast_attr(&fp->pos, &pl->pos, pl->pos.n);
    fast_attr(&fp->nrm, &pl->nrm, 3);
    if (pl->nrm.type == 1) fp->nrm.adv = pl->nrm_direct_size;
    fp->nrm_skip = pl->nrm.type >= 2 ? pl->nrm_idx_extra : 0;
    for (int c = 0; c < 2; c++) {
        fp->col_type[c] = pl->col[c].type;
        fp->col_base[c] = pl->col[c].base;
        fp->col_stride[c] = pl->col[c].stride;
        fp->col[c] = k_col[pl->col[c].fmt & 7];
        fp->col_adv[c] = pl->col[c].type == 1 ? k_colsize[pl->col[c].fmt] : pl->col[c].type == 2 ? 1 : 2;
    }
    fp->ntex = 0;
    for (int i = 0; i < 8; i++) {
        fast_attr(&fp->tex[i], &pl->tex[i], pl->tex[i].n);
        if (pl->tex[i].type) fp->texi[fp->ntex++] = i;
    }
}

/* the attribute's data: in the stream (direct) or in its array (indexed); p moves past it */
static inline const uint8_t* fattr(const uint8_t** pp, int type, int adv, uint32_t base, uint32_t stride) {
    const uint8_t* p = *pp;
    *pp = p + adv;
    if (type == 1) return p;
    uint32_t idx = type == 2 ? p[0] : rd16(p);
    return mem_phys(base + idx * stride);
}

/* the same for a position or normal, which may come from a racer's skinned copy (rr_anim.c, render only) */
static inline const uint8_t* fattr_h(const uint8_t** pp, const FastAttr* d) {
    if (__builtin_expect(d->host == NULL, 1)) return fattr(pp, d->type, d->adv, d->base, d->stride);
    const uint8_t* p = *pp;
    *pp = p + d->adv;
    if (d->type == 1) return p;
    uint32_t off = (d->type == 2 ? p[0] : rd16(p)) * d->stride;
    return off < d->hlen ? d->host + off : mem_phys(d->base + off);
}

static void decode_fast(const uint8_t** pp, const FastPlan* fp, GxVertex* v) {
    const uint8_t* p = *pp;
    v->pos[3] = fp->pnmtx_direct ? (float)*p++ : fp->pnmtx;
    if (fp->any_tmtx_direct) {
        for (int i = 0; i < 8; i++) v->tmtx[i] = fp->tmtx_direct[i] ? (float)*p++ : fp->tmtx[i];
    } else {
        memcpy(v->tmtx, fp->tmtx, sizeof v->tmtx);
    }
    v->pos[0] = v->pos[1] = v->pos[2] = 0.0f;
    if (fp->pos.type) fp->pos.rd(fattr_h(&p, &fp->pos), fp->pos.scale, v->pos);
    v->nrm[0] = v->nrm[1] = v->nrm[2] = v->nrm[3] = 0.0f;
    if (fp->nrm.type) {
        fp->nrm.rd(fattr_h(&p, &fp->nrm), fp->nrm.scale, v->nrm);
        p += fp->nrm_skip;
    }
    for (int c = 0; c < 2; c++) {
        if (!fp->col_type[c]) { v->col[c][0] = v->col[c][1] = v->col[c][2] = v->col[c][3] = 1.0f; continue; }
        fp->col[c](fattr(&p, fp->col_type[c], fp->col_adv[c], fp->col_base[c], fp->col_stride[c]), v->col[c]);
    }
    memset(v->tex, 0, sizeof v->tex);
    for (int j = 0; j < fp->ntex; j++) {
        const FastAttr* d = &fp->tex[fp->texi[j]];
        d->rd(fattr(&p, d->type, d->adv, d->base, d->stride), d->scale, v->tex[fp->texi[j]]);
    }
    *pp = p;
}

/* A draw's vertices in a row. Indexed attributes lie anywhere in guest RAM, and on the Switch most of the time went by
 * waiting for them (about 300 ns a vertex, Metal City, 2026-12-26): the data of a vertex a few places ahead is asked for
 * in time. Every vertex of a draw takes the same number of stream bytes, so its indices are known in advance. The results
 * are decode_fast's. SR_NOPREFETCH=1 (to compare): one after the other as before. */
static void decode_run(const uint8_t* p, const FastPlan* fp, GxVertex* out, uint32_t count) {
    enum { AHEAD = 6 };
    static int off = -1;
    if (off < 0) off = getenv("SR_NOPREFETCH") != NULL;
    struct { uint32_t at, base, stride; int type; } ix[12];
    int n = 0;
    uint32_t at = fp->pnmtx_direct ? 1 : 0;
    if (count > AHEAD && !off) {
        if (fp->any_tmtx_direct) for (int i = 0; i < 8; i++) at += fp->tmtx_direct[i] ? 1u : 0u;
#define SEE(ty, adv_, base_, stride_, use) do { if (ty) { if ((ty) >= 2 && (use)) { ix[n].at = at; ix[n].base = (base_); \
            ix[n].stride = (stride_); ix[n].type = (ty); n++; } at += (uint32_t)(adv_); } } while (0)
        SEE(fp->pos.type, fp->pos.adv, fp->pos.base, fp->pos.stride, !fp->pos.host);
        SEE(fp->nrm.type, fp->nrm.adv + fp->nrm_skip, fp->nrm.base, fp->nrm.stride, !fp->nrm.host);
        for (int c = 0; c < 2; c++) SEE(fp->col_type[c], fp->col_adv[c], fp->col_base[c], fp->col_stride[c], 1);
        for (int j = 0; j < fp->ntex; j++) { const FastAttr* d = &fp->tex[fp->texi[j]]; SEE(d->type, d->adv, d->base, d->stride, 1); }
#undef SEE
    }
    if (!n) { for (uint32_t k = 0; k < count; k++) decode_fast(&p, fp, out + k); return; }
    for (uint32_t k = 0; k < count; k++) {
        if (k + AHEAD < count) {
            const uint8_t* q = p + AHEAD * at;
            for (int i = 0; i < n; i++) {
                const uint32_t idx = ix[i].type == 2 ? q[ix[i].at] : rd16(q + ix[i].at);
                __builtin_prefetch(mem_phys(ix[i].base + idx * ix[i].stride));
            }
        }
        decode_fast(&p, fp, out + k);
    }
}

/* ---- the vertex decode helper ----
 * With the GP thread on (gx_async), a draw's vertices are decoded by a helper thread (on the render
 * thread's core, below it in priority: that core idles while the render thread waits for the GPU)
 * instead of on the GP thread, whose core was the limit in busy races. The draw's stream bytes are
 * copied (the FIFO ring is reused), its FastPlan is kept, and its place in the frame's vertex array
 * is reserved. Indexed attributes are read from guest RAM when decoded, so every job is finished
 * (the GP thread takes the ones not started) before anything that lets the game reuse that memory or
 * hands the frame on: draw done and tokens (gx_fifo.c), the frame's submission, and growing the
 * vertex array. SR_DECODE_HELPER=0 decodes on the GP thread as before. */
typedef struct DecJob { FastPlan fp; GxVertex* out; uint32_t count, src; } DecJob;
#define DJ_MAX 4096
#define DJ_BYTES (2u << 20)
static DecJob* g_dj;
static uint8_t* g_dj_bytes;
static uint32_t g_dj_used;                         /* stream bytes queued (GP thread) */
static _Atomic uint32_t g_dj_pub, g_dj_next, g_dj_done;  /* jobs published, claimed, finished */
static _Atomic int g_dj_sleeping;
static mtx_t g_dj_lock;
static cnd_t g_dj_cv;
static int g_dj_on = -1;
static _Atomic uint64_t g_dj_helper_ticks;         /* decode time on the helper ([perf]) */

static int dj_run_one(int helper) {
    uint32_t i = atomic_load_explicit(&g_dj_next, memory_order_relaxed);
    do {
        if (i >= atomic_load_explicit(&g_dj_pub, memory_order_acquire)) return 0;
    } while (!atomic_compare_exchange_weak_explicit(&g_dj_next, &i, i + 1, memory_order_acq_rel, memory_order_relaxed));
    uint64_t t = helper ? rt_ticks() : 0;
    const DecJob* j = &g_dj[i];
    const uint8_t* p = g_dj_bytes + j->src;
    decode_run(p, &j->fp, j->out, j->count);
    if (helper) atomic_fetch_add_explicit(&g_dj_helper_ticks, rt_ticks() - t, memory_order_relaxed);
    atomic_fetch_add_explicit(&g_dj_done, 1, memory_order_release);
    return 1;
}

static int dj_thread(void* arg) {
    (void)arg;
    rt_thread_pin(1);
    rt_thread_lower_priority();
    for (;;) {
        if (dj_run_one(1)) continue;
        mtx_lock(&g_dj_lock);
        atomic_store(&g_dj_sleeping, 1);
        if (atomic_load(&g_dj_next) >= atomic_load(&g_dj_pub)) {
            struct timespec ts;
            timespec_get(&ts, TIME_UTC);
            ts.tv_nsec += 2000000;
            if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
            cnd_timedwait(&g_dj_cv, &g_dj_lock, &ts);
        }
        atomic_store(&g_dj_sleeping, 0);
        mtx_unlock(&g_dj_lock);
    }
    return 0;
}

/* every queued draw decoded (GP thread): the ones not started here, then wait for the helper's */
void gx_decode_sync(void) {
    uint32_t pub = atomic_load_explicit(&g_dj_pub, memory_order_relaxed);
    if (!pub) return;
    uint64_t t = rt_ticks();
    while (dj_run_one(0)) {}
    while (atomic_load_explicit(&g_dj_done, memory_order_acquire) != pub) {}  /* the helper's one job in progress: short */
    g_decode_ticks += rt_ticks() - t;
    atomic_store(&g_dj_pub, 0);
    atomic_store(&g_dj_next, 0);
    atomic_store(&g_dj_done, 0);
    g_dj_used = 0;
}

static int dj_enabled(void) {
    if (g_dj_on < 0) {
        const char* e = getenv("SR_DECODE_HELPER");
        g_dj_on = gx_async() && !(e && atoi(e) == 0);
        if (g_dj_on) {
            g_dj = malloc(sizeof(DecJob) * DJ_MAX);
            g_dj_bytes = malloc(DJ_BYTES);
            if (!g_dj || !g_dj_bytes) rt_fatal("out of memory (decode helper)");
            mtx_init(&g_dj_lock, mtx_plain);
            cnd_init(&g_dj_cv);
            rt_thread_start(dj_thread, NULL);
        }
        rt_log("[gx] vertex decode helper thread %s", g_dj_on ? "on" : "off");
    }
    return g_dj_on;
}

/* queue a draw's decode; 0 when it must be decoded here (no room, or the helper is off) */
static int dj_queue(const FastPlan* fp, GxVertex* out, uint32_t count, const uint8_t* vertices, uint32_t bytes) {
    if (!dj_enabled() || bytes > DJ_BYTES / 4) return 0;
    uint32_t n = atomic_load_explicit(&g_dj_pub, memory_order_relaxed);
    if (n >= DJ_MAX || g_dj_used + bytes > DJ_BYTES) {
        gx_decode_sync();
        n = 0;
    }
    DecJob* j = &g_dj[n];
    j->fp = *fp;
    j->out = out;
    j->count = count;
    j->src = g_dj_used;
    memcpy(g_dj_bytes + g_dj_used, vertices, bytes);
    g_dj_used += (bytes + 7) & ~7u;
    atomic_store_explicit(&g_dj_pub, n + 1, memory_order_release);
    if (atomic_load_explicit(&g_dj_sleeping, memory_order_acquire)) {
        mtx_lock(&g_dj_lock);
        cnd_signal(&g_dj_cv);
        mtx_unlock(&g_dj_lock);
    }
    return 1;
}

/* the texture bound to `map` for this draw (timed for [perf] and [hitch]) */
static void lookup_map(GxCmd* c, int map) {
    uint64_t t = rt_ticks();
    c->tex[map] = gx_texture_lookup(map);
    uint64_t d = rt_ticks() - t;
    g_tex_ticks += d;
    g_tex_total += d;
}

/* Mode Select uses pre-rendered words, not a font. Compose the English
 * label from the live menu sheet at native resolution. No bundled assets.
 * Mirror the round half of D to make O. n/i come from Mission Mode,
 * l/e from Normal Race. Preserve the original outline and alpha. */
static int mode_online_label(int sheet) {
    static int id=-1;
    if (id>=0) return id;
    GxTexture* t=gx_texture_get(sheet);
    uint8_t* gx_mode_original_sheet(void);
    uint8_t* original=NULL;
    if (!t || !t->rgba || t->bc7_levels || t->is_replacement ||
        t->width!=512 || t->height!=512) {
        original=gx_mode_original_sheet();
        if (!original) return -1;
    }
    const uint8_t* atlas=original?original:t->rgba;
    static const struct { int x,y,width; } letters[]={
        {312,24,18}, {73,48,14}, {75,0,7}, {21,48,6}, {73,48,14}, {130,0,16}
    };
    uint8_t* pixels=calloc(196*24,4);
    if (!pixels) { free(original); return -1; }
    int left=2;
    for (unsigned k=0;k<sizeof letters/sizeof letters[0];k++) {
        for (int y=0;y<24;y++) for (int x=0;x<letters[k].width;x++) {
            int sx=letters[k].x+(!k && x<9 ? 17-x : x);
            int sy=letters[k].y+y;
            memcpy(pixels+4*(196*y+left+x),atlas+4*(512*sy+sx),4);
        }
        left+=letters[k].width;
    }
    free(original);
    return id=gx_texture_from_rgba(196,24,pixels);
}

/* Translate along the screen's vertical axis, even during the slide-in. */
static void mode_offset(GxVertex* v, float down) {
    unsigned pm=((unsigned)v->pos[3]*4)&0xffc;
    float y[4];
    memcpy(y,g_gx.xf_mem+pm+4,sizeof y);
    if (fabsf(y[1]) > .001f)
        for (int i=0;i<4;i++) v[i].pos[1]-=down/y[1];
}
/* Reuse the first Mode Select plate and its draw state. Later rows remain
 * owned by the original menu and are hidden only while this page is open. */
/* The labels are baked into the English Mode Select sheet. Keep intact words
 * where available, and join smaller runs at their native pixel boundaries.
 * Each run includes the black outline and the source alpha. */
static int mode_word_pixels(uint8_t* out, const uint8_t* atlas, const char* word) {
    static const struct { const char* text; int x, y, width; } runs[] = {
        {"Race",87,0,59}, {"Room",72,408,65}, {"Setting",259,72,75},
        {"ing",302,72,32},
        {"A",1,408,18}, {"B",2,312,15}, {"C",198,384,15}, {"D",313,24,17},
        {"E",260,264,13}, {"F",2,144,16}, {"G",73,192,17}, {"H",2,336,17},
        {"I",313,0,6}, {"J",1,264,16}, {"L",198,120,15}, {"N",2,0,16},
        {"O",312,24,18}, {"P",148,192,16}, {"Q",312,24,18}, {"R",2,288,16},
        {"S",1,24,17}, {"T",1,72,16},
        {"a",62,0,13}, {"b",31,360,14}, {"c",117,0,13}, {"d",104,24,14},
        {"e",130,0,16}, {"f",236,384,7}, {"g",29,72,16}, {"h",18,120,13},
        {"i",21,48,6}, {"k",126,168,15}, {"l",75,0,7}, {"m",43,0,18},
        {"n",73,48,14}, {"o",18,0,15}, {"p",45,120,16}, {"r",33,0,11},
        {"s",27,48,13}, {"t",17,24,11}, {"u",18,96,14}, {"v",41,96,14},
        {"x",179,192,15}, {"y",51,24,14}, {"-",254,264,6}
    };
    int left = 2;
    while (*word) {
        if (*word == ' ') { left += 6; ++word; continue; }
        /* The sheet has a capital W only. Two overlapping v's form w. */
        int w = *word == 'w';
        size_t i = 0;
        for (; i < sizeof runs / sizeof runs[0]; ++i) {
            const char* key = runs[i].text;
            if (w ? !strcmp(key, "v") : !strncmp(word, key, strlen(key))) break;
        }
        if (i == sizeof runs / sizeof runs[0]) return 0;
        int width = runs[i].width;
        for (int pass = 0; pass <= w; ++pass) {
            if (left + width > 196) return 0;
            for (int y = 0; y < 24; ++y) for (int x = 0; x < width; ++x) {
                int sx = runs[i].x + x, sy = runs[i].y + y;
                /* Match the original Online O. Q also borrows the leg of R. */
                if (*word == 'O' || *word == 'Q') {
                    if (x < 9) sx = runs[i].x + 17 - x;
                    if (*word == 'Q' && x >= 10 && y >= 13) {
                        sx = 87 + x;
                        sy = y - 2;
                    }
                }
                uint8_t* dst = out + 4*(196*y + left + x);
                const uint8_t* src = atlas + 4*(512*sy + sx);
                /* Discard slivers of the neighbouring letter on kerned pairs. */
                if (y < 5 && (w || strchr("acgmnoprsvxy", *word))) continue;
                if (*word == 'p' && x > 12 && y < 10) continue;
                if (src[3] > dst[3] || (src[3] == dst[3] && src[0] > dst[0]))
                    memcpy(dst, src, 4);
            }
            /* The rightmost stems in the sheet share their outline with
             * the next letter. Close that edge when followed by a gap. */
            if (strchr("frt", *word) && (!word[1] || word[1] == ' ') && left + width < 196)
                for (int y = 0; y < 24; ++y) {
                    uint8_t* edge = out + 4*(196*y + left + width);
                    edge[3] = edge[-1];
                }
            left += width - (w && !pass ? 5 : 1);
        }
        word += strlen(runs[i].text);
    }
    return 1;
}

static int choice_word(unsigned row, unsigned tag, int sheet, const char* dynamic) {
    static const char* const words[ONLINE_CHOICES] = {
        "Race Settings", "Quick Race", "Open Rooms", "Host Public",
        "Host Private", "Join by Code", "Local Network", "Direct Link"
    };
    static const char* const rules[ONLINE_RULE_COUNT] = {
        "Bot Racers", "Ring Items", "Rebuilt", "Ring Gain",
        "Limit Break", "Super Flight", "Auto Spin"
    };
    static const char* const limits[] = {
        "Two Players", "Three Players", "Four Players", "Five Players",
        "Six Players", "Seven Players", "Eight Players"
    };
    /* Fixed slots for services, limits, then Off / On / locked for each rule. */
    enum { LIVE_BASE = ONLINE_CHOICES + 7 + 3*ONLINE_RULE_COUNT + 1 };
    static int cache[LIVE_BASE + 6];
    static char labels[6][32];
    unsigned slot = row;
    char label[32];
    const char* word = row < ONLINE_CHOICES ? words[row] : NULL;
    if (dynamic) {
        slot = LIVE_BASE + row;
        word = dynamic;
        if (strcmp(labels[row], word)) {
            if (cache[slot]) gx_frame_retire(cache[slot] - 1);
            cache[slot] = 0;
            snprintf(labels[row], sizeof labels[row], "%s", word);
        }
    } else if ((tag & ONLINE_RULES) && (!row || row == ONLINE_RULE_COUNT + 1)) {  /* row 0 of Race Settings; also its page's tab */
        slot = LIVE_BASE - 1;
        word = "Player Name";
    } else if (tag & ONLINE_LIMIT) {
        unsigned seats = tag & ONLINE_LIMIT ? row + 2 : tag >> ONLINE_SEATS_SHIFT;
        if (seats < 2 || seats > 8) return -1;
        slot = ONLINE_CHOICES + seats - 2;
        word = limits[seats - 2];
    } else if (tag & ONLINE_RULES) {
        unsigned bits = tag >> ONLINE_RULE_SHIFT;
        unsigned state = row > 3 && !(bits & 4) ? 2 : (bits >> (row - 1)) & 1;
        slot = ONLINE_CHOICES + 7 + 3*(row - 1) + state;
        snprintf(label, sizeof label, "%s  %s", rules[row-1], state == 2 ? "-" : state ? "On" : "Off");
        word = label;
    }
    int* handle = cache + slot;
    if (*handle) return *handle - 1;
    uint8_t* rgba = calloc(196*24, 4);
    if (!rgba) return -1;
    GxTexture* t = gx_texture_get(sheet);
    uint8_t* gx_mode_original_sheet(void);
    uint8_t* original = NULL;
    if (!t || !t->rgba || t->bc7_levels || t->is_replacement ||
        t->width != 512 || t->height != 512) {
        original = gx_mode_original_sheet();
        if (!original) { free(rgba); return -1; }
    }
    int ok = mode_word_pixels(rgba, original ? original : t->rgba, word);
    free(original);
    if (!ok && dynamic) {
        int menu_dynamic_word(uint8_t*, const char*);
        ok = menu_dynamic_word(rgba, word);
    }
    if (!ok) { free(rgba); return -1; }
    int id = gx_texture_from_rgba(196, 24, rgba);
    *handle = id + 1;
    return id;
}

/* Plates and labels re-issued later in the frame, each with the draw state it had, so the pressed
 * plate lies on top and each row's label lies under the next row's plate, as the game draws its own
 * collapse (sequence 0x1D). */
typedef struct { GxCmd state, draw; GxVertex v[4]; uint32_t idx[6]; int has_state; } ModeDraw;
static ModeDraw g_mode_later[128];
static unsigned g_mode_nlater;
static void mode_defer(GxFrame* f, uint32_t v0, GxCmd base, const GxVertex* v) {
    if (g_mode_nlater >= sizeof g_mode_later / sizeof g_mode_later[0]) return;
    ModeDraw* d = &g_mode_later[g_mode_nlater++];
    d->has_state = 0;
    for (uint32_t i = f->ncmds; i-- > 0;)
        if (f->cmds[i].type == GXC_STATE) { d->state = f->cmds[i]; d->has_state = 1; break; }
    d->draw = base;
    memcpy(d->v, v, sizeof d->v);
    for (int i = 0; i < 6; ++i) d->idx[i] = f->idx[base.a + i] - v0;
}
/* order: entries in the order given (NULL: as deferred); then the state current before, again */
static void mode_emit(GxFrame* f, const unsigned* order, unsigned n) {
    if (!g_mode_nlater) return;
    GxCmd now = {0};
    int has_now = 0;
    for (uint32_t i = f->ncmds; i-- > 0;)
        if (f->cmds[i].type == GXC_STATE) { now = f->cmds[i]; has_now = 1; break; }
    if (!order) n = g_mode_nlater;
    if (f->nverts + 4*n > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + 4*n, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + 6*n, sizeof *f->idx);
    for (unsigned k = 0; k < n; ++k) {
        unsigned e = order ? order[k] : k;
        if (e >= g_mode_nlater) continue;
        ModeDraw* d = &g_mode_later[e];
        if (d->has_state) *push_cmd(GXC_STATE) = d->state;
        memcpy(f->verts + f->nverts, d->v, sizeof d->v);
        for (int i = 0; i < 6; ++i) f->idx[f->nidx + i] = f->nverts + d->idx[i];
        GxCmd c = d->draw;
        c.a = f->nidx;
        c.b = 6;
        f->nidx += 6;
        f->nverts += 4;
        *push_cmd(GXC_DRAW) = c;
    }
    if (has_now) *push_cmd(GXC_STATE) = now;
    g_mode_nlater = 0;
}

/* Mode Select sequence 0x1D. Row i travels 38*i pixels to the top
 * in i+4 ticks. Round at the same integer pixel boundary as the sprites. */
static float mode_travel(unsigned row, unsigned step, float pitch) {
    if (step >= row + 4) return 0;
    return roundf(pitch * row * (row + 4 - step) / (row + 4));
}
/* The game hides a row that has reached the top once the pressed row is there too (it lies under it). */
static int mode_shown(unsigned row, unsigned selected, unsigned step) {
    unsigned arrive = (row > selected ? row : selected) + 4;
    return row == selected || !step || step < arrive;
}
/* sideways, in the same units as mode_offset (the title tab moves 24 left, as the game's own) */
static void mode_offset_x(GxVertex* v, float left) {
    unsigned pm=((unsigned)v->pos[3]*4)&0xffc;
    float x0;
    memcpy(&x0, g_gx.xf_mem + pm, sizeof x0);
    if (fabsf(x0) > .001f)
        for (int i=0;i<4;i++) v[i].pos[0]-=left/x0;
}
#define MODE_TAB_LEFT 24.f
/* An Online page, as the game's own pages: the pressed plate stays as a title tab in the top row,
 * moved left; five rows below it (scrolling). Tag (netplay.c press_tag): step 1-9 with A the rows
 * collapse into the top row, 10-14 the pressed one slides left (step - 10 quarters); with B
 * (ONLINE_CLOSING) 1-9 the rows fade out, then 14-10 the tab slides back; ONLINE_OPENING: a new
 * page fades in (step 10 -> 0). */
/* The Race Settings panel on the right of the Online page: the same plates and labels, smaller, one under the other
 * (title, Player Name, the rules). Placed from the first plate's top-left corner, kept from the plate pass so the
 * labels and the cursor shrink about the same point. */
#define PANEL_SCALE 0.70f
#define PANEL_RIGHT 410.f
static ModeDraw g_panel_later[20];
static unsigned g_npanel;
static float g_panel_ax, g_panel_ay, g_panel_bx, g_panel_by;  /* the first plate's top-left and bottom-right corners */
static void panel_anchor(const GxVertex* v) {
    unsigned pm = ((unsigned)v->pos[3] * 4) & 0xffc;
    float m[8];
    memcpy(m, g_gx.xf_mem + pm, sizeof m);
    float x0 = m[0], y1 = m[5];
    float ax = v[0].pos[0], ay = v[0].pos[1];
    for (int i = 1; i < 4; i++) {
        if ((x0 > 0) == (v[i].pos[0] < ax)) ax = v[i].pos[0];   /* the screen's left */
        if ((y1 > 0) == (v[i].pos[1] > ay)) ay = v[i].pos[1];   /* the screen's top (mode_offset: down = -y) */
    }
    g_panel_ax = ax; g_panel_ay = ay;
    g_panel_bx = g_panel_by = 0;
    for (int i = 0; i < 4; i++) {
        if (fabsf(v[i].pos[0] - ax) > fabsf(g_panel_bx - ax) || !i) g_panel_bx = v[i].pos[0];
        if (fabsf(v[i].pos[1] - ay) > fabsf(g_panel_by - ay) || !i) g_panel_by = v[i].pos[1];
    }
}
static void panel_place(GxVertex* w, unsigned item) {  /* item 0: the title; 1..8: the rows under it */
    for (int i = 0; i < 4; i++) {
        w[i].pos[0] = g_panel_ax + (w[i].pos[0] - g_panel_ax) * PANEL_SCALE;
        w[i].pos[1] = g_panel_ay + (w[i].pos[1] - g_panel_ay) * PANEL_SCALE;
    }
    mode_offset(w, 38.f * PANEL_SCALE * (float)item);
    mode_offset_x(w, -(PANEL_RIGHT + (item ? MODE_TAB_LEFT * PANEL_SCALE : 0)));
}
/* the scroll bar beside a list that has more rows than fit (track, thumb) */
static ModeDraw g_arrow_later[2];
static unsigned g_narrow;
static void list_defer(ModeDraw* list, unsigned* count, unsigned cap, GxFrame* f, uint32_t v0, GxCmd base, const GxVertex* v);
static void panel_defer(GxFrame* f, uint32_t v0, GxCmd base, const GxVertex* v) {
    list_defer(g_panel_later, &g_npanel, sizeof g_panel_later / sizeof g_panel_later[0], f, v0, base, v);
}
/* A scroll bar to the right of a list that has more rows than the five shown (user, 2026-12-18, in place of the
 * arrows): a slim dark-blue track the height of the five rows and a cyan thumb, the colour of the menu's cursor bar,
 * whose size and place show which rows are in view. Drawn with the labels (their draw state shows a texture times the
 * vertex colour), from one label quad moved into place. */
static int bar_texture(void) {
    static int id = -2;
    if (id != -2) return id;
    uint8_t* rgba = malloc(4 * 4 * 4);
    if (!rgba) return id = -1;
    memset(rgba, 255, 4 * 4 * 4);
    id = gx_texture_from_rgba(4, 4, rgba);
    return id;
}
static void bar_quad(GxFrame* f, uint32_t v0, GxCmd base, const GxVertex* quad, float x0, float x1, float top, float bottom,
                     const float rgba[4], float fade) {
    GxVertex w[4];
    memcpy(w, quad, sizeof w);
    float mx = 0, my = 0;
    for (int i = 0; i < 4; i++) { mx += quad[i].pos[0] * 0.25f; my += quad[i].pos[1] * 0.25f; }
    for (int i = 0; i < 4; i++) {
        int right = fabsf(quad[i].pos[0] - g_panel_ax) > fabsf(mx - g_panel_ax);
        int low = fabsf(quad[i].pos[1] - g_panel_ay) > fabsf(my - g_panel_ay);
        w[i].pos[0] = g_panel_ax + (right ? x1 : x0) * (g_panel_bx - g_panel_ax);
        w[i].pos[1] = low ? bottom : top;
        w[i].tex[0][0] = w[i].tex[0][1] = 0.5f;
        for (int j = 0; j < 3; j++) w[i].col[0][j] = rgba[j];
        w[i].col[0][3] *= rgba[3] * fade;
    }
    base.tex[0] = bar_texture();
    if (base.tex[0] >= 0) list_defer(g_arrow_later, &g_narrow, 2, f, v0, base, w);
}
static void list_scrollbar(GxFrame* f, uint32_t v0, GxCmd base, const GxVertex* quad, unsigned first, unsigned total, float spacing, float fade) {
    /* one "down" unit in the quad's own coordinates (mode_offset's), to mix plate heights with row steps */
    GxVertex probe[4];
    memcpy(probe, quad, sizeof probe);
    mode_offset(probe, 1.0f);
    const float unit = probe[0].pos[1] - quad[0].pos[1], h = g_panel_by - g_panel_ay;
    const float top = g_panel_ay + 0.06f * h + spacing * 1.0f * unit, bottom = g_panel_ay + 0.94f * h + spacing * 5.0f * unit;
    static const float track[4] = {0.05f, 0.13f, 0.34f, 0.80f}, thumb[4] = {0.36f, 0.93f, 1.00f, 1.0f};
    bar_quad(f, v0, base, quad, 1.040f, 1.078f, top, bottom, track, fade);
    const float a = (float)first / (float)total, b = (float)(first + 5) / (float)total;
    bar_quad(f, v0, base, quad, 1.045f, 1.073f, top + (bottom - top) * a, top + (bottom - top) * b, thumb, fade);
}
static void list_defer(ModeDraw* list, unsigned* count, unsigned cap, GxFrame* f, uint32_t v0, GxCmd base, const GxVertex* v) {
    if (*count >= cap) return;
    ModeDraw* d = &list[(*count)++];
    d->has_state = 0;
    for (uint32_t i = f->ncmds; i-- > 0;)
        if (f->cmds[i].type == GXC_STATE) { d->state = f->cmds[i]; d->has_state = 1; break; }
    d->draw = base;
    memcpy(d->v, v, sizeof d->v);
    for (int i = 0; i < 6; ++i) d->idx[i] = f->idx[base.a + i] - v0;
}
static void choice_rows(GxFrame* f, uint32_t v0, GxCmd base, unsigned tag) {
    unsigned step = tag >> 28;
    tag &= 0x0fffffffu;
    unsigned kind = tag & 7, selected = (tag >> 4) & 15;
    int capacity = (tag & ONLINE_LIMIT) != 0;
    int closing = (tag & ONLINE_CLOSING) != 0, opening = (tag & ONLINE_OPENING) != 0;
    float fade = 1, cursor_fade = 1, tab_slide = 4;   /* quarters of MODE_TAB_LEFT */
    int tab_shown = 1;
    unsigned travel = 0;             /* the A collapse step (0: rows where they sit) */
    if (opening) fade = cursor_fade = (10.f - (float)step) / 10.f;
    else if (closing) {
        /* measured: the rows are gone 4 frames after they start to fade; the cursor bar a frame later */
        if (step < 10) {
            fade = fminf(1.f, fmaxf(0.f, (8.5f - (float)step) / 4.f));
            cursor_fade = fminf(1.f, fmaxf(0.f, (9.f - (float)step) / 3.f));
        } else { fade = cursor_fade = 0; tab_slide = (float)(step - 10); }
    } else if (step) {
        travel = step < 10 ? step : 10;
        tab_shown = 0;               /* the pressed row becomes the new tab */
    }
    unsigned rows = capacity ? 7 : tag & ONLINE_RULES ? ONLINE_RULE_COUNT + 1 : ONLINE_CHOICES;
    OnlineRows view;
    int dynamic = (tag & ONLINE_LIVE) != 0;
    unsigned first = (tag >> 8) & 7, total = 0;
    if (dynamic) {
        online_read_rows((tag >> 16) & 7, &view);
        rows = view.count;
        selected = view.selected;
        if (!rows || rows > 5 || selected >= rows) return;
    } else {
        if (first > rows - 5 || selected < first || selected >= first + 5) return;
        selected -= first;
        total = rows;
        rows = 5;
    }
    float spacing = 38.f;
    GxVertex* v = f->verts + v0;
    int panel = 0;  /* the Race Settings panel on the right is off (user, 2026-12-18): it is the page behind the first row again */
    unsigned focus = panel ? (tag >> ONLINE_SEATS_SHIFT) & 15 : 0;   /* the panel's lit row + 1 (1 = Player Name) */
    if (kind == 4) {
        if (travel || cursor_fade <= 0) f->cmds[f->ncmds-1].b = 0;
        else if (focus) panel_place(v, focus);
        else mode_offset(v, spacing * (selected + 1));
        if (cursor_fade < 1) for (int i = 0; i < 4; ++i) v[i].col[0][3] *= cursor_fade;
        return;
    }
    if (kind == 3) { f->cmds[f->ncmds-1].b = 0; return; }
    if (base.b != 6 || base.tex[0] < 0) return;
    int label = fabsf(v[0].tex[0][1]-v[2].tex[0][1]) < .5f;
    GxVertex original[4];
    memcpy(original, v, sizeof original);
    /* every plate and label is re-issued in order: plates now, labels with the label draw */
    if (!label) g_mode_nlater = 0;
    f->cmds[f->ncmds-1].b = 0;
    int tab_word = -1;
    if (label && tab_shown) {
        unsigned title = tag & ONLINE_RULES ? ONLINE_OPTIONS + 1 : panel ? 0 : (tag >> ONLINE_SEATS_SHIFT) & 15;
        tab_word = title == 0 ? mode_online_label(base.tex[0]) :
                   title == 15 ? choice_word(ONLINE_RULE_COUNT + 1, ONLINE_RULES, base.tex[0], NULL) :
                   choice_word(title - 1, 0, base.tex[0], NULL);
        if (tab_word < 0) tab_shown = 0;
    }
    /* item 0: the tab; items 1..rows: the rows (window index + 1 = its row on screen) */
    for (unsigned item = 0; item <= rows; ++item) {
        int is_tab = item == 0;
        unsigned row = item - 1;
        if (is_tab ? !tab_shown : (fade <= 0 || (travel && !mode_shown(item, selected + 1, travel)))) continue;
        GxCmd cmd = base;
        GxVertex w[4];
        memcpy(w, original, sizeof original);
        if (is_tab) mode_offset_x(w, MODE_TAB_LEFT * tab_slide / 4.f);
        else {
            mode_offset(w, travel ? mode_travel(item, travel, spacing) : spacing * item);
            if (travel >= 10 && row == selected) mode_offset_x(w, MODE_TAB_LEFT * (float)(step - 10) / 4.f);
        }
        if (label) {
            int word = is_tab ? tab_word :
                       choice_word(first + row, tag, base.tex[0], dynamic ? view.text[row] : NULL);
            if (word < 0) return;
            cmd.tex[0] = word;
        }
        int lit = is_tab || row == selected;
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 3; ++j)
                w[i].col[0][j] = lit ? .996f : label ? .584f : .192f;
            if (!is_tab && dynamic && !label && view.seat[row]) {
                static const uint8_t first_four[4][3] = {
                    {44,117,255}, {250,223,42}, {255,61,47}, {44,189,87}  /* as Player Entry: 1P blue, 2P yellow, 3P red, 4P green */
                };
                int seat = view.seat[row] - 1;
                const uint8_t* rgb = seat < 4 ? first_four[seat] : entry_colors[seat-4];
                for (int j = 0; j < 3; ++j)
                    w[i].col[0][j] = (row == selected ? 1.f : .65f) * rgb[j] / 255.f;
            }
            if (label) {
                w[i].tex[0][0] = original[i].tex[0][0] > .1f ? 1 : 0;
                w[i].tex[0][1] = original[i].tex[0][1] > .02f ? 1 : 0;
            }
            if (!is_tab) w[i].col[0][3] *= fade;
        }
        cmd.a = base.a;
        mode_defer(f, v0, cmd, w);
    }
    if (!label) { g_npanel = 0; panel_anchor(original); }
    else {
        g_narrow = 0;
        if (total > 5 && !travel && fade > 0) list_scrollbar(f, v0, base, original, first, total, spacing, fade);
    }
    if (panel && !travel && fade > 0) {
        for (unsigned item = 0; item <= ONLINE_RULE_COUNT + 1; ++item) {
            GxCmd cmd = base;
            GxVertex w[4];
            memcpy(w, original, sizeof original);
            panel_place(w, item);
            if (label) {
                int word = !item ? choice_word(ONLINE_OPTIONS, 0, base.tex[0], NULL)
                                 : choice_word(item - 1, ONLINE_RULES | (tag & (0x7Fu << ONLINE_RULE_SHIFT)), base.tex[0], NULL);
                if (word < 0) continue;
                cmd.tex[0] = word;
            }
            int lit = !item || item == focus;
            for (int i = 0; i < 4; ++i) {
                for (int j = 0; j < 3; ++j) w[i].col[0][j] = lit ? .996f : label ? .584f : .192f;
                if (label) {
                    w[i].tex[0][0] = original[i].tex[0][0] > .1f ? 1 : 0;
                    w[i].tex[0][1] = original[i].tex[0][1] > .02f ? 1 : 0;
                }
                w[i].col[0][3] *= fade;
            }
            cmd.a = base.a;
            panel_defer(f, v0, cmd, w);
        }
    }
    if (label) {  /* tab, then row by row from the top, plate then label; the pressed row last */
        unsigned plates = g_mode_nlater / 2, order[16], n = 0, sel = plates;
        unsigned shown[8], ns = 0;
        for (unsigned item = 0; item <= rows && ns < 8; ++item) {
            int is_tab = item == 0;
            if (is_tab ? tab_shown : !(fade <= 0 || (travel && !mode_shown(item, selected + 1, travel))))
                shown[ns++] = item;
        }
        for (unsigned k = 0; k < ns && k < plates; ++k) {
            if (shown[k] == selected + 1) { sel = k; continue; }
            order[n++] = k; order[n++] = plates + k;
        }
        if (sel < plates) { order[n++] = sel; order[n++] = plates + sel; }
        mode_emit(f, order, n);
        /* then the panel: each row's plate and its label (the plates came with the plate pass) */
        unsigned half = g_npanel / 2;
        if (half && g_npanel == 2 * half) {
            for (unsigned k = 0; k < half; ++k) {
                g_mode_later[g_mode_nlater++] = g_panel_later[k];
                g_mode_later[g_mode_nlater++] = g_panel_later[half + k];
            }
            mode_emit(f, NULL, 0);
        }
        g_npanel = 0;
        if (g_narrow) {
            for (unsigned k = 0; k < g_narrow; ++k) g_mode_later[g_mode_nlater++] = g_arrow_later[k];
            mode_emit(f, NULL, 0);
            g_narrow = 0;
        }
    }
}

static void mode_row(GxFrame* f, uint32_t v0, GxCmd base, unsigned tag) {
    if (tag & ONLINE_PAGE) { choice_rows(f, v0, base, tag); return; }
    GxVertex* v=f->verts+v0;
    unsigned step = tag >> 28;
    tag &= 0x0fffffffu & ~(unsigned)ONLINE_OPENING;
    float spacing=(tag&8)?32:38;
    unsigned row=tag>>4;
    tag&=7;
    if (tag>=3) {
        if (step && tag == 4) {
            f->cmds[f->ncmds-1].b = 0;
            mode_emit(f, NULL, 0);  /* the pressed Online plate and label, over every row */
        } else if (step && !mode_shown(row + 1, 1, step)) f->cmds[f->ncmds-1].b = 0;
        else mode_offset(v, mode_travel(row + 1, step, spacing) - 38*row);
        return;
    }
    if (base.b!=6 || base.tex[0]<0) return;
    int label=fabsf(v[0].tex[0][1]-v[2].tex[0][1])<.5f;
    /* Duplicating these four vertices must not invalidate queued decodes. */
    if (f->nverts+4>f->cap_verts) gx_decode_sync();
    f->verts=grow(f->verts,&f->cap_verts,f->nverts+4,sizeof *f->verts);
    v=f->verts+v0;
    GxVertex* copy=f->verts+f->nverts;
    memcpy(copy,v,4*sizeof *v);
    mode_offset(copy, mode_travel(1, step, spacing));
    if (step > 10) mode_offset_x(copy, MODE_TAB_LEFT * (float)(step - 10) / 4.f);  /* into the title tab */
    for (int i=0;i<4;i++) {
        if (tag==2) {
            for (int j=0;j<3;j++) {
                copy[i].col[0][j]=.996f;
                v[i].col[0][j]=label?.584f:.192f;
            }
        } else {
            for (int j=0;j<3;j++) copy[i].col[0][j]=label?.584f:.192f;
        }
        if (label) {
            copy[i].tex[0][0]=v[i].tex[0][0]>.1f?1:0;
            copy[i].tex[0][1]=v[i].tex[0][1]>.02f?1:0;
        }
    }
    if (label) {
        int id=mode_online_label(base.tex[0]);
        if (id<0) return;
        base.tex[0]=id;
    }
    if (step && tag==2) {  /* pressed: drawn after the other rows (mode_emit at the cursor) */
        if (!label) g_mode_nlater = 0;
        if (!mode_shown(0, 1, step)) f->cmds[f->ncmds-1].b = 0;  /* Normal Race, under it now */
        mode_defer(f, v0, base, copy);
        return;
    }
    f->idx=grow(f->idx,&f->cap_idx,f->nidx+6,sizeof *f->idx);
    for (unsigned i=0;i<6;i++) f->idx[f->nidx+i]=f->nverts+(f->idx[base.a+i]-v0);
    base.a=f->nidx;
    f->nidx+=6; f->nverts+=4;
    *push_cmd(GXC_DRAW)=base;
}

static void draw_impl(int prim, int vat, uint32_t count, const uint8_t* vertices, uint32_t vertex_size);
static int solo_skip_draw(void);
static int g_fire_draw_v0;        /* gx_charge_aura.h: the last draw used a living-fire texture */
static uint32_t g_fire_draw_n;
static int g_fire_draw_kind;       /* 1 a burning solid prop, 2 flames only */
static int g_fire_pending;         /* a burning prop's draws are being gathered */
static void fire_prop_after_draw(void);
static void cr_light_note(void);  /* gx_custom_racer.h */
/* A clock for what moves in a race by itself (auras, the ability's bar): it stands still while the game is paused (user, 2026-12-29); in the menus it runs. */
static uint64_t race_clock_ns(void) {
    static uint32_t step;
    static uint64_t moved, last, run = 1;
    const uint64_t real = platform_now_ns();
    if (ld32(0x8021BB64u) != step) { step = ld32(0x8021BB64u); moved = real; }
    if ((real - moved < 100000000ull || ld32(GAME_MENU_FLAG)) && real - last < 500000000ull) run += real - last;
    last = real;
    return run;
}
/* A racer's outline as a thin aura (racer tag 3, rr_anim.c: Shadow flying on his Shoes): each of its draws again, a
 * little to each side in the picture and set behind the body, so only a rim shows: blood red against him, black smoke
 * outside. It follows whatever is drawn, in any pose. The rim breathes unevenly. */
static const float k_aura_rgb[5][3] = {{0.22f, 1.0f, 0.42f}, {1.0f, 0.82f, 0.18f}, {1.0f, 0.13f, 0.08f}, {0.16f, 0.95f, 0.86f} /* Silver's Psycho Smash */, {1.0f, 0.42f, 0.08f} /* Blaze's Axel Tornado */};
/* Tag 4 (bits 4-5 the ability, 8-15 how strong): the thin aura of a Chaos ability that can be used, both rings every frame. */
static void racer_outline(int prim, int vat, uint32_t count, const uint8_t* vertices, uint32_t vertex_size) {
    if (g_gx.xf_reg[0x26] != 0 || count < 24) return;  /* 3D draws only, and not the racer's smallest pieces */
    static uint32_t bp[256], xfr[128];
    memcpy(bp, g_gx.bp, sizeof bp);
    memcpy(xfr, g_gx.xf_reg, sizeof xfr);
    float P[6], z;
    memcpy(P, &g_gx.xf_reg[0x20], sizeof P);
    memcpy(&z, &g_gx.xf_mem[11], 4);
    const float w = fabsf(z) > 1.0f ? fabsf(z) : 1.0f, t = (float)((double)(race_clock_ns() % 3600000000000ull) / 1e9);
    const uint32_t tag = g_gx.xf_reg[GX_XR_RACER];
    const int chaos = (tag & 15u) == 4u;
    const float* tint = k_aura_rgb[(tag >> 4 & 7u) % 5u], strong = (float)(tag >> 8 & 255u) / 255.0f;
    g_gx.xf_reg[GX_XR_RACER] = 0;
    g_gx.xf_reg[0x09] = 1; g_gx.xf_reg[0x0E] = g_gx.xf_reg[0x10] = 1; g_gx.xf_reg[0x3F] = 0;
    g_gx.bp[0x00] = g_gx.bp[0x28] = 0;
    g_gx.bp[0x41] = 1 | (1 << 3) | (5 << 5) | (4 << 8);  /* src alpha over */
    g_gx.bp[0x42] = 0;
    g_gx.bp[0xC0] = (1 << 19) | 0xFFF2;  /* the colour and alpha of register 0 */
    g_gx.bp[0xC1] = (1 << 19) | 0xFF90;
    g_gx.bp[0xF1] = g_gx.bp[0xF4] = 0;
    g_gx.bp[0xF3] = (7 << 16) | (7 << 19);
    /* One copy of each draw a frame: the inner ring on one frame, the outer on the next, the direction going round. The
     * game's own blending of frames makes the rim whole. Every copy is a state of its own for the renderer, and with
     * in-between pictures every state is paid for each picture: the user's log (3440 x 1440, 180 pictures a second) has
     * 60 fps up to about 300 states a frame and 43-55 fps at 450-700 with the wings out, even at two copies. */
    const unsigned long long tick = (unsigned long long)(race_clock_ns() / 16666667ull);
    for (int ring = chaos ? 0 : (int)(tick & 1ull); ring <= (chaos ? 1 : (int)(tick & 1ull)); ring++) {
        uint32_t r = ring ? 10u : 120u, g = ring ? 0u : 5u, b = ring ? 7u : 15u, a = ring ? 22u : 40u;  /* dimmer and half as wide (user, 2026-12-24) */
        if (chaos) {
            r = (uint32_t)(255.0f * tint[0]); g = (uint32_t)(255.0f * tint[1]); b = (uint32_t)(255.0f * tint[2]);
            a = (uint32_t)((ring ? 75.0f : 165.0f) * strong);
        }
        g_gx.bp[0xE2] = 0xE2000000u | r | a << 12;
        g_gx.bp[0xE3] = 0xE3000000u | b | g << 12;
        g_gx.bp[0x40] = 1 | (3 << 1) | (ring ? 0 : 1 << 4);
        const float push = fabsf(P[5]) * (ring ? 0.75f : 0.45f) / (w * w);
        /* One copy a ring each frame, its direction going round from frame to frame (the rings opposite each other):
         * the eye, and the game's own blending of frames, make the rim whole. Every copy is a state of its own for the
         * renderer: eight a ring made about 1300 more states a frame and three still about 800, 9 ms a frame at
         * 3440 x 1440 with double resolution (measured with the user's settings, 2026-12-24: 12.3 ms render wait
         * against 3.6 without the wings). */
        const float turn = (float)((chaos ? tick * 2ull : tick >> 1) % 5ull) * 1.2566371f;
        for (int k = 0; k < 1; k++) {
            const float th = turn + (ring ? 3.1415927f : 0.0f), wave = 0.75f + 0.45f * sinf(t * 9.0f + (float)ring * 2.1f);
            const float d = (chaos ? (ring ? 0.044f : 0.022f) : ring ? 0.028f : 0.012f) * wave;
            const float p1 = P[1] - P[0] * d / w * cosf(th), p3 = P[3] - P[2] * d / w * (sinf(th) + (ring ? 0.25f : 0.0f)), p4 = P[4] - push;
            memcpy(&g_gx.xf_reg[0x21], &p1, 4); memcpy(&g_gx.xf_reg[0x23], &p3, 4); memcpy(&g_gx.xf_reg[0x24], &p4, 4);
            g_gx.xfm_dirty |= 1; g_gx.regs_dirty = 1; g_state_dirty = 1;
            draw_impl(prim, vat, count, vertices, vertex_size);
        }
    }
    memcpy(g_gx.bp, bp, sizeof bp);
    memcpy(g_gx.xf_reg, xfr, sizeof xfr);
    g_gx.xfm_dirty |= 1; g_gx.regs_dirty = 1; g_state_dirty = 1;
}
static void draw(int prim, int vat, uint32_t count, const uint8_t* vertices, uint32_t vertex_size) {
    if (g_gx.xf_reg[GX_XR_STANDINGS] == 2) return;  /* strip beyond the results row */
    if (g_gx.xf_reg[GX_XR_STANDINGS] && count) g_shared_standings = 1;
    if (g_drop) return;
    if (count && solo_skip_draw()) return;
    if (gx_async()) {  /* on the GP thread: the profiler's variable is the game core's */
        draw_impl(prim, vat, count, vertices, vertex_size);
        if (g_gx.xf_reg[GX_XR_RACER] >= 3) racer_outline(prim, vat, count, vertices, vertex_size);
        if (g_fire_draw_v0 >= 0 || g_fire_pending) fire_prop_after_draw();
        return;
    }
    uint32_t prev = g_ppc_cur_fn;
    g_ppc_cur_fn = PROF_DRAW;
    draw_impl(prim, vat, count, vertices, vertex_size);
    if (g_gx.xf_reg[GX_XR_RACER] >= 3) racer_outline(prim, vat, count, vertices, vertex_size);
    if (g_fire_draw_v0 >= 0 || g_fire_pending) fire_prop_after_draw();
    g_ppc_cur_fn = prev;
}
/* SR_REARSHOT=<n> (tests): up to n pictures (as SR_SCREENSHOT's) of frames in which this machine's own view draws a
 * rear-view icon at least 28 pixels wide, 90 frames apart, each with a "[rear]" log line of the icon's place (clip
 * space: online after the one-picture view placed it; offline, in a wide screen mode only, within its viewport before
 * the wide mode placed it). Racers are close behind only now and then. */
static void rear_icon_seen(const char* view, float x0, float x1, float y0, float y1) {
    static int left = -1;
    static unsigned last;
    if (left < 0) left = getenv("SR_REARSHOT") ? atoi(getenv("SR_REARSHOT")) : 0;
    if (left <= 0 || x1 - x0 < 28.0f / 320.0f || (last && g_frames < last + 90)) return;
    void overlay_request_screenshot(void);
    overlay_request_screenshot();
    last = g_frames + 1;
    left--;
    rt_log("[rear] frame %u (%s): icon x %.3f..%.3f y %.3f..%.3f", g_frames + 1, view, x0, x1, y0, y1);
}

/* wide screen modes (gx_render.h GX_ANCHOR_*): where a 2D (orthographic) draw goes, decided once for
 * the whole draw from its extent in clip space (X -1..1 = the game's 640 columns), so the pieces of
 * one HUD element move together. Spanning the width: stretched (fades, backgrounds, the speed-blur
 * copy, whose inner vertices must not move against its texture). With GX_WIDE_HUD_EDGES, a draw
 * whose middle is left (right) of the dead zone moves with the left (right) screen edge.
 * A band made of several pieces side by side (the title's top and bottom bands) is stretched as a
 * whole: when the draws touching each other (X ranges meet, Y ranges overlap) cover the width, every
 * one of them is stretched (they may be marked again after they were decoded: the frame is drawn
 * only once it is complete). */
#define ANCHOR_DEAD_ZONE 0.3f  /* clip units around the middle that stay in the middle (TIME, PRESS START) */
#define ANCHOR_MAX 64          /* 2D draws of a frame remembered for the bands */
#define ANCHOR_LETTER_W 0.15f  /* clip units: narrower draws may be letters of a text line */
#define ANCHOR_LETTER_GAP 0.15f /* the widest gap between letters of one line (a word space) */
typedef struct { uint32_t v0, n; float x0, x1, y0, y1; int code, full; } Anchored;
static Anchored g_anch[ANCHOR_MAX];
static void anchor_set(GxFrame* f, Anchored* a, int code) {
    a->code = code;
    for (uint32_t i = 0; i < a->n; i++) f->verts[a->v0 + i].nrm[3] = (float)code;
}
/* side by side: X ranges meet or overlap a little, Y ranges overlap by a good part (text on a band is not
 * part of it); draws that span the width alone (backgrounds) and narrow ones (the letters of a line
 * of text, side by side too) join nothing */
#define ANCHOR_BAND_MIN_W 0.1f  /* clip units (32 of the 640 columns) */
static int anchor_touch(const Anchored* a, const Anchored* b) {
    if (a->full || b->full || a->x1 - a->x0 < ANCHOR_BAND_MIN_W || b->x1 - b->x0 < ANCHOR_BAND_MIN_W) return 0;
    float yover = (a->y1 < b->y1 ? a->y1 : b->y1) - (a->y0 > b->y0 ? a->y0 : b->y0);
    float ha = a->y1 - a->y0, hb = b->y1 - b->y0;
    /* thin bars may be offset a little (the menus' dark bars: pieces 0.108 and 0.100 high, 43% shared);
     * bigger pieces must share half their height (the round menu backgrounds must not join) */
    float hmax = ha > hb ? ha : hb;
    if (yover < (hmax < 0.15f ? 0.35f : 0.5f) * hmax) return 0;
    /* bigger pieces of one bar have the same height; the Track Select row (panel 0.45, arrow panels 0.39,
     * course pictures 0.35 high) is a frame with pictures, which stretching tore apart (v0.5.1, Fit window) */
    if (hmax >= 0.15f && (ha < hb ? ha : hb) < 0.9f * hmax) return 0;
    float over = (a->x1 < b->x1 ? a->x1 : b->x1) - (a->x0 > b->x0 ? a->x0 : b->x0);
    float wa = a->x1 - a->x0, wb = b->x1 - b->x0;
    return over >= -0.01f && over <= 0.5f * (wa < wb ? wa : wb);
}
/* SR_ANCHORLOG=<frame>: log that frame's 2D draws and their anchors (frames counted as SR_GXDEBUG) */
static int anchor_log(void) {  /* SR_ANCHORLOG=<frame>[,<frame>...] (up to 16) */
    static int n = -1;
    static unsigned at[16];
    if (n < 0) {
        n = 0;
        for (const char* q = getenv("SR_ANCHORLOG"); q && *q && n < 16; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
            at[n++] = (unsigned)atoi(q);
    }
    for (int i = 0; i < n; i++) if (at[i] && g_frames + 1 == at[i]) return 1;
    return 0;
}
/* The game's movie player draws each frame as one screen-sized quad, one TEV stage, from a 640x480 RGBA8
 * texture in RAM (decoded by the CPU). Backgrounds use other formats/sizes; the speed blur and pause
 * backgrounds are EFB copies, which must stay stretched (the EFB itself is wide). Not with "stretch HUD". */
static int is_movie_draw(void) {
    if (!(g_gx.xf_reg[GX_XR_WIDE_FLAGS] & GX_WIDE_HUD_43)) return 0;
    if ((g_gx.bp[0x00] >> 10) & 15) return 0;               /* more than one TEV stage */
    uint32_t order = g_gx.bp[0x28] & 0xFFF;
    if (!(order & 0x40) || (order & 7) != 0) return 0;     /* stage 0 samples texture map 0 */
    uint32_t i0 = g_gx.bp[0x88];
    if ((i0 & 0x3FF) != 639 || ((i0 >> 10) & 0x3FF) != 479 || ((i0 >> 20) & 15) != 6) return 0;
    return !gx_texture_is_copy((g_gx.bp[0x94] & 0xFFFFFF) << 5);
}
static void wide_anchor(GxFrame* f, uint32_t v0, uint32_t count) {
    GxVertex* v = &f->verts[v0];
    uint32_t fl = g_gx.xf_reg[GX_XR_WIDE_FLAGS];
    float P0, P1, P2, P3, xs;
    memcpy(&P0, &g_gx.xf_reg[0x20], 4);
    memcpy(&P1, &g_gx.xf_reg[0x21], 4);
    memcpy(&P2, &g_gx.xf_reg[0x22], 4);
    memcpy(&P3, &g_gx.xf_reg[0x23], 4);
    memcpy(&xs, &g_gx.xf_reg[0x1A], 4);
    float lo = 1e30f, hi = -1e30f, ylo = 1e30f, yhi = -1e30f;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t pm = ((uint32_t)v[i].pos[3] * 4) & 0xFFC;
        float r[4];
        memcpy(r, &g_gx.xf_mem[pm], sizeof r);
        float x = P0 * (r[0] * v[i].pos[0] + r[1] * v[i].pos[1] + r[2] * v[i].pos[2] + r[3]) + P1;
        if (xs < 0.0f) x = -x;  /* a mirrored viewport */
        if (x < lo) lo = x;
        if (x > hi) hi = x;
        memcpy(r, &g_gx.xf_mem[pm + 4], sizeof r);
        float y = P2 * (r[0] * v[i].pos[0] + r[1] * v[i].pos[1] + r[2] * v[i].pos[2] + r[3]) + P3;
        if (y < ylo) ylo = y;
        if (y > yhi) yhi = y;
    }
    int code = GX_ANCHOR_MIDDLE;
    if (g_gx.xf_reg[GX_XR_HUD_SEAT] & GX_HUD_REAR_ICON) {
        /* a rear-view icon (netplay.c hud_rear_icon) slides along the ruler in the middle of the screen, past its
         * ends too: it stays with the ruler whichever side its own middle is on (past the dead zone it went to the
         * screen's edge in a wide mode; offline and split screen as well) */
        for (uint32_t i = 0; i < count; i++) v[i].nrm[3] = (float)GX_ANCHOR_MIDDLE;
        int netplay_view_player(void);
        if (netplay_view_player() < 0) rear_icon_seen("wide", lo, hi, ylo, yhi);
        return;
    }
    if (lo <= -0.99f && hi >= 0.99f && ylo <= -0.99f && yhi >= 0.99f && is_movie_draw()) {
        /* a movie frame (story scenes, Theater, intro): kept 4:3 with black bars instead of stretched */
        if (anchor_log()) rt_log("[anchor] draw %u: movie frame -> 4:3", g_nanch);
        for (uint32_t i = 0; i < count; i++) v[i].nrm[3] = (float)GX_ANCHOR_MIDDLE;
        return;
    }
    if (lo <= -0.99f && hi >= 0.99f) code = GX_ANCHOR_STRETCH;
    else if (fl & GX_WIDE_HUD_EDGES) {
        float mid = 0.5f * (lo + hi);
        code = mid < -ANCHOR_DEAD_ZONE ? GX_ANCHOR_LEFT : mid > ANCHOR_DEAD_ZONE ? GX_ANCHOR_RIGHT : GX_ANCHOR_MIDDLE;
    }
    if (g_nanch == ANCHOR_MAX) {  /* keep the newer half */
        memmove(g_anch, g_anch + ANCHOR_MAX / 2, sizeof g_anch[0] * (ANCHOR_MAX / 2));
        g_nanch = ANCHOR_MAX / 2;
    }
    /* a line of text: the game draws each letter as its own draw, one after another on the same row.
     * At the edges the letters left of the dead zone went left and the others right, tearing subtitles
     * and dialog lines apart; the whole run of letters is anchored by the middle of the line instead */
    if ((fl & GX_WIDE_HUD_EDGES) && code != GX_ANCHOR_STRETCH) {
        /* A paragraph: the next line of a left-aligned block starts right after the last one, at the same left
         * edge, on another row. Its lines are anchored together by the middle of the whole block: alone, a short
         * last line ("the track.", "OK?" in the pause menu's Retry question, #53) lay left of the dead zone and
         * went to the screen's left edge, out of its box. */
        static struct { GxFrame* f; unsigned long long frame; uint32_t v0, vend, pv0; float lo, hi, y0, y1, start, plo, phi; } run;
        float h = yhi - ylo, gap = lo - run.hi;
        int narrow = hi - lo < ANCHOR_LETTER_W && h > 0.0f;
        int follows = narrow && run.f == f && run.frame == g_frames && run.vend == v0;
        int in_text = 0;
        if (follows && fabsf(ylo - run.y0) < 0.25f * h && fabsf(yhi - run.y1) < 0.25f * h && gap > -0.02f &&
            gap < ANCHOR_LETTER_GAP) {
            in_text = 1;
            if (lo < run.lo) run.lo = lo;
            if (hi > run.hi) run.hi = hi;
            if (hi > run.phi) run.phi = hi;
            run.vend = v0 + count;
            float mid = 0.5f * (run.plo + run.phi);
            code = mid < -ANCHOR_DEAD_ZONE ? GX_ANCHOR_LEFT : mid > ANCHOR_DEAD_ZONE ? GX_ANCHOR_RIGHT : GX_ANCHOR_MIDDLE;
            for (uint32_t i = run.pv0; i < v0; i++) f->verts[i].nrm[3] = (float)code;
        } else if (follows && fabsf(lo - run.start) < 0.03f && fabsf(ylo - run.y0) >= 0.5f * h &&
                   fabsf(h - (run.y1 - run.y0)) < 0.25f * h) {
            in_text = 1;
            run.v0 = v0; run.vend = v0 + count;  /* the paragraph's next line */
            run.lo = lo; run.hi = hi; run.y0 = ylo; run.y1 = yhi;
            if (hi > run.phi) run.phi = hi;
            float mid = 0.5f * (run.plo + run.phi);
            code = mid < -ANCHOR_DEAD_ZONE ? GX_ANCHOR_LEFT : mid > ANCHOR_DEAD_ZONE ? GX_ANCHOR_RIGHT : GX_ANCHOR_MIDDLE;
            for (uint32_t i = run.pv0; i < v0; i++) f->verts[i].nrm[3] = (float)code;
        } else if (narrow) {
            run.f = f; run.frame = g_frames; run.v0 = run.pv0 = v0; run.vend = v0 + count;
            run.lo = run.start = run.plo = lo; run.hi = run.phi = hi; run.y0 = ylo; run.y1 = yhi;
        } else
            run.f = NULL;
        /* A strip: a piece drawn right after another at the same height, edge to edge (the pause box's header and
         * its slanted corner, #53: the corner alone lay just right of the dead zone and flew to the screen's
         * right edge). The pieces are anchored together by the middle of the whole strip. */
        static struct { GxFrame* f; unsigned long long frame; uint32_t v0, vend; float lo, hi, y0, y1; } strip;
        if (!in_text && strip.f == f && strip.frame == g_frames && strip.vend == v0 && fabsf(ylo - strip.y0) < 0.005f &&
            fabsf(yhi - strip.y1) < 0.005f && (fabsf(lo - strip.hi) < 0.01f || fabsf(hi - strip.lo) < 0.01f)) {
            if (lo < strip.lo) strip.lo = lo;
            if (hi > strip.hi) strip.hi = hi;
            strip.vend = v0 + count;
            float mid = 0.5f * (strip.lo + strip.hi);
            code = mid < -ANCHOR_DEAD_ZONE ? GX_ANCHOR_LEFT : mid > ANCHOR_DEAD_ZONE ? GX_ANCHOR_RIGHT : GX_ANCHOR_MIDDLE;
            for (uint32_t i = strip.v0; i < v0; i++) f->verts[i].nrm[3] = (float)code;
        } else {
            strip.f = f; strip.frame = g_frames; strip.v0 = v0; strip.vend = v0 + count;
            strip.lo = lo; strip.hi = hi; strip.y0 = ylo; strip.y1 = yhi;
        }
    }
    Anchored* me = &g_anch[g_nanch++];
    if (anchor_log())
        rt_log("[anchor] draw %u: %u verts x %.3f..%.3f y %.3f..%.3f -> %d tex %06X %ux%u uv %.3f,%.3f %.3f,%.3f", g_nanch - 1, count, lo, hi, ylo, yhi, code,
               (g_gx.bp[0x94] & 0xFFFFFFu) << 5, (g_gx.bp[0x88] & 0x3FFu) + 1, ((g_gx.bp[0x88] >> 10) & 0x3FFu) + 1,
               f->verts[v0].tex[0][0], f->verts[v0].tex[0][1], f->verts[v0 + count - 1].tex[0][0], f->verts[v0 + count - 1].tex[0][1]);
    *me = (Anchored){v0, count, lo, hi, ylo, yhi, GX_ANCHOR_MIDDLE, code == GX_ANCHOR_STRETCH};
    anchor_set(f, me, code);
    if (code == GX_ANCHOR_STRETCH) return;
    /* the band this draw belongs to: the draws connected to it */
    uint64_t in = 1ull << (g_nanch - 1);
    float b0 = lo, b1 = hi;
    for (int grew = 1; grew;) {
        grew = 0;
        for (uint32_t j = 0; j + 1 < g_nanch; j++) {
            if (in & (1ull << j)) continue;
            for (uint32_t m = 0; m < g_nanch; m++)
                if ((in & (1ull << m)) && anchor_touch(&g_anch[j], &g_anch[m])) {
                    if (anchor_log()) rt_log("[anchor]   draw %u touches draw %u", j, m);
                    in |= 1ull << j;
                    if (g_anch[j].x0 < b0) b0 = g_anch[j].x0;
                    if (g_anch[j].x1 > b1) b1 = g_anch[j].x1;
                    grew = 1;
                    break;
                }
        }
    }
    if (b0 <= -0.99f && b1 >= 0.99f)
        for (uint32_t j = 0; j < g_nanch; j++)
            if ((in & (1ull << j)) && g_anch[j].code != GX_ANCHOR_STRETCH) {
                anchor_set(f, &g_anch[j], GX_ANCHOR_STRETCH);
                if (anchor_log()) rt_log("[anchor]   draw %u joins a band: stretched", j);
            }
}

/* #35: Player Entry's 3D models (each player's character on their board) in a wide mode. The game places them
 * from its projection, which the aspect patches widened, so each model kept its 4:3 fraction of the screen width
 * (2P's model at 0.73 of the half-width: half outside its panel, while the panels stay 4:3 in the middle). Each
 * perspective draw's place on screen (its position matrix's origin, projected) is recorded here; at the frame's
 * end pe_models_frame moves every model by one amount so that it sits where 4:3 shows it. */
static void pe_record(uint32_t cmd, const GxVertex* v, uint32_t count) {
    uint32_t pm = ((uint32_t)v->pos[3] * 4) & 0xFFC;
    float r0[4], r1[4], r2[4], P[4], xs;
    memcpy(r0, &g_gx.xf_mem[pm], sizeof r0);
    memcpy(r1, &g_gx.xf_mem[pm + 4], sizeof r1);
    memcpy(r2, &g_gx.xf_mem[pm + 8], sizeof r2);
    memcpy(P, &g_gx.xf_reg[0x20], sizeof P);
    memcpy(&xs, &g_gx.xf_reg[0x1A], 4);
    if (!(r2[3] < 0.0f)) return;  /* not in front of the camera */
    float x = -(P[0] * r0[3] + P[1] * r2[3]) / r2[3], y = -(P[2] * r1[3] + P[3] * r2[3]) / r2[3];
    if (g_gx.xf_reg[GX_XR_SHADOW_COLORS] && count) {
        /* Super Shadow's card: a strongly posed rig moves its skinning matrices' origins far from the body, so the
         * place is taken from the mesh itself (first, middle and last vertex, projected) (user, 2026-12-06) */
        float sx = 0, sy = 0;
        int n = 0;
        const uint32_t pick[3] = {0, count / 2, count - 1};
        for (int k = 0; k < 3; k++) {
            const GxVertex* w = v + pick[k];
            uint32_t m = ((uint32_t)w->pos[3] * 4) & 0xFFC;
            float a[12];
            memcpy(a, &g_gx.xf_mem[m], sizeof a);
            float vx = a[0] * w->pos[0] + a[1] * w->pos[1] + a[2] * w->pos[2] + a[3];
            float vy = a[4] * w->pos[0] + a[5] * w->pos[1] + a[6] * w->pos[2] + a[7];
            float vz = a[8] * w->pos[0] + a[9] * w->pos[1] + a[10] * w->pos[2] + a[11];
            if (!(vz < 0.0f)) continue;
            sx += -(P[0] * vx + P[1] * vz) / vz;
            sy += -(P[2] * vy + P[3] * vz) / vz;
            n++;
        }
        if (n) { x = sx / (float)n; y = sy / (float)n; }
    }
    if (xs < 0.0f) x = -x;  /* a mirrored viewport */
    /* the screen width this projection was built for, in 4:3 units (|P2 / P0| = its aspect): today the game builds
     * Player Entry's camera already widened (settings.c g_aspect_scale), so its models sit in their panels and need
     * no move; a 4:3-built camera is moved as before (2026-12-14: the move on a widened camera pushed player 2's
     * card over its name text) */
    float built = P[0] != 0.0f && P[2] != 0.0f ? fabsf(P[2] / P[0]) * 0.75f : 1.0f;
    int panel = air_shoes_card_panel();
    pe_add(cmd, count, x, x * built, panel >= 0 ? (unsigned)panel : (unsigned)((x > 0.0f) | (y < 0.0f) << 1));
}
/* The skinned array preserves the original GNO position indices. Match its
 * original list by the unskinned TEX0 array, which both lists share. Rigid
 * meshes already draw from their original position arrays. */
static uint32_t shadow_bind_positions(uint32_t obj, const FastPlan* fp, uint32_t* count) {
    if (fp->pos.type < 2 || fp->pos.stride != 12 || fp->tex[0].type < 2 ||
        obj < 0x80000000u || obj > 0x80000000u + GUEST_RAM_SIZE - 0x20u)
        return 0;
    uint32_t lists = ld32(obj + 0x18);
    uint32_t table = ld32(obj + 0x1C) & PPC_PHYS_MASK;
    if (!table || table >= GUEST_RAM_SIZE || lists > (GUEST_RAM_SIZE - table) / 8u)
        return 0;
    for (uint32_t i = 0; i < lists; i++) {
        const uint8_t* entry = mem_phys(table + i * 8u);
        uint32_t list = rd32(entry + 4) & PPC_PHYS_MASK;
        if (rd32(entry) != 1 || !list || list > GUEST_RAM_SIZE - 0x20u) continue;
        const uint8_t* desc = mem_phys(list);
        if ((rd32(desc + 0x1C) & PPC_PHYS_MASK) != fp->tex[0].base) continue;
        uint32_t format_count = rd32(desc);
        uint32_t pos = rd32(desc + 4) & PPC_PHYS_MASK;
        *count = format_count & 0xFFFFu;
        if ((format_count >> 16) == 1 && pos &&
            pos < GUEST_RAM_SIZE && *count <= (GUEST_RAM_SIZE - pos) / 12u)
            return pos;
    }
    return 0;
}

/* Select a swatch by the original UV and the vertex's position in the bind mesh. */
static unsigned shadow_swatch(const GxVertex* v, const uint8_t* bind, int rigid) {
    float u = v->tex[0][0] * SHADOW_ATLAS_SIZE;
    float t = v->tex[0][1] * SHADOW_ATLAS_SIZE;
    if (!(u >= 0 && u < SHADOW_SWATCH_SIZE)) return 0;
    float y = rdf(bind + 4);
    if (t >= SHADOW_SKIN_Y && t < SHADOW_SKIN_Y + SHADOW_SWATCH_SIZE) {
        /* The muzzle and inner ears share the skin swatch, with a gap at this height. */
        return y < 0.89f ? SHADOW_APRICOT_Y : 0;
    }
    if (!(t >= SHADOW_FUR_Y && t < SHADOW_FUR_Y + SHADOW_SWATCH_SIZE)) return 0;
    float x = fabsf(rdf(bind)), z = fabsf(rdf(bind + 8));
    /* outer ends of the arms, inside the red cuff trim: separate rigid pieces on the board model, part of the
     * skinned mesh on the skates model (2026-12-06), so checked for both */
    if (x > 0.30f && y > 0.64f && y < 0.81f && z < 0.10f) return SHADOW_CHARCOAL_Y;
    if (!rigid) return y < 0.30f ? SHADOW_CHARCOAL_Y : 0;  /* shoe panels */
    return 0;
}

static void shadow_palette_uvs(GxFrame* f, uint32_t* indices, uint32_t count, const FastPlan* fp,
                              const uint8_t* stream, uint32_t stride, uint32_t* next_vertex) {
    uint32_t bind_count;
    uint32_t bind = shadow_bind_positions(g_gx.xf_reg[GX_XR_SHADOW_COLORS], fp, &bind_count);
    if (!bind) return;

    gx_decode_sync();
    const uint32_t first = f->nverts;
    const int rigid = bind == fp->pos.base;
    unsigned pos_offset = fp->pnmtx_direct;
    for (int i = 0; i < 8; i++) pos_offset += fp->tmtx_direct[i];

    for (uint32_t i = 0; i < count; i += 3) {
        unsigned swatch = 0;
        for (int corner = 0; corner < 3; corner++) {
            uint32_t vertex = indices[i + corner];
            const uint8_t* src = stream + stride * (vertex - first) + pos_offset;
            uint32_t idx = fp->pos.type == 2 ? src[0] : rd16(src);
            unsigned match = idx < bind_count
                ? shadow_swatch(&f->verts[vertex], mem_phys(bind + 12u * idx), rigid) : 0;
            if (!match || (corner && match != swatch)) {
                swatch = 0;
                break;
            }
            swatch = match;
        }
        if (!swatch) continue;

        /* A strip can share corners with neighbouring surfaces. Remap whole
         * triangles so the sampler never interpolates across the atlas. */
        f->verts = grow(f->verts, &f->cap_verts, *next_vertex + 3, sizeof(GxVertex));
        for (int corner = 0; corner < 3; corner++) {
            GxVertex* v = &f->verts[*next_vertex];
            *v = f->verts[indices[i + corner]];
            v->tex[0][0] = (SHADOW_PATCH_X + 4.0f) / SHADOW_ATLAS_SIZE;
            v->tex[0][1] = (swatch + 4.0f) / SHADOW_ATLAS_SIZE;
            indices[i + corner] = (*next_vertex)++;
        }
    }
}

static void draw_impl(int prim, int vat, uint32_t count, const uint8_t* vertices, uint32_t vertex_size) {
    if (!count) return;
    if (g_state_dirty) {
        uint64_t ts = rt_ticks();
        push_state();
        g_state_ticks += rt_ticks() - ts;
        g_state_pushes++;
    }
    GxFrame* f = frame();
    /* decode each vertex once into the frame; quads, strips and fans become index lists */
    uint32_t out_n, kind;
    switch (prim) {
    case 0: case 1: out_n = count / 4 * 6; kind = GXP_TRIANGLES; break;  /* quads */
    case 2: out_n = count / 3 * 3; kind = GXP_TRIANGLES; break;
    case 3: case 4: out_n = count >= 3 ? (count - 2) * 3 : 0; kind = GXP_TRIANGLES; break;
    case 5: out_n = count / 2 * 2; kind = GXP_LINES; break;
    case 6: out_n = count >= 2 ? (count - 1) * 2 : 0; kind = GXP_LINES; break;
    default: out_n = count; kind = GXP_POINTS; break;
    }
    if (!out_n) return;
    if (f->nverts + count > f->cap_verts) gx_decode_sync();  /* queued decodes write into the array */
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + count, sizeof(GxVertex));
    const uint8_t* p = vertices;
    DecodePlan plan;
    plan_init(&plan, vat);
    FastPlan fplan;
    fast_plan_init(&fplan, &plan);
    if (atomic_load_explicit(&g_rr_skin_any, memory_order_relaxed)) {  /* a racer's skinned body in our pose */
        uint64_t pos = gx_cmd_pos();
        FastAttr* fa[2] = {&fplan.pos, &fplan.nrm};
        for (int k = 0; k < 2; k++)
            if (fa[k]->type >= 2) fa[k]->host = rr_anim_skin_map(pos, fa[k]->base, &fa[k]->hlen);
    }
    static int check = -1;
    if (check < 0) check = getenv("SR_DECODECHECK") != NULL;
    uint64_t td = rt_ticks();
    /* 2D in a wide mode: decoded here, the anchor needs the positions (wide_anchor) */
    int anchor = g_gx.xf_reg[0x26] != 0 && (g_gx.xf_reg[GX_XR_WIDE_FLAGS] & GX_WIDE_HUD_43) && f->wide_k > 1.0f;
    int pe = g_pe_models && g_gx.xf_reg[0x26] == 0 && count &&
             !(g_gx.xf_reg[GX_XR_ENTRY_PREVIEW] & GX_ENTRY_PREVIEW_PLACED);
    if (!check) {
        if (anchor || pe || g_gx.xf_reg[GX_XR_MODE_ROW] || g_gx.xf_reg[GX_XR_ENTRY_CARD] || !dj_queue(&fplan, &f->verts[f->nverts], count, vertices, count * vertex_size))
            decode_run(p, &fplan, &f->verts[f->nverts], count);
    } else {  /* SR_DECODECHECK: the reference decoder too, compared bit for bit */
        static unsigned long long checked, bad;
        const uint8_t* q = vertices;
        for (uint32_t i = 0; i < count; i++) {
            GxVertex ref;
            decode_planned(&q, &plan, &ref);
            decode_fast(&p, &fplan, &f->verts[f->nverts + i]);
            checked++;
            if (memcmp(&ref, &f->verts[f->nverts + i], sizeof ref) || p != q) {
                if (bad++ < 10)
                    rt_log("[decodecheck] mismatch: vat %d vcd %08X %08X vat %08X %08X %08X, vertex %u (stream %+d)", vat,
                           g_gx.cp[0x50], g_gx.cp[0x60], g_gx.cp[0x70 + vat], g_gx.cp[0x80 + vat], g_gx.cp[0x90 + vat], i,
                           (int)(p - q));
                p = q;
            }
        }
        if ((checked & ~0xFFFFFull) != ((checked - count) & ~0xFFFFFull))
            rt_log("[decodecheck] %llu vertices compared, %llu mismatches", checked, bad);
    }
    if (anchor) wide_anchor(f, f->nverts, count);
    g_decode_ticks += rt_ticks() - td;
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + out_n, sizeof(uint32_t));
    uint32_t* o = f->idx + f->nidx;
    const uint32_t v0 = f->nverts;
    uint32_t k = 0;
    switch (prim) {
    case 0: case 1:
        for (uint32_t i = 0; i + 3 < count; i += 4) {
            o[k++] = v0 + i; o[k++] = v0 + i + 1; o[k++] = v0 + i + 2;
            o[k++] = v0 + i; o[k++] = v0 + i + 2; o[k++] = v0 + i + 3;
        }
        break;
    case 3:
        for (uint32_t i = 2; i < count; i++) {
            if (i & 1) { o[k++] = v0 + i - 1; o[k++] = v0 + i - 2; o[k++] = v0 + i; }
            else { o[k++] = v0 + i - 2; o[k++] = v0 + i - 1; o[k++] = v0 + i; }
        }
        break;
    case 4:
        for (uint32_t i = 2; i < count; i++) { o[k++] = v0; o[k++] = v0 + i - 1; o[k++] = v0 + i; }
        break;
    case 6:
        for (uint32_t i = 1; i < count; i++) { o[k++] = v0 + i - 1; o[k++] = v0 + i; }
        break;
    default:
        for (uint32_t i = 0; i < out_n; i++) o[k++] = v0 + i;
        break;
    }
    /* unimplemented features in use, for the [perf] line: indirect stages (genmode bits 16-18),
     * fog (BP 0xF1 bits 21-23, the fog type), Z textures (BP 0xF4 bits 2-3) */
    if ((g_gx.bp[0x00] >> 16) & 7) g_feat_ind++;
    if ((g_gx.bp[0xF1] >> 21) & 7) g_feat_fog++;
    if ((g_gx.bp[0xF4] >> 2) & 3) g_feat_ztex++;
    /* textures used by the enabled TEV stages, looked up first: a lookup may queue a texture blit,
     * which must come before the draw */
    GxCmd tc;
    for (int i = 0; i < 8; i++) tc.tex[i] = -1;
    int stages = (int)((g_gx.bp[0x00] >> 10) & 15) + 1;
    for (int s = 0; s < stages; s++) {
        uint32_t order = g_gx.bp[0x28 + s / 2] >> ((s & 1) ? 12 : 0);
        int map = (int)(order & 7);
        if ((order >> 6) & 1 && tc.tex[map] < 0) lookup_map(&tc, map);
    }
    /* the indirect stages' textures (RAS1_IREF) */
    for (int n = 0; n < (int)((g_gx.bp[0x00] >> 16) & 7) && n < 4; n++) {
        int map = (int)((g_gx.bp[0x27] >> (6 * n)) & 7);
        if (tc.tex[map] < 0) lookup_map(&tc, map);
    }
    {
        int bs, bd;
        uint32_t bw, bh;
        int gx_texture_take_blit(int* src, int* dst, uint32_t* w, uint32_t* h);
        while (gx_texture_take_blit(&bs, &bd, &bw, &bh)) {
            GxCmd* b = push_cmd(GXC_TEXBLIT);
            b->copy[0] = (uint32_t)bs; b->copy[1] = (uint32_t)bd; b->copy[2] = bw; b->copy[3] = bh;
        }
    }
    {   /* a living-fire texture (a burning attack prop): gx_draw gives it its flames after the draw */
        int gx_texture_is_fire(int id);
        const int ft = tc.tex[g_gx.bp[0x28] & 7];
        if (ft >= 0 && gx_texture_is_fire(ft) && getenv("SR_FXLOG")) { static int left = 8; if (left-- > 0) rt_log("[fx] fire draw: kind %d, projection %u, %u vertices", (int)kind, g_gx.xf_reg[0x26], count); }
        const int fire = ft >= 0 && kind == GXP_TRIANGLES && g_gx.xf_reg[0x26] == 0 ? gx_texture_is_fire(ft) : 0;
        if (fire) { g_fire_draw_v0 = (int)v0; g_fire_draw_n = count; g_fire_draw_kind = fire; }
        if (fire >= 2) return;  /* a ball of fire (2) or a hit effect turned into one (3): flames only, its own shape is not drawn */
    }
    unsigned card = g_gx.xf_reg[GX_XR_ENTRY_CARD];
    /* The portrait callback also draws the stat panel. Only its full
     * character image belongs above the confirmed gear name. */
    if (card & 32) {
        GxTexture* t = gx_texture_get(tc.tex[g_gx.bp[0x28] & 7]);
        if (!t || t->width != t->height || t->width < 128 || count != 4) return;
        float vmin = 1, vmax = 0;
        for (unsigned j = 0; j < count; j++) {
            float y = f->verts[v0 + j].tex[0][1];
            vmin = fminf(vmin, y);
            vmax = fmaxf(vmax, y);
        }
        if (vmax - vmin < 0.95f) return;
    } else if (card && count == 4 && (card & 15) >= 5) {
        int map = g_gx.bp[0x28] & 7;
        GxTexture* t = gx_texture_get(tc.tex[map]);
        int cursor = card > 16;
        entry_tint(f->verts + v0, &tc.tex[map], t, (card & 15) - 5, cursor);
        if (t && t->width == 256 && t->height == (cursor ? 256 : 128))
            entry_label(f->verts + v0, &tc.tex[map], (card & 15) - 5, cursor);
    }
    unsigned head = GX_HUD_HEAD_SEAT(g_gx.xf_reg[GX_XR_HUD_SEAT]);
    if (head >= 5 && head <= 8 && count == 4) head_label(f->verts + v0, &tc.tex[g_gx.bp[0x28] & 7], head - 5);
    uint32_t next_vertex = v0 + count;
    if (kind == GXP_TRIANGLES && g_gx.xf_reg[GX_XR_SHADOW_COLORS]) {
        uint32_t order = g_gx.bp[0x28];
        GxTexture* texture = gx_texture_get(tc.tex[order & 7]);
        if ((order & 0x78u) == 0x40u && texture && texture->shadow_atlas)
            shadow_palette_uvs(f, o, k, &fplan, vertices, vertex_size, &next_vertex);
    }
    if ((g_settings.sun_rays > 0 || g_settings.sun_shadows > 0 || g_settings.rt_shadows > 0 ||
         g_settings.wet > 0 || g_settings.neon > 0 ||
         g_settings.rain > 0) && g_gx.xf_reg[0x26] == 0) {
        /* the night test: the ambient light of the racers' lit draws is each stage's own (render_gl.c night test) */
        uint32_t cc0 = g_gx.xf_reg[0x0E], amb = g_gx.xf_reg[0x0A];
        if ((cc0 & 2u) && (amb & 0xFFFFFF00u) && g_gx.xf_reg[GX_XR_RACER]) {  /* racers only (cars/signs vary) */
            float a = (0.2126f * (float)(amb >> 24) + 0.7152f * (float)((amb >> 16) & 255) + 0.0722f * (float)((amb >> 8) & 255)) / 255.0f;
            if (a > f->ambient) f->ambient = a;
        }
        /* PC sun rays: the sun is the farthest light of the frame's lit 3D draws (GX lights are in eye space; a
         * directional light is a point light placed far out; Metal City's is about 9,300 units up) */
        uint32_t cc = g_gx.xf_reg[0x0E];
        uint32_t mask = ((cc >> 2) & 15u) | (((cc >> 11) & 15u) << 4);
        for (int i = 0; (cc & 2u) && i < 8; i++) {
            if (!(mask & (1u << i))) continue;
            float p[3];
            memcpy(p, &g_gx.xf_mem[0x600 + i * 16 + 10], sizeof p);
            sun_tilt(p);
            float l2 = p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
            if (!(l2 > 1e6f) || l2 > 1e38f || (f->has_sun && l2 <= f->sun_l2)) continue;
            f->sun_l2 = l2;
            float l = sqrtf(l2);
            uint32_t col = g_gx.xf_mem[0x600 + i * 16 + 3];
            float r = (float)(col >> 24) / 255.0f, g = (float)((col >> 16) & 255) / 255.0f, b = (float)((col >> 8) & 255) / 255.0f;
            f->sun[0] = p[0] / l, f->sun[1] = p[1] / l, f->sun[2] = p[2] / l;
            f->sun[3] = r > g ? (r > b ? r : b) : (g > b ? g : b);
            f->has_sun = 1;
        }
    }
    GxCmd* c = push_cmd(GXC_DRAW);
    c->prim = (uint8_t)kind;
    c->a = f->nidx;
    c->b = k;
    memcpy(c->tex, tc.tex, sizeof c->tex);
    if (pe) pe_record((uint32_t)(c - f->cmds), &f->verts[f->nverts], count);
    f->nverts = next_vertex;
    f->nidx += k;
    g_verts_total += count;
    if (count==4 && g_gx.xf_reg[GX_XR_MODE_ROW])
        mode_row(f,v0,*c,g_gx.xf_reg[GX_XR_MODE_ROW]);
}


/* Racer boost aura: a procedural effect, additive vertex colour only (no textures).
 *  - a teardrop shell hugging the racer: rounded front, tail stretched behind him; its glow sits on the silhouette
 *    edge (rim factor from the view direction), so the middle stays clear and the model stays readable;
 *  - a brighter leading cap on the rounded front;
 *  - tapered streaks that start on the shell and stream backwards, camera-facing ribbons;
 *  - a few small sparks drifting back.
 * Model space of the racer: y up, AURA_FWD along +z (front), units about Sonic's height (~0.9). */
#define AURA_FWD 1.0f
#define AURA_CY 0.48f      /* shell centre height */
#define AURA_FRONT 0.62f   /* front tip, ahead of the centre */

typedef struct { float cam[3]; float tint[3]; float gain; GxFrame* f; } AuraCtx;

static void aura_put(AuraCtx* a, const float p[3], const float rgb[3], float alpha) {
    GxVertex* v = &a->f->verts[a->f->nverts++];
    memset(v, 0, sizeof *v);
    v->pos[0] = p[0]; v->pos[1] = p[1]; v->pos[2] = p[2] * AURA_FWD;
    v->nrm[1] = 1.0f;
    for (int i = 0; i < 3; i++) v->col[0][i] = rgb[i] * a->tint[i];
    alpha *= a->gain;
    v->col[0][3] = alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha;
}

static void aura_quad(AuraCtx* a, uint32_t v) {
    const uint32_t indices[] = {v, v + 1, v + 2, v, v + 2, v + 3};
    memcpy(a->f->idx + a->f->nidx, indices, sizeof indices);
    a->f->nidx += 6;
}

static float aura_hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
    return (float)(x & 0xFFFFFF) / 16777216.0f;
}

static void aura_mix(float out[3], const float a[3], const float b[3], float t) {
    for (int i = 0; i < 3; i++) out[i] = a[i] + (b[i] - a[i]) * t;
}

static int g_cr_alpha_test;  /* gx_custom_racer.h: alpha >= 64 passes (Ninja models' cut-out edges) */
static int g_aura_panel = -1;  /* the Player Entry card an effect belongs to: moved with its figure in the wide modes */
static void aura_submit(GxFrame* f, const uint32_t* transform, uint32_t first, int texture, int opaque) {
    /* Keep the guest viewport and depth. Restore the draw state after the effect. */
    uint32_t saved_bp[256], saved_xfr[128], saved_matrix[12];
    memcpy(saved_bp, g_gx.bp, sizeof saved_bp);
    memcpy(saved_xfr, g_gx.xf_reg, sizeof saved_xfr);
    memcpy(saved_matrix, g_gx.xf_mem, sizeof saved_matrix);
    memcpy(g_gx.xf_mem, transform, sizeof saved_matrix);
    g_gx.xf_reg[0x09] = 1;  /* one raster channel */
    g_gx.xf_reg[0x0E] = g_gx.xf_reg[0x10] = 1;  /* unlit vertex RGB and alpha */
    g_gx.xf_reg[0x3F] = 0;  /* no texture coordinates */
    g_gx.bp[0x00] = g_gx.bp[0x28] = 0;  /* one TEV stage, channel 0, no texture */
    g_gx.bp[0x40] = 1 | (3 << 1);  /* depth test LEQUAL, no depth write */
    g_gx.bp[0x41] = 1 | (1 << 3) | (1 << 5) | (4 << 8);  /* add src alpha * src color, RGB only */
    g_gx.bp[0x42] = 0;
    g_gx.bp[0xC0] = (1 << 19) | 0xFFFA;  /* RGB = raster RGB */
    g_gx.bp[0xC1] = (1 << 19) | 0xFFD0;  /* alpha = raster alpha */
    g_gx.bp[0xF1] = g_gx.bp[0xF4] = 0;
    g_gx.bp[0xF3] = (7 << 16) | (7 << 19);  /* always accept alpha */
    g_gx.bp[0xF6] = 4; g_gx.bp[0xF7] = 14;  /* identity raster swizzle */
    if (texture >= 0) {
        g_gx.xf_reg[0x3F] = 1;
        g_gx.xf_reg[0x40] = (5u << 7) | (1u << 4); /* pass UV0 through */
        g_gx.bp[0x28] = 1u << 6;                   /* texmap 0, texcoord 0 */
        g_gx.bp[0x80] = 1 | (1 << 2) | (1 << 4) | (4 << 5);  /* repeat, linear */
        g_gx.bp[0xC0] = (1 << 19) | 0xF8AF;        /* texture RGB x vertex RGB */
        g_gx.bp[0xC1] = (1 << 19) | 0xF2F0;        /* texture alpha x vertex alpha */
    }
    if (g_cr_alpha_test) g_gx.bp[0xF3] = 64u | (6u << 16) | (7u << 19);  /* alpha >= 64 AND always */
    if (opaque == 2) g_gx.bp[0x41] = 1 | (1 << 3) | (5 << 5) | (4 << 8);  /* over the picture instead of added to it: colours hold on a bright road */
    if (opaque == 1) {
        g_gx.bp[0x40] |= 1 << 4;  /* write depth for the textured mesh */
        g_gx.bp[0x41] = (1 << 3) | (1 << 4);
    }
    g_gx.xfm_dirty |= 1;
    g_gx.regs_dirty = 1;
    push_state();
    GxCmd* draw = push_cmd(GXC_DRAW);
    draw->prim = GXP_TRIANGLES;
    draw->a = first;
    draw->b = f->nidx - first;
    for (int i = 0; i < 8; ++i) draw->tex[i] = -1;
    draw->tex[0] = texture;
    if (opaque == 1 || texture == -2 || air_shoes_card_panel() >= 0 || g_aura_panel >= 0) {
        int panel = g_aura_panel >= 0 ? g_aura_panel : air_shoes_card_panel();
        if (g_pe_models && panel >= 0) pe_add((uint32_t)(draw - f->cmds), 0, 0.0f, 0.0f, (unsigned)panel);
        if (texture == -2) draw->tex[0] = -1;
    }
    memcpy(g_gx.bp, saved_bp, sizeof saved_bp);
    memcpy(g_gx.xf_reg, saved_xfr, sizeof saved_xfr);
    memcpy(g_gx.xf_mem, saved_matrix, sizeof saved_matrix);
    g_gx.xfm_dirty |= 1;
    g_gx.regs_dirty = 1;
    push_state();
}

unsigned long long gx_frames_presented(void);

#include "gx_air_jets.h"

/* Legacy fallback without the local profile. */

static void draw_air_jets(const uint32_t* transform, unsigned side, int small) {
    const float (*jets)[3] = gear_air_jets(side);
    if (!jets) return;
    GxFrame* f = frame();
    enum { VERTICES = 5 * 2 * 4, INDICES = 5 * 2 * 6 };
    if (f->nverts + VERTICES > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + VERTICES, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + INDICES, sizeof *f->idx);
    uint32_t first = f->nidx;
    AuraCtx context = {{0}, {1, 1, 1}, 1, f};
    const float size = small ? 0.42f : 1.0f, glow = small ? 0.55f : 0.7f;
    const float pulse = size * ((small ? 0.80f : 0.88f) + (small ? 0.20f : 0.12f) *
                                sinf((float)(gx_frames_presented() % 32) * (small ? 1.1f : 0.7f) + (float)side));
    const float core[3] = {0.78f, 0.90f, 1.0f}, tail[3] = {1.0f, 0.44f, 0.13f};
    for (int jet = 0; jet < 5; ++jet)
        for (int plane = 0; plane < 2; ++plane) {
            uint32_t first_vertex = f->nverts;
            for (int v = 0; v < 4; ++v) {
                float point[3];
                memcpy(point, jets[jet], sizeof point);
                float width = (v == 0 || v == 3 ? -1.0f : 1.0f) * (v < 2 ? 0.022f : 0.052f) * (small ? 0.7f : 1.0f);
                point[plane * 2] += width;
                if (v >= 2) {
                    point[1] -= 0.20f * pulse;
                    point[2] -= 0.25f * pulse;
                }
                point[2] *= AURA_FWD; /* aura_put maps its own forward convention back to model Z */
                aura_put(&context, point, v < 2 ? core : tail, v < 2 ? glow : 0.0f);
            }
            aura_quad(&context, first_vertex);
        }
    aura_submit(f, transform, first, -1, 0);
}

/* SR_AIR_SHOE_DIAG markers use view-space coordinates, like the
 * native palette, and enter the same card projection queue as footwear. */
static void draw_air_joint_marker(const uint32_t* transform, unsigned mode) {
    GxFrame* f = frame();
    enum { VERTS = 12 };
    if (f->nverts + VERTS > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + VERTS, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + 18, sizeof *f->idx);
    uint32_t first = f->nidx;
    const float color[4][3] = {{1,0.13f,0.08f}, {0.15f,1,0.22f}, {0.1f,0.7f,1}, {1,0.8f,0.1f}};
    AuraCtx context = {{0}, {1,1,1}, 1, f};
    for (int plane = 0; plane < 3; ++plane) {
        uint32_t v = f->nverts;
        for (int corner = 0; corner < 4; ++corner) {
            float p[3] = {0};
            p[plane] = corner == 0 || corner == 3 ? -0.044f : 0.044f;
            p[(plane + 1) % 3] = corner < 2 ? -0.008f : 0.008f;
            aura_put(&context, p, color[mode & 3u], 0.95f);
        }
        aura_quad(&context, v);
    }
    aura_submit(f, transform, first, -2, 0);
}

/* bend: the shin's placement of the shoe's space relative to the foot's (rr_anim.c fit_air_shoes). The shoe is
 * fixed to the foot; its cuff and tongue (the upper part) follow the shin, blended over the ankle, so a leaning
 * shin stays inside the cuff (stage intro, user 2026-12-10). */
static int cr_shoe_light(unsigned seat, const float* tm);  /* gx_custom_racer.h: the stage's light, as the added characters get it */
static void cr_lit(const float n[3], const float color[3], float out[3]);
/* seat: the racer who wears it, 8 = none (Player Entry: a light of its own) */
void gx_draw_air_shoe(const uint32_t* transform, unsigned mode, const uint32_t* bend, unsigned seat) {
    if (g_drop) return;
    if (mode & 8u) { draw_air_joint_marker(transform, mode); return; }
    if (mode & JET_ONLY) { if (mode & JET_PROFILE) draw_effect_jets(transform, mode, mode & JET_GOLD ? 1 : 2); return; }
    const unsigned side = mode & 1u;
    const unsigned soap = !!(mode & SHOE_SOAP);
    const unsigned which = soap ? (mode & SHOE_USUAL ? 2u : 1u) : 0u;
    static int textures[3] = {-1, -1, -1};
    int texture = textures[which];
    const ShoesAura* shoes = which == 2 ? gear_usual_shoes() : soap ? gear_soap_shoes() : gear_air_shoes();
    if (!shoes || side >= 2) return;
    const ShoesAura* mesh = &shoes[side];
    if (texture < 0) textures[which] = texture = gx_texture_from_rgba(mesh->width, mesh->height, mesh->rgba);
    if (texture < 0) return;
    GxFrame* f = frame();
    if (f->nverts + mesh->count > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + mesh->count, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + mesh->count, sizeof *f->idx);
    uint32_t first = f->nidx;
    float camera[12], shin[12];
    memcpy(camera, transform, sizeof camera);
    static float lows[3][2], highs[3][2];
    static int ready[3][2];
    float *low = lows[which], *high = highs[which];
    int *measured = ready[which];
    if (!measured[side]) {
        measured[side] = 1;
        low[side] = 1e9f; high[side] = -1e9f;
        for (uint32_t i = 0; i < mesh->count; ++i) {
            float y = mesh->vertices[i].pos[1];
            if (y < low[side]) low[side] = y;
            if (y > high[side]) high[side] = y;
        }
    }
    if (bend) memcpy(shin, bend, sizeof shin);
    const int stage = cr_shoe_light(seat, camera);
    const float y0 = low[side] + 0.50f * (high[side] - low[side]), y1 = low[side] + 0.74f * (high[side] - low[side]);
    for (uint32_t i = 0; i < mesh->count; ++i) {
        const ShoesAuraVertex* point = &mesh->vertices[i];
        f->idx[f->nidx++] = f->nverts;
        GxVertex* vertex = &f->verts[f->nverts++];
        memset(vertex, 0, sizeof *vertex);
        memcpy(vertex->pos, point->pos, sizeof point->pos);
        if (bend && point->pos[1] > y0) {
            float w = point->pos[1] >= y1 ? 1.0f : (point->pos[1] - y0) / (y1 - y0);
            w = w * w * (3.0f - 2.0f * w);
            for (int r = 0; r < 3; ++r) {
                float moved = shin[r * 4] * point->pos[0] + shin[r * 4 + 1] * point->pos[1] + shin[r * 4 + 2] * point->pos[2] + shin[r * 4 + 3];
                vertex->pos[r] += (moved - point->pos[r]) * w;
            }
        }
        memcpy(vertex->tex[0], point->uv, sizeof point->uv);
        float normal[3] = {0};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                normal[r] += camera[r * 4 + c] * point->normal[c];
        if (stage) {
            /* Sonic's usual shoes have no shading painted on them, and in a strong light their red was at its brightest all over: from
             * full where they face up and towards the viewer down to 0.62 at the sides and below (user, 2026-12-30) */
            const float len = sqrtf(normal[0]*normal[0] + normal[1]*normal[1] + normal[2]*normal[2]);
            const float form = which == 2 && len > 1e-5f ? 0.62f + 0.36f * fmaxf(0.0f, (0.30f*normal[0] + 0.74f*normal[1] + 0.60f*normal[2]) / len) : 1.0f, own[3] = {form, form, form};
            cr_lit(normal, own, vertex->col[0]);
            vertex->col[0][3] = 1.0f;
            continue;
        }
        float length = sqrtf(normal[0]*normal[0] + normal[1]*normal[1] + normal[2]*normal[2]);
        float facing = length > 1e-5f ? (0.25f*normal[0] + 0.62f*normal[1] + 0.74f*normal[2]) / length : 0;
        float illumination = 0.55f + 0.41f * fmaxf(facing, 0.0f);
        for (int c = 0; c < 3; ++c) vertex->col[0][c] = illumination;
        vertex->col[0][3] = 1.0f;
    }
    aura_submit(f, transform, first, texture, 1);
    if (mode & JET_PROFILE) draw_effect_jets(transform, mode, mode & JET_GOLD ? 1 : 0);
    else if (mode & 2u) draw_air_jets(transform, side, 0);
    else if (mode & 4u) draw_air_jets(transform, side, 1);
}

/* The supplied boost shell, animated: two layers of the same shell shimmer out of phase, ripples run from the
 * nose to the tail, the brightness flickers, and a new boost opens with a short burst. step = game steps. */
typedef struct {
    ShoesAura aura;
    int attempted, texture;
    uint32_t last_step, boost_start;
    float zmin, zmax;
    unsigned long long last_frame;
    float sub;
    uint32_t sub_step;
} SuppliedAura;

/* gold = 0: the Shoes' blue shell (sonic-shoes-boost-aura.glb); 1: Super Sonic and Super Shadow
 * (super-boost-aura.glb, the same shell coloured gold). Each file is optional. */
static int draw_shoes_aura(const uint32_t* transform, uint32_t step, int gold) {
    static SuppliedAura slots[2];
    SuppliedAura* S = &slots[gold ? 1 : 0];
    ShoesAura aura = S->aura;
    if (!S->attempted) {
        S->attempted = 1;
        char path[512];  /* the Shoes' shell: running-shoes/Sonic/boost-aura.glb (running_shoes.c) */
        const char* file = gold ? "super-boost-aura.glb" : rs_path(rs_row_of_character(0), "boost-aura.glb", path, sizeof path);
        if (file && gear_icon_load_boost_aura(file, &S->aura)) {
            aura = S->aura;
            S->texture = gx_texture_from_rgba(aura.width, aura.height, aura.rgba);
            S->zmin = 1e9f; S->zmax = -1e9f;
            for (uint32_t i = 0; i < aura.count; ++i) {
                S->zmin = fminf(S->zmin, aura.vertices[i].pos[2]);
                S->zmax = fmaxf(S->zmax, aura.vertices[i].pos[2]);
            }
            rt_log("[aura] supplied %s boost aura loaded: %u triangles, %dx%d", gold ? "gold" : "blue",
                   aura.count / 3, aura.width, aura.height);
        } else {
            rt_log("[aura] %s not loaded: the built-in glow is used", file ? file : "running-shoes boost-aura.glb");
        }
    }
    if (!aura.count) return 0;
    const int texture = S->texture;
    const float zmin = S->zmin, zmax = S->zmax;
    if (step - S->last_step > 3) S->boost_start = step;  /* the aura was not drawn just before: a new boost */
    S->last_step = step;

    /* sub-step time from the presented frames keeps the motion smooth in the faster frame-rate modes */
    unsigned long long fr = gx_frames_presented();
    if (step != S->sub_step) { S->sub_step = step; S->sub = 0.0f; }
    else if (fr != S->last_frame) S->sub = fminf(S->sub + 0.5f, 0.95f);
    S->last_frame = fr;
    const float sub = S->sub;
    const float t = (float)(step - S->boost_start) + sub;  /* steps since this boost began */
    const float burst = t < 10.0f ? 1.0f - t / 10.0f : 0.0f;  /* 1 -> 0 over the first 10 steps */
    const float open = 0.55f + 0.45f * (1.0f - burst * burst);  /* grows out from the body */
    const float ts = (float)(step % 100000u) + sub;              /* continuous clock for the waves */
    const float zspan = zmax - zmin > 1e-4f ? zmax - zmin : 1.0f;

    enum { LAYERS = 2 };
    const uint32_t total = aura.count * LAYERS;
    GxFrame* f = frame();
    if (f->nverts + total > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + total, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + total, sizeof *f->idx);
    uint32_t first = f->nidx;
    for (int layer = 0; layer < LAYERS; ++layer) {
        const float lscale = layer ? 1.10f : 1.0f, lalpha = layer ? 0.32f : 0.78f, lphase = layer ? 2.1f : 0.0f;
        /* whole-shell flicker: a few incommensurate waves, never fully off */
        const float flick = 0.80f + 0.12f * sinf(ts * 0.91f + lphase) + 0.08f * sinf(ts * 2.37f + 1.3f * lphase);
        for (uint32_t i = 0; i < aura.count; ++i) {
            const ShoesAuraVertex* source = &aura.vertices[i];
            f->idx[f->nidx++] = f->nverts;
            GxVertex* vertex = &f->verts[f->nverts++];
            memset(vertex, 0, sizeof *vertex);
            float x = source->pos[0], y = source->pos[1] - 0.64621544f, z = source->pos[2] - 0.52196f;
            const float along = (source->pos[2] - zmin) / zspan;  /* 0 at the tail, 1 at the nose */
            const float ang = atan2f(y, x);
            /* ripples travelling nose -> tail, twisting a little around the body */
            const float wave = sinf(ts * 0.67f + along * 9.0f + ang * 3.0f + lphase);
            const float sweep = sinf(ts * 0.31f - along * 15.0f - ang * 2.0f + lphase);
            const float swell = 1.0f + (0.07f + 0.08f * (1.0f - along)) * wave + 0.035f * sweep;
            /* the tail streams back and stretches with the rhythm */
            const float stretch = 1.0f + 0.16f * (1.0f - along) * (0.5f + 0.5f * sinf(ts * 0.43f + lphase));
            const float scale = 0.72f * open * lscale;
            vertex->pos[0] = x * swell * scale;
            vertex->pos[1] = AURA_CY + y * swell * scale;
            vertex->pos[2] = AURA_FWD * ((z < 0.0f ? z * stretch : z) * scale + 0.2f);
            memcpy(vertex->tex[0], source->uv, sizeof source->uv);
            vertex->tex[0][0] += (layer ? 0.013f : 0.008f) * sweep;
            float a = lalpha * flick * (0.78f + 0.15f * wave + 0.07f * sweep) + 0.26f * burst;
            vertex->col[0][0] = vertex->col[0][1] = vertex->col[0][2] = 0.84f;
            vertex->col[0][3] = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
        }
    }
    aura_submit(f, transform, first, texture, 0);
    return 1;
}

#include "gx_boost_fx.h"
#include "gx_charge_aura.h"
#include "gx_custom_racer.h"
#include "gx_emeralds.h"
#include "gx_chaos_spear.h"  /* Running Gear Shadow's Chaos Spear */

/* A Running Gear boost breaks the air (user, 2026-12-24, after Sonic Frontiers' boost): a thin pale ring round him, square to
 * his way, that opens fast past the edges of the picture, and a second one behind it. t 0..1. */
static void shock_ring(const uint32_t* transform, float t) {
    enum { SIDES = 48, RINGS = 2 };
    if (!(t >= 0.0f && t < 1.0f)) return;
    GxFrame* f = frame();
    const uint32_t need_v = RINGS * SIDES * 8, need_i = RINGS * SIDES * 12;
    if (f->nverts + need_v > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + need_v, sizeof *f->verts);
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + need_i, sizeof *f->idx);
    const uint32_t first = f->nidx;
    AuraCtx a = {{0}, {1, 1, 1}, 1, f};
    static const float pale[3] = {0.80f, 0.93f, 1.0f}, blue[3] = {0.25f, 0.55f, 1.0f};
    for (int r = 0; r < RINGS; r++) {
        const float s = (t - 0.14f * (float)r) / (1.0f - 0.14f * (float)r);
        if (s <= 0.0f) continue;
        const float open = 1.0f - (1.0f - s) * (1.0f - s) * (1.0f - s), size = (r ? 2.3f : 3.6f) * open + 0.25f;
        const float wide = (r ? 0.10f : 0.20f) * (0.4f + open), glow = (r ? 0.35f : 0.60f) * (1.0f - s) * (1.0f - s);
        const float z = 0.35f - 1.3f * open - 0.5f * (float)r;
        for (int k = 0; k < SIDES; k++) {
            const float q[2] = {6.2831853f * (float)k / SIDES, 6.2831853f * (float)(k + 1) / SIDES};
            const float in[3] = {size - wide, size, size + 0.35f * wide}, al[3] = {0.0f, glow, 0.0f};
            for (int b = 0; b < 2; b++) {
                const uint32_t v = f->nverts;
                for (int c = 0; c < 4; c++) {
                    const int e = b + (c == 1 || c == 2), w = c >= 2;
                    const float p[3] = {in[e] * cosf(q[w]), AURA_CY + in[e] * sinf(q[w]), z};
                    aura_put(&a, p, e == 1 ? pale : blue, al[e]);
                }
                aura_quad(&a, v);
            }
        }
    }
    if (f->nidx > first) aura_submit(f, transform, first, -1, 0);
}

/* flags: bits 0-2 the effect profile (0 Sonic's Shoes, 1 Super Shadow, 2 Shadow's Shoes, 3 Super Sonic), bit 3 = the
 * boost has ended (the shared effect fades out; the older auras draw nothing then, except the Air Shoes' release) */
void gx_draw_boost_aura(const uint32_t* transform, uint32_t step, unsigned racer, int gold, unsigned flags) {
    if (g_drop) return;
    if (g_gx.xf_reg[0x26] != 0 || racer >= 8 || (unsigned)gold >= 4) return;
    if (flags & 2097152u) { chaos_spear_show(transform, step, racer); return; }
    if (flags & 524288u) { excalibur_burst(transform, step, (flags & 1048576u) != 0); return; }
    if (flags & 8192u) {
        g_aura_panel = flags & 32768u ? (int)racer : -1;
        emerald_show(transform, step, flags & 32768u ? EM_CARD : flags & 65536u ? EM_INTRO : EM_RACE, (flags & 131072u) != 0, flags & 4194304u ? (int)racer : -1);
        g_aura_panel = -1;
        return;
    }
    if (flags & 16384u) {  /* 131072: Excalibur Sonic; 262144: his sword (after the armour, or alone in Sonic's hand) */
        g_aura_panel = flags & 32768u ? (int)racer : -1;
        super_body(transform, racer, flags & 262144u ? EB_SWORD : flags & 131072u ? EB_EXCALIBUR : EB_SUPER, !(flags & 131072u));
        g_aura_panel = -1;
        return;
    }
    if (flags & 4096u) { shock_ring(transform, (float)step / 30.0f); return; }
    if (flags & 64u) {  /* a fire attack (attack_effect = fire): the same halo in fire colours (profile 5) */
        charge_aura_draw(transform, 191u | (1u << 8) | (1u << 10) | (40u << 12), racer, 5);
        return;
    }
    if (flags & 128u) {  /* a boost of fire (boost_effect = fire): the same flame as a cone round the racer, its tip
                          * left behind (the racer's front is +z), not standing straight up */
        static const float at[3] = {0.0f, 0.60f, 0.15f}, back[3] = {0.0f, 0.10f, -1.0f};
        g_ca_place.gain = 1.7f;
        if (flags & 512u) { g_ca_place.gain = 1.0f; return; }  /* a flight figure: its fire follows its own outline (gx_custom_racer.h cr_contour) */
        /* (radius 0.85 stood far off her body: user, 2026-12-24) */
        flame_place_draw(transform, at, back, (flags & 1024u) ? 0.48f : 0.62f, 1.9f, 0.70f, racer, (flags & 256u) ? 6 : 5);  /* 1024: on foot (narrower than on a board) */  /* 256: the blue, quick flame */
        g_ca_place.gain = 1.0f;
        return;
    }
    if (flags & 2097152u) { charge_aura_draw(transform, step, racer, 8); return; }  /* a gravity move (gravity.c) */
    if (flags & 32u) {  /* a psychic hold: the charge aura's halo in cyan (gx_charge_aura.h profile 4) */
        if (flags & 8388608u) {  /* round a racer that floats, lying forward: along his body; step is its strength (191 = a boost) */
            static const float at[3] = {0.0f, 0.74f, 0.12f}, along[3] = {0.0f, 0.12f, -1.0f};
            g_ca_place.on = 1;
            memcpy(g_ca_place.c, at, sizeof at); memcpy(g_ca_place.axis, along, sizeof along);
            g_ca_place.radius = 0.58f; g_ca_place.height = 1.7f; g_ca_place.cone = 0.55f; g_ca_place.gain = 1.25f;
            charge_aura_draw(transform, (step & 255u) | (step >= 191u ? 1u << 8 : 0u) | (1u << 10) | (40u << 12), racer, 4);
            g_ca_place.on = 0; g_ca_place.gain = 1.0f;
            return;
        }
        charge_aura_draw(transform, 191u | (1u << 8) | (1u << 10) | (40u << 12), racer, 4);  /* steady, as in the green */
        return;
    }
    if (flags & 16u) {  /* the start charge's aura (gx_charge_aura.h); step carries the charge state */
        static int old = -1;
        if (old < 0) old = getenv("SR_AURA_OLD") != NULL;  /* tests: the earlier aura made of the boost effect's pieces */
        if (old) { g_fx_charge = 1; boost_fx_draw(transform, (uint32_t)(platform_now_ns() / 16666667ull), racer, flags & 3u, 1); g_fx_charge = 0; }
        else charge_aura_draw(transform, step, racer, (flags & 2048u) ? 7u : flags & 7u);
        return;
    }
    const int ended = (flags & 8u) != 0 || gold == 3;
    if (boost_fx_draw(transform, step, racer, flags & 7u, !ended)) return;
    if ((flags & 8u) && gold != 3) return;
    const int releasing = gold == 3;
    const int shadow_shoes = gold >= 2;
    static uint32_t shadow_boost_step[8];
    if (gold == 2) shadow_boost_step[racer] = step;
    uint32_t release_age = step - shadow_boost_step[racer];
    if (releasing && (!shadow_boost_step[racer] || release_age >= 10)) return;
    if (shadow_shoes) gold = 2;
    if (!shadow_shoes && draw_shoes_aura(transform, step, gold)) return;
    enum { FLOWS = 30, FLOW_SEG = 14, BOW_RINGS = 6, BOW_SIDES = 24, GLOW_RINGS = 14, GLOW_SIDES = 24 };
    const int sparks = shadow_shoes ? 18 : gold ? 12 : 4;
    const float FLOW_LEN = shadow_shoes ? 2.9f : 2.3f, BOW_S = 0.22f;
    static const float palettes[3][4][3] = {
        {{0.42f, 0.92f, 1.00f}, {0.14f, 0.40f, 1.00f}, {0.62f, 0.86f, 1.00f}, {0.52f, 0.40f, 0.95f}},
        {{1.00f, 0.76f, 0.28f}, {0.95f, 0.38f, 0.09f}, {1.00f, 0.92f, 0.64f}, {1.00f, 0.57f, 0.24f}},
        /* Warm particle body, blue electrical accents from the supplied boost study. */
        {{0.90f, 0.49f, 0.28f}, {0.68f, 0.14f, 0.06f}, {1.00f, 0.83f, 0.62f}, {0.42f, 0.76f, 1.00f}},
    };
    const float (*color)[3] = palettes[gold];
    const float* edge = color[0], *tail = color[1], *core = color[2], *spark = color[3];
    GxFrame* f = frame();
    const uint32_t nquad = FLOWS * FLOW_SEG + BOW_RINGS * BOW_SIDES + GLOW_RINGS * GLOW_SIDES + sparks;
    if (f->nverts + 4 * nquad > f->cap_verts) gx_decode_sync();
    f->verts = grow(f->verts, &f->cap_verts, f->nverts + 4 * nquad, sizeof(GxVertex));
    f->idx = grow(f->idx, &f->cap_idx, f->nidx + 6 * nquad, sizeof(uint32_t));
    uint32_t first = f->nidx;

    /* the camera in model space: view = M p + t, so p_cam = M^-1 (-t) */
    float m[12];
    memcpy(m, transform, sizeof m);
    AuraCtx a = {{0, 0, 0}, {1, 1, 1}, gold ? 0.38f : 0.6f, f};
    if (releasing) a.gain *= 1.0f - release_age / 10.0f;
    {
        /* Take on the scene's light: the ambient and first light colour of the racer just drawn (RGBA8) give the
         * effect their hue (half strength) and dim it where the stage is dark. */
        uint32_t amb = g_gx.xf_reg[0x0A], l0 = g_gx.xf_mem[0x603];
        float L[3], peak = 0;
        for (int i = 0; i < 3; i++) {
            int sh = 24 - 8 * i;
            L[i] = 0.35f * (float)((amb >> sh) & 255) / 255.0f + (float)((l0 >> sh) & 255) / 255.0f;
            peak = fmaxf(peak, L[i]);
        }
        if (peak > 0.02f) {
            for (int i = 0; i < 3; i++) a.tint[i] = 0.35f + 0.65f * (L[i] / peak);
            float lum = (0.3f * L[0] + 0.59f * L[1] + 0.11f * L[2]) / 1.35f;
            a.gain *= fminf(1.0f, fmaxf(0.5f, lum));
        }
        static int log_on = -1;
        if (log_on < 0) log_on = getenv("SR_AURALOG") != NULL;
        if (log_on && step % 60 == 0)
            rt_log("[aura] ambient %08X light0 %08X -> tint %.2f %.2f %.2f gain %.2f", amb, l0, a.tint[0], a.tint[1],
                   a.tint[2], a.gain);
    }
    {
        float r00 = m[0], r01 = m[1], r02 = m[2], r10 = m[4], r11 = m[5], r12 = m[6], r20 = m[8], r21 = m[9], r22 = m[10];
        float det = r00 * (r11 * r22 - r12 * r21) - r01 * (r10 * r22 - r12 * r20) + r02 * (r10 * r21 - r11 * r20);
        if (fabsf(det) < 1e-12f) return;
        float tx = -m[3], ty = -m[7], tz = -m[11];
        float i00 = (r11 * r22 - r12 * r21), i01 = (r02 * r21 - r01 * r22), i02 = (r01 * r12 - r02 * r11);
        float i10 = (r12 * r20 - r10 * r22), i11 = (r00 * r22 - r02 * r20), i12 = (r02 * r10 - r00 * r12);
        float i20 = (r10 * r21 - r11 * r20), i21 = (r01 * r20 - r00 * r21), i22 = (r00 * r11 - r01 * r10);
        a.cam[0] = (i00 * tx + i01 * ty + i02 * tz) / det;
        a.cam[1] = (i10 * tx + i11 * ty + i12 * tz) / det;
        a.cam[2] = (i20 * tx + i21 * ty + i22 * tz) / det * AURA_FWD;
    }

    /* The start of a boost briefly flares around the racer. */
    static uint32_t last_step[8], start_step[8];
    if (step - last_step[racer] > 3u) start_step[racer] = step;
    last_step[racer] = step;
    float age = (float)(step - start_step[racer]);
    float onset = fminf(1.0f, age / 9.0f);
    float flash = age < 14.0f ? 1.0f - age / 14.0f : 0.0f;
    float grow = 0.55f + 0.45f * (1.0f - (1.0f - onset) * (1.0f - onset)) + 0.06f * flash;
    float pulse = 1.0f + 0.06f * sinf((float)step * 0.45f);
    float t = (float)step;

    /* airflow: lines that meet a little ahead of his nose and sweep back round him like a bow wave, flaring out
     * behind (an open paraboloid, not a closed shell). Each line is faint along its length with bright pulses
     * running from the nose to the tail. Camera-facing ribbons, widest in the middle. */
    for (int i = 0; i < FLOWS; i++) {
        float h0 = aura_hash(500u + i), h1 = aura_hash(600u + i), h2 = aura_hash(700u + i);
        float ang = 6.2831853f * (i + 0.6f * (h0 - 0.5f)) / FLOWS;
        float reach = (0.85f + 0.3f * h1) * grow * (gold ? 0.78f : 1.0f);           /* how far out the line flares */
        float len = FLOW_LEN * (0.65f + 0.45f * h2) * (0.6f + 0.4f * onset);
        float twist = 0.35f * (h0 - 0.5f);                   /* a slight spiral */
        float dash = fmodf(t * (0.028f + 0.02f * h1) + h2, 1.0f);
        float dash2 = fmodf(dash + 0.5f, 1.0f);
        float wbase = (0.026f + 0.020f * h0) * grow;
        int accent = (i % 6) == 3;
        float pts[FLOW_SEG + 1][3], al[FLOW_SEG + 1], wd[FLOW_SEG + 1];
        for (int k = 0; k <= FLOW_SEG; k++) {
            float s = (float)k / FLOW_SEG;
            float r = reach * sqrtf(s * len / FLOW_LEN) * (1.0f + 0.12f * s);
            float a2 = ang + twist * s;
            pts[k][0] = cosf(a2) * r * 0.95f;
            pts[k][1] = AURA_CY + sinf(a2) * r * 0.85f;
            pts[k][2] = (AURA_FRONT - s * len) * grow;
            float g1 = (s - dash) / 0.10f, g2 = (s - dash2) / 0.10f;
            float pulse = expf(-g1 * g1) + 0.6f * expf(-g2 * g2);
            float fade = fminf(1.0f, s * 8.0f) * (1.0f - s);  /* soft at the nose and the tail */
            al[k] = (0.16f + 0.75f * pulse) * fade * onset * (1.0f + 0.8f * flash);
            wd[k] = wbase * (0.5f + 0.9f * sinf(3.1415927f * fminf(1.0f, s * 1.3f)));
        }
        for (int k = 0; k < FLOW_SEG; k++) {
            float d[3] = {pts[k + 1][0] - pts[k][0], pts[k + 1][1] - pts[k][1], pts[k + 1][2] - pts[k][2]};
            float e[3] = {a.cam[0] - pts[k][0], a.cam[1] - pts[k][1], a.cam[2] - pts[k][2]};
            float sx = d[1] * e[2] - d[2] * e[1], sy = d[2] * e[0] - d[0] * e[2], sz = d[0] * e[1] - d[1] * e[0];
            float sl = sqrtf(sx * sx + sy * sy + sz * sz);
            if (sl < 1e-9f) continue;
            sx /= sl; sy /= sl; sz /= sl;
            float s0 = (float)k / FLOW_SEG;
            float col[3];
            aura_mix(col, core, edge, fminf(1.0f, s0 * 2.5f));
            aura_mix(col, col, tail, fmaxf(0.0f, s0 - 0.5f) * 1.4f);
            if (accent) aura_mix(col, col, spark, 0.55f);
            uint32_t v = f->nverts;
            float p0[3] = {pts[k][0] + sx * wd[k], pts[k][1] + sy * wd[k], pts[k][2] + sz * wd[k]};
            float p1[3] = {pts[k + 1][0] + sx * wd[k + 1], pts[k + 1][1] + sy * wd[k + 1], pts[k + 1][2] + sz * wd[k + 1]};
            float p2[3] = {pts[k + 1][0] - sx * wd[k + 1], pts[k + 1][1] - sy * wd[k + 1], pts[k + 1][2] - sz * wd[k + 1]};
            float p3[3] = {pts[k][0] - sx * wd[k], pts[k][1] - sy * wd[k], pts[k][2] - sz * wd[k]};
            aura_put(&a, p0, col, al[k]); aura_put(&a, p1, col, al[k + 1]);
            aura_put(&a, p2, col, al[k + 1]); aura_put(&a, p3, col, al[k]);
            aura_quad(&a, v);
        }
    }

    /* the bow: a faint glow on the front of the same paraboloid only, brightest on its silhouette */
    for (int i = 0; i < BOW_RINGS; i++) {
        float s0 = BOW_S * i / BOW_RINGS, s1 = BOW_S * (i + 1) / BOW_RINGS;
        for (int sd = 0; sd < BOW_SIDES; sd++) {
            float a0 = 6.2831853f * sd / BOW_SIDES, a1 = 6.2831853f * (sd + 1) / BOW_SIDES;
            const float ss[4] = {s0, s0, s1, s1}, as[4] = {a0, a1, a1, a0};
            uint32_t v = f->nverts;
            for (int k = 0; k < 4; k++) {
                float s = ss[k], r = 0.9f * grow * sqrtf(s) * pulse;
                float p[3] = {cosf(as[k]) * r * 0.95f, AURA_CY + sinf(as[k]) * r * 0.85f, (AURA_FRONT - s * FLOW_LEN) * grow};
                /* normal of r = c sqrt(s): radial component and a forward component that grows near the tip */
                float dz = 0.5f * 0.9f * grow / sqrtf(fmaxf(s, 1e-3f)) / (FLOW_LEN * grow);
                float n[3] = {cosf(as[k]), sinf(as[k]), dz};
                float e[3] = {a.cam[0] - p[0], a.cam[1] - p[1], a.cam[2] - p[2]};
                float ln = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), le = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                float facing = le > 0 ? fabsf(n[0] * e[0] + n[1] * e[1] + n[2] * e[2]) / (ln * le) : 1.0f;
                float rim = powf(1.0f - facing, 1.5f);
                float fade = 1.0f - s / BOW_S;
                float col[3];
                aura_mix(col, core, edge, s / BOW_S);
                aura_put(&a, p, col, (0.10f + 0.40f * rim) * fade * fade * onset * (1.0f + flash));
            }
            aura_quad(&a, v);
        }
    }

    /* the glow: a soft ellipsoid round his body that is clearest in the middle and fades to nothing at its own
     * outline (no hard bubble edge), brightest part of the falloff a little inside the silhouette */
    for (int i = 0; i < GLOW_RINGS; i++) {
        float v0 = 3.1415927f * i / GLOW_RINGS, v1 = 3.1415927f * (i + 1) / GLOW_RINGS;
        for (int sd = 0; sd < GLOW_SIDES; sd++) {
            float a0 = 6.2831853f * sd / GLOW_SIDES, a1 = 6.2831853f * (sd + 1) / GLOW_SIDES;
            const float vs[4] = {v0, v0, v1, v1}, as[4] = {a0, a1, a1, a0};
            uint32_t v = f->nverts;
            for (int k = 0; k < 4; k++) {
                float n[3] = {sinf(vs[k]) * cosf(as[k]), sinf(vs[k]) * sinf(as[k]), cosf(vs[k])};  /* z = forward */
                const float rad[3] = {0.56f, 0.62f, 0.82f};
                float p[3] = {n[0] * rad[0] * grow * pulse, AURA_CY + n[1] * rad[1] * grow * pulse,
                              (0.05f + n[2] * rad[2]) * grow * pulse};
                float nn[3] = {n[0] / rad[0], n[1] / rad[1], n[2] / rad[2]};
                float e[3] = {a.cam[0] - p[0], a.cam[1] - p[1], a.cam[2] - p[2]};
                float ln = sqrtf(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                float le = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                float facing = le > 0 ? fabsf(nn[0] * e[0] + nn[1] * e[1] + nn[2] * e[2]) / (ln * le) : 1.0f;
                float soft = 2.4f * (1.0f - facing) * powf(facing, 0.9f);
                float front = n[2] > 0 ? n[2] : 0.0f;
                float col[3];
                aura_mix(col, tail, edge, 0.4f + 0.6f * front);
                aura_put(&a, p, col, 0.38f * soft * (0.7f + 0.3f * front) * onset * (1.0f + 0.6f * flash));
            }
            aura_quad(&a, v);
        }
    }

    /* sparks: small camera-facing diamonds drifting back past the shell */
    for (int i = 0; i < sparks; i++) {
        float h0 = aura_hash(100u + i), h1 = aura_hash(200u + i), h2 = aura_hash(300u + i);
        float cycle = fmodf(t * (0.022f + 0.015f * h1) + h0, 1.0f);
        float ang = 6.2831853f * h2;
        float p[3] = {cosf(ang) * 0.55f * (1.05f + 0.25f * h1) * grow,
                      AURA_CY + sinf(ang) * 0.60f * (1.05f + 0.25f * h1) * grow,
                      (AURA_FRONT * 0.3f - cycle * 1.6f) * grow};
        if (gold && i >= 4) {
            /* A low spray of small embers behind the skates. */
            p[0] = ((i & 1) ? 0.17f : -0.17f) + cosf(ang) * 0.16f * cycle;
            p[1] = 0.14f + 0.11f * h2 + 0.07f * sinf(ang) * cycle;
            p[2] = -0.14f - cycle * (1.1f + 0.5f * h1);
        }
        float e[3] = {a.cam[0] - p[0], a.cam[1] - p[1], a.cam[2] - p[2]};
        float le = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
        if (le < 1e-6f) le = 1;
        float d[3] = {e[0] / le, e[1] / le, e[2] / le};
        float ux[3] = {d[2], 0, -d[0]};  /* a side axis */
        float ul = sqrtf(ux[0] * ux[0] + ux[2] * ux[2]);
        if (ul < 1e-6f) { ux[0] = 1; ux[2] = 0; ul = 1; }
        ux[0] /= ul; ux[2] /= ul;
        float uy[3] = {d[1] * ux[2], d[2] * ux[0] - d[0] * ux[2], -d[1] * ux[0]};
        float s = 0.016f * (1.0f + 0.5f * h1);
        float al = (gold ? 0.72f : 0.35f) * sinf(cycle * 3.1415927f) * onset;
        const float* col = (i & 1) ? spark : core;
        uint32_t v = f->nverts;
        float q[4][3];
        for (int k = 0; k < 3; k++) {
            q[0][k] = p[k] + ux[k] * s; q[1][k] = p[k] + uy[k] * s;
            q[2][k] = p[k] - ux[k] * s; q[3][k] = p[k] - uy[k] * s;
        }
        for (int k = 0; k < 4; k++) aura_put(&a, q[k], col, al);
        aura_quad(&a, v);
    }

    aura_submit(f, transform, first, -1, 0);
}

/* BP 0x52: copy the EFB (or a part) to an XFB or a texture, optionally clearing it */
/* draws: decoded on the thread writing the GX FIFO (the game's), timed for [hitch] and [perf] */
void gx_draw(int prim, int vat, uint32_t count, const uint8_t* vertices, uint32_t vertex_size) {
    if (g_gx.xf_reg[GX_XR_RACER] == 2) { cr_light_note(); return; }  /* an added character: the game's model is not drawn (custom_racer.c) */
    if (g_gx.xf_reg[GX_XR_RACER]) cr_light_note();  /* a custom figure over the game's body or on a game's gear: the light of what the game still draws of that racer */
    if (g_gx.xf_reg[GX_XR_RACER]) {  /* SR_RACERLIGHTLOG (research): each lighting set-up the racers' draws use, once */
        static int log = -1;
        static uint32_t seen[64][5];
        static int n;
        if (log < 0) log = getenv("SR_RACERLIGHTLOG") != NULL;
        if (log && n < 64) {
            const uint32_t now[5] = {g_gx.xf_reg[0x0E], g_gx.xf_reg[0x0A], g_gx.xf_reg[0x0C], g_gx.xf_reg[0x09], g_gx.cp[0x50] & 0x7E00u};
            int known = 0;
            for (int i = 0; i < n; i++) known |= !memcmp(seen[i], now, sizeof now);
            if (!known) {
                memcpy(seen[n++], now, sizeof now);
                const uint32_t vat0 = g_gx.cp[0x70 + vat], nf = (vat0 >> 10) & 7u, base = g_gx.cp[0xA1] | 0x80000000u, stride = g_gx.cp[0xB1] & 255u;
                float len[3] = {0, 0, 0};
                for (int q = 0; q < 3 && base >= 0x80000000u && base < 0x81800000u - 4096u; q++) {
                    float nn[3];
                    for (int k = 0; k < 3; k++) {
                        const uint32_t at = base + (uint32_t)q * 40u * stride + (uint32_t)k * (nf == 4 ? 4u : nf == 3 ? 2u : 1u);
                        nn[k] = nf == 4 ? ldf32(at) : nf == 3 ? (float)(int16_t)ld16(at) / 16384.0f : (float)(int8_t)ld8(at) / 64.0f;
                    }
                    len[q] = sqrtf(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                }
                rt_log("[racerlight] step %u chan %08X ambient %08X material %08X chans %u vcd %04X, normals format %u stride %u lengths %.2f %.2f %.2f, tev stages %u, colour scale %u", ld32(0x8021BB64u), now[0], now[1], now[2], now[3], now[4],
                       nf, stride, len[0], len[1], len[2], ((g_gx.bp[0x00] >> 10) & 15u) + 1u, (g_gx.bp[0xC0] >> 20) & 3u);
            }
        }
    }
    uint64_t t = rt_ticks();
    draw(prim, vat, count, vertices, vertex_size);
    g_draw_total += rt_ticks() - t;
}

/* Online play, each player's own view, full screen (docs/ONLINE.md "Own view"). A two-player race is a split
 * screen: player 1's 3D in the top half (a 640x240 viewport), player 2's in the bottom half, then one
 * full-screen 2D pass with both HUDs and the track map across the middle. Every machine must still compute
 * both views (the game state), so only the finished frame's states are changed before it is drawn, never
 * game memory:
 *  - this player's half viewports become the full screen; the 3D sees more above and below
 *    (SR_OWNVIEW=1, default) or is zoomed in with the sides cut (SR_OWNVIEW=2); 0 = the old half picture;
 *  - the other player's half draws nothing (empty scissor), and its EFB copies clear nothing;
 *  - EFB copies of this player's half (screen effects) take the whole screen;
 *  - the HUD: each 2D draw of this player's half keeps its size and moves whole to the top or bottom of the
 *    screen (by which part of the half it is in); the other player's HUD is hidden; the map (draws across the
 *    middle and everything inside them) stays; player 1's timer (top middle) is shown to player 2 too.
 * Per-draw moves are new copies of the draw's register block with the orthographic projection changed
 * (clip' = s * clip + o), so the shaders and backends need nothing new. */
static int ownview_mode(void) {
    static int m = -1;
    if (m < 0) m = getenv("SR_OWNVIEW") ? atoi(getenv("SR_OWNVIEW")) : 1;
    return m;
}
static float fbits(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static uint32_t ubits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
/* the viewport of a register block: 0 top half, 1 bottom half, 2 full screen, -1 other */
static int ov_viewport(const GxUniforms* u) {
    float xs = fabsf(fbits(u->xfr[0x1A])), ys = fabsf(fbits(u->xfr[0x1B])), yo = fbits(u->xfr[0x1E]);
    float vy = yo - ys - (float)(((u->bp[0x59] >> 10) & 0x3FF) * 2);
    if (xs != 320.0f) return -1;
    if (ys == 120.0f) return vy > -1.0f && vy < 1.0f ? 0 : vy > 239.0f && vy < 241.0f ? 1 : -1;
    return ys == 240.0f && vy > -1.0f && vy < 1.0f ? 2 : -1;
}
/* clip' = s * clip + o; hide: nothing drawn; tm >= 0: the texture matrix at that XF word address gets its t row
 * as ts * t + to (the speed blur's picture coordinates) */
typedef struct { float sx, ox, sy, oy; int hide, tm; float ts, to; } OvXform;
#define OV_NONE ((OvXform){1.0f, 0.0f, 1.0f, 0.0f, 0, -1, 1.0f, 0.0f})
typedef struct { int src, xt, idx, xidx; OvXform t; } OvCached;
static int ov_identity(const OvXform* t) {
    return !t->hide && t->tm < 0 && t->sx == 1.0f && t->ox == 0.0f && t->sy == 1.0f && t->oy == 0.0f;
}
static void ov_no_scissor(GxUniforms* u) { u->bp[0x21] = (u->bp[0x21] & ~0x7FFu) | ((u->bp[0x20] & 0x7FFu) - 1u); }
/* a draw's extent in clip space (orthographic register block u, XF chunk table t): x0 x1 y0 y1, +y = up */
static void ov_bbox(const GxFrame* f, const GxCmd* d, const GxUniforms* u, const GxXTab* t, float b[4]) {
    float P0 = fbits(u->xfr[0x20]), P1 = fbits(u->xfr[0x21]), P2 = fbits(u->xfr[0x22]), P3 = fbits(u->xfr[0x23]);
    b[0] = b[2] = 1e30f;
    b[1] = b[3] = -1e30f;
    for (uint32_t i = 0; i < d->b; i++) {
        const GxVertex* v = &f->verts[f->idx[d->a + i]];
        uint32_t pm = ((uint32_t)v->pos[3] * 4) & 0xFFC;
        float r[8];
        for (uint32_t k = 0; k < 8; k++) {
            uint32_t w = pm + k;
            r[k] = w / GX_XFM_CHUNK < GX_XFM_CHUNKS
                       ? fbits(f->xchunks[(size_t)t->xtab[w / GX_XFM_CHUNK] * GX_XFM_CHUNK + w % GX_XFM_CHUNK]) : 0.0f;
        }
        float x = P0 * (r[0] * v->pos[0] + r[1] * v->pos[1] + r[2] * v->pos[2] + r[3]) + P1;
        float y = P2 * (r[4] * v->pos[0] + r[5] * v->pos[1] + r[6] * v->pos[2] + r[7]) + P3;
        if (fbits(u->xfr[0x1A]) < 0.0f) x = -x;
        if (x < b[0]) b[0] = x;
        if (x > b[1]) b[1] = x;
        if (y < b[2]) b[2] = y;
        if (y > b[3]) b[3] = y;
    }
}
/* ---- the native Track Select vote (user design 2026-12-16; netplay.c vote_publish) ----
 * The game's own Track Select pieces, rearranged: the 8 track pictures (one resident 256x256 picture sheet, 3 x 3
 * cells of 0.328) as a 4 x 2 grid of cards, and under each picture two of the drop-down's course plates with the
 * course and its pair named from the resident name sheet (512x256, row k = track k: u 0-0.312 the pair, 0.312-0.625
 * the course). Each player's tag (the plate tinted in their Player Entry colour, "nP") sits on the picture: the top
 * half for the course, the bottom half for its pair. The row, its frame and arrows, the header name, Rule Settings,
 * Best Lap and the drop-down are left out while the vote is on (the host's game still runs them underneath).
 * Every piece is a copy of one of the game's own draws of this frame, with that draw's state: render only. */
typedef struct { int cmd, state; float b[4], u0, v0, u1, v1; } VoteBase;
static int vote_tex_size(const GxCmd* c, int w, int h) {
    GxTexture* t = gx_texture_get(c->tex[0]);
    return t && (int)t->game_w == w && (int)t->game_h == h;  /* a texture pack's larger picture is still that sheet */
}
static void vote_uv(const GxFrame* f, const GxCmd* c, float* u0, float* v0, float* u1, float* v1) {
    *u0 = *v0 = 1e30f; *u1 = *v1 = -1e30f;
    for (uint32_t i = 0; i < c->b; i++) {
        const GxVertex* v = &f->verts[f->idx[c->a + i]];
        if (v->tex[0][0] < *u0) *u0 = v->tex[0][0];
        if (v->tex[0][0] > *u1) *u1 = v->tex[0][0];
        if (v->tex[0][1] < *v0) *v0 = v->tex[0][1];
        if (v->tex[0][1] > *v1) *v1 = v->tex[0][1];
    }
}
static int vote_near(float a, float b) { return fabsf(a - b) < 0.012f; }
/* The split-screen course map's dark backing (HUD sheet 512x512, u 0.146-0.451 from v 0.408): in the one-player
 * online views it stood alone as a dark see-through box with the racers' heads in it, in the countdown and when a
 * racer respawned (2P: right of the middle; 4P: over a quarter of the screen; players' "black square"). Left out
 * there; the map's own lines and heads stay. SR_TEST_MAPPANEL=1 keeps it. */
static int map_panel_back(const GxFrame* f, const GxCmd* c) {
    static int keep = -1;
    if (keep < 0) keep = getenv("SR_TEST_MAPPANEL") != NULL;
    if (keep || c->type != GXC_DRAW || !vote_tex_size(c, 512, 512)) return 0;
    float u0, v0, u1, v1;
    vote_uv(f, c, &u0, &v0, &u1, &v1);
    return fabsf(u0 - 0.146f) < 0.006f && fabsf(u1 - 0.451f) < 0.006f && fabsf(v0 - 0.408f) < 0.006f && v1 < 0.47f;
}
/* the racers' heads drawn on that backing go with it (they floated in the air without it) */
static void panel_box(float pb[4], const float b[4]) {
    if (b[0] < pb[0]) pb[0] = b[0];
    if (b[1] > pb[1]) pb[1] = b[1];
    if (b[2] < pb[2]) pb[2] = b[2];
    if (b[3] > pb[3]) pb[3] = b[3];
}
static int in_panel(const float pb[4], const float b[4]) {
    float cx = 0.5f * (b[0] + b[1]), cy = 0.5f * (b[2] + b[3]);
    return pb[0] < pb[1] && cx > pb[0] && cx < pb[1] && cy > pb[2] && cy < pb[3] && b[1] - b[0] < 0.2f;
}
/* one copy of base at clip box (x0..x1, y0..y1, +y up), its picture part uv (u0,v0)-(u1,v1), texture tex (-1: the
 * base's), colour rgba (multiplies the base's) */
static void vote_copy(GxFrame* f, const VoteBase* B, float x0, float x1, float y0, float y1,
                      float u0, float v0, float u1, float v1, int tex, const float rgba[4]) {
    if (g_mode_nlater >= sizeof g_mode_later / sizeof g_mode_later[0]) return;
    const GxCmd* d = &f->cmds[B->cmd];
    if (d->b != 6) return;
    const GxUniforms* un = &f->unis[f->cmds[B->state].a];
    const GxXTab* xt = &f->xtabs[f->cmds[B->state].b];
    float P0 = fbits(un->xfr[0x20]), P1 = fbits(un->xfr[0x21]), P2 = fbits(un->xfr[0x22]), P3 = fbits(un->xfr[0x23]);
    int mirror = fbits(un->xfr[0x1A]) < 0.0f;
    ModeDraw* m = &g_mode_later[g_mode_nlater];
    m->has_state = 1;
    m->state = f->cmds[B->state];
    m->draw = *d;
    if (tex >= 0) m->draw.tex[0] = tex;
    uint32_t first = f->idx[d->a];
    for (int i = 0; i < 6; i++) m->idx[i] = f->idx[d->a + i] - first;
    for (int i = 0; i < 6; i++) if (m->idx[i] > 3) return;  /* a quad's four vertices, one after another */
    for (int k = 0; k < 4; k++) {
        GxVertex w = f->verts[first + (uint32_t)k];
        uint32_t pm = ((uint32_t)w.pos[3] * 4) & 0xFFC;
        float r[8];
        for (uint32_t q = 0; q < 8; q++) {
            uint32_t a = pm + q;
            r[q] = a / GX_XFM_CHUNK < GX_XFM_CHUNKS ? fbits(f->xchunks[(size_t)xt->xtab[a / GX_XFM_CHUNK] * GX_XFM_CHUNK + a % GX_XFM_CHUNK]) : 0.0f;
        }
        if (fabsf(r[0]) < 1e-9f || fabsf(r[5]) < 1e-9f || fabsf(P0) < 1e-9f || fabsf(P2) < 1e-9f) return;
        float x = P0 * (r[0] * w.pos[0] + r[1] * w.pos[1] + r[2] * w.pos[2] + r[3]) + P1;
        float y = P2 * (r[4] * w.pos[0] + r[5] * w.pos[1] + r[6] * w.pos[2] + r[7]) + P3;
        if (mirror) x = -x;
        float tx = (x - B->b[0]) / (B->b[1] - B->b[0]), ty = (y - B->b[2]) / (B->b[3] - B->b[2]);
        float nx = x0 + tx * (x1 - x0), ny = y0 + ty * (y1 - y0);
        if (mirror) nx = -nx;
        /* solve the 2D (axis-aligned) transform for the new position */
        float py = ((ny - P3) / P2 - r[4] * w.pos[0] - r[6] * w.pos[2] - r[7]) / r[5];
        float px = ((nx - P1) / P0 - r[1] * py - r[2] * w.pos[2] - r[3]) / r[0];
        py = ((ny - P3) / P2 - r[4] * px - r[6] * w.pos[2] - r[7]) / r[5];
        w.pos[0] = px; w.pos[1] = py;
        float su = B->u1 > B->u0 ? (w.tex[0][0] - B->u0) / (B->u1 - B->u0) : 0.0f;
        float sv = B->v1 > B->v0 ? (w.tex[0][1] - B->v0) / (B->v1 - B->v0) : 0.0f;
        w.tex[0][0] = u0 + su * (u1 - u0);
        w.tex[0][1] = v0 + sv * (v1 - v0);
        for (int c = 0; c < 4; c++) w.col[0][c] *= rgba[c];
        w.nrm[3] = (float)GX_ANCHOR_MIDDLE;
        m->v[k] = w;
    }
    g_mode_nlater++;
}
/* ---- the start charge gauge (Running characters, countdown; shoes_gear.c) ----
 * SR_GAUGEDUMP=1 (tests): once, while the needle is up, every flat (2D) quad of the frame with its texture size,
 * clip box and picture part, to pick the race HUD pieces the gauge is built from. */
int shoes_charge_meter(unsigned seat, float* needle, float* lo, float* hi);
unsigned shoes_charge_local_seat(void);  /* shoes_gear.c: this screen's own racer */
static void charge_gauge_dump(GxFrame* f) {
    static int on = -1, done;
    if (on < 0) on = getenv("SR_GAUGEDUMP") != NULL;
    float n, lo, hi;
    if (!on || done || !shoes_charge_meter(shoes_charge_local_seat(), &n, &lo, &hi) || n < 0.3f) return;
    done = 1;
    int cu = -1, ct = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0 || c->b != 6) continue;
        float b[4], u0, v0, u1, v1;
        ov_bbox(f, c, u, &f->xtabs[ct], b);
        vote_uv(f, c, &u0, &v0, &u1, &v1);
        GxTexture* t = gx_texture_get(c->tex[0]);
        const GxVertex* v = &f->verts[f->idx[c->a]];
        rt_log("[gauge] cmd %u tex %d %dx%d box x %.3f..%.3f y %.3f..%.3f uv %.3f,%.3f-%.3f,%.3f col %.2f %.2f %.2f %.2f",
               i, (int)c->tex[0], t ? (int)t->width : 0, t ? (int)t->height : 0, b[0], b[1], b[2], b[3], u0, v0, u1, v1,
               v->col[0][0], v->col[0][1], v->col[0][2], v->col[0][3]);
    }
}
/* ---- the start charge gauge, drawn with the race HUD's own pieces (user, 2026-12-17: "like it came naturally
 * from the game") ----
 * A half-round speedometer at the bottom centre during the countdown: a dial band of small plates (the HUD's own
 * plain plate, the one its air gauge is filled with, tinted the HUD's cyan, green for the zone to hold, red past
 * it), a white needle on a hub, a dark backing, and the HUD's "BOOST" word under it. Every piece is a copy of one
 * of the game's own HUD draws of this frame with that draw's state (texture sheet, blending), so texture packs
 * and screen modes apply to it as to the rest of the HUD. Render only. If the pieces are not found (another HUD
 * layout), nothing is drawn here and the overlay's plain bar shows instead (gx_charge_gauge_native). */
static volatile uint64_t g_gauge_ns;
int gx_charge_gauge_native(void) { uint64_t t = g_gauge_ns; return t && platform_now_ns() - t < 500000000ull; }
/* a copy of base with its four corners at clip points bl, br, tl, tr */
/* SR_NO_BOOST_GAUGE=1: the Running Gear's boost bar off (the game's air meter) */
static int boost_gauge_off(void) {
    static int off = -1;
    if (off < 0) off = getenv("SR_NO_BOOST_GAUGE") != NULL;
    return off;
}
static int g_gauge_anchor;  /* gx_boost_gauge.h: the screen edge the next pieces go with in wide modes */
static int g_gauge_bare;  /* the base is the meter's body, not its plate: its colour and the way its picture lies do not count */
static int g_gauge_tex = -1;  /* >= 0: the next gauge_quad shows this whole texture in place of the base's */
static void gauge_quad(GxFrame* f, const VoteBase* B, const float bl[2], const float br[2], const float tl[2],
                       const float tr[2], const float rgba[4]) {
    if (g_mode_nlater >= sizeof g_mode_later / sizeof g_mode_later[0]) return;
    const GxCmd* d = &f->cmds[B->cmd];
    if (d->b != 6) return;
    const GxUniforms* un = &f->unis[f->cmds[B->state].a];
    const GxXTab* xt = &f->xtabs[f->cmds[B->state].b];
    float P0 = fbits(un->xfr[0x20]), P1 = fbits(un->xfr[0x21]), P2 = fbits(un->xfr[0x22]), P3 = fbits(un->xfr[0x23]);
    int mirror = fbits(un->xfr[0x1A]) < 0.0f;
    ModeDraw* m = &g_mode_later[g_mode_nlater];
    m->has_state = 1;
    m->state = f->cmds[B->state];
    m->draw = *d;
    uint32_t first = f->idx[d->a];
    for (int i = 0; i < 6; i++) m->idx[i] = f->idx[d->a + i] - first;
    for (int i = 0; i < 6; i++) if (m->idx[i] > 3) return;
    for (int k = 0; k < 4; k++) {
        GxVertex w = f->verts[first + (uint32_t)k];
        uint32_t pm = ((uint32_t)w.pos[3] * 4) & 0xFFC;
        float r[8];
        for (uint32_t q = 0; q < 8; q++) {
            uint32_t a = pm + q;
            r[q] = a / GX_XFM_CHUNK < GX_XFM_CHUNKS ? fbits(f->xchunks[(size_t)xt->xtab[a / GX_XFM_CHUNK] * GX_XFM_CHUNK + a % GX_XFM_CHUNK]) : 0.0f;
        }
        if (fabsf(r[0]) < 1e-9f || fabsf(r[5]) < 1e-9f || fabsf(P0) < 1e-9f || fabsf(P2) < 1e-9f) return;
        float x = P0 * (r[0] * w.pos[0] + r[1] * w.pos[1] + r[2] * w.pos[2] + r[3]) + P1;
        float y = P2 * (r[4] * w.pos[0] + r[5] * w.pos[1] + r[6] * w.pos[2] + r[7]) + P3;
        if (mirror) x = -x;
        float tx = (x - B->b[0]) / (B->b[1] - B->b[0]), ty = (y - B->b[2]) / (B->b[3] - B->b[2]);
        tx = tx < 0.5f ? 0.0f : 1.0f; ty = ty < 0.5f ? 0.0f : 1.0f;
        float nx = (1 - ty) * ((1 - tx) * bl[0] + tx * br[0]) + ty * ((1 - tx) * tl[0] + tx * tr[0]);
        float ny = (1 - ty) * ((1 - tx) * bl[1] + tx * br[1]) + ty * ((1 - tx) * tl[1] + tx * tr[1]);
        {   /* nx, ny are screen positions; the piece draws through the base's viewport, which a two-player
             * online picture moves (player 1's half made the whole screen): into that viewport's own space,
             * or the gauge went off player 1's screen (user's picture 2026-12-19) */
            float vxs = fbits(un->xfr[0x1A]), vys = fbits(un->xfr[0x1B]);
            float vxo = fbits(un->xfr[0x1D]) - (float)((un->bp[0x59] & 0x3FF) * 2);
            float vyo = fbits(un->xfr[0x1E]) - (float)(((un->bp[0x59] >> 10) & 0x3FF) * 2);
            if (fabsf(vxs) > 1.0f && fabsf(vys) > 1.0f) {
                float sx = (nx + 1.0f) * 320.0f, sy = (1.0f - ny) * 240.0f;
                nx = (sx - vxo) / fabsf(vxs);
                ny = (sy - vyo) / vys;
            }
        }
        if (mirror) nx = -nx;
        float py = ((ny - P3) / P2 - r[4] * w.pos[0] - r[6] * w.pos[2] - r[7]) / r[5];
        float px = ((nx - P1) / P0 - r[1] * py - r[2] * w.pos[2] - r[3]) / r[0];
        py = ((ny - P3) / P2 - r[4] * px - r[6] * w.pos[2] - r[7]) / r[5];
        w.pos[0] = px; w.pos[1] = py;
        for (int c = 0; c < 4; c++) w.col[0][c] = (g_gauge_bare || B->u1 - B->u0 < 0.03f ? 1.0f : w.col[0][c]) * rgba[c];
        if (0 && g_gauge_tex < 0 && B->u1 - B->u0 < 0.03f) {  /* off: the user prefers the rayed look this removes */
            /* a plain plate: one point of it for the whole piece, so its edge texels are never stretched over a
             * shape (they showed as rays in the backing) */
            w.tex[0][0] = 0.5f * (B->u0 + B->u1);
            w.tex[0][1] = 0.5f * (B->v0 + B->v1);
        }
        if (g_gauge_tex >= 0) {
            w.tex[0][0] = B->u1 > B->u0 ? (w.tex[0][0] - B->u0) / (B->u1 - B->u0) : 0.0f;
            w.tex[0][1] = B->v1 > B->v0 ? (w.tex[0][1] - B->v0) / (B->v1 - B->v0) : 0.0f;
            if (g_gauge_bare) { w.tex[0][0] = tx; w.tex[0][1] = ty; }
        }
        w.nrm[3] = (float)g_gauge_anchor;
        m->v[k] = w;
    }
    if (g_gauge_tex >= 0) m->draw.tex[0] = g_gauge_tex;
    g_mode_nlater++;
}
/* 640 x 480 game pixels (y down) to a clip point */
/* The gauge is laid out for a one-player screen (640 x 480 game pixels, its hub at the bottom centre) and then put
 * at the bottom centre of its player's view: the whole screen, a half of the two-player split or a quarter of the
 * four-player one (user, 2026-12-19: the gauge for every player, 8 online and 4 on one screen). */
static float g_gauge_vx, g_gauge_vy = -1.0f, g_gauge_s = 1.0f;
static int g_gauge_views = 1;  /* how many views share the picture; above: the view's bottom centre (clip space), size */
static void gauge_pt(float out[2], float x, float y) {
    out[0] = (x / 320.0f - 1.0f) * g_gauge_s + g_gauge_vx;
    out[1] = (1.0f - y / 240.0f + 1.0f) * g_gauge_s + g_gauge_vy;
}
/* a plate from (x0,y0) to (x1,y1), half-width hw across it (pixels) */
static void gauge_bar(GxFrame* f, const VoteBase* B, float x0, float y0, float x1, float y1, float hw0, float hw1,
                      const float rgba[4]) {
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-4f) return;
    float nx = -dy / len, ny = dx / len, bl[2], br[2], tl[2], tr[2];
    gauge_pt(bl, x0 - nx * hw0, y0 - ny * hw0);
    gauge_pt(br, x0 + nx * hw0, y0 + ny * hw0);
    gauge_pt(tl, x1 - nx * hw1, y1 - ny * hw1);
    gauge_pt(tr, x1 + nx * hw1, y1 + ny * hw1);
    gauge_quad(f, B, bl, br, tl, tr, rgba);
}
static int g_solo_me, g_solo_seat;  /* defined below (own-picture view) */
typedef struct { VoteBase plain, warm; float x, y, h; int bare; } GaugeView;  /* bare: a meter with no air in it (the Chaos Emerald's runs on rings) */
#include "gx_turb_prompt.h"  /* the Y button of Turbulence by button */
#include "gx_chaos_bar.h"    /* Running Gear Shadow's Chaos bar */
#include "gx_items.h"
#include "gx_missiles.h"        /* the items' shields and their slot */
#include "gx_gravity_look.h"  /* the picture during a gravity move */
#include "gx_gravity_hud.h"  /* the gravity meter of stages converted from Zero Gravity */
static void charge_gauge_draw(GxFrame* f, unsigned seat, VoteBase plain, VoteBase warm, VoteBase word, int insert,
                              float needle, float lo, float hi);
static void charge_gauge_frame(GxFrame* f) {
    /* the air meters on screen: one per player's view (the first of each: player 1's screen of a two-player online
     * race also carries player 2's plate, unmoved and not shown, after its own; user's picture 2026-12-19) */
    GaugeView views[8];
    VoteBase tubes[8];
    int nv = 0, nt = 0;
    VoteBase word = {-1};
    int cu = -1, ct = -1, si = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0 || c->b != 6 || !vote_tex_size(c, 512, 512)) continue;
        /* online with three or more players the game still draws every player's HUD and the other seats' pieces
         * are left out of this picture: only this screen's own */
        unsigned hud_seat = u->xfr[GX_XR_HUD_SEAT] & 0x0Fu;
        if (hud_seat && g_solo_me >= 0 && hud_seat != (unsigned)g_solo_seat + 1) continue;
        float b[4], u0, v0, u1, v1;
        ov_bbox(f, c, u, &f->xtabs[ct], b);
        vote_uv(f, c, &u0, &v0, &u1, &v1);
        VoteBase me = {(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1};
        /* the air gauge's white fill plate (a plain white part of the sheet; any alpha: the HUD fades in), its
         * warm plate (red to orange: the sheet has no white one, and a tint cannot turn the light blue plate red,
         * PC captures 2026-12-17) and the word "BOOST" */
        int white = u0 > 0.945f && u0 < 0.97f && fabsf(v0 - 0.148f) < 0.003f && u1 - u0 < 0.03f;
        int warmp = u0 > 0.945f && u0 < 0.97f && fabsf(v0 - 0.139f) < 0.003f && u1 - u0 < 0.03f;
        if (white || warmp) {
            float x = 0.5f * (b[0] + b[1]), y = 0.5f * (b[2] + b[3]);
            int k = 0;
            while (k < nv && (fabsf(views[k].x - x) > 0.06f || fabsf(views[k].y - y) > 0.06f)) k++;
            if (k == nv) {
                if (nv == 8) continue;
                views[nv].plain.cmd = views[nv].warm.cmd = -1;
                views[nv].x = x; views[nv].y = y; views[nv].h = 0.0f; views[nv].bare = 0;
                nv++;
            }
            if (white && views[k].plain.cmd < 0) { views[k].plain = me; views[k].h = b[3] - b[2]; }
            if (warmp && views[k].warm.cmd < 0) views[k].warm = me;
        } else if (u0 < 0.01f && fabsf(v0 - 0.875f) < 0.012f && u1 < 0.14f) word = me;
        else if (fabsf(u0 - 0.781f) < 0.004f && fabsf(v0 - 0.586f) < 0.004f && v1 > 0.99f && nt < 8) tubes[nt++] = me;  /* the meter's own body, always there */
    }
    for (int t = 0; t < nt && nv < 8; t++) {  /* a meter without its plate is a player's view too (else the next player's would count as his) */
        const VoteBase* b = &tubes[t];
        int k = 0;
        while (k < nv && (views[k].x < b->b[0] || views[k].x > b->b[1] || views[k].y < b->b[2] || views[k].y > b->b[3])) k++;
        if (k < nv) continue;
        views[nv].plain = *b;
        views[nv].warm.cmd = -1;
        views[nv].x = 0.5f * (b->b[0] + b->b[1]); views[nv].y = b->b[2] + 0.41f * (b->b[3] - b->b[2]);
        views[nv].h = 0.0f; views[nv].bare = 1;
        nv++;
    }
    /* reading order: top to bottom, then left to right = player 1, 2, 3, 4 */
    for (int a = 1; a < nv; a++)
        for (int k = a; k > 0; k--) {
            GaugeView* p = &views[k - 1], *q = &views[k];
            int later = fabsf(p->y - q->y) > 0.1f ? p->y < q->y : p->x > q->x;
            if (!later) break;
            GaugeView t = *p; *p = *q; *q = t;
        }
    int pick[8], np = 0;
    unsigned seat_of[8];
    if (netplay_in_session()) {  /* one player per machine: this one's view (or the only one) */
        unsigned me = shoes_charge_local_seat();
        int k = nv == 1 ? 0 : me < (unsigned)nv ? (int)me : -1;
        if (k >= 0) { pick[np] = k; seat_of[np++] = me; }
    } else  /* one screen: each local player's own view */
        for (int k = 0; k < nv; k++) { pick[np] = k; seat_of[np++] = (unsigned)k; }
    /* drawn right after each view's own plate (which is on screen): "after the last HUD piece" landed, on player 1's
     * screen of a two-player online race, after the frame's copy to the screen, where nothing shows. Latest first,
     * so the earlier positions stay valid. */
    for (int a = 1; a < np; a++)
        for (int k = a; k > 0 && views[pick[k - 1]].plain.cmd < views[pick[k]].plain.cmd; k--) {
            int t = pick[k - 1]; pick[k - 1] = pick[k]; pick[k] = t;
            unsigned w = seat_of[k - 1]; seat_of[k - 1] = seat_of[k]; seat_of[k] = w;
        }
    for (int k = 0; k < np; k++) {
        GaugeView* v = &views[pick[k]];
        float needle, lo, hi;
        if (v->plain.cmd < 0) continue;
        {   /* under the HUD: after the last thing drawn in depth before this view's meter */
            int under = v->plain.cmd, st = -1;
            for (int i = 0; i < v->plain.cmd; i++) {
                if (f->cmds[i].type == GXC_STATE) st = (int)f->cmds[i].a;
                else if (f->cmds[i].type == GXC_DRAW && st >= 0 && f->unis[st].xfr[0x26] == 0) under = i + 1;
            }
            const int in = gravity_look_draw(f, seat_of[k], v->plain, under, nv > 2 ? (v->x < 0.0f ? -0.5f : 0.5f) : 0.0f, nv > 1 ? (v->y > 0.0f ? 0.5f : -0.5f) : 0.0f,
                                             nv > 2 ? 0.5f : 1.0f, nv > 1 ? 0.5f : 1.0f, nv < 2);
            for (int j = 0; in > 0 && j <= 2 * nv; j++) {        /* everything remembered moved */
                VoteBase* b = j == 2 * nv ? &word : j & 1 ? &views[j / 2].warm : &views[j / 2].plain;
                if (b->cmd >= under) b->cmd += in;
                if (b->cmd >= 0 && b->state >= under) b->state += in;
            }
        }
        int meter = !v->bare && shoes_charge_meter(seat_of[k], &needle, &lo, &hi), turb = turb_button_prompt(seat_of[k]);
        const int emz = emerald_prompt(seat_of[k]);
        const float chaos = chaos_bar(seat_of[k]), flash = chaos_flash(seat_of[k]);
        float gfill;
        int gbusy, gready;
        const int grav = gravity_meter(seat_of[k], &gfill, &gbusy, &gready);
        uint32_t item_since = 0;
        const int item = item_held(seat_of[k], &item_since);
        const uint32_t hit = items_hit_since(seat_of[k]);
        const int warn = missile_after(seat_of[k]);
        if (!meter && !turb && !emz && !grav && !item && !warn && hit >= HIT_ALL && chaos < 0.0f) continue;
        /* the view from where its air meter is: one view = the screen, two = halves (top, bottom), more = quarters
         * (the left ones are drawn mirrored, their meter at the left edge) */
        g_gauge_views = nv;
        g_gauge_vx = nv > 2 ? (v->x < 0.0f ? -0.5f : 0.5f) : 0.0f;
        g_gauge_vy = nv > 1 && v->y > 0.0f ? 0.0f : -1.0f;
        g_gauge_s = nv > 2 ? 0.7f : 1.0f;
        int at = v->plain.cmd + 1;
        uint32_t before = f->ncmds;
        g_gauge_bare = v->bare;
        if (meter) charge_gauge_draw(f, seat_of[k], v->plain, v->warm.cmd >= 0 ? v->warm : v->plain, word, at, needle, lo, hi);
        if (chaos >= 0.0f) chaos_bar_draw(f, v->plain, at, chaos, flash, chaos_move(seat_of[k]));
        if (item) item_hud_draw(f, v->plain, at, item, item_since, item_count(seat_of[k]));
        if (warn) item_warn_draw(f, v->plain, at);
        if (hit < HIT_ALL) item_hit_draw(f, v->plain, at, hit);
        if (grav) gravity_hud_draw(f, seat_of[k], v->plain, at, nv > 1 && !netplay_in_session());
        if (emz) turb_prompt_draw(f, v->plain, at, nv > 1 && !netplay_in_session(), 1);
        if (turb) turb_prompt_draw(f, v->plain, at, nv > 1 && !netplay_in_session(), 0);  /* online: one view a machine */
        g_gauge_bare = 0;
        /* the pieces went in at 'at': every command remembered after it moved (several views: a stale index read
         * another command's vertices and crashed a four-player race, PC test 2026-12-19) */
        int added = (int)(f->ncmds - before);
        if (added > 0) {
            VoteBase* all[2 * 8 + 1];
            int na = 0;
            all[na++] = &word;
            for (int j = 0; j < nv; j++) { all[na++] = &views[j].plain; all[na++] = &views[j].warm; }
            for (int j = 0; j < na; j++) {
                if (all[j]->cmd >= at) all[j]->cmd += added;
                if (all[j]->cmd >= 0 && all[j]->state >= at) all[j]->state += added;
            }
        }
    }
    g_gauge_vx = 0.0f;
    g_gauge_vy = -1.0f;
    g_gauge_s = 1.0f;
}
static void charge_gauge_draw(GxFrame* f, unsigned seat, VoteBase plain, VoteBase warm, VoteBase word, int insert,
                              float needle, float lo, float hi) {
    g_gauge_ns = platform_now_ns();
    const VoteBase* rimp = &warm;  /* both characters' rims are red */
    g_mode_nlater = 0;
    const float cx = 320.0f, cy = 436.0f, R = 74.0f, band = 13.0f;
    const float PI = 3.14159265f;
    /* the character's colours (user, 2026-12-17): dial plates, rim and hub, needle. Others: the HUD's cyan. */
    float cband[3] = {0.39f, 0.78f, 0.82f}, crim[3] = {0.39f, 0.78f, 0.82f}, cneedle[3] = {1.0f, 1.0f, 1.0f};
    /* the see-through backing takes the character's best-known colour (user, 2026-12-17): Sonic blue, Shadow red,
     * and one for every other character, ready for their Running gears. The HUD sheet has a light blue and a warm
     * plate to tint: cool colours use the first, warm ones the second. */
    static const float k_primary[17][3] = {
        {0.10f, 0.35f, 1.00f},  /* Sonic */       {1.00f, 0.62f, 0.10f},  /* Tails */
        {0.90f, 0.10f, 0.10f},  /* Knuckles */    {1.00f, 0.40f, 0.65f},  /* Amy */
        {0.10f, 0.75f, 0.25f},  /* Jet */         {0.60f, 0.62f, 0.66f},  /* Storm */
        {0.62f, 0.35f, 0.90f},  /* Wave */        {0.85f, 0.15f, 0.10f},  /* Eggman */
        {1.00f, 0.80f, 0.55f},  /* Cream */       {0.95f, 0.85f, 0.95f},  /* Rouge */
        {0.90f, 0.10f, 0.10f},  /* Shadow */      {1.00f, 0.85f, 0.15f},  /* Super Sonic */
        {0.55f, 0.25f, 0.85f},  /* NiGHTS */      {0.95f, 0.55f, 0.15f},  /* AiAi */
        {1.00f, 0.50f, 0.10f},  /* Ulala */       {0.10f, 0.75f, 0.25f},  /* E-10000G */
        {0.90f, 0.10f, 0.10f},  /* E-10000R */
    };
    float cback[3] = {0.10f, 0.35f, 1.00f};
    int back_warm = 0;
    {
        int shoes_charge_character(unsigned seat);
        int ch = shoes_charge_character(seat);
        if (ch >= 0 && ch < 17) {
            memcpy(cback, k_primary[ch], sizeof cback);
            back_warm = cback[0] >= cback[2];
            if (ch != 0 && ch != GAME_CHAR_SHADOW) {  /* the dial plates and rim in that colour too */
                memcpy(cband, k_primary[ch], sizeof cband);
                memcpy(crim, k_primary[ch], sizeof crim);
            }
        }
        if (ch == 0) {  /* Sonic: blue plates, his shoes' red on the rim, white needle */
            cband[0] = 0.12f; cband[1] = 0.38f; cband[2] = 1.0f;
            crim[0] = 1.0f; crim[1] = 0.55f; crim[2] = 0.55f;
        } else if (ch == GAME_CHAR_SHADOW) {  /* Shadow: charcoal plates, red rim and needle */
            cband[0] = 0.34f; cband[1] = 0.34f; cband[2] = 0.38f;
            crim[0] = 1.0f; crim[1] = 0.45f; crim[2] = 0.45f;
            cneedle[0] = 1.0f; cneedle[1] = 0.45f; cneedle[2] = 0.45f;
        }
    }
    {   /* backing: a dark half disc (fan of plates) and its rim */
        /* a tint of a coloured plate: lift the weak channels a little so the colour reads, keep it see-through */
        const float dark[4] = {0.25f + 0.75f * cback[0], 0.25f + 0.75f * cback[1], 0.25f + 0.75f * cback[2], 0.30f},
                    rim[4] = {crim[0], crim[1], crim[2], 1.0f};
        const VoteBase* backp = back_warm ? &warm : &plain;
        enum { FAN = 16 };
        for (int k = 0; k < FAN; k++) {
            float a0 = PI * (1.0f - (float)k / FAN), a1 = PI * (1.0f - (float)(k + 1) / FAN);
            float am = 0.5f * (a0 + a1), rr = R + 8.0f, hw = rr * tanf(0.5f * (a0 - a1));
            /* user, 2026-12-17 (after trying a flat coloured sheet): back to the dark backing with its rays, and no
             * rim arc or base line */
            {
                const float night[4] = {0.02f, 0.05f, 0.12f, 0.72f};
                gauge_bar(f, &plain, cx, cy, cx + cosf(am) * rr, cy - sinf(am) * rr, 0.0f, hw, night);
            }
            (void)backp; (void)dark; (void)rim; (void)rimp;
            continue;
            gauge_bar(f, rimp, cx + cosf(am) * (rr - 0.5f), cy - sinf(am) * (rr - 0.5f), cx + cosf(am) * (rr + 2.0f),
                      cy - sinf(am) * (rr + 2.0f), hw, hw * (rr + 2.0f) / rr, rim);
        }

    }
    {   /* the dial band: 36 plates, lit up to the needle */
        enum { SEG = 36 };
        for (int k = 0; k < SEG; k++) {
            float t0 = (float)k / SEG, t1 = (float)(k + 1) / SEG, tm = 0.5f * (t0 + t1);
            float am = PI * (1.0f - tm), hw = R * tanf(0.5f * PI / SEG) * 0.82f;
            float col[4] = {cband[0], cband[1], cband[2], 1.0f};
            if (tm >= lo && tm <= hi) { col[0] = 0.30f; col[1] = 1.0f; col[2] = 0.35f; }
            else if (tm > hi) { col[0] = 1.0f; col[1] = 0.5f; col[2] = 0.45f; }  /* the red zone: overcharged, punished at GO */
            float lit = tm <= needle ? 1.0f : tm > hi ? 0.78f : tm >= lo ? 0.6f : 0.42f;  /* the zones always read */
            for (int c = 0; c < 3; c++) col[c] *= lit;
            gauge_bar(f, tm > hi ? &warm : &plain, cx + cosf(am) * (R - band), cy - sinf(am) * (R - band), cx + cosf(am) * R,
                      cy - sinf(am) * R, hw * (R - band) / R, hw, col);
        }
    }
    {   /* needle and hub */
        const float white[4] = {cneedle[0], cneedle[1], cneedle[2], 1}, shade[4] = {0.0f, 0.0f, 0.0f, 0.55f},
                    hub[4] = {crim[0], crim[1], crim[2], 1.0f};
        float a = PI * (1.0f - (needle < 0 ? 0 : needle > 1 ? 1 : needle));
        float ex = cx + cosf(a) * (R - 3.0f), ey = cy - sinf(a) * (R - 3.0f);
        gauge_bar(f, &plain, cx + 1.5f, cy + 1.5f, ex + 1.5f, ey + 1.5f, 3.6f, 1.4f, shade);
        gauge_bar(f, cneedle[1] < 0.5f ? &warm : &plain, cx, cy, ex, ey, 3.0f, 0.9f, white);
        gauge_bar(f, rimp, cx - 7.0f, cy - 3.0f, cx + 7.0f, cy - 3.0f, 6.0f, 6.0f, hub);
    }
    int told = 0;  /* the instruction line is up: it takes the place of the word */
    if (word.cmd >= 0 && 0) {
        const float white[4] = {1, 1, 1, 1};
        float w = 64.0f, h = 18.0f, bl[2], br[2], tl[2], tr[2];
        gauge_pt(bl, cx - w * 0.5f, cy + 6.0f + h); gauge_pt(br, cx + w * 0.5f, cy + 6.0f + h);
        gauge_pt(tl, cx - w * 0.5f, cy + 6.0f);     gauge_pt(tr, cx + w * 0.5f, cy + 6.0f);
        gauge_quad(f, &word, bl, br, tl, tr, white);
    }
    if (word.cmd >= 0) {
        /* what to do, in the game's own menu font (shoes_gear.c menu_dynamic_word: its glyphs, white with a dark
         * edge, at their own size), above the dial. Made once; left out while the font is not in memory. */
        static int text_tex = -1, text_w, tries;
        if (text_tex < 0 && tries < 600) {
            tries++;
            int menu_dynamic_word_scan(uint8_t* out, const char* text, const char* short_text);
            uint8_t* px = calloc(196 * 24, 4);
            if (px && menu_dynamic_word_scan(px, "Hold B for a launch!", "Hold B: launch!")) {
                for (int y = 0; y < 24; y++)
                    for (int x = 0; x < 196; x++)
                        if (px[4 * (196 * y + x) + 3] && x + 1 > text_w) text_w = x + 1;
                text_tex = gx_texture_from_rgba(196, 24, px);
            } else free(px);
        }
        if (text_tex >= 0) {
            const float white[4] = {1, 1, 1, 1};
            /* under the dial; with the boost bar on the screen (one view), which runs there, above the dial */
            const int above = !boost_gauge_off() && g_gauge_s == 1.0f && g_gauge_vx == 0.0f && g_gauge_vy == -1.0f;
            float x0 = cx - 0.5f * (float)text_w, y0 = above ? cy - R - 36.0f : cy + 5.0f, bl[2], br[2], tl[2], tr[2];
            gauge_pt(bl, x0, y0 + 24.0f); gauge_pt(br, x0 + 196.0f, y0 + 24.0f);
            gauge_pt(tl, x0, y0);         gauge_pt(tr, x0 + 196.0f, y0);
            g_gauge_tex = text_tex;
            gauge_quad(f, &word, bl, br, tl, tr, white);
            g_gauge_tex = -1;
            told = 1;
        }
    }
    if (word.cmd >= 0 && !told) {  /* "BOOST", the HUD's own word, under the hub, until the line can be made */
        const float white[4] = {1, 1, 1, 1};
        float w = 64.0f, h = 18.0f, bl[2], br[2], tl[2], tr[2];
        gauge_pt(bl, cx - w * 0.5f, cy + 6.0f + h); gauge_pt(br, cx + w * 0.5f, cy + 6.0f + h);
        gauge_pt(tl, cx - w * 0.5f, cy + 6.0f);     gauge_pt(tr, cx + w * 0.5f, cy + 6.0f);
        gauge_quad(f, &word, bl, br, tl, tr, white);
    }
    unsigned n = g_mode_nlater;
    if (!n) return;
    GxCmd* tail = malloc(sizeof(GxCmd) * (f->ncmds - (uint32_t)insert));
    if (!tail) { g_mode_nlater = 0; return; }
    uint32_t ntail = f->ncmds - (uint32_t)insert;
    memcpy(tail, f->cmds + insert, sizeof(GxCmd) * ntail);
    f->ncmds = (uint32_t)insert;
    mode_emit(f, NULL, n);
    f->cmds = grow(f->cmds, &f->cap_cmds, f->ncmds + ntail, sizeof(GxCmd));
    memcpy(f->cmds + f->ncmds, tail, sizeof(GxCmd) * ntail);
    f->ncmds += ntail;
    free(tail);
}
#include "gx_boost_gauge.h"
#include "gx_excalibur_hud.h"
static void hud_list(GxFrame* f) {
    int cu = -1, ct = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0 || f->unis[cu].xfr[0x26] == 0) continue;
        float b[4], u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        ov_bbox(f, c, &f->unis[cu], &f->xtabs[ct], b);
        vote_uv(f, c, &u0, &v0, &u1, &v1);
        uint32_t w = 0, h = 0;
        const GxTexture* t = c->tex[0] >= 0 ? gx_texture_get(c->tex[0]) : NULL;
        if (t) { w = t->game_w; h = t->game_h; }
        const float* k = f->verts[f->idx[c->a]].col[0];
        rt_log("[hudlist] %llu cmd %u n%u tex %d %ux%u uv %.4f %.4f %.4f %.4f at %.0f %.0f %.0f %.0f col %.2f %.2f %.2f %.2f", (unsigned long long)g_frames + 1, i, c->b, c->tex[0], w, h, u0, v0, u1, v1,
               (b[0] + 1) * 320, (1 - b[3]) * 240, (b[1] + 1) * 320, (1 - b[2]) * 240, k[0], k[1], k[2], k[3]);
    }
}
#include "gx_random_stage.h"
#include "gx_zg_menu.h"
/* 640 x 480 game pixels to clip space */
#define VX(px) ((float)(px) / 320.0f - 1.0f)
#define VY(py) (1.0f - (float)(py) / 240.0f)
static void vote_layout_frame(GxFrame* f) {
    VoteBase thumb = {-1}, plate = {-1}, name = {-1}, icon = {-1};
    unsigned tag = 0;
    int cu = -1, ct = -1, si = -1, insert = -1;
    static uint32_t hidden[512];
    unsigned nhidden = 0;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0) continue;
        const GxUniforms* u = &f->unis[cu];
        if (!(u->xfr[GX_XR_VOTE] & 0x80000000u) || u->xfr[0x26] == 0 || c->b != 6) continue;
        tag = u->xfr[GX_XR_VOTE];
        float b[4], u0, v0, u1, v1;
        ov_bbox(f, c, u, &f->xtabs[ct], b);
        vote_uv(f, c, &u0, &v0, &u1, &v1);
        VoteBase me = {(int)i, si, {b[0], b[1], b[2], b[3]}, u0, v0, u1, v1};
        int hide = 0;
        if (b[3] > 0.74f || b[2] < -0.56f) continue;  /* the title band and the help line stay */
        if (!gx_texture_get(c->tex[0]) && b[2] > 0.19f && b[3] < 0.71f) hide = 1;   /* the row frame's plain strokes */
        else if (vote_tex_size(c, 256, 256) && vote_near(u0, 0.594f) && vote_near(v0, 0.004f) && b[2] > 0.08f) hide = 1;  /* row marks */
        else if (vote_tex_size(c, 256, 256) && b[2] > 0.19f && b[3] < 0.71f) {          /* the row: pictures, frame, arrows */
            hide = 1;
            if (b[2] > 0.26f && b[3] < 0.64f && vote_near(u1 - u0, 0.328f) && thumb.cmd < 0) thumb = me;
        } else if (vote_tex_size(c, 512, 256)) {
            if (vote_near(u0, 0.326f) && vote_near(v0, 0.484f)) { hide = 1; if (plate.cmd < 0) plate = me; }       /* header plate */
            else if (vote_near(u0, 0.795f) && vote_near(v0, 0.0f)) { hide = 1; if (icon.cmd < 0) icon = me; }    /* its marker */
            else if (vote_near(u0, 0.625f) && b[2] > 0.0f) { hide = 1; if (name.cmd < 0) name = me; }            /* header name */
        }
        if (!hide && b[0] > 0.27f && b[2] > -0.33f && b[3] < 0.18f) hide = 1;        /* Rule Settings, Best Lap */
        if (!hide && b[0] >= -1.0f && b[1] <= 0.30f && b[2] >= -0.54f && b[3] <= 0.01f) hide = 1;  /* the drop-down */
        /* every other Track Select piece (the drop-down while it slides in, its preview picture, plates and names):
         * only the moving backdrop (512x512) and full-width bands stay */
        if (!hide && (vote_tex_size(c, 512, 256) || vote_tex_size(c, 256, 128) || vote_tex_size(c, 256, 256))) hide = 1;
        if (!hide && !gx_texture_get(c->tex[0]) && b[1] - b[0] < 1.9f) hide = 1;
        if (hide) { if (nhidden < 512) hidden[nhidden++] = i; insert = (int)i + 1; }
    }
    if (!tag || thumb.cmd < 0 || plate.cmd < 0 || name.cmd < 0 || insert < 0) {
        for (unsigned i = 0; i < nhidden; i++) f->cmds[hidden[i]].b = 0;
        return;
    }
    OnlineVote v;
    online_read_vote(tag & 7, &v);
    static int tag_tex[8];
    g_mode_nlater = 0;
    const float dim[4] = {0.55f, 0.55f, 0.6f, 1.0f}, lit[4] = {1, 1, 1, 1};
    static const uint8_t seat_rgb[8][3] = {{44,117,255}, {250,223,42}, {255,61,47}, {44,189,87},
                                            {0,0,0}, {145,53,225}, {192,200,212}, {255,113,0}};
    unsigned order[128], n = 0;
    for (int k = 0; k < 8; k++) {
        int col = k % 4, row = k / 4;
        float x0 = 45.0f + 140.0f * (float)col, y0 = 78.0f + 146.0f * (float)row;
        /* the picture, centred on the card */
        float pu = 0.328f * (float)(k % 3), pv = 0.328f * (float)(k / 3);
        vote_copy(f, &thumb, VX(x0 + 23), VX(x0 + 107), VY(y0 + 84), VY(y0), pu, pv, pu + 0.328f, pv + 0.328f, -1, lit);
        for (int lower = 0; lower < 2; lower++) {
            int stage = k + 1 + 8 * lower;
            int on = stage == (v.result && v.highlight ? v.highlight : v.cursor);
            float py = y0 + 90.0f + 25.0f * (float)lower;
            vote_copy(f, &plate, VX(x0), VX(x0 + 130), VY(py + 23), VY(py), 0.004f, 0.484f, 0.316f, 0.602f, -1, on ? lit : dim);
                float nu = lower ? 0.312f : 0.0f, nv = 0.094f * (float)k;  /* u 0-0.312 the course, 0.312-0.625 its pair */
            vote_copy(f, &name, VX(x0 + 6), VX(x0 + 126), VY(py + 20), VY(py + 2), nu, nv, nu + 0.312f, nv + 0.094f, -1, on ? lit : dim);
            if (on && icon.cmd >= 0)
                vote_copy(f, &icon, VX(x0 - 9), VX(x0 - 1), VY(py + 15), VY(py + 7), icon.u0, icon.v0, icon.u1, icon.v1, -1, lit);
            /* the tags of the players who picked it, on the picture's top (course) or bottom (pair) half */
            int seats[8], ns = 0;
            for (int p = 0; p < v.players && p < 8; p++) if (v.votes[p] == stage) seats[ns++] = p;
            for (int t = 0; t < ns; t++) {
                int rows = ns > 4 ? (ns + 1) / 2 : 2, cols = 2;
                float tw = 40.0f, th = 40.0f / (float)rows;
                float tx = x0 + 25.0f + 41.0f * (float)(t % cols), ty = y0 + 1.0f + 42.0f * (float)lower + th * (float)(t / cols);
                int p = seats[t];
                float rgba[4] = {seat_rgb[p][0] / 255.0f, seat_rgb[p][1] / 255.0f, seat_rgb[p][2] / 255.0f, 0.88f};
                if (p == 4) rgba[0] = rgba[1] = rgba[2] = 0.12f;  /* black: keep the plate's shading visible */
                vote_copy(f, &plate, VX(tx), VX(tx + tw), VY(ty + th - 1), VY(ty), 0.004f, 0.484f, 0.316f, 0.602f, -1, rgba);
                if (!tag_tex[p]) {
                    uint8_t* px = calloc(196 * 24, 4);
                    char label[4] = {(char)('1' + p), 'P', 0};
                    int menu_dynamic_word(uint8_t * out, const char* text);
                    /* the picture belongs to the texture from here: freeing it too made a tag read another
                     * player's number, whatever was written into that memory next (seen 2026-12-18) */
                    if (px && menu_dynamic_word(px, label)) tag_tex[p] = gx_texture_from_rgba(196, 24, px) + 1;
                    else free(px);
                }
                if (tag_tex[p])
                    vote_copy(f, &name, VX(tx + 3), VX(tx + 3 + 196.0f * (th - 4) / 24.0f), VY(ty + th - 2), VY(ty + 2),
                              0, 0, 1, 1, tag_tex[p] - 1, lit);
            }
        }
    }
    if (!v.result && v.seconds && v.seconds <= 99) {
        /* The time left to vote (user, 2026-12-18: none was shown; a thin bar alone was not seen either): the
         * seconds as a number on a plate at the top right, beside the title band, and the bar above the grid.
         * Red for the last five seconds. */
        static int time_tex[100];
        unsigned sec = v.seconds;
        if (!time_tex[sec]) {
            uint8_t* px = calloc(196 * 24, 4);
            char label[8];
            snprintf(label, sizeof label, "%u", sec);
            int menu_dynamic_word(uint8_t * out, const char* text);
            if (px && menu_dynamic_word(px, label)) time_tex[sec] = gx_texture_from_rgba(196, 24, px) + 1;  /* the texture keeps px */
            else free(px);
        }
        const float calm[4] = {0.35f, 0.85f, 1.0f, 0.95f}, urgent[4] = {1.0f, 0.35f, 0.25f, 1.0f}, back[4] = {0.10f, 0.14f, 0.22f, 0.85f};
        const float* col = sec <= 5 ? urgent : calm;
        float full = 550.0f, w = full * (float)(sec > 15 ? 15 : sec) / 15.0f;
        vote_copy(f, &plate, VX(45), VX(45 + full), VY(79), VY(70), 0.02f, 0.50f, 0.30f, 0.58f, -1, back);
        vote_copy(f, &plate, VX(45), VX(45 + w), VY(79), VY(70), 0.02f, 0.50f, 0.30f, 0.58f, -1, col);
        vote_copy(f, &plate, VX(566), VX(632), VY(58), VY(20), 0.004f, 0.484f, 0.316f, 0.602f, -1, sec <= 5 ? urgent : lit);
        if (time_tex[sec])  /* 196 x 24 word picture, the digits at its left: drawn large */
            vote_copy(f, &name, VX(580), VX(580 + 196.0f * 32.0f / 24.0f), VY(55), VY(23), 0, 0, 1, 1, time_tex[sec] - 1, lit);
    }
    for (unsigned i = 0; i < nhidden; i++) f->cmds[hidden[i]].b = 0;  /* after the copies were taken */
    n = g_mode_nlater;
    for (unsigned i = 0; i < n; i++) order[i] = i;
    /* insert the copies right after the last hidden piece, so later full-screen draws (fades) stay on top */
    GxCmd* tail = malloc(sizeof(GxCmd) * (f->ncmds - (uint32_t)insert));
    if (!tail) { g_mode_nlater = 0; return; }
    uint32_t ntail = f->ncmds - (uint32_t)insert;
    memcpy(tail, f->cmds + insert, sizeof(GxCmd) * ntail);
    /* the state current at the insertion point, restored after the copies */
    f->ncmds = (uint32_t)insert;
    mode_emit(f, order, n);
    f->cmds = grow(f->cmds, &f->cap_cmds, f->ncmds + ntail, sizeof(GxCmd));
    memcpy(f->cmds + f->ncmds, tail, sizeof(GxCmd) * ntail);
    f->ncmds += ntail;
    free(tail);
}
/* Local split-screen HUD. The perspective viewports establish ownership; the HUD itself is drawn
 * later in one full-screen ortho pass. Work on the completed frame so neither letter runs nor bands
 * can join players. Projection copies translate whole groups; the existing shader preserves size.
 * No guest memory, perspective registers, scissors, copies or online own-view state are changed. */
#include "gx_cpu_menu.h"
#include "gx_party_menu.h"
typedef struct { float cx, cy, hx, hy; } HudView;
typedef struct {
    uint32_t cmd, uni, group, layer;
    float b[4], move, move_y, scale;
    HudView source;
    int owner, tex, cover, textured;
} HudDraw;

static HudView hud_viewport(const GxUniforms* u) {
    float xs = fabsf(fbits(u->xfr[0x1A])), ys = fabsf(fbits(u->xfr[0x1B]));
    float x = fbits(u->xfr[0x1D]) - (float)((u->bp[0x59] & 0x3FF) * 2);
    float y = fbits(u->xfr[0x1E]) - (float)(((u->bp[0x59] >> 10) & 0x3FF) * 2);
    return (HudView){x / 320.0f - 1.0f, 1.0f - y / 240.0f, xs / 320.0f, ys / 240.0f};
}
static int hud_near(float a, float b) { return fabsf(a - b) < 0.005f; }
static int hud_view_id(HudView v, int quad) {
    if (!hud_near(v.hy, 0.5f) || !hud_near(v.hx, quad ? 0.5f : 1.0f) ||
        !hud_near(fabsf(v.cy), 0.5f) || !hud_near(quad ? fabsf(v.cx) : v.cx, quad ? 0.5f : 0.0f)) return -1;
    return (v.cy < 0.0f ? (quad ? 2 : 1) : 0) + (quad && v.cx > 0.0f);
}
/* One-picture view (3-4P online): the game still draws every player's split view. Draws that solo_camera_frame
 * would hide anyway (another quarter's view, another seat's HUD) are left out here, before their vertices are
 * decoded: in a 4P room that was ~80,000 vertices a frame and the Switch 2's GP thread at 21.8 ms, so every
 * device waited for it (worst at the start line, every racer in every view; family play 2026-12-01). Uses the
 * previous frame's decision (made at the frame end); the quarter detection still sees the skipped views. */
static int g_solo_me = -1, g_solo_seat;
static unsigned long long g_solo_skipped;
static int solo_skip_draw(void) {
    if (g_solo_me < 0) return 0;
    const uint32_t* xr = g_gx.xf_reg;
    unsigned hud = xr[GX_XR_HUD_SEAT] & 0x0F;
    int hide;
    if (hud) hide = hud != (unsigned)g_solo_seat + 1;
    else {
        float xs, ys, xo, yo;
        memcpy(&xs, &xr[0x1A], 4); memcpy(&ys, &xr[0x1B], 4); memcpy(&xo, &xr[0x1D], 4); memcpy(&yo, &xr[0x1E], 4);
        float x = xo - (float)((g_gx.bp[0x59] & 0x3FF) * 2), y = yo - (float)(((g_gx.bp[0x59] >> 10) & 0x3FF) * 2);
        HudView v = {x / 320.0f - 1.0f, 1.0f - y / 240.0f, fabsf(xs) / 320.0f, fabsf(ys) / 240.0f};
        int q = hud_view_id(v, 1);
        hide = q >= 0 && q != g_solo_me;
    }
    if (!hide) return 0;
    note_split_view();
    g_solo_skipped++;
    return 1;
}
static HudView hud_player_view(int owner, int quad) {
    return (HudView){quad ? (owner & 1 ? 0.5f : -0.5f) : 0.0f,
                     owner >= (quad ? 2 : 1) ? -0.5f : 0.5f, quad ? 0.5f : 1.0f, 0.5f};
}
static int hud_contains(const float a[4], const float b[4], float eps) {
    return b[0] >= a[0] - eps && b[1] <= a[1] + eps && b[2] >= a[2] - eps && b[3] <= a[3] + eps;
}
static int hud_owner(const float b[4], unsigned mask, int quad) {
    for (int j = 0; j < (quad ? 4 : 2); j++) {
        if (!(mask & (1u << j))) continue;
        HudView v = hud_player_view(j, quad);
        float rect[4] = {v.cx - v.hx, v.cx + v.hx, v.cy - v.hy, v.cy + v.hy};
        if (hud_contains(rect, b, 0.002f)) return j;
    }
    return -1;
}
static int hud_cover(const float b[4], int quad) {
    for (int j = 0; j < (quad ? 4 : 2); j++) {
        HudView v = hud_player_view(j, quad);
        if (b[0] <= v.cx - v.hx + 0.015f && b[1] >= v.cx + v.hx - 0.015f &&
            b[2] <= v.cy - v.hy + 0.015f && b[3] >= v.cy + v.hy - 0.015f &&
            fabsf(0.5f * (b[0] + b[1]) - v.cx) < 0.04f &&
            fabsf(0.5f * (b[2] + b[3]) - v.cy) < 0.04f) return 1;
    }
    return 0;
}
static float hud_group_anchor(float lo, float hi, float height, HudView v) {
    /* A group centred in its own view stays centred, including player-specific notifications.
     * The complete compact HUD has unequal edge margins even when its individual digits cross
     * the old global dead zone. This tolerance is relative to the view, never a resolution offset. */
    float mid = (0.5f * (lo + hi) - v.cx) / v.hx;
    float dead = height > v.hy ? 0.15f : 0.5f;
    return v.cx + (mid < -dead ? -v.hx : mid > dead ? v.hx : 0.0f);
}
static uint32_t hud_root(HudDraw* d, uint32_t i) {
    while (d[i].group != i) { d[i].group = d[d[i].group].group; i = d[i].group; }
    return i;
}
static int hud_join(const float a[4], const float b[4], int quad) {
    float xo = fminf(a[1], b[1]) - fmaxf(a[0], b[0]);
    float yo = fminf(a[3], b[3]) - fmaxf(a[2], b[2]);
    float ha = a[3] - a[2], hb = b[3] - b[2];
    if (xo >= 0 && yo >= 0) return 1;
    /* Original HUD artwork has small gaps between its backing, gauge and lap digits. These are
     * tolerances in source clip space, independent of output resolution/aspect. A short text line
     * beside a tall gauge is a separate group unless their pictures actually overlap. */
    if (xo >= 0.25f * fminf(a[1] - a[0], b[1] - b[0]) && yo >= -0.05f) return 1;
    return xo >= -0.04f && yo >= 0.35f * fminf(ha, hb) &&
           /* The halves boost backing is shallow and has a small gap from its ring panel.
            * Join that complete panel even when their heights differ; retain quarter tolerances. */
           (xo >= (quad ? -0.006f : -0.0125f) || fminf(ha, hb) >= 0.5f * fmaxf(ha, hb));
}
/* The clock and minimap cross quadrant boundaries in the original split-screen layout. Move
 * those shared draws into the local view before presenting its quadrant. */
static void quad_shared_hud(HudDraw* draws, uint32_t n, int me, float wide_k) {
    HudView view = hud_player_view(me, 1);
    const float* map = NULL;
    for (uint32_t i = 0; i < n; i++) {
        const HudDraw* d = &draws[i];
        const float* b = d->b;
        if (!d->textured || d->cover || d->owner >= 0 || !hud_near(d->source.hx, 1.0f)) continue;
        if (b[0] > -0.28f && b[0] < 0.0f && b[1] > 0.0f && b[1] < 0.28f &&
            b[2] < -0.24f && b[3] > 0.24f && b[3] - b[2] < 1.55f &&
            (!map || b[3] - b[2] > map[3] - map[2])) map = b;
    }
    for (uint32_t i = 0; i < n; i++) {
        HudDraw* d = &draws[i];
        const float* b = d->b;
        if (!d->textured || d->cover || !hud_near(d->source.hx, 1.0f) || !hud_near(d->source.hy, 1.0f)) continue;
        int minimap = map && hud_contains(map, b, 0.045f);
        int clock = d->owner < 0 && b[0] >= -0.40f && b[1] <= 0.40f && b[2] > 0.62f && b[3] <= 1.0f;
        if (!minimap && !clock) continue;
        d->owner = -1;
        if (minimap) {
            /* The compact split HUD can still occupy the top-right corner. Fit below it. */
            d->scale = fminf(0.5f, 0.24f / (map[3] - map[2]));
            d->move = wide_k * (view.cx + 0.39f) - 0.5f * d->scale * (map[0] + map[1]);
            d->move_y = view.cy + 0.13f - 0.5f * d->scale * (map[2] + map[3]);
        } else {
            d->scale = 0.5f;
            d->move = wide_k * view.cx;
            d->move_y = view.cy;
        }
    }
}
static void pe_models_frame(GxFrame* f) {
    if (!g_pe_models || !g_npe || !(f->wide_k > 1.0f)) return;
    /* one model per panel: left/right of the middle, top/bottom row (3 or 4 players); its middle is the
     * vertex-weighted average of its draws */
    double sx[4] = {0}, s43[4] = {0}, sn[4] = {0};
    for (uint32_t i = 0; i < g_npe; i++) {
        unsigned g = g_pe[i].panel;
        sx[g] += (double)g_pe[i].x * g_pe[i].n;
        s43[g] += (double)g_pe[i].x43 * g_pe[i].n;
        sn[g] += g_pe[i].n;
    }
    /* gx.vert multiplies the entire perspective clip coordinate, including
     * our P1 shift, by the room-to-screen ratio. Compute the target before
     * that multiplication so the model and the centered card line up. */
    float projection_k = f->wide_k * fmaxf(1.0f, fbits(g_gx.xf_reg[GX_XR_ASPECT]));
    float move[4];
    for (int g = 0; g < 4; g++) {
        float c = sn[g] > 0 ? (float)(sx[g] / sn[g]) : 0.0f, c43 = sn[g] > 0 ? (float)(s43[g] / sn[g]) : 0.0f;
        move[g] = c43 / projection_k - c;
    }
    GxCmd* out = malloc(sizeof *out * ((size_t)f->ncmds + 2 * (size_t)g_npe + 1));
    if (!out) return;
    struct { uint32_t src; int g; uint32_t dst; } cache[16];
    unsigned nc = 0;
    uint32_t no = 0, di = 0;
    int cu = -1, ct = -1, emitted = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd c = f->cmds[i];
        if (c.type == GXC_STATE) { cu = (int)c.a; ct = (int)c.b; emitted = cu; out[no++] = c; continue; }
        if (c.type != GXC_DRAW) { out[no++] = c; continue; }
        int want = cu;
        while (di < g_npe && g_pe[di].cmd < i) di++;
        if (di < g_npe && g_pe[di].cmd == i && cu >= 0) {
            int g = (int)g_pe[di].panel;
            unsigned j = 0;
            while (j < nc && !(cache[j].src == (uint32_t)cu && cache[j].g == g)) j++;
            if (j < nc) want = (int)cache[j].dst;
            else {
                GxUniforms u = f->unis[cu];
                /* perspective: x / w = -P0 x / z - P1, so the picture moves by minus P1's change (mirrored: plus) */
                float sign = fbits(u.xfr[0x1A]) < 0 ? -1.0f : 1.0f;
                u.xfr[0x21] = ubits(fbits(u.xfr[0x21]) - sign * move[g]);
                want = (int)f->nunis;
                f->unis = grow(f->unis, &f->cap_unis, f->nunis + 1, sizeof *f->unis);
                f->unis[f->nunis++] = u;
                if (nc < 16) { cache[nc].src = (uint32_t)cu; cache[nc].g = g; cache[nc++].dst = (uint32_t)want; }
            }
        }
        if (want != emitted && want >= 0 && ct >= 0) {
            GxCmd state = {.type = GXC_STATE, .a = (uint32_t)want, .b = (uint32_t)ct};
            out[no++] = state; emitted = want;
        }
        out[no++] = c;
    }
    f->cmds = grow(f->cmds, &f->cap_cmds, no, sizeof *f->cmds);
    memcpy(f->cmds, out, no * sizeof *out);
    f->ncmds = no;
    free(out);
}
static void local_hud_frame(GxFrame* f, int own_quad) {
    if (!(f->wide_k > 1.0f) && own_quad < 0) return;
    uint32_t mode = GAME_MODE();
    if ((mode != GAME_TOP_MODE_RACE && mode != GAME_TOP_MODE_MULTIPLAYER) ||
        (own_quad < 0 && race_phase_finished())) return;
    /* Respect original 4:3, menus/results, and the online picture-aspect policy. */
    if (g_settings.screen != SCREEN_FIT && g_settings.screen != SCREEN_WIDE && !settings_wide_k_fixed()) return;
    unsigned halves = 0, quarters = 0;
    for (uint32_t i = 0; i < f->nunis; i++) {
        const GxUniforms* u = &f->unis[i];
        if (u->xfr[0x26]) continue;
        int h = hud_view_id(hud_viewport(u), 0), q = hud_view_id(hud_viewport(u), 1);
        if (h >= 0) halves |= 1u << h;
        if (q >= 0) quarters |= 1u << q;
    }
    int quad = quarters == 7 || quarters == 15;
    unsigned mask = quad ? quarters : halves;
    if ((!quad && halves != 3) || (own_quad >= 0 && !quad)) return;
    HudDraw* draws = NULL;
    uint32_t n = 0, cap = 0;
    int cu = -1, ct = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0 || !f->unis[cu].xfr[0x26]) continue;
        const GxUniforms* u = &f->unis[cu];
        if (!(u->xfr[GX_XR_WIDE_FLAGS] & GX_WIDE_HUD_43)) continue;
        HudView vp = hud_viewport(u);
        int full = hud_near(vp.cx, 0) && hud_near(vp.cy, 0) && hud_near(vp.hx, 1) && hud_near(vp.hy, 1);
        if (!full && hud_view_id(vp, quad) < 0) continue;
        draws = grow(draws, &cap, n + 1, sizeof *draws);
        HudDraw* d = &draws[n++];
        *d = (HudDraw){.cmd = i, .uni = (uint32_t)cu, .group = n - 1, .source = vp, .tex = c->tex[0]};
        d->textured = c->prim == GXP_TRIANGLES && (u->xfr[0x3F] & 15) != 0;
        ov_bbox(f, c, u, &f->xtabs[ct], d->b);
        d->b[0] = vp.cx + vp.hx * d->b[0]; d->b[1] = vp.cx + vp.hx * d->b[1];
        d->b[2] = vp.cy + vp.hy * d->b[2]; d->b[3] = vp.cy + vp.hy * d->b[3];
        d->cover = hud_cover(d->b, quad);
        d->owner = d->cover ? -1 : hud_owner(d->b, mask, quad);
    }
    /* In halves the shared clock fits entirely inside P1, so containment alone gives it the wrong
     * owner. Seed its centred, shallow upper backing as shared before reserving its digit run.
     * Use original clip bounds, independent of output aspect; quarter layouts already straddle it.
     * Neighbouring P1 art overlaps this backing, but extends outside its horizontal bounds. */
    if (!quad) for (uint32_t i = 0; i < n; i++) {
        HudDraw* d = &draws[i];
        float height = d->b[3] - d->b[2];
        if (d->owner == 0 && !d->cover && hud_near(d->source.hy, 1.0f) &&
            fabsf(d->b[0] + d->b[1]) < 0.03f && d->b[0] < -0.2f && d->b[1] > 0.2f &&
            d->b[2] > 0.7f && d->b[3] < 0.95f && height > 0 && height < 0.12f)
            d->owner = -1;
    }
    /* Map/fade draws straddle splits. Reserve the whole map, including marker draws, and the global
     * timer's line below its centred backing. Only horizontally contained neighbours join a shared
     * line: the timer backing overlaps the edge of the adjacent player's boost label. */
    for (uint32_t i = 0; i < n; i++) {
        HudDraw* seed = &draws[i];
        if (seed->owner >= 0 || seed->cover || seed->b[1] - seed->b[0] >= 1.5f ||
            seed->b[3] - seed->b[2] >= 1.8f) continue;
        float b[4]; memcpy(b, seed->b, sizeof b);
        for (int grew = 1; grew;) {
            grew = 0;
            for (uint32_t j = 0; j < n; j++) {
                HudDraw* d = &draws[j];
                if (d->cover || d->b[0] < b[0] - 0.002f || d->b[1] > b[1] + 0.002f ||
                    d->b[2] > b[3] + 0.006f || d->b[3] < b[2] - 0.006f) continue;
                d->owner = -1;
                if (d->b[2] < b[2]) b[2] = d->b[2], grew = 1;
                if (d->b[3] > b[3]) b[3] = d->b[3], grew = 1;
            }
        }
    }
    if (own_quad >= 0) quad_shared_hud(draws, n, own_quad, f->wide_k);
    /* Notifications after the shared map may overlap a gauge and reuse its atlas. Shared/global
     * layers separate their components from the earlier HUD; late gauge pieces before the map still join.
     * Compact messages retain the inner half of their view about its centre, rather than snapping a
     * slightly offset text run to an edge. Tall HUD columns use their complete group's edge margins. */
    uint32_t layer = 0;
    int owned = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (draws[i].owner < 0) { if (owned) layer++; owned = 0; }
        else { draws[i].layer = layer; owned = 1; }
    }
    for (uint32_t i = 0; i < n; i++) {
        if (draws[i].owner < 0) continue;
        for (uint32_t j = 0; j < i; j++)
            if (draws[i].owner == draws[j].owner && draws[i].layer == draws[j].layer &&
                draws[i].tex == draws[j].tex && hud_join(draws[i].b, draws[j].b, quad))
                draws[hud_root(draws, i)].group = hud_root(draws, j);
    }
    for (uint32_t i = 0; i < n; i++) {
        if (draws[i].owner < 0) continue;
        uint32_t root = hud_root(draws, i);
        float lo = draws[i].b[0], hi = draws[i].b[1], ylo = draws[i].b[2], yhi = draws[i].b[3];
        for (uint32_t j = 0; j < n; j++)
            if (draws[j].owner >= 0 && hud_root(draws, j) == root) {
                lo = fminf(lo, draws[j].b[0]); hi = fmaxf(hi, draws[j].b[1]);
                ylo = fminf(ylo, draws[j].b[2]); yhi = fmaxf(yhi, draws[j].b[3]);
            }
        float anchor = hud_group_anchor(lo, hi, yhi - ylo, hud_player_view(draws[i].owner, quad));
        draws[i].move = (f->wide_k - 1.0f) * (anchor - draws[i].source.cx) / draws[i].source.hx;
    }
    const char* at = getenv("SR_LOCALHUDLOG");
    int log = at && g_frames + 1 == (unsigned)atoi(at);
    if (log) rt_log("[localhud] layout %s active %X draws %u wide %.4f", quad ? "quarters" : "halves", mask, n, f->wide_k);
    /* Insert projection-only state copies, cached by source and translation. Keep every copy/present
     * command in place; vertices, texture matrices, depth and scissor retain their original meanings. */
    GxCmd* out = malloc(sizeof *out * ((size_t)f->ncmds + 2 * (size_t)n + 1));
    if (!out) { free(draws); return; }
    struct { uint32_t src, dst; float move, move_y, scale; } cache[64];
    unsigned nc = 0;
    uint32_t no = 0, di = 0;
    cu = ct = -1;
    int emitted = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd c = f->cmds[i];
        if (c.type == GXC_STATE) { cu = (int)c.a; ct = (int)c.b; emitted = cu; out[no++] = c; continue; }
        if (c.type != GXC_DRAW) { out[no++] = c; continue; }
        int want = cu;
        if (di < n && draws[di].cmd == i) {
            HudDraw* d = &draws[di++];
            if (log) rt_log("[localhud] cmd %u owner %d tex %d x %.4f %.4f y %.4f %.4f move %.4f cover %d",
                i, d->owner, d->tex, d->b[0], d->b[1], d->b[2], d->b[3], d->move, d->cover);
            if (d->owner >= 0 || d->cover) {
                for (uint32_t j = 0; j < c.b; j++)
                    f->verts[f->idx[c.a + j]].nrm[3] = d->cover ? GX_ANCHOR_STRETCH : GX_ANCHOR_MIDDLE;
            } else if (d->b[1] - d->b[0] < 1.5f && d->b[3] - d->b[2] < 1.8f) {
                for (uint32_t j = 0; j < c.b; j++) f->verts[f->idx[c.a + j]].nrm[3] = GX_ANCHOR_MIDDLE;
            }
            if (d->move != 0.0f || d->scale != 0.0f) {
                unsigned j = 0;
                while (j < nc && !(cache[j].src == d->uni && cache[j].move == d->move &&
                                   cache[j].move_y == d->move_y && cache[j].scale == d->scale)) j++;
                if (j < nc) want = (int)cache[j].dst;
                else {
                    GxUniforms u = f->unis[d->uni];
                    float sign = fbits(u.xfr[0x1A]) < 0 ? -1.0f : 1.0f;
                    float scale = d->scale != 0.0f ? d->scale : 1.0f;
                    u.xfr[0x20] = ubits(scale * fbits(u.xfr[0x20]));
                    u.xfr[0x21] = ubits(scale * fbits(u.xfr[0x21]) + sign * d->move);
                    u.xfr[0x22] = ubits(scale * fbits(u.xfr[0x22]));
                    u.xfr[0x23] = ubits(scale * fbits(u.xfr[0x23]) + d->move_y);
                    want = (int)f->nunis;
                    f->unis = grow(f->unis, &f->cap_unis, f->nunis + 1, sizeof *f->unis);
                    f->unis[f->nunis++] = u;
                    if (nc < 64) {
                        cache[nc].src = d->uni; cache[nc].dst = (uint32_t)want;
                        cache[nc].move = d->move; cache[nc].move_y = d->move_y; cache[nc++].scale = d->scale;
                    }
                }
            }
        }
        if (want != emitted && want >= 0 && ct >= 0) {
            GxCmd state = {.type = GXC_STATE, .a = (uint32_t)want, .b = (uint32_t)ct};
            out[no++] = state; emitted = want;
        }
        out[no++] = c;
    }
    f->cmds = grow(f->cmds, &f->cap_cmds, no, sizeof *f->cmds);
    memcpy(f->cmds, out, no * sizeof *out); f->ncmds = no;
    free(out); free(draws);
}

/* The scheduler supplies a full-frame solo HUD. Expand the local camera before
 * composition so the HUD keeps its original projection and viewport. */
int gx_texture_is_racer_tag(int id);
static unsigned long long g_solo_dropped;  /* draws of other players' views left out (solo_camera_frame) */
static unsigned long long g_solo_hud_kept, g_solo_hud_seen;  /* draws carrying a HUD seat tag: kept / all */
/* me: this machine's view (the game lays views out by racer); seat: its controller port, which tags its HUD */
/* SR_HUDTASK=1: count the untagged whole-screen draws per guest task (gx_fifo.c marks XF 0x1078) and log the
 * busiest every 600 frames; SR_HIDE_TASK=<hex>[,<hex>...] leaves those tasks' draws out (returns 1) */
extern int g_hudtask_debug;  /* gx_fifo.c */
static int hudtask_debug(uint32_t task) {
    static int on = -1;
    static uint32_t hide[8];
    static int nhide;
    static uint32_t tasks[64], counts[64], frames;
    static int nt;
    if (on < 0) {
        on = getenv("SR_HUDTASK") && atoi(getenv("SR_HUDTASK")) > 0;
        const char* h = getenv("SR_HIDE_TASK");
        while (h && *h && nhide < 8) {
            hide[nhide++] = (uint32_t)strtoul(h, (char**)&h, 16);
            if (*h == ',') h++; else break;
        }
    }
    if (!on) return 0;
    if (task == 0xFFFFFFFFu) {  /* end of a frame */
        if (++frames % 600) return 0;
        for (int i = 0; i < nt; i++) rt_log("[hudtask] untagged whole-screen draws, task fn %08X: %u", tasks[i], counts[i]);
        nt = 0;
        return 0;
    }
    int i = 0;
    while (i < nt && tasks[i] != task) i++;
    if (i == nt && nt < 64) { tasks[nt] = task; counts[nt++] = 0; }
    if (i < nt) counts[i]++;
    for (int k = 0; k < nhide; k++) if (hide[k] == task) return 1;
    return 0;
}

/* a racer tag at twice its distance from the screen's middle, same size: its vertices move by its centre (clip
 * space), through the 2D position matrix (scale and offset only, else 0 = leave it out) */
static int tag_spread(GxFrame* f, const GxCmd* c, const GxUniforms* u, const GxXTab* t) {
    float P0 = fbits(u->xfr[0x20]), P2 = fbits(u->xfr[0x22]);
    uint32_t seen[16], ns = 0;
    float lo = 1e30f, hi = -1e30f, ylo = 1e30f, yhi = -1e30f, sx = 0, sy = 0;
    for (uint32_t i = 0; i < c->b; i++) {
        uint32_t vi = f->idx[c->a + i], k = 0;
        while (k < ns && seen[k] != vi) k++;
        if (k < ns) continue;
        if (ns == 16) return 0;
        seen[ns++] = vi;
        const GxVertex* v = &f->verts[vi];
        uint32_t pm = ((uint32_t)v->pos[3] * 4) & 0xFFC;
        float r[8];
        for (uint32_t q = 0; q < 8; q++) {
            uint32_t w = pm + q;
            r[q] = w / GX_XFM_CHUNK < GX_XFM_CHUNKS ? fbits(f->xchunks[(size_t)t->xtab[w / GX_XFM_CHUNK] * GX_XFM_CHUNK + w % GX_XFM_CHUNK]) : 0.0f;
        }
        if (fabsf(r[1]) > 1e-4f * fabsf(r[0]) || fabsf(r[4]) > 1e-4f * fabsf(r[5]) || fabsf(r[0]) < 1e-6f || fabsf(r[5]) < 1e-6f) return 0;
        if (ns == 1) { sx = P0 * r[0]; sy = P2 * r[5]; }
        float x = P0 * (r[0] * v->pos[0] + r[1] * v->pos[1] + r[2] * v->pos[2] + r[3]) + fbits(u->xfr[0x21]);
        float y = P2 * (r[4] * v->pos[0] + r[5] * v->pos[1] + r[6] * v->pos[2] + r[7]) + fbits(u->xfr[0x23]);
        if (x < lo) lo = x;
        if (x > hi) hi = x;
        if (y < ylo) ylo = y;
        if (y > yhi) yhi = y;
    }
    if (!ns || fabsf(sx) < 1e-9f || fabsf(sy) < 1e-9f) return 0;
    /* its centre on the screen (EFB pixels), moved to twice its distance from the screen's middle (320, 240): the
     * same placement as the whole block scaled by 2 about the middle, which put the tags over the heads */
    float A = fbits(u->xfr[0x1A]), B = fbits(u->xfr[0x1B]);
    float offx = (float)((u->bp[0x59] & 0x3ff) * 2), offy = (float)(((u->bp[0x59] >> 10) & 0x3ff) * 2);
    if (fabsf(A) < 1e-6f || fabsf(B) < 1e-6f) return 0;
    float scx = A * 0.5f * (lo + hi) + fbits(u->xfr[0x1D]) - offx, scy = B * 0.5f * (ylo + yhi) + fbits(u->xfr[0x1E]) - offy;
    float dx = (scx - 320.0f) / A / sx, dy = (scy - 240.0f) / B / sy;
    /* a wide screen mode moved 2D by its side of the screen (wide_anchor): a tag follows the 3D picture instead,
     * the 4:3 layout in the middle (GX_ANCHOR_MIDDLE), where the heads are */
    for (uint32_t k = 0; k < ns; k++) {
        f->verts[seen[k]].pos[0] += dx;
        f->verts[seen[k]].pos[1] += dy;
        f->verts[seen[k]].nrm[3] = (float)GX_ANCHOR_MIDDLE;
    }
    return 1;
}
static int no_tags(void) { static int v = -1; if (v < 0) v = getenv("SR_TEST_NOTAGS") != NULL; return v; }
/* A racer who is put back on the track: the game darkens that player's view with a black 2D sheet over its quarter of the
 * whole screen (no view's viewport, no HUD tag). In the one-picture view everybody saw it as a black box (players'
 * reports and pictures; four copies, 2026-12-28: seat 4 respawning, the lower right quarter on all four screens).
 * 0: not such a sheet; 1: another player's, left out; 2: this player's own, now over the whole picture. */
static int view_fade(GxFrame* f, const GxCmd* c, const GxUniforms* u, const GxXTab* t, int seat) {
    float b[4];
    if (c->b < 3 || c->b > 6 || !u->xfr[0x26]) return 0;
    ov_bbox(f, c, u, t, b);
    const float cx = 0.5f * (b[0] + b[1]), cy = 0.5f * (b[2] + b[3]);
    if (fabsf(b[1] - b[0] - 1.0f) > 0.03f || fabsf(b[3] - b[2] - 1.0f) > 0.03f || fabsf(fabsf(cx) - 0.5f) > 0.02f ||
        fabsf(fabsf(cy) - 0.5f) > 0.02f) return 0;
    for (uint32_t i = 0; i < c->b; i++) {
        const float* k = f->verts[f->idx[c->a + i]].col[0];
        if (k[0] > 0.02f || k[1] > 0.02f || k[2] > 0.02f) return 0;
    }
    if ((cy > 0.0f ? 0 : 2) + (cx > 0.0f ? 1 : 0) != seat) return 1;
    const float P0 = fbits(u->xfr[0x20]), P2 = fbits(u->xfr[0x22]), mx = fbits(u->xfr[0x1A]) < 0.0f ? -1.0f : 1.0f;
    uint32_t seen[6], ns = 0;
    for (uint32_t i = 0; i < c->b; i++) {
        uint32_t vi = f->idx[c->a + i], k = 0;
        while (k < ns && seen[k] != vi) k++;
        if (k < ns) continue;
        seen[ns++] = vi;
        GxVertex* v = &f->verts[vi];
        uint32_t pm = ((uint32_t)v->pos[3] * 4) & 0xFFC;
        float r[8];
        for (uint32_t q = 0; q < 8; q++) {
            uint32_t w = pm + q;
            r[q] = w / GX_XFM_CHUNK < GX_XFM_CHUNKS ? fbits(f->xchunks[(size_t)t->xtab[w / GX_XFM_CHUNK] * GX_XFM_CHUNK + w % GX_XFM_CHUNK]) : 0.0f;
        }
        if (fabsf(P0 * r[0]) < 1e-9f || fabsf(P2 * r[5]) < 1e-9f || fabsf(r[1]) > 1e-4f * fabsf(r[0]) || fabsf(r[4]) > 1e-4f * fabsf(r[5])) return 1;
        const float x = mx * (P0 * (r[0] * v->pos[0] + r[2] * v->pos[2] + r[3]) + fbits(u->xfr[0x21]));
        const float y = P2 * (r[5] * v->pos[1] + r[6] * v->pos[2] + r[7]) + fbits(u->xfr[0x23]);
        v->pos[0] += mx * ((x > cx ? 1.0f : -1.0f) - x) / (P0 * r[0]);
        v->pos[1] += ((y > cy ? 1.0f : -1.0f) - y) / (P2 * r[5]);
        v->nrm[3] = (float)GX_ANCHOR_STRETCH;
    }
    return 2;
}
static void solo_camera_frame(GxFrame* f, int me, int seat) {
    uint8_t* hidden = calloc(f->nunis + 1, 1);
    for (uint32_t i = 0; i < f->nunis; i++) {
        GxUniforms* u = &f->unis[i];
        int view = hud_view_id(hud_viewport(u), 1);
        unsigned hud = u->xfr[GX_XR_HUD_SEAT] & 0x0F;
        unsigned quarter = u->xfr[GX_XR_HUD_SEAT] & 0x10;  /* placed from the racer's split view (netplay.c racer_tag) */
        g_solo_hud_seen += hud != 0;
        if ((hud && hud != (unsigned)seat + 1) || (!hud && view >= 0 && view != me)) {
            u->bp[0x20] = (1u << 12) | 1u;
            u->bp[0x21] = 0;
            if (hidden) hidden[i] = 1;
            continue;
        }
        if (hidden && !hud && view < 0) hidden[i] = 2;  /* untagged, whole screen: kept (SR_HUDTASK names its task) */
        if (quarter && view < 0) {
            /* an own icon drawn on the whole screen at a spot taken from this racer's split view (3D-anchored or laid
             * out per quarter): move it as its view moved, p' = 2 (p - quarter corner), at twice the size (the split
             * HUD is half size: trick ranks use scale 50 in 3P, 100 solo) */
            float offx = (float)((u->bp[0x59] & 0x3ff) * 2), offy = (float)(((u->bp[0x59] >> 10) & 0x3ff) * 2);
            float qx = (float)((me % 2) * 320), qy = (float)((me / 2) * 240);
            u->xfr[0x1A] = ubits(2.0f * fbits(u->xfr[0x1A]));
            u->xfr[0x1B] = ubits(2.0f * fbits(u->xfr[0x1B]));
            u->xfr[0x1D] = ubits(2.0f * fbits(u->xfr[0x1D]) - offx - 2.0f * qx);
            u->xfr[0x1E] = ubits(2.0f * fbits(u->xfr[0x1E]) - offy - 2.0f * qy);
            continue;
        }
        if (view < 0) continue;
        unsigned ox = (u->bp[0x59] & 0x3ff) * 2;
        unsigned oy = ((u->bp[0x59] >> 10) & 0x3ff) * 2;
        u->xfr[0x1A] = ubits(2.0f * fbits(u->xfr[0x1A]));
        u->xfr[0x1B] = ubits(2.0f * fbits(u->xfr[0x1B]));
        u->xfr[0x1D] = ubits(ox + 320.0f);
        u->xfr[0x1E] = ubits(oy + 240.0f);
        u->bp[0x20] = (ox << 12) | oy;
        u->bp[0x21] = ((ox + 639) << 12) | (oy + 479);
    }
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type != GXC_COPY || c->copy[4] || c->copy[2] != 320 || c->copy[3] != 240) continue;
        if (c->copy[0] == (unsigned)(me % 2) * 320 && c->copy[1] == (unsigned)(me / 2) * 240) {
            c->copy[0] = c->copy[1] = 0;
            c->copy[2] = 640;
            c->copy[3] = 480;
        } else {
            c->copy[5] = 0;
        }
    }
    /* the other players' views and HUDs are clipped to nothing above: leave their draws out altogether, so a
     * phone or Switch spends GPU time only on its own picture (the game still computed every view alike) */
    if (hidden) {
        uint32_t no = 0;
        int cu = -1, ct = -1;
        float pbox[4] = {1e30f, -1e30f, 1e30f, -1e30f}, bx[4];
        int fade = 0;
        uint32_t nu0 = f->nunis;
        uint8_t* tagu = calloc(nu0 + 1, 1);  /* register blocks used by this seat's racer tags only: 1; mixed: 2 */
        for (uint32_t i = 0; i < f->ncmds; i++) {
            const GxCmd* c = &f->cmds[i];
            if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; continue; }
            if (c->type == GXC_DRAW && cu >= 0 && ct >= 0 && (uint32_t)cu < f->nunis && hidden[cu] != 1 && map_panel_back(f, c)) {
                ov_bbox(f, c, &f->unis[cu], &f->xtabs[ct], bx);
                panel_box(pbox, bx);
            }
            if (tagu && c->type == GXC_DRAW && cu >= 0 && (uint32_t)cu < nu0) {
                int mine = gx_texture_is_racer_tag(c->tex[0]) && !f->unis[cu].xfr[GX_XR_STANDINGS] && hidden[cu] == 0 &&
                           !(f->unis[cu].xfr[GX_XR_HUD_SEAT] & GX_HUD_REAR_ICON) &&
                           (f->unis[cu].xfr[GX_XR_HUD_SEAT] & 0x0Fu) == (unsigned)seat + 1;
                tagu[cu] = mine && tagu[cu] != 2 ? 1 : 2;
            }
        }
        /* The game lays this seat's tags out at split-screen scale around the middle of the screen: in the
         * one-picture view they sat at half the distance from the middle, short of the heads. Each tag moves to twice
         * that distance at its own size (tag_spread; the whole block scaled by 2 doubled their size, from a quarter's
         * corner they left the screen: PC tests 2026-12-20). Kept only when their register block holds nothing else. */
        cu = ct = -1;
        for (uint32_t i = 0; i < f->ncmds; i++) {
            GxCmd* c = &f->cmds[i];
            if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; }
            else if (c->type == GXC_DRAW && cu >= 0 && (uint32_t)cu < f->nunis && hidden[cu] == 1) { g_solo_dropped++; continue; }
            else if (c->type == GXC_DRAW && map_panel_back(f, c)) { g_solo_dropped++; continue; }
            else if (c->type == GXC_DRAW && pbox[0] < pbox[1] && cu >= 0 && ct >= 0 && (uint32_t)cu < f->nunis && hidden[cu] == 2 &&
                     f->unis[cu].xfr[0x26] && (ov_bbox(f, c, &f->unis[cu], &f->xtabs[ct], bx), in_panel(pbox, bx))) { g_solo_dropped++; continue; }
            else if (c->type == GXC_DRAW && cu >= 0 && ct >= 0 && (uint32_t)cu < f->nunis && hidden[cu] == 2 &&
                     (fade = view_fade(f, c, &f->unis[cu], &f->xtabs[ct], seat)) != 0) {
                static int told;
                if (!(told & fade)) told |= fade, rt_log("[solo] a player's view goes dark (put back on the track): %s",
                                                         fade == 1 ? "another player's, left out" : "this player's, the whole picture");
                if (fade == 1) { g_solo_dropped++; continue; }
            }
            /* Tag Mode in a room: the split-screen dressing (gx_fifo.c gx_hudtask_room) is left out */
            else if (c->type == GXC_DRAW && cu >= 0 && (uint32_t)cu < f->nunis && hidden[cu] == 2 && g_hudtask_debug == 2 && f->unis[cu].xfr[0x78] == 1u) {
                g_solo_dropped++;
                continue;
            }
            else if (c->type == GXC_DRAW && cu >= 0 && (uint32_t)cu < f->nunis && hidden[cu] == 2 && hudtask_debug(f->unis[cu].xfr[0x78])) {
                g_solo_dropped++;
                continue;
            }
            /* the racer tags ("1P"-"8P", "COM" over the racers): the game draws the ones of this machine's own view over
             * the whole screen, in that view's solo HUD pass (tagged with this seat), so they sit over the heads as they
             * are; any other tag is left out (it used to be all of them: 2026-11-28, before the solo HUD tagging,
             * they floated in the wrong places; players asked for them back, 2026-12-20). SR_TEST_NOTAGS=1 = old. */
            /* The shared results table uses the same sheet for the racer portraits. */
            /* So do the rear-view icons (faces of the racers close behind): this seat's HUD pass lays them out on the
             * ruler at the bottom middle, as in a 1-player race. They are HUD pieces, not head tags: kept where they
             * are (GX_HUD_REAR_ICON, netplay.c hud_rear_icon; as tags they were moved away from the ruler). */
            else if (c->type == GXC_DRAW && cu >= 0 && (uint32_t)cu < nu0 && (f->unis[cu].xfr[GX_XR_HUD_SEAT] & GX_HUD_REAR_ICON)) {
                if (ct >= 0) {
                    ov_bbox(f, c, &f->unis[cu], &f->xtabs[ct], bx);
                    rear_icon_seen("solo", bx[0], bx[1], bx[2], bx[3]);
                }
            }
            else if (c->type == GXC_DRAW && gx_texture_is_racer_tag(c->tex[0]) &&
                     !(cu >= 0 && (uint32_t)cu < f->nunis && f->unis[cu].xfr[GX_XR_STANDINGS]) &&
                     (no_tags() || !tagu || !(cu >= 0 && (uint32_t)cu < nu0 && tagu[cu] == 1) || ct < 0 ||
                      !tag_spread(f, c, &f->unis[cu], &f->xtabs[ct]))) {
                g_solo_dropped++;
                continue;
            }
            if (c->type == GXC_DRAW && cu >= 0 && (uint32_t)cu < f->nunis && (f->unis[cu].xfr[GX_XR_HUD_SEAT] & 0x0F)) g_solo_hud_kept++;
            f->cmds[no++] = *c;
        }
        f->ncmds = no;
        free(tagu);
        free(hidden);
        hudtask_debug(0xFFFFFFFFu);
    }
}

/* Debug (with SR_HUDTASK=1, which marks each draw with the guest task that issued it): SR_TASKDRAW=1 logs the
 * draws per task every 300 frames; SR_TASKHIDE=<hex>[,<hex>...] leaves those tasks' draws out (render only; used
 * to find an effect's draw, 2026-12-04). */
static void task_debug_frame(GxFrame* f) {
    static int on = -1, nhide;
    static uint32_t hide[16], tasks[128], counts[128], frames;
    static int nt;
    if (on < 0) {
        on = getenv("SR_TASKDRAW") && atoi(getenv("SR_TASKDRAW")) > 0;
        const char* h = getenv("SR_TASKHIDE");
        while (h && *h && nhide < 16) {
            hide[nhide++] = (uint32_t)strtoul(h, (char**)&h, 16);
            if (*h == ',') h++; else break;
        }
        if (nhide) on |= 2;
    }
    if (!on) return;
    uint32_t no = 0;
    int cu = -1;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) cu = (int)c->a;
        if (c->type == GXC_DRAW && cu >= 0 && (uint32_t)cu < f->nunis) {
            uint32_t t = f->unis[cu].xfr[0x78];
            int k = 0;
            while (k < nt && tasks[k] != t) k++;
            if (k == nt && nt < 128) { tasks[nt] = t; counts[nt++] = 0; }
            if (k < nt) counts[k]++;
            int drop = 0;
            for (int j = 0; j < nhide; j++) if (hide[j] == t) drop = 1;
            if (drop) continue;
        }
        f->cmds[no++] = *c;
    }
    f->ncmds = no;
    if ((on & 1) && ++frames % 300 == 0) {
        for (int k = 0; k < nt; k++) rt_log("[taskdraw] task fn %08X: %u draws / 300 frames", tasks[k], counts[k]);
        nt = 0;
    }
}

/* the course map and the racers' heads on it, by the game's task that draws them (SR_HUDTASK=1 marks every draw
 * with its task). Until 2026-12-28 the map was guessed: whatever crossed the middle of the screen counted, so the
 * sliding START and trick words made the "map" grow over the HUD, whose pieces then stood unmoved for some frames
 * (the maintainer's report: bits of the HUD flickering for a whole two-player race). */
static int ov_map_draw(const GxUniforms* u) { return u->xfr[0x78] == GX_HUDTASK_MAP || u->xfr[0x78] == 0x81818A58u; }

static void ownview_frame(GxFrame* f, int me) {
    int mode = ownview_mode();
    uint32_t nu0 = f->nunis, nd = 0;
    for (uint32_t i = 0; i < f->ncmds; i++) nd += f->cmds[i].type == GXC_DRAW;
    int8_t* vp = malloc(nu0 + 1);
    OvXform* tx = calloc(nd + 1, sizeof *tx);
    float(*bb)[4] = calloc(nd + 1, sizeof *bb);
    GxCmd* out = malloc(sizeof(GxCmd) * (2 * (size_t)f->ncmds + 1));
    if (!vp || !tx || !bb || !out) { free(vp); free(tx); free(bb); free(out); return; }
    for (uint32_t i = 0; i < nu0; i++) vp[i] = (int8_t)ov_viewport(&f->unis[i]);
    /* 1: the 2D draws' extents (original registers) */
    float pbox[4] = {1e30f, -1e30f, 1e30f, -1e30f};
    int cu = -1, ct = -1;
    uint32_t di = 0;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; continue; }
        if (c->type != GXC_DRAW) continue;
        float* b = bb[di];
        tx[di++] = OV_NONE;
        if (cu < 0 || ct < 0 || f->unis[cu].xfr[0x26] == 0 || (vp[cu] != 2 && vp[cu] != me)) continue;
        ov_bbox(f, c, &f->unis[cu], &f->xtabs[ct], b);
        if (vp[cu] == 2 && map_panel_back(f, c)) panel_box(pbox, b);
    }
    /* 2: each 2D draw's move */
    cu = ct = -1;
    di = 0;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; continue; }
        if (c->type != GXC_DRAW) continue;
        OvXform* t = &tx[di];
        const float* b = bb[di++];
        if (cu >= 0 && f->unis[cu].xfr[GX_XR_STANDINGS]) continue;
        if (cu < 0 || f->unis[cu].xfr[0x26] == 0) continue;  /* 3D: its register block changes in step 3 */
        float cx = 0.5f * (b[0] + b[1]), cy = 0.5f * (b[2] + b[3]);
        if (vp[cu] == me) {  /* 2D in this player's half viewport (made the whole screen): follows the 3D */
            if (b[2] <= -0.99f && b[3] >= 0.99f) continue;  /* covers the view (a screen effect): stays covering */
            t->sy = 0.5f;
            if (f->unis[cu].xfr[GX_XR_HUD_SEAT] & GX_HUD_REAR_ICON) {
                /* a rear-view icon (netplay.c hud_rear_icon): the game lays it out on the ruler at the bottom
                 * middle of this player's half, inside the half's viewport. The ruler is a full-screen HUD piece
                 * and went to the bottom of the screen (below); the icon goes with it, at its own size, to where
                 * it sat in the lower half: y' = y / 2 - 0.5. With the 3D picture it floated around the middle. */
                t->oy = -0.5f;
                rear_icon_seen("2P", b[0], b[1], 0.5f * b[2] - 0.5f, 0.5f * b[3] - 0.5f);
            } else if (mode == 2) t->ox = cx, t->oy = 0.5f * cy;
            continue;
        }
        if (vp[cu] != 2) continue;
        if (map_panel_back(f, c) || in_panel(pbox, b)) { t->hide = 1; continue; }
        /* a screen effect over one half (the speed blur: copies of the view, some a little enlarged, so they reach
         * past the middle): full width, about a half high, centred on a half; this view's covers the whole screen */
        if (b[0] <= -0.99f && b[1] >= 0.99f && b[3] - b[2] > 0.95f && b[3] - b[2] < 1.6f && fabsf(fabsf(cy) - 0.5f) < 0.15f) {
            if ((cy >= 0.0f ? 0 : 1) != me) { t->hide = 1; continue; }
            t->sy = 2.0f, t->oy = me == 0 ? -1.0f : 1.0f;
            /* its picture is a copy of the whole screen (now all this player's), of which it shows its half: the
             * picture coordinates (t, through texture matrix 0) are stretched to the whole copy too, the half's
             * outer edge kept (player 1: t0 stays, t1 -> 2 t1 - t0; player 2 the other way) */
            const GxVertex* v0 = &f->verts[f->idx[c->a]];
            uint32_t a = ((uint32_t)v0->tmtx[0] * 4u) & 0xFFC;
            uint32_t info = f->unis[cu].xfr[0x40];
            if (ct < 0 || ((info >> 4) & 7) != 0 || a + 8 > GX_XFM_CHUNKS * GX_XFM_CHUNK || (a + 4) / GX_XFM_CHUNK != (a + 7) / GX_XFM_CHUNK)
                continue;
            float r[4], lo = 1e30f, hi = -1e30f;
            for (uint32_t k = 0; k < 4; k++) {
                uint32_t w = a + 4 + k;
                r[k] = fbits(f->xchunks[(size_t)f->xtabs[ct].xtab[w / GX_XFM_CHUNK] * GX_XFM_CHUNK + w % GX_XFM_CHUNK]);
            }
            for (uint32_t k = 0; k < c->b; k++) {
                const GxVertex* v = &f->verts[f->idx[c->a + k]];
                float tt = r[0] * v->tex[0][0] + r[1] * v->tex[0][1] + r[2] + r[3];
                if (tt < lo) lo = tt;
                if (tt > hi) hi = tt;
            }
            if (!(hi > lo)) continue;
            t->tm = (int)a;
            t->ts = 2.0f;
            t->to = me == 0 ? -lo : -hi;
            continue;
        }
        if (b[2] < -0.02f && b[3] > 0.02f) continue;  /* across the middle: the map, fades, backgrounds */
        if (ov_map_draw(&f->unis[cu])) continue;       /* the racers' marks on the map */
        int half = cy >= 0.0f ? 0 : 1;
        if (half != me) {
            if (!(me == 1 && cy > 0.5f && fabsf(cx) < 0.3f)) t->hide = 1;  /* player 1's timer: shown to both */
            continue;
        }
        if (me == 0 && cy < 0.5f) t->oy = -1.0f;  /* the half's inner part goes to the other screen edge */
        if (me == 1 && cy >= -0.5f) t->oy = 1.0f;
    }
    /* a tall HUD piece (the speed gauge, most of the half high) and every piece in its column move together,
     * to the bottom of the screen; split by the rule above, its top stayed up while the rest moved down */
    {
        cu = -1;
        di = 0;
        uint8_t* own = calloc(nd + 1, 1);
        if (own) {
            for (uint32_t i = 0; i < f->ncmds; i++) {
                const GxCmd* c = &f->cmds[i];
                if (c->type == GXC_STATE) { cu = (int)c->a; continue; }
                if (c->type != GXC_DRAW) continue;
                const float* b = bb[di];
                own[di] = cu >= 0 && !f->unis[cu].xfr[GX_XR_STANDINGS] && f->unis[cu].xfr[0x26] != 0 && vp[cu] == 2 && !tx[di].hide && tx[di].sy == 1.0f && b[3] - b[2] < 1.0f && b[1] - b[0] < 1.0f &&
                          (me == 0 ? b[2] >= -0.02f : b[3] <= 0.02f) && !ov_map_draw(&f->unis[cu]);
                di++;
            }
            for (uint32_t a = 0; a < nd; a++) {
                if (!own[a] || bb[a][3] - bb[a][2] < 0.4f || bb[a][1] - bb[a][0] > 0.5f) continue;  /* tall and narrow: over 40% of the half */
                for (uint32_t j = 0; j < nd; j++) {
                    if (!own[j]) continue;
                    float ov = (bb[a][1] < bb[j][1] ? bb[a][1] : bb[j][1]) - (bb[a][0] > bb[j][0] ? bb[a][0] : bb[j][0]);
                    if (ov < 0.5f * (bb[j][1] - bb[j][0])) continue;
                    if (bb[j][2] < bb[a][2] - 0.15f || bb[j][3] > bb[a][3] + 0.15f) continue;
                    tx[j].oy = me == 0 ? -1.0f : 0.0f;
                }
            }
            free(own);
        }
    }
    {   /* SR_OVLOG=<frame>[,<frame>...]: those frames' 2D draws, their extents and moves (frames counted as
         * SR_GXDEBUG and SR_SCREENSHOT); with SR_HUDTASK=1 also the guest task that drew each */
        static const char* list = (const char*)-1;
        if (list == (const char*)-1) list = getenv("SR_OVLOG");
        int at = 0;
        for (const char* q = list; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
            if (g_frames + 1 == (unsigned)atoi(q)) at = 1;
        if (at) {
            cu = -1;
            di = 0;
            for (uint32_t i = 0; i < f->ncmds; i++) {
                const GxCmd* c = &f->cmds[i];
                if (c->type == GXC_STATE) { cu = (int)c->a; continue; }
                if (c->type != GXC_DRAW) continue;
                const float* b = bb[di];
                const OvXform* t = &tx[di++];
                if (cu < 0 || f->unis[cu].xfr[0x26] == 0) continue;
                rt_log("[ownview] frame %u draw %u vp %d tex %d task %08X x %.3f..%.3f y %.3f..%.3f -> s %.2f %.2f o %.2f %.2f hide %d",
                       g_frames + 1, di - 1, vp[cu], c->tex[0], f->unis[cu].xfr[0x78], b[0], b[1], b[2], b[3], t->sx, t->sy, t->ox, t->oy, t->hide);
            }
        }
    }
    /* 3: the half viewports' register blocks, in place (each is used by its own view only) */
    for (uint32_t i = 0; i < nu0; i++) {
        GxUniforms* u = &f->unis[i];
        if (vp[i] != 0 && vp[i] != 1) continue;
        if (vp[i] != me) { ov_no_scissor(u); continue; }  /* the other player's view: nothing drawn */
        uint32_t off = ((u->bp[0x59] >> 10) & 0x3FF) * 2;
        u->xfr[0x1B] = ubits(2.0f * fbits(u->xfr[0x1B]));
        u->xfr[0x1E] = ubits((float)off + 240.0f);
        u->bp[0x20] = (u->bp[0x20] & ~0x7FFu) | off;
        u->bp[0x21] = (u->bp[0x21] & ~0x7FFu) | (off + 479u);
        if (u->xfr[0x26] != 0) continue;
        if (mode == 2) {  /* zoomed in: twice as wide, the sides cut */
            u->xfr[0x20] = ubits(2.0f * fbits(u->xfr[0x20]));
            u->xfr[0x21] = ubits(2.0f * fbits(u->xfr[0x21]));
        } else {  /* twice as tall: more above and below */
            u->xfr[0x22] = ubits(0.5f * fbits(u->xfr[0x22]));
            u->xfr[0x23] = ubits(0.5f * fbits(u->xfr[0x23]));
        }
    }
    /* 4: the command list again, a moved copy of the register block before each moved draw */
    OvCached cache[64];
    int ncache = 0, emitted_u = -1, emitted_t = -1;
    uint32_t no = 0;
    cu = ct = -1;
    di = 0;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) {
            cu = (int)c->a; ct = (int)c->b;
            out[no++] = *c;
            emitted_u = cu; emitted_t = ct;
            continue;
        }
        if (c->type == GXC_COPY && !c->copy[4] && c->copy[0] == 0 && c->copy[2] == 640 && c->copy[3] == 240 &&
            (c->copy[1] == 0 || c->copy[1] == 240)) {
            GxCmd cc = *c;
            if (c->copy[1] == (uint32_t)me * 240) cc.copy[1] = 0, cc.copy[3] = 480;  /* this view: the whole screen */
            else cc.copy[5] = 0;  /* the other view's: no clear (it would clear this player's picture) */
            out[no++] = cc;
            continue;
        }
        if (c->type != GXC_DRAW) { out[no++] = *c; continue; }
        OvXform t = tx[di++];
        if (cu < 0 || ct < 0) { out[no++] = *c; continue; }
        int want = cu, want_t = ct;
        if (!ov_identity(&t)) {
            int k = 0;
            while (k < ncache && !(cache[k].src == cu && cache[k].xt == ct && !memcmp(&cache[k].t, &t, sizeof t))) k++;
            if (k < ncache) want = cache[k].idx, want_t = cache[k].xidx;
            else {
                if (t.tm >= 0) {  /* a copy of the chunk holding the texture matrix's t row, in a new chunk table */
                    uint32_t ch = ((uint32_t)t.tm + 4) / GX_XFM_CHUNK;
                    f->xchunks = grow(f->xchunks, &f->cap_xchunks, (f->nxchunks + 1) * GX_XFM_CHUNK, sizeof(uint32_t));
                    uint32_t* nc = f->xchunks + (size_t)f->nxchunks * GX_XFM_CHUNK;
                    memcpy(nc, f->xchunks + (size_t)f->xtabs[ct].xtab[ch] * GX_XFM_CHUNK, GX_XFM_CHUNK * 4);
                    uint32_t o = ((uint32_t)t.tm + 4) % GX_XFM_CHUNK;
                    for (int q = 0; q < 4; q++) nc[o + q] = ubits(t.ts * fbits(nc[o + q]));
                    nc[o + 3] = ubits(fbits(nc[o + 3]) + t.to);
                    f->xtabs = grow(f->xtabs, &f->cap_xtabs, f->nxtabs + 1, sizeof(GxXTab));
                    f->xtabs[f->nxtabs] = f->xtabs[ct];
                    f->xtabs[f->nxtabs].xtab[ch] = f->nxchunks++;
                    want_t = (int)f->nxtabs++;
                }
                f->unis = grow(f->unis, &f->cap_unis, f->nunis + 1, sizeof(GxUniforms));
                GxUniforms* u = &f->unis[f->nunis];
                *u = f->unis[cu];
                if (t.hide) ov_no_scissor(u);
                u->xfr[0x20] = ubits(t.sx * fbits(u->xfr[0x20]));
                u->xfr[0x21] = ubits(t.sx * fbits(u->xfr[0x21]) + t.ox);
                u->xfr[0x22] = ubits(t.sy * fbits(u->xfr[0x22]));
                u->xfr[0x23] = ubits(t.sy * fbits(u->xfr[0x23]) + t.oy);
                want = (int)f->nunis++;
                if (ncache < 64) cache[ncache++] = (OvCached){cu, ct, want, want_t, t};
            }
        }
        if (want != emitted_u || want_t != emitted_t) {
            GxCmd s;
            memset(&s, 0, sizeof s);
            s.type = GXC_STATE;
            s.a = (uint32_t)want;
            s.b = (uint32_t)want_t;
            out[no++] = s;
            emitted_u = want;
            emitted_t = want_t;
        }
        out[no++] = *c;
    }
    f->cmds = grow(f->cmds, &f->cap_cmds, no, sizeof(GxCmd));
    memcpy(f->cmds, out, sizeof(GxCmd) * no);
    f->ncmds = no;
    free(vp); free(tx); free(bb); free(out);
}

static void efb_copy(uint32_t v) {
    uint32_t tl = g_gx.bp[0x49], wh = g_gx.bp[0x4A];
    uint32_t x = tl & 0x3FF, y = (tl >> 10) & 0x3FF, w = (wh & 0x3FF) + 1, h = ((wh >> 10) & 0x3FF) + 1;
    uint32_t dest = ((g_gx.bp[0x4B] & 0xFFFFFF) << 5) & GX_PHYS_MASK;
    int to_xfb = (v >> 14) & 1, clear = (v >> 11) & 1, half = (v >> 9) & 1;
    /* a left-out frame makes no picture-to-texture copy either: the effect that uses it (the game copies the picture
     * every race frame) keeps the last drawn frame's for one more frame */
    if (!to_xfb && g_drop) return;
    if (to_xfb) {
        { void rr_anim_frame_copied(uint64_t pos); uint64_t gx_cmd_pos(void); rr_anim_frame_copied(gx_cmd_pos()); }
        /* decide for the next frame; a dropped frame ends here without a picture */
        static uint64_t work0;
        static int off = -1;
        int netplay_in_session(void);
        if (off < 0) { const char* e = getenv("SR_NETDROP"); off = e && !atoi(e); }
        int was = g_drop;
        if (!was) {
            double ms = (double)(g_draw_total - work0) * (1000.0 / 40500000.0);
            { static double slow; if (!slow) { const char* e = getenv("SR_GPSLOW"); slow = e && atof(e) > 1.0 ? atof(e) : 1.0; } ms *= slow; }  /* tests: the emulated slow CPU (gx_fifo.c) */
            g_drop_work = g_drop_work ? g_drop_work * 0.8 + ms * 0.2 : ms;
        }
        work0 = g_draw_total;
        if (g_drop_hold) g_drop_hold--;
        int racing = GAME_MODE() == GAME_TOP_MODE_RACE || GAME_MODE() == GAME_TOP_MODE_MULTIPLAYER;
        int limit = g_drop_work > 27.0 ? 2 : g_drop_work > 12.5 ? 1 : 0;  /* 20 or 30 pictures a second at worst */
        if (off || !netplay_in_session() || !racing || g_drop_hold) limit = 0;
        {   /* A machine that is behind the room (a guest catching up, netplay.c) leaves pictures out
             * whatever its draw work, in the menus too: a picture shown waits for the screen, so with all of them
             * shown its steps could never run faster than the screen and it stayed behind for the rest of the
             * session (OLED guest, 2026-12-25: 3 s further behind after every race). Pictures only: the game's
             * steps, and so the room's checksums, are the same. */
            int netplay_catch_up(void), netplay_backlog(void);
            if (!off && netplay_in_session() && !g_drop_hold && netplay_catch_up()) {
                /* the further behind, the fewer pictures: 1 of 2, of 3, of 4, of 6 (10 a second at worst, at full speed) */
                const int b = netplay_backlog(), want = b > 180 ? 5 : b > 90 ? 3 : b > 45 ? 2 : b > 12 ? 1 : 0;
                if (want > limit) limit = want;
            }
        }
        {
            static unsigned n;
            static unsigned long long told;
            if (++n % 600 == 0 && g_drop_count != told) {
                rt_log("[gx] online: %llu of the last 600 pictures left out to keep the room at full speed (draw work %.1f ms a picture)",
                       g_drop_count - told, g_drop_work);
                told = g_drop_count;
            }
        }
        if (getenv("SR_NETDROP_LOG")) { static unsigned m; if (++m % 300 == 0) rt_log("[gxdrop] work %.2f ms hold %u racing %d session %d limit %d mode %u", g_drop_work, g_drop_hold, racing, netplay_in_session(), limit, GAME_MODE()); }
        if (was) g_drop_row++; else g_drop_row = 0;
        g_drop = g_drop_row < limit;
        if (was) {
            g_drop_count++;
            return;
        }
    }
    if (!to_xfb) {  /* render-to-texture copies, for the [perf] line: from depth, and target formats */
        g_feat_copies++;
        if ((g_gx.bp[0x43] & 7) == 3) g_feat_copy_z++;
        g_feat_copy_fmts |= 1u << (((v >> 4) & 7) | ((v >> 3) & 1) << 3);
    }
    if (g_state_dirty) push_state();
    GxCmd* c = push_cmd(GXC_COPY);
    c->copy[0] = x; c->copy[1] = y; c->copy[2] = w; c->copy[3] = h;
    c->copy[4] = to_xfb; c->copy[5] = clear;
    c->copy[6] = (g_gx.bp[0x4F] & 0xFFFF) << 16 | (g_gx.bp[0x50] & 0xFFFF);  /* A R G B */
    c->copy[7] = g_gx.bp[0x51] & 0xFFFFFF;
    c->copy[8] = to_xfb ? 0xFFFFFFFFu
                        : (uint32_t)gx_texture_copy_target(dest, half ? w / 2 : w, half ? h / 2 : h);
    c->copy[9] = v;
    c->copy[10] = dest;
    if (to_xfb) {
        /* Online: crop the local racer's native viewport. copy[11] holds rows and copy[12]
         * holds columns (first << 16 | count). Two-player own-view can still rebuild the full picture. */
        int netplay_view_player(void), netplay_seat(void);
        int p = netplay_view_player(), seat = netplay_seat();
        int own = p >= 0 && p < 2 && g_split_seen == 3 && x == 0 && y == 0 && w == 640 && h == 480;
        if (own && ownview_mode() <= 0 && !g_shared_standings)
            c->copy[11] = (uint32_t)(p * 240) << 16 | 240;
        int own_quad = p >= 0 && p < 4 && (g_quad_seen & 7) == 7 && (g_quad_seen & (1u << p)) &&
                       x == 0 && y == 0 && w == 640 && h == 480;
        int solo_camera = own_quad && (netplay_solo_count(ld32(GAME_HUMAN_COUNT)) || (netplay_no_cpus() && g_shared_standings));
        if (own_quad && !solo_camera) {
            c->copy[11] = (uint32_t)((p / 2) * 240) << 16 | 240;
            c->copy[12] = (uint32_t)((p % 2) * 320) << 16 | 320;
        }
        own = own && (ownview_mode() > 0 || g_shared_standings);  /* the whole frame re-laid for this player (ownview_frame) */
        g_shared_standings = 0;
        g_split_seen = 0;
        g_quad_seen = 0;
        /* SR_DUMPRAM=FRAME[,FRAME...]: guest RAM to build/ram.bin (one frame) or build/ram_<frame>.bin (a list) at
         * those presented frames (debugging, desktop) */
        {
            static const char* dl = (const char*)-1;
            if (dl == (const char*)-1) dl = getenv("SR_DUMPRAM");
            for (const char* q = dl; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) {
                if (g_frames + 1 != (unsigned)atoi(q)) continue;
                char fn[64];
                if (strchr(dl, ',')) snprintf(fn, sizeof fn, "build/ram_%u.bin", (unsigned)atoi(q));
                else snprintf(fn, sizeof fn, "build/ram.bin");
                FILE* df = fopen(fn, "wb");
                if (df) { fwrite(mem_phys(0), 1, GUEST_RAM_SIZE, df); fclose(df); rt_log("[gx] guest RAM dumped to %s", fn); }
            }
        }
        game_mods_frame();
        push_cmd(GXC_PRESENT);
        gx_decode_sync();
        if (solo_camera) solo_camera_frame(g_frame, p, seat);
        { static int noskip = -1; if (noskip < 0) noskip = getenv("SR_SOLO_NOSKIP") != NULL; g_solo_me = solo_camera && !noskip ? p : -1; }
        g_solo_seat = seat;
        pe_models_frame(g_frame);
        task_debug_frame(g_frame);
        if (solo_camera && g_frames % 600 == 0) {
            static unsigned long long last;
            static unsigned long long kept0, seen0;
            rt_log("[gx] own picture: %llu draws of the other players' views left out (last 600 frames); HUD-tagged draws kept %llu, HUD-tagged states %llu; skipped before decode %llu (all frames)",
                   g_solo_dropped - last, g_solo_hud_kept - kept0, g_solo_hud_seen - seen0, g_solo_skipped);
            last = g_solo_dropped; kept0 = g_solo_hud_kept; seen0 = g_solo_hud_seen;
        }
        else if (p < 0 || own_quad) local_hud_frame(g_frame, own_quad ? p : -1);
        if (own) ownview_frame(g_frame, p);
        {   /* SR_HUDLIST=<frame>,... (tests): every flat piece of these pictures */
            static const char* hl = (const char*)-1;
            if (hl == (const char*)-1) hl = getenv("SR_HUDLIST");
            for (const char* q = hl; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) if (g_frames + 1 == (unsigned)atoi(q)) hud_list(g_frame);
        }
        zg_hint_frame(g_frame);  /* R Gravity Stages, under the track's name */
        random_hint_frame(g_frame);   /* Z Random, under the track's name */
        random_stage_frame(g_frame);  /* the question mark at the end of the row */
        zg_menu_frame(g_frame);  /* Zero Gravity's Course Select over Track Select (zg_menu.c) */
        vote_layout_frame(g_frame);  /* online Track Select vote, native pieces (netplay.c vote_publish) */
        cpu_menu_frame(g_frame);  /* the CPU Difficulty button (cpu_menu.c) */
        party_menu_frame(g_frame);  /* Party Race's row (party.c) */
        party_theme_frame(g_frame); /* its dark mode leaves pictures and models as they are */
        charge_gauge_dump(g_frame);
        charge_gauge_frame(g_frame);
        excalibur_hud_frame(g_frame);
        boost_gauge_frame(g_frame);  /* Running Gear: the boost bar in place of the air meter */
        {   /* SR_VERTLOG=1 (tests): the points and corners of every picture (the Vulkan renderer's room for them is fixed) */
            static int vl = -1;
            if (vl < 0) vl = getenv("SR_VERTLOG") != NULL;
            if (vl) rt_log("[verts] frame %llu: %u points, %u corners", (unsigned long long)g_frames, g_frame->nverts, g_frame->nidx);
        }
        uint32_t ndraws = 0;
        for (uint32_t i = 0; i < g_frame->ncmds; i++) ndraws += g_frame->cmds[i].type == GXC_DRAW;
        uint64_t ts = rt_ticks();
        int frame_in_race = g_frame->in_race;
        render_submit(g_frame);
        { uint64_t d = rt_ticks() - ts; g_wait_ticks += d; g_wait_total += d; }
        g_frame = NULL;
        g_frames++;
        { void gx_dff_frame_end(unsigned frames); gx_dff_frame_end((unsigned)g_frames); }
        /* [hitch]: a presented frame that took over 50 ms, and what the game thread spent it on */
        {
            static uint64_t last, tex0, wait0, disc_t0, draw0, idle0;
            static unsigned long long disc_b0, dec0, decb0;
            static unsigned card0;
            uint64_t now = rt_ticks();
            unsigned long long dec, decb;
            gx_texture_decode_stats(&dec, &decb);
            double ms = 1000.0 / 40500000.0;
            double total = (now - last) * ms, disc = (di_read_ticks() - disc_t0) * ms, tex = (g_tex_total - tex0) * ms;
            double wait = (g_wait_total - wait0) * ms;
            double drw = (g_draw_total - draw0) * ms - tex, idle = (sched_idle_total() - idle0) * ms;
            if (last) {  /* FPS drop reports (drop_report.c) see every frame */
                DropFrame df = {(float)total, (float)(total - disc - tex - wait - drw - idle), (float)idle, (float)drw,
                                (float)tex, (float)wait, (float)disc, (unsigned short)(ndraws > 65535 ? 65535 : ndraws),
                                (unsigned short)(dec - dec0 > 65535 ? 65535 : dec - dec0)};
                drop_report_frame(&df, frame_in_race, overlay_menu_open());
            }
            if (last && now - last > 40500000ull / 20) {
                rt_log("[hitch] frame %llu took %.0f ms: game code %.0f ms, guest idle %.0f ms, GX draws %.1f ms, disc %.1f ms "
                       "(%llu KB), %llu new textures (%llu KB RGBA, lookups %.1f ms), waiting for the render thread %.1f ms, "
                       "card file writes %u", g_frames, total, total - disc - tex - wait - drw - idle, idle, drw, disc,
                       (di_bytes_read() - disc_b0) >> 10, dec - dec0, (decb - decb0) >> 10, tex, wait,
                       exi_card_file_writes() - card0);
            }
            last = now;
            tex0 = g_tex_total;
            wait0 = g_wait_total;
            draw0 = g_draw_total;
            idle0 = sched_idle_total();
            disc_t0 = di_read_ticks();
            disc_b0 = di_bytes_read();
            dec0 = dec;
            decb0 = decb;
            card0 = exi_card_file_writes();
        }
        if (g_frames % 30 == 0) {  /* the overlay's FPS counter */
            static uint64_t t30;
            uint64_t now = rt_ticks();
            if (t30 && !g_render_counts_fps) overlay_set_fps((float)(30.0 * 40500000.0 / (double)(now - t30)));
            t30 = now;
        }
        /* performance line every 120 frames: presented frames and VI fields per second */
        static uint64_t t0;
        static uint32_t f0;
        static unsigned long long draws_acc, disc0;
        draws_acc += ndraws;
        if (g_frames % 120 == 0) {
            uint64_t t = rt_ticks();
            uint32_t f = vi_field_count();
            if (t0) {
                double secs = (double)(t - t0) / 40500000.0;
                rt_log("[perf] %.1f fps, %.1f retraces/s, %llu draws/frame, %llu MB disc, %llu AX frames, %d textures", 120 / secs,
                       (f - f0) / secs, draws_acc / 120, di_bytes_read() >> 20, ax_list_count(), gx_texture_live());
#ifdef __APPLE__
                { void platform_cpu_report(void); platform_cpu_report(); }
#endif
                /* where the guest thread's time went (ms per frame): textures decoded/hashed,
                 * blocked on the render thread, reading the disc image */
                double ms = 1000.0 / 40500000.0 / 120;
                uint64_t idle, late_avg, late_max;
                sched_stats(&idle, &late_avg, &late_max);
                rt_log("[perf]   draws/frame using indirect textures %llu (dynamic matrices not implemented), fog %llu (not implemented), Z textures %llu (not implemented)",
                       g_feat_ind / 120, g_feat_fog / 120, g_feat_ztex / 120);
                extern unsigned long long g_pipe_stores, g_pipe_bytes;
                static unsigned long long st0, by0;
                static uint64_t draw_t0;
                static unsigned long long verts0;
                uint64_t gx_gp_busy_ticks(void); uint64_t gx_gp_wait_ticks(void);
                rt_log("[perf]   GX pipe: %llu stores/frame (%llu KB); draw processing %.2f ms/frame (lookups included), "
                       "%llu vertices/frame; GP thread busy %.2f ms/frame (+ %.2f waiting for the render thread)", (g_pipe_stores - st0) / 120,
                       (g_pipe_bytes - by0) / 120 >> 10, (g_draw_total - draw_t0) * 1000.0 / 40500000.0 / 120,
                       (g_verts_total - verts0) / 120, gx_gp_busy_ticks() * 1000.0 / 40500000.0 / 120, gx_gp_wait_ticks() * 1000.0 / 40500000.0 / 120);
                draw_t0 = g_draw_total;
                verts0 = g_verts_total;
                st0 = g_pipe_stores;
                by0 = g_pipe_bytes;
                {
                    extern unsigned long long g_tsnap_used, g_tsnap_missed;
                    static unsigned long long u0, m0;
                    rt_log("[perf]   palette loads/frame: from the game-time copy %.1f, read late from RAM %.1f",
                           (g_tsnap_used - u0) / 120.0, (g_tsnap_missed - m0) / 120.0);
                    u0 = g_tsnap_used; m0 = g_tsnap_missed;
                }
                rt_log("[perf]   draw processing parts: vertex decode %.2f ms/frame (+ %.2f on the helper thread), state snapshots %.2f ms/frame (%u/frame)",
                       g_decode_ticks * 1000.0 / 40500000.0 / 120,
                       atomic_exchange(&g_dj_helper_ticks, 0) * 1000.0 / 40500000.0 / 120, g_state_ticks * 1000.0 / 40500000.0 / 120, g_state_pushes / 120);
                g_decode_ticks = g_state_ticks = 0;
                g_state_pushes = 0;
                rt_log("[perf]   EFB copies to textures/frame %.1f, from depth %.1f, target format codes seen %04X",
                       g_feat_copies / 120.0, g_feat_copy_z / 120.0, g_feat_copy_fmts);
                g_feat_ind = g_feat_fog = g_feat_ztex = g_feat_copies = g_feat_copy_z = 0;
                g_feat_copy_fmts = 0;
                rt_log("[perf]   ms/frame: textures %.2f, render wait %.2f, disc %.2f, guest idle %.2f; timer late avg %.3f max %.3f ms",
                       g_tex_ticks * ms, g_wait_ticks * ms, (di_read_ticks() - disc0) * ms, idle * ms, late_avg * ms * 120,
                       late_max * ms * 120);
                {
                    void sched_idle_split(uint64_t* idle, uint64_t* waiting_gp);
                    uint64_t sidle, sgp;
                    sched_idle_split(&sidle, &sgp);
                    extern unsigned g_cp_reads, g_pe_reads;
                    rt_log("[perf]   game core: no ready thread %.2f ms/frame, of it with GP work queued %.2f; CP reads %u, PE reads %u per frame",
                           sidle * ms, sgp * ms, g_cp_reads / 120, g_pe_reads / 120);
                    void gx_drawdone_stats(uint64_t*, uint64_t*, uint64_t*);
                    uint64_t ddt, ddm, ddn;
                    gx_drawdone_stats(&ddt, &ddm, &ddn);
                    rt_log("[perf]   draw done reached by the GP thread %.2f ms after the game issued it (avg of %llu, max %.2f)",
                           ddn ? ddt * 1000.0 / 40500000.0 / ddn : 0.0, (unsigned long long)ddn, ddm * 1000.0 / 40500000.0);
                    g_cp_reads = g_pe_reads = 0;
                }
                {
                    /* SR_PEEK=ADDR,LEN (hex): dump guest memory with each [perf] block (debugging) */
                    static int peek_init;
                    static uint32_t peek_addr, peek_len;
                    if (!peek_init++) {
                        const char* pk = getenv("SR_PEEK");
                        if (pk) sscanf(pk, "%x,%x", &peek_addr, &peek_len);
                    }
                    /* SR_POKE=ADDR,BYTE (hex): keep a guest byte set (debugging) */
                    static int poke_init;
                    static uint32_t poke_addr, poke_val;
                    if (!poke_init++) {
                        const char* pk = getenv("SR_POKE");
                        if (pk) sscanf(pk, "%x,%x", &poke_addr, &poke_val);
                    }
                    if (poke_addr) *mem_phys(poke_addr & 0x3FFFFFFF) = (uint8_t)poke_val;
                    for (uint32_t o = 0; o < peek_len; o += 32) {
                        char line[128];
                        int n = snprintf(line, sizeof line, "[peek] %08X:", peek_addr + o);
                        for (uint32_t k = o; k < o + 32 && k < peek_len; k++)
                            n += snprintf(line + n, sizeof line - n, "%s%02X", (k & 3) ? "" : " ", *mem_phys((peek_addr + k) & 0x3FFFFFFF));
                        rt_log("%s", line);
                    }
                }
                {
                    void dsp_aram_stats(uint64_t*, uint64_t*);
                    void dsp_ax_stats(uint64_t*);
                    uint64_t axt;
                    dsp_ax_stats(&axt);
                    void di_late_stats(uint64_t*, uint64_t*, uint64_t*);
                    uint64_t ab, at, da, dm, dn;
                    dsp_aram_stats(&ab, &at);
                    di_late_stats(&da, &dm, &dn);
                    void dsp_ax_late_stats(unsigned*, uint64_t*);
                    unsigned axl;
                    uint64_t axw;
                    dsp_ax_late_stats(&axl, &axw);
                    rt_log("[perf]   devices: ARAM DMA %llu KB in %.1f ms (game thread); %llu disc completions, late avg %.2f max %.2f ms; "
                           "audio mixing %.2f ms/frame, %u mixes started late (longest wait %.1f ms)",
                           (unsigned long long)(ab >> 10), at * ms * 120, (unsigned long long)dn, da * ms * 120, dm * ms * 120, axt * ms,
                           axl, axw * 1000.0 / 40500000.0);
                }
            }
            {   /* stuck-loading report (#6, #104): a loading screen (few draws) with no disc data for 20 s.
                 * Logs once where every game thread waits plus disc / interrupt state; the game keeps going.
                 * SR_STUCKREPORT=0 turns it off. */
                static int on = -1, quiet, reported;
                static unsigned long long bytes0;
                if (on < 0) on = !getenv("SR_STUCKREPORT") || atoi(getenv("SR_STUCKREPORT")) != 0;
                unsigned long long bytes = di_bytes_read();
                if (on && draws_acc / 120 <= 16 && bytes == bytes0) quiet++;
                else quiet = 0, reported = 0;
                bytes0 = bytes;
                if (on && quiet == 10 && !reported) {
                    void sched_dump(void);
                    void mmio_dump(void);
                    reported = 1;
                    rt_log("[stuck] frame %llu: %llu draws/frame and no disc data for 20 s; maybe a stuck loading "
                           "screen. Report follows (the game keeps running):", (unsigned long long)g_frames, draws_acc / 120);
                    sched_dump();
                    mmio_dump();
                    rt_log("[stuck] end of report");
                }
            }
            t0 = t;
            f0 = f;
            draws_acc = 0;
            g_tex_ticks = g_wait_ticks = 0;
            disc0 = di_read_ticks();
        }
    }
}

void gx_bp_written(uint32_t reg, uint32_t value) {
    g_state_dirty = 1;
    if (reg == 0x52) efb_copy(value);
    else if (reg == 0x65) gx_texture_load_tlut();
}

uint32_t gx_points_fit(const GxFrame* f, uint32_t room) {
    static int64_t test = -1;
    if (test < 0) { const char* e = getenv("SR_VERTROOM"); test = e ? atoll(e) : 0; }
    const uint64_t lists = (uint64_t)f->nidx * 4u + 512u;
    uint64_t fit = (lists < room / 2u ? room - lists : room / 2u) / sizeof(GxVertex);
    if (test > 0 && fit > (uint64_t)test) fit = (uint64_t)test;
    if (f->nverts <= fit) return f->nverts;
    static uint64_t said; static unsigned over;
    over++;
    if (!said || platform_now_ns() - said > 5000000000ull) {
        said = platform_now_ns();
        rt_log("[gx] a picture has %u points, room for %u: its last pieces are left out (%u such pictures so far)", f->nverts, (unsigned)fit, over);
    }
    return (uint32_t)fit;
}
int gx_draw_fits(const GxFrame* f, const GxCmd* c, uint32_t npoints) {
    if (npoints >= f->nverts) return 1;
    for (uint32_t i = 0; i < c->b; i++) if (f->idx[c->a + i] >= npoints) return 0;
    return 1;
}
unsigned long long gx_frames_presented(void) { return g_frames; }
