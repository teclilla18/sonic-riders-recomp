/* Diagnostic capture for one player's device (SR_DIAG=1; the Android diagnostic app sets it, see
 * GameActivity.java). Everything goes to the folder diag/ next to the log, and the app zips it for the player:
 *   - frames-<session>.csv: one line per presented game frame (the drop report's split, the GPU time, pacing
 *     state at 30 or 60), menus and races alike;
 *   - sensors-<session>.csv: once a second, every CPU core's clock, the GPU clock / busy / temperature where the
 *     kernel lets an app read them (Adreno kgsl), every thermal zone, and each of our threads' CPU time and core;
 *   - in the log, every 10 s, the sampling profiler (the Switch's SR_PROFILE: the guest function entered last on
 *     the game thread, sampled every millisecond) and a short [diag] summary.
 * Linux/Android only (sysfs, /proc); elsewhere diag_start does nothing. Nothing personal is read: clocks,
 * temperatures and our own process's threads. */
#include "diag.h"
#include "runtime.h"
#include "ppc.h"
#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__linux__) || defined(__ANDROID__)
#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

extern const char g_build_version[];
double platform_gpu_frame_ms(void);
int frame_pacing_at_30(void);

static int g_on = -1;
static char g_session[32];
static FILE* g_frames;
static pthread_mutex_t g_frames_lock = PTHREAD_MUTEX_INITIALIZER;
static double g_t0;

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int diag_enabled(void) {
    if (g_on < 0) {
        const char* e = getenv("SR_DIAG");
        g_on = e && *e && *e != '0';
    }
    return g_on;
}

/* ---- per-frame timing ---- */
static struct {  /* the last second's frames, for the 10 s summary */
    unsigned n, at30, over17, over34;
    double total, worst, game, draws, wait, gpu;
    unsigned gpun;
} g_win;
static pthread_mutex_t g_win_lock = PTHREAD_MUTEX_INITIALIZER;

void diag_frame(const DropFrame* f, int in_race, int paused) {
    if (!diag_enabled() || !g_frames) return;
    double gpu = platform_gpu_frame_ms();
    int at30 = frame_pacing_at_30();
    pthread_mutex_lock(&g_frames_lock);
    fprintf(g_frames, "%.3f,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%u,%u,%.2f,%d\n", now_s() - g_t0, in_race,
            paused, (double)settings_internal_scale(), f->total, f->game, f->idle, f->draws, f->tex, f->wait, f->disc, f->ndraws,
            f->newtex, gpu, at30);
    pthread_mutex_unlock(&g_frames_lock);
    pthread_mutex_lock(&g_win_lock);
    g_win.n++;
    g_win.at30 += at30 != 0;
    g_win.over17 += f->total > 17.5f;
    g_win.over34 += f->total > 34.0f;
    g_win.total += f->total;
    g_win.game += f->game;
    g_win.draws += f->draws;
    g_win.wait += f->wait;
    if (f->total > g_win.worst) g_win.worst = f->total;
    if (gpu > 0) g_win.gpu += gpu, g_win.gpun++;
    pthread_mutex_unlock(&g_win_lock);
}

/* ---- sampling profiler (as platform_switch.c) ---- */
#define PROF_BUCKETS 16384u
static struct { uint32_t fn, lr, count; } g_prof[PROF_BUCKETS];
static uint32_t g_prof_samples, g_prof_overflow;
static pthread_mutex_t g_prof_lock = PTHREAD_MUTEX_INITIALIZER;

