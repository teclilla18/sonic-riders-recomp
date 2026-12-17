/* User options: see settings.h. The file is plain `key=value` lines. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "runtime.h"
#include "settings.h"

/* the Chaos Emerald unlock starts off: players who want to earn it themselves (user, 2026-11-07) */
/* the 999 ring cap starts on, the original 100 one menu switch away (user, 2026-11-12) */
Settings g_settings = {SCREEN_4_3, 0, RES_1X, 0, 0, FR_AUTO, 1, 0, 100, 2, 1, 0, 0, 100, 100, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, .drop_reports = 1,
                       .vol_master = 100, .vol_music = 100, .vol_effects = 100, .vol_voices = 100, .vol_boost = 75, .boost_sound = 0,
                       .online_cpus = 1, .shoes_auto_accel = 1, .neon_auto = 1, .rings_999 = 1, .levels_45 = 1, .prize_rings = 1, .ww_no_fall = 1,
                       .online_ring_capsules = 1, .shoes_fov = 120, .running_shoes = 1, .pc_night_sky = 35, .pc_galaxy = 1, .pc_day_clouds = 1, .pc_night_stars = 1};
volatile int g_ring_hold = 999;  /* patches.txt: the most rings a racer holds (g_ring_cap unless "999 rings" is off) */
volatile int g_keep_level;       /* patches.txt: the game's level-down checks are skipped */
volatile int g_ww_no_fall;       /* cheats.c: a player going the wrong way never falls and gets no turn-around sign */
static int g_levels45 = 1;
volatile int g_ring_cap = 999;  /* patches.txt: the most rings a racer holds */
static int g_fixed_ring_cap;    /* settings_fix_ring_cap, 0 = the setting's */
static int g_boost_hold;        /* Hold to boost in effect */
static int g_fixed_boost_hold = -1;  /* settings_fix_boost_hold, -1 = the setting's */
static int g_ring_replenish;    /* Ring Replenish in effect */
static int g_fixed_ring_replenish = -1;  /* settings_fix_ring_replenish, -1 = the setting's */
static int g_fixed_super_classic = -1;   /* settings_fix_super_classic: an online room's (the host's) or a recording's */
static int g_legacy_super_balance;
static int g_legacy_gear_levels;
static int g_test_ring_thresholds;
static int g_super_top_speed_revision = SUPER_TOP_CURRENT;
static int g_fixed_super_flight = -1;    /* settings_fix_super_flight: an online room's (the host's) or a recording's */
volatile double g_aspect_scale = 1.0;
volatile double g_fov_scale = 1.0;
static volatile float g_window_aspect = 16.0f / 9.0f;
static volatile float g_wide_k = 1.0f;
static float g_fixed_k;  /* settings_fix_wide_k */

const char* settings_screen_name(int mode) {
    static const char* const names[SCREEN_MODES] = {"4:3 (original)", "16:9", "16:9 stretched (removed)", "Fit to screen"};
    return mode >= 0 && mode < SCREEN_MODES ? names[mode] : "?";
}

const char* settings_resolution_name(int res) {
    static const char* const names[RES_MODES] = {"1x (640x528)", "1.5x (960x792)", "2x (1280x1056)",
                                                         "1.25x (800x660)", "0.75x (480x396)", "0.5x (320x264, fastest)"};
    return res >= 0 && res < RES_MODES ? names[res] : "?";
}

const int settings_pc_fps_presets[] = {30, 45, 60, 120, 144, 180, 240, PC_FPS_UNLIMITED, 0};
const char* const pc_preset_names[PC_PRESETS] = {
    "Custom", "Original", "Fast", "Balanced", "Beautiful", "Ultra", "Photo"
};

/* Switch from a common baseline. Only snapshot controls affected by these styles.
 * Preserve unrelated changes made between previews, including view, input and audio. */
#define FIELD(key) {&g_settings.key, 0, 0, #key}
static struct { int *value; int previous, edited; const char* name; } controls[] = {
        FIELD(pc_fps), FIELD(framerate), FIELD(pc_scale), FIELD(msaa), FIELD(taa), FIELD(sharpness),
        FIELD(speed_blur), FIELD(far_blur), FIELD(lens), FIELD(gi), FIELD(rt_ao), FIELD(ao),
        FIELD(sun_shadows), FIELD(rt_shadows), FIELD(sun_rays), FIELD(remaster), FIELD(haze),
        FIELD(wet), FIELD(neon), FIELD(neon_auto), FIELD(bloom), FIELD(rain), FIELD(auto_exposure),
        FIELD(char_light), FIELD(grade_bright), FIELD(grade_warm), FIELD(grade_sat), FIELD(grade_contrast),
        FIELD(aniso), FIELD(pc_adapt), FIELD(pc_lights), FIELD(pc_effects), FIELD(pc_clarity), FIELD(pc_sky), FIELD(pc_night_sky), FIELD(pc_galaxy),
        FIELD(pc_day_clouds), FIELD(pc_night_stars), FIELD(pc_cloud_drift), FIELD(pc_volume), FIELD(pc_scatter), FIELD(pc_rough),
        FIELD(sun_pos)
    };
#undef FIELD
static int saved, showing_before;

int settings_pc_comparing(void) { return showing_before; }

void settings_pc_compare(void) {
    if (!saved) return;
    for (size_t i = 0; i < sizeof controls / sizeof controls[0]; ++i) {
        if (!showing_before) controls[i].edited = *controls[i].value;
        *controls[i].value = showing_before ? controls[i].edited : controls[i].previous;
    }
    showing_before = !showing_before;
}

static void preset_values(Settings* s, int preset);
void settings_pc_preset(int preset) {
    if (preset < 0 || preset >= PC_PRESETS || (!saved && preset == PC_CUSTOM)) return;
    for (size_t i = 0; i < sizeof controls / sizeof controls[0]; ++i) {
        if (saved) *controls[i].value = controls[i].previous;
        else controls[i].previous = *controls[i].value;
    }
    showing_before = 0;
    saved = preset != PC_CUSTOM;
    if (!saved) return;
    preset_values(&g_settings, preset);
}

