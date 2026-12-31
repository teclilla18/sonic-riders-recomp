/* At start-up, on a helper thread: is a newer release on GitHub? If so, a banner says so for 20 s and
 * F1 > About shows it with a button to the download page (update_core.h does the fetch and compare).
 * Off with the setting update_check=0 (F1 > About), SR_NOUPDATECHECK=1, and in scripted test runs
 * (SR_INPUT, SR_PERFTEST) unless SR_UPDATECHECK=1. */
#include <fcntl.h>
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
/* ---- updates that install themselves: the launcher does it (launcher.cpp auto_update_tick), hidden, while this game shows its logo screen with
 * "Updating..." and a bar (menu.cpp update_window; the maintainer, 2026-12-30), then starts again as the new version. The launcher writes how far it
 * is to build\\update\\progress.txt about ten times a second. Found late (slow internet): when the player closes the game, without a screen. */
#define HANDOVER_S 15  /* seconds after the start in which nobody can be in a race yet */
#define SILENT_NS 60000000000ull  /* no sign of the launcher for so long: the game goes on */
static volatile int g_handover;  /* when the game closes: 1 the launcher installs the update, 2 the new version starts */
static wchar_t g_exe[1024];      /* this program's place, before the launcher renames the running file */
static volatile int g_screen;
static volatile char g_what;
static volatile long long g_a, g_b;
void update_handover_cancel(void) { g_handover = 0; }  /* the game restarts itself (platform_restart_online): not now */
static int start_program(const wchar_t* exe, wchar_t* cmd) {
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        rt_log("[update] could not start %ls (error %lu)", exe, GetLastError());
        return 0;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}
static void handover_at_exit(void) {
    static wchar_t cmd[32768];
    if (g_handover == 1) {
        _snwprintf(cmd, 128, L"SonicRidersLauncher.exe --auto-update --wait %lu --then-close", GetCurrentProcessId());
        start_program(L"SonicRidersLauncher.exe", cmd);
    } else if (g_handover == 2) {
        _snwprintf(cmd, 32767, L"%ls", GetCommandLineW());  /* the same disc path and options */
        start_program(g_exe, cmd);
    }
}
/* an update is being installed right now, started by a game that was closed since: its progress was written in the last five seconds */
static int update_running(void) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    FILETIME now;
    unsigned n;
    char what = 'N';
    if (!GetFileAttributesExW(L"build\\update\\progress.txt", GetFileExInfoStandard, &a)) return 0;
    GetSystemTimeAsFileTime(&now);
    const uint64_t t0 = (uint64_t)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime;
    const uint64_t t1 = (uint64_t)now.dwHighDateTime << 32 | now.dwLowDateTime;
    FILE* f = _wfopen(L"build\\update\\progress.txt", L"rb");
    if (f) { if (fscanf(f, "%u %c", &n, &what) != 2) what = 'N'; fclose(f); }
    return t1 - t0 < 50000000ull && what != 'N' && what != 'Y';
}
/* 1: the new version is ready (the game closes and it starts), 0: it did not work out, the game goes on */
static int install_behind_logo(const char* tag, int only_build) {
    wchar_t cmd[128];
    unsigned seen = 0, n;
    char what;
    long long a, b;
    GetModuleFileNameW(NULL, g_exe, 1024);
    const int join = update_running();
    if (!join) DeleteFileW(L"build\\update\\progress.txt");
    wcscpy(cmd, only_build ? L"SonicRidersLauncher.exe --after-update --by-itself --in-game" : L"SonicRidersLauncher.exe --auto-update --in-game");
    g_what = only_build ? 'B' : 'D';
    if (!join && !start_program(L"SonicRidersLauncher.exe", cmd)) return 0;
    g_screen = 1;
    rt_log("[update] %s %s behind the logo screen", join ? "already installing" : "installing", tag);
    for (uint64_t heard = platform_now_ns(); platform_now_ns() - heard < SILENT_NS;) {
        Sleep(60);
        FILE* f = _wfopen(L"build\\update\\progress.txt", L"rb");
        if (!f) continue;
        const int got = fscanf(f, "%u %c %lld %lld", &n, &what, &a, &b);
        fclose(f);
        if (got != 4 || n == seen) continue;
        seen = n;
        heard = platform_now_ns();
        if (what == 'Y') return 1;
        if (what == 'N') { rt_log("[update] %s could not be installed", tag); return 0; }
        if (what != g_what) rt_log("[update] %s", what == 'D' ? "downloading" : what == 'I' ? "putting the files in place" : "building");
        if (what != g_what) g_a = g_b = 0;
        g_what = what;
        g_b = b;
        g_a = a;
    }
    rt_log("[update] the launcher does not answer any more");
    return 0;
}
/* the whole automatic update at the start; returns only when the game goes on as it is */
static void update_now(const char* tag, int only_build) {
    char msg[224];
    if (install_behind_logo(tag, only_build)) {
        g_handover = 2;
        atexit(handover_at_exit);
        rt_log("[update] %s is ready: starting it", tag);
        overlay_request_quit();
        Sleep(60000);  /* the picture stays until the window closes */
    }
    g_screen = 0;
    snprintf(msg, sizeof msg, "%s could not be installed by itself, so you keep this version.\nThe launcher's Update page can try it again.", tag);
    overlay_set_banner(msg);
    Sleep(15000);
    overlay_set_banner(NULL);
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
    return g_settings.auto_update && !getenv("SR_FROM_LAUNCHER") && update_is_release(g_build_version) && (!g_unpacked[0] || update_running()) &&
           (update_running() || !tried_before(tag, 0)) && GetFileAttributesW(L"SonicRidersLauncher.exe") != INVALID_FILE_ATTRIBUTES &&
           GetFileAttributesW(L"setup\\setup.ps1") != INVALID_FILE_ATTRIBUTES;
}

