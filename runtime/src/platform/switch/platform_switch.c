/* Switch platform layer: SD-card paths and log, threads, the guest memory window.
 *
 * Files (sdmc:/switch/sonicriders/):
 *   sonicriders.nro     the program
 *   *.iso               the user's own disc image (GXEE8P, the first .iso found)
 *   saves/card_a.raw    memory card in slot A (created formatted on first start)
 *   sonicriders.log     log of the last session
 *
 * Guest memory follows SwitchWakerHD (runtime/src/platform/core_switch.cpp): Horizon commits every
 * mapping, so a code-memory region is reserved for the whole physical window and only MEM1 (+ the
 * REL area) and the locked cache are backed, by mapping heap pages there. That needs
 * svcMapProcessCodeMemory, available when the Homebrew Menu runs in title mode (hold R while
 * starting a game); otherwise svcMapMemory into the stack region is used. */
#include <dirent.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <switch.h>

#include "runtime.h"

#define BASE_DIR "sdmc:/switch/sonicriders"

/* newlib declares C11 timespec_get but libnx does not provide it; CLOCK_REALTIME is also the clock
 * of cnd_timedwait's absolute deadlines */
int timespec_get(struct timespec* ts, int base) {
    if (base != TIME_UTC || clock_gettime(CLOCK_REALTIME, ts)) return 0;
    return base;
}

/* Sleep mode, HOME menu: the system's applet messages are logged (with how far the CPU tick counter
 * moved since the last one), and a monitor reports a stall: no new frame for 5 s while the game has
 * focus -> where every thread is (once per stall). It also logs a jump of the tick counter (which
 * shows whether the counter runs on while the console sleeps). */
static AppletHookCookie g_hook;
_Atomic int g_switch_log_input;  /* input_hid.c logs the next button press */
static void applet_hook(AppletHookType type, void* param) {
    (void)param;
    static uint64_t last;
    uint64_t now = armGetSystemTick();
    static const char* const names[] = {"focus state", "operation mode", "performance mode", "exit request",
                                        "resume (after sleep)", "capture button", "screenshot", "request to display"};
    rt_log("[applet] %s; focus %d, %.1f s since the previous message", type < 8 ? names[type] : "?",
           (int)appletGetFocusState(), last ? armTicksToNs(now - last) / 1e9 : 0.0);
    last = now;
    if (type == AppletHookType_OnResume || (type == AppletHookType_OnFocusState && appletGetFocusState() == AppletFocusState_InFocus))
        g_switch_log_input = 1;
    fflush(stderr);  /* rare; the log must hold it if the game hangs right after */
}

/* Handheld GPU clock: Nintendo's own 384 MHz configuration for games (the system default in handheld
 * is 307.2 MHz; CPU 1020 and memory 1331 MHz stay), as SwitchWakerHD does (its round 29: +5 fps where
 * the GPU was the limit). Not an overclock: an official profile, selected through apm, which needs
 * title mode. Only the handheld ("Normal") mode is changed; docked keeps the system's 768 MHz. The
 * previous configuration is restored at exit. SR_HANDHELD_GPU=0 (env.txt) leaves the clocks alone. */
#define APM_CONF_HANDHELD_GPU384 0x00020004u
static u32 g_apm_prev;
static int g_apm_set;
static void apm_restore(void) {
    if (g_apm_set) apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, g_apm_prev);
}
static int g_apm_ready = -1;  /* -1 not tried, 0 unavailable, 1 ready (previous configuration saved) */
void platform_set_handheld_gpu(int on) {
    const char* e = getenv("SR_HANDHELD_GPU");
    if (e && atoi(e) == 0) on = 0;  /* env.txt override: leave the clocks alone */
    if (g_apm_ready < 0) {
        if (!on) return;  /* nothing to change and nothing to restore yet */
        g_apm_ready = 0;
        Result rc = apmInitialize();
        if (R_FAILED(rc)) {
            rt_log("[switch] apm unavailable (0x%X; applet mode?): handheld GPU stays at 307 MHz", rc);
            return;
        }
        if (R_FAILED(apmGetPerformanceConfiguration(ApmPerformanceMode_Normal, &g_apm_prev))) return;
        g_apm_ready = 1;
        atexit(apm_restore);
    }
    if (g_apm_ready != 1) return;
    u32 want = on ? APM_CONF_HANDHELD_GPU384 : g_apm_prev;
    Result rc = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, want);
    g_apm_set = R_SUCCEEDED(rc);
    rt_log("[switch] handheld performance configuration -> 0x%08X (%s): rc 0x%X", want, on ? "GPU 384 MHz" : "system default", rc);
}