/* The one-click picture presets (remade 2026-12-14 from measurements, user: "presets that make sense and actually
 * work as intended, with visual and FPS proof"; proof script build/presets/presets.ps1). Each preset has one job and
 * each step up both costs more and changes the picture. Measured costs and the findings behind them are in
 * docs/notes/picture-presets.md. Key findings: at a 1080p-class screen 2x is already screen size, and the upscalers
 * (FSR / DLSS / temporal upscale) draw at 2/3 of the chosen size, so 3x / 4x add cost without sharpness; MSAA and
 * anisotropic filtering are nearly invisible; sun shadows, bloom, scattering, volumetric light and Remaster are the
 * visible ones.
 *   Original  - the game as it was at 2x, nothing added.
 *   Fast      - more FPS than Original: draws at 1x and sharpens (no smoothing), adaptive detail, plus
 *               only the free extras (custom skies, colours, sharpening, texture filtering).
 *   Balanced  - prettier at a small cost: glow, Remaster light, haze, sun rays, modern character light, night neon
 *               and wet streets, FSR 3.1 (or DLSS) smoothing at full size.
 *   Beautiful - Balanced plus shadows: sun shadows from a low sun, contact shading, light bouncing off walls.
 *   Ultra     - Beautiful with ray-traced sun shadows, sunbeams (volumetric light) and ray-traced contact shading
 *               on Windows; stronger light everywhere.
 *   Photo     - Ultra plus depth blur, lens touches and night rain, for pictures (softer for racing). */
static void preset_values(Settings* s, int preset) {
    int original = preset == PC_ORIGINAL, fast = preset == PC_PERFORMANCE, bal = preset == PC_BALANCED;
    int high = preset == PC_HIGH, ultra = preset == PC_ULTRA, photo = preset == PC_CINEMATIC;
    int shadows = high || ultra || photo, rich = ultra || photo, look = !original && !fast;
    s->pc_fps = 0;
    s->framerate = FR_AUTO;
    s->pc_scale = fast ? 1 : 2;  /* 1x: +22% FPS over Original on an RTX 3060 at 2560x1080 */
    s->msaa = 1;
    /* smoothing: Fast has none (cheapest); the others keep DLSS when it was chosen
     * (RTX cards), otherwise FSR 3.1 (the game's own temporal smoothing without the Windows graphics module) */
    s->taa = original || fast ? 0 : s->taa == 3 ? 3 : 4;
    s->pc_adapt = original ? 0 : 1;
    s->sharpness = original ? 0 : fast ? 40 : 30;
    s->aniso = original ? 0 : 16;
    s->char_light = look ? 2 : 0;
    s->sun_pos = shadows ? 1 : 0;
    /* custom skies (free) */
    s->pc_sky = original ? 0 : 100;
    s->pc_day_clouds = s->pc_cloud_drift = s->pc_night_stars = s->pc_galaxy = !original;
    if (!original && s->pc_night_sky < 10) s->pc_night_sky = 40;
    /* colours (free) */
    s->grade_bright = s->grade_warm = 0;
    s->grade_sat = original ? 100 : 108;
    s->grade_contrast = original ? 100 : 104;
    /* light */
    s->bloom = !look ? 0 : rich ? 50 : 40;
    s->remaster = !look ? 0 : rich ? 72 : 55;
    s->auto_exposure = !look ? 0 : 50;
    s->sun_rays = !look ? 0 : rich ? 55 : 40;
    s->pc_scatter = !look ? 0 : rich ? 60 : 45;
    s->haze = !look ? 0 : 30;
    s->pc_lights = !look ? 0 : rich ? 78 : 60;
    s->pc_effects = !look ? 0 : rich ? 55 : 45;
    /* shadows */
    s->gi = !shadows ? 0 : rich ? 60 : 40;
    s->rt_shadows = s->rt_ao = s->pc_volume = 0;
#ifdef _WIN32
    if (rich) s->rt_shadows = 80, s->pc_volume = 60, s->rt_ao = 50;
#endif
    s->ao = shadows && !s->rt_ao ? 65 : 0;
    s->sun_shadows = shadows && !s->rt_shadows ? 90 : 0;
    /* night tracks (wet streets, neon and rain appear only where the stage is dark) */
    s->neon_auto = 1;
    s->neon = !look ? 0 : rich ? 82 : 68;
    s->wet = !look ? 0 : rich ? 70 : 55;
    s->pc_rough = !look ? 0 : 45;
    s->rain = photo ? 35 : 0;
    /* camera: no motion blur in the racing presets (it smears at speed) */
    s->speed_blur = 0;
    s->far_blur = photo ? 65 : 0;
    s->lens = photo ? 50 : 0;
    s->pc_clarity = !look ? 0 : 55;
}

/* 1 when the current picture settings are exactly what a preset gives (the menu marks that preset) */
int settings_pc_preset_matches(int preset) {
    if (preset <= PC_CUSTOM || preset >= PC_PRESETS) return 0;
    Settings t = g_settings;
    preset_values(&t, preset);
    for (size_t i = 0; i < sizeof controls / sizeof controls[0]; ++i) {
        size_t off = (size_t)((char*)controls[i].value - (char*)&g_settings);
        if (*(int*)((char*)&t + off) != *controls[i].value) return 0;
    }
    return 1;
}

/* tester logs (render_gl.c): the preset the picture settings match now, and every picture setting as name=value */
int settings_pc_current_preset(void) {
    for (int p = PC_ORIGINAL; p < PC_PRESETS; p++)
        if (settings_pc_preset_matches(p)) return p;
    return PC_CUSTOM;
}

void settings_pc_describe(char* out, size_t n) {
    size_t k = (size_t)snprintf(out, n, "preset=%s", pc_preset_names[settings_pc_current_preset()]);
    for (size_t i = 0; i < sizeof controls / sizeof controls[0] && k < n; ++i)
        k += (size_t)snprintf(out + k, n - k, " %s=%d", controls[i].name, *controls[i].value);
}

void settings_pc_balanced(int restore) { settings_pc_preset(restore ? PC_CUSTOM : PC_BALANCED); }

