/*
 * Dusklight for the PlayStation 5 - libc names no module a title loads exports.
 *
 * The SDK's stubs let these link, but the import is null at run time and its
 * first call jumps to address 0. tools/link-title.sh binds each name to its
 * ps5dl_ answer here (its `shims` list must name every function below).
 *
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>

/* Nothing a title writes to is a terminal: its output goes to klog. */
int
ps5dl_isatty(int fd)
{
   (void)fd;
   errno = ENOTTY;
   return 0;
}

/* One user, and no privilege to drop (SDL asks whether the process is setuid). */
int
ps5dl_getresuid(unsigned *real, unsigned *effective, unsigned *saved)
{
   *real = *effective = *saved = 0;
   return 0;
}

int
ps5dl_getresgid(unsigned *real, unsigned *effective, unsigned *saved)
{
   *real = *effective = *saved = 0;
   return 0;
}

/* No list of loaded modules to walk (Borealis's crash report names the module
 * of each frame with it): it reports addresses, which run-title.py symbolises. */
int
ps5dl_dl_iterate_phdr(int (*callback)(void *, unsigned long, void *), void *data)
{
   (void)callback;
   (void)data;
   return 0;
}

/* Files belong to no one in particular. */
int
ps5dl_fchown(int fd, unsigned owner, unsigned group)
{
   (void)fd;
   (void)owner;
   (void)group;
   return 0;
}

/* A title is one process: nothing can be started from it (SDL's process API,
 * Borealis's "restart" and "open a URL"). */
int
ps5dl_fork(void)
{
   errno = ENOSYS;
   return -1;
}

int
ps5dl_vfork(void)
{
   errno = ENOSYS;
   return -1;
}

int
ps5dl_setsid(void)
{
   errno = ENOSYS;
   return -1;
}

/* FreeBSD's _PC_NAME_MAX and _PC_PATH_MAX; no other limit is known. */
long
ps5dl_pathconf(const char *path, int name)
{
   (void)path;
   switch (name) {
   case 4:
      return 255;
   case 5:
      return 1024;
   default:
      errno = EINVAL;
      return -1;
   }
}

/* The network is not used: addresses have no names. */
int
ps5dl_getnameinfo(const void *address, unsigned length, char *host, unsigned host_size, char *service,
                  unsigned service_size, int flags)
{
   (void)address;
   (void)length;
   (void)host;
   (void)host_size;
   (void)service;
   (void)service_size;
   (void)flags;
   return 4; /* EAI_FAIL */
}

const char *
ps5dl_gai_strerror(int code)
{
   (void)code;
   return "name resolution is not available";
}

/* lstat does not work for a title (anything but a missing file's ENOENT made
 * std::filesystem::symlink_status report an occupied path, so Aurora refused to
 * create the memory card's save, and SQLite refused to open its databases). A
 * title's folders hold no symbolic links: stat answers the same. */
struct stat;
int stat(const char *path, struct stat *out);

int
ps5dl_lstat(const char *path, struct stat *out)
{
   return stat(path, out);
}

/* Brawl Recompiled: times(), which Crypto++'s ThreadUserTimer reads (hrtimer.cpp) and no module a title
 * loads exports. The monotonic clock in sysconf(_SC_CLK_TCK) ticks, all of it counted as user time. */
#include <sys/times.h>
#include <time.h>
#include <unistd.h>

clock_t
times(struct tms *buffer)
{
   struct timespec now;
   long hz = sysconf(_SC_CLK_TCK);
   if (hz <= 0)
      hz = CLK_TCK;
   if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
      return (clock_t)-1;
   const clock_t ticks = (clock_t)(now.tv_sec * hz + now.tv_nsec / (1000000000L / hz));
   if (buffer) {
      buffer->tms_utime = ticks;
      buffer->tms_stime = 0;
      buffer->tms_cutime = 0;
      buffer->tms_cstime = 0;
   }
   return ticks;
}

/* Brawl Recompiled: exit() and _Exit(). A title may not make the exit system call: the kernel answers it with
 * SIGSYS and the console files a crash report over a game that only wanted to stop. Linked with
 * --wrap=exit --wrap=_Exit (tools/link-title.sh), both go the way main's return does: the shell is asked to
 * close the title. */
void catchReturnFromMain(int status);

void
__wrap_exit(int status)
{
   catchReturnFromMain(status);
}

void
__wrap__Exit(int status)
{
   catchReturnFromMain(status);
}

