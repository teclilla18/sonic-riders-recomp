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
                       .chat_box = 1, .vol_master = 100, .vol_music = 100, .vol_effects = 100, .vol_voices = 100, .vol_boost = 75, .boost_sound = 0,
                       .online_cpus = 1, .shoes_auto_accel = 1, .neon_auto = 1, .rings_999 = 1, .levels_45 = 1, .prize_rings = 1, .ww_no_fall = 1, .turb_button = 0,
                       .online_ring_capsules = 1, .fair_capsules = 1, .item_capsules = 1, .items_cpu = 1, .shoes_fov = 120, .running_shoes = 1, .pc_night_sky = 35, .pc_galaxy = 1, .pc_day_clouds = 1, .pc_night_stars = 1,
                       .emerald_boost_25 = 1, .emerald_start_60 = 1, .lb_speed = 1, .lb_hold = 1, .lb_rings = 1, .lb_cost = 1, .auto_update = 1};
volatile int g_ring_hold = 999;  /* patches.txt: the most rings a racer holds (g_ring_cap unless "999 rings" is off) */
volatile int g_keep_level;       /* patches.txt: the game's level-down checks are skipped */
volatile int g_ww_no_fall;       /* cheats.c: a player going the wrong way never falls and gets no turn-around sign */
static int g_levels45 = 1;
volatile int g_ring_cap = 999;  /* patches.txt: the most rings a racer holds */
static int g_fixed_ring_cap;    /* settings_fix_ring_cap, 0 = the setting's */
static int g_boost_hold;        /* Hold to boost in effect */
static int g_fixed_boost_hold = -1;  /* settings_fix_boost_hold, -1 = the setting's */
static int g_ring_replenish;    /* Ring Replenish in effect */
static int g_turb_button;       /* Turbulence by button in effect */
static int g_fixed_turb_button = -1;  /* settings_fix_turb_button, -1 = the setting's */
static int g_fixed_cpu_level = -1;    /* settings_fix_cpu_level, -1 = the setting's */
static int g_fixed_one_tap = -1;      /* settings_fix_one_tap_grind: a mask of racers, -1 = the setting's */
static int g_fixed_ring_replenish = -1;  /* settings_fix_ring_replenish, -1 = the setting's */
static int g_fixed_super_classic = -1;   /* settings_fix_super_classic: an online room's (the host's) or a recording's */
static int g_fixed_super_opts = -1;      /* settings_fix_super_opts: the same for the SUPER_OPT_* byte */
static int g_running_gear_stats = 1;    /* settings_fix_running_gear_stats */
static int g_emerald_tuning_online = 1;  /* settings_fix_emerald_tuning_online */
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
    "Custom", "Original", "Low", "Medium", "High", "Ultra"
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

/* ---- Quality groups and presets (2026-12-18; user: the presets did not make sense next to other games). Laid out
 * like the graphics menus of current PC games (the model looked at: an Unreal Engine 5 game's Shadows / Global
 * illumination / Reflections / Post-processing / Effects ... each Low to Epic, plus an upscaler): every group is one
 * choice of level, each level sets the group's underlying sliders (still open under Advanced), and a preset is one
 * level for every group. Levels were set from the one-option-at-a-time audit (build/audit): a level must change the
 * picture where it applies and cost more than the one below it. ---- */