int settings_pc_fps_valid(int v) {
#if defined(__APPLE__) && !defined(SR_IOS)
    /* macOS (user, 2026-12-17): Auto / 30 / 60 like phones (setting framerate), no in-between pictures: 144 of them
     * a second with TAA full screen kept a MacBook's GPU at ~13 W. An older pc_fps in settings.ini falls back to 0. */
    return v == 0;
#endif
    if (v == 0 || v == PC_FPS_UNLIMITED) return 1;
#if defined(__SWITCH__) || defined(__ANDROID__) || defined(SR_IOS)
    for (int i = 0; settings_pc_fps_presets[i]; i++)
        if (v == settings_pc_fps_presets[i] && v != 30 && v != 60) return 1;
    return 0;
#else
    return v == 45 || (v >= 61 && v <= 360);
#endif
}

const char* settings_framerate_name(int mode) {
    static const char* const names[FR_MODES] = {"60 fps (30 when busy)", "Auto (keep speed)", "30 fps (full speed)"};
    return mode >= 0 && mode < FR_MODES ? names[mode] : "?";
}

float settings_internal_scale(void) { return g_settings.resolution == RES_2X ? 2.0f : g_settings.resolution == RES_1_5X ? 1.5f : g_settings.resolution == RES_1_25X ? 1.25f : g_settings.resolution == RES_0_75X ? 0.75f : g_settings.resolution == RES_0_5X ? 0.5f : 1.0f; }

/* an aspect from 4:3 to 32:9, rounded so the EFB is a whole number of
 * (even) pixels wide: 640 x k */
static float round_aspect(float a) {
    if (!(a >= 4.0f / 3.0f)) a = 4.0f / 3.0f;
    if (a > 32.0f / 9.0f) a = 32.0f / 9.0f;
    float w = floorf(640.0f * a / (4.0f / 3.0f) / 2.0f + 0.5f) * 2.0f;
    return w / 640.0f * (4.0f / 3.0f);
}

/* the shape this machine's own settings and screen ask for */
static float own_display_aspect(void) {
    switch (g_settings.screen) {
    case SCREEN_4_3: return 4.0f / 3.0f;
    /* 16:9 rounded like the fit mode's, so both give the game the same camera aspect (online play) */
    case SCREEN_FIT: return round_aspect(g_window_aspect);
    case SCREEN_WIDE: return round_aspect(16.0f / 9.0f);
    default: return 16.0f / 9.0f;
    }
}

/* of the presented picture, limited by the camera used for game-side visibility */
float settings_display_aspect(void) { return g_fixed_k >= 1.0f ? 4.0f / 3.0f * g_wide_k : own_display_aspect(); }
float settings_wide_k(void) { return g_wide_k; }
/* the camera aspect the game itself uses (game state: the room's in an online session, a recording's in a replay) */
float settings_game_k(void) { return (float)g_aspect_scale; }

/* Projections the game built earlier with another screen setting (Player Entry builds its card view once): the
 * aspect each projection was made with (patches.txt 800645DC), so the renderer can bring an outdated one to the
 * current width (user, 2026-12-06: switching Fit -> 4:3 on the card made every character thin). */
static struct { float built, base, k; } g_proj[16];
static unsigned g_nproj;
void settings_note_projection(double base, double k) {
    float built = (float)(base * k);
    for (unsigned i = 0; i < g_nproj && i < 16; i++)
        if (g_proj[i].built == built && g_proj[i].k == (float)k) return;
    g_proj[g_nproj++ % 16] = (typeof(g_proj[0])){built, (float)base, (float)k};
}
float settings_projection_fix(float built) {  /* factor for P0 (1 = up to date) */
    float now = (float)g_aspect_scale, fix = 1.0f;
    if (!(built > 0.0f)) return 1.0f;
    for (unsigned i = 0; i < g_nproj && i < 16; i++) {
        if (fabsf(g_proj[i].built - built) > 1e-3f * built) continue;
        if (fabsf(g_proj[i].k - now) < 1e-4f) return 1.0f;  /* made with the current setting */
        fix = g_proj[i].k / now;
    }
    return fix;
}

/* the log says what was on, at start-up and after each change in the menu (hardware test reports) */
static void settings_log(const char* when) {
    rt_log("[settings] %sscreen: %s (%.3f), HUD %s, field of view %d%%, fps counter %s, resolution %s, frame rate %s, PC pictures %d/s, "
           "sharpness %d%%, pad in background %s, handheld graphics %s, Chaos Emerald gear %s, ring cap %d, auto spin %s, hold to boost %s",
           when, settings_screen_name(g_settings.screen), settings_display_aspect(),
           g_settings.screen == SCREEN_FIT ? "at the edges" : g_settings.hud_stretch ? "stretched" : "4:3", g_settings.fov, g_settings.show_fps ? "on" : "off",
           settings_resolution_name(g_settings.resolution),
           settings_framerate_name(g_settings.framerate), g_settings.pc_fps,
           g_settings.sharpness, g_settings.pad_background ? "on" : "off", g_settings.handheld_gpu ? "384 MHz" : "system default",
           g_settings.chaos_emerald ? "unlocked" : "as in the save", (int)g_ring_cap, g_settings.auto_spin ? "on" : "off",
           g_settings.boost_hold ? "on" : "off");
}

static void apply_view(void) {
    /* A fixed camera covers the whole supported view. The renderer narrows perspective projection
     * to the local window shape while retaining the wider game-side visibility checks. */
    int wide = g_settings.screen == SCREEN_WIDE || g_settings.screen == SCREEN_FIT;
    float own = wide ? own_display_aspect() / (4.0f / 3.0f) : 1.0f;
    g_wide_k = g_fixed_k >= 1.0f ? fminf(own, g_fixed_k) : own;
    g_aspect_scale = g_fixed_k >= 1.0f ? g_fixed_k : own;
    g_fov_scale = g_settings.fov / 100.0;
}