void platform_log_clocks(void) {
    u32 hz[3]={0};
    Result rc=clkrstInitialize();
    if (R_SUCCEEDED(rc)) {
        const PcvModuleId ids[]={PcvModuleId_CpuBus,PcvModuleId_GPU,PcvModuleId_EMC};
        for (int i=0;i<3;i++) {
            ClkrstSession s;
            if (R_SUCCEEDED(clkrstOpenSession(&s,ids[i],3))) {
                clkrstGetClockRate(&s,&hz[i]);
                clkrstCloseSession(&s);
            }
        }
        clkrstExit();
    }
    rt_log("[hardware] %s, CPU %.1f / GPU %.1f / MEM %.1f MHz (0 = unavailable; clock service rc 0x%X)",
           appletGetOperationMode()==AppletOperationMode_Console?"docked":"handheld",
           hz[0]/1000000.0,hz[1]/1000000.0,hz[2]/1000000.0,rc);
}

/* The installed Online forwarder can be restarted by Horizon as a fresh application.
 * Under Homebrew Menu or title override, restarting that title would open something
 * else. Never chain-load an NRO into the living process. */
int platform_restart_online(void) {
    u64 program = 0;
    if (R_FAILED(svcGetInfo(&program, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0)) ||
        appletGetAppletType() != AppletType_Application) return 0;
    if (program == 0x010053520D9B0000ull) return R_SUCCEEDED(appletRestartProgram(NULL, 0));
    if (program != 0x010053520D9A0000ull) return 0;
    /* Only the regular Riders forwarder needs a one-shot boot request. */
    FILE* flag=fopen(BASE_DIR "/online.once","wb");
    if (!flag) return 0;
    fclose(flag);
    if (R_SUCCEEDED(appletRestartProgram(NULL,0))) return 1;
    remove(BASE_DIR "/online.once");
    return 0;
}

void platform_init(void) {
    appletHook(&g_hook, applet_hook, NULL);  /* before the render thread runs appletMainLoop */
    mkdir(BASE_DIR, 0777);
    mkdir(BASE_DIR "/saves", 0777);
    if (remove(BASE_DIR "/online.once")==0) setenv("SR_ONLINE","1",1);
    /* Files beside the game (the Shoes and Shadow animations, auras, card poses, ...) are opened by their short
     * name. The working folder is the started program's own folder, so the online app in sonicriders-online/ (or a
     * forwarder) found none of them: no custom animations, no start stance, a wrong Shadow's Shoes model. */
    if (chdir(BASE_DIR) != 0) rt_log("[switch] could not enter %s", BASE_DIR);
    /* the previous session's log is kept (a relaunch would otherwise erase it) */
    remove(BASE_DIR "/sonicriders.prev.log");
    rename(BASE_DIR "/sonicriders.log", BASE_DIR "/sonicriders.prev.log");
    if (!freopen(BASE_DIR "/sonicriders.log", "w", stderr)) return;
    static char logbuf[64 * 1024];
    setvbuf(stderr, logbuf, _IOFBF, sizeof logbuf);  /* flushed by rt_log at most once a second */
    rt_log("[switch] Sonic Riders native port; log started");
    platform_log_clocks();
    /* debugging switches (SR_WATCHDOG, ...) as KEY=VALUE lines in env.txt, there being no environment */
    FILE* f = fopen(BASE_DIR "/env.txt", "r");
    if (f) {
        static char line[8192];  /* SR_INPUT scripts get long */
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            char* eq = strchr(line, '=');
            if (!eq || line[0] == '#') continue;
            *eq = 0;
            setenv(line, eq + 1, 1);
            rt_log("[switch] env %s=%s", line, eq + 1);
        }
        fclose(f);
    }
}