/* Brawl Recompiled: realpath(), resolved lexically. A title's file systems have no symbolic links for it to
 * follow, and the answers the console's own realpath gives do not line up with the paths they were asked
 * about: std::filesystem::relative() (canonical paths underneath) then came out empty, and the disc's file
 * table registered a file as its root. Made absolute (relative paths from /app0), "." and ".." folded, and,
 * as POSIX asks, the result must exist. Bound to realpath by tools/link-title.sh (the shims list). */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

char *
ps5dl_realpath(const char *path, char *resolved)
{
   if (!path) {
      errno = EINVAL;
      return NULL;
   }
   if (!*path) {
      errno = ENOENT;
      return NULL;
   }
   char joined[PATH_MAX * 2];
   if (path[0] == '/') {
      if (strlen(path) >= sizeof(joined)) {
         errno = ENAMETOOLONG;
         return NULL;
      }
      strcpy(joined, path);
   } else {
      /* A relative path starts in the game's folder: the working directory a title cannot set (see stat). */
      if (snprintf(joined, sizeof(joined), "/app0/%s", path) >= (int)sizeof(joined)) {
         errno = ENAMETOOLONG;
         return NULL;
      }
   }
   char out[PATH_MAX];
   size_t length = 0;
   out[0] = '\0';
   for (const char *p = joined; *p;) {
      while (*p == '/')
         p++;
      if (!*p)
         break;
      const char *start = p;
      while (*p && *p != '/')
         p++;
      const size_t n = (size_t)(p - start);
      if (n == 1 && start[0] == '.')
         continue;
      if (n == 2 && start[0] == '.' && start[1] == '.') {
         while (length > 0 && out[length - 1] != '/')
            length--;
         if (length > 0)
            length--;
         out[length] = '\0';
         continue;
      }
      if (length + 1 + n >= sizeof(out)) {
         errno = ENAMETOOLONG;
         return NULL;
      }
      out[length++] = '/';
      memcpy(out + length, start, n);
      length += n;
      out[length] = '\0';
   }
   if (length == 0) {
      out[0] = '/';
      out[1] = '\0';
   }
   struct stat st;
   if (stat(out, &st) != 0)
      return NULL;
   if (!resolved) {
      resolved = malloc(strlen(out) + 1);
      if (!resolved) {
         errno = ENOMEM;
         return NULL;
      }
   }
   strcpy(resolved, out);
   return resolved;
}

/* Brawl Recompiled: stat() on a relative path. A title has no working directory it can use (chdir("/app0")
 * fails), and the console answers a relative path with EINVAL, which std::filesystem turns into an exception:
 * the runtime checks for its debug files by bare name ("input_script.txt", "alphatest_off.txt", "texprobe.txt"),
 * and the first of those stopped the game. Relative paths are taken from the game's folder, as a working
 * directory would give them. Linked with --wrap=stat (tools/link-title.sh), so lstat above comes here too. */
int __real_stat(const char *path, struct stat *out);

int
__wrap_stat(const char *path, struct stat *out)
{
   if (path && path[0] != '\0' && path[0] != '/') {
      char absolute[PATH_MAX];
      if (snprintf(absolute, sizeof(absolute), "/app0/%s", path) >= (int)sizeof(absolute)) {
         errno = ENAMETOOLONG;
         return -1;
      }
      return __real_stat(absolute, out);
   }
   return __real_stat(path, out);
}

/* Brawl Recompiled: abort() prints where it was called from before it stops the game. The runtime's own
 * handler then reports "the process called abort" without saying who; the backtrace here does, as addresses
 * in eboot.bin (ps5/tools/symbolize.sh turns them into function names, using main's address printed with them).
 * Linked with --wrap=abort (tools/link-title.sh): calls into libc++, Dawn, Mesa and the runtime all come here. */
#include <unwind.h>

static _Unwind_Reason_Code
ps5_trace_frame(struct _Unwind_Context *context, void *arg)
{
   int *depth = (int *)arg;
   const uintptr_t ip = _Unwind_GetIP(context);
   if (ip)
      fprintf(stderr, "  #%02d 0x%016lx\n", *depth, (unsigned long)ip);
   return ++*depth < 64 ? _URC_NO_REASON : _URC_END_OF_STACK;
}

extern int main(int argc, char **argv);
void __real_abort(void) __attribute__((noreturn));

void
__wrap_abort(void)
{
   static volatile int traced = 0;
   if (!traced) {
      traced = 1;
      fprintf(stderr, "abort() called; backtrace (main is at %p):\n", (void *)&main);
      int depth = 0;
      _Unwind_Backtrace(ps5_trace_frame, &depth);
      fprintf(stderr, "end of backtrace\n");
      fflush(stderr);
   }
   __real_abort();
}