static void apply(void) {
    apply_view();
    g_ring_cap = g_fixed_ring_cap ? g_fixed_ring_cap : g_settings.ring_cap_999 ? 999 : 100;
    /* #55: the parts of Riders Rebuilt a player can switch one by one. An online room or a recording fixes the
     * rules (g_fixed_ring_cap): there they are the standard set, so every machine plays the same game. */
    int own = !g_fixed_ring_cap;
    g_ring_hold = g_ring_cap == 100 || (own && !g_settings.rings_999) ? 100 : g_ring_cap;
    g_levels45 = g_ring_cap != 100 && g_ring_hold != 100 && (!own || g_settings.levels_45);
    g_keep_level = own && g_settings.keep_level;
    g_ww_no_fall = own && g_settings.ww_no_fall;  /* offline only (an online room / a recording plays the original) */
    /* part of Riders Rebuilt: only with it (an online host / a recording: its value) */
    g_boost_hold = g_fixed_boost_hold >= 0 ? g_fixed_boost_hold : g_settings.boost_hold && g_ring_cap != 100;
    g_ring_replenish = g_fixed_ring_replenish >= 0 ? g_fixed_ring_replenish
                                                   : g_settings.ring_replenish && g_ring_cap != 100;
    platform_set_handheld_gpu(g_settings.handheld_gpu);
}

/* a Steam Deck or another gamescope session (Linux): Steam sets SteamDeck=1, gamescope its display */
int settings_handheld_pc(void) {
    const char* deck = getenv("SteamDeck");
    return (deck && atoi(deck) == 1) || getenv("GAMESCOPE_WAYLAND_DISPLAY") != NULL;
}

