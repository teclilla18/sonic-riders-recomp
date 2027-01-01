/* User options (the hold-Minus menu, overlay.c), saved as settings.ini next to the memory card. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* SCREEN_FIT: the window's (or screen's) aspect, 4:3 to 32:9, with a wider picture (not stretched) */
/* SCREEN_WIDE: a fixed 16:9 picture, HUD at its edges. 2 was "16:9 stretched" (removed 2026-11-06): a saved 2 reads as SCREEN_FIT */
enum { SCREEN_4_3, SCREEN_WIDE, SCREEN_REMOVED_2, SCREEN_FIT, SCREEN_MODES };
/* PC window modes (setting fullscreen; older builds saved 0/1, and read any non-zero value as fullscreen) */
enum { FS_WINDOW, FS_BORDERLESS, FS_EXCLUSIVE, FS_MODES };

typedef struct Settings {
    int screen;    /* SCREEN_*: 4:3 letterboxed, 16:9 widescreen (patched cameras), 16:9 stretched, fit window */
    int show_fps;  /* frame counter in the corner */
    int resolution;  /* RES_*: internal resolution of the Switch renderer (the PC build keeps 2x) */
    int chaos_emerald;  /* the Chaos Emerald gear (Super Sonic) is unlocked; nothing else is (gx_render.c) */
    int fullscreen;     /* PC: FS_* window mode (F11 / Alt+Enter toggles window <-> borderless); unused on the Switch */
    int framerate;      /* FR_*: what happens when a frame takes longer than a 60 Hz retrace (frame_pacing.c) */
    int handheld_gpu;   /* Switch: Nintendo's 384 MHz handheld GPU configuration (platform_set_handheld_gpu) */
    int hud_stretch;    /* SCREEN_WIDE: 2D (HUD, menus) stretched to the width instead of 4:3 in the middle;
                           SCREEN_FIT always moves the HUD to the screen edges */
    int fov;            /* field of view in percent of the game's (FOV_MIN..FOV_MAX, 100 = original) */
    int pc_scale;       /* PC: internal resolution, 1-4 x 640x528 (2 = the old fixed 2x) */
    int msaa;           /* PC: anti-aliasing samples per pixel, 1 (off), 2, 4 or 8 */
    /* PC: bloom and colour grading of the 3D picture (render_gl.c post_process; the HUD is drawn after it) */
    int bloom;          /* glow strength in percent, 0 (off)..100 */
    int grade_bright;   /* brightness -50..50 (0 = as is) */
    int grade_contrast; /* contrast in percent, 50..150 (100 = as is) */
    int grade_sat;      /* saturation in percent, 0..200 (100 = as is) */
    int grade_warm;     /* warmth -50 (cooler, bluer)..50 (warmer, redder) */
    int char_light;     /* PC: 1 = lighting of lit 3D draws per pixel (gx.frag PERPIXEL_LIGHT), 0 = per vertex */
    int pc_fps;         /* PC: pictures per second, with in-between pictures (render_gl.c): 0 = the game's own
                           (60, or 30 in its 30 fps mode), PC_FPS_UNLIMITED, 45, or a 61 to 360 fps cap */
    int pad_background; /* PC: controllers keep working while the window is not focused (SDL hint) */
    int sharpness;      /* PC: FSR 1 RCAS sharpening of the final picture in percent, 0 (off)..100 */
    int update_check;   /* PC: ask GitHub at start-up whether a newer release exists (update_check.c) */
    int ring_cap_999;   /* races: a racer holds up to 999 rings (default) instead of the original 100
                           (g_ring_cap, read by the cap checks in config/GXEE8P/patches.txt) */
    int auto_spin;      /* races: the port turns the stick in the game's spin scenes (auto_spin.c, #23) */
    int boost_hold;     /* races: a boost lasts while B (or X) is held, taking air (boost_hold.c) */
    int ring_replenish; /* races: Super Sonic gains rings where others gain air (game_levels.c) */
    int super_classic;  /* Classic Super Sonic: v0.9.0 numbers (super_tuning.h); off = balanced; host selects for online */
    int super_flight;   /* Super Sonic and Super Shadow fly off his board (super_flight.c); off by default, host selects for online */
    int no_ring_drain;  /* cheat: a player's Super Sonic never loses rings (game_levels.c); off online */
    int inf_air;        /* cheat: a player's air tank stays full (cheats.c); off online */
    int inf_rings;      /* cheat: a player's rings stay at the most they can hold (cheats.c); off online */
    int online_cpus;     /* online races: 1 = CPU racers fill the empty places (the host's choice applies to the room) */
    int hide_connection; /* online races: 1 = no connection indicator (signal bars, ping, input delay); 0 = shown */
    int drop_reports;   /* races: save a short report when the frame rate drops (drop_report.c), on by default */
    int shoes_auto_accel; /* Sonic's Shoes: 1 = he runs on his own (classic Riders), 0 = the stick sets his pace */
    int running_shoes;  /* 1 = every character's Running Shoes gear exists (running_shoes.c); used from the next start */
    int shoes_plain_drift; /* Sonic's Shoes: 1 = no custom drift animation (picture only; default 0 = shown) */
    int vol_master, vol_music, vol_effects, vol_voices, vol_boost; /* 0..100, this device only (audio_out.c) */
    int boost_sound;    /* 1 = the custom boost sound (boost_sfx.c) replaces the game's for this device's players */
    int upload_runs;    /* Time Attack leaderboards: upload finished runs (time_trial.c, run_upload.c); off by default.
                         * On = the game starts in the fixed-timing mode online races use (read at start-up). */
    char online_name[21]; /* chosen by the player; never a device/account name */
    /* New fields go HERE, at the end: g_settings (settings.c) sets its defaults by position. Three fields added
     * after show_fps (2026-12-11) shifted every default by three (32x anti-aliasing, no 3D picture on a new install). */
    int perf_auto; /* settings_weak_gpu has made its one-time choice */
    int vk_mode;   /* Android drawing paths (render_vk.c safe_setup): 0 automatic, 1 safe (all off), 2 by hand */
    int vk_off;    /* by hand: the SAFE_* paths that are off */
    int pic_test;  /* test builds (pictest.h): which picture test, 0 = the first */
    /* new fields go at the end: g_settings is set positionally at the start (settings.c) */
    int rings_999;      /* with Riders Rebuilt: hold up to 999 rings (off: 100, the rest of the rules stay; #55) */
    int levels_45;      /* with Riders Rebuilt and 999 rings: gear levels 4 and 5 (#55) */
    int keep_level;     /* a racer keeps the gear level reached after losing rings (#55); offline */
    int ww_no_fall;     /* no fall after 5 s the wrong way, no turn-around sign or sound (cheats.c); on by default, offline */
    int turb_button;    /* races: turbulence is entered with Y, not by itself (turb_button.c); off by default */
    int cpu_level;      /* races: how well the computer racers drive: 0 Original, 1 Hard, 2 Expert, 3 Unfair (cpu_racers.c) */
    int chat_box;       /* online rooms: the chat box on the left edge, always there (menu.cpp room_chat_box); on by default. 0 = a message shows for seven seconds, as before */
    int one_tap_grind;  /* races: a jump catches a rail without the second A, as in Zero Gravity (one_tap_grind.c); off by default */
    int prize_rings;    /* offline: rings for the Shop by finishing place (prize_rings.c, #55) */
    int item_capsules;        /* no longer used: the items belong to Party Race (party.c); the key is still read and written */
    int items_cpu;            /* computer racers take and use items too (items.c) */
    int items_story, items_gp;  /* the Items button beside Story Mode and World Grand Prix (party.c) */
    int fair_capsules;        /* Riders Rebuilt rules: the 100-ring capsule comes back after 0.3 s, once a lap per racer (the host's choice online) */
    int online_ring_capsules; /* online races: 1 = the 100-ring capsules are on the course (the host's choice) */
    int shoes_fov;      /* field of view in a race on the Running Shoes (Sonic's / Shadow's Shoes), FOV_MIN..FOV_MAX; 120 by
                         * default (user, 2026-12-11: the runners look best wide); other gears use fov */
    int aniso;          /* PC: sharp distant textures: 0 = original filtering, 2/4/8/16 = mipmaps + that much anisotropic
                         * filtering (render_gl.c gl_texture / bind_textures) */
    int ao;             /* PC: ambient occlusion strength in percent, 0 (off)..100 (render_gl.c post_process) */
    int speed_blur;     /* PC: speed motion blur strength in percent, 0 (off)..100 (render_gl.c post_process) */
    int sun_rays;       /* PC: sun rays strength in percent, 0 (off)..100 (render_gl.c rays_pass) */
    int sun_shadows;    /* PC: screen-space sun shadows strength in percent, 0 (off)..100 (render_gl.c shadow_pass) */
    int sun_pos;        /* PC: where the sun lights from: 0 = the game's, 1 = low ahead, 2 = low right, 3 = low behind
                         * (gx_render.c sun_tilt; picture only) */
    int remaster;       /* PC: remaster light (filmic ACES curve, opened highlights, warmer) in percent, 0 (off)..100 */
    int haze;           /* PC: distance haze tinted by the sky in percent, 0 (off)..100 (races) */
    int far_blur;       /* PC: soft far background (depth of field) in percent, 0 (off)..100 (races) */
    int wet;            /* PC: wet streets (screen-space reflections on upward surfaces) in percent, 0 (off)..100 */
    int neon;           /* PC: neon night (coloured glow, light-coloured haze, teal/pink mood) in percent, 0..100 */
    int neon_auto;      /* PC: 1 = neon night only where the visible sky is dark (night tracks), 0 = everywhere */
    int lens;           /* PC: lens touches (vignette, colour fringes, film grain) in percent, 0 (off)..100 (races) */
    int rain;           /* PC: rain streaks in percent, 0 (off)..100 (races; with neon_auto only on dark tracks) */
    int gi;             /* PC: ray-traced light bounce (screen-space indirect light) in percent, 0 (off)..100 (races) */
    int auto_exposure;  /* PC: automatic exposure (eye adaptation) in percent, 0 (off)..100; works with remaster light */
    int taa;            /* PC: temporal anti-aliasing: 0 off, 1 native, 2 temporal upscale, 3 DLSS, 4 FSR 3.1 */
    int rt_shadows, rt_ao;  /* PC hardware ray queries, 0..100 */
    int pc_adapt;       /* 0 fixed, 1 trim expensive shading, 2 also allow lower race scale */
    int pc_sync;        /* 0 automatic, 1 force sync, 2 use driver / VRR (no swap interval) */
    int pc_low_queue;   /* limit queued GPU work */
    int pc_hdr, pc_white, pc_reflex; /* optional Windows display module */
    int pc_sky;         /* tracks 01/09 local panorama mix */
    int pc_day_clouds, pc_night_stars; /* independent stage backgrounds */
    int pc_cloud_drift; /* gentle world-space motion for the Metal City panorama */
    int pc_volume; /* hardware volumetric sunlight, 0..100 */
    int pc_scatter, pc_rough; /* depth-weighted glow and road roughness, 0..100 */
    int pc_galaxy;      /* Rogland Milky Way instead of Qwantani */
    int pc_night_sky;   /* local night brightness, 10..100 */
    int pc_clarity;     /* preserve distant detail at speed */
    int pc_effects;     /* speed streaks and wet road ripples */
    int pc_lights;      /* reflected light on riders */
    int track_light[256]; /* exposure offset for each stage ID */
    unsigned running_appearance[2]; /* two bits a local port: 0 the Riders shoes, 2 the Soap Shoes (Shadow: wings), 3 Sonic's usual shoes */
    int story_choose;   /* Story Mode: Player Entry before the story so player 1 picks character + gear (#102,
                         * story_pick.c); off by default, offline only */
    int emerald_boost_25; /* Chaos Emerald gear: a boost costs 25 rings (on by default; off: 40). Not used where
                           * Limit Break's own boost cost applies. The host's choice online. */
    int emerald_start_60; /* Chaos Emerald gear: a race starts with 60 rings (on by default; off: 50 offline, 30
                           * online, as before). The host's choice online. */
    int lb_speed, lb_hold, lb_rings, lb_cost; /* Limit Break's parts (super_tuning.h), each on by default; they only
                                               * act with Limit Break (super_classic) on. The host's choice online. */
    int auto_update;    /* PC: and install it by itself (the launcher does the work: launcher.cpp auto_update_tick) */
} Settings;