static void prof_report(void) {
    pthread_mutex_lock(&g_prof_lock);
    uint32_t n = g_prof_samples;
    if (n) {
        rt_log("[profile] %u samples (1 ms) over the last 10 s: last function entered on the game thread, and its return address:", n);
        for (int k = 0; k < 40; k++) {
            uint32_t best = 0, bi = 0;
            for (uint32_t i = 0; i < PROF_BUCKETS; i++)
                if (g_prof[i].count > best) best = g_prof[i].count, bi = i;
            if (!best) break;
            uint32_t fn = g_prof[bi].fn, lr = g_prof[bi].lr;
            const char* tag = fn == PROF_IDLE ? " (idle)" : fn == PROF_DRAW ? " (draw processing)" : fn == PROF_PIPE ? " (GX FIFO)"
                            : fn == PROF_SWITCH ? " (thread switch)" : fn == PROF_RESUMED ? " (resumed thread)" : "";
            if (*tag) rt_log("[profile]   %5.1f%%  %08X%s", 100.0 * best / n, fn, tag);
            else rt_log("[profile]   %5.1f%%  %08X  from %08X", 100.0 * best / n, fn, lr);
            g_prof[bi].count = 0;
        }
        if (g_prof_overflow) rt_log("[profile]   (%u samples lost: table full)", g_prof_overflow);
    }
    memset(g_prof, 0, sizeof g_prof);
    g_prof_samples = g_prof_overflow = 0;
    pthread_mutex_unlock(&g_prof_lock);
}

static void* prof_thread(void* arg) {
    (void)arg;
    struct timespec ms = {0, 1000000};
    for (;;) {
        nanosleep(&ms, NULL);
        uint32_t fn = g_ppc_cur_fn, lr = fn >= 0xF0000000u ? 0 : g_ppc_cur_lr;
        uint32_t h = ((fn ^ (lr * 31u)) * 2654435761u) >> 18;
        pthread_mutex_lock(&g_prof_lock);
        for (uint32_t probe = 0;; probe++) {
            uint32_t i = (h + probe) & (PROF_BUCKETS - 1);
            if (g_prof[i].fn == fn && g_prof[i].lr == lr && g_prof[i].count) { g_prof[i].count++; break; }
            if (!g_prof[i].count) { g_prof[i].fn = fn; g_prof[i].lr = lr; g_prof[i].count = 1; break; }
            if (probe == 64) { g_prof_overflow++; break; }
        }
        g_prof_samples++;
        pthread_mutex_unlock(&g_prof_lock);
    }
    return NULL;
}

/* ---- sensors ---- */
static int read_text(const char* path, char* out, size_t n) {
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    size_t k = fread(out, 1, n - 1, f);
    fclose(f);
    out[k] = 0;
    out[strcspn(out, "\r\n")] = 0;
    return k > 0;
}
static long read_long(const char* path) {
    char b[64];
    return read_text(path, b, sizeof b) ? strtol(b, NULL, 10) : -1;
}

enum { MAX_CPU = 16, MAX_ZONE = 96, MAX_TASK = 64 };
static int g_ncpu, g_nzone;
static int g_zone_id[MAX_ZONE];
static const char* const g_gpu_files[] = {  /* Adreno (kgsl); other GPUs: none of these exist, the columns stay -1 */
    "/sys/class/kgsl/kgsl-3d0/gpuclk", "/sys/class/kgsl/kgsl-3d0/devfreq/cur_freq",
    "/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage", "/sys/class/kgsl/kgsl-3d0/temp",
    "/sys/class/kgsl/kgsl-3d0/max_gpuclk", "/sys/class/kgsl/kgsl-3d0/thermal_pwrlevel",
};
static struct { int tid; unsigned long long ticks; } g_task[MAX_TASK];
static int g_ntask;