void settings_load(void) {
#ifdef _WIN32
    /* Local playtest launcher default. Explicit saved values, including zero, win. */
    const char* skies = getenv("SR_CITY_SKIES");
    if (skies && !strcmp(skies, "1")) g_settings.pc_sky = 100;
#endif
    FILE* f = fopen(platform_settings_path(), "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof line, f)) {
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            int v = atoi(eq + 1);
            if (!strcmp(line, "online_name")) {
                void lan_clean_name(char*, const char*);
                lan_clean_name(g_settings.online_name, eq + 1);
            }
            else if (!strcmp(line, "screen") && v >= 0 && v < SCREEN_MODES) g_settings.screen = v;
            else if (!strcmp(line, "show_fps")) g_settings.show_fps = v != 0;
            else if (!strcmp(line, "perf_auto")) g_settings.perf_auto = v != 0;
            else if (!strcmp(line, "vk_mode") && v >= 0 && v <= 2) g_settings.vk_mode = v;
            else if (!strcmp(line, "vk_off") && v >= 0 && v <= 31) g_settings.vk_off = v;
            else if (!strcmp(line, "hide_connection")) g_settings.hide_connection = v != 0;
            else if (!strcmp(line, "online_cpus")) g_settings.online_cpus = v != 0;
            else if (!strcmp(line, "drop_reports")) g_settings.drop_reports = v != 0;
            else if (!strcmp(line, "resolution") && v >= 0 && v < RES_MODES) g_settings.resolution = v;
            /* a new key: older builds saved "chaos_emerald" as on by default */
            else if (!strcmp(line, "chaos_emerald_shop")) g_settings.chaos_emerald = v != 0;
            else if (!strcmp(line, "fullscreen")) g_settings.fullscreen = v != 0;
            else if (!strcmp(line, "framerate") && v >= 0 && v < FR_MODES) g_settings.framerate = v;
            else if (!strcmp(line, "handheld_gpu")) g_settings.handheld_gpu = v != 0;
            else if (!strcmp(line, "hud_stretch")) g_settings.hud_stretch = v != 0;
            else if (!strcmp(line, "fov") && v >= FOV_MIN && v <= FOV_MAX) g_settings.fov = v;
            else if (!strcmp(line, "pc_scale") && v >= PC_SCALE_MIN) g_settings.pc_scale = v > PC_SCALE_MAX ? PC_SCALE_MAX : v;
            else if (!strcmp(line, "msaa") && (v == 1 || v == 2 || v == 4 || v == 8)) g_settings.msaa = v;
            else if (!strcmp(line, "bloom") && v >= 0 && v <= 100) g_settings.bloom = v;
            else if (!strcmp(line, "grade_bright") && v >= -50 && v <= 50) g_settings.grade_bright = v;
            else if (!strcmp(line, "grade_contrast") && v >= 50 && v <= 150) g_settings.grade_contrast = v;
            else if (!strcmp(line, "grade_sat") && v >= 0 && v <= 200) g_settings.grade_sat = v;
            else if (!strcmp(line, "grade_warm") && v >= -50 && v <= 50) g_settings.grade_warm = v;
            else if (!strcmp(line, "aniso") && (v == 0 || v == 2 || v == 4 || v == 8 || v == 16)) g_settings.aniso = v;
            else if (!strcmp(line, "ao") && v >= 0 && v <= 100) g_settings.ao = v;
            else if (!strcmp(line, "speed_blur") && v >= 0 && v <= 100) g_settings.speed_blur = v;
            else if (!strcmp(line, "sun_rays") && v >= 0 && v <= 100) g_settings.sun_rays = v;
            else if (!strcmp(line, "sun_shadows") && v >= 0 && v <= 100) g_settings.sun_shadows = v;
            else if (!strcmp(line, "sun_pos") && v >= 0 && v <= 3) g_settings.sun_pos = v;
            else if (!strcmp(line, "remaster") && v >= 0 && v <= 100) g_settings.remaster = v;
            else if (!strcmp(line, "haze") && v >= 0 && v <= 100) g_settings.haze = v;
            else if (!strcmp(line, "far_blur") && v >= 0 && v <= 100) g_settings.far_blur = v;
            else if (!strcmp(line, "wet") && v >= 0 && v <= 100) g_settings.wet = v;
            else if (!strcmp(line, "neon") && v >= 0 && v <= 100) g_settings.neon = v;
            else if (!strcmp(line, "neon_all")) g_settings.neon_auto = v == 0;
            else if (!strcmp(line, "lens") && v >= 0 && v <= 100) g_settings.lens = v;
            else if (!strcmp(line, "rain") && v >= 0 && v <= 100) g_settings.rain = v;
            else if (!strcmp(line, "gi") && v >= 0 && v <= 100) g_settings.gi = v;
            else if (!strcmp(line, "auto_exposure") && v >= 0 && v <= 100) g_settings.auto_exposure = v;
            else if (!strcmp(line, "rt_shadows") && v >= 0 && v <= 100) g_settings.rt_shadows = v;
            else if (!strcmp(line, "rt_ao") && v >= 0 && v <= 100) g_settings.rt_ao = v;
            else if (!strcmp(line, "taa")) g_settings.taa = v >= 0 && v <= 4 ? v : 0;
            else if (!strcmp(line, "char_light")) g_settings.char_light = v < 0 ? 0 : v > 2 ? 2 : v;  /* 2 = Modern (PC) */
            else if (!strcmp(line, "pc_hdr")) g_settings.pc_hdr = v == 1;
            else if (!strcmp(line, "pc_white") && v >= 80 && v <= 350) g_settings.pc_white = v;
            else if (!strcmp(line, "pc_reflex")) g_settings.pc_reflex = v == 1;
            else if (!strcmp(line, "pc_sky") && v >= 0 && v <= 100) g_settings.pc_sky = v;
            else if (!strcmp(line, "pc_day_clouds") && v >= 0 && v <= 1) g_settings.pc_day_clouds = v;
            else if (!strcmp(line, "pc_night_stars") && v >= 0 && v <= 1) g_settings.pc_night_stars = v;
            else if (!strcmp(line, "pc_cloud_drift")) g_settings.pc_cloud_drift = v == 1;
            else if (!strcmp(line, "pc_volume") && v >= 0 && v <= 100) g_settings.pc_volume = v;
            else if (!strcmp(line, "pc_scatter") && v >= 0 && v <= 100) g_settings.pc_scatter = v;
            else if (!strcmp(line, "pc_rough") && v >= 0 && v <= 100) g_settings.pc_rough = v;
            else if (!strcmp(line, "pc_galaxy")) g_settings.pc_galaxy = v == 1;
            else if (!strcmp(line, "pc_night_sky") && v >= 10 && v <= 100) g_settings.pc_night_sky = v;
            else if (!strcmp(line, "pc_clarity") && v >= 0 && v <= 100) g_settings.pc_clarity = v;
            else if (!strcmp(line, "pc_effects") && v >= 0 && v <= 100) g_settings.pc_effects = v;
            else if (!strcmp(line, "pc_lights") && v >= 0 && v <= 100) g_settings.pc_lights = v;
            else if (!strncmp(line, "track_light_", 12) && v >= -50 && v <= 50) {
                char* end;
                long stage = strtol(line + 12, &end, 10);
                if (end != line + 12 && !*end && stage >= 0 && stage < 256) g_settings.track_light[stage] = v;
            }
            else if (!strcmp(line, "pc_adapt") && v >= 0 && v <= 2) g_settings.pc_adapt = v;
            else if (!strcmp(line, "pc_sync") && v >= 0 && v <= 2) g_settings.pc_sync = v;
            else if (!strcmp(line, "pc_low_queue")) g_settings.pc_low_queue = v != 0;
            else if (!strcmp(line, "pc_fps") && settings_pc_fps_valid(v)) g_settings.pc_fps = v;
            else if (!strcmp(line, "pad_background")) g_settings.pad_background = v != 0;
            else if (!strcmp(line, "sharpness") && v >= 0 && v <= 100) g_settings.sharpness = v;
            else if (!strcmp(line, "update_check")) g_settings.update_check = v != 0;
            else if (!strcmp(line, "ring_cap_999")) g_settings.ring_cap_999 = v != 0;
            else if (!strcmp(line, "rings_999")) g_settings.rings_999 = v != 0;
            else if (!strcmp(line, "levels_45")) g_settings.levels_45 = v != 0;
            else if (!strcmp(line, "keep_level")) g_settings.keep_level = v != 0;
            else if (!strcmp(line, "ww_no_fall")) g_settings.ww_no_fall = v != 0;
            else if (!strcmp(line, "prize_rings")) g_settings.prize_rings = v != 0;
            else if (!strcmp(line, "story_choose")) g_settings.story_choose = v != 0;
            else if (!strcmp(line, "online_ring_capsules")) g_settings.online_ring_capsules = v != 0;
            else if (!strcmp(line, "shoes_fov") && v >= FOV_MIN && v <= FOV_MAX) g_settings.shoes_fov = v;
            else if (!strcmp(line, "auto_spin")) g_settings.auto_spin = v != 0;
            else if (!strcmp(line, "boost_hold")) g_settings.boost_hold = v != 0;
            else if (!strcmp(line, "ring_replenish")) g_settings.ring_replenish = v != 0;
            else if (!strcmp(line, "super_flight")) g_settings.super_flight = v != 0;
            else if (!strcmp(line, "super_classic")) g_settings.super_classic = v != 0;
            /* Auto Accelerate is on for everyone since 2026-12-11 (user): the old key, saved as 0 by every earlier
             * version whether chosen or not, is no longer read; a choice made from now on is saved under the new key */
            else if (!strcmp(line, "shoes_auto_accel2")) g_settings.shoes_auto_accel = v != 0;
            else if (!strcmp(line, "shoes_plain_drift")) g_settings.shoes_plain_drift = v != 0;
            else if (!strcmp(line, "running_appearance0")) g_settings.running_appearance[0] = (unsigned)v & 0xAA;
            else if (!strcmp(line, "running_appearance1")) g_settings.running_appearance[1] = (unsigned)v & 0xAA;
            else if (!strcmp(line, "running_shoes")) g_settings.running_shoes = v != 0;
            else if (!strcmp(line, "vol_master")) g_settings.vol_master = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(line, "vol_music")) g_settings.vol_music = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(line, "vol_effects")) g_settings.vol_effects = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(line, "vol_voices")) g_settings.vol_voices = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(line, "vol_boost")) g_settings.vol_boost = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(line, "boost_sound")) g_settings.boost_sound = v != 0;
            else if (!strcmp(line, "no_ring_drain")) g_settings.no_ring_drain = v != 0;
            else if (!strcmp(line, "inf_air")) g_settings.inf_air = v != 0;
            else if (!strcmp(line, "inf_rings")) g_settings.inf_rings = v != 0;
            else if (!strcmp(line, "upload_runs")) g_settings.upload_runs = v != 0;
        }
        fclose(f);
    } else if (settings_handheld_pc()) {
        /* first run on a Steam Deck (or under gamescope): fill the screen. gamescope scales the window to
         * the display, so a 4:3 picture got bars (gbatemp report, 2026-11-06) */
        g_settings.screen = SCREEN_FIT;
        g_settings.fullscreen = 1;
    }
    /* Older profiles stored a single sky strength. A zero meant both off. */
    if (!g_settings.pc_sky) g_settings.pc_day_clouds = g_settings.pc_night_stars = 0;
    const char* fr = getenv("SR_FRAMERATE");  /* testing: 0 = 60 fps, 1 = Auto, 2 = 30 fps (not saved unless changed in the menu) */
    if (fr && atoi(fr) >= 0 && atoi(fr) < FR_MODES) g_settings.framerate = atoi(fr);