enum { FR_60, FR_AUTO, FR_30, FR_MODES };
enum { PC_FPS_UNLIMITED = -1 };
/* the PC frame rate presets (F1 > Performance): 30 = the game's 30 fps mode, 60 = as the game draws,
 * the others with in-between pictures; 0-terminated, PC_FPS_UNLIMITED last */
extern const int settings_pc_fps_presets[];
int settings_pc_fps_valid(int v);
/* the picture presets, named as in other PC games (2026-12-18): PC_PERFORMANCE is "Low", PC_BALANCED "Medium" */
enum { PC_CUSTOM, PC_ORIGINAL, PC_PERFORMANCE, PC_BALANCED, PC_HIGH, PC_ULTRA, PC_PRESETS };
/* quality groups: one Off / Low / Medium / High / Ultra choice each, as in other games' graphics menus; a preset is a
 * level for every group (settings.c pc_group_values) */
enum { PG_TEXTURES, PG_SHADOWS, PG_AO, PG_GI, PG_LIGHT, PG_VOLUME, PG_REFLECT, PG_BLOOM, PG_SKY, PG_EFFECTS, PG_MOTION, PG_GROUPS };
const char* settings_pc_group_name(int group);
const char* settings_pc_group_tip(int group);
int settings_pc_group_levels(int group);                   /* how many levels, Off included */
const char* settings_pc_group_level_name(int group, int level);
int settings_pc_group_get(int group);                      /* the level in use, -1 = own values (Advanced) */
void settings_pc_group_set(int group, int level);
extern const char* const pc_preset_names[PC_PRESETS];
void settings_pc_preset(int preset);
int settings_pc_preset_matches(int preset);  /* 1: the picture settings are exactly that preset */
int settings_pc_current_preset(void);  /* the matching preset, or PC_CUSTOM */
void settings_pc_describe(char* out, size_t n);  /* "preset=X key=value ..." for tester logs */
int settings_pc_comparing(void);
void settings_pc_compare(void);
void settings_pc_balanced(int restore);  /* change picture settings only, caller applies */

