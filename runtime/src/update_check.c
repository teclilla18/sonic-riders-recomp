/* At start-up, on a helper thread: is a newer release on GitHub? If so, a banner says so for 20 s and
 * F1 > About shows it with a button to the download page (update_core.h does the fetch and compare).
 * Off with the setting update_check=0 (F1 > About), SR_NOUPDATECHECK=1, and in scripted test runs
 * (SR_INPUT, SR_PERFTEST) unless SR_UPDATECHECK=1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "overlay.h"
#include "runtime.h"
#include "settings.h"
#include "update_core.h"

int netplay_in_session(void), online_lobby_visible(void), online_loading(void);

extern const char g_build_version[];

static char g_latest[32];          /* the newer tag, "" if none (or not known yet) */
static char* g_notes;              /* its release notes (plain text) */
static volatile int g_latest_set;  /* g_latest and g_notes are complete */

const char* update_available(void) { return g_latest_set ? g_latest : NULL; }

/* A release zip unpacked over an older install, without running the install again: the folder's VERSION
 * file (written by tools/make_release.py) names the new version, but this game is still the old build. */
static char g_unpacked[64];  /* that newer version, "" if none */
const char* update_unbuilt(void) { return g_unpacked[0] ? g_unpacked : NULL; }
static void check_unpacked(void) {
    FILE* f = fopen("VERSION", "rb");  /* the game runs in its install folder */
    if (!f) return;                      /* a git checkout: no VERSION file */
    size_t n = fread(g_unpacked, 1, sizeof g_unpacked - 1, f);
    fclose(f);
    g_unpacked[n] = 0;
    g_unpacked[strcspn(g_unpacked, "\r\n")] = 0;
    if (!g_unpacked[0] || !strcmp(g_unpacked, g_build_version)) {
        g_unpacked[0] = 0;
        return;
    }
    rt_log("[update] this folder holds %s but the game is %s: the install was not run after unpacking", g_unpacked,
           g_build_version);
}
const char* update_notes(void) { return g_latest_set ? g_notes : NULL; }

#ifdef _WIN32
/* ---- updates that install themselves: the launcher does it (launcher.cpp auto_update_tick); a game started from its own shortcut hands
 * over to it. Found while the game is still starting: at once. Later (slow internet): when the player closes the game. */
