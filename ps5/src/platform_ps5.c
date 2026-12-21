/*
 * Sonic Riders for the PlayStation 5 - the runtime's platform layer (runtime/src/runtime.h).
 *
 * The title folder, /app0 (/data/homebrew/<TITLE_ID> on the console), holds everything: the player's disc
 * image, saves/, settings.ini, mods/, the pipeline cache and the logs. The log is klog (standard error,
 * src/startup.c) and also sonicriders.log in the title folder, written by a thread once a second.
 *
 * Guest memory is the window memory.c reserves on other systems, made with the platform layer's virtual
 * ranges: a title's anonymous mappings come out of its small flexible budget, a committed range out of
 * direct memory (ps5platform/shm.h).
 *
 * SPDX-License-Identifier: MIT
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <limits.h>
#include <unistd.h>

#include <ps5platform/shm.h>

#include "platform.h"
#include "runtime.h"
#include "sr_ps5.h"

#define TITLE_DIR "/app0"
#define LOG_FILE TITLE_DIR "/sonicriders.log"

uint64_t sceKernelGetTscFrequency(void);

/* ------------------------------------------------------------------------------------------------- time */

static uint64_t g_tsc_mult; /* ns = tsc * g_tsc_mult >> 32 */

static void
time_init(void)
{
   uint64_t hz = sceKernelGetTscFrequency();
   if (hz < 1000000)
      hz = 1600000000; /* never seen; a plausible rate rather than a division by zero */
   g_tsc_mult = (uint64_t)(((unsigned __int128)1000000000u << 32) / hz);
}

/* Called thousands of times a frame: the time stamp counter, not a system call. */
uint64_t
platform_now_ns(void)
{
   return (uint64_t)(((unsigned __int128)__builtin_ia32_rdtsc() * g_tsc_mult) >> 32);
}

/* The AI clock (dsp.c) paces the game's sound with this: the kernel's sleep for the bulk, the last part spun. */
void
platform_sleep_ns(uint64_t ns)
{
   const uint64_t end = platform_now_ns() + ns;
   if (ns > 600000) {
      const uint64_t coarse = ns - 400000;
      struct timespec ts = {(time_t)(coarse / 1000000000u), (long)(coarse % 1000000000u)};
      nanosleep(&ts, NULL);
   }
   while (platform_now_ns() < end)
      __builtin_ia32_pause();
}

void
platform_local_time(int *year, int *month, int *day, int *hour, int *minute, int *second)
{
   time_t now = time(NULL);
   struct tm t;
   if (!localtime_r(&now, &t))
      memset(&t, 0, sizeof(t));
   *year = t.tm_year + 1900;
   *month = t.tm_mon + 1;
   *day = t.tm_mday;
   *hour = t.tm_hour;
   *minute = t.tm_min;
   *second = t.tm_sec;
}

/* ------------------------------------------------------------------------------------------------ files */

static char g_disc[PATH_MAX];

static int
ends_with_iso(const char *name)
{
   const size_t n = strlen(name);
   return n > 4 && name[n - 4] == '.' && tolower((unsigned char)name[n - 3]) == 'i' &&
          tolower((unsigned char)name[n - 2]) == 's' && tolower((unsigned char)name[n - 1]) == 'o';
}

/* The largest .iso in `dir` (the disc is 1.4 GB; a stray small file is not it), into g_disc. */
static void
find_iso(const char *dir)
{
   DIR *d = opendir(dir);
   if (!d)
      return;
   long long best = -1;
   struct dirent *e;
   while ((e = readdir(d)) != NULL) {
      if (e->d_name[0] == '.' || !ends_with_iso(e->d_name))
         continue;
      char path[PATH_MAX];
      snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
      struct stat st;
      if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && (long long)st.st_size > best) {
         best = (long long)st.st_size;
         snprintf(g_disc, sizeof(g_disc), "%s", path);
      }
   }
   closedir(d);
}

static void ps5_stop(const char *message);