/* saved by number: 1.25x was added 2026-11-14; 0.75x and 0.5x (phones with a weak graphics chip, #56 #57 #66) 2026-12-11 */
enum { RES_1X, RES_1_5X, RES_2X, RES_1_25X, RES_0_75X, RES_0_5X, RES_MODES };
/* render_vk.c found a weak graphics chip: once per install, the light picture choices (the Picture page changes them) */
void settings_weak_gpu(const char* gpu);
void settings_save(void);  /* write the file only (no game changes): for a thread that is not the game thread */

enum { FOV_MIN = 80, FOV_MAX = 130 };
enum { PC_SCALE_MIN = 1, PC_SCALE_MAX = 4 };  /* 5x-6x tanked the fps on the maintainer's PC (2026-11-07) */

extern Settings g_settings;
extern volatile double g_aspect_scale;  /* camera aspect multiplier (config/GXEE8P/patches.txt) */
extern volatile double g_fov_scale;     /* camera field of view multiplier (config/GXEE8P/patches.txt) */

void settings_load(void);   /* at start-up: reads the file, applies */
int settings_handheld_pc(void);  /* Steam Deck / gamescope (first-run defaults, window size) */
void settings_apply(void);  /* after a change: applies, saves and logs */
float settings_display_aspect(void);  /* of the presented picture: 4/3, 16/9 or the window's */
/* the wide modes draw a wider EFB instead of stretching: its width is 640 x this (1 = the original);
 * the backends scale viewports, scissors and copies by it (gx_render.c frame start) */