const char* platform_disc_path(void) {
    static char path[512] = BASE_DIR "/game.iso";
    DIR* d = opendir(BASE_DIR);
    if (d) {
        struct dirent* e;
        while ((e = readdir(d))) {
            size_t n = strlen(e->d_name);
            if (n > 4 && (!strcasecmp(e->d_name + n - 4, ".iso") || !strcasecmp(e->d_name + n - 4, ".gcm"))) {
                snprintf(path, sizeof path, BASE_DIR "/%s", e->d_name);
                break;
            }
        }
        closedir(d);
    }
    return path;
}

/* SR_CARD=<file> (env.txt): another memory card image (determinism tests run every machine on the same save) */
const char* platform_save_path(void) { return getenv("SR_CARD") ? getenv("SR_CARD") : BASE_DIR "/saves/card_a.raw"; }
const char* platform_settings_path(void) { return BASE_DIR "/settings.ini"; }
const char* platform_mods_dir(void) { return BASE_DIR "/mods"; }

uint64_t platform_now_ns(void) { return armTicksToNs(armGetSystemTick()); }  /* the CPU's tick counter */
void platform_sleep_ns(uint64_t ns) { svcSleepThread((s64)ns); }

/* the console's local clock (time service), for the GameCube RTC */
void platform_local_time(int* year, int* month, int* day, int* hour, int* minute, int* second) {
    u64 now = 0;
    TimeCalendarTime ct = {0};
    TimeCalendarAdditionalInfo info;
    if (R_FAILED(timeGetCurrentTime(TimeType_Default, &now)) || R_FAILED(timeToCalendarTimeWithMyRule(now, &ct, &info))) {
        static int warned;
        if (!warned++) rt_log("[switch] the time service failed: the game's clock starts at 2000-01-01");
        ct.year = 2000; ct.month = 1; ct.day = 1;
    }
    *year = ct.year; *month = ct.month; *day = ct.day;
    *hour = ct.hour; *minute = ct.minute; *second = ct.second;
}

/* ---- threads: libnx gives threads created without attributes a 128 KiB stack ---- */
typedef struct { int (*fn)(void*); void* arg; } Start;
static void* trampoline(void* p) {
    Start s = *(Start*)p;
    free(p);
    s.fn(s.arg);
    return NULL;
}
void rt_thread_start(int (*fn)(void*), void* arg) {
    Start* s = malloc(sizeof *s);
    s->fn = fn;
    s->arg = arg;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 4 << 20);
    pthread_t t;
    if (pthread_create(&t, &a, trampoline, s)) rt_fatal("cannot create a thread");
    pthread_attr_destroy(&a);
}

/* Horizon runs the highest-priority ready thread of a core and does not time-slice equal ones: a busy
 * thread one step below the others yields to them whenever they wake */
void rt_thread_lower_priority(void) {
    s32 prio = 0x2C;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)prio + 1);
    if (R_FAILED(rc)) rt_log("[switch] svcSetThreadPriority(%d) failed (0x%X)", prio + 1, rc);
}

/* one step above: preempts the render thread on its core whenever it wakes (the audio mixer must
 * finish each 5 ms frame in time; the render thread can run for a whole video frame) */
void rt_thread_raise_priority(void) {
    s32 prio = 0x2C;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)prio - 1);
    if (R_FAILED(rc)) rt_log("[switch] svcSetThreadPriority(%d) failed (0x%X)", prio - 1, rc);
}

void rt_thread_pin(int core) {
    Result rc = svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core);
    if (R_FAILED(rc)) rt_log("[switch] svcSetThreadCoreMask(%d) failed (0x%X)", core, rc);
}