static const char* const k_levels5[] = {"Off", "Low", "Medium", "High", "Ultra"};
static const char* const k_tex[] = {"Original", "8x", "16x"};
static const char* const k_onoff[] = {"Off", "On"};
static const struct { const char* name; int levels; const char* const* names; const char* tip; } k_groups[PG_GROUPS] = {
    {"Texture filtering", 3, k_tex, "Keeps the road and walls sharp into the distance instead of blurry. Cost: very low."},
    {"Shadows", 5, k_levels5, "The sun casts shadows from buildings, racers and the track. Low and Medium trace them on the "
        "screen; High and Ultra use ray tracing (Windows, any modern card). Cost: medium, Ultra high."},
    {"Ambient occlusion", 5, k_levels5, "Soft shade where things meet: under racers, in corners, between buildings. "
        "High and Ultra are ray traced (Windows). Cost: low to medium."},
    {"Global illumination", 4, k_levels5, "Light bounces off bright walls and the road onto what is near them. Cost: medium."},
    {"Lighting", 4, k_levels5, "Film-style light as in modern remasters, eyes adjusting to bright and dark, modern light on "
        "the racers and lit city windows and signs. Cost: low."},
    {"Volumetric light", 5, k_levels5, "Sun rays, light scattering in the air and haze in the distance; Ultra adds sunbeams "
        "cut by the buildings (needs Shadows on High or Ultra). Cost: low, Ultra medium."},
    {"Reflections", 4, k_levels5, "Wet streets that mirror the city, and glowing neon. Night tracks only, unless \"On day tracks too\" below is on. Cost: low."},
    {"Bloom", 4, k_levels5, "A soft glow round bright lights, signs and boosts. Cost: low."},
    {"Sky", 2, k_onoff, "High-detail skies: moving clouds over Metal City, stars and the Milky Way at night. Cost: none."},
    {"Speed lines", 4, k_levels5, "Streaks of light at the sides of the screen at high speed, stronger while boosting; ripples on wet roads when it rains. Cost: very low."},
    {"Motion blur", 4, k_levels5, "The edges of the picture streak at high speed. Off in every preset: a matter of taste. Cost: low."},
};
const char* settings_pc_group_name(int g) { return g >= 0 && g < PG_GROUPS ? k_groups[g].name : ""; }
const char* settings_pc_group_tip(int g) { return g >= 0 && g < PG_GROUPS ? k_groups[g].tip : ""; }
int settings_pc_group_levels(int g) { return g >= 0 && g < PG_GROUPS ? k_groups[g].levels : 0; }
const char* settings_pc_group_level_name(int g, int l) {
    return g >= 0 && g < PG_GROUPS && l >= 0 && l < k_groups[g].levels ? k_groups[g].names[l] : "Custom";
}
#define LV(...) ((const int[]){__VA_ARGS__})[l]
static void pc_group_values(Settings* s, int g, int l) {
    if (g < 0 || g >= PG_GROUPS || l < 0 || l >= k_groups[g].levels) return;
#ifdef _WIN32
    const int rays = 1;   /* hardware ray tracing through the Windows graphics module */
#else
    const int rays = 0;
#endif
    switch (g) {
    case PG_TEXTURES: s->aniso = LV(0, 8, 16); break;
    case PG_SHADOWS:
        s->sun_pos = 0;  /* the stage's own sun: the low sun put whole streets in shade and glared when ahead (user, 2026-12-18) */
        /* High and Ultra add ray-traced shadows to the screen-traced ones: alone they read weaker than Medium (audit) */
        /* 2026-12-22: High and Ultra took 11 to 16 of 255 off whole scenes (both kinds of shadow on the same ground) */
        s->sun_shadows = rays ? LV(0, 50, 75, 70, 75) : LV(0, 50, 75, 90, 100);
        s->rt_shadows = rays ? LV(0, 0, 0, 30, 45) : 0;
        break;
    case PG_AO:
        /* every level shades more than the one below (frozen-frame audit, 2026-12-22: ray tracing alone at High and
         * Ultra shaded less than the screen-traced Medium, and Medium at 70 took a tenth of the picture's light) */
        s->ao = rays ? LV(0, 25, 45, 20, 25) : LV(0, 25, 45, 60, 75);
        s->rt_ao = rays ? LV(0, 0, 0, 35, 48) : 0;  /* 85 greyed whole building fronts */
        break;
    case PG_GI: s->gi = LV(0, 30, 50, 75); break;
    case PG_LIGHT:
        s->remaster = LV(0, 45, 55, 72); s->auto_exposure = LV(0, 50, 50, 50);  /* without the eye adjusting, Remaster light washes daylight out */ s->char_light = LV(0, 1, 2, 2);
        s->pc_lights = LV(0, 40, 60, 80); s->pc_clarity = LV(0, 40, 55, 55);
        break;
    case PG_VOLUME:
        s->sun_rays = LV(0, 30, 40, 55, 55); s->pc_scatter = LV(0, 0, 35, 50, 50); s->haze = LV(0, 10, 15, 20, 20);  /* more haze washed the colours out */
        s->pc_volume = rays ? LV(0, 0, 0, 0, 60) : 0;
        break;
    case PG_REFLECT:  /* never touches neon_auto: the level must stay adjustable with "Extra details everywhere" on */
        s->wet = LV(0, 40, 55, 70); s->pc_rough = LV(0, 30, 45, 45); s->neon = LV(0, 50, 68, 82);
        break;
    case PG_BLOOM: s->bloom = LV(0, 25, 40, 55); break;
    case PG_SKY:
        s->pc_sky = l ? 100 : 0;
        s->pc_day_clouds = s->pc_cloud_drift = s->pc_night_stars = s->pc_galaxy = l;
        if (l && s->pc_night_sky < 10) s->pc_night_sky = 40;
        break;
    case PG_EFFECTS: s->pc_effects = LV(0, 30, 45, 60); break;
    case PG_MOTION: s->speed_blur = LV(0, 30, 50, 75); break;
    }
}
#undef LV
void settings_pc_group_set(int g, int l) {
    pc_group_values(&g_settings, g, l);
#ifdef _WIN32
    /* Volumetric light on Ultra is sunbeams cut by ray-traced shadows: the two levels move together */
    if (g == PG_VOLUME && l == 4 && settings_pc_group_get(PG_SHADOWS) < 3) pc_group_values(&g_settings, PG_SHADOWS, 3);
    if (g == PG_SHADOWS && l < 3 && g_settings.pc_volume > 0) pc_group_values(&g_settings, PG_VOLUME, 3);
#endif
}
int settings_pc_group_get(int g) {
    /* the sky is off at blend 0 whatever its parts say (a fresh settings file has them on: the row read "Custom") */
    if (g == PG_SKY && g_settings.pc_sky == 0) return 0;
    for (int l = 0; l < settings_pc_group_levels(g); l++) {
        Settings t = g_settings;
        pc_group_values(&t, g, l);
        if (!memcmp(&t, &g_settings, sizeof t)) return l;
    }
    return -1;
}