float settings_wide_k(void);  /* this machine's EFB width factor */
float settings_game_k(void);  /* the game's camera aspect factor (game state; online: the room's) */
float settings_picture_right(void);  /* the picture's right end, part of the overlay's width: left of any black bar */
/* backends: the window's or screen's aspect (width / height), for SCREEN_FIT; cheap when unchanged */
void settings_set_window_aspect(float aspect);
const char* settings_screen_name(int mode);
/* online sessions, recordings and replays (netplay.c): the camera aspect is game state, so it is fixed
 * for the whole run (EFB width factor k; 0 = not fixed). Each display can present a narrower picture. */
void settings_fix_wide_k(float k);
/* the ring cap from a recording or the online host (999 or 100): game state, kept for this run */
void settings_fix_ring_cap(int cap);
void settings_release_online_rules(void);
int settings_ring_hold(void);   /* the most rings a racer holds: 999 or 100 */
int settings_levels45(void);    /* gear levels 4 and 5 in effect */
int settings_keep_level(void);  /* levels are kept after losing rings */
int settings_story_choose(void); /* "Choose story character" in effect (never online or in a replay) */
int settings_prize_rings(void); /* prize rings in effect (never online or in a replay) */
int settings_ring_cap(void);  /* the cap in effect: 999 or 100 */
/* Hold to boost from a recording or the online host (0 / 1): game state, kept for this run */
void settings_fix_boost_hold(int on);
int settings_boost_hold(void);  /* in effect: 1 = on */
int boost_hold_view_speed(float* kmh, int* boosting);  /* boost_hold.c: the followed racer's speed, 0 = none */
float boost_hold_shock(void);   /* boost_hold.c: a Running Gear boost's shockwave, 0..1, below 0 = none */
float boost_hold_fov(void);     /* boost_hold.c: this frame's extra field of view (1 = none), once per frame */
double boost_hold_audio(void);  /* boost_hold.c: the same effect's strength 0..1 for the sound (audio_out.c) */
int settings_auto_spin(void);   /* in effect (needs Riders Rebuilt): 1 = on */
/* Turbulence by button (turb_button.c): game state, so a recording or the online host fixes it (0 / 1) */
void settings_fix_turb_button(int on);
int settings_turb_button(void);  /* in effect: 1 = on */
/* Computer racers (cpu_racers.c): game state, so a recording or the online host fixes it (0-3) */
void settings_fix_cpu_level(int level);  /* -1: the setting's again */
int settings_cpu_level_fixed(void);  /* a room or a recording has set it */
int settings_cpu_level(void);  /* in effect: 0 Original, 1 Hard, 2 Expert */
/* One-tap grind (one_tap_grind.c): game state, but each player's own choice: a mask, bit n = racer n. Offline every
 * player of this machine has the setting; an online room (netplay.c) or a recording fixes the mask */