const char *
platform_disc_path(void)
{
   if (g_disc[0])
      return g_disc;
   find_iso(TITLE_DIR);
   if (!g_disc[0])
      find_iso(TITLE_DIR "/baserom");
   if (!g_disc[0]) {
      rt_log("[ps5] no disc image (*.iso) in %s", TITLE_DIR);
      ps5_stop("Sonic Riders needs your disc image: copy your own Sonic Riders (USA) .iso into this game's "
               "folder (/data/homebrew/" PS5_TITLE_ID "), then start it again.");
   }
   rt_log("[ps5] disc image: %s", g_disc);
   return g_disc;
}

const char *platform_save_path(void) { return TITLE_DIR "/saves/card_a.raw"; }
const char *platform_settings_path(void) { return TITLE_DIR "/settings.ini"; }
const char *platform_mods_dir(void) { return TITLE_DIR "/mods"; }
void platform_set_handheld_gpu(int on) { (void)on; }

/* "Reopen in Online": a title cannot start itself again. */
int
platform_restart_online(void)
{
   rt_log("[ps5] restarting into Online is not available on the PS5");
   return 0;
}

/* ------------------------------------------------------------------------------------------------- log */

static FILE *g_log;
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;

/* runtime/src/log.c: every line rt_log writes to klog also goes to sonicriders.log */
void
ps5_log_line(const char *text)
{
   if (!g_log)
      return;
   pthread_mutex_lock(&g_log_lock);
   fputs(text, g_log);
   fputc('\n', g_log);
   pthread_mutex_unlock(&g_log_lock);
}

static void
log_flush(void)
{
   if (!g_log)
      return;
   pthread_mutex_lock(&g_log_lock);
   fflush(g_log);
   pthread_mutex_unlock(&g_log_lock);
}

static void *
log_flusher(void *unused)
{
   (void)unused;
   for (;;) {
      sleep(1);
      log_flush();
   }
   return NULL;
}

static void
log_open(void)
{
   remove(TITLE_DIR "/sonicriders.prev.log");
   rename(LOG_FILE, TITLE_DIR "/sonicriders.prev.log");
   g_log = fopen(LOG_FILE, "w");
   if (!g_log) {
      ps5_say("cannot write %s (errno %d): the log is in klog only", LOG_FILE, errno);
      return;
   }
   static char buffer[64 * 1024];
   setvbuf(g_log, buffer, _IOFBF, sizeof(buffer));
   pthread_t thread;
   if (pthread_create(&thread, NULL, log_flusher, NULL) == 0)
      pthread_detach(thread);
}

/* env.txt in the title folder: KEY=VALUE lines become the environment, the way a PC build takes its debug
 * switches (SR_WATCHDOG, SR_TEST_MENU, ... in NOTES.md). */
static void
env_load(void)
{
   FILE *f = fopen(TITLE_DIR "/env.txt", "r");
   if (!f)
      return;
   char line[4096];
   while (fgets(line, sizeof(line), f)) {
      line[strcspn(line, "\r\n")] = 0;
      char *eq = strchr(line, '=');
      if (!eq || line[0] == '#')
         continue;
      *eq = 0;
      setenv(line, eq + 1, 1);
      rt_log("[ps5] env.txt: %s=%s", line, eq + 1);
   }
   fclose(f);
}

void ps5_log_memory(const char *when); /* src/shims.c */
void ps5_scan_stack(const char *why);  /* src/shims.c */
void catchReturnFromMain(int status);  /* src/platform.c */

/* A message on screen and in the log, then the title closes through the shell (no crash report). */
static void
ps5_stop(const char *message)
{
   ps5_title_notify(message);
   fflush(stderr);
   log_flush();
   sleep(4); /* the notification shows before the title goes */
   catchReturnFromMain(1);
}

/* the file log written now, as before a call that could take the title down (keyboard_ps5.c) */
void
ps5_log_flush(void)
{
   fflush(stderr);
   log_flush();
}

/* runtime/src/log.c: rt_fatal's message, already in the log */
_Noreturn void
ps5_fatal(const char *text)
{
   char message[600];
   snprintf(message, sizeof(message), "FATAL: %s", text);
   ps5_log_line(message);
   snprintf(message, sizeof(message), "Sonic Riders stopped: %s", text);
   ps5_scan_stack("rt_fatal");
   ps5_log_memory("at the fatal error");
   ps5_stop(message);
   for (;;)
      sleep(1);
}

