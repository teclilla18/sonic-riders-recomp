/*
 * Sonic Riders for the PlayStation 5 - the system keyboard (the IME dialog) for typing: the online name and the
 * online lobby's text rows (room code, host address). It is the PS5's counterpart of the keyboard applet menu.cpp
 * opens on the Switch; menu.cpp opens it (ps5_kbd_open) and asks each frame whether it has answered (ps5_kbd_poll).
 *
 * libSceImeDialog and libSceCommonDialog are linked: on a console a title sees neither in its sandbox's paths nor
 * finds their functions by name with sceKernelDlsym, so the loader binds them when the title starts. Before that a
 * title that cannot load a
 * module it is linked against does not start at all, while this way only the keyboard is missing. Every step that
 * fails says so in the log (klog), and the name can still be set in settings.ini (online_name=).
 *
 * The dialog's parameter block is the PS4's SceImeDialogParam, which libSceImeDialog keeps: 96 bytes, UTF-16 text
 * (this toolchain's wchar_t is 32 bits, so the buffers are uint16_t).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stddef.h>
#include <stdint.h>
#include <signal.h>
#include <sys/ucontext.h>
#include <stdio.h>
#include <string.h>

#include "runtime.h"  /* rt_log */

void ps5_log_flush(void);  /* src/platform_ps5.c: the file log written now, not within the second */
int sceUserServiceInitialize(const void* params);
int sceUserServiceGetInitialUser(int32_t* user_id);

typedef struct {
    int32_t user_id;
    int32_t type;              /* 0 = the default keyboard, 4 = digits only */
    uint64_t languages;        /* 0 = the system's */
    int32_t enter_label;       /* 0 = the default label */
    int32_t input_method;      /* 0 = the default */
    void* filter;
    uint32_t option;
    uint32_t max_length;       /* characters */
    uint16_t* text;            /* 2049 UTF-16 units (the dialog's own maximum, 2048, + 1): the starting text in, the
                                * answer out; console-verified PS5 code gives it that much whatever max_length is */
    float x, y;                /* on a 1920 x 1080 screen */
    int32_t h_align, v_align;  /* 1 = centred on x, y */
    const uint16_t* placeholder;
    const uint16_t* title;
    int8_t reserved[16];
} ImeParam;
_Static_assert(sizeof(ImeParam) == 96, "SceImeDialogParam is 96 bytes");
_Static_assert(offsetof(ImeParam, text) == 40 && offsetof(ImeParam, title) == 72, "SceImeDialogParam layout");

/* libSceImeDialog, linked (the payload SDK's stub), and loaded through the system's module service before its first
 * use: sceSysmoduleLoadModule(0x0096), the id PS5 homebrew that opens this dialog uses (ps5-payload-dev's offact,
 * prospero-win). A console does not load the module for a title at its start, so these imports are 0 until then (a
 * call jumped to 0), and the console's dlsym finds nothing in it by name or by NID (0x80020003). Each import is
 * checked before it is called: one still 0 means no keyboard, never a crash. */
int sceImeDialogInit(const void* param, const void* extended);
int sceImeDialogGetStatus(void);
int sceImeDialogGetResult(void* result);
int sceImeDialogAbort(void);
int sceImeDialogTerm(void);
int sceSysmoduleLoadModule(uint16_t id);
enum { SYSMODULE_IME_DIALOG = 0x0096 };
/* an import's address as the console bound it (0: not bound), read so the compiler cannot assume it is set */
#define BOUND(function) ({ void* volatile bound_ = (void*)(function); bound_; })
/* the path fallback: the module from the sandbox's system folder, should the module service refuse */
int sceKernelLoadStartModule(const char* path, size_t argc, const void* argv, uint32_t flags, void* option, int* result);
intptr_t sceKernelGetFsSandboxRandomWord(char* word);  /* either form of it (the word written, or returned) is read */

/* libSceCommonDialog, linked through ps5/src/stubs/libSceCommonDialog.c: the dialogs' common part, initialized once
 * before the IME dialog is used (on a console libSceImeDialog without it crashes) */
int sceCommonDialogInitialize(void);