#if !defined(__SWITCH__) && !defined(__ANDROID__) && !defined(SR_IOS)
    if (getenv("SR_PC_PRESET")) settings_pc_preset(atoi(getenv("SR_PC_PRESET")));
    if (getenv("SR_PC_BALANCED") && atoi(getenv("SR_PC_BALANCED")) == 1) settings_pc_balanced(0);
#endif
    const char* pf = getenv("SR_FPS");  /* testing: the PC picture rate (pc_fps; 0 = the game's, -1 = unlimited) */
    if (pf && settings_pc_fps_valid(atoi(pf))) g_settings.pc_fps = atoi(pf);
    const char* sh = getenv("SR_SHARPNESS");  /* testing: FSR sharpening 0-100 (not saved unless changed in the menu) */
    if (sh && atoi(sh) >= 0 && atoi(sh) <= 100) g_settings.sharpness = atoi(sh);
    /* testing, not saved unless changed in the menu: SR_BLOOM=0-100, SR_GRADE=brightness,contrast,saturation,warmth,
     * SR_RES=0-3 (1x / 1.5x / 2x / 1.25x; Switch and phones) */
    const char* bl = getenv("SR_BLOOM");
    if (bl && atoi(bl) >= 0 && atoi(bl) <= 100) g_settings.bloom = atoi(bl);
    /* testing, not saved unless changed in the menu: SR_ANISO=0/2/4/8/16, SR_AO=0-100 */
    const char* an = getenv("SR_ANISO");
    if (an) g_settings.aniso = atoi(an);
    const char* ao = getenv("SR_AO");
    if (ao && atoi(ao) >= 0 && atoi(ao) <= 100) g_settings.ao = atoi(ao);
    const char* sb = getenv("SR_SPEEDBLUR");  /* testing: speed blur 0-100 */
    if (sb && atoi(sb) >= 0 && atoi(sb) <= 100) g_settings.speed_blur = atoi(sb);
    const char* sr = getenv("SR_SUNRAYS");  /* testing: sun rays 0-100 */
    if (sr && atoi(sr) >= 0 && atoi(sr) <= 100) g_settings.sun_rays = atoi(sr);
    const char* ss = getenv("SR_SUNSHADOWS");  /* testing: sun shadows 0-100 */
    if (ss && atoi(ss) >= 0 && atoi(ss) <= 100) g_settings.sun_shadows = atoi(ss);
    const char* sp = getenv("SR_SUNPOS");  /* testing: 0-3 */
    if (sp && atoi(sp) >= 0 && atoi(sp) <= 3) g_settings.sun_pos = atoi(sp);
    const char* rl = getenv("SR_REMASTER");  /* testing: remaster,haze,far blur (0-100 each) */
    if (rl) sscanf(rl, "%d,%d,%d", &g_settings.remaster, &g_settings.haze, &g_settings.far_blur);
    const char* wt = getenv("SR_WET");  /* testing: wet streets 0-100 */
    if (wt && atoi(wt) >= 0 && atoi(wt) <= 100) g_settings.wet = atoi(wt);
    const char* ne = getenv("SR_NEON");  /* testing: neon night 0-100 */
    if (ne && atoi(ne) >= 0 && atoi(ne) <= 100) g_settings.neon = atoi(ne);
    if (getenv("SR_NEON_ALL")) g_settings.neon_auto = atoi(getenv("SR_NEON_ALL")) == 0;
    const char* ln = getenv("SR_LENS");  /* testing: lens touches 0-100 */
    if (ln && atoi(ln) >= 0 && atoi(ln) <= 100) g_settings.lens = atoi(ln);
    const char* rn = getenv("SR_RAIN");  /* testing: rain 0-100 */
    if (rn && atoi(rn) >= 0 && atoi(rn) <= 100) g_settings.rain = atoi(rn);
    const char* gv = getenv("SR_GI");  /* testing: ray-traced light bounce 0-100 */
    if (gv && atoi(gv) >= 0 && atoi(gv) <= 100) g_settings.gi = atoi(gv);
    const char* ae = getenv("SR_AUTOEXP");  /* testing: automatic exposure 0-100 */
    if (ae && atoi(ae) >= 0 && atoi(ae) <= 100) g_settings.auto_exposure = atoi(ae);
    if (getenv("SR_TAA")) {
        int mode = atoi(getenv("SR_TAA"));
        if (mode >= 0 && mode <= 4) g_settings.taa = mode;
    }
    const char* gr = getenv("SR_GRADE");
    if (gr && *gr)
        sscanf(gr, "%d,%d,%d,%d", &g_settings.grade_bright, &g_settings.grade_contrast, &g_settings.grade_sat,
               &g_settings.grade_warm);
    const char* rs = getenv("SR_RES");
    if (rs && atoi(rs) >= 0 && atoi(rs) < RES_MODES) g_settings.resolution = atoi(rs);
    /* testing, not saved unless changed in the menu: SR_SCREEN=0 or 3 (SCREEN_*), SR_FOV=80-130 */
    const char* sc = getenv("SR_SCREEN");
    if (sc && atoi(sc) >= 0 && atoi(sc) < SCREEN_MODES) g_settings.screen = atoi(sc);
    /* screen options: 4:3, 16:9 and Fit to screen, HUD at the edges in both wide ones (16:9 back 2026-12-12, user:
     * a fixed 16:9 picture for recording on an ultrawide monitor). The removed "16:9 stretched" (2) reads as Fit;
     * the HUD is never stretched */
    if (g_settings.screen == SCREEN_REMOVED_2) g_settings.screen = SCREEN_FIT;
    g_settings.hud_stretch = 0;
    const char* fv = getenv("SR_FOV");
    if (fv && atoi(fv) >= FOV_MIN && atoi(fv) <= FOV_MAX) g_settings.fov = atoi(fv);
    apply();
    settings_log("");
}