/* Brawl Recompiled: what was on the stack when the game stopped. An abort() made inside the console's own C
 * library does not come through __wrap_abort, and the console's unwinder does not step through a signal frame:
 * instead, the stack's words that look like addresses in eboot.bin, from the stopping frame outwards (the
 * runtime's SIGABRT handler and its crash report call this). The return addresses among them name the callers;
 * ps5/tools/symbolize.sh looks them up and drops the strays. */
#include <pthread.h>
#include <pthread_np.h>
#include <sys/mman.h>

#include <sys/ucontext.h>

/* The words from `sp` outwards that could be return addresses in eboot.bin: above the title's load address (the
 * smallest numbers on a stack are counts and flags, and filled the report before) and not 4 KiB-aligned (sizes and
 * page addresses; a return address follows a call instruction). */
static void
scan_from(uintptr_t sp, const char *why)
{
   const uintptr_t center = (uintptr_t)&main;
   const uintptr_t span = (uintptr_t)512 << 20;  /* eboot.bin's code is a few hundred MiB around main */
   const uintptr_t base = 0x400000;              /* where the console loads a title */
   const uintptr_t low = center > span + base ? center - span : base, high = center + span;
   /* Up to 64 KiB, but not past the top of a thread's stack; on a fiber's stack (the guest's, from libco), not
    * past the first page that is not mapped. Reading on would fault, and the game would crash instead of
    * closing. */
   uintptr_t end = sp + 0x10000;
   pthread_attr_t attr;
   if (pthread_attr_init(&attr) == 0) {
      void *stack = NULL;
      size_t size = 0;
      if (pthread_attr_get_np(pthread_self(), &attr) == 0 && pthread_attr_getstack(&attr, &stack, &size) == 0 && stack) {
         const uintptr_t bottom = (uintptr_t)stack, top = bottom + size;
         if (sp >= bottom && sp < top && end > top)
            end = top;
      }
      pthread_attr_destroy(&attr);
   }
   fprintf(stderr, "stack scan after %s (main is at 0x%lx):\n", why ? why : "a stop", (unsigned long)center);
   int printed = 0;
   uintptr_t checked = 0;
   for (uintptr_t at = sp; at + sizeof(uintptr_t) <= end && printed < 200; at += sizeof(uintptr_t)) {
      const uintptr_t page = at & ~(uintptr_t)0x3FFF;  /* the console's 16 KiB pages */
      if (page != checked) {
         if (msync((void *)page, 0x4000, MS_ASYNC) != 0)
            break;
         checked = page;
      }
      const uintptr_t value = *(const volatile uintptr_t *)at;
      if (value >= low && value < high && value != center && (value & 0xFFF) != 0) {
         fprintf(stderr, "  #%02d 0x%016lx\n", printed, (unsigned long)value);
         ++printed;
      }
   }
   fprintf(stderr, "end of stack scan\n");
   fflush(stderr);
}

/* Whether `address` points at at least eight printable characters in readable memory (a message, a name). */
static int
looks_like_text(uintptr_t address)
{
   if (address < 0x10000 || (address & 0xFFFF000000000000ull))
      return 0;
   const uintptr_t page = address & ~(uintptr_t)0x3FFF;
   if (msync((void *)page, 0x4000, MS_ASYNC) != 0)
      return 0;
   const char *text = (const char *)address;
   for (int i = 0; i < 8; ++i) {
      if (address + i >= page + 0x4000)
         return i >= 4;
      const unsigned char c = (unsigned char)text[i];
      if (c < 0x20 || c > 0x7E)
         return 0;
   }
   return 1;
}

/* Up to 160 characters of text at `address`, quoted, when it looks like text. */
static void
print_text_at(uintptr_t address)
{
   if (!looks_like_text(address))
      return;
   const uintptr_t page = address & ~(uintptr_t)0x3FFF;
   const char *text = (const char *)address;
   fputs(" \"", stderr);
   for (int i = 0; i < 160 && address + i < page + 0x4000; ++i) {
      const unsigned char c = (unsigned char)text[i];
      if (c == 0)
         break;
      fputc(c >= 0x20 && c <= 0x7E ? c : '?', stderr);
   }
   fputc('"', stderr);
}

static volatile int context_scanned;
static void log_kernel_memory(const char *when);  /* below, with the memory log */

/* SIGABRT's handler (the runtime installs it with SA_SIGINFO on the console) hands over the stopped code's
 * registers: the scan starts at its stack pointer, past the signal's own frame, which held the earlier scans'
 * whole budget of words without reaching the caller. */