enum { IME_TYPE_DEFAULT = 0, IME_TYPE_NUMBER = 4 };
enum { IME_STATUS_NONE = 0, IME_STATUS_RUNNING = 1, IME_STATUS_FINISHED = 2 };
enum { IME_END_OK = 0 };

static int (*p_init)(const ImeParam*, const void*);
static int (*p_status)(void);
static int (*p_result)(void*);
static int (*p_abort)(void);
static int (*p_term)(void);
static int g_loaded;               /* 0 = not tried yet, 1 = ready, -1 = no keyboard */
static int g_ticket, g_next = 1;   /* the open dialog's ticket (0 = none) */
static int g_polls, g_last_status = -1;  /* polls since it opened; the status the log last showed */
static _Alignas(16) uint16_t g_text[2049], g_title[128];
/* the parameters, in 512 zeroed bytes: if the console's structure were longer than the 96 bytes known, what it reads
 * past them is zero (no pointers, no options) rather than whatever the stack held */
static _Alignas(16) union {
    ImeParam p;
    uint8_t bytes[512];
} g_param;

/* A crash in the system's dialog code is written to the log before the console's own handling takes over: which
 * keyboard call it was in, the signal, the faulting address and instruction, and the module that instruction is in
 * (sceKernelGetModuleInfoFromAddr; its name at byte 8 and first segment at byte 352, as on the PS4). Installed only
 * while a keyboard call or the dialog is under way; the handlers before it are put back, and the fault repeats under
 * them, when it has written. */
int sceKernelGetModuleInfoFromAddr(void* address, int flags, void* info);
static const char* volatile g_step;
static const int g_signals[4] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE};
static struct sigaction g_previous[4];
static int g_guarded;

static void guard_off(void) {
    if (!g_guarded) return;
    for (int i = 0; i < 4; i++) sigaction(g_signals[i], &g_previous[i], NULL);
    g_guarded = 0;
}

static void crashed(int signal_number, siginfo_t* si, void* context) {
    uintptr_t rip = context ? (uintptr_t)((ucontext_t*)context)->uc_mcontext.mc_rip : 0;
    static _Alignas(16) uint8_t info[1024];
    char module[64] = "?";
    uintptr_t base = 0;
    memset(info, 0, sizeof info);
    *(uint64_t*)info = 0x1a8;
    if (rip && sceKernelGetModuleInfoFromAddr((void*)rip, 1, info) == 0) {
        memcpy(module, info + 8, sizeof module - 1);
        module[sizeof module - 1] = 0;
        base = *(uintptr_t*)(info + 352);
    }
    rt_log("[ps5] keyboard: CRASH in %s: signal %d at address %p, instruction %#lx (%s +%#lx); keyboard_ps5.c is at %p",
           g_step ? g_step : "the dialog", signal_number, si ? si->si_addr : NULL, (unsigned long)rip, module,
           (unsigned long)(base && base <= rip ? rip - base : 0), (void*)crashed);
    ps5_log_flush();
    guard_off();  /* returning repeats the fault under the console's own handling */
}

static void guard(const char* step) {
    g_step = step;
    if (g_guarded) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crashed;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    for (int i = 0; i < 4; i++) sigaction(g_signals[i], &sa, &g_previous[i]);
    g_guarded = 1;
}

/* every keyboard line goes to the file at once: a crash in the system's dialog must not lose the line before it */
#define KLOG(...) (rt_log(__VA_ARGS__), ps5_log_flush())

static const char* sandbox_word(void) {
    static char word[32];
    static int asked;
    if (!asked) {
        asked = 1;
        char buf[64] = {0};
        intptr_t r = sceKernelGetFsSandboxRandomWord(buf);
        const char* w = buf[0] ? buf : (r > 0x10000 && r < 0x800000000000) ? (const char*)r : "";
        size_t n = 0;
        while (w[n] && n + 1 < sizeof word && ((w[n] >= '0' && w[n] <= '9') || (w[n] >= 'A' && w[n] <= 'Z') ||
                                                (w[n] >= 'a' && w[n] <= 'z') || w[n] == '_' || w[n] == '-'))
            n++;
        memcpy(word, w, n);
        word[n] = 0;
        KLOG("[ps5] keyboard: the sandbox's system folder is /%s", word);
    }
    return word;
}