/* ---- guest memory window (ppc_mem_base_var is defined in memory.c) ---- */

static const struct { uint32_t start, size; } k_ranges[] = {
    {0x00000000, GUEST_RAM_SIZE},              /* MEM1 + the REL area above it */
    {LOCKED_CACHE_PHYS, 0x10000},              /* the 16 KiB locked cache (mapped in 64 KiB) */
};

/* Map heap pages over [window + start, +size) for each guest range. Code memory (title mode) is
 * tried first, as on SwitchWakerHD; svcMapMemory into the stack region is the fallback (also what
 * emulators allow: they do not give homebrew its own process handle). */
static int map_ranges(uint8_t* window, int code) {
    Handle self = envGetOwnProcessHandle();
    for (size_t i = 0; i < sizeof k_ranges / sizeof k_ranges[0]; i++) {
        void* backing = aligned_alloc(0x1000, k_ranges[i].size);
        if (!backing) rt_fatal("out of memory for guest RAM");
        memset(backing, 0, k_ranges[i].size);
        uint8_t* dst = window + k_ranges[i].start;
        Result rc;
        if (code) {
            rc = svcMapProcessCodeMemory(self, (u64)dst, (u64)backing, k_ranges[i].size);
            if (R_SUCCEEDED(rc)) {
                rc = svcSetProcessMemoryPermission(self, (u64)dst, k_ranges[i].size, Perm_Rw);
                if (R_FAILED(rc)) rt_fatal("svcSetProcessMemoryPermission %08X failed (0x%X)", k_ranges[i].start, rc);
            }
        } else {
            rc = svcMapMemory(dst, backing, k_ranges[i].size);
        }
        if (R_FAILED(rc)) {
            if (code && i == 0) {
                free(backing);
                rt_log("[mem] code memory mapping failed (0x%X); using svcMapMemory", rc);
                return 0;
            }
            rt_fatal("%s %08X failed (0x%X)", code ? "svcMapProcessCodeMemory" : "svcMapMemory", k_ranges[i].start, rc);
        }
    }
    return 1;
}

static int try_window(int code) {
    const uint64_t window_size = 0x20010000ull;
    virtmemLock();
    void* window = code ? virtmemFindCodeMemory(window_size, 0x10000) : virtmemFindStack(window_size, 0x10000);
    VirtmemReservation* rv = window ? virtmemAddReservation(window, window_size) : NULL;
    virtmemUnlock();
    if (!rv) rt_fatal("cannot reserve the guest address window");
    if (!map_ranges((uint8_t*)window, code)) {
        virtmemLock();
        virtmemRemoveReservation(rv);
        virtmemUnlock();
        return 0;
    }
    ppc_mem_base_var = (uint8_t*)window;
    rt_log("[mem] guest window at %p (%s)", window, code ? "code memory" : "svcMapMemory");
    return 1;
}

void mem_init(void) {
    int code = envIsSyscallHinted(0x77) && envIsSyscallHinted(0x73) && envGetOwnProcessHandle() != INVALID_HANDLE;
    if (!(code && try_window(1)) && !try_window(0)) rt_fatal("cannot map guest memory");
}

/* Sampling profiler (SR_PROFILE=1 in env.txt): a thread on core 2 reads g_ppc_cur_fn, the guest
 * function entered last on the game core or a PROF_* tag for runtime work, every millisecond, and
 * logs the 30 most frequent every 10 seconds. A sample is charged to the last function entered, so a
 * caller's own code after a call returns counts for the callee: a leaf-heavy approximation, enough
 * to see where the time goes on the hardware (the desktop build samples real instruction
 * pointers, platform/host/profile_win.c). */
#define PROF_BUCKETS 16384u
static struct { uint32_t fn, lr, count; } g_prof[PROF_BUCKETS];
static uint32_t g_prof_samples, g_prof_overflow;