/* The presets. Each step up costs more and looks better (measured: docs/notes/picture-presets.md):
 *   Original - the game as it was at 2x, nothing added.
 *   Low      - for weak graphics cards: drawn at 1x and sharpened, only the nearly free upgrades.
 *   Medium   - full size with FSR / DLSS smoothing, modern lighting, bloom, light in the air, night reflections.
 *   High     - Medium plus sun shadows, ambient occlusion and light bouncing off walls. The recommended one.
 *   Ultra    - ray-traced shadows and occlusion, sunbeams, everything at its highest. */
static void preset_values(Settings* s, int preset) {
    static const int levels[PC_PRESETS][PG_GROUPS] = {
        /*             tex shad ao gi light vol refl bloom sky fx motion */
        [PC_ORIGINAL]    = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        [PC_PERFORMANCE] = {2, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0},
        [PC_BALANCED]    = {2, 0, 1, 0, 2, 2, 2, 2, 1, 2, 0},
        [PC_HIGH]        = {2, 2, 2, 2, 3, 3, 2, 2, 1, 2, 0},
        [PC_ULTRA]       = {2, 4, 4, 3, 3, 4, 3, 3, 1, 3, 0},
    };
    if (preset <= PC_CUSTOM || preset >= PC_PRESETS) return;
    int original = preset == PC_ORIGINAL, low = preset == PC_PERFORMANCE;
    /* the frame rate is the player's own choice: a preset leaves it as it is (user, 2026-12-24) */
    s->pc_scale = low ? 1 : 2;
    s->msaa = 1;
    /* upscaling: none on Original and Low; the others keep DLSS when it was chosen (RTX cards), otherwise FSR 3.1
     * (the game's own temporal upscale without the Windows graphics module) */
    s->taa = original || low ? 0 : s->taa == 3 ? 3 : 4;
    s->pc_adapt = original ? 0 : 1;
    s->sharpness = original ? 0 : low ? 40 : 30;
    s->grade_bright = s->grade_warm = 0;
    s->grade_sat = original ? 100 : 112;
    s->grade_contrast = original ? 100 : 104;
    /* depth of field, lens, rain and "on day tracks too" are a matter of taste: a preset leaves them as they are */
    for (int g = 0; g < PG_GROUPS; g++) pc_group_values(s, g, levels[preset][g]);
}