static int load_module(const char* name) {
    const char* word = sandbox_word();
    char in_sandbox[2][64];
    snprintf(in_sandbox[0], sizeof in_sandbox[0], "/%s/common/lib/", word);
    snprintf(in_sandbox[1], sizeof in_sandbox[1], "/%s/common_ex/lib/", word);
    const char* const dirs[] = {word[0] ? in_sandbox[0] : NULL, word[0] ? in_sandbox[1] : NULL, "/system/common/lib/", ""};
    char path[128];
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        if (!dirs[i]) continue;
        snprintf(path, sizeof path, "%s%s", dirs[i], name);
        guard("sceKernelLoadStartModule");
        int h = sceKernelLoadStartModule(path, 0, NULL, 0, NULL, NULL);
        guard_off();
        if (h >= 0) {
            KLOG("[ps5] keyboard: %s loaded (handle %d)", path, h);
            return h;
        }
        KLOG("[ps5] keyboard: %s: 0x%08x", path, (unsigned)h);
    }
    return -1;
}

static int ime_bound(void) {
    void* init = BOUND(sceImeDialogInit);
    void* status = BOUND(sceImeDialogGetStatus);
    void* result = BOUND(sceImeDialogGetResult);
    void* term = BOUND(sceImeDialogTerm);
    KLOG("[ps5] keyboard: libSceImeDialog bound: init %p, status %p, result %p, term %p", init, status, result, term);
    return init && status && result && term;
}

static int load(void) {
    if (g_loaded) return g_loaded > 0;
    g_loaded = 1;
    guard("sceCommonDialogInitialize");
    KLOG("[ps5] keyboard: sceCommonDialogInitialize...");
    int r = sceCommonDialogInitialize();  /* 0, or 0x80b80002 "already initialized": either way they can be used */
    KLOG("[ps5] keyboard: sceCommonDialogInitialize 0x%08x", (unsigned)r);
    guard_off();
    if (BOUND(sceSysmoduleLoadModule)) {
        guard("sceSysmoduleLoadModule");
        int m = sceSysmoduleLoadModule(SYSMODULE_IME_DIALOG);
        guard_off();
        KLOG("[ps5] keyboard: sceSysmoduleLoadModule(0x%04x, the IME dialog) 0x%08x", SYSMODULE_IME_DIALOG, (unsigned)m);
    } else {
        KLOG("[ps5] keyboard: sceSysmoduleLoadModule is not bound in this title");
    }
    if (!ime_bound()) {
        load_module("libSceImeDialog.sprx");
        if (!ime_bound()) {
            KLOG("[ps5] keyboard: libSceImeDialog's functions are not bound: no keyboard (online_name= in settings.ini)");
            g_loaded = -1;
            return 0;
        }
    }
    p_init = (int (*)(const ImeParam*, const void*))BOUND(sceImeDialogInit);
    p_status = (int (*)(void))BOUND(sceImeDialogGetStatus);
    p_result = (int (*)(void*))BOUND(sceImeDialogGetResult);
    p_abort = (int (*)(void))BOUND(sceImeDialogAbort);
    p_term = (int (*)(void))BOUND(sceImeDialogTerm);
    return 1;
}

static void utf16(uint16_t* out, size_t cap, const char* in) {
    size_t n = 0;
    for (; in && in[n] && n + 1 < cap; n++) out[n] = (uint8_t)in[n];
    out[n] = 0;
}

