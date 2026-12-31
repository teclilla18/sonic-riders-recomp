/* Time Attack leaderboard runs (server: server/race-room/boards.js, notes: docs/notes/leaderboards.md).
 *
 * With "Upload my Time Attack runs" on (settings upload_runs, off by default) the game starts in the fixed-timing
 * mode online races use (ppc_detclock_force), and every finished three-lap Time Attack run is written as a run
 * record (schema 1) to <saves>/runs/queue/<run id>.json; run_upload.c sends the queue to the website.
 *
 * What is read from the game (PC RAM dumps, 2026-12-10, USA rev 0):
 * - the racer count word GAME_TOP_MODE (0x8021B8C0) is 1 in Time Attack (8 in a 1-2 player Free Race) [confirmed];
 * - the track: byte 0x81A16CAB, the game's stage number (1 Metal City, 2 Splash Canyon, 3 Egg Factory) [confirmed
 *   for those three; the server's list 1-16 without 15 assumes the same numbering for the rest] [likely];
 * - the race clock: 0x81A16E40 hundredths, +1 seconds, +2 minutes (the HUD's TIME, the whole race) [confirmed];
 *   racer +0xFF8 is the same for the current lap (back to 0 at each line) [confirmed]. Hundredths are whole game steps x 100 / 60 rounded down, so the step count comes back
 *   exactly: steps = minutes x 3600 + seconds x 60 + ceil(hundredths x 3 / 5);
 * - laps done: racer +0x102B (game_levels.c bal_log); race phase GAME_RACE_PHASE (0xE racing, 0xA finished);
 * - character racer +0xBA, gear +0xBB, gear type = byte +0x04 of the gear's record (0 board, 1 skates, 2 bike).
 * Nothing here writes game memory. */
#ifdef _WIN32
#define _CRT_RAND_S  /* rand_s: run ids */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "runtime.h"
#include "settings.h"
#include "game_addrs.h"
#include "net_compat.h"

#define TT_TRACK      0x81A16CABu
#define TT_TOTAL_CLOCK 0x81A16E40u  /* hundredths, seconds, minutes of the whole race (the HUD's TIME) */
#define TT_LAPS_DONE  0x102Bu
#define TT_LAPS       3

extern const char g_build_version[];
int ppc_detclock(void);
void ppc_detclock_force(void);
int mods_replace_files(void);
int mods_data_changes(void);
int run_upload_supported(void);
void run_upload_start(const char* dir);
void run_upload_kick(void);

static char g_dir[256];          /* the saves folder (where settings.ini is) */
static int g_on;                 /* uploads on for this session (read at start-up) */
static char g_last[160];         /* the last run, for the menu */

const char* time_trial_last(void) { return g_last; }
const char* time_trial_dir(void) { return g_dir; }
int emerald_rules_on(void);  /* emerald_form.c: not a plain run */
int time_trial_on(void) { return g_on; }

static void make_dir(const char* p) {
#ifdef _WIN32
    _mkdir(p);
#else
    mkdir(p, 0777);
#endif
}

void time_trial_init(void) {
    const char* s = platform_settings_path();
    const char* slash = strrchr(s, '/');
    if (slash) snprintf(g_dir, sizeof g_dir, "%.*s", (int)(slash - s), s);
    else snprintf(g_dir, sizeof g_dir, ".");
    if (!run_upload_supported()) return;
    if (g_settings.upload_runs) {
        ppc_detclock_force();  /* the server counts only runs played with the same fixed timing as online races */
        g_on = 1;
        char p[300];
        snprintf(p, sizeof p, "%s/runs", g_dir); make_dir(p);
        snprintf(p, sizeof p, "%s/runs/queue", g_dir); make_dir(p);
        rt_log("[lb] Time Attack uploads on: fixed timing for this session");
    }
    run_upload_start(g_dir);  /* links the game and sends the queue (a run saved earlier goes out too) */
}

static uint32_t clock_steps(uint32_t at) {
    uint32_t cs = ld8(at), s = ld8(at + 1), m = ld8(at + 2);
    return m * 3600u + s * 60u + (cs * 3u + 4u) / 5u;
}

static void fmt_time(uint32_t steps, char* out, size_t n) {
    uint32_t cs = steps % 60u * 100u / 60u, s = steps / 60u;
    snprintf(out, n, "%u'%02u\"%02u", s / 60u, s % 60u, cs);
}

static const char* const k_tracks[17] = {"", "Metal City", "Splash Canyon", "Egg Factory", "Green Cave", "Sand Ruins",
    "Babylon Garden", "Digital Dimension", "SEGA Carnival", "Night Chase", "Red Canyon", "Ice Factory", "White Cave",
    "Dark Desert", "Sky Road", "Babylon Guardian", "SEGA Illusion"};