/* SR_AUDIT (render_gl.c, testing): set one picture control by its settings.ini name; "preset" picks a preset,
 * "group<N>" a quality group's level. Not saved. Returns 0 for an unknown name. */
int settings_test_set(const char* key, int v) {
    if (!strcmp(key, "preset")) { preset_values(&g_settings, v); return 1; }
    if (!strncmp(key, "group", 5)) { pc_group_values(&g_settings, atoi(key + 5), v); return 1; }
    if (!strcmp(key, "neon_all")) { g_settings.neon_auto = !v; return 1; }
    for (size_t i = 0; i < sizeof controls / sizeof controls[0]; ++i)
        if (!strcmp(key, controls[i].name)) { *controls[i].value = v; return 1; }
    return 0;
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
/* where the game's picture ends at the right, as a part of the menu overlay's width (16:9 in the middle of the window):
 * 1 = at or past the overlay's edge, less = a black bar is there (4:3 on a wide screen) */
float settings_picture_right(void) {
    const float window = g_window_aspect, picture = settings_display_aspect();
    const float part = (picture < window ? picture : window) / (window < 16.0f / 9.0f ? window : 16.0f / 9.0f);
    return part < 1.0f ? 0.5f + part * 0.5f : 1.0f;
}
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
    /* its own option, not a part of the Riders Rebuilt rules; off: the game's automatic entry */
    g_turb_button = g_fixed_turb_button >= 0 ? g_fixed_turb_button : g_settings.turb_button;
    platform_set_handheld_gpu(g_settings.handheld_gpu);
}

/* a Steam Deck or another gamescope session (Linux): Steam sets SteamDeck=1, gamescope its display */
int settings_handheld_pc(void) {
    const char* deck = getenv("SteamDeck");
    return (deck && atoi(deck) == 1) || getenv("GAMESCOPE_WAYLAND_DISPLAY") != NULL;
}