static void sensors_header(FILE* f) {
    char path[160], b[128];
    for (g_ncpu = 0; g_ncpu < MAX_CPU; g_ncpu++) {
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", g_ncpu);
        long mx = read_long(path);
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d", g_ncpu);
        struct stat st;
        if (stat(path, &st) != 0) break;
        rt_log("[diag] cpu%d max %ld kHz", g_ncpu, mx);
    }
    for (size_t i = 0; i < sizeof g_gpu_files / sizeof *g_gpu_files; i++)
        rt_log("[diag] %s: %s", g_gpu_files[i], read_text(g_gpu_files[i], b, sizeof b) ? b : "(not readable)");
    if (read_text("/sys/class/kgsl/kgsl-3d0/gpu_model", b, sizeof b)) rt_log("[diag] GPU model %s", b);
    if (read_text("/sys/class/kgsl/kgsl-3d0/devfreq/available_frequencies", b, sizeof b)) rt_log("[diag] GPU clocks %s", b);
    if (read_text("/sys/class/kgsl/kgsl-3d0/devfreq/governor", b, sizeof b)) rt_log("[diag] GPU governor %s", b);
    DIR* d = opendir("/sys/class/thermal");
    for (struct dirent* e; d && (e = readdir(d)) && g_nzone < MAX_ZONE;) {
        int id;
        if (sscanf(e->d_name, "thermal_zone%d", &id) != 1) continue;
        snprintf(path, sizeof path, "/sys/class/thermal/thermal_zone%d/temp", id);
        if (read_long(path) == -1) continue;
        g_zone_id[g_nzone++] = id;
    }
    if (d) closedir(d);
    fprintf(f, "t");
    for (int c = 0; c < g_ncpu; c++) fprintf(f, ",cpu%d_khz", c);
    fprintf(f, ",gpuclk,gpu_cur_freq,gpu_busy_pct,gpu_temp,gpu_max_clk,gpu_thermal_level");
    for (int z = 0; z < g_nzone; z++) {
        snprintf(path, sizeof path, "/sys/class/thermal/thermal_zone%d/type", g_zone_id[z]);
        if (!read_text(path, b, sizeof b)) snprintf(b, sizeof b, "zone%d", g_zone_id[z]);
        for (char* p = b; *p; p++)
            if (*p == ',') *p = '_';
        fprintf(f, ",%s", b);
    }
    fprintf(f, ",threads(name:cpu%%:core)\n");
    rt_log("[diag] %d CPU cores, %d readable thermal zones", g_ncpu, g_nzone);
}

static void sensors_row(FILE* f, double dt, char* busy, size_t busy_n) {
    char path[160], b[96];
    fprintf(f, "%.1f", now_s() - g_t0);
    for (int c = 0; c < g_ncpu; c++) {
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", c);
        fprintf(f, ",%ld", read_long(path));
    }
    for (size_t i = 0; i < sizeof g_gpu_files / sizeof *g_gpu_files; i++) {
        if (!read_text(g_gpu_files[i], b, sizeof b)) strcpy(b, "-1");
        for (char* p = b; *p; p++)
            if (*p == ',') *p = ' ';
        fprintf(f, ",%s", b);
    }
    for (int z = 0; z < g_nzone; z++) {
        snprintf(path, sizeof path, "/sys/class/thermal/thermal_zone%d/temp", g_zone_id[z]);
        fprintf(f, ",%ld", read_long(path));
    }
    /* our threads: CPU time since the last row and the core they last ran on */
    long hz = sysconf(_SC_CLK_TCK);
    DIR* d = opendir("/proc/self/task");
    busy[0] = 0;
    size_t used = 0;
    fprintf(f, ",");
    for (struct dirent* e; d && (e = readdir(d));) {
        int tid = atoi(e->d_name);
        if (tid <= 0) continue;
        char stat[512];
        snprintf(path, sizeof path, "/proc/self/task/%d/stat", tid);
        if (!read_text(path, stat, sizeof stat)) continue;
        char* open = strchr(stat, '(');
        char* close = strrchr(stat, ')');
        if (!open || !close) continue;
        char name[32];
        size_t ln = (size_t)(close - open - 1) < sizeof name - 1 ? (size_t)(close - open - 1) : sizeof name - 1;
        memcpy(name, open + 1, ln);
        name[ln] = 0;
        for (char* p = name; *p; p++)
            if (*p == ',' || *p == ' ' || *p == ':') *p = '_';
        /* fields after ')': state(3) ... utime(14) stime(15) ... processor(39) */
        unsigned long long ut = 0, st = 0;
        int cpu = -1, field = 3;
        char* save = NULL;
        for (char* p = strtok_r(close + 2, " ", &save); p; p = strtok_r(NULL, " ", &save), field++) {
            if (field == 14) ut = strtoull(p, NULL, 10);
            else if (field == 15) st = strtoull(p, NULL, 10);
            else if (field == 39) { cpu = atoi(p); break; }
        }
        unsigned long long ticks = ut + st, prev = ticks;
        int slot = -1;
        for (int i = 0; i < g_ntask; i++)
            if (g_task[i].tid == tid) { slot = i; prev = g_task[i].ticks; break; }
        if (slot < 0 && g_ntask < MAX_TASK) slot = g_ntask++, g_task[slot].tid = tid;
        if (slot >= 0) g_task[slot].ticks = ticks;
        double pct = dt > 0 && hz > 0 ? 100.0 * (double)(ticks - prev) / hz / dt : 0;
        if (pct < 1.0) continue;
        fprintf(f, "%s:%.0f:%d ", name, pct, cpu);
        if (pct >= 20.0 && used + 40 < busy_n) used += (size_t)snprintf(busy + used, busy_n - used, " %s %.0f%%@%d", name, pct, cpu);
    }
    if (d) closedir(d);
    fprintf(f, "\n");
}