static void random_uuid(char out[37]) {
    unsigned char b[16];
    int got = 0;
#ifndef _WIN32
    FILE* f = fopen("/dev/urandom", "rb");
    if (f) { got = fread(b, 1, 16, f) == 16; fclose(f); }
#endif
    if (!got) {  /* rand_s on Windows; a time-seeded mix elsewhere */
        static uint64_t x;
        if (!x) x = (uint64_t)time(NULL) * 6364136223846793005ull ^ platform_now_ns();
        for (int i = 0; i < 16; i++) {
#ifdef _WIN32
            unsigned int r; if (rand_s(&r) == 0) { b[i] = (unsigned char)r; continue; }
#endif
            x ^= x << 13; x ^= x >> 7; x ^= x << 17; b[i] = (unsigned char)(x >> 24);
        }
    }
    b[6] = (unsigned char)((b[6] & 0x0F) | 0x40);
    b[8] = (unsigned char)((b[8] & 0x3F) | 0x80);
    snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4],
             b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

static const char* platform_name(void) {
#if defined(__SWITCH2__)
    return "switch2";
#elif defined(__SWITCH__)
    return "switch";
#elif defined(__ANDROID__)
    return "android";
#elif defined(SR_IOS)
    return "ios";
#elif defined(__APPLE__)
    return "macos";
#elif defined(_WIN32)
    return "windows";
#else
    return "linux";
#endif
}

static void write_run(uint32_t racer, uint32_t track, uint32_t total, const uint32_t laps[TT_LAPS]) {
    uint32_t chr = ld8(racer + GAME_RACER_CHARACTER), gear = ld8(racer + GAME_RACER_GEAR);
    uint32_t gtype = gear < 64 ? ld8(GAME_GEAR_TABLE + gear * 0x1D0u + 4u) : 0;
    static const char* const k_gtypes[3] = {"board", "skate", "bike"};
    int ring_cap = settings_ring_cap() == 999, spin = settings_auto_spin(), hold = settings_boost_hold();
    int replenish = settings_ring_replenish(), classic = settings_super_classic(), flight = settings_super_flight();
    int rebuilt = ring_cap || spin || hold || replenish || classic || flight;
    int mods = mods_replace_files() || mods_data_changes(), one_tap = settings_one_tap_grind() != 0;
    if (one_tap && !rebuilt) {  /* the server knows no such option: the run would stand on the original rules' board */
        rt_log("[lb] run not uploaded: One-tap grind is on, and it is not part of the original rules");
        snprintf(g_last, sizeof g_last, "not uploaded: One-tap grind is not part of the original rules");
        return;
    }
    int mech_racer(uint32_t r);
    if (mech_racer(racer)) {  /* it flies over the bends (the maintainer, 2026-12-30: these times do not count) */
        rt_log("[lb] run not uploaded: a machine that flies");
        snprintf(g_last, sizeof g_last, "not uploaded: times with a flying machine do not count");
        return;
    }
    char version[49] = "", uuid[37], when[32], t[24];
    size_t vn = strcspn(g_build_version, " ");
    snprintf(version, sizeof version, "%.*s", (int)(vn < 48 ? vn : 48), g_build_version);
    const char* paren = strchr(g_build_version, '(');
    char commit[16] = "";
    if (paren) snprintf(commit, sizeof commit, "%.*s", (int)strcspn(paren + 1, ")"), paren + 1);
    random_uuid(uuid);
    time_t now = time(NULL);
    struct tm g;
#ifdef _WIN32
    gmtime_s(&g, &now);
#else
    gmtime_r(&now, &g);
#endif
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &g);
    char path[400], tmp[410];
    snprintf(path, sizeof path, "%s/runs/queue/%s.json", g_dir, uuid);
    snprintf(tmp, sizeof tmp, "%s.part", path);
    FILE* f = fopen(tmp, "wb");
    if (!f) { rt_log("[lb] cannot write %s", tmp); return; }
    fprintf(f, "{\"schema\":1,\"run_id\":\"%s\",\"build\":{\"version\":\"%s\",\"commit\":\"%s\",\"net_compat\":%u,"
               "\"platform\":\"%s\"},\"mode\":\"time_attack\",\"ruleset\":\"%s\",\"track\":%u,\"character\":%u,\"gear\":%u,"
               "\"gear_type\":\"%s\",\"laps\":%d,\"time_frames\":%u,\"time_ms\":%u,\"laps_frames\":[%u,%u,%u],"
               "\"finished_at\":\"%s\",\"flags\":{\"mods\":%s,\"cheats\":%s,\"speed_changed\":false,\"savestate\":false,"
               "\"deterministic\":%s},\"options\":{\"ring_cap_999\":%s,\"auto_spin\":%s,\"boost_hold\":%s,"
               "\"ring_replenish\":%s,\"super_classic\":%s,\"super_flight\":%s,\"one_tap_grind\":%s}}\n",
            uuid, version, commit, NET_COMPAT, platform_name(), rebuilt ? "rebuilt" : "vanilla", track, chr, gear,
            k_gtypes[gtype < 3 ? gtype : 0], TT_LAPS, total, (uint32_t)((uint64_t)total * 1000u / 60u), laps[0], laps[1],
            laps[2], when, mods ? "true" : "false", settings_no_ring_drain() || settings_inf_air() || settings_inf_rings() || emerald_rules_on() ? "true" : "false",
            ppc_detclock() ? "true" : "false", ring_cap ? "true" : "false", spin ? "true" : "false",
            hold ? "true" : "false", replenish ? "true" : "false", classic ? "true" : "false", flight ? "true" : "false", one_tap ? "true" : "false");
    fclose(f);
    remove(path);
    if (rename(tmp, path) != 0) { rt_log("[lb] cannot save %s", path); return; }
    fmt_time(total, t, sizeof t);
    snprintf(g_last, sizeof g_last, "%s %s (%s rules)%s: saved, uploading", k_tracks[track], t,
             rebuilt ? "Riders Rebuilt" : "original", mods ? ", mods on" : "");
    rt_log("[lb] run %s: track %u %s, laps %u %u %u steps, character %u gear %u (%s), %s, mods %d", uuid, track, t,
           laps[0], laps[1], laps[2], chr, gear, k_gtypes[gtype < 3 ? gtype : 0], rebuilt ? "rebuilt" : "vanilla", mods);
    run_upload_kick();
}