void settings_load(void) {
#ifdef _WIN32
    /* Apply before loading the profile so an explicit zero still wins. */
    g_settings.pc_sky = 100;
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
            else if (!strcmp(line, "pic_test") && v >= 0 && v <= 7) g_settings.pic_test = v;
            else if (!strcmp(line, "hide_connection")) g_settings.hide_connection = v != 0;
            else if (!strcmp(line, "online_cpus")) g_settings.online_cpus = v != 0;
            else if (!strcmp(line, "drop_reports")) g_settings.drop_reports = v != 0;
            else if (!strcmp(line, "resolution") && v >= 0 && v < RES_MODES) g_settings.resolution = v;
            /* a new key: older builds saved "chaos_emerald" as on by default */
            else if (!strcmp(line, "chaos_emerald_shop")) g_settings.chaos_emerald = v != 0;
            else if (!strcmp(line, "fullscreen")) g_settings.fullscreen = v < 0 || v >= FS_MODES ? FS_BORDERLESS : v;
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
            else if (!strcmp(line, "auto_update")) g_settings.auto_update = v != 0;
            else if (!strcmp(line, "ring_cap_999")) g_settings.ring_cap_999 = v != 0;
            else if (!strcmp(line, "rings_999")) g_settings.rings_999 = v != 0;
            else if (!strcmp(line, "levels_45")) g_settings.levels_45 = v != 0;
            else if (!strcmp(line, "keep_level")) g_settings.keep_level = v != 0;
            else if (!strcmp(line, "ww_no_fall")) g_settings.ww_no_fall = v != 0;
            /* "turb_button" up to v0.16.4: on by default, and saved as on for everyone. It is off by default since (maintainer,
             * 2026-12-28), so that line is not read any more: who wants it switches it on again once */
            else if (!strcmp(line, "turbulence_y")) g_settings.turb_button = v != 0;
            else if (!strcmp(line, "cpu_level")) g_settings.cpu_level = v < 0 || v > 3 ? 0 : v;
            else if (!strcmp(line, "chat_box")) g_settings.chat_box = v != 0;
            else if (!strcmp(line, "one_tap_grind")) g_settings.one_tap_grind = v != 0;
            else if (!strcmp(line, "prize_rings")) g_settings.prize_rings = v != 0;
            else if (!strcmp(line, "story_choose")) g_settings.story_choose = v != 0;
            else if (!strcmp(line, "online_ring_capsules")) g_settings.online_ring_capsules = v != 0;
            else if (!strcmp(line, "item_capsules")) g_settings.item_capsules = v != 0;
            else if (!strcmp(line, "items_cpu")) g_settings.items_cpu = v != 0;
            else if (!strcmp(line, "items_story")) g_settings.items_story = v != 0;
            else if (!strcmp(line, "items_gp")) g_settings.items_gp = v != 0;
            else if (!strcmp(line, "fair_capsules")) g_settings.fair_capsules = v != 0;
            else if (!strcmp(line, "shoes_fov") && v >= FOV_MIN && v <= FOV_MAX) g_settings.shoes_fov = v;
            else if (!strcmp(line, "auto_spin")) g_settings.auto_spin = v != 0;
            else if (!strcmp(line, "boost_hold")) g_settings.boost_hold = v != 0;
            else if (!strcmp(line, "ring_replenish")) g_settings.ring_replenish = v != 0;
            else if (!strcmp(line, "super_flight")) g_settings.super_flight = v != 0;
            else if (!strcmp(line, "super_classic")) g_settings.super_classic = v != 0;
            else if (!strcmp(line, "emerald_boost_25")) g_settings.emerald_boost_25 = v != 0;
            else if (!strcmp(line, "emerald_start_60")) g_settings.emerald_start_60 = v != 0;
            else if (!strcmp(line, "lb_speed")) g_settings.lb_speed = v != 0;
            else if (!strcmp(line, "lb_hold")) g_settings.lb_hold = v != 0;
            else if (!strcmp(line, "lb_rings")) g_settings.lb_rings = v != 0;
            else if (!strcmp(line, "lb_cost")) g_settings.lb_cost = v != 0;
            /* Auto Accelerate is on for everyone since 2026-12-11 (user): the old key, saved as 0 by every earlier
             * version whether chosen or not, is no longer read; a choice made from now on is saved under the new key */
            else if (!strcmp(line, "shoes_auto_accel2")) g_settings.shoes_auto_accel = v != 0;
            else if (!strcmp(line, "shoes_plain_drift")) g_settings.shoes_plain_drift = v != 0;
            else if (!strcmp(line, "running_appearance0")) g_settings.running_appearance[0] = (unsigned)v & 0xFF;
            else if (!strcmp(line, "running_appearance1")) g_settings.running_appearance[1] = (unsigned)v & 0xFF;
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
        g_settings.fullscreen = FS_BORDERLESS;
    }
    /* Older profiles stored a single sky strength. A zero meant both off. */
    if (!g_settings.pc_sky) g_settings.pc_day_clouds = g_settings.pc_night_stars = 0;
    const char* fr = getenv("SR_FRAMERATE");  /* testing: 0 = 60 fps, 1 = Auto, 2 = 30 fps (not saved unless changed in the menu) */
    if (fr && atoi(fr) >= 0 && atoi(fr) < FR_MODES) g_settings.framerate = atoi(fr);
#if !defined(__SWITCH__) && !defined(__ANDROID__) && !defined(SR_IOS)
    if (getenv("SR_PC_PRESET")) settings_pc_preset(atoi(getenv("SR_PC_PRESET")));
    for (const char* e = getenv("SR_PC_GROUP"); e && *e; ) {  /* tests: "group:level,..." on top of the preset */
        int g = 0, l = 0;
        if (sscanf(e, "%d:%d", &g, &l) == 2) settings_pc_group_set(g, l);
        e = strchr(e, ','); if (e) e++;
    }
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