static void* sensor_thread(void* arg) {
    (void)arg;
    char name[96];
    snprintf(name, sizeof name, "diag/sensors-%s.csv", g_session);
    FILE* f = fopen(name, "w");
    if (!f) {
        rt_log("[diag] cannot write %s", name);
        return NULL;
    }
    sensors_header(f);
    double last = now_s();
    int tick = 0;
    char busy[512];
    for (;;) {
        struct timespec s = {1, 0};
        nanosleep(&s, NULL);
        double t = now_s();
        sensors_row(f, t - last, busy, sizeof busy);
        last = t;
        fflush(f);
        pthread_mutex_lock(&g_frames_lock);
        if (g_frames) fflush(g_frames);
        pthread_mutex_unlock(&g_frames_lock);
        if (++tick % 10 == 0) {
            pthread_mutex_lock(&g_win_lock);
            if (g_win.n) {
                char gpu[24] = "n/a";
                if (g_win.gpun) snprintf(gpu, sizeof gpu, "%.1f", g_win.gpu / g_win.gpun);
                rt_log("[diag] last 10 s: %.1f fps, %u frames over 17.5 ms, %u over 34 ms, worst %.0f ms, at 30: %.0f%%; "
                       "avg ms game %.1f draws %.1f wait %.1f GPU %s; resolution %.2fx; busy threads:%s",
                       g_win.n * 1000.0 / g_win.total, g_win.over17, g_win.over34, g_win.worst, 100.0 * g_win.at30 / g_win.n,
                       g_win.game / g_win.n, g_win.draws / g_win.n, g_win.wait / g_win.n, gpu, (double)settings_internal_scale(), busy);
            }
            memset(&g_win, 0, sizeof g_win);
            pthread_mutex_unlock(&g_win_lock);
            prof_report();
        }
        fflush(stderr);
    }
    return NULL;
}

void diag_start(void) {
    if (!diag_enabled()) return;
    g_t0 = now_s();
    time_t t = time(NULL);
    strftime(g_session, sizeof g_session, "%Y%m%d-%H%M%S", localtime(&t));
    mkdir("diag", 0777);
    char name[96];
    snprintf(name, sizeof name, "diag/frames-%s.csv", g_session);
    g_frames = fopen(name, "w");
    if (g_frames)
        fprintf(g_frames, "t,in_race,paused,resolution_x,total_ms,game_ms,idle_ms,draws_ms,tex_ms,wait_ms,disc_ms,draws,new_textures,gpu_ms,pacing_at_30\n");
    rt_log("[diag] diagnostic capture on (SR_DIAG), session %s, build %s; files in diag/", g_session, g_build_version);
    rt_log("[diag] settings: framerate %d, picture rate %d, resolution %d (%.2fx), MSAA %d, bloom %d",
           g_settings.framerate, g_settings.pc_fps, g_settings.resolution, (double)settings_internal_scale(), g_settings.msaa,
           g_settings.bloom);
    pthread_t th;
    pthread_create(&th, NULL, sensor_thread, NULL);
    pthread_detach(th);
    rt_log("[profile] sampling the game thread every 1 ms (SR_DIAG); reports every 10 s");
    pthread_create(&th, NULL, prof_thread, NULL);
    pthread_detach(th);
}
#else
int diag_enabled(void) { return 0; }
void diag_frame(const DropFrame* f, int in_race, int paused) { (void)f, (void)in_race, (void)paused; }
void diag_start(void) {}
#endif