/* Once per game step (frame_pacing.c frame_end_body). The total clock keeps running after the line (the race phase
 * turns finished three steps later), so each lap end is the total clock at the step laps-done goes up, and the
 * third one is the run's time (PC Metal City run 2026-12-10: laps done 1/2/3 at clock 4360/8723/12313 steps). */
void time_trial_frame(void) {
    static int phase_prev, armed, cheated;
    static uint32_t laps_prev, ends[TT_LAPS], nend;
    static int logon = -1;
    if (logon < 0) { const char* e = getenv("SR_LBLOG"); logon = e && *e && *e != '0'; }
    if (!g_on && !logon) return;
    int phase = (int)ld32(GAME_RACE_PHASE);
    uint32_t racer = GAME_PLAYERS;
    if (ld32(GAME_TOP_MODE) != 1u || ld32(GAME_HUMAN_COUNT) > 1u) { armed = 0; phase_prev = phase; return; }
    uint32_t laps = ld8(racer + TT_LAPS_DONE);
    if (phase == 0x10 || (phase == 0xE && phase_prev != 0xE && laps == 0)) {  /* a new race (or a retry) */
        armed = 1; nend = 0; laps_prev = laps; cheated = 0;
    }
    /* a cheat on at any moment of the run, not only at its end */
    if (armed && (settings_inf_air() || settings_inf_rings() || settings_no_ring_drain())) cheated = 1;
    if (armed && (phase == 0xE || phase == GAME_RACE_FINISHED) && laps != laps_prev) {
        uint32_t now = clock_steps(TT_TOTAL_CLOCK);
        if (logon) rt_log("[lb] laps done %u -> %u at clock %u steps", laps_prev, laps, now);
        if (laps != laps_prev + 1u || nend >= TT_LAPS) armed = 0;  /* not a normal three-lap run */
        else {
            ends[nend++] = now;
            if (nend == TT_LAPS) {
                armed = 0;
                uint32_t track = ld8(TT_TRACK);
                uint32_t lap[TT_LAPS] = {ends[0], ends[1] - ends[0], ends[2] - ends[1]};
                if (track < 1 || track > 16 || track == 15 || !lap[0] || ends[1] <= ends[0] || ends[2] <= ends[1])
                    rt_log("[lb] run not saved: track %u, lap ends %u %u %u", track, ends[0], ends[1], ends[2]);
                else if (cheated) {
                    rt_log("[lb] run not uploaded: a cheat was on");
                    snprintf(g_last, sizeof g_last, "not uploaded: a cheat was on");
                } else if (g_on) write_run(racer, track, ends[2], lap);
                else rt_log("[lb] (log only) track %u, time %u steps, laps %u %u %u", track, ends[2], lap[0], lap[1], lap[2]);
            }
        }
        laps_prev = laps;
    }
    phase_prev = phase;
}