void settings_release_online_rules(void) {
    g_fixed_k = 0;
    g_fixed_ring_cap = 0;
    g_fixed_boost_hold = g_fixed_ring_replenish = g_fixed_turb_button = g_fixed_one_tap = g_fixed_cpu_level = -1;
    g_fixed_super_flight = g_fixed_super_classic = g_fixed_super_opts = -1;
    g_emerald_tuning_online = 1;
    g_running_gear_stats = 1;
    apply();
}

int settings_ring_cap(void) { return g_ring_cap; }
int settings_ring_hold(void) { return g_ring_hold; }
int settings_levels45(void) { return g_levels45; }
int settings_keep_level(void) { return g_keep_level; }
int settings_prize_rings(void) { return !g_fixed_ring_cap && g_settings.prize_rings; }
int settings_story_choose(void) { return !g_fixed_ring_cap && g_settings.story_choose; }  /* offline; in a room netplay_story_together decides */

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

void settings_fix_turb_button(int on) {
    g_fixed_turb_button = on != 0;
    apply();
    rt_log("[settings] turbulence by button fixed for this run: %s", g_turb_button ? "on" : "off");
}

int settings_turb_button(void) { return g_turb_button; }

void settings_fix_cpu_level(int level) {
    if (level < 0) { g_fixed_cpu_level = -1; return; }
    g_fixed_cpu_level = level > 3 ? 0 : level;
    rt_log("[settings] computer racers fixed for this run: %d", g_fixed_cpu_level);
}

int settings_cpu_level_fixed(void) { return g_fixed_cpu_level >= 0; }
int settings_cpu_level(void) {
    static int test = -2;  /* SR_CPU_LEVEL=0..3 (tests): this machine's own choice, instead of the setting */
    if (test == -2) test = getenv("SR_CPU_LEVEL") ? atoi(getenv("SR_CPU_LEVEL")) : -1;
    return g_fixed_cpu_level >= 0 ? g_fixed_cpu_level : test >= 0 && test <= 3 ? test : g_settings.cpu_level;
}

void settings_fix_one_tap_grind(unsigned mask) {
    g_fixed_one_tap = (int)(mask & 0xFFu);
    rt_log("[settings] one-tap grind fixed for this run: racers %02X", g_fixed_one_tap);
}