void settings_fix_one_tap_grind(unsigned mask);
unsigned settings_one_tap_grind(void);
void settings_fix_ring_replenish(int on);
int settings_ring_replenish(void);
int settings_super_flight(void);  /* on, Riders Rebuilt; online / recordings: the host's / recorded value */
int settings_super_flight_setting(void);  /* this machine's own choice (what a host offers its room) */
void settings_fix_super_flight(int on);
int settings_super_classic(void);          /* in effect (online / recordings: the host's / recorded value) */
int settings_super_classic_setting(void);  /* this machine's own choice */
void settings_fix_super_classic(int on);
/* Chaos Emerald options (game state, like Limit Break itself: a room uses the host's, a recording its own).
 * One byte: it travels as it is in WELCOME (netplay.c) and, with the Limit Break parts inverted, in a recording. */
enum {
    SUPER_OPT_BOOST_25 = 1,  /* a boost costs 25 rings instead of 40 */
    SUPER_OPT_LB_SPEED = 2,  /* Limit Break: its speeds, and Lv. 4 / Lv. 5 at 200 / 300 rings */
    SUPER_OPT_LB_HOLD  = 4,  /* Limit Break: held boost, climbing to 350 km/h */
    SUPER_OPT_LB_RINGS = 8,  /* Limit Break: rings from grinding, flying, smashed objects and spin turns, bigger trick rewards */
    SUPER_OPT_LB_COST  = 16, /* Limit Break: a boost costs what the gear itself asks (about 18 rings) */
    SUPER_OPT_LB_ALL   = 30,
    SUPER_OPT_START_60 = 32, /* a race starts with 60 rings (off: 50 offline, 30 online) */
    SUPER_OPT_ALL      = 63
};
unsigned settings_super_opts(void);          /* in effect */
unsigned settings_super_opts_setting(void);  /* this machine's own choices */
void settings_fix_super_opts(unsigned opts);
int settings_emerald_boost_25(void);         /* in effect */
int settings_emerald_start_60(void);         /* in effect (needs the Riders Rebuilt rules, like the rest) */
int settings_limit_break(unsigned part);     /* Limit Break is on and this part (SUPER_OPT_LB_*) of it too */
/* Chaos Emerald riders of every character use the Super tuning online as well (NET_COMPAT 50). Off only for the
 * replay of an older online recording, where only Super Sonic did. */
int settings_emerald_tuning_online(void);
void settings_fix_emerald_tuning_online(int on);
int settings_running_gear_stats(void);  /* Running Gear's own stats (running_shoes.h): off only for recordings made before it */
void settings_fix_running_gear_stats(int on);
int settings_legacy_super_balance(void);
void settings_fix_legacy_super_balance(int on);
enum SuperTopSpeedRevision {
    SUPER_TOP_RELEASE_012,
    SUPER_TOP_FIRST_TEST,
    SUPER_TOP_CURRENT,
};
int settings_super_top_speed_revision(void);
void settings_fix_super_top_speed_revision(int revision);
int settings_legacy_gear_levels(void);
void settings_fix_legacy_gear_levels(int on);
int settings_test_ring_thresholds(void); /* recordings from the pre-release balance builds */
void settings_fix_test_ring_thresholds(int on);
int settings_inf_air(void);    /* the cheats in effect: on, and not online / recording / replaying */
int settings_inf_rings(void);
int settings_no_ring_drain(void);  /* the cheat in effect: on, and not online / recording / replaying */  /* in effect (needs Riders Rebuilt): 1 = on */
int settings_wide_k_fixed(void);
const char* settings_resolution_name(int res);
const char* settings_framerate_name(int mode);
float settings_internal_scale(void);  /* 1, 1.25, 1.5 or 2 */

#ifdef __cplusplus
}
#endif