void settings_fix_wide_k(float k) {
    g_fixed_k = k >= 1.0f && k <= 8.0f ? k : 0.0f;
    apply_view();
    rt_log("[settings] camera aspect fixed for this run: %.4f (game k %.4f); this screen draws %.4f (EFB width x%.4f)",
           4.0f / 3.0f * (float)g_aspect_scale, (float)g_aspect_scale, 4.0f / 3.0f * g_wide_k, g_wide_k);
}

int settings_wide_k_fixed(void) { return g_fixed_k >= 1.0f; }

void settings_fix_ring_cap(int cap) {
    g_fixed_ring_cap = cap == 100 || cap == 999 ? cap : 0;
    apply();
    rt_log("[settings] ring cap fixed for this run: %d", (int)g_ring_cap);
}

int settings_ring_cap(void) { return g_ring_cap; }
int settings_ring_hold(void) { return g_ring_hold; }
int settings_levels45(void) { return g_levels45; }
int settings_keep_level(void) { return g_keep_level; }
int settings_prize_rings(void) { return !g_fixed_ring_cap && g_settings.prize_rings; }
int settings_story_choose(void) { return !g_fixed_ring_cap && g_settings.story_choose; }  /* offline only */

void settings_fix_boost_hold(int on) {
    g_fixed_boost_hold = on != 0;
    apply();
    rt_log("[settings] hold to boost fixed for this run: %s", g_boost_hold ? "on" : "off");
}

int settings_boost_hold(void) { return g_boost_hold; }

void settings_fix_ring_replenish(int on) {
    g_fixed_ring_replenish = on != 0;
    apply();
    rt_log("[settings] ring replenish fixed for this run: %s", g_ring_replenish ? "on" : "off");
}

int settings_ring_replenish(void) { return g_ring_replenish; }
/* a cheat: never in online play, a recording or a replay (they all run on the game-driven clock) */
int settings_super_flight(void) {
    int ppc_detclock(void);
    if (g_fixed_super_flight >= 0) return g_fixed_super_flight && g_ring_cap != 100;
    return g_settings.super_flight && g_ring_cap != 100 && !ppc_detclock();
}
/* Flight only changes which animation Super Sonic plays, from game state every machine has, so a room can use it
 * as long as every machine uses the same value: the host's (WELCOME) or a recording's. */
int settings_super_flight_setting(void) { return g_settings.super_flight && g_ring_cap != 100; }
void settings_fix_super_flight(int on) {
    g_fixed_super_flight = on != 0;
    rt_log("[settings] Super Sonic flight fixed for this run: %s", on ? "on" : "off");
}
/* Limit Break Super Sonic (super_tuning.h; internally "classic") changes game state: online / recordings use the host's / recorded value */
int settings_super_classic(void) {
    return g_fixed_super_classic >= 0 ? g_fixed_super_classic : g_settings.super_classic;
}
int settings_super_classic_setting(void) { return g_settings.super_classic; }
int settings_legacy_super_balance(void) { return g_legacy_super_balance; }
int settings_super_top_speed_revision(void) { return g_super_top_speed_revision; }
void settings_fix_super_top_speed_revision(int revision) { g_super_top_speed_revision = revision; }
void settings_fix_legacy_super_balance(int on) { g_legacy_super_balance = on != 0; }
int settings_legacy_gear_levels(void) { return g_legacy_gear_levels; }
void settings_fix_legacy_gear_levels(int on) { g_legacy_gear_levels = on != 0; }
int settings_test_ring_thresholds(void) { return g_test_ring_thresholds; }
void settings_fix_test_ring_thresholds(int on) { g_test_ring_thresholds = on != 0; }
void settings_fix_super_classic(int on) {
    g_fixed_super_classic = on != 0;
    rt_log("[settings] Super Sonic: %s for this run", on ? "Limit Break (v0.9.0 numbers)" : "balanced");
}
int settings_inf_air(void) { int ppc_detclock(void); return g_settings.inf_air && !ppc_detclock(); }
int settings_inf_rings(void) { int ppc_detclock(void); return g_settings.inf_rings && !ppc_detclock(); }
int settings_no_ring_drain(void) { int ppc_detclock(void); return g_settings.no_ring_drain && !ppc_detclock(); }
int settings_auto_spin(void) { return g_settings.auto_spin && g_ring_cap != 100; }  /* part of Riders Rebuilt */

void settings_set_window_aspect(float aspect) {
    if (!(aspect > 0.1f) || fabsf(aspect - g_window_aspect) < 0.001f) return;
    g_window_aspect = aspect;
    if (g_settings.screen == SCREEN_FIT) {
        apply_view();
        rt_log("[settings] window aspect %.3f: picture %.3f, EFB width x%.3f", aspect, settings_display_aspect(), g_wide_k);
    }
}

void settings_test_scale(int scale) {  /* SR_SCALEAT (frame_pacing.c): like the Picture page, not saved */
    if (scale < 1 || scale > 4) return;
    g_settings.pc_scale = scale;
    apply();
    settings_log("changed (test): ");
}

void settings_test_screen(int mode) {  /* SR_SCREENAT (frame_pacing.c): like the menu, not saved */
    if (mode < 0 || mode >= SCREEN_MODES) return;
    g_settings.screen = mode;
    apply();
    settings_log("changed (test): ");
}

static void save_file(void);
void settings_apply(void) {
    apply();
    settings_log("changed: ");
    game_mods_apply();
    save_file();
}

void settings_weak_gpu(const char* gpu) {
    const char* e = getenv("SR_PERF_AUTO");  /* test: 0 = never, 1 = as if the chip were weak (render_vk.c) */
    if (g_settings.perf_auto || getenv("SR_RES") || (e && !atoi(e))) return;
    g_settings.perf_auto = 1;
    if (g_settings.resolution == RES_1X) g_settings.resolution = RES_0_75X;
    g_settings.bloom = 0;
    rt_log("[settings] %s is on the weak graphics chip list: resolution %s and glow off, chosen once (Picture page changes them)",
           gpu, settings_resolution_name(g_settings.resolution));
    save_file();
}

void settings_save(void) { save_file(); }