/* opens the keyboard over the game; the answer comes from ps5_kbd_poll with the ticket returned (0: no keyboard) */
int ps5_kbd_open(int digits, const char* title, const char* initial, int max_len) {
    if (g_ticket || !load()) return 0;
    int32_t user = -1;
    if (sceUserServiceGetInitialUser(&user) != 0 || user < 0) {
        sceUserServiceInitialize(NULL);  /* the pad's start-up initializes it; once more costs nothing */
        if (sceUserServiceGetInitialUser(&user) != 0 || user < 0) {
            KLOG("[ps5] keyboard: no signed-in user");
            return 0;
        }
    }
    if (max_len < 1) max_len = 1;
    if (max_len > 2048) max_len = 2048;
    memset(g_text, 0, sizeof g_text);
    utf16(g_text, (size_t)max_len + 1, initial);
    utf16(g_title, sizeof g_title / sizeof g_title[0], title);
    /* the values console-verified PS5 code opens it with: the default keyboard, centred, nothing else set */
    memset(&g_param, 0, sizeof g_param);
    ImeParam* p = &g_param.p;
    p->user_id = user;
    p->type = digits ? IME_TYPE_NUMBER : IME_TYPE_DEFAULT;
    p->max_length = (uint32_t)max_len;
    p->text = g_text;
    p->x = 960.0f;
    p->y = 540.0f;
    p->h_align = 1;
    p->v_align = 1;
    p->title = g_title;
    KLOG("[ps5] keyboard: sceImeDialogInit (user %d, %d characters, type %d)...", (int)user, max_len, p->type);
    guard("sceImeDialogInit");
    int r = p_init(p, NULL);
    KLOG("[ps5] keyboard: sceImeDialogInit returned 0x%08x", (unsigned)r);
    if (r < 0) {
        guard_off();
        return 0;
    }
    guard("the open dialog");
    g_ticket = g_next++;
    if (g_next <= 0) g_next = 1;
    g_polls = 0;
    g_last_status = -1;
    KLOG("[ps5] keyboard: open (\"%s\", user %d, ticket %d)", title ? title : "", (int)user, g_ticket);
    return g_ticket;
}

/* 0 while the keyboard is up; 1 with the text typed (ASCII) once it is confirmed; -1 when it was cancelled, closed
 * or the ticket is not the open one */
int ps5_kbd_poll(int ticket, char* out, int cap) {
    if (cap > 0) out[0] = 0;
    if (!ticket || ticket != g_ticket) return -1;
    if (g_polls == 0) KLOG("[ps5] keyboard: sceImeDialogGetStatus (first poll)...");
    guard("sceImeDialogGetStatus");
    int status = p_status();
    guard("the open dialog");
    g_polls++;
    if (status != g_last_status) {
        KLOG("[ps5] keyboard: status %d (poll %d)", status, g_polls);
        g_last_status = status;
    }
    if (status == IME_STATUS_RUNNING) return 0;
    /* just opened: the system can take a few frames to show it; up to 2 s at 60 fps is "starting", not "closed" */
    if (status == IME_STATUS_NONE && g_polls < 120) return 0;
    int32_t result[16];  /* SceImeDialogResult: the end status first */
    memset(result, 0, sizeof result);
    guard("sceImeDialogGetResult");
    int got = status == IME_STATUS_FINISHED ? p_result(result) : -1;
    int ok = status == IME_STATUS_FINISHED && got >= 0 && result[0] == IME_END_OK;
    int n = 0;
    for (int i = 0; ok && g_text[i] && n < cap - 1; i++)
        if (g_text[i] >= 0x20 && g_text[i] < 0x7F) out[n++] = (char)g_text[i];
    if (cap > 0) out[n] = 0;
    KLOG("[ps5] keyboard: %s (status %d, result 0x%08x, end %d, %d characters)", ok ? "done" : "closed without a text",
           status, (unsigned)got, (int)result[0], n);
    guard("sceImeDialogTerm");
    p_term();
    guard_off();
    g_ticket = 0;
    return ok ? 1 : -1;
}

/* 1 while the keyboard is up: input_ps5.c then keeps the controller from the game and the settings menu, which
 * would otherwise take the presses meant for the keyboard (Circle cancelling the name field closes the keyboard) */
int ps5_kbd_active(void) {
    return g_ticket != 0;
}

/* closes the keyboard if `ticket` is the open one: the field it was for closed first */
void ps5_kbd_close(int ticket) {
    if (!ticket || ticket != g_ticket) return;
    guard("closing it (sceImeDialogAbort, sceImeDialogTerm)");
    if (p_status() == IME_STATUS_RUNNING && p_abort) p_abort();
    p_term();
    guard_off();
    g_ticket = 0;
}