static void prof_report(void) {
    uint32_t n = g_prof_samples;
    if (!n) return;
    rt_log("[profile] %u samples (1 ms) over the last 10 s: last function entered on the game core, and its return address:", n);
    for (int k = 0; k < 30; k++) {
        uint32_t best = 0, bi = 0;
        for (uint32_t i = 0; i < PROF_BUCKETS; i++)
            if (g_prof[i].count > best) { best = g_prof[i].count; bi = i; }
        if (!best) break;
        uint32_t fn = g_prof[bi].fn, lr = g_prof[bi].lr;
        const char* tag = fn == PROF_IDLE ? " (idle)" : fn == PROF_DRAW ? " (draw processing)" : fn == PROF_PIPE ? " (GX FIFO)" : fn == PROF_SWITCH ? " (thread switch)" : fn == PROF_RESUMED ? " (resumed thread)" : "";
        if (*tag) rt_log("[profile]   %5.1f%%  %08X%s", 100.0 * best / n, fn, tag);
        else rt_log("[profile]   %5.1f%%  %08X  from %08X", 100.0 * best / n, fn, lr);
        g_prof[bi].count = 0;
    }
    if (g_prof_overflow) rt_log("[profile]   (%u samples lost: table full)", g_prof_overflow);
    memset(g_prof, 0, sizeof g_prof);
    g_prof_samples = g_prof_overflow = 0;
}

static int prof_thread(void* arg) {
    (void)arg;
    rt_thread_pin(2);
    uint64_t next_report = armGetSystemTick() + armNsToTicks(10000000000ull);
    for (;;) {
        svcSleepThread(1000000);
        uint32_t fn = g_ppc_cur_fn, lr = fn >= 0xF0000000u ? 0 : g_ppc_cur_lr;
        uint32_t h = ((fn ^ (lr * 31u)) * 2654435761u) >> 18;
        for (uint32_t probe = 0;; probe++) {
            uint32_t i = (h + probe) & (PROF_BUCKETS - 1);
            if (g_prof[i].fn == fn && g_prof[i].lr == lr && g_prof[i].count) { g_prof[i].count++; break; }
            if (!g_prof[i].count) { g_prof[i].fn = fn; g_prof[i].lr = lr; g_prof[i].count = 1; break; }
            if (probe == 64) { g_prof_overflow++; break; }
        }
        g_prof_samples++;
        if (armGetSystemTick() >= next_report) {
            prof_report();
            next_report = armGetSystemTick() + armNsToTicks(10000000000ull);
        }
    }
    return 0;
}

void sched_dump(void);
void mmio_dump(void);
unsigned long long gx_frames_presented(void);
static int stall_thread(void* arg) {
    (void)arg;
    rt_thread_pin(2);
    unsigned long long last_frames = gx_frames_presented();
    unsigned still = 0;
    int reported = 0;
    uint64_t prev = armGetSystemTick();
    for (;;) {
        svcSleepThread(1000000000);
        uint64_t now = armGetSystemTick();
        double gap = armTicksToNs(now - prev) / 1e9;
        if (gap > 3.0) rt_log("[clock] the tick counter moved %.1f s during a 1 s wait (sleep or suspension)", gap);
        prev = now;
        unsigned long long f = gx_frames_presented();
        if (f != last_frames || appletGetFocusState() != AppletFocusState_InFocus) {
            if (reported && f != last_frames) rt_log("[stall] frames again after %u s", still);
            last_frames = f;
            still = 0;
            reported = 0;
            continue;
        }
        if (++still == 5 && !reported) {
            reported = 1;
            rt_log("[stall] no new frame for 5 s with focus (frame %llu, retrace %u): state follows", f, vi_field_count());
            mmio_dump();
            sched_dump();
            fflush(stderr);
        }
    }
    return 0;
}

void profile_register_thread(void) {}
void profile_start(void) {
    rt_thread_start(stall_thread, NULL);
    if (!getenv("SR_PROFILE")) return;
    rt_log("[profile] sampling the game core every 1 ms (SR_PROFILE); reports every 10 s");
    rt_thread_start(prof_thread, NULL);
}
void profile_dump(void) {}

void platform_sample_threads(void) {}  /* desktop debugging only */