static void save_file(void) {
    FILE* f = fopen(platform_settings_path(), "w");
    if (!f) {
        rt_log("[settings] cannot write %s", platform_settings_path());
        return;
    }
    fprintf(f, "screen=%d\nshow_fps=%d\nresolution=%d\nchaos_emerald_shop=%d\nfullscreen=%d\nframerate=%d\nhandheld_gpu=%d\nhud_stretch=%d\nfov=%d\npc_scale=%d\nmsaa=%d\nbloom=%d\ngrade_bright=%d\ngrade_contrast=%d\ngrade_sat=%d\ngrade_warm=%d\nchar_light=%d\npc_fps=%d\npad_background=%d\nsharpness=%d\nupdate_check=%d\nring_cap_999=%d\nauto_spin=%d\nboost_hold=%d\nring_replenish=%d\nno_ring_drain=%d\nsuper_flight=%d\n",
            g_settings.screen,
            g_settings.show_fps, g_settings.resolution, g_settings.chaos_emerald, g_settings.fullscreen, g_settings.framerate,
            g_settings.handheld_gpu, g_settings.hud_stretch, g_settings.fov, g_settings.pc_scale, g_settings.msaa,
            g_settings.bloom, g_settings.grade_bright, g_settings.grade_contrast, g_settings.grade_sat, g_settings.grade_warm,
            g_settings.char_light, g_settings.pc_fps, g_settings.pad_background, g_settings.sharpness, g_settings.update_check,
            g_settings.ring_cap_999, g_settings.auto_spin, g_settings.boost_hold,
            g_settings.ring_replenish, g_settings.no_ring_drain, g_settings.super_flight);
    fprintf(f, "rings_999=%d\nlevels_45=%d\nkeep_level=%d\nprize_rings=%d\n", g_settings.rings_999, g_settings.levels_45,
            g_settings.keep_level, g_settings.prize_rings);
    fprintf(f, "story_choose=%d\n", g_settings.story_choose);
    fprintf(f, "online_ring_capsules=%d\nshoes_fov=%d\n", g_settings.online_ring_capsules, g_settings.shoes_fov);
    fprintf(f, "super_classic=%d\nperf_auto=%d\nvk_mode=%d\nvk_off=%d\n", g_settings.super_classic, g_settings.perf_auto,
            g_settings.vk_mode, g_settings.vk_off);
    fprintf(f, "shoes_auto_accel2=%d\n", g_settings.shoes_auto_accel);
    fprintf(f, "aniso=%d\nao=%d\nspeed_blur=%d\nsun_rays=%d\nsun_shadows=%d\n", g_settings.aniso, g_settings.ao,
            g_settings.speed_blur, g_settings.sun_rays, g_settings.sun_shadows);
    fprintf(f, "sun_pos=%d\nremaster=%d\nhaze=%d\nfar_blur=%d\nwet=%d\nneon=%d\n", g_settings.sun_pos, g_settings.remaster,
            g_settings.haze, g_settings.far_blur, g_settings.wet, g_settings.neon);
    fprintf(f, "neon_all=%d\nlens=%d\nrain=%d\ngi=%d\nauto_exposure=%d\n", !g_settings.neon_auto, g_settings.lens,
            g_settings.rain, g_settings.gi, g_settings.auto_exposure);
    fprintf(f, "pc_hdr=%d\npc_white=%d\npc_reflex=%d\n", g_settings.pc_hdr, g_settings.pc_white, g_settings.pc_reflex);
    fprintf(f, "pc_sky=%d\n", g_settings.pc_sky);
    fprintf(f, "pc_day_clouds=%d\n", g_settings.pc_day_clouds);
    fprintf(f, "pc_night_stars=%d\n", g_settings.pc_night_stars);
    fprintf(f, "pc_cloud_drift=%d\n", g_settings.pc_cloud_drift);
    fprintf(f, "pc_volume=%d\n", g_settings.pc_volume);
    fprintf(f, "pc_scatter=%d\n", g_settings.pc_scatter);
    fprintf(f, "pc_rough=%d\n", g_settings.pc_rough);
    fprintf(f, "pc_galaxy=%d\n", g_settings.pc_galaxy);
    fprintf(f, "pc_night_sky=%d\n", g_settings.pc_night_sky);
    fprintf(f, "pc_clarity=%d\n", g_settings.pc_clarity);
    fprintf(f, "pc_effects=%d\n", g_settings.pc_effects);
    fprintf(f, "pc_lights=%d\n", g_settings.pc_lights);
    for (int i = 0; i < 256; ++i)
        if (g_settings.track_light[i]) fprintf(f, "track_light_%d=%d\n", i, g_settings.track_light[i]);
    fprintf(f, "pc_adapt=%d\npc_sync=%d\npc_low_queue=%d\n", g_settings.pc_adapt, g_settings.pc_sync, g_settings.pc_low_queue);
    fprintf(f, "taa=%d\nrt_shadows=%d\nrt_ao=%d\n", g_settings.taa, g_settings.rt_shadows, g_settings.rt_ao);
    fprintf(f, "shoes_plain_drift=%d\n", g_settings.shoes_plain_drift);
    for (int i = 0; i < 2; ++i)
        fprintf(f, "running_appearance%d=%u\n", i, g_settings.running_appearance[i]);
    fprintf(f, "running_shoes=%d\n", g_settings.running_shoes);
    fprintf(f, "vol_master=%d\nvol_music=%d\nvol_effects=%d\nvol_voices=%d\nvol_boost=%d\nboost_sound=%d\n", g_settings.vol_master,
            g_settings.vol_music, g_settings.vol_effects, g_settings.vol_voices, g_settings.vol_boost, g_settings.boost_sound);
    fprintf(f, "hide_connection=%d\n", g_settings.hide_connection);
    fprintf(f, "inf_air=%d\ninf_rings=%d\n", g_settings.inf_air, g_settings.inf_rings);
    fprintf(f, "ww_no_fall=%d\n", g_settings.ww_no_fall);
    fprintf(f, "upload_runs=%d\n", g_settings.upload_runs);
    fprintf(f, "online_cpus=%d\n", g_settings.online_cpus);
    fprintf(f, "drop_reports=%d\n", g_settings.drop_reports);
    fprintf(f, "online_name=%s\n", g_settings.online_name);
    fclose(f);
}