unsigned settings_one_tap_grind(void) {
    return g_fixed_one_tap >= 0 ? (unsigned)g_fixed_one_tap : g_settings.one_tap_grind ? 0xFFu : 0u;
}
/* never in online play, a recording or a replay with this machine's own value */
int netplay_cheats_ok(void);
int settings_super_flight(void) {
    if (g_fixed_super_flight >= 0) return g_fixed_super_flight && g_ring_cap != 100;
    return g_settings.super_flight && g_ring_cap != 100 && netplay_cheats_ok();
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
    return g_fixed_super_classic >= 0 ? g_fixed_super_classic : settings_super_classic_setting();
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
/* The Chaos Emerald options byte (settings.h SUPER_OPT_*): game state, so a room / recording fixes it like Limit Break */
unsigned settings_super_opts_setting(void) {
    return (g_settings.emerald_boost_25 ? SUPER_OPT_BOOST_25 : 0u) | (g_settings.lb_speed ? SUPER_OPT_LB_SPEED : 0u) |
           (g_settings.lb_hold ? SUPER_OPT_LB_HOLD : 0u) | (g_settings.lb_rings ? SUPER_OPT_LB_RINGS : 0u) |
           (g_settings.lb_cost ? SUPER_OPT_LB_COST : 0u) | (g_settings.emerald_start_60 ? SUPER_OPT_START_60 : 0u);
}
unsigned settings_super_opts(void) {
    return g_fixed_super_opts >= 0 ? (unsigned)g_fixed_super_opts : settings_super_opts_setting();
}
void settings_fix_super_opts(unsigned opts) {
    g_fixed_super_opts = (int)(opts & SUPER_OPT_ALL);
    rt_log("[settings] Chaos Emerald options for this run: 25-ring boost %s, 60-ring start %s, Limit Break parts: speed %s, "
           "held boost %s, ring rewards %s, boost cost %s", opts & SUPER_OPT_BOOST_25 ? "on" : "off",
           opts & SUPER_OPT_START_60 ? "on" : "off", opts & SUPER_OPT_LB_SPEED ? "on" : "off",
           opts & SUPER_OPT_LB_HOLD ? "on" : "off", opts & SUPER_OPT_LB_RINGS ? "on" : "off",
           opts & SUPER_OPT_LB_COST ? "on" : "off");
}
int settings_emerald_boost_25(void) { return (settings_super_opts() & SUPER_OPT_BOOST_25) != 0; }
int settings_emerald_start_60(void) { return (settings_super_opts() & SUPER_OPT_START_60) != 0 && g_ring_cap != 100; }
int settings_limit_break(unsigned part) { return settings_super_classic() && (settings_super_opts() & part) != 0; }
int settings_running_gear_stats(void) { return g_running_gear_stats; }
void settings_fix_running_gear_stats(int on) { g_running_gear_stats = on != 0; }
int settings_emerald_tuning_online(void) { return g_emerald_tuning_online; }
void settings_fix_emerald_tuning_online(int on) { g_emerald_tuning_online = on != 0; }
int settings_inf_air(void) { return g_settings.inf_air && netplay_cheats_ok(); }
int settings_inf_rings(void) { return g_settings.inf_rings && netplay_cheats_ok(); }
int settings_no_ring_drain(void) { return g_settings.no_ring_drain && netplay_cheats_ok(); }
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

static int g_weak_gpu;
int settings_gpu_is_weak(void) { return g_weak_gpu; }  /* rooms: the light tracks (netplay.c full_stage_able) */
void settings_gpu_light_tracks(void) { g_weak_gpu = 1; }
void settings_weak_gpu(const char* gpu) {
    g_weak_gpu = 1;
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
    fprintf(f, "auto_update=%d\n", g_settings.auto_update);
    fprintf(f, "online_ring_capsules=%d\nshoes_fov=%d\n", g_settings.online_ring_capsules, g_settings.shoes_fov);
    fprintf(f, "fair_capsules=%d\nitem_capsules=%d\n", g_settings.fair_capsules, g_settings.item_capsules);
    fprintf(f, "items_cpu=%d\nitems_story=%d\nitems_gp=%d\n", g_settings.items_cpu, g_settings.items_story, g_settings.items_gp);
    fprintf(f, "super_classic=%d\nperf_auto=%d\nvk_mode=%d\nvk_off=%d\n", g_settings.super_classic, g_settings.perf_auto,
            g_settings.vk_mode, g_settings.vk_off);
    if (g_settings.pic_test) fprintf(f, "pic_test=%d\n", g_settings.pic_test);
    fprintf(f, "emerald_boost_25=%d\nlb_speed=%d\nlb_hold=%d\nlb_rings=%d\nlb_cost=%d\n", g_settings.emerald_boost_25,
            g_settings.lb_speed, g_settings.lb_hold, g_settings.lb_rings, g_settings.lb_cost);
    fprintf(f, "emerald_start_60=%d\n", g_settings.emerald_start_60);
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
    fprintf(f, "turbulence_y=%d\n", g_settings.turb_button);
    fprintf(f, "one_tap_grind=%d\n", g_settings.one_tap_grind);
    fprintf(f, "chat_box=%d\n", g_settings.chat_box);
    fprintf(f, "cpu_level=%d\n", g_settings.cpu_level);
    fprintf(f, "upload_runs=%d\n", g_settings.upload_runs);
    fprintf(f, "online_cpus=%d\n", g_settings.online_cpus);
    fprintf(f, "drop_reports=%d\n", g_settings.drop_reports);
    fprintf(f, "online_name=%s\n", g_settings.online_name);
    fclose(f);
}