static int unbuilt_thread(void* arg) {
    (void)arg;
    char msg[224], tag[32];
    snprintf(tag, sizeof tag, "%.*s", (int)strcspn(g_unpacked, " "), g_unpacked);
    if (g_settings.auto_update && g_settings.update_check && !getenv("SR_FROM_LAUNCHER") && !getenv("RECOMPLAUNCHER") && !getenv("SR_INPUT") &&
        update_is_release(g_unpacked) && update_is_release(g_build_version) && (update_running() || !tried_before(tag, 1)) && !wcsstr(GetCommandLineW(), L"--online") &&
        GetFileAttributesW(L"SonicRidersLauncher.exe") != INVALID_FILE_ATTRIBUTES) {
        update_now(tag, 1);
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
        if (now) { update_now(tag, 0); return 0; }
        g_handover = 1;
        atexit(handover_at_exit);
        rt_log("[update] the launcher installs %s when the game is closed", tag);
        snprintf(msg, sizeof msg, "%s is out. It is installed when you close the game.", tag);
        overlay_set_banner(msg);
        Sleep(10000);
        overlay_set_banner(NULL);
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
#elif (defined(__linux__) && !defined(__ANDROID__) || defined(__APPLE__)) && !defined(SR_IOS) && !defined(SR_PS5)
/* ---- the same on Linux and the Mac: tools/auto_update.py does the work beside the old version and writes how far it is to build/update/progress.txt
 * (its head says how). On the Mac the script lies in the app (Contents/Resources) and the game's folder is the data folder. */
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#define SR_UPDATE_SCRIPT 1
#define HANDOVER_S 15  /* seconds after the start in which nobody can be in a race yet */
#define SILENT_NS 60000000000ull
#define WORK "build/update/"
static volatile int g_screen;
static volatile char g_what;
static volatile long long g_a, g_b;
static volatile int g_restart;
static char g_script[1100], g_app[1024];  /* the updater; the Mac's app, "" = none */
extern char* g_launch_argv[64];
extern int g_launch_online;
void update_handover_cancel(void) {}
static int find_script(void) {
#ifdef __APPLE__
    char exe[1024];
    uint32_t n = sizeof exe;
    if (_NSGetExecutablePath(exe, &n) || !realpath(exe, g_app)) return 0;
    char* end = strstr(g_app, ".app/Contents/MacOS/");
    if (!end) return 0;                         /* not started from the app */
    end[4] = 0;
    snprintf(g_script, sizeof g_script, "%s/Contents/Resources/auto_update.py", g_app);
    /* Apple's python3 is there with its compiler, which the build needs as well; without them a call would open a window that offers to install them */
    if (access("/Library/Developer/CommandLineTools/usr/bin/python3", X_OK) && access("/Applications/Xcode.app/Contents/Developer/usr/bin/python3", X_OK)) return 0;
#else
    snprintf(g_script, sizeof g_script, "tools/auto_update.py");
    if (access("RidersRebuilt.sh", R_OK) || access("setup/toolchain.json", R_OK) || access("Sonic Riders.sh", R_OK)) return 0;
#endif
    return !access(g_script, R_OK);
}
static void start_updater(int notice) {
    char pid[24], here[1024];
    if (!getcwd(here, sizeof here)) return;
    snprintf(pid, sizeof pid, "%d", (int)getpid());
    const pid_t child = fork();
    if (child) return;
    setsid();                                   /* it goes on when the game is closed */
    const int null = open("/dev/null", O_RDWR);
    dup2(null, 0); dup2(null, 1); dup2(null, 2);
    for (int fd = 3; fd < 256; fd++) close(fd);
#ifdef __APPLE__
    const char* const python = "/usr/bin/python3";
#else
    const char* const python = "python3";
    unsetenv("LD_PRELOAD");                     /* Steam's own libraries are not for the build */
    unsetenv("LD_LIBRARY_PATH");
#endif
    char* const args[] = {(char*)python, "-I", g_script, "--data", here, "--version", (char*)g_build_version, "--pid", pid, "--app", g_app, notice ? "--notice" : NULL, NULL};
    execvp(python, args);
    _exit(1);
}
static void answer(const char* name) {
    char p[64];
    snprintf(p, sizeof p, WORK "%s", name);
    FILE* f = fopen(p, "w");
    if (f) fclose(f);
}
static int read_progress(unsigned* n, char* what, long long* a, long long* b) {
    FILE* f = fopen(WORK "progress.txt", "rb");
    if (!f) return 0;
    const int got = fscanf(f, "%u %c %lld %lld", n, what, a, b);
    fclose(f);
    return got == 4;
}
/* an update started by a game that was closed since is still being installed */
static int update_running(void) {
    struct stat st;
    unsigned n;
    char what;
    long long a, b;
    return !stat(WORK "progress.txt", &st) && time(NULL) - st.st_mtime <= 4 && read_progress(&n, &what, &a, &b) && strchr("DIB", what);
}
static void read_found(void) {                  /* the tag, then the notes */
    static char text[24000];
    FILE* f = fopen(WORK "found.txt", "rb");
    if (!f) return;
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
    const size_t n = strcspn(text, "\n");
    if (!n || n >= sizeof g_latest) return;
    snprintf(g_latest, sizeof g_latest, "%.*s", (int)n, text);
    g_notes = text[n] ? text + n + 1 : text + n;
    g_latest_set = 1;
}
static void restart_at_exit(void) {
    if (!g_restart) return;
    fflush(NULL);
#ifdef __APPLE__
    if (!fork()) {
        for (int k = 0; k < 100 && !kill(getppid(), 0) && getppid() > 1; k++) usleep(100000);  /* this game is gone first */
        if (getenv("SR_UPDATE_TESTDIR")) {      /* tests: `open` passes nothing on, and the new game must stay in the test's own home folder */
            char home[1100], dir[1100];
            snprintf(home, sizeof home, "HOME=%s", getenv("HOME"));
            snprintf(dir, sizeof dir, "SR_UPDATE_TESTDIR=%s", getenv("SR_UPDATE_TESTDIR"));
            execl("/usr/bin/open", "open", "-n", g_app, "--env", home, "--env", dir, "--env", "SR_MINIMIZED=1", "--env", "SR_NOAUDIO=1", (char*)NULL);
        }
        execl("/usr/bin/open", "open", "-n", g_app, (char*)NULL);
        _exit(1);
    }
#else
    char* args[66] = {"/bin/sh", "./Sonic Riders.sh"};
    int n = 2;
    for (int i = 1; i < 62 && g_launch_argv[i]; i++) args[n++] = g_launch_argv[i];
    execv("/bin/sh", args);                     /* in place of this game: Steam goes on seeing it */
#endif
}
static int nap(void) { platform_sleep_ns(60000000ull); return 1; }
static int update_thread(void* arg) {
    (void)arg;
    const int join = update_running(), may = g_settings.auto_update && update_is_release(g_build_version);
    const uint64_t began = platform_now_ns();
    unsigned seen = 0, n = 0;
    char what = 0, was = 0, msg[224];
    long long a = 0, b = 0;
    remove(join ? WORK "none" : WORK "progress.txt");
    if (!join) start_updater(!may);
    int asked = join, late = 0;
    for (uint64_t heard = platform_now_ns(); platform_now_ns() - heard < SILENT_NS; nap()) {
        if (!read_progress(&n, &what, &a, &b) || n == seen) continue;
        seen = n;
        heard = platform_now_ns();
        if (what != was) rt_log("[update] %s", what == 'F' ? "found a new version" : what == 'D' ? "downloading" : what == 'I' ? "putting the files in place" : what == 'B' ? "building" :
                                what == 'Y' ? "ready" : what == 'U' ? "up to date" : what == 'T' ? "not installed by itself" : "it did not work out (build/update/log.txt)");
        was = what;
        if (what == 'U') return 0;
        if (!g_latest_set) read_found();
        if (what == 'T' || what == 'N') break;
        if (what == 'F' && !asked) {
            asked = 1;
            const int now = platform_now_ns() - began < HANDOVER_S * 1000000000ull && !netplay_in_session() && !online_lobby_visible() && !online_loading() &&
                            !getenv("SR_NET") && !getenv("SR_REPLAY") && !getenv("SR_RECORD");
            late = !now || g_launch_online;
            answer(late ? "later.txt" : "go.txt");
            if (late) {
                snprintf(msg, sizeof msg, "%s is out. It is installed when you close the game.", g_latest);
                overlay_set_banner(msg);
                platform_sleep_ns(10000000000ull);
                overlay_set_banner(NULL);
                return 0;
            }
        }
        if (strchr("DIB", what)) {
            if (what != g_what) g_a = g_b = 0;
            g_what = what;
            g_b = b;
            g_a = a;
            g_screen = 1;
        }
        if (what == 'Y') {
            rt_log("[update] %s is ready: starting it", g_latest);
            g_restart = 1;
            atexit(restart_at_exit);
            overlay_request_quit();
            platform_sleep_ns(60000000000ull);  /* the picture stays until the window closes */
        }
    }
    const int tried = g_screen;
    g_screen = 0;
    if (!g_latest_set) return 0;
    if (may && (tried || what == 'T')) snprintf(msg, sizeof msg, "%s could not be installed by itself, so you keep this version.\nInstall it as the first time: F1 > About.", g_latest);
    else snprintf(msg, sizeof msg, "Update available: %s. See what's new in F1 > About.", g_latest);
    overlay_set_banner(msg);
    platform_sleep_ns(tried ? 15000000000ull : 20000000000ull);
    overlay_set_banner(NULL);
    return 0;
}
#endif

int update_screen(char* what, long long* a, long long* b) {
#if defined(_WIN32) || defined(SR_UPDATE_SCRIPT)
    if (what) *what = g_what;
    if (a) *a = g_a;
    if (b) *b = g_b;
    return g_screen;
#else
    (void)what; (void)a; (void)b;
    return 0;
#endif
}

void update_check_start(void) {
#ifdef _WIN32
    for (int i = 0; i < 9; i++) {  /* the files an update renamed (launcher.cpp free_game_files); one still in use stays */
        wchar_t old[64];
        _snwprintf(old, 64, L"build\\host-mingw\\sonicriders.exe.old%d", i);
        DeleteFileW(old);
        _snwprintf(old, 64, L"build\\host-mingw\\SDL2.dll.old%d", i);
        DeleteFileW(old);
    }
    check_unpacked();  /* always, even with update checks off: no internet needed */
    if (g_unpacked[0] && !getenv("SR_NET") && !getenv("SR_REPLAY") && !getenv("SR_RECORD") && !getenv("SR_PERFTEST"))
        rt_thread_start(unbuilt_thread, NULL);
    int forced = getenv("SR_UPDATECHECK") != NULL;  /* testing: check even in a scripted run */
    if (!g_settings.update_check || getenv("SR_NOUPDATECHECK") || getenv("RECOMPLAUNCHER") || (!forced && (getenv("SR_INPUT") || getenv("SR_PERFTEST")))) return;
    int v[3];
    if (!update_parse_version(g_build_version, v)) return;  /* a build without a release tag */
    rt_thread_start(update_thread, NULL);
#elif defined(SR_UPDATE_SCRIPT)
    int v[3];
    if (!g_settings.update_check || getenv("SR_NOUPDATECHECK") || getenv("RECOMPLAUNCHER") || getenv("RECOMPLAUNCHER_DATA") ||
        (!getenv("SR_UPDATECHECK") && (getenv("SR_INPUT") || getenv("SR_PERFTEST"))) || !update_parse_version(g_build_version, v) || !find_script()) return;
    rt_thread_start(update_thread, NULL);
#endif
}