void
ps5_scan_context(void *context)
{
   const ucontext_t *uc = (const ucontext_t *)context;
   if (!uc)
      return;
   fprintf(stderr, "stopped at 0x%lx (stack 0x%lx)\n", (unsigned long)uc->uc_mcontext.mc_rip,
           (unsigned long)uc->uc_mcontext.mc_rsp);
   log_kernel_memory("at the stop");
   /* What the stopped code had in hand: a check that fails in the console's libraries passes its message along in a
    * register or leaves it on the stack, and no message reached the log. Any register, or any of the first words on
    * the stack, that points at readable text is printed. */
   const unsigned long regs[] = {uc->uc_mcontext.mc_rdi, uc->uc_mcontext.mc_rsi, uc->uc_mcontext.mc_rdx,
                                 uc->uc_mcontext.mc_rcx, uc->uc_mcontext.mc_r8,  uc->uc_mcontext.mc_r9,
                                 uc->uc_mcontext.mc_rax, uc->uc_mcontext.mc_rbx, uc->uc_mcontext.mc_rbp,
                                 uc->uc_mcontext.mc_r12, uc->uc_mcontext.mc_r13, uc->uc_mcontext.mc_r14,
                                 uc->uc_mcontext.mc_r15};
   static const char *const names[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9", "rax", "rbx", "rbp",
                                       "r12", "r13", "r14", "r15"};
   for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); ++i) {
      fprintf(stderr, "  %s = 0x%lx", names[i], regs[i]);
      print_text_at(regs[i]);
      fputc('\n', stderr);
   }
   const uintptr_t sp = (uintptr_t)uc->uc_mcontext.mc_rsp;
   for (unsigned i = 0; i < 96; ++i) {
      const uintptr_t at = sp + i * sizeof(uintptr_t);
      if (msync((void *)(at & ~(uintptr_t)0x3FFF), 0x4000, MS_ASYNC) != 0)
         break;
      const uintptr_t value = *(const volatile uintptr_t *)at;
      if (looks_like_text(value)) {
         fprintf(stderr, "  stack +0x%x -> 0x%lx", i * 8u, (unsigned long)value);
         print_text_at(value);
         fputc('\n', stderr);
      }
   }
   scan_from((uintptr_t)uc->uc_mcontext.mc_rsp, "abort");
   context_scanned = 1;
}

void
ps5_scan_stack(const char *why)
{
   if (context_scanned)
      return;  /* ps5_scan_context already reported this stop, from the stopped code's own stack */
   /* From the stack pointer, as an address: reading past a local variable would be undefined (and was compiled
    * away), reading the stack as memory is not. */
   uintptr_t sp;
   __asm__ volatile("mov %%rsp, %0" : "=r"(sp));
   scan_from(sp, why);
}

/* Brawl Recompiled: memory, in the console's log. The title heap (malloc, and operator new below) maps direct memory
 * from a 12 GiB pool it shares with the Vulkan driver and the guest's memory; when that refuses, an allocation falls
 * back to libc's private heap, which is small, and the console stops the title once that is spent too. This says how
 * close each part is: every 10 seconds, and at a stop. */
#include <ps5platform/heap.h>

int64_t sceKernelGetDirectMemorySize(void);
int32_t sceKernelAvailableDirectMemorySize(int64_t search_start, int64_t search_end, size_t alignment,
                                           int64_t *physical_start, size_t *available);
int32_t sceKernelAvailableFlexibleMemorySize(size_t *available);

static void
log_kernel_memory(const char *when)
{
   const int64_t total = sceKernelGetDirectMemorySize();
   int64_t start = 0;
   size_t largest = 0;
   if (total <= 0 || sceKernelAvailableDirectMemorySize(0, total, 0x10000, &start, &largest) != 0)
      largest = 0;
   size_t flexible = 0;
   if (sceKernelAvailableFlexibleMemorySize(&flexible) != 0)
      flexible = 0;
   fprintf(stderr, "[mem] %s: direct memory %lld MB in all, largest free block %zu MB; flexible (libc's heap) %zu MB free\n",
           when, (long long)(total >> 20), largest >> 20, flexible >> 20);
}

void
ps5_log_memory(const char *when)
{
   struct ps5_heap_stats stats;
   memset(&stats, 0, sizeof(stats));
   ps5_heap_stats(&stats);
   /* A range of 0 bytes means the heap could not reserve its address range, and every allocation went to libc. */
   fprintf(stderr, "[mem] %s: title heap %zu MB mapped (peak %zu MB, %u segments, %u arenas) in a %zu MB range at 0x%lx,"
           " %llu allocations it could not serve went to libc\n", when, stats.mapped_bytes >> 20, stats.peak_bytes >> 20,
           stats.segments, stats.arenas, stats.range_bytes >> 20, (unsigned long)stats.range_base,
           stats.libc_fallbacks);
   log_kernel_memory(when);
}