void
platform_init(void)
{
   time_init();
   log_open();
   mkdir(TITLE_DIR "/saves", 0777);
   env_load();
   rt_log("[ps5] title folder %s; time stamp counter %llu Hz", TITLE_DIR,
          (unsigned long long)sceKernelGetTscFrequency());
}

/* ------------------------------------------------------------------------------------------ guest memory */


void
mem_init(void)
{
   const size_t window = ((size_t)LOCKED_CACHE_PHYS + LOCKED_CACHE_SIZE + 0xFFFF) & ~(size_t)0xFFFF;
   void *w = NULL;
   int r = ps5_vrange_reserve(window, NULL, 0x10000, &w);
   if (r != 0 || !w)
      rt_fatal("cannot reserve the guest window (%zu MiB): 0x%08x", window >> 20, (unsigned)r);
   r = ps5_vrange_commit(w, GUEST_RAM_SIZE, PS5_SHM_READ | PS5_SHM_WRITE);
   if (r == 0)
      r = ps5_vrange_commit((uint8_t *)w + LOCKED_CACHE_PHYS, LOCKED_CACHE_SIZE, PS5_SHM_READ | PS5_SHM_WRITE);
   if (r != 0)
      rt_fatal("cannot back guest memory: 0x%08x", (unsigned)r);
   ppc_mem_base_var = w;
   rt_log("[mem] guest window at %p (MEM1 %u MiB + locked cache, direct memory)", w, MEM1_SIZE >> 20);
}

/* ---------------------------------------------------------------------------------------------- threads */

typedef struct {
   int (*fn)(void *);
   void *arg;
} Start;

static void *
trampoline(void *p)
{
   Start s = *(Start *)p;
   free(p);
   s.fn(s.arg);
   return NULL;
}

/* Guest code runs on these threads, and guest calls are host calls: 8 MiB, as on PC. A stack of 2 MiB or
 * more is the kernel's (flexible memory, param.json's flexibleMemorySize), not the platform wrap's. */
void
rt_thread_start(int (*fn)(void *), void *arg)
{
   Start *s = malloc(sizeof(*s));
   if (!s)
      rt_fatal("cannot start a thread: out of memory");
   s->fn = fn;
   s->arg = arg;
   pthread_attr_t a;
   pthread_attr_init(&a);
   pthread_attr_setstacksize(&a, 8u << 20);
   pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
   pthread_t t;
   const int r = pthread_create(&t, &a, trampoline, s);
   pthread_attr_destroy(&a);
   if (r != 0)
      rt_fatal("cannot create a thread (%d)", r);
}

/* The Switch's core and priority rules come from its scheduler, which does not share a core between equal
 * priorities; the console's time-slices them, as a PC does. */
void rt_thread_pin(int core) { (void)core; }
void rt_thread_lower_priority(void) {}
void rt_thread_raise_priority(void) {}
void platform_sample_threads(void) { rt_log("[ps5] thread sampling is not available"); }

/* SR_PROFILE (the Switch's sampling profiler) is not made for the console yet. */
void profile_start(void)
{
   if (getenv("SR_PROFILE"))
      rt_log("[ps5] SR_PROFILE: no profiler in the PS5 build yet");
}
void profile_dump(void) {}
void profile_register_thread(void) {}

/* ------------------------------------------------------------------------------------- the menu's extras */

/* "Save a bug report" (a PC's zip of the logs): on the console the logs are already in the title folder. */
int
platform_bug_report(char *name, size_t n)
{
   if (n)
      snprintf(name, n, "sonicriders.log");
   rt_log("[ps5] bug report: fetch sonicriders.log and sonicriders.prev.log from %s over FTP", TITLE_DIR);
   return 1;
}

/* "Share the last FPS drop report": the file stays in the title folder, for FTP. */
void
platform_share_drop_report(const char *path)
{
   rt_log("[ps5] the FPS drop report is %s (in %s, fetch it over FTP)", path, TITLE_DIR);
}