#define HANDOVER_S 15  /* seconds after the start in which nobody can be in a race yet */
static volatile int g_handover;  /* 1: when the game closes, 2: now, and the game comes back afterwards, 3: now, only the build is left */
void update_handover_cancel(void) { g_handover = 0; }  /* the game restarts itself (platform_restart_online): not now */
static void handover_at_exit(void) {
    if (!g_handover) return;
    wchar_t cmd[128];
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    _snwprintf(cmd, 128, L"SonicRidersLauncher.exe %ls --wait %lu %ls", g_handover == 3 ? L"--after-update --by-itself" : L"--auto-update",
               GetCurrentProcessId(), g_handover == 1 ? L"--then-close" : L"--then-play");
    if (CreateProcessW(L"SonicRidersLauncher.exe", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else rt_log("[update] could not start the launcher (error %lu)", GetLastError());
}
/* the launcher tried this version already and it did not work out (build\update\tried.txt): not again by itself */
static int tried_before(const char* tag, int for_good) {
    char t[96] = "";
    FILE* f = fopen("build\\update\\tried.txt", "rb");
    if (!f) return 0;
    t[fread(t, 1, sizeof t - 1, f)] = 0;
    fclose(f);
    return for_good ? update_tried_for_good(t, tag) : update_tried(t, tag, (long long)time(NULL));
}
static int can_install(const char* tag) {
    return g_settings.auto_update && !getenv("SR_FROM_LAUNCHER") && update_is_release(g_build_version) && !g_unpacked[0] &&
           !tried_before(tag, 0) && GetFileAttributesW(L"SonicRidersLauncher.exe") != INVALID_FILE_ATTRIBUTES &&
           GetFileAttributesW(L"setup\\setup.ps1") != INVALID_FILE_ATTRIBUTES;
}

static int unbuilt_thread(void* arg) {
    (void)arg;
    char msg[224], tag[32];
    snprintf(tag, sizeof tag, "%.*s", (int)strcspn(g_unpacked, " "), g_unpacked);
    if (g_settings.auto_update && g_settings.update_check && !getenv("SR_FROM_LAUNCHER") && !getenv("RECOMPLAUNCHER") && !getenv("SR_INPUT") &&
        update_is_release(g_unpacked) && update_is_release(g_build_version) && !tried_before(tag, 1) && !wcsstr(GetCommandLineW(), L"--online") &&
        GetFileAttributesW(L"SonicRidersLauncher.exe") != INVALID_FILE_ATTRIBUTES) {
        g_handover = 3;  /* an update that was cut short: the launcher builds the rest */
        atexit(handover_at_exit);
        rt_log("[update] the launcher finishes the update to %s", tag);
        snprintf(msg, sizeof msg, "Finishing the update to %s.\nThe game closes now and comes back by itself.", tag);
        overlay_set_banner(msg);
        Sleep(3500);
        overlay_request_quit();
        return 0;
    }
    snprintf(msg, sizeof msg, "%.*s is unpacked here but not installed yet: quit and open SonicRidersLauncher.exe "
             "(FINISH UPDATE) to finish.", (int)strcspn(g_unpacked, " "), g_unpacked);  /* the tag, no hash */
    overlay_set_banner(msg);
    Sleep(30000);
    overlay_set_banner(NULL);
    return 0;
}

static int update_thread(void* arg) {
    (void)arg;
    const uint64_t began = platform_now_ns();
    UpdateInfo info;
    if (update_fetch_info(&info, NULL)) {
        rt_log("[update] could not reach GitHub (no internet?); skipped");
        return 0;
    }
    const char* tag = info.tag;
    if (!update_is_newer(tag, g_build_version)) {
        rt_log("[update] up to date (newest release %s)", tag);
        free(info.notes);
        return 0;
    }
    strcpy(g_latest, tag);
    g_notes = info.notes;
    g_latest_set = 1;
    rt_log("[update] %s is available (this is %s)", tag, g_build_version);
    if (getenv("SR_NET") || getenv("SR_REPLAY") || getenv("SR_RECORD")) return 0;  /* the banner is theirs */
    if (g_unpacked[0]) return 0;  /* the "not installed yet" banner says what to do */
    char msg[192];
    if (can_install(tag)) {
        const int now = platform_now_ns() - began < HANDOVER_S * 1000000000ull && !netplay_in_session() && !online_lobby_visible() &&
                        !online_loading() && !wcsstr(GetCommandLineW(), L"--online");
        g_handover = now ? 2 : 1;
        atexit(handover_at_exit);
        rt_log("[update] the launcher installs %s %s", tag, now ? "now" : "when the game is closed");
        if (now) snprintf(msg, sizeof msg, "Updating to %s.\nThe game closes now and comes back by itself.", tag);
        else snprintf(msg, sizeof msg, "%s is out. It is installed when you close the game.", tag);
        overlay_set_banner(msg);
        Sleep(now ? 3500 : 10000);
        if (now) overlay_request_quit();
        else overlay_set_banner(NULL);
        return 0;
    }
    if (g_settings.auto_update && tried_before(tag, 0))
        snprintf(msg, sizeof msg, "%s could not be installed by itself, so you keep this version.\nThe launcher's Update page can try it again.", tag);
    else snprintf(msg, sizeof msg, "Update available: %s. See what's new in F1 > About; the launcher installs it.", tag);
    overlay_set_banner(msg);
    Sleep(20000);
    overlay_set_banner(NULL);
    return 0;
}
#endif

void update_check_start(void) {
#ifdef _WIN32
    check_unpacked();  /* always, even with update checks off: no internet needed */
    if (g_unpacked[0] && !getenv("SR_NET") && !getenv("SR_REPLAY") && !getenv("SR_RECORD") && !getenv("SR_PERFTEST"))
        rt_thread_start(unbuilt_thread, NULL);
    int forced = getenv("SR_UPDATECHECK") != NULL;  /* testing: check even in a scripted run */
    if (!g_settings.update_check || getenv("SR_NOUPDATECHECK") || getenv("RECOMPLAUNCHER") || (!forced && (getenv("SR_INPUT") || getenv("SR_PERFTEST")))) return;
    int v[3];
    if (!update_parse_version(g_build_version, v)) return;  /* a build without a release tag */
    rt_thread_start(update_thread, NULL);
#endif
}