static void *
memory_logger(void *unused)
{
   (void)unused;
   for (unsigned seconds = 10;; seconds += 10) {
      sleep(10);
      char when[32];
      snprintf(when, sizeof(when), "%u s", seconds);
      ps5_log_memory(when);
   }
   return NULL;
}

__attribute__((constructor(65535))) static void
start_memory_logger(void)
{
   pthread_t thread;
   if (pthread_create(&thread, NULL, memory_logger, NULL) == 0)
      pthread_detach(thread);
}

/* Brawl Recompiled: C++'s global operator new and delete, on the platform heap.
 *
 * libc++ and libc++abi here leave new and delete out, so every `new` in the game (Dawn, Tint, aurora, the
 * runtime's containers) went to the console's own C library heap, a separate and much smaller one than the heap
 * malloc uses (libps5platform's arenas, which --wrap=malloc points the game's malloc at). A first start, with no
 * pipeline cache, compiles shaders on several threads at once, and that heap ran out: the console's operator new
 * stopped the game (abort, inside its C library) under Dawn's command allocator, on the frame after the title
 * screen came up. Defined here, new and delete are malloc and free (wrapped, so the platform heap), and a failure
 * says what ran out before stopping. */
#include <stddef.h>

static void *
cxx_new(size_t size, size_t alignment, int nothrow)
{
   if (size == 0)
      size = 1;
   void *p = NULL;
   if (alignment <= 16) {
      p = malloc(size);
   } else if (posix_memalign(&p, alignment, size) != 0) {
      p = NULL;
   }
   if (!p && !nothrow) {
      fprintf(stderr, "out of memory: operator new(%zu, alignment %zu) failed\n", size, alignment);
      fflush(stderr);
      abort();
   }
   return p;
}

void *_Znwm(size_t size) { return cxx_new(size, 0, 0); }
void *_Znam(size_t size) { return cxx_new(size, 0, 0); }
void *_ZnwmRKSt9nothrow_t(size_t size, const void *nothrow) { (void)nothrow; return cxx_new(size, 0, 1); }
void *_ZnamRKSt9nothrow_t(size_t size, const void *nothrow) { (void)nothrow; return cxx_new(size, 0, 1); }
void *_ZnwmSt11align_val_t(size_t size, size_t alignment) { return cxx_new(size, alignment, 0); }
void *_ZnamSt11align_val_t(size_t size, size_t alignment) { return cxx_new(size, alignment, 0); }
void *_ZnwmSt11align_val_tRKSt9nothrow_t(size_t size, size_t alignment, const void *nothrow)
{
   (void)nothrow;
   return cxx_new(size, alignment, 1);
}
void *_ZnamSt11align_val_tRKSt9nothrow_t(size_t size, size_t alignment, const void *nothrow)
{
   (void)nothrow;
   return cxx_new(size, alignment, 1);
}

void _ZdlPv(void *p) { free(p); }
void _ZdaPv(void *p) { free(p); }
void _ZdlPvm(void *p, size_t size) { (void)size; free(p); }
void _ZdaPvm(void *p, size_t size) { (void)size; free(p); }
void _ZdlPvSt11align_val_t(void *p, size_t alignment) { (void)alignment; free(p); }
void _ZdaPvSt11align_val_t(void *p, size_t alignment) { (void)alignment; free(p); }
void _ZdlPvmSt11align_val_t(void *p, size_t size, size_t alignment) { (void)size; (void)alignment; free(p); }
void _ZdaPvmSt11align_val_t(void *p, size_t size, size_t alignment) { (void)size; (void)alignment; free(p); }
void _ZdlPvRKSt9nothrow_t(void *p, const void *nothrow) { (void)nothrow; free(p); }
void _ZdaPvRKSt9nothrow_t(void *p, const void *nothrow) { (void)nothrow; free(p); }
void _ZdlPvSt11align_val_tRKSt9nothrow_t(void *p, size_t alignment, const void *nothrow)
{
   (void)alignment;
   (void)nothrow;
   free(p);
}
void _ZdaPvSt11align_val_tRKSt9nothrow_t(void *p, size_t alignment, const void *nothrow)
{
   (void)alignment;
   (void)nothrow;
   free(p);
}
