/* Android backend: Vulkan (docs/ANDROID_PLAN.md section 3), executing the frames built by gx_render.c on a
 * render thread. Ported from the Switch's deko3d backend (platform/switch/render_deko.c): same EFB model
 * (an image of up to EFB_SCALE x 640x528, top row first, the internal resolution in its top-left corner),
 * same register-driven ubershader (runtime/shaders, SPIR-V from glslc: tools/embed_shaders.py spv), the
 * same two frame slots of host-visible memory (vertices, indices, register blocks, XF images, texture
 * staging) reused once their fence has passed.
 *
 * Vulkan specifics:
 *   - dynamic rendering when supported, otherwise Vulkan 1.1 render passes; one pipeline per fixed-function state (blend, colour
 *     mask, depth, cull, primitive, shader), cached in memory and on disk (vk_pipeline_cache.bin);
 *   - set 0 = the register block and the state's XF image (dynamic uniform offsets), set 1 = 8 textures
 *     (push descriptors when the driver has them, else a per-frame pool);
 *   - EFB copies end the rendering, blit, and start it again; clears that keep some channels are a quad;
 *   - the picture goes to the screen as a quad (letterboxed to the display aspect), then the menu image
 *     and the touch controls (touch_android.c) over it;
 *   - the swapchain is made again when the surface is lost (the app went to the background).
 * Not yet: specialized shaders (the ubershader runs every draw), GPU timestamps, pre-rotation. */
#ifdef __SWITCH2__
#include <switch.h>
#include "platform/switch2/switch2_platform.h"
#define VK_USE_PLATFORM_VI_NN 1
#elif defined(SR_PS5)
/* PS5 (ps5/): no SDL. The picture goes to the console's VideoOut through VK_KHR_display (surface_create),
 * on Mesa's RADV linked into the title (ps5/src: the console's input, sound and files). */
#else
#include <SDL.h>
#include <SDL_vulkan.h>
#endif
#ifdef __ANDROID__
#include <SDL_syswm.h>
#endif
#include <vulkan/vulkan.h>
#include <math.h>
#include "../../pictest.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#ifdef __ANDROID__
#include <fcntl.h>
#endif
#if defined(__ANDROID__) || defined(__APPLE__)
#include <unistd.h>  /* getcwd: the custom sky file */
#endif
#include <threads.h>

#include "gx.h"
#include "gx_render.h"
#include "gx_shaders_spv.h"  /* generated: tools/embed_shaders.py spv */
#include "platform/android/vk_pipe_list.h"  /* tools/make_pipe_list.py */
#include "gx_shader_key.h"
#include "gx_spec_spv.h"     /* generated: tools/gen_shaders.py --vk (specialized fragment shaders) */
#include "overlay.h"
#include "online_boot.h"
#include "runtime.h"
#include "drop_report.h"
#include "settings.h"
#if !defined(__SWITCH2__) && !defined(SR_PS5)
#include "touch_android.h"
#include "touch_icons.h"     /* generated: tools/embed_icons.py (android/touch_icons) */
#endif
#if !defined(__APPLE__) && !defined(__SWITCH2__) && !defined(SR_PS5)
extern const char* volatile g_crash_step;  /* platform_host.c: printed in crash.txt (#42) */
extern volatile unsigned long long g_crash_step_val;
#define VK_STEP(name, val) (g_crash_step_val = (unsigned long long)(val), g_crash_step = (name))
#else
#define VK_STEP(name, val) ((void)0)
#endif

void input_init(void);
void input_pump(void);

#ifdef SR_PS5
#define EFB_SCALE 4  /* the PS5's 3x and 4x (vk_scale) */
#else
#define EFB_SCALE 2
#endif
static float g_s = EFB_SCALE;
#define SC(v) ((uint32_t)((float)(v) * g_s + 0.5f))
/* the wide screen modes (gx_render.h GX_XR_WIDE_K): X is also scaled by this frame's k; the EFB is
 * allocated for up to 32:9 */
#define WIDE_K_MAX (1708.0f / 640.0f)
static float g_k = 1.0f;
#define XSC(v) ((uint32_t)((float)(v) * g_k * g_s + 0.5f))
/* the EFB image's size. Normally the largest the settings can ask for (2x, 32:9). Where every pass covers the
 * whole image (g_full_area, PowerVR) that cost 19x the pixels of a 0.75x 4:3 picture on each pass (#45: 22 ms of
 * GPU time in an empty menu), so there the image is made just big enough for this start's resolution and this
 * screen's shape (efb_size_pick); a larger resolution chosen in the menu then counts from the next start. */
static int g_efb_w = (int)(EFB_WIDTH * WIDE_K_MAX + 0.5f) * EFB_SCALE, g_efb_h = EFB_HEIGHT * EFB_SCALE;
static float g_s_cap = EFB_SCALE, g_k_cap = WIDE_K_MAX;
#define EFB_W g_efb_w
#define EFB_H g_efb_h

/* the internal scale: the Display tab's resolution radio, and on the PS5 its 3x and 4x, which ride on pc_scale (the
 * PC's 1-4x setting, saved on every platform) with the radio at 2x (menu.cpp) */
static float vk_scale(void) {
#ifdef SR_PS5
    if (g_settings.resolution == RES_2X && g_settings.pc_scale >= 3)
        return (float)(g_settings.pc_scale < EFB_SCALE ? g_settings.pc_scale : EFB_SCALE);
#endif
    return settings_internal_scale();
}
#define MAX_TEX 8192

#define SLOT_VTX   (48u << 20)
#define SLOT_UBO   (24u << 20)
#define SLOT_STAGE (32u << 20)
#define SLOT_XFI   (8u << 20)
#define OFF_VTX    0u
#define OFF_UBO    SLOT_VTX
#define OFF_STAGE  (SLOT_VTX + SLOT_UBO)
#define OFF_XFI    (SLOT_VTX + SLOT_UBO + SLOT_STAGE)
#define SLOT_SIZE  (SLOT_VTX + SLOT_UBO + SLOT_STAGE + SLOT_XFI)
#define XF_IMAGE_CHUNKS 12
#define XF_IMAGE_BYTES (XF_IMAGE_CHUNKS * GX_XFM_CHUNK * 4)
static const uint8_t k_xf_image_chunks[XF_IMAGE_CHUNKS] = {0, 1, 2, 3, 16, 17, 20, 21, 22, 23, 24, 25};
#define IMAGE_POOL (384u << 20)
#define PIPE_CACHE_FILE (g_dual_src ? (g_dynamic ? "vk_pipeline_cache.bin" : "vk_pipeline_cache_legacy.bin") : \
                        (g_dynamic ? "vk_pipeline_cache_single_v1.bin" : "vk_pipeline_cache_legacy_single_v1.bin"))
#define PIPE_KEYS_FILE (g_dual_src ? "vk_pipeline_keys.bin" : "vk_pipeline_keys_single_v1.bin")
#define PIPE_KEYS_MAGIC 0x314B5056u            /* "VPK1" */

#define VKC(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) rt_fatal("[vk] %s failed: %d", #x, (int)r_); } while (0)

/* ---- device ---- */
#if !defined(__SWITCH2__) && !defined(SR_PS5)
static SDL_Window* g_win;
#endif
static VkInstance g_inst;
static VkPhysicalDevice g_pd;
static VkPhysicalDeviceProperties g_props;
/* PowerVR (#33, Redmi A3 GE8320: races showed only a small top-left corner of the scene). Safer choices, on by
 * default on Imagination GPUs: EFB passes over the whole image, colour clears drawn as quads instead of
 * vkCmdClearAttachments. SR_VK_FULLAREA=0/1 and SR_VK_QUADCLEAR=0/1 override either on any GPU. */
static VkPhysicalDeviceMemoryProperties g_mem;
static VkDevice g_dev;
static VkQueue g_q;
static uint32_t g_qfi;
static int g_push_desc, g_dual_src;
/* #42 (a Mali-G57 driver crashed at race start), #56 / #57 (Mali phones at 15-25 fps): the safe mode is a set of
 * switches, each one turning a fast path OFF. g_safe = the paths that are off in this run.
 *   SR_VK_SAFE=<list>   test: exactly these are off (dualsrc,push,spec,cache,prewarm; "none" = all fast paths on)
 *   SR_VK_MALI_SAFE=1/0 test: all off / none off, on any GPU
 * Neither set, ARM Mali: dual-source blending stays off; the other four are tried by themselves (safe_setup). */
enum { SAFE_DUALSRC = 1, SAFE_PUSH = 2, SAFE_SPEC = 4, SAFE_CACHE = 8, SAFE_PREWARM = 16, SAFE_ALL = 31 };
#define SAFE_TRIAL_BITS (SAFE_PUSH | SAFE_SPEC | SAFE_CACHE | SAFE_PREWARM)
#define SAFE_FILE "vk_fast_mode.txt"
#define SAFE_CRASH_FILE "vk_fast_mode.crashed"
#define SAFE_TRIAL_FRAMES 600  /* race frames a tried path must survive */
static unsigned g_safe;
static unsigned g_tr_good, g_tr_bad, g_tr_try, g_tr_single, g_tr_armed;  /* SAFE_FILE: paths proven, failed, on trial */
static unsigned g_tr_frames, g_tr_cache_loaded, g_tr_prewarmed;
static int g_tr_manual;  /* paths chosen by hand in the menu: a driver crash puts the menu back on Safe */
static char g_safe_status[256];  /* for the menu (render_vk_paths) */
static int g_pipe_log;
/* ARM Mali drivers before r44p1 can lose the viewport and scissor when another pipeline is bound (Arm erratum
 * 3809538): on Mali both are sent again after every bind. SR_VK_REDYN=1/0 forces it on any GPU / off. */
static int g_redyn;
static int g_setc_on = 1;  /* SR_VK_NOSETCACHE=1 (test): a new descriptor set for every texture change, as before */
static uint32_t g_fr_set_new, g_fr_set_hit;
static int g_merge = 1;  /* SR_VK_NOMERGE=1 (test): one vkCmdDrawIndexed per game draw, as before */
static unsigned g_fr_merged, g_merged_total;
static PFN_vkCmdBeginRenderingKHR p_begin_rendering;
static PFN_vkCmdEndRenderingKHR p_end_rendering;
static PFN_vkCmdPushDescriptorSetKHR p_push_desc;
static VkFormat g_depth_fmt;
static int g_core13;  /* Vulkan 1.3 core on both sides (else the dynamic rendering extension) */
static int g_dynamic, g_dr_deps;  /* selected path; 1.1 extension dependencies needed */
static VkDeviceSize g_max_alloc;

/* ---- safe mode: which fast paths this GPU gets (#42, #56, #57) ----
 * An ARM Mali driver crashed at race start with every fast path on and ran with all five off; nobody knows which
 * one it needed, and all five off costs most of the speed. So the game finds out on each phone by itself:
 * the untried paths are switched on together; 600 race frames later they are written down as good. If the game
 * crashes first (the crash handler leaves SAFE_CRASH_FILE), or three starts reach a race and neither finishes the
 * trial, the next starts try the paths one at a time and the one that fails stays off for good. A new driver
 * version starts over. Dual-source blending is not tried: it changes the shaders of every pipeline, so a phone
 * would pay a second round of crashes for it; SR_VK_SAFE can switch it on by hand. */
static const char* const k_safe_names[5] = {"dualsrc", "push", "spec", "cache", "prewarm"};

static void safe_describe(char* out, size_t n, unsigned mask) {
    out[0] = 0;
    for (int i = 0; i < 5; i++)
        if (mask & (1u << i)) snprintf(out + strlen(out), n - strlen(out), "%s%s", out[0] ? "," : "", k_safe_names[i]);
    if (!out[0]) snprintf(out, n, "none");
}

static void safe_write(void) {
    FILE* f = fopen(SAFE_FILE, "w");
    if (!f) return;
    fprintf(f, "1 %08X %u %u %u %u %u\n", g_props.driverVersion, g_tr_good, g_tr_bad, g_tr_try, g_tr_single, g_tr_armed);
    fclose(f);
}

#ifdef __ANDROID__
extern void (*volatile g_crash_hook)(void);  /* platform_host.c: called first by the crash handler */
static _Thread_local int t_vk_thread;  /* this thread calls the Vulkan driver (render thread, prewarm thread) */
/* A driver whose shader compiler crashes on one shader (PowerVR GE8320, Honor X5 Plus, 2026-12-26: libusc.so under
 * vkCreateGraphicsPipelines, on a phone whose fast paths were already proven, so nothing was ever switched off and the
 * game could end there at every start). The crash handler writes the key of the pipeline in the making to BAD_FILE, one
 * line a crash; the next starts build that state with the ubershader, leave its draws out if that crashed as well, and
 * after three different shaders switch the specialized ones off. Another driver version starts over. */
#define BAD_FILE "vk_bad_pipelines.txt"
static _Thread_local volatile uint64_t t_making;  /* the GX pipeline key this thread is building now */
static char g_bad_drv[10];  /* "<driver version> ", ready for the handler */
static void bad_note(uint64_t key) {  /* async-signal-safe */
    char l[27];
    memcpy(l, g_bad_drv, 9);
    for (int i = 0; i < 16; i++) l[9 + i] = "0123456789ABCDEF"[(key >> (60 - 4 * i)) & 15];
    l[25] = '\n';
    int fd = open(BAD_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) { if (write(fd, l, 26) != 26) {} close(fd); }
}
static void safe_crash_hook(void) {  /* async-signal-safe: open, write and close only */
    if (t_making && g_bad_drv[0]) bad_note(t_making);
    if ((!g_tr_try && !g_tr_manual) || !t_vk_thread) return;  /* a crash in game code says nothing about the driver */
    int fd = open(SAFE_CRASH_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) close(fd);
}
#endif

const char* render_vk_paths(void) { return g_safe_status; }

/* the states whose pipeline crashed the driver in earlier runs */
static struct { uint64_t key; int n; } g_bad[32];
static int g_nbad;
static int bad_count(uint64_t key) {
    for (int i = 0; i < g_nbad; i++) if (g_bad[i].key == key) return g_bad[i].n;
    return 0;
}
static void bad_load(void) {
#ifdef __ANDROID__
    snprintf(g_bad_drv, sizeof g_bad_drv, "%08X ", g_props.driverVersion);
    t_vk_thread = 1;
    g_crash_hook = safe_crash_hook;
    FILE* f = fopen(BAD_FILE, "r");
    if (!f) return;
    unsigned drv;
    unsigned long long key;
    int other = 0;
    while (fscanf(f, "%x %llx", &drv, &key) == 2) {
        if (drv != g_props.driverVersion) { other = 1; continue; }
        int i = 0;
        while (i < g_nbad && g_bad[i].key != key) i++;
        if (i == 32) break;
        if (i == g_nbad) { g_bad[g_nbad].key = key; g_bad[g_nbad++].n = 0; }
        g_bad[i].n++;
    }
    fclose(f);
    if (other && !g_nbad) remove(BAD_FILE);
    for (int i = 0; i < g_nbad; i++)
        rt_log("[vk] the driver crashed %d time(s) on the shader of state %016llX: %s", g_bad[i].n, (unsigned long long)g_bad[i].key,
               g_bad[i].n > 1 ? "its draws are left out" : "drawn with the general shader");
#endif
}

static void safe_setup_inner(void);
static void safe_setup(void) {
    safe_setup_inner();
    bad_load();
    if (g_nbad >= 3 && !(g_safe & SAFE_SPEC)) {
        g_safe |= SAFE_SPEC;
        rt_log("[vk] %d different shaders crashed this driver: specialized shaders are off", g_nbad);
    }
    char off[64];
    safe_describe(off, sizeof off, g_safe);
    if (g_tr_try) {
        char t[64];
        safe_describe(t, sizeof t, g_tr_try);
        snprintf(g_safe_status, sizeof g_safe_status, "%s. Off in this run: %s. Being tested now: %s.", g_props.deviceName, off, t);
    } else
        snprintf(g_safe_status, sizeof g_safe_status, "%s. Off in this run: %s.", g_props.deviceName, off);
}

static void safe_setup_inner(void) {
    char a[64], b[64], c[64];
    const char* list = getenv("SR_VK_SAFE");
    const char* ms = getenv("SR_VK_MALI_SAFE");
    if (list || ms) {
        g_safe = 0;
        if (list) {
            for (int i = 0; i < 5; i++)
                if (strstr(list, k_safe_names[i])) g_safe |= 1u << i;
        } else if (atoi(ms)) g_safe = SAFE_ALL;
        safe_describe(a, sizeof a, g_safe);
        rt_log("[vk] safe mode set by %s: fast paths off: %s", list ? "SR_VK_SAFE" : "SR_VK_MALI_SAFE", a);
        return;
    }
    if (g_settings.vk_mode == 2) {  /* by hand (Picture page) */
        FILE* mf = fopen(SAFE_CRASH_FILE, "r");
        if (mf) {
            fclose(mf);
            remove(SAFE_CRASH_FILE);
            g_settings.vk_mode = 1;
            settings_save();
            rt_log("[vk] safe mode: the last run crashed in the graphics driver with the paths chosen by hand; the menu is back on Safe");
        }
    }
    if (g_settings.vk_mode) {
        g_safe = g_settings.vk_mode == 1 ? SAFE_ALL : (unsigned)g_settings.vk_off & SAFE_ALL;
        safe_describe(a, sizeof a, g_safe);
        rt_log("[vk] drawing paths set in the menu (%s): fast paths off: %s", g_settings.vk_mode == 1 ? "Safe" : "by hand", a);
#ifdef __ANDROID__
        if (g_settings.vk_mode == 2) {
            g_tr_manual = 1;
            t_vk_thread = 1;
            g_crash_hook = safe_crash_hook;
        }
#endif
        return;
    }
    /* ARM Mali and PowerVR (Honor X5 Plus, PowerVR GE8320, 2026-12-12: the driver's shader compiler crashed at boot
     * with every fast path on, so the phone could not start the game at all) */
    if (g_props.vendorID != 0x13B5 && g_props.vendorID != 0x1010 && !getenv("SR_VK_MALI_TRIAL")) return;  /* the variable: test the trial on another GPU */
    unsigned ver = 0, drv = 0, good = 0, bad = 0, try_ = 0, single = 0, armed = 0;
    FILE* f = fopen(SAFE_FILE, "r");
    if (f) {
        if (fscanf(f, "%u %x %u %u %u %u %u", &ver, &drv, &good, &bad, &try_, &single, &armed) != 7 || ver != 1 ||
            drv != g_props.driverVersion)
            good = bad = try_ = single = armed = 0;
        fclose(f);
    }
    good &= SAFE_TRIAL_BITS, bad &= SAFE_TRIAL_BITS & ~good, try_ &= SAFE_TRIAL_BITS & ~good & ~bad;
    FILE* cf = fopen(SAFE_CRASH_FILE, "r");
    int crashed = cf != NULL;
    if (cf) fclose(cf);
    remove(SAFE_CRASH_FILE);
    if (try_ && (crashed || armed >= 3)) {
        safe_describe(a, sizeof a, try_);
        if (!(try_ & (try_ - 1))) {
            bad |= try_;
            rt_log("[vk] safe mode: the last run %s while trying \"%s\"; it stays off on this phone", crashed ? "crashed" : "did not finish", a);
        } else {
            single = 1;
            rt_log("[vk] safe mode: the last run %s while trying %s; trying them one at a time now", crashed ? "crashed" : "did not finish", a);
        }
        try_ = 0;
        armed = 0;
    }
    unsigned cand = SAFE_TRIAL_BITS & ~good & ~bad;
    unsigned next = !cand ? 0 : !single ? cand : (cand & SAFE_SPEC) ? SAFE_SPEC : (cand & SAFE_CACHE) ? SAFE_CACHE
                  : (cand & SAFE_PREWARM) ? SAFE_PREWARM : SAFE_PUSH;
    if (next != try_) armed = 0;
    g_tr_good = good, g_tr_bad = bad, g_tr_try = next, g_tr_single = single, g_tr_armed = armed;
    g_safe = SAFE_ALL & ~(good | next);
    safe_write();
#ifdef __ANDROID__
    t_vk_thread = 1;
    g_crash_hook = safe_crash_hook;
#endif
    safe_describe(a, sizeof a, good);
    safe_describe(b, sizeof b, bad | SAFE_DUALSRC);
    safe_describe(c, sizeof c, next);
    rt_log("[vk] %s fast paths: proven %s; off %s; on trial in this run %s (SR_VK_SAFE=<list> or SR_VK_MALI_SAFE=1 "
           "sets them by hand)", g_props.vendorID == 0x1010 ? "PowerVR" : "ARM Mali", a, b, c);
}

/* once per presented frame: a trial ends after SAFE_TRIAL_FRAMES race frames */
static void safe_trial_frame(int in_race, unsigned draws) {
    if (!g_tr_try || !in_race || draws < 200) return;
    if (!g_tr_frames++) {
        g_tr_armed++;
        safe_write();
    }
    {   /* SR_VK_TRIALCRASH=<n> (test): crash at the trial's n-th race frame, as a broken driver would */
        static int crash_at = -1;
        if (crash_at < 0) crash_at = getenv("SR_VK_TRIALCRASH") ? atoi(getenv("SR_VK_TRIALCRASH")) : 0;
        if (crash_at && (int)g_tr_frames == crash_at) *(volatile int*)(uintptr_t)0x64 = 0;
    }
    if (g_tr_frames < SAFE_TRIAL_FRAMES) return;
    /* the cache and the prewarm thread are only proven by a run that really used them (the second one) */
    unsigned proven = g_tr_try;
    if (!g_tr_cache_loaded) proven &= ~(unsigned)SAFE_CACHE;
    if (!g_tr_prewarmed) proven &= ~(unsigned)SAFE_PREWARM;
    char a[64];
    safe_describe(a, sizeof a, proven);
    rt_log("[vk] safe mode: %u race frames drawn; fast paths now proven on this phone: %s", g_tr_frames, a);
    g_tr_good |= proven;
    g_tr_try = 0;
    g_tr_armed = 0;
    safe_write();
}

/* ---- swapchain ---- */
static VkSurfaceKHR g_surf;

#ifdef SR_PS5
static int g_ps5_w = 1920, g_ps5_h = 1080;
#endif
static void drawable_size(int* w, int* h) {
#ifdef __SWITCH2__
    u32 width = 0, height = 0;
    nwindowGetDimensions(nwindowGetDefault(), &width, &height);
    *w = (int)width; *h = (int)height;
#elif defined(SR_PS5)
    *w = g_ps5_w; *h = g_ps5_h;  /* the display mode surface_create chose */
#else
    SDL_Vulkan_GetDrawableSize(g_win, w, h);
#endif
}

static int g_full_area, g_quad_clear;
static void efb_size_pick(void) {  /* before the EFB images are made; SR_VK_EXACTEFB=0/1 */
    const char* ex = getenv("SR_VK_EXACTEFB");
    g_s_cap = EFB_SCALE, g_k_cap = WIDE_K_MAX;
    if (ex ? atoi(ex) != 0 : g_full_area) {
        int w = 0, h = 0;
        drawable_size(&w, &h);
        if (w < h) { int t = w; w = h; h = t; }
        float k = h > 0 ? (float)w / (float)h * 0.75f * 1.002f : WIDE_K_MAX;
        g_k_cap = k < 1.0f ? 1.0f : k > WIDE_K_MAX ? WIDE_K_MAX : k;
        g_s_cap = vk_scale();
        if (g_s_cap > EFB_SCALE) g_s_cap = EFB_SCALE;
    }
    g_efb_w = (int)(EFB_WIDTH * g_k_cap * g_s_cap + 0.5f);
    g_efb_h = (int)(EFB_HEIGHT * g_s_cap + 0.5f);
    if (g_s_cap != EFB_SCALE || g_k_cap != WIDE_K_MAX)
        rt_log("[vk] EFB image made to measure: %dx%d (resolution up to %.2fx, screen shape up to %.2f x 4:3)",
               g_efb_w, g_efb_h, (double)g_s_cap, (double)g_k_cap);
}

static int surface_create(void) {
#ifdef __SWITCH2__
    switch2_checkpoint("BEGIN_VULKAN_NATIVE_SURFACE");
    VkViSurfaceCreateInfoNN info = {.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN, .window = nwindowGetDefault()};
    VkResult rc = vkCreateViSurfaceNN(g_inst, &info, NULL, &g_surf);
    rt_log("[switch2] native surface rc=%d", rc);
    return rc == VK_SUCCESS;
#elif defined(SR_PS5)
    /* the console's VideoOut: VK_KHR_display's first display in its first mode, as the Brawl Recompiled
     * port's Dawn presents (RADV's PS5 window system registers the swapchain's images with VideoOut) */
    uint32_t count = 1;
    VkDisplayPropertiesKHR display = {0};
    VkResult r = vkGetPhysicalDeviceDisplayPropertiesKHR(g_pd, &count, &display);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !count) { rt_log("[vk] no display (%d)", (int)r); return 0; }
    count = 1;
    VkDisplayModePropertiesKHR mode = {0};
    r = vkGetDisplayModePropertiesKHR(g_pd, display.display, &count, &mode);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !count) { rt_log("[vk] no display mode (%d)", (int)r); return 0; }
    VkDisplaySurfaceCreateInfoKHR info = {VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR};
    info.displayMode = mode.displayMode;
    info.planeIndex = 0;
    info.planeStackIndex = 0;
    info.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    info.globalAlpha = 1.0f;
    info.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    info.imageExtent = mode.parameters.visibleRegion;
    g_ps5_w = (int)info.imageExtent.width;
    g_ps5_h = (int)info.imageExtent.height;
    rt_log("[vk] display %s: %ux%u, %.2f Hz", display.displayName ? display.displayName : "VideoOut",
           info.imageExtent.width, info.imageExtent.height, mode.parameters.refreshRate / 1000.0);
    r = vkCreateDisplayPlaneSurfaceKHR(g_inst, &info, NULL, &g_surf);
    if (r != VK_SUCCESS) rt_log("[vk] vkCreateDisplayPlaneSurfaceKHR: %d", (int)r);
    return r == VK_SUCCESS;
#else
    return SDL_Vulkan_CreateSurface(g_win, g_inst, &g_surf);
#endif
}
static VkSwapchainKHR g_swap;
static VkFormat g_swap_fmt = VK_FORMAT_UNDEFINED;
static VkExtent2D g_ext;      /* the screen as the game sees it (landscape) */
static VkExtent2D g_img_ext;  /* the swapchain images: g_ext, or its sides swapped when pre-rotated */
static float g_rot[4] = {1, 0, 0, 1};  /* clip-space rotation of the screen quads (pre-rotation, SR_VK_PRETRANSFORM=1) */
static uint32_t g_nimg;
static VkImage g_simg[8];
static VkImageView g_sview[8];
static VkImageLayout g_slayout[8];
static VkSemaphore g_sdone[8];
static int g_swap_can_read;
#ifdef __SWITCH2__
static VkPresentModeKHR g_present_mode = VK_PRESENT_MODE_FIFO_KHR;
#include "platform/switch2/render_present.h"

static void native_display_rate(int target) {
    /* Request only rates the OS/display support. Zero means every refresh;
     * default/30 mode retains the accepted 60 Hz window interval. */
    unsigned fps = target > 0 ? (unsigned)target : 0;
    Result rc = target ? nwindowSetFrameRates(nwindowGetDefault(), fps, fps, true)
                       : nwindowSetSwapInterval(nwindowGetDefault(), 1);
    rt_log("[vk2-rate] window request=%d (0=default, -1=every refresh) rc=%08X", target, rc);
}

#endif
static int g_swap_bad;  /* needs making again before the next present */
/* VK_ERROR_DEVICE_LOST seen (the GPU was reset): the frame is dropped and execute() rebuilds the device first.
 * Seen on Adreno while the screen is recorded (docs/notes/android.md "Open: device lost"). */
static int g_lost;
/* device-lost bisect tools (2026-11-06, docs/notes/android.md): SR_VK_DRAWS=lo-hi sends only draws lo..hi-1 of
 * each frame to the GPU; SR_VK_ONEPIPE=1 keeps a pass's first pipeline (wrong picture) */
static unsigned g_draw_lo, g_draw_hi = ~0u;
static int g_one_pipe;
static unsigned g_cnt[5];  /* per-draw state changes over the report's 300 frames: uniform rebinds, texture changes, viewports, scissors, alpha passes */
static unsigned g_fr_binds, g_binds_sum;  /* GX pipeline switches this frame, and summed for the report */
static uint64_t g_last_gpu_ns;  /* the last measured frame's GPU time (for the [hitch] line) */
#if defined(__SWITCH2__) || defined(__ANDROID__) || defined(SR_PS5)  /* the frame pacer needs it to know when 60 fits again */
double platform_gpu_frame_ms(void) { return g_last_gpu_ns ? (double)g_last_gpu_ns / 1e6 : -1.0; }
#endif

/* a call's result where the device can be lost: 1 if it worked, 0 if lost (noted), else a fatal error */
static int vk_ok(VkResult r, const char* what) {
    if (r == VK_SUCCESS) return 1;
    if (r == VK_ERROR_DEVICE_LOST) {
        if (!g_lost) { rt_log("[vk] device lost (%s)", what); tl_dump("GPU device lost"); }
        g_lost = 1;
        return 0;
    }
    rt_fatal("[vk] %s failed: %d", what, (int)r);
}

/* ---- frame slots ---- */
static VkBuffer g_sbuf[2];
static VkDeviceMemory g_smem[2];
static uint8_t* g_smap[2];
static VkCommandPool g_cpool;
static VkCommandBuffer g_cb[2];
static VkCommandBuffer g_cmd;  /* this frame's */
static VkFence g_fence[2];
static int g_fenced[2];
static VkSemaphore g_acq[2];
static VkDescriptorPool g_dpool_static, g_dpool_frame[2];
static VkDescriptorSet g_ubo_set[2];
static unsigned g_slot;
static int* g_retired[2];
static uint32_t g_nretired[2];
static uint32_t g_stage_off;

/* ---- layouts, shaders, pipelines ---- */
static VkDescriptorSetLayout g_dsl_ubo, g_dsl_tex, g_dsl_one;
static VkPipelineLayout g_pl_gx, g_pl_quad;
static VkShaderModule g_sm_vs, g_sm_fs, g_sm_fs_ind, g_sm_qvs, g_sm_tex, g_sm_fill, g_sm_touch;
static VkShaderModule g_sm_fs_alpha, g_sm_fs_ind_alpha;
static VkShaderModule g_sm_bright, g_sm_blur, g_sm_grade, g_sm_easu, g_sm_rcas, g_sm_sky;  /* picture options */
/* Specialized fragment shaders (as on the Switch): one per recorded state key, with the TEV setup folded
 * into constants. A GX pipeline key carries SPEC_FLAG and the low 24 bits of the state's key hash in
 * bits 36-59; states without one use the ubershader, and their keys go to shader_keys.txt in the app
 * folder for the next build (tools/gen_shaders.py, build/shaderkeys/). SR_NOSPEC=1: ubershader only. */
#define SPEC_FLAG (1ull << 60)
#define SPEC_SHIFT 36
#define ALPHA_PASS_FLAG (1ull << 61)
#define CONST_ALPHA_FLAG (1ull << 62)
static VkShaderModule g_spec_sm[GX_SPEC_COUNT > 0 ? GX_SPEC_COUNT : 1];
static VkShaderModule g_spec_alpha_sm[GX_SPEC_COUNT > 0 ? GX_SPEC_COUNT : 1];
static int g_spec_on = 1;
static unsigned long long g_spec_hits, g_spec_misses;  /* states, for the log */
static VkPipelineCache g_pcache;
static unsigned g_pipes_new, g_pipes_total;
static uint64_t g_pcache_saved_ns;
static uint64_t* g_keys;          /* the keys in PIPE_KEYS_FILE plus the ones first built this run */
static uint32_t g_nkeys, g_keys_cap, g_keys_saved;
/* this frame's render-thread costs, for the [hitch] line */
static uint64_t g_fr_pipe_ns, g_fr_wait_ns, g_fr_img_ns, g_fr_acq_ns;
/* frame phases summed over the 300-frame report: copy-in, recording, submit, present */
static uint64_t g_ph_in, g_ph_rec, g_ph_sub, g_ph_pres, g_ph_acq;
/* GPU time per frame: a timestamp at the start and the end of each slot's command buffer */
static VkQueryPool g_qpool;
static int g_ts_written[2];
static uint64_t g_gpu_ns_sum, g_gpu_ns_max;
static unsigned g_gpu_frames, g_passes, g_passes_sum;
static unsigned g_fr_pipe_n, g_fr_img_n;
static VkSampler g_samp[36], g_samp_lin, g_samp_near;

/* ---- images ---- */
typedef struct VkImg {
    VkImage img;
    VkImageView view;
    VkImageLayout layout;
    VkDeviceMemory mem;  /* own memory (images outside the pool), else VK_NULL_HANDLE */
    uint32_t off, size, w, h;
    int live;
    uint32_t gen;
} VkImg;
static VkDeviceMemory g_pool_mem;
static uint32_t g_pool_type = UINT32_MAX;
static VkImg g_efb, g_depth, g_ov, g_dummy, g_icons;
static VkImg* g_tex;
static int g_tex_cap;
static unsigned g_ov_version = ~0u;
static int g_ov_box[4];      /* what the shown picture covers (cleared while nothing shows) */
static int g_ov_tex_box[4] = {0, 0, OVERLAY_W, OVERLAY_H};  /* what the overlay texture holds, kept until an upload clears it */
static unsigned g_presented, g_frames_done;

/* ---- legacy rendering objects ----
 * Render passes outlive pipelines, including background prewarm. Only this cache is shared with
 * prewarm; framebuffers belong to the render thread and follow the lifetime of their image views.
 * LOAD and CLEAR passes are compatible (same formats/sample counts/subpass references). */
typedef struct LegacyPass {
    VkFormat color, depth;
    int clear;
    VkRenderPass pass;
    struct LegacyPass* next;
} LegacyPass;
typedef struct LegacyFramebuffer {
    VkImageView color, depth;
    uint32_t w, h;
    VkFramebuffer fb;
    struct LegacyFramebuffer* next;
} LegacyFramebuffer;
static LegacyPass* g_legacy_passes;
static LegacyFramebuffer* g_legacy_fbs;
static mtx_t g_pass_lock;

static VkRenderPass legacy_pass(VkFormat color, VkFormat depth, int clear) {
    mtx_lock(&g_pass_lock);
    for (LegacyPass* p = g_legacy_passes; p; p = p->next)
        if (p->color == color && p->depth == depth && p->clear == clear) {
            mtx_unlock(&g_pass_lock);
            return p->pass;
        }
    VkAttachmentDescription a[2] = {
        {0, color, VK_SAMPLE_COUNT_1_BIT, clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
         VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {0, depth, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
    VkAttachmentReference c = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference d = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 1, &c, NULL,
                                depth != VK_FORMAT_UNDEFINED ? &d : NULL, 0, NULL};
    /* Also order LOAD after an earlier pass with the same layout (to_layout is then a no-op).
     * Layout changes and transfer/sample hazards remain in barrier()/to_layout(), outside the pass. */
    VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    VkAccessFlags reads = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    VkSubpassDependency deps[2] = {
        {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, stages,
         VK_ACCESS_MEMORY_WRITE_BIT, reads | writes, 0},
        {0, VK_SUBPASS_EXTERNAL, stages, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
         writes, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, 0}};
    VkRenderPassCreateInfo ci = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0,
                                depth != VK_FORMAT_UNDEFINED ? 2u : 1u, a, 1, &sub, 2, deps};
    LegacyPass* p = calloc(1, sizeof *p);
    VKC(vkCreateRenderPass(g_dev, &ci, NULL, &p->pass));
    p->color = color; p->depth = depth; p->clear = clear;
    p->next = g_legacy_passes; g_legacy_passes = p;
    mtx_unlock(&g_pass_lock);
    return p->pass;
}

static VkFramebuffer legacy_framebuffer(VkRenderPass pass, VkImageView color, VkImageView depth,
                                        uint32_t w, uint32_t h) {
    for (LegacyFramebuffer* f = g_legacy_fbs; f; f = f->next)
        if (f->color == color && f->depth == depth && f->w == w && f->h == h) return f->fb;
    VkImageView views[2] = {color, depth};
    VkFramebufferCreateInfo ci = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, pass,
                                 depth ? 2u : 1u, views, w, h, 1};
    LegacyFramebuffer* f = calloc(1, sizeof *f);
    VKC(vkCreateFramebuffer(g_dev, &ci, NULL, &f->fb));
    f->color = color; f->depth = depth; f->w = w; f->h = h;
    f->next = g_legacy_fbs; g_legacy_fbs = f;
    return f->fb;
}

/* Called only when the image's existing fence/idle retirement permits destroying its view.
 * A null view drops every framebuffer at device teardown, after prewarm and GPU work have stopped. */
static void setc_clear(void);
static void legacy_forget_view(VkImageView view) {
    setc_clear();  /* a remembered descriptor set may name this view */
    for (LegacyFramebuffer** pp = &g_legacy_fbs; *pp;) {
        LegacyFramebuffer* f = *pp;
        if (!view || f->color == view || f->depth == view) {
            vkDestroyFramebuffer(g_dev, f->fb, NULL);
            *pp = f->next; free(f);
        } else pp = &f->next;
    }
}

static void legacy_teardown(void) {
    legacy_forget_view(VK_NULL_HANDLE);
    while (g_legacy_passes) {
        LegacyPass* p = g_legacy_passes;
        vkDestroyRenderPass(g_dev, p->pass, NULL);
        g_legacy_passes = p->next; free(p);
    }
}

/* the picture test (pictest.h): 1 = the normal way */
static int g_ptest = PT_NORMAL;
/* Adreno 61x (Mi Note 10 Lite, Adreno 618, driver 801F6000): the race picture kept compressed comes out in torn 16 x 4 blocks, and
 * objects with a second texture (a shiny layer) are not drawn at all: bind_textures; how the layer is placed (gx.vert SHINE_WAY) made
 * no difference on the phone (its player's tests, 2026-12-28). SR_VK_PLAIN=0/1, SR_VK_SHINE=0-4 override. */
static int g_plain_efb, g_shine;
#define PTEST_FILE "pictest.running"  /* the test that is starting; gone once it has shown 900 pictures or the player moves on */
static void rendering_end(void) {
    if (g_dynamic) p_end_rendering(g_cmd);
    else vkCmdEndRenderPass(g_cmd);
}
/* ---- end legacy rendering objects ---- */

/* ---------------------------------------------------------------- small helpers */
static uint32_t mem_type(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags prefer) {
    for (int pass = 0; pass < 2; pass++)
        for (uint32_t i = 0; i < g_mem.memoryTypeCount; i++) {
            VkMemoryPropertyFlags f = g_mem.memoryTypes[i].propertyFlags;
            if ((bits & (1u << i)) && (f & want) == want && (pass || (f & prefer) == prefer)) return i;
        }
    rt_fatal("[vk] no memory type for bits %X flags %X", bits, want);
}

static VkShaderModule shader(const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, bytes, code};
    VkShaderModule m;
    VKC(vkCreateShaderModule(g_dev, &ci, NULL, &m));
    return m;
}

static void barrier(VkImage img, VkImageAspectFlags aspect, VkImageLayout* cur, VkImageLayout to) {
    if (*cur == to && to != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && to != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) return;
    /* everything before, everything after: simple and correct; finer stages later if it shows in profiles */
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, VK_ACCESS_MEMORY_WRITE_BIT,
                              VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, *cur, to, VK_QUEUE_FAMILY_IGNORED,
                              VK_QUEUE_FAMILY_IGNORED, img, {aspect, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    *cur = to;
}
static void to_layout(VkImg* t, VkImageLayout to) {
    VkImageAspectFlags a = t == &g_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    if (t == &g_depth && (g_depth_fmt == VK_FORMAT_D24_UNORM_S8_UINT || g_depth_fmt == VK_FORMAT_D32_SFLOAT_S8_UINT))
        a |= VK_IMAGE_ASPECT_STENCIL_BIT;
    if (t->layout == to) return;
    barrier(t->img, a, &t->layout, to);
}

/* ---- image pool: first-fit free list (as render_deko.c) ---- */
typedef struct Block { uint32_t off, size; struct Block* next; } Block;
static Block* g_free_list;

static uint32_t pool_alloc(uint32_t size, uint32_t align) {
    for (Block** pp = &g_free_list; *pp; pp = &(*pp)->next) {
        Block* b = *pp;
        uint32_t start = (b->off + align - 1) & ~(align - 1);
        if (start < b->off || size > b->size || start - b->off > b->size - size) continue;
        uint32_t end = start + size, b_end = b->off + b->size;
        if (start > b->off) {
            b->size = start - b->off;
            if (end < b_end) {
                Block* n = malloc(sizeof *n);
                n->off = end; n->size = b_end - end; n->next = b->next;
                b->next = n;
            }
        } else if (end < b_end) {
            b->off = end; b->size = b_end - end;
        } else {
            *pp = b->next;
            free(b);
        }
        return start;
    }
    return UINT32_MAX;  /* fragmented/full: give this image its own allocation */
}

static void pool_free(uint32_t off, uint32_t size) {
    Block* n = malloc(sizeof *n);
    n->off = off; n->size = size;
    Block** pp = &g_free_list;
    while (*pp && (*pp)->off < off) pp = &(*pp)->next;
    n->next = *pp;
    *pp = n;
    if (n->next && n->off + n->size == n->next->off) {
        Block* x = n->next;
        n->size += x->size; n->next = x->next; free(x);
    }
    for (Block* p = g_free_list; p && p->next; p = p->next)
        if (p->next == n && p->off + p->size == n->off) {
            p->size += n->size; p->next = n->next; free(n);
            break;
        }
}

/* g_plain_efb: an image the driver does not keep compressed (another view format or a storage image allowed) */
static int g_img_plain;
static void image_make(VkImg* t, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage, int in_pool) {
    uint64_t t0 = platform_now_ns();
    memset(t, 0, sizeof *t);
    VkImageFormatProperties fp;
    VkResult supported = vkGetPhysicalDeviceImageFormatProperties(g_pd, fmt, VK_IMAGE_TYPE_2D,
                                                                  VK_IMAGE_TILING_OPTIMAL, usage, 0, &fp);
    if (supported != VK_SUCCESS || w > fp.maxExtent.width || h > fp.maxExtent.height)
        rt_fatal("[vk] unsupported image: format %d usage %X extent %ux%u (result %d)", fmt, usage, w, h, supported);
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, fmt, {w, h, 1}, 1, 1,
                            VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, usage, VK_SHARING_MODE_EXCLUSIVE, 0, NULL,
                            VK_IMAGE_LAYOUT_UNDEFINED};
    if (g_img_plain) {
        VkImageFormatProperties q;
        if (vkGetPhysicalDeviceImageFormatProperties(g_pd, fmt, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage | VK_IMAGE_USAGE_STORAGE_BIT,
                                                          VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, &q) == VK_SUCCESS && w <= q.maxExtent.width && h <= q.maxExtent.height) {
            ci.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
            ci.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        }
        rt_log("[vk] the game's picture is %s", ci.flags ? "a changeable-format storage image" : "as always (this chip takes neither)");
    }
    VKC(vkCreateImage(g_dev, &ci, NULL, &t->img));
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(g_dev, t->img, &mr);
    if (mr.size > g_max_alloc) rt_fatal("[vk] image allocation exceeds device limit (%llu bytes)", (unsigned long long)mr.size);
    if (in_pool && (mr.memoryTypeBits & (1u << g_pool_type)) && mr.size <= UINT32_MAX && mr.alignment <= UINT32_MAX) {
        t->size = (uint32_t)mr.size;
        t->off = pool_alloc(t->size, (uint32_t)mr.alignment);
    } else t->off = UINT32_MAX;
    if (t->off != UINT32_MAX) VKC(vkBindImageMemory(g_dev, t->img, g_pool_mem, t->off));
    else {
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size,
                                   mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0)};
        VkDeviceMemory m;
        VKC(vkAllocateMemory(g_dev, &ai, NULL, &m));
        VKC(vkBindImageMemory(g_dev, t->img, m, 0));
        t->mem = m;
    }
    int depth = fmt == g_depth_fmt && (usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    VkImageAspectFlags aspect = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    if (depth && fmt != VK_FORMAT_D32_SFLOAT) aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, t->img, VK_IMAGE_VIEW_TYPE_2D, fmt,
                                {0, 0, 0, 0}, {aspect, 0, 1, 0, 1}};
    VKC(vkCreateImageView(g_dev, &vi, NULL, &t->view));
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->w = w;
    t->h = h;
    t->live = 1;
    t->gen = 0xFFFFFFFFu;
    g_fr_img_ns += platform_now_ns() - t0;
    g_fr_img_n++;
}

static void image_free(VkImg* t) {
    if (!t->live) return;
    legacy_forget_view(t->view);
    vkDestroyImageView(g_dev, t->view, NULL);
    vkDestroyImage(g_dev, t->img, NULL);
    if (t->mem) vkFreeMemory(g_dev, t->mem, NULL);
    else pool_free(t->off, t->size);
    t->live = 0;
}

/* ---- textures ---- */
static VkImg* tex_slot(int id) {
    if (id >= g_tex_cap) {
        int n = g_tex_cap ? g_tex_cap : 1024;
        while (n <= id) n *= 2;
        g_tex = realloc(g_tex, n * sizeof *g_tex);
        memset(g_tex + g_tex_cap, 0, (n - g_tex_cap) * sizeof *g_tex);
        g_tex_cap = n;
    }
    return &g_tex[id];
}

static void tex_destroy(int id) {
    if (id < g_tex_cap) image_free(&g_tex[id]);
}

/* texture `id` exists and holds its current pixels; outside rendering (uploads are transfer commands) */
static VkImg* tex_prepare(int id) {
    GxTexture* gt = gx_texture_get(id);
    if (!gt) return NULL;
    VkImg* t = tex_slot(id);
    float cs = vk_scale();
    if (cs > g_s_cap) cs = g_s_cap;
    uint32_t w = gt->is_copy ? (uint32_t)(gt->width * cs + 0.5f) : gt->width;
    uint32_t h = gt->is_copy ? (uint32_t)(gt->height * cs + 0.5f) : gt->height;
    if (!w) w = 1;
    if (!h) h = 1;
    if (!t->live)
        image_make(t, w, h, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                       (gt->is_copy ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0), 1);
    if (!gt->is_copy && t->gen != gt->gen) {
        uint32_t bytes = gt->width * gt->height * 4;
        if (g_stage_off + bytes > SLOT_STAGE) return t;  /* staging full this frame: next frame */
        memcpy(g_smap[g_slot] + OFF_STAGE + g_stage_off, gt->rgba, bytes);
        to_layout(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy r = {OFF_STAGE + g_stage_off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {gt->width, gt->height, 1}};
        vkCmdCopyBufferToImage(g_cmd, g_sbuf[g_slot], t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        g_stage_off = (g_stage_off + bytes + 255) & ~255u;
        t->gen = gt->gen;
    }
    if (t->layout == VK_IMAGE_LAYOUT_UNDEFINED || t->layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        to_layout(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return t;
}

/* ---------------------------------------------------------------- pipelines */
enum { TGT_EFB, TGT_TEX, TGT_SWAP };
/* new kinds go at the end: the pipeline-key files of earlier runs stay valid */
enum { Q_TEX_OPAQUE, Q_TEX_OVER, Q_FILL, Q_TOUCH, Q_BRIGHT, Q_BLUR, Q_SCREEN, Q_GRADE, Q_EASU, Q_RCAS, Q_SKY };

typedef struct { uint64_t key; VkPipeline p; } PipeEntry;
static PipeEntry* g_pipes;
static uint32_t g_pipes_cap;

static VkPipeline pipe_find(uint64_t key) {
    if (!g_pipes_cap) return VK_NULL_HANDLE;
    for (uint32_t i = (uint32_t)(key * 0x9E3779B97F4A7C15ull >> 40) & (g_pipes_cap - 1);; i = (i + 1) & (g_pipes_cap - 1)) {
        if (!g_pipes[i].p) return VK_NULL_HANDLE;
        if (g_pipes[i].key == key) return g_pipes[i].p;
    }
}
static void pipe_put(uint64_t key, VkPipeline p) {
    if ((g_pipes_total + 1) * 2 > g_pipes_cap) {
        PipeEntry* old = g_pipes;
        uint32_t oc = g_pipes_cap;
        g_pipes_cap = oc ? oc * 2 : 1024;
        g_pipes = calloc(g_pipes_cap, sizeof *g_pipes);
        g_pipes_total = 0;
        for (uint32_t i = 0; i < oc; i++)
            if (old[i].p) pipe_put(old[i].key, old[i].p);
        free(old);
    }
    uint32_t i = (uint32_t)(key * 0x9E3779B97F4A7C15ull >> 40) & (g_pipes_cap - 1);
    while (g_pipes[i].p) i = (i + 1) & (g_pipes_cap - 1);
    g_pipes[i].key = key;
    g_pipes[i].p = p;
    g_pipes_total++;
}

static VkPipeline pipe_build(VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, int gx_vertices,
                             VkPrimitiveTopology topo, const VkPipelineColorBlendAttachmentState* blend,
                             const VkPipelineDepthStencilStateCreateInfo* ds, VkCullModeFlags cull, int target) {
    VkPipelineShaderStageCreateInfo st[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", NULL},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", NULL}};
    static const VkSpecializationMapEntry se = {0, 0, sizeof(int)};  /* gx.vert SHINE_WAY */
    const VkSpecializationInfo si = {1, &se, sizeof g_shine, &g_shine};
    if (gx_vertices && g_shine) st[0].pSpecializationInfo = &si;
    VkVertexInputBindingDescription vb = {0, sizeof(GxVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    static const uint32_t offs[10] = {
        offsetof(GxVertex, pos), offsetof(GxVertex, nrm), offsetof(GxVertex, col[0]), offsetof(GxVertex, col[1]),
        offsetof(GxVertex, tex[0]), offsetof(GxVertex, tex[2]), offsetof(GxVertex, tex[4]), offsetof(GxVertex, tex[6]),
        offsetof(GxVertex, tmtx[0]), offsetof(GxVertex, tmtx[4])};
    VkVertexInputAttributeDescription va[10];
    for (int i = 0; i < 10; i++) va[i] = (VkVertexInputAttributeDescription){(uint32_t)i, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offs[i]};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0,
                                               gx_vertices ? 1u : 0u, &vb, gx_vertices ? 10u : 0u, va};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, topo, VK_FALSE};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, NULL, 1, NULL};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = cull;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;  /* GX front faces are clockwise on screen (as render_deko.c) */
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE, 0, 1, blend};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 2, dyn};
    VkFormat cf = target == TGT_SWAP ? g_swap_fmt : VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfoKHR ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR, NULL, 0, 1, &cf,
                                           target == TGT_EFB ? g_depth_fmt : VK_FORMAT_UNDEFINED, VK_FORMAT_UNDEFINED};
    VkPipelineDepthStencilStateCreateInfo no_ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkRenderPass pass = g_dynamic ? VK_NULL_HANDLE : legacy_pass(cf, target == TGT_EFB ? g_depth_fmt : VK_FORMAT_UNDEFINED, 0);
    VkGraphicsPipelineCreateInfo gi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, g_dynamic ? &ri : NULL, 0, 2, st, &vi, &ia, NULL, &vp, &rs, &ms,
                                       target == TGT_EFB ? (ds ? ds : &no_ds) : NULL, &cb, &dy, layout, pass, 0,
                                       VK_NULL_HANDLE, -1};
    if (g_pipe_log) {
        rt_log("[vk] pipeline state: target %d, gx vertices %d, topology %d, cull %u, blend %u (%d,%d,%d / %d,%d,%d) mask %X, "
               "depth %s test %u write %u op %d, fragment %s, %s", target, gx_vertices, (int)topo, (unsigned)cull,
               blend->blendEnable, (int)blend->srcColorBlendFactor, (int)blend->dstColorBlendFactor, (int)blend->colorBlendOp,
               (int)blend->srcAlphaBlendFactor, (int)blend->dstAlphaBlendFactor, (int)blend->alphaBlendOp,
               (unsigned)blend->colorWriteMask, target == TGT_EFB ? "on" : "none", ds ? ds->depthTestEnable : 0,
               ds ? ds->depthWriteEnable : 0, ds ? (int)ds->depthCompareOp : -1,
               fs == g_sm_fs ? "ubershader" : fs == g_sm_fs_ind ? "ubershader+indirect" : fs == g_sm_fs_alpha ? "alpha pass"
               : fs == g_sm_fs_ind_alpha ? "alpha pass+indirect" : "other", g_dynamic ? "dynamic" : "legacy pass");
        fflush(stderr);
    }
    VkPipeline p;
    uint64_t t0 = platform_now_ns();
    VK_STEP("vkCreateGraphicsPipelines (target << 32 | fragment module)", ((uint64_t)target << 32) | (uint32_t)(uintptr_t)fs);
    VKC(vkCreateGraphicsPipelines(g_dev, g_pcache, 1, &gi, NULL, &p));  /* the cache is internally synchronized */
    VK_STEP("after vkCreateGraphicsPipelines", 0);
    __atomic_fetch_add(&g_pipes_new, 1, __ATOMIC_RELAXED);
    uint64_t dt = platform_now_ns() - t0;
    if (dt > 20000000ull) rt_log("[vk] a pipeline took %.0f ms to make", dt / 1e6);
    return p;
}

static VkBlendFactor src1_ok(VkBlendFactor f) {  /* without dual-source blending: the nearest single-source factor */
    if (g_dual_src) return f;
    if (f == VK_BLEND_FACTOR_SRC1_ALPHA) return VK_BLEND_FACTOR_SRC_ALPHA;
    if (f == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA) return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    return f;
}

/* the pipeline for a GX state: key bits (see gx_pipe) */
static VkPipeline gx_pipe_make(uint64_t key) {
    int alpha_pass = (key & ALPHA_PASS_FLAG) != 0;
    int ind = key & 1, blend_on = (key >> 1) & 1, revsub = (key >> 2) & 1;
    VkPipelineColorBlendAttachmentState b = {0};
    b.blendEnable = blend_on;
    b.srcColorBlendFactor = src1_ok((VkBlendFactor)((key >> 3) & 31));
    b.dstColorBlendFactor = src1_ok((VkBlendFactor)((key >> 8) & 31));
    b.srcAlphaBlendFactor = src1_ok((VkBlendFactor)((key >> 13) & 31));
    b.dstAlphaBlendFactor = src1_ok((VkBlendFactor)((key >> 18) & 31));
    b.colorBlendOp = b.alphaBlendOp = revsub ? VK_BLEND_OP_REVERSE_SUBTRACT : VK_BLEND_OP_ADD;
    b.colorWriteMask = (VkColorComponentFlags)((key >> 23) & 15);
    if (alpha_pass) b.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
    else if (key & CONST_ALPHA_FLAG) b.colorWriteMask &= ~VK_COLOR_COMPONENT_A_BIT;
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = (key >> 27) & 1;
    ds.depthWriteEnable = (key >> 28) & 1;
    ds.depthCompareOp = (VkCompareOp)((key >> 29) & 7);
    if (alpha_pass) {
        /* Re-test exactly the fragments the colour draw wrote, without writing depth twice. */
        if (ds.depthTestEnable && ds.depthWriteEnable && ds.depthCompareOp != VK_COMPARE_OP_NEVER)
            ds.depthCompareOp = VK_COMPARE_OP_EQUAL;
        ds.depthWriteEnable = VK_FALSE;
    }
    VkCullModeFlags cull = (VkCullModeFlags)((key >> 32) & 3);
    VkPrimitiveTopology topo = (VkPrimitiveTopology)((key >> 34) & 3);
    VkShaderModule fs = alpha_pass ? (ind ? g_sm_fs_ind_alpha : g_sm_fs_alpha) : (ind ? g_sm_fs_ind : g_sm_fs);
    const int bad = g_nbad ? bad_count(key) : 0;  /* crashed the driver before (bad_load) */
    if (bad > 1 || (bad && !(key & SPEC_FLAG))) return VK_NULL_HANDLE;  /* the general shader crashed too: left out */
    if ((key & SPEC_FLAG) && !bad && g_spec_on) {  /* off: recorded keys too; a key from an older table that no longer matches keeps the ubershader */
        uint32_t tag = (uint32_t)(key >> SPEC_SHIFT) & 0xFFFFFFu;
        for (int i = 0; i < GX_SPEC_COUNT; i++)
            if ((uint32_t)(k_spec_keys[i] & 0xFFFFFFu) == tag && g_spec_sm[i]) {
                fs = alpha_pass ? g_spec_alpha_sm[i] : g_spec_sm[i]; break;
            }
    }
#ifdef __ANDROID__
    t_making = key;
    {   /* SR_VK_PIPECRASH=<n> (test): crash while building this run's n-th specialized pipeline, as that driver does */
        static int at = -1;
        static _Atomic int made;
        if (at < 0) at = getenv("SR_VK_PIPECRASH") ? atoi(getenv("SR_VK_PIPECRASH")) : 0;
        if (at && fs != g_sm_fs && fs != g_sm_fs_ind && fs != g_sm_fs_alpha && fs != g_sm_fs_ind_alpha && ++made == at) *(volatile int*)(uintptr_t)0x64 = 0;
    }
#endif
    VkPipeline p = pipe_build(g_sm_vs, fs, g_pl_gx, 1, topo, &b, &ds, cull, TGT_EFB);
#ifdef __ANDROID__
    t_making = 0;
#endif
    return p;
}

/* a screen quad's pipeline: kind (Q_*), target */
static VkPipeline quad_pipe_make(uint64_t key) {
    int kind = (int)(key & 15), target = (int)((key >> 4) & 15);
    VkColorComponentFlags mask = (VkColorComponentFlags)((key >> 8) & 15);
    VkPipelineColorBlendAttachmentState b = {0};
    b.colorWriteMask = mask;
    if (kind == Q_TEX_OVER || kind == Q_TOUCH) {  /* premultiplied alpha over */
        b.blendEnable = VK_TRUE;
        b.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        b.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        b.colorBlendOp = b.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (kind == Q_SKY) {  /* the sky panorama: alpha = the setting's amount */
        b.blendEnable = VK_TRUE;
        b.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        b.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        b.colorBlendOp = b.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (kind == Q_SCREEN) {  /* bloom: screen blend, 1 - (1 - dst) * (1 - src) */
        b.blendEnable = VK_TRUE;
        b.srcColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        b.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        b.colorBlendOp = b.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkShaderModule fs = kind == Q_FILL ? g_sm_fill : kind == Q_TOUCH ? g_sm_touch : kind == Q_BRIGHT ? g_sm_bright
                      : kind == Q_BLUR || kind == Q_SCREEN ? g_sm_blur : kind == Q_GRADE ? g_sm_grade
                      : kind == Q_EASU ? g_sm_easu : kind == Q_RCAS ? g_sm_rcas : kind == Q_SKY ? g_sm_sky : g_sm_tex;
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    if (kind == Q_SKY) {  /* only where the EFB depth is at the far plane (the shader writes 0.99999), no depth write */
        ds.depthTestEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    }
    return pipe_build(g_sm_qvs, fs, g_pl_quad, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, &b, &ds, VK_CULL_MODE_NONE, target);
}

/* ---- pipeline prewarm: the keys of every pipeline made in earlier runs (PIPE_KEYS_FILE) are built on a
 * helper thread at boot, so a state's first draw does not wait 50-250 ms for the driver's compiler. The
 * finished pipelines are handed to the render thread (pipe_drain); a key it needs before the helper got
 * there is built by the render thread itself, and the helper's copy is dropped. */
static mtx_t g_pw_lock;
static PipeEntry* g_pw_done;
static uint32_t g_pw_ndone, g_pw_cap;
static _Atomic int g_pw_running;  /* the render thread waits for all pass/pipeline users before teardown */
static _Atomic int g_pw_cancel;
#if !defined(__SWITCH2__) && !defined(SR_PS5)
static SDL_Thread* g_pw_thread;
#endif

static VkPipeline pipe_make(uint64_t key) { return (key >> 63) ? quad_pipe_make(key) : gx_pipe_make(key); }

static void key_note(uint64_t key) {  /* a key first built this run: saved with the pipeline cache */
    if (g_nkeys == g_keys_cap) {
        g_keys_cap = g_keys_cap ? g_keys_cap * 2 : 256;
        g_keys = realloc(g_keys, g_keys_cap * sizeof *g_keys);
    }
    g_keys[g_nkeys++] = key;
}

static void keys_save(void) {
    if (g_nkeys == g_keys_saved) return;
    FILE* f = fopen(PIPE_KEYS_FILE, "wb");
    if (!f) return;
    uint32_t hd[2] = {PIPE_KEYS_MAGIC, g_nkeys};
    fwrite(hd, sizeof hd, 1, f);
    fwrite(g_keys, sizeof *g_keys, g_nkeys, f);
    fclose(f);
    g_keys_saved = g_nkeys;
}

static void pipe_drain(void) {  /* render thread: take the helper's finished pipelines */
    if (!__atomic_load_n(&g_pw_ndone, __ATOMIC_ACQUIRE)) return;
    mtx_lock(&g_pw_lock);
    for (uint32_t i = 0; i < g_pw_ndone; i++) {
        if (pipe_find(g_pw_done[i].key)) vkDestroyPipeline(g_dev, g_pw_done[i].p, NULL);
        else pipe_put(g_pw_done[i].key, g_pw_done[i].p);
    }
    g_pw_ndone = 0;
    mtx_unlock(&g_pw_lock);
}

/* swap_destroy has waited for GPU work. Stop the producer before changing the format it reads,
 * then discard incompatible pipelines. Disk keys describe states, not handles, and remain useful. */
static void async_stop(void);
static void prewarm_stop(void) {
    async_stop();
    g_pw_cancel = 1;
#if defined(__SWITCH2__) || defined(SR_PS5)
    while (g_pw_running) platform_sleep_ns(1000000);  /* the helper clears it as its last step */
#else
    if (g_pw_thread) {
        SDL_WaitThread(g_pw_thread, NULL);  /* includes SDL/JNI TLS cleanup, not only the last Vulkan call */
        g_pw_thread = NULL;
    }
#endif
    pipe_drain();
}

static void pipelines_invalidate(void) {
    prewarm_stop();
    for (uint32_t i = 0; i < g_pipes_cap; i++)
        if (g_pipes[i].p) vkDestroyPipeline(g_dev, g_pipes[i].p, NULL);
    if (g_pipes) memset(g_pipes, 0, g_pipes_cap * sizeof *g_pipes);
    g_pipes_total = 0;
}

static uint64_t* g_pw_keys;  /* the helper's own copy of the recorded keys, then the shipped ones (under g_pw_lock) */
static uint8_t* g_pw_state;  /* per key: PW_WAITING, PW_TAKEN by the helper, or PW_ELSEWHERE (gx_pipe_async took it) */
static uint32_t g_pw_nkeys, g_pw_nrec;  /* all, and how many of them this device recorded itself */
enum { PW_WAITING, PW_TAKEN, PW_ELSEWHERE };

/* ---- the shipped list (PowerVR, #45): a Redmi A3 (GE8320) needs 1.4-2 s for each new pipeline, so its first race
 * was over before its 13 pipelines were made and most of the scene was missing. vk_pipe_list.h holds the states the
 * races and menus use (tools/make_pipe_list.py), and the helper builds them from the first start on, before a race
 * asks for them; what a race needs first jumps the queue (gx_pipe_async). Later starts take them from the pipeline
 * cache in a moment. SR_VK_SHIPLIST=0/1; SR_VK_PIPEDELAY=<ms> (test): each new pipeline takes that much longer. */
static int g_async_pipes;  /* SR_VK_ASYNC=0/1; default on PowerVR */
static int shipped_on(void) {
    const char* e = getenv("SR_VK_SHIPLIST");
    if (e ? !atoi(e) : !g_async_pipes) return 0;
    return g_spec_on && !(g_safe & (SAFE_SPEC | SAFE_PREWARM | SAFE_CACHE));  /* no cache: 3 minutes at every start */
}

static void pipe_test_delay(void) {
    const char* e = getenv("SR_VK_PIPEDELAY");
    if (e && atoi(e) > 0) platform_sleep_ns((uint64_t)atoi(e) * 1000000ull);
}

static void prewarm_add(uint64_t key) {
    for (uint32_t i = 0; i < g_pw_nkeys; i++)
        if (g_pw_keys[i] == key) return;
    g_pw_keys[g_pw_nkeys++] = key;
}

static void prewarm_list(void) {  /* no helper is running */
    uint32_t nship = shipped_on() ? (uint32_t)(sizeof k_ship_keys / sizeof *k_ship_keys) : 0;
    g_pw_keys = malloc((g_nkeys + 2 * nship + 1) * sizeof *g_pw_keys);
    g_pw_state = calloc(g_nkeys + 2 * nship + 1, 1);
    if (g_nkeys) memcpy(g_pw_keys, g_keys, g_nkeys * sizeof *g_pw_keys);
    g_pw_nkeys = g_pw_nrec = g_nkeys;
    for (uint32_t i = 0; i < nship; i++) {
        uint64_t key = k_ship_keys[i];
        int known = 0;  /* a list older than the shader table would build ubershaders nobody asks for */
        for (int j = 0; j < GX_SPEC_COUNT && !known; j++)
            known = (k_spec_keys[j] & 0xFFFFFFu) == ((key >> SPEC_SHIFT) & 0xFFFFFFu) && g_spec_sm[j];
        if (!known) continue;
        if (g_dual_src) key &= ~CONST_ALPHA_FLAG;
        prewarm_add(key);
        if (key & CONST_ALPHA_FLAG) prewarm_add(key | ALPHA_PASS_FLAG);
    }
}

/* the player's notices while a slow phone builds the shipped list */
static void prewarm_notice(uint32_t left, uint32_t cold, uint64_t cold_ns, int done) {
    static uint64_t next;
    static int shown;
    uint64_t now = platform_now_ns();
    char t[128];
    if (done) {
        if (shown) overlay_join_notice("The graphics are ready. Have a good race!");
        shown = 0;
        return;
    }
    if (cold < 3 || now < next) return;
    double sec = (double)left * (double)cold_ns / cold / 1e9;
    if (!shown && sec < 20) return;
    next = now + 30000000000ull;
    if (sec >= 90) snprintf(t, sizeof t, "Preparing the graphics (only once): about %.0f minutes left.\nUntil then, parts of a race can be missing.", sec / 60);
    else snprintf(t, sizeof t, "Preparing the graphics (only once): about %.0f seconds left.\nUntil then, parts of a race can be missing.", sec < 10 ? 10 : sec);
    overlay_join_notice(t);
    shown = 1;
}

static int prewarm_thread(void* arg) {
#ifdef __ANDROID__
    t_vk_thread = 1;
#endif
    (void)arg;
    rt_thread_lower_priority();
    uint64_t t0 = platform_now_ns(), cold_ns = 0;
    uint32_t n = 0, nship = 0, cold = 0, elsewhere = 0;
    for (uint32_t i = 0; i < g_pw_nkeys; i++) {
        if (g_pw_cancel) break;  /* finish the current driver call, never destroy its device underneath it */
#ifdef __SWITCH2__
        if (switch2_stopping()) break;
#endif
        uint64_t key = g_pw_keys[i];
        if ((key >> 63) && ((key >> 4) & 15) == TGT_SWAP && g_swap_fmt == VK_FORMAT_UNDEFINED) continue;
        mtx_lock(&g_pw_lock);
        int skip = g_pw_state[i] != PW_WAITING;
        if (!skip) g_pw_state[i] = PW_TAKEN;
        mtx_unlock(&g_pw_lock);
        if (skip) { elsewhere++; continue; }
        uint64_t t1 = platform_now_ns();
        VkPipeline p = pipe_make(key);
        if (i >= g_pw_nrec) {
            nship++;
            pipe_test_delay();
            uint64_t dt = platform_now_ns() - t1;
            if (dt >= 200000000ull) cold++, cold_ns += dt;
            prewarm_notice(g_pw_nkeys - i - 1, cold, cold_ns, 0);
        }
        mtx_lock(&g_pw_lock);
        if (g_pw_ndone == g_pw_cap) {
            g_pw_cap = g_pw_cap ? g_pw_cap * 2 : 64;
            g_pw_done = realloc(g_pw_done, g_pw_cap * sizeof *g_pw_done);
        }
        g_pw_done[g_pw_ndone] = (PipeEntry){key, p};
        __atomic_store_n(&g_pw_ndone, g_pw_ndone + 1, __ATOMIC_RELEASE);
        mtx_unlock(&g_pw_lock);
        n++;
    }
    rt_log("[vk] prewarm: %u of %u recorded pipelines built in %.0f ms", n - nship, g_pw_nrec, (platform_now_ns() - t0) / 1e6);
    if (g_pw_nkeys > g_pw_nrec)
        rt_log("[vk] prewarm: shipped list: %u of %u pipelines built (%u slow ones, %.0f ms), %u made for a draw first%s",
               nship, g_pw_nkeys - g_pw_nrec, cold, cold_ns / 1e6, elsewhere, g_pw_cancel ? "; stopped" : "");
    if (!g_pw_cancel) prewarm_notice(0, cold, cold_ns, 1);
    mtx_lock(&g_pw_lock);
    free(g_pw_keys);
    free(g_pw_state);
    g_pw_keys = NULL;
    g_pw_state = NULL;
    g_pw_nkeys = g_pw_nrec = 0;
    mtx_unlock(&g_pw_lock);
    g_pw_running = 0;
    return 0;
}

static void prewarm_launch(void) {
    g_pw_cancel = 0;
    g_pw_running = 1;
#if defined(__SWITCH2__) || defined(SR_PS5)
    rt_thread_start(prewarm_thread, NULL);  /* the platform's helper thread (off the game's core) */
#else
    g_pw_thread = SDL_CreateThreadWithStackSize(prewarm_thread, "vk-prewarm", 8u << 20, NULL);
    if (!g_pw_thread) rt_fatal("[vk] cannot create prewarm thread: %s", SDL_GetError());
#endif
}

static void prewarm_start(void) {
    FILE* f = fopen(PIPE_KEYS_FILE, "rb");
    uint32_t hd[2] = {0, 0};
    if (f && fread(hd, sizeof hd, 1, f) == 1 && hd[0] == PIPE_KEYS_MAGIC && hd[1] < (1u << 20)) {
        g_keys_cap = hd[1] + 256;
        g_keys = malloc(g_keys_cap * sizeof *g_keys);
        g_nkeys = (uint32_t)fread(g_keys, sizeof *g_keys, hd[1], f);
    }
    if (f) fclose(f);
    g_keys_saved = g_nkeys;
    if ((g_safe & SAFE_PREWARM) && g_nkeys) {
        rt_log("[vk] prewarm: off (safe mode), %u recorded pipelines are made when first drawn", g_nkeys);
        return;
    }
    g_tr_prewarmed = g_nkeys != 0;
    if (!g_nkeys) rt_log("[vk] prewarm: no recorded pipelines yet");
    if (!g_nkeys && !shipped_on()) return;
    prewarm_list();
    prewarm_launch();
}

/* the pipeline for a key: from the table, else made now (render thread) */
static VkPipeline pipe_get(uint64_t key) {
    VkPipeline p = pipe_find(key);
    if (p) return p;
    pipe_drain();
    if ((p = pipe_find(key))) return p;
    if (g_pipe_log) rt_log("[vk] new pipeline %u, key %016llX", g_pipes_total + 1, (unsigned long long)key);
    uint64_t t0 = platform_now_ns();
    p = pipe_make(key);
    g_fr_pipe_ns += platform_now_ns() - t0;
    g_fr_pipe_n++;
    pipe_put(key, p);
    key_note(key);
    return p;
}
static VkPipeline gx_pipe(uint64_t key) { return pipe_get(key); }

/* ---- pipelines built in the background (PowerVR, #45): a Redmi A3 (GE8320) needed 1-1.5 s per new pipeline,
 * 14 at the first race frame froze the game for 15 s. With g_async_pipes a game draw whose pipeline is not made yet
 * is skipped while a helper thread builds it (a missing object for a few frames instead of a frozen game); the key
 * is recorded at once, so the next start prewarms it. Quad pipelines (EFB passes, post effects) stay synchronous. */
static unsigned g_fr_skip, g_skip_sum;
#if !defined(__SWITCH2__) && !defined(SR_PS5)
static SDL_Thread* g_aw_thread;
static _Atomic int g_aw_running, g_aw_cancel;
static uint64_t* g_aq;  /* keys waiting for the helper (under g_pw_lock) */
static uint32_t g_aq_n, g_aq_cap;
static uint64_t* g_apend;  /* keys asked for and not yet handed back (render thread only) */
static uint32_t g_apend_n, g_apend_cap;

static int async_thread(void* arg) {
    (void)arg;
#ifdef __ANDROID__
    t_vk_thread = 1;  /* a driver crash here is caught by the fast-path self-test like the render thread's */
#endif
    rt_thread_lower_priority();
    for (;;) {
        mtx_lock(&g_pw_lock);
        if (!g_aq_n || g_aw_cancel) {
            g_aq_n = 0;
            g_aw_running = 0;
            mtx_unlock(&g_pw_lock);
            return 0;
        }
        uint64_t key = g_aq[0];
        memmove(g_aq, g_aq + 1, --g_aq_n * sizeof *g_aq);
        mtx_unlock(&g_pw_lock);
        uint64_t t0 = platform_now_ns();
        VkPipeline p = pipe_make(key);
        pipe_test_delay();
        uint64_t ms = (platform_now_ns() - t0) / 1000000;
        if (g_pipe_log || ms >= 200) rt_log("[vk] background pipeline %016llX built in %llu ms", (unsigned long long)key,
                                            (unsigned long long)ms);
        mtx_lock(&g_pw_lock);
        if (g_pw_ndone == g_pw_cap) {
            g_pw_cap = g_pw_cap ? g_pw_cap * 2 : 64;
            g_pw_done = realloc(g_pw_done, g_pw_cap * sizeof *g_pw_done);
        }
        g_pw_done[g_pw_ndone] = (PipeEntry){key, p};
        __atomic_store_n(&g_pw_ndone, g_pw_ndone + 1, __ATOMIC_RELEASE);
        mtx_unlock(&g_pw_lock);
    }
}

static void async_stop(void) {  /* from prewarm_stop: before teardown or a format change */
    g_aw_cancel = 1;
    if (g_aw_thread) {
        SDL_WaitThread(g_aw_thread, NULL);
        g_aw_thread = NULL;
    }
    g_aq_n = 0;
    g_apend_n = 0;  /* asked again by the next draw that needs them */
    g_aw_cancel = 0;
}

static VkPipeline gx_pipe_async(uint64_t key) {  /* render thread: the pipeline, or NULL while it is being built */
    VkPipeline p = pipe_find(key);
    if (p) return p;
    if (g_apend_n) {
        pipe_drain();
        if ((p = pipe_find(key))) {
            for (uint32_t i = 0; i < g_apend_n; i++)
                if (g_apend[i] == key) { g_apend[i] = g_apend[--g_apend_n]; break; }
            return p;
        }
        for (uint32_t i = 0; i < g_apend_n; i++)
            if (g_apend[i] == key) return VK_NULL_HANDLE;  /* already on its way */
    } else {
        pipe_drain();  /* the boot prewarm may have made it */
        if ((p = pipe_find(key))) return p;
    }
    if (g_apend_n == g_apend_cap) {
        g_apend_cap = g_apend_cap ? g_apend_cap * 2 : 64;
        g_apend = realloc(g_apend, g_apend_cap * sizeof *g_apend);
    }
    g_apend[g_apend_n++] = key;
    key_note(key);
    if (g_pipe_log) rt_log("[vk] new pipeline (background), key %016llX", (unsigned long long)key);
    mtx_lock(&g_pw_lock);
    for (uint32_t i = 0; i < g_pw_nkeys && g_pw_keys; i++)
        if (g_pw_keys[i] == key) {
            if (g_pw_state[i] == PW_TAKEN) {  /* the helper has it in hand: pipe_drain brings it */
                mtx_unlock(&g_pw_lock);
                return VK_NULL_HANDLE;
            }
            g_pw_state[i] = PW_ELSEWHERE;  /* wanted now: built here, ahead of the rest of the list */
            break;
        }
    if (g_aq_n == g_aq_cap) {
        g_aq_cap = g_aq_cap ? g_aq_cap * 2 : 64;
        g_aq = realloc(g_aq, g_aq_cap * sizeof *g_aq);
    }
    g_aq[g_aq_n++] = key;
    int start = !g_aw_running;
    if (start) g_aw_running = 1;
    mtx_unlock(&g_pw_lock);
    if (start) {
        if (g_aw_thread) SDL_WaitThread(g_aw_thread, NULL);  /* the last one has finished its queue */
        g_aw_thread = SDL_CreateThreadWithStackSize(async_thread, "vk-async", 8u << 20, NULL);
        if (!g_aw_thread) {  /* no thread: build it here, as without this mode */
            mtx_lock(&g_pw_lock);
            g_aq_n = 0;
            g_aw_running = 0;
            mtx_unlock(&g_pw_lock);
            g_apend_n--;
            return pipe_get(key);
        }
    }
    return VK_NULL_HANDLE;
}
#else
static void async_stop(void) {}
static VkPipeline gx_pipe_async(uint64_t key) { return pipe_get(key); }
#endif
static VkPipeline quad_pipe(int kind, int target, VkColorComponentFlags mask) {
    return pipe_get((1ull << 63) | (uint64_t)kind | (uint64_t)target << 4 | (uint64_t)mask << 8);
}

/* Saving the pipeline cache (Switch 2 log 2026-11-20: a 2.8 MB save on the render thread took 7.6 s while the SD card
 * was busy, and the whole file was rewritten on every launch because every pipeline made at start-up counts as new even
 * when the cache already had it). Now the data is compared with what is on the card (size + hash) and only a real
 * change is written, by a short-lived writer thread, to a temporary file renamed into place. A save at exit (force)
 * still writes on the calling thread so it finishes before the process ends. */
static size_t g_pcache_disk_len;
static uint64_t g_pcache_disk_hash;
static atomic_int g_pcache_writing;

static uint64_t pcache_hash(const void* d, size_t n) {
    const uint8_t* b = (const uint8_t*)d;
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

typedef struct { void* data; size_t n; uint64_t hash; } PcacheJob;

static int pcache_write(PcacheJob* j) {
    uint64_t t0 = platform_now_ns();
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", PIPE_CACHE_FILE);
    int ok = 0;
    FILE* f = fopen(tmp, "wb");
    if (f) {
        ok = fwrite(j->data, 1, j->n, f) == j->n;
        ok = fclose(f) == 0 && ok;
        if (ok) {
            remove(PIPE_CACHE_FILE);
            ok = rename(tmp, PIPE_CACHE_FILE) == 0;
        }
    }
    if (ok) {
        g_pcache_disk_len = j->n;
        g_pcache_disk_hash = j->hash;
    }
    rt_log("[vk] pipeline cache %s: %zu KB in %.0f ms", ok ? "written" : "write FAILED", j->n >> 10,
           (double)(platform_now_ns() - t0) / 1e6);
    free(j->data);
    free(j);
    return ok;
}

static int pcache_writer(void* arg) {
    rt_thread_pin(2);  /* off the game's core */
    pcache_write((PcacheJob*)arg);
    atomic_store(&g_pcache_writing, 0);
    return 0;
}

static void pcache_save(int force) {
    uint64_t now = platform_now_ns();
    if (!force && now - g_pcache_saved_ns < 10000000000ull) return;
    keys_save();
    if (g_safe & SAFE_CACHE) return;  /* safe mode: no pipeline cache file (#42) */
    if (!g_pipes_new) return;
    if (!force && atomic_load(&g_pcache_writing)) return;  /* the last write is still going: try again later */
    size_t n = 0;
    if (vkGetPipelineCacheData(g_dev, g_pcache, &n, NULL) != VK_SUCCESS || !n) return;
    void* d = malloc(n);
    if (!d) return;
    if (vkGetPipelineCacheData(g_dev, g_pcache, &n, d) != VK_SUCCESS) {
        free(d);
        return;
    }
    uint64_t h = pcache_hash(d, n);
    unsigned fresh = g_pipes_new;
    g_pipes_new = 0;
    g_pcache_saved_ns = now;
    if (n == g_pcache_disk_len && h == g_pcache_disk_hash) {
        rt_log("[vk] pipeline cache unchanged (%u pipelines, %zu KB): not rewritten", g_pipes_total, n >> 10);
        free(d);
        return;
    }
    rt_log("[vk] pipeline cache saving: %u pipelines, %zu KB (%u made since the last save)", g_pipes_total, n >> 10, fresh);
    PcacheJob* j = malloc(sizeof *j);
    if (!j) {
        free(d);
        return;
    }
    j->data = d;
    j->n = n;
    j->hash = h;
    if (force) {
        pcache_write(j);
        return;
    }
    thrd_t t;
    atomic_store(&g_pcache_writing, 1);
    if (thrd_create(&t, pcache_writer, j) == thrd_success) {
        thrd_detach(t);
    } else {
        atomic_store(&g_pcache_writing, 0);
        pcache_write(j);
    }
}

/* ---------------------------------------------------------------- setup */
static void swap_destroy(void) {
    if (!g_swap) return;
    vkDeviceWaitIdle(g_dev);
    for (uint32_t i = 0; i < g_nimg; i++) {
        legacy_forget_view(g_sview[i]);
        vkDestroyImageView(g_dev, g_sview[i], NULL);
        vkDestroySemaphore(g_dev, g_sdone[i], NULL);
    }
    vkDestroySwapchainKHR(g_dev, g_swap, NULL);
    g_swap = VK_NULL_HANDLE;
    g_nimg = 0;
}

static int swap_create(void) {
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_pd, g_surf, &caps) != VK_SUCCESS) return 0;
    uint32_t nf = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_pd, g_surf, &nf, NULL);
    VkSurfaceFormatKHR fmts[32];
    if (nf > 32) nf = 32;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_pd, g_surf, &nf, fmts);
    VkSurfaceFormatKHR fmt = fmts[0];
    for (uint32_t i = 0; i < nf; i++)
        if (fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM || fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM) {
            fmt = fmts[i];
            break;
        }
    if (g_swap_fmt != VK_FORMAT_UNDEFINED && fmt.format != g_swap_fmt) {
        rt_log("[vk] the screen's format changed (%d -> %d): invalidating pipelines", g_swap_fmt, fmt.format);
        pipelines_invalidate();
    }
    g_swap_fmt = fmt.format;
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == UINT32_MAX || !ext.width) {
        int w, h;
        drawable_size(&w, &h);
        ext.width = (uint32_t)w;
        ext.height = (uint32_t)h;
    }
    if (!ext.width || !ext.height) return 0;
    /* identity: the system rotates the picture to the panel (pre-rotation is a later optimisation) */
    VkSurfaceTransformFlagBitsKHR tf = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                                           ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    /* SR_VK_PRETRANSFORM=1: draw already rotated to the panel, so the compositor need not rotate the picture */
    const char* pt = getenv("SR_VK_PRETRANSFORM");
    VkExtent2D iext = ext;
    g_rot[0] = 1; g_rot[1] = 0; g_rot[2] = 0; g_rot[3] = 1;
    if (pt && atoi(pt) && (caps.supportedTransforms & caps.currentTransform)) {
        tf = caps.currentTransform;
        if (tf == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR || tf == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) {
            iext.width = ext.height;
            iext.height = ext.width;
        }
        /* (x, y) -> (r0 x + r2 y, r1 x + r3 y): 90 = (-y, x), 180 = (-x, -y), 270 = (y, -x) */
        if (tf == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR) { g_rot[0] = 0; g_rot[1] = 1; g_rot[2] = -1; g_rot[3] = 0; }
        if (tf == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR) { g_rot[0] = -1; g_rot[3] = -1; }
        if (tf == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) { g_rot[0] = 0; g_rot[1] = -1; g_rot[2] = 1; g_rot[3] = 0; }
    }
    VkCompositeAlphaFlagBitsKHR ca = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                                         ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    uint32_t n = caps.minImageCount + 1;
    if (caps.maxImageCount && n > caps.maxImageCount) n = caps.maxImageCount;
    if (n > 8) n = 8;
    const char* si_env = getenv("SR_VK_SWAPIMAGES");  /* test: swapchain length */
    if (si_env && atoi(si_env) >= (int)caps.minImageCount && atoi(si_env) <= 8) n = (uint32_t)atoi(si_env);
    g_swap_can_read = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;
#ifdef __SWITCH2__
    /* Preserve default VSync. Other PC render presets remove the software
     * presentation lock where the surface supports it; never assume a refresh
     * rate or request an unsupported mode. MAILBOX still displays at refresh.
     * FIFO fallback can back-pressure rendering even with Unlimited selected. */
    uint32_t nmodes = 0;
    VKC(vkGetPhysicalDeviceSurfacePresentModesKHR(g_pd, g_surf, &nmodes, NULL));
    VkPresentModeKHR* modes = malloc(nmodes * sizeof *modes);
    if (!modes && nmodes) rt_fatal("[vk2] present modes allocation failed");
    VKC(vkGetPhysicalDeviceSurfacePresentModesKHR(g_pd, g_surf, &nmodes, modes));
    u16 interval_n = 0, interval_d = 0;
    Result interval_rc = nwindowGetPresentInterval(nwindowGetDefault(), &interval_n, &interval_d);
    int target = g_settings.framerate == FR_30 ? 0 : g_settings.pc_fps;
    present_mode = native_present_mode(modes, nmodes, target,
                                     R_SUCCEEDED(interval_rc) ? interval_n : 0, interval_d);
    rt_log("[vk2-rate] effective presentation interval=%u/%u s rc=%08X", interval_n, interval_d, interval_rc);
    for (uint32_t i = 0; i < nmodes; i++) rt_log("[vk2-rate] supported presentation mode=%d", (int)modes[i]);
    free(modes);
    g_present_mode = present_mode;
    rt_log("[vk2-rate] presentation=%s; render limit=%d; display refresh remains system-controlled",
           present_mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE (tearing possible)" :
           present_mode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX (refresh-limited display)" :
           "FIFO (VSync, acquire may limit render rate)", g_settings.pc_fps);
#endif
    VkSwapchainCreateInfoKHR ci = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, NULL, 0, g_surf, n, fmt.format, fmt.colorSpace, iext, 1,
                                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (g_swap_can_read ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0),
                                   VK_SHARING_MODE_EXCLUSIVE, 0, NULL, tf, ca, present_mode, VK_TRUE, VK_NULL_HANDLE};
    if (vkCreateSwapchainKHR(g_dev, &ci, NULL, &g_swap) != VK_SUCCESS) return 0;
    g_ext = ext;
    g_img_ext = iext;
    g_nimg = 8;
    vkGetSwapchainImagesKHR(g_dev, g_swap, &g_nimg, g_simg);
    for (uint32_t i = 0; i < g_nimg; i++) {
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, g_simg[i], VK_IMAGE_VIEW_TYPE_2D, fmt.format,
                                    {0, 0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        VKC(vkCreateImageView(g_dev, &vi, NULL, &g_sview[i]));
        VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VKC(vkCreateSemaphore(g_dev, &si, NULL, &g_sdone[i]));
        g_slayout[i] = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    rt_log("[vk] screen %ux%u (images %ux%u), format %d, %u images, transform %X (current %X)", ext.width, ext.height, iext.width, iext.height, fmt.format, g_nimg, tf,
           caps.currentTransform);
    g_swap_bad = 0;
    return 1;
}

/* the surface is gone (background) or out of date: make it again */
static int swap_recreate(void) {
    swap_destroy();
    if (!swap_create()) {
        if (g_surf) vkDestroySurfaceKHR(g_inst, g_surf, NULL);
        g_surf = VK_NULL_HANDLE;
#ifdef __ANDROID__
        /* no window (the app is being closed, or is in the background): SDL would read a null window
         * (crash at app exit, S23 2026-11-08); skip the frame */
        SDL_SysWMinfo wm;
        SDL_VERSION(&wm.version);
        if (!SDL_GetWindowWMInfo(g_win, &wm) || !wm.info.android.window) return 0;
#endif
        if (!surface_create()) {
            g_surf = VK_NULL_HANDLE;
            return 0;
        }
        return swap_create();
    }
    return 1;
}

static void device_setup(void);
/* Vulkan 1.1 supplies multiview/maintenance2, but not renderpass2/depth-stencil-resolve.
 * Advertising the extension (or 1.3) alone is insufficient: query its feature too. */
static int dynamic_supported(uint32_t api, int extension, int resolve, int renderpass2, int feature) {
    return feature && (api >= VK_API_VERSION_1_3 ||
                       (extension && (api >= VK_API_VERSION_1_2 || (resolve && renderpass2))));
}
#ifdef __APPLE__
/* MoltenVK (iOS): a "portability" implementation; the spec requires enabling VK_KHR_portability_subset
 * when the device lists it */
static int g_portability;
#endif

static void vk_setup(void) {
#ifdef __SWITCH2__
    unsigned n = 2;
    const char* ie[16] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_NN_VI_SURFACE_EXTENSION_NAME};
    switch2_checkpoint("BEGIN_VULKAN_INSTANCE");
#elif defined(SR_PS5)
    unsigned n = 2;
    const char* ie[16] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME};
#else
    unsigned n = 0;
    SDL_Vulkan_GetInstanceExtensions(g_win, &n, NULL);
    const char* ie[16];
    if (n > 16) n = 16;
    SDL_Vulkan_GetInstanceExtensions(g_win, &n, ie);
#endif
    uint32_t iv = VK_API_VERSION_1_1;
    vkEnumerateInstanceVersion(&iv);
    if (iv < VK_API_VERSION_1_1) rt_fatal("[vk] Vulkan 1.1 or newer is required");
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "sonicriders", 1, "sonicriders", 1,
                             iv >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : iv};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, n, ie};
    VKC(vkCreateInstance(&ici, NULL, &g_inst));
    uint32_t npd = 1;
    VkResult er = vkEnumeratePhysicalDevices(g_inst, &npd, &g_pd);
    if ((er != VK_SUCCESS && er != VK_INCOMPLETE) || !npd) rt_fatal("[vk] no GPU");
    vkGetPhysicalDeviceProperties(g_pd, &g_props);
    uint32_t api = g_props.apiVersion < app.apiVersion ? g_props.apiVersion : app.apiVersion;
    if (api < VK_API_VERSION_1_1) rt_fatal("[vk] this GPU requires Vulkan 1.1 or newer");
    vkGetPhysicalDeviceMemoryProperties(g_pd, &g_mem);
    VkPhysicalDeviceMaintenance3Properties m3 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES};
    VkPhysicalDeviceProperties2 props2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &m3};
    vkGetPhysicalDeviceProperties2(g_pd, &props2);
    g_max_alloc = m3.maxMemoryAllocationSize;
    if (g_props.limits.maxUniformBufferRange < sizeof(GxUniforms) ||
        g_props.limits.maxUniformBufferRange < XF_IMAGE_BYTES ||
        g_props.limits.maxPushConstantsSize < 80 || g_props.limits.maxVertexInputAttributes < 10 ||
        g_props.limits.maxVertexInputBindingStride < sizeof(GxVertex) ||
        g_props.limits.maxPerStageDescriptorSamplers < 8 || g_props.limits.maxPerStageDescriptorSampledImages < 8 ||
        g_props.limits.maxDescriptorSetUniformBuffersDynamic < 2)
        rt_fatal("[vk] GPU limits cannot support the GX shader bindings");
    VkPhysicalDeviceFeatures f;
    vkGetPhysicalDeviceFeatures(g_pd, &f);
    g_dual_src = f.dualSrcBlend;
    if (getenv("SR_VK_NODUALSRC")) g_dual_src = 0;  /* validate optional-feature shader variants */
    uint32_t nde = 0;
    vkEnumerateDeviceExtensionProperties(g_pd, NULL, &nde, NULL);
    VkExtensionProperties* de = calloc(nde ? nde : 1, sizeof *de);
    vkEnumerateDeviceExtensionProperties(g_pd, NULL, &nde, de);
    int has_dr = 0, has_resolve = 0, has_rp2 = 0;
    for (uint32_t i = 0; i < nde; i++) {
        if (!strcmp(de[i].extensionName, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME)) g_push_desc = 1;
        if (!strcmp(de[i].extensionName, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME)) has_dr = 1;
        if (!strcmp(de[i].extensionName, VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME)) has_resolve = 1;
        if (!strcmp(de[i].extensionName, VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME)) has_rp2 = 1;
#ifdef __APPLE__
        if (!strcmp(de[i].extensionName, "VK_KHR_portability_subset")) g_portability = 1;
#endif
    }
    free(de);
    g_core13 = api >= VK_API_VERSION_1_3;
    VkPhysicalDeviceDynamicRenderingFeaturesKHR drf = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
    if (g_core13 || has_dr) {
        VkPhysicalDeviceFeatures2 features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &drf};
        vkGetPhysicalDeviceFeatures2(g_pd, &features);
    }
    const char* force = getenv("SR_VK_FORCE_LEGACY");
    int forced = force && atoi(force) == 1;
    /* #42: a Mali-G57 (Vulkan 1.3.303) crashed in its driver at race start on the dynamic path; the
     * Mali-G57 of #32 raced fine on legacy render passes. ARM GPUs take legacy unless SR_VK_FORCE_LEGACY=0. */
    int mali = g_props.vendorID == 0x13B5 && !(force && atoi(force) == 0);
    g_dynamic = !forced && !mali && dynamic_supported(api, has_dr, has_resolve, has_rp2, drf.dynamicRendering);
    if (mali) rt_log("[vk] ARM Mali GPU: legacy render passes (SR_VK_FORCE_LEGACY=0 tries dynamic rendering)");
    g_dr_deps = api < VK_API_VERSION_1_2;
    rt_log("[vk] rendering path: %s%s (dynamic feature %u, extension %d, 1.1 dependencies %d/%d)",
           g_dynamic ? "dynamic" : "legacy render passes", forced ? " (SR_VK_FORCE_LEGACY=1)" : "",
           drf.dynamicRendering, has_dr, has_resolve, has_rp2);
    if (getenv("SR_VK_NOPUSH")) g_push_desc = 0;
    {
        safe_setup();
#ifdef __ANDROID__
        {   /* weak phone chips start with the light picture choices (#56, #57, #66): the small Malis, every
             * PowerVR, Adreno 5xx and 610-613 */
            const char* n = g_props.deviceName;
            const char* m = strstr(n, "Mali-");
            const char* ad = strstr(n, "Adreno");
            int num = 0;
            if (ad) for (const char* q = ad; *q && !num; q++) if (*q >= '0' && *q <= '9') num = atoi(q);
            int weak = (m && (m[5] == 'T' || (m[5] == 'G' && (m[6] == '3' || m[6] == '5')))) || g_props.vendorID == 0x1010 ||
                       (ad && ((num >= 500 && num < 600) || (num >= 610 && num <= 613)));
            const char* pa = getenv("SR_PERF_AUTO");
            if (weak || (pa && atoi(pa) == 1)) settings_weak_gpu(n);
        }
#endif
        g_pipe_log = g_tr_try || getenv("SR_VK_PIPELOG") != NULL;  /* a path on trial: the log shows the last pipeline */
        {
            const char* pt = getenv("SR_PICTEST");
            g_ptest = pt ? atoi(pt) : PICTEST_UI && g_settings.pic_test ? g_settings.pic_test : PT_NORMAL;
            if (g_ptest < PT_NORMAL || g_ptest > PT_COUNT) g_ptest = PT_NORMAL;
#if PICTEST_UI
            {   /* a test whose last start did not last 900 pictures closed the game: go on to the next one by itself */
                FILE* pf = fopen(PTEST_FILE, "r");
                int was = 0;
                if (pf) { if (fscanf(pf, "%d", &was) != 1) was = 0; fclose(pf); }
                if (!pt && was == g_ptest && was != PT_NORMAL) {
                    g_ptest = g_ptest < PT_COUNT ? g_ptest + 1 : PT_NORMAL;
                    g_settings.pic_test = g_ptest;
                    settings_save();
                    rt_log("[pictest] test %d closed the game at its start: going on with %d", was, g_ptest);
                }
                pf = fopen(PTEST_FILE, "w");
                if (pf) { fprintf(pf, "%d\n", g_ptest); fclose(pf); }
            }
#endif
            if (PICTEST_UI || pt) rt_log("[pictest] picture test %d of %d on %s", g_ptest, PT_COUNT, g_props.deviceName);
            const char* ad = g_props.vendorID == 0x5143 ? strstr(g_props.deviceName, "Adreno") : NULL;
            int num = 0;
            if (ad) for (const char* q = ad; *q && !num; q++) if (*q >= '0' && *q <= '9') num = atoi(q);
            const int a61x = num >= 610 && num <= 619;
            if (a61x) { void settings_gpu_light_tracks(void); settings_gpu_light_tracks(); }  /* 30 pictures a second in a race alone */
            g_plain_efb = a61x;
            g_shine = 0;
            if (a61x && g_ptest != PT_PUSH) g_push_desc = 0;  /* textures through descriptor sets: see bind_textures */
            if (g_ptest == PT_NOSPEC || g_ptest == PT_NOALPHA) g_safe |= SAFE_SPEC;
            if (getenv("SR_VK_PLAIN")) g_plain_efb = atoi(getenv("SR_VK_PLAIN")) != 0;
            if (getenv("SR_VK_SHINE")) g_shine = atoi(getenv("SR_VK_SHINE"));
            if (g_plain_efb || g_shine) rt_log("[vk] %s: picture not kept compressed %s, shiny layers way %d", g_props.deviceName, g_plain_efb ? "yes" : "no", g_shine);
        }
        if (g_safe & SAFE_DUALSRC) g_dual_src = 0;
        if (g_safe & SAFE_PUSH) g_push_desc = 0;
        if (getenv("SR_VK_NOMERGE")) g_merge = 0;
        if (getenv("SR_VK_NOSETCACHE")) g_setc_on = 0;
        g_redyn = g_props.vendorID == 0x13B5;
        if (getenv("SR_VK_REDYN")) g_redyn = atoi(getenv("SR_VK_REDYN")) != 0;
        int pvr = g_props.vendorID == 0x1010;
        const char* fa = getenv("SR_VK_FULLAREA");
        const char* qc = getenv("SR_VK_QUADCLEAR");
        g_full_area = fa ? atoi(fa) != 0 : pvr;
        g_quad_clear = qc ? atoi(qc) != 0 : pvr;
        const char* as = getenv("SR_VK_ASYNC");
#if !defined(__SWITCH2__) && !defined(SR_PS5)
        g_async_pipes = as ? atoi(as) != 0 : pvr;
#else
        (void)as;
#endif
        if (g_async_pipes) rt_log("[vk] new pipelines are built in the background; a draw waiting for one is left out");
        rt_log("[vk] vendor %04X device %04X: EFB passes over %s, colour clears %s", g_props.vendorID, g_props.deviceID,
               g_full_area ? "the whole image" : "the used area", g_quad_clear ? "drawn as quads" : "by vkCmdClearAttachments");
    }
    g_one_pipe = getenv("SR_VK_ONEPIPE") != NULL;
    if (getenv("SR_VK_DRAWS")) {
        sscanf(getenv("SR_VK_DRAWS"), "%u-%u", &g_draw_lo, &g_draw_hi);
        rt_log("[vk] SR_VK_DRAWS: only draws %u-%u of each frame", g_draw_lo, g_draw_hi);
    }
    if (!surface_create()) {
#if defined(__SWITCH2__) || defined(SR_PS5)
        rt_fatal("[vk] cannot create native presentation surface");
#else
        rt_fatal("[vk] surface: %s", SDL_GetError());
#endif
    }
    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_pd, &nq, NULL);
    VkQueueFamilyProperties qf[16];
    if (nq > 16) nq = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(g_pd, &nq, qf);
    g_qfi = UINT32_MAX;
    for (uint32_t i = 0; i < nq && g_qfi == UINT32_MAX; i++) {
        VkBool32 pres = 0;
        vkGetPhysicalDeviceSurfaceSupportKHR(g_pd, i, g_surf, &pres);
        if ((qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && pres) g_qfi = i;
    }
    if (g_qfi == UINT32_MAX) rt_fatal("[vk] no graphics queue that can present");
    mtx_init(&g_pw_lock, mtx_plain);
    mtx_init(&g_pass_lock, mtx_plain);
    device_setup();
    prewarm_start();
}

/* everything that belongs to the VkDevice: made at start-up and again after a device loss (device_recover) */
static void device_setup(void) {
#ifdef __SWITCH2__
    switch2_checkpoint("BEGIN_VULKAN_DEVICE_SETUP");
#endif
    int core13 = g_core13;
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, g_qfi, 1, &prio};
    const char* dext[7];
    uint32_t ndx = 0;
    dext[ndx++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
#ifdef __APPLE__
    if (g_portability) dext[ndx++] = "VK_KHR_portability_subset";
#endif
    if (g_push_desc) dext[ndx++] = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;
    if (g_dynamic && !core13) {
        dext[ndx++] = VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME;
        if (g_dr_deps) {
            dext[ndx++] = VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME;
            dext[ndx++] = VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME;
        }
    }
    VkPhysicalDeviceDynamicRenderingFeaturesKHR drf = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE};
    VkPhysicalDeviceFeatures want = {0};
    want.dualSrcBlend = g_dual_src;
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, g_dynamic ? &drf : NULL, 0, 1, &qci, 0, NULL, ndx, dext, &want};
    VKC(vkCreateDevice(g_pd, &dci, NULL, &g_dev));
#ifdef __SWITCH2__
    switch2_checkpoint("VULKAN_DEVICE_CREATED; allocating frame resources and shader modules");
#endif
    vkGetDeviceQueue(g_dev, g_qfi, 0, &g_q);
    p_begin_rendering = g_dynamic ? (PFN_vkCmdBeginRenderingKHR)vkGetDeviceProcAddr(g_dev, core13 ? "vkCmdBeginRendering" : "vkCmdBeginRenderingKHR") : NULL;
    p_end_rendering = g_dynamic ? (PFN_vkCmdEndRenderingKHR)vkGetDeviceProcAddr(g_dev, core13 ? "vkCmdEndRendering" : "vkCmdEndRenderingKHR") : NULL;
    if (g_push_desc) p_push_desc = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(g_dev, "vkCmdPushDescriptorSetKHR");
    if (g_dynamic && (!p_begin_rendering || !p_end_rendering)) rt_fatal("[vk] dynamic rendering entry points missing");
    if (g_push_desc && !p_push_desc) g_push_desc = 0;
    rt_log("[vk] %s, Vulkan %u.%u.%u, driver %08X; dual-source blending %s, push descriptors %s", g_props.deviceName,
           VK_VERSION_MAJOR(g_props.apiVersion), VK_VERSION_MINOR(g_props.apiVersion), VK_VERSION_PATCH(g_props.apiVersion),
           g_props.driverVersion, g_dual_src ? "yes" : "no (separate alpha pass)", g_push_desc ? "yes" : "no (descriptor pool)");
    { char gpu[300]; snprintf(gpu, sizeof gpu, "%s, Vulkan driver %08X", g_props.deviceName, g_props.driverVersion); drop_report_set_gpu(gpu); }

    static const VkFormat depths[3] = {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D32_SFLOAT};
    efb_size_pick();
    for (int i = 0; i < 3 && g_depth_fmt == VK_FORMAT_UNDEFINED; i++) {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(g_pd, depths[i], &fp);
        VkImageFormatProperties ip;
        if ((fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) &&
            vkGetPhysicalDeviceImageFormatProperties(g_pd, depths[i], VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &ip) == VK_SUCCESS &&
            ip.maxExtent.width >= EFB_W && ip.maxExtent.height >= EFB_H) g_depth_fmt = depths[i];
    }
    if (g_depth_fmt == VK_FORMAT_UNDEFINED) rt_fatal("[vk] no supported depth attachment/clear format");
    VkFormatProperties rgba;
    vkGetPhysicalDeviceFormatProperties(g_pd, VK_FORMAT_R8G8B8A8_UNORM, &rgba);
    VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
        VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    if ((rgba.optimalTilingFeatures & needed) != needed) rt_fatal("[vk] RGBA8 lacks required render/sample/blit support");

    /* shaders */
    g_sm_vs = shader(k_gx_vert_spv, sizeof k_gx_vert_spv);
    g_sm_fs = g_dual_src ? shader(k_gx_frag_spv, sizeof k_gx_frag_spv) : shader(k_gx_frag_single_spv, sizeof k_gx_frag_single_spv);
    g_sm_fs_ind = g_dual_src ? shader(k_gx_frag_ind_spv, sizeof k_gx_frag_ind_spv) : shader(k_gx_frag_ind_single_spv, sizeof k_gx_frag_ind_single_spv);
    if (!g_dual_src) {
        g_sm_fs_alpha = shader(k_gx_frag_alpha_spv, sizeof k_gx_frag_alpha_spv);
        g_sm_fs_ind_alpha = shader(k_gx_frag_ind_alpha_spv, sizeof k_gx_frag_ind_alpha_spv);
    }
    g_sm_qvs = shader(k_vk_quad_vert_spv, sizeof k_vk_quad_vert_spv);
    g_sm_tex = shader(k_vk_tex_frag_spv, sizeof k_vk_tex_frag_spv);
    g_sm_fill = shader(k_vk_fill_frag_spv, sizeof k_vk_fill_frag_spv);
    g_sm_touch = shader(k_vk_touch_frag_spv, sizeof k_vk_touch_frag_spv);
    g_sm_bright = shader(k_vk_bright_frag_spv, sizeof k_vk_bright_frag_spv);
    g_sm_blur = shader(k_vk_blur_frag_spv, sizeof k_vk_blur_frag_spv);
    g_sm_grade = shader(k_vk_grade_frag_spv, sizeof k_vk_grade_frag_spv);
    g_sm_easu = shader(k_vk_easu_frag_spv, sizeof k_vk_easu_frag_spv);
    g_sm_rcas = shader(k_vk_rcas_frag_spv, sizeof k_vk_rcas_frag_spv);
    g_sm_sky = shader(k_vk_sky_frag_spv, sizeof k_vk_sky_frag_spv);
    if ((getenv("SR_NOSPEC") && atoi(getenv("SR_NOSPEC"))) || (g_safe & SAFE_SPEC)) g_spec_on = 0;
    for (int i = 0; i < GX_SPEC_COUNT; i++) {
        int dup = 0;  /* two keys with the same low 24 bits: the second is left out */
        for (int j = 0; j < i; j++) dup |= (k_spec_keys[j] & 0xFFFFFFu) == (k_spec_keys[i] & 0xFFFFFFu);
        if (!dup) g_spec_sm[i] = g_dual_src ? shader(k_spec_spv + k_spec_off[i], (size_t)k_spec_words[i] * 4)
            : shader(k_spec_single_spv + k_spec_single_off[i], (size_t)k_spec_single_words[i] * 4);
        if (!dup && !g_dual_src) g_spec_alpha_sm[i] =
            shader(k_spec_alpha_spv + k_spec_alpha_off[i], (size_t)k_spec_alpha_words[i] * 4);
    }
    rt_log("[vk] %d specialized fragment shaders%s", GX_SPEC_COUNT, g_spec_on ? "" : (g_safe & SAFE_SPEC) ? " (off: safe mode)" : " (off: SR_NOSPEC)");

    /* descriptor layouts */
    VkDescriptorSetLayoutBinding ub[2] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL}};
    VkDescriptorSetLayoutCreateInfo uli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, ub};
    VKC(vkCreateDescriptorSetLayout(g_dev, &uli, NULL, &g_dsl_ubo));
    VkDescriptorSetLayoutBinding tb[8];
    for (int i = 0; i < 8; i++)
        tb[i] = (VkDescriptorSetLayoutBinding){(uint32_t)i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    VkDescriptorSetLayoutCreateFlags pf = g_push_desc ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR : 0;
    VkDescriptorSetLayoutCreateInfo tli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, pf, 8, tb};
    VKC(vkCreateDescriptorSetLayout(g_dev, &tli, NULL, &g_dsl_tex));
    VkDescriptorSetLayoutCreateInfo oli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, pf, 1, tb};
    VKC(vkCreateDescriptorSetLayout(g_dev, &oli, NULL, &g_dsl_one));
    VkDescriptorSetLayout gl[2] = {g_dsl_ubo, g_dsl_tex};
    VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 2, gl, 0, NULL};
    VKC(vkCreatePipelineLayout(g_dev, &pli, NULL, &g_pl_gx));
    VkPushConstantRange pcr = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128};  /* 80; the sky quad 128 */
    VkPipelineLayoutCreateInfo qli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &g_dsl_one, 1, &pcr};
    VKC(vkCreatePipelineLayout(g_dev, &qli, NULL, &g_pl_quad));

    /* pipeline cache from the last run */
    {
        void* data = NULL;
        size_t len = 0;
        FILE* fc = (g_safe & SAFE_CACHE) ? NULL : fopen(PIPE_CACHE_FILE, "rb");
        if (fc) {
            fseek(fc, 0, SEEK_END);
            len = (size_t)ftell(fc);
            fseek(fc, 0, SEEK_SET);
            data = malloc(len ? len : 1);
            if (fread(data, 1, len, fc) != len) len = 0;
            fclose(fc);
            /* only a file this chip and driver wrote (the header Vulkan defines): another one is dropped unread */
            uint32_t hd[4] = {0, 0, 0, 0};
            if (len >= 32) memcpy(hd, data, sizeof hd);
            if (len && (len < 32 || hd[0] != 32 || hd[1] != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || hd[2] != g_props.vendorID ||
                        hd[3] != g_props.deviceID || memcmp((const uint8_t*)data + 16, g_props.pipelineCacheUUID, VK_UUID_SIZE))) {
                rt_log("[vk] the saved pipeline cache is from another driver or damaged: not used");
                len = 0;
            }
            g_tr_cache_loaded = len != 0;
        }
        VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, NULL, 0, len, data};
        if (vkCreatePipelineCache(g_dev, &ci, NULL, &g_pcache) != VK_SUCCESS) {
            ci.initialDataSize = 0;
            ci.pInitialData = NULL;
            VKC(vkCreatePipelineCache(g_dev, &ci, NULL, &g_pcache));
            len = 0;
        }
        rt_log("[vk] pipeline cache: %zu KB from the last run", len >> 10);
        if (len) {  /* what is on the card: a save of the same data is skipped (pcache_save) */
            g_pcache_disk_len = len;
            g_pcache_disk_hash = pcache_hash(data, len);
        }
        free(data);
        g_pcache_saved_ns = platform_now_ns();
    }

    /* samplers: wrap S x wrap T x mag x min (as render_deko.c), and two for the screen quads */
    static const VkSamplerAddressMode wrap[3] = {VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                                 VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT};
    for (int ws = 0; ws < 3; ws++)
        for (int wt = 0; wt < 3; wt++)
            for (int mag = 0; mag < 2; mag++)
                for (int mn = 0; mn < 2; mn++) {
                    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
                    si.magFilter = mag ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
                    si.minFilter = mn ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
                    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
                    si.addressModeU = wrap[ws];
                    si.addressModeV = wrap[wt];
                    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    si.maxLod = 0.25f;
                    VKC(vkCreateSampler(g_dev, &si, NULL, &g_samp[ws * 12 + wt * 4 + mag * 2 + mn]));
                }
    g_samp_lin = g_samp[0 * 12 + 0 * 4 + 1 * 2 + 1];
    g_samp_near = g_samp[0];

    /* frame slots: host-visible memory (unified on phones) */
    for (int i = 0; i < 2; i++) {
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, SLOT_SIZE,
                                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                 VK_SHARING_MODE_EXCLUSIVE};
        VKC(vkCreateBuffer(g_dev, &bi, NULL, &g_sbuf[i]));
        VkMemoryRequirements mr;
        vkGetBufferMemoryRequirements(g_dev, g_sbuf[i], &mr);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size,
                                   mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        VKC(vkAllocateMemory(g_dev, &ai, NULL, &g_smem[i]));
        VKC(vkBindBufferMemory(g_dev, g_sbuf[i], g_smem[i], 0));
        VKC(vkMapMemory(g_dev, g_smem[i], 0, SLOT_SIZE, 0, (void**)&g_smap[i]));
        VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VKC(vkCreateFence(g_dev, &fi, NULL, &g_fence[i]));
        VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VKC(vkCreateSemaphore(g_dev, &si, NULL, &g_acq[i]));
    }
    VkCommandPoolCreateInfo cpi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, g_qfi};
    VKC(vkCreateCommandPool(g_dev, &cpi, NULL, &g_cpool));
    VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, g_cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 2};
    VKC(vkAllocateCommandBuffers(g_dev, &cai, g_cb));

    /* descriptor sets: the uniform set per slot; without push descriptors, a pool per slot for textures */
    VkDescriptorPoolSize dps = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 4};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 2, 1, &dps};
    VKC(vkCreateDescriptorPool(g_dev, &dpi, NULL, &g_dpool_static));
    VkDescriptorSetLayout two[2] = {g_dsl_ubo, g_dsl_ubo};
    VkDescriptorSetAllocateInfo dai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, g_dpool_static, 2, two};
    VKC(vkAllocateDescriptorSets(g_dev, &dai, g_ubo_set));
    for (int i = 0; i < 2; i++) {
        VkDescriptorBufferInfo b0 = {g_sbuf[i], 0, (sizeof(GxUniforms) + 15) & ~15u};
        VkDescriptorBufferInfo b1 = {g_sbuf[i], 0, XF_IMAGE_BYTES};
        VkWriteDescriptorSet w[2] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, g_ubo_set[i], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, NULL, &b0, NULL},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, g_ubo_set[i], 1, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, NULL, &b1, NULL}};
        vkUpdateDescriptorSets(g_dev, 2, w, 0, NULL);
        if (!g_push_desc) {
            VkDescriptorPoolSize ts = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8 * 16384};
            VkDescriptorPoolCreateInfo tpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 16384, 1, &ts};
            VKC(vkCreateDescriptorPool(g_dev, &tpi, NULL, &g_dpool_frame[i]));
        }
    }

    /* the image pool, then the EFB, its depth, the overlay image and the white dummy texture */
    {
        VkImg probe;
        VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {64, 64, 1}, 1, 1,
                                VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL,
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED};
        VKC(vkCreateImage(g_dev, &ci, NULL, &probe.img));
        VkMemoryRequirements mr;
        vkGetImageMemoryRequirements(g_dev, probe.img, &mr);
        vkDestroyImage(g_dev, probe.img, NULL);
        g_pool_type = mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        VkDeviceSize pool_size = IMAGE_POOL;
        if (pool_size > g_max_alloc) pool_size = g_max_alloc;
        VkDeviceSize heap_size = g_mem.memoryHeaps[g_mem.memoryTypes[g_pool_type].heapIndex].size;
        if (pool_size > heap_size) pool_size = heap_size;
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, pool_size, g_pool_type};
        VkResult allocated;
        while ((allocated = vkAllocateMemory(g_dev, &ai, NULL, &g_pool_mem)) != VK_SUCCESS && ai.allocationSize > (32u << 20)) {
            if (allocated != VK_ERROR_OUT_OF_DEVICE_MEMORY && allocated != VK_ERROR_OUT_OF_HOST_MEMORY) break;
            ai.allocationSize /= 2;
        }
        if (allocated != VK_SUCCESS) rt_fatal("[vk] image pool allocation failed: %d", allocated);
        rt_log("[vk] image pool %llu MiB (allocation limit %llu MiB); dedicated spill allocations enabled",
               (unsigned long long)(ai.allocationSize >> 20), (unsigned long long)(g_max_alloc >> 20));
        while (g_free_list) {  /* after a device loss: the old pool's free list */
            Block* b = g_free_list;
            g_free_list = b->next;
            free(b);
        }
        g_free_list = malloc(sizeof *g_free_list);
        g_free_list->off = 0; g_free_list->size = (uint32_t)ai.allocationSize; g_free_list->next = NULL;
    }
    g_img_plain = g_plain_efb;
    image_make(&g_efb, EFB_W, EFB_H, VK_FORMAT_R8G8B8A8_UNORM,
               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    g_img_plain = 0;
    image_make(&g_depth, EFB_W, EFB_H, g_depth_fmt,
               VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    image_make(&g_ov, OVERLAY_W, OVERLAY_H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    image_make(&g_dummy, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
#if !defined(__SWITCH2__) && !defined(SR_PS5)
    image_make(&g_icons, TOUCH_ATLAS_W, TOUCH_ATLAS_H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
#endif

    /* first commands: the dummy white, a transparent overlay, the EFB black with depth at the far plane */
    g_cmd = g_cb[0];
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VKC(vkBeginCommandBuffer(g_cmd, &bi));
    memset(g_smap[0], 0xFF, 4);
    to_layout(&g_dummy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy r = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {1, 1, 1}};
    vkCmdCopyBufferToImage(g_cmd, g_sbuf[0], g_dummy.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    to_layout(&g_dummy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    /* the touch controls' pictures, once */
#if !defined(__SWITCH2__) && !defined(SR_PS5)
    _Static_assert(sizeof k_touch_atlas <= SLOT_STAGE && TOUCH_ATLAS_W <= 4096 && TOUCH_ATLAS_H <= 4096,
                   "touch icon atlas: 4096 is the most every Vulkan device allows (PowerVR GE8320)");
    memcpy(g_smap[0] + OFF_STAGE, k_touch_atlas, sizeof k_touch_atlas);
    to_layout(&g_icons, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy ir = {OFF_STAGE, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {TOUCH_ATLAS_W, TOUCH_ATLAS_H, 1}};
    vkCmdCopyBufferToImage(g_cmd, g_sbuf[0], g_icons.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ir);
    to_layout(&g_icons, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
#endif
    VkImageSubresourceRange cr = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    to_layout(&g_ov, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue clear0 = {{0, 0, 0, 0}};
    vkCmdClearColorImage(g_cmd, g_ov.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear0, 1, &cr);
    to_layout(&g_ov, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to_layout(&g_efb, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue black = {{0, 0, 0, 1}};
    vkCmdClearColorImage(g_cmd, g_efb.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &cr);
    to_layout(&g_efb, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    to_layout(&g_depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearDepthStencilValue far = {1.0f, 0};
    VkImageSubresourceRange dr = {VK_IMAGE_ASPECT_DEPTH_BIT | (g_depth_fmt == VK_FORMAT_D32_SFLOAT ? 0 : VK_IMAGE_ASPECT_STENCIL_BIT), 0, 1, 0, 1};
    vkCmdClearDepthStencilImage(g_cmd, g_depth.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &dr);
    to_layout(&g_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    VKC(vkEndCommandBuffer(g_cmd));
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &g_cmd, 0, NULL};
    VKC(vkQueueSubmit(g_q, 1, &si, VK_NULL_HANDLE));
    VKC(vkQueueWaitIdle(g_q));
    if (!swap_create()) rt_log("[vk] no screen yet");
    if (g_props.limits.timestampComputeAndGraphics) {
        VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_TIMESTAMP, 4, 0};
        if (vkCreateQueryPool(g_dev, &qi, NULL, &g_qpool) != VK_SUCCESS) g_qpool = VK_NULL_HANDLE;
    }
    rt_log("[vk] ready: EFB %dx%d, depth format %d", EFB_W, EFB_H, g_depth_fmt);
}

/* ---------------------------------------------------------------- recording state */
static int g_in_efb;       /* inside rendering into the EFB */
static VkPipeline g_bound;  /* the pipeline bound in this rendering */
static uint64_t g_cur_key;
static VkViewport g_cur_vp;
static VkRect2D g_cur_sc;
static int g_dyn_valid;
static VkImageView g_cur_tex[8];
static VkSampler g_cur_samp[8];
static int g_tex_valid;
static int g_swap_idx = -1;  /* the screen image acquired this frame */

static void efb_begin(void) {
    if (g_in_efb) return;
    to_layout(&g_efb, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    to_layout(&g_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    VkRenderingAttachmentInfoKHR ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR, NULL, g_efb.view,
                                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE,
                                       VK_IMAGE_LAYOUT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, {{{0}}}};
    VkRenderingAttachmentInfoKHR da = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR, NULL, g_depth.view,
                                       VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE,
                                       VK_IMAGE_LAYOUT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, {{{0}}}};
    /* only the part the internal resolution uses: a tiled GPU loads and stores the whole render area each
     * time rendering starts again (after every EFB copy) */
    uint32_t aw = XSC(EFB_WIDTH), ah = SC(EFB_HEIGHT);
    if (g_full_area) aw = EFB_W, ah = EFB_H;  /* PowerVR default; SR_VK_FULLAREA=0/1 */
    VkRenderingInfoKHR ri = {VK_STRUCTURE_TYPE_RENDERING_INFO_KHR, NULL, 0, {{0, 0}, {aw < EFB_W ? aw : EFB_W, ah < EFB_H ? ah : EFB_H}},
                             1, 0, 1, &ca, &da, NULL};
    VK_STEP("begin EFB rendering (pass count)", g_passes);
    if (g_dynamic) p_begin_rendering(g_cmd, &ri);
    else {
        VkRenderPass pass = legacy_pass(VK_FORMAT_R8G8B8A8_UNORM, g_depth_fmt, 0);
        VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, pass,
            legacy_framebuffer(pass, g_efb.view, g_depth.view, EFB_W, EFB_H), ri.renderArea, 0, NULL};
        vkCmdBeginRenderPass(g_cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    }
    g_passes++;
    g_in_efb = 1;
    g_bound = VK_NULL_HANDLE;
    g_dyn_valid = 0;
}

static void efb_end(void) {
    if (!g_in_efb) return;
    rendering_end();
    g_in_efb = 0;
}

/* rendering into a colour image of its own (a copy texture, the screen) */
static void target_begin(VkImageView v, uint32_t w, uint32_t h, int clear) {
    VkRenderingAttachmentInfoKHR ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR, NULL, v, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                       VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED,
                                       clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                                       {{{0, 0, 0, 1}}}};
    VkRenderingInfoKHR ri = {VK_STRUCTURE_TYPE_RENDERING_INFO_KHR, NULL, 0, {{0, 0}, {w, h}}, 1, 0, 1, &ca, NULL, NULL};
    if (g_dynamic) p_begin_rendering(g_cmd, &ri);
    else {
        VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
        for (uint32_t i = 0; i < g_nimg; i++)
            if (g_sview[i] == v) { format = g_swap_fmt; break; }
        VkRenderPass pass = legacy_pass(format, VK_FORMAT_UNDEFINED, clear);
        VkClearValue black = {{{0, 0, 0, 1}}};
        VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, pass,
            legacy_framebuffer(pass, v, VK_NULL_HANDLE, w, h), ri.renderArea, clear ? 1u : 0u, clear ? &black : NULL};
        vkCmdBeginRenderPass(g_cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    }
}

/* one screen-space quad (vk_quad.vert); rect in pixels of a w x h target */
static const float* g_quad_extra;  /* 12 more push constants for the next quad (the sky's ax, ay, az), else NULL */
static void quad(int kind, int target, VkColorComponentFlags mask, VkImageView tex, VkSampler samp, float w, float h,
                 const float px[4], const float uv[4], const float color[4], const float shape[4]) {
    VkPipeline qp = quad_pipe(kind, target, mask);
    VK_STEP("quad: vkCmdBindPipeline (kind << 8 | target)", (unsigned)kind << 8 | (unsigned)target);
    vkCmdBindPipeline(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, qp);
    g_bound = VK_NULL_HANDLE;
    int rot = target == TGT_SWAP;  /* the screen: pre-rotated images are g_img_ext */
    float vw = rot ? (float)g_img_ext.width : w, vh = rot ? (float)g_img_ext.height : h;
    VkViewport vp = {0, 0, vw, vh, 0, 1};
    VkRect2D sc = {{0, 0}, {(uint32_t)vw, (uint32_t)vh}};
    vkCmdSetViewport(g_cmd, 0, 1, &vp);
    vkCmdSetScissor(g_cmd, 0, 1, &sc);
    g_dyn_valid = 0;
    VkImageView v = tex ? tex : g_dummy.view;
    VkDescriptorImageInfo ii = {samp ? samp : g_samp_near, v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VK_STEP("quad: texture descriptor (kind)", kind);
    if (g_push_desc) {
        VkWriteDescriptorSet wd = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, VK_NULL_HANDLE, 0, 0, 1,
                                   VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii, NULL, NULL};
        p_push_desc(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_quad, 0, 1, &wd);
    } else {
        VkDescriptorSet s;
        VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, g_dpool_frame[g_slot], 1, &g_dsl_one};
        if (vkAllocateDescriptorSets(g_dev, &ai, &s) != VK_SUCCESS) return;
        VkWriteDescriptorSet wd = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, s, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii, NULL, NULL};
        vkUpdateDescriptorSets(g_dev, 1, &wd, 0, NULL);
        vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_quad, 0, 1, &s, 0, NULL);
    }
    float pc[32] = {px[0] / w * 2 - 1, px[1] / h * 2 - 1, px[2] / w * 2 - 1, px[3] / h * 2 - 1};
    static const float uv01[4] = {0, 0, 1, 1}, white[4] = {1, 1, 1, 1}, zero[4] = {0, 0, 0, 0};
    memcpy(pc + 4, uv ? uv : uv01, 16);
    memcpy(pc + 8, color ? color : white, 16);
    memcpy(pc + 12, shape ? shape : zero, 16);
    static const float ident[4] = {1, 0, 0, 1};
    memcpy(pc + 16, rot ? g_rot : ident, 16);
    if (g_quad_extra) memcpy(pc + 20, g_quad_extra, 48);  /* the sky quad's camera basis */
    vkCmdPushConstants(g_cmd, g_pl_quad, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, g_quad_extra ? 128 : 80, pc);
    VK_STEP("quad: vkCmdPushConstants + vkCmdDraw (kind)", kind);
    vkCmdDraw(g_cmd, 4, 1, 0, 0);
    VK_STEP("after quad draw", kind);
}

/* ---------------------------------------------------------------- per-draw state */
static float f32(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

/* the specialized shader's pipeline-key bits for a state (0: the ubershader) */
static uint64_t spec_bits(const GxUniforms* u) {
    if (!g_spec_on || !GX_SPEC_COUNT) return 0;
    GxFragKey k;
    gx_frag_key(u->bp, &k);
    int lo = 0, hi = GX_SPEC_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (k_spec_keys[mid] == k.hash) {
            if (!g_spec_sm[mid]) break;
            g_spec_hits++;
            return SPEC_FLAG | (k.hash & 0xFFFFFFull) << SPEC_SHIFT;
        }
        if (k_spec_keys[mid] < k.hash) lo = mid + 1; else hi = mid - 1;
    }
    g_spec_misses++;
    gx_frag_key_record(&k, "shader_keys.txt");
    return 0;
}

static uint64_t state_key(const GxUniforms* u, int prim) {
    uint32_t cm = u->bp[0x41];
    int efb_alpha = (u->bp[0x43] & 7) == 1;  /* RGBA6_Z24: destination alpha exists */
    VkBlendFactor da = efb_alpha ? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_ONE;
    VkBlendFactor ida = efb_alpha ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : VK_BLEND_FACTOR_ZERO;
    const VkBlendFactor sf[8] = {VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
                                 VK_BLEND_FACTOR_SRC1_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA, da, ida};
    const VkBlendFactor df[8] = {VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
                                 VK_BLEND_FACTOR_SRC1_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA, da, ida};
    int const_alpha = (u->bp[0x42] >> 8) & 1;
    uint64_t ind = ((u->bp[0x00] >> 16) & 7) != 0;
    uint64_t blend = cm & 1, revsub = 0, s, d, sa, dA;
    if ((cm >> 11) & 1) {
        revsub = 1;
        s = d = sa = dA = VK_BLEND_FACTOR_ONE;
    } else {
        s = sf[(cm >> 8) & 7];
        d = df[(cm >> 5) & 7];
        sa = const_alpha ? VK_BLEND_FACTOR_ONE : s;
        dA = const_alpha ? VK_BLEND_FACTOR_ZERO : d;
    }
    uint64_t mask = ((cm >> 3) & 1 ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT) : 0) |
                    ((cm >> 4) & 1 ? VK_COLOR_COMPONENT_A_BIT : 0);
    uint64_t alpha_pass = !g_dual_src && const_alpha && (mask & VK_COLOR_COMPONENT_A_BIT) ? CONST_ALPHA_FLAG : 0;
    static const VkCompareOp zf[8] = {VK_COMPARE_OP_NEVER, VK_COMPARE_OP_LESS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_LESS_OR_EQUAL,
                                      VK_COMPARE_OP_GREATER, VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS};
    uint32_t z = u->bp[0x40];
    uint64_t zt = z & 1, zw = (z >> 4) & 1, zc = zf[(z >> 1) & 7];
    uint32_t cull = (u->bp[0x00] >> 14) & 3;
    uint64_t cv = cull == 0 ? VK_CULL_MODE_NONE : cull == 1 ? VK_CULL_MODE_BACK_BIT : cull == 2 ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_FRONT_AND_BACK;
    uint64_t topo = prim == GXP_TRIANGLES ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST : prim == GXP_LINES ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                                                                                    : VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    static int force = -1;  /* SR_VK_FORCE=cull,depth,dtest,dwrite,dalways,blend (test): fixed fields */
    if (force < 0) {
        const char* e = getenv("SR_VK_FORCE");
        force = !e ? 0 : (strstr(e, "cull") ? 1 : 0) | (strstr(e, "depth") ? 2 : 0) | (strstr(e, "blend") ? 4 : 0) |
                         (strstr(e, "dtest") ? 8 : 0) | (strstr(e, "dwrite") ? 16 : 0) | (strstr(e, "dalways") ? 32 : 0);
        if (force) rt_log("[vk] SR_VK_FORCE=%s: those pipeline fields fixed", e);
    }
    if (force & 1) cv = VK_CULL_MODE_NONE;
    if (force & 2) zt = 1, zw = 1, zc = VK_COMPARE_OP_LESS_OR_EQUAL;
    if (force & 8) zt = 1;
    if (force & 16) zw = 1;
    if ((force & 32) && !zt) zt = 1, zc = VK_COMPARE_OP_ALWAYS;  /* test off = test on, always passing */
    if (zt && zc == VK_COMPARE_OP_NEVER) zw = 0;  /* nothing passes, so nothing is written; Mali drivers crash on write + NEVER */
    if (force & 4) blend = 1, revsub = 0, s = sa = VK_BLEND_FACTOR_SRC_ALPHA, d = dA = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, mask = 15;
    return ind | blend << 1 | revsub << 2 | s << 3 | d << 8 | sa << 13 | dA << 18 | mask << 23 | zt << 27 | zw << 28 | zc << 29 |
           cv << 32 | topo << 34 | alpha_pass;
}

static void apply_dynamic(const GxUniforms* u) {
    float xs = f32(u->xfr[0x1A]), ys = f32(u->xfr[0x1B]), xo = f32(u->xfr[0x1D]), yo = f32(u->xfr[0x1E]);
    int sox = (int)(u->bp[0x59] & 0x3FF) * 2, soy = (int)((u->bp[0x59] >> 10) & 0x3FF) * 2;
    float ax = xs < 0 ? -xs : xs, ay = ys < 0 ? -ys : ys;
    VkViewport vp = {(xo - ax - (float)sox) * g_k * g_s, (yo - ay - (float)soy) * g_s, 2 * ax * g_k * g_s, 2 * ay * g_s, 0.0f, 1.0f};
    if (vp.width < 1) vp.width = 1;
    if (vp.height < 1) vp.height = 1;
    int x0 = (int)((u->bp[0x20] >> 12) & 0x7FF) - sox, y0 = (int)(u->bp[0x20] & 0x7FF) - soy;
    int x1 = (int)((u->bp[0x21] >> 12) & 0x7FF) - sox + 1, y1 = (int)(u->bp[0x21] & 0x7FF) - soy + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    VkRect2D sc = {{(int32_t)XSC(x0), (int32_t)SC(y0)}, {x1 > x0 ? XSC(x1) - XSC(x0) : 0, SC(y1 > y0 ? y1 - y0 : 0)}};
    if (sc.offset.x > EFB_W) sc.offset.x = EFB_W;
    if (sc.offset.y > EFB_H) sc.offset.y = EFB_H;
    static int tiny = -1;  /* SR_VK_TINYSCISSOR=1 (GPU cost test): one pixel per draw, so only vertex and per-draw work remain */
    if (tiny < 0) tiny = getenv("SR_VK_TINYSCISSOR") != NULL;
    if (tiny) sc.extent.width = sc.extent.width ? 1 : 0, sc.extent.height = sc.extent.height ? 1 : 0;
    if (!g_dyn_valid || memcmp(&vp, &g_cur_vp, sizeof vp)) {
        vkCmdSetViewport(g_cmd, 0, 1, &vp);
        g_cnt[2]++;
        g_cur_vp = vp;
    }
    if (!g_dyn_valid || memcmp(&sc, &g_cur_sc, sizeof sc)) {
        vkCmdSetScissor(g_cmd, 0, 1, &sc);
        g_cnt[3]++;
        g_cur_sc = sc;
    }
    g_dyn_valid = 1;
}

/* Without push descriptors (most Mali phones): one descriptor set per texture combination of the frame, found
 * again by its views and samplers, instead of a new set for every change. Emptied with the frame's pool and
 * whenever an image view is destroyed. SR_VK_NOSETCACHE=1 turns it off (comparison runs). */
#define SETC_N 2048
typedef struct { VkImageView v[8]; VkSampler s[8]; VkDescriptorSet set; } SetC;
static SetC g_setc[SETC_N];
static uint32_t g_setc_used;
static void setc_clear(void) {
    if (g_setc_used) memset(g_setc, 0, sizeof g_setc);
    g_setc_used = 0;
}

static void bind_textures(const GxCmd* c, const GxUniforms* u) {
    VkImageView v[8];
    VkSampler s[8];
    for (int m = 0; m < 8; m++) {
        VkImg* t = c->tex[m] >= 0 && c->tex[m] < g_tex_cap ? &g_tex[c->tex[m]] : NULL;
        v[m] = t && t->live && t->layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? t->view : g_dummy.view;
        if (g_shine == 4 && m == 1 && (u->xfr[0x51] & 0x100)) v[m] = g_dummy.view;  /* picture test 4 */
        uint32_t mode0 = u->bp[(m >= 4 ? 0xA0 : 0x80) + (m & 3)];
        uint32_t ws = mode0 & 3, wt = (mode0 >> 2) & 3;
        if (ws > 2) ws = 1;
        if (wt > 2) wt = 1;
        s[m] = g_samp[ws * 12 + wt * 4 + ((mode0 >> 4) & 1) * 2 + (((mode0 >> 5) & 7) >= 4 ? 1 : 0)];
    }
    if (g_tex_valid && !memcmp(v, g_cur_tex, sizeof v) && !memcmp(s, g_cur_samp, sizeof s)) return;
    memcpy(g_cur_tex, v, sizeof v);
    memcpy(g_cur_samp, s, sizeof s);
    g_tex_valid = 1;
    g_cnt[1]++;
    /* one write per texture: a single write of 8 that runs on into the next bindings is allowed too, but a phone whose
     * driver stops after the first binding reads nothing from textures 1-7, and what multiplies its alpha with texture 1
     * (rings, most boards, turbulence) is not drawn at all: Adreno 610-619, 2026-12-28 */
    VkDescriptorImageInfo ii[8];
    VkWriteDescriptorSet wd[8];
    for (int m = 0; m < 8; m++) {
        ii[m] = (VkDescriptorImageInfo){s[m], v[m], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        wd[m] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, VK_NULL_HANDLE, (uint32_t)m, 0, 1,
                                       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[m], NULL, NULL};
    }
    VK_STEP("draw: texture descriptors (texture 0 id)", (unsigned)c->tex[0]);
    if (g_push_desc) {
        p_push_desc(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_gx, 1, 8, wd);
    } else {
        VkDescriptorSet set;
        SetC* e = NULL;
        if (g_setc_on) {
            uint64_t h = 1469598103934665603ull;
            for (int m = 0; m < 8; m++) {
                h = (h ^ (uint64_t)(uintptr_t)v[m]) * 1099511628211ull;
                h = (h ^ (uint64_t)(uintptr_t)s[m]) * 1099511628211ull;
            }
            uint32_t at = (uint32_t)(h ^ h >> 32) & (SETC_N - 1);
            for (int probe = 0; probe < 8; probe++, at = (at + 1) & (SETC_N - 1)) {
                SetC* x = &g_setc[at];
                if (x->set == VK_NULL_HANDLE) {
                    if (g_setc_used < SETC_N / 2) e = x;
                    break;
                }
                if (!memcmp(x->v, v, sizeof v) && !memcmp(x->s, s, sizeof s)) {
                    g_fr_set_hit++;
                    vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_gx, 1, 1, &x->set, 0, NULL);
                    return;
                }
            }
        }
        g_fr_set_new++;
        VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, g_dpool_frame[g_slot], 1, &g_dsl_tex};
        if (vkAllocateDescriptorSets(g_dev, &ai, &set) != VK_SUCCESS) {
            g_tex_valid = 0;
            return;
        }
        if (e) {
            memcpy(e->v, v, sizeof v);
            memcpy(e->s, s, sizeof s);
            e->set = set;
            g_setc_used++;
        }
        for (int m = 0; m < 8; m++) wd[m].dstSet = set;
        vkUpdateDescriptorSets(g_dev, 8, wd, 0, NULL);
        vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_gx, 1, 1, &set, 0, NULL);
    }
}

/* ---------------------------------------------------------------- presentation */
/* ARM Mali (two Mali-G57 MC2 phones, driver 08001000, 2027-01-01): the driver crashed inside
 * vkAcquireNextImageKHR on the third picture, which is the first time a frame slot's acquire semaphore is used
 * again. There the semaphore is made new before each later use; the slot's fence has been waited for by then,
 * so nothing still refers to the old one. SR_VK_FRESH_ACQ=1 / 0 forces it on / off on any GPU. */
static uint8_t g_acq_used[2];
static int g_acq_fresh = -1;
static void acquire_semaphore_renew(void) {
    if (g_acq_fresh < 0) {
        const char* e = getenv("SR_VK_FRESH_ACQ");
        g_acq_fresh = e ? atoi(e) != 0 : g_props.vendorID == 0x13B5;
        if (g_acq_fresh) rt_log("[vk] a new acquire semaphore for every picture (%s)", e ? "SR_VK_FRESH_ACQ" : "ARM Mali");
    }
    if (!g_acq_fresh || !g_acq_used[g_slot]) return;
    VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore fresh;
    if (vkCreateSemaphore(g_dev, &si, NULL, &fresh) != VK_SUCCESS) return;  /* keep the old one */
    vkDestroySemaphore(g_dev, g_acq[g_slot], NULL);
    g_acq[g_slot] = fresh;
    g_acq_used[g_slot] = 0;
}

static int acquire(void) {
    if (g_swap_idx >= 0) return 1;
    if (g_swap_bad || !g_swap) {
        if (!swap_recreate()) return 0;
    }
    acquire_semaphore_renew();
    uint32_t idx;
    uint64_t t0 = platform_now_ns();
    VK_STEP("vkAcquireNextImageKHR (frame slot)", g_slot);
    VkResult r = vkAcquireNextImageKHR(g_dev, g_swap, 1000000000ull, g_acq[g_slot], VK_NULL_HANDLE, &idx);
    g_fr_acq_ns += platform_now_ns() - t0;
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_ERROR_SURFACE_LOST_KHR) {
        if (!swap_recreate()) return 0;
        r = vkAcquireNextImageKHR(g_dev, g_swap, 1000000000ull, g_acq[g_slot], VK_NULL_HANDLE, &idx);
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        if (r == VK_ERROR_DEVICE_LOST) vk_ok(r, "vkAcquireNextImageKHR");
        g_swap_bad = 1;
        return 0;
    }
    g_swap_idx = (int)idx;
    g_acq_used[g_slot] = 1;
    return 1;
}

/* the 16:9 (or 4:3) picture area centred on the screen */
static void picture_rect(float aspect, float out[4]) {
    float W = (float)g_ext.width, H = (float)g_ext.height, dw = W, dh = H;
    if (W > H * aspect) dw = H * aspect;
    else dh = W / aspect;
    out[0] = (W - dw) / 2;
    out[1] = (H - dh) / 2;
    out[2] = out[0] + dw;
    out[3] = out[1] + dh;
}

/* ---------------------------------------------------------------- picture options: bloom, colour, FSR 1
 * As render_gl.c's post_process / fsr_present (docs/notes/picture-options-port.md). Bloom and grading run on
 * the EFB right after the last 3D draw before each picture (XFB copy), so the HUD and menus stay as the game
 * drew them; the EFB alpha is kept (RGB write mask). FSR 1 replaces the present's linear stretch (the HUD is
 * part of the picture, so it is scaled and sharpened too). Images: made on first use, own memory. */
#define BL_W(l) ((uint32_t)(EFB_WIDTH * WIDE_K_MAX + 0.5f) / (4u << (l)) + 1)
#define BL_H(l) ((uint32_t)EFB_HEIGHT / (4u << (l)) + 1)
#define RGB_MASK (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT)
static VkImg g_scene, g_bl[4], g_fsr;  /* g_bl: two ping-pong images per level (1/4 and 1/8 of 640 x k by 528) */
static int g_post_logged, g_fsr_logged;
static void img_destroy(VkImg* t);

static int grade_wanted(void) {
    return g_settings.grade_bright != 0 || g_settings.grade_contrast != 100 || g_settings.grade_sat != 100 ||
           g_settings.grade_warm != 0;
}
static int post_wanted(void) { return g_settings.bloom > 0 || grade_wanted(); }

/* an image of at least w x h (made again, bigger, when the screen grows: rare, so the GPU is simply waited for) */
static void post_image(VkImg* t, uint32_t w, uint32_t h, VkImageUsageFlags usage) {
    if (t->live && t->w >= w && t->h >= h) return;
    if (t->live) {
        vkDeviceWaitIdle(g_dev);
        if (t->w > w) w = t->w;
        if (t->h > h) h = t->h;
        img_destroy(t);
    }
    image_make(t, w, h, VK_FORMAT_R8G8B8A8_UNORM, usage, 0);
}

static void post_teardown(void) {
    img_destroy(&g_scene);
    img_destroy(&g_fsr);
    for (int i = 0; i < 4; i++) img_destroy(&g_bl[i]);
}

/* one blur pass, src's top-left sw x sh into dst's dw x dh; dir in source texels (0: a linear copy) */
static void blur_pass(VkImg* s, float sw, float sh, VkImg* d, float dw, float dh, float dirx, float diry) {
    to_layout(s, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to_layout(d, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    target_begin(d->view, (uint32_t)dw, (uint32_t)dh, 0);
    float px[4] = {0, 0, dw, dh}, uv[4] = {0, 0, sw / s->w, sh / s->h};
    float col[4] = {dirx / s->w, diry / s->h, 1, 0}, shape[4] = {0, 0, (sw - 0.5f) / s->w, (sh - 0.5f) / s->h};
    quad(Q_BLUR, TGT_TEX, 15, s->view, g_samp_lin, dw, dh, px, uv, col, shape);
    rendering_end();
}

/* ---------------------------------------------------------------- the optional sky panorama (phones)
 * As render_gl.c's day sky (Metal City, Splash Canyon, SEGA Carnival with Picture > Custom sky): the 4K HDR panorama
 * from Graphics/Skies in the app's folder (the .ipa / setup ship it), decoded on a helper thread at half size
 * (2048 x 1024, RGBA16F: 16 MB), uploaded at the start of a frame, drawn after the last 3D draw before bloom over
 * the far pixels only (Q_SKY: depth test). The night galaxy (Night Chase) is not ported yet. */
float* sky_read(const char* path, int* width, int* height);  /* texpack.c */
static VkImg g_sky;
static uint16_t* g_sky_px;            /* decoded half floats waiting for the upload */
static _Atomic int g_sky_state;      /* 0 not tried, 1 decoding, 2 ready to upload, 3 uploaded, -1 no file */
#define SKY_W 2048
#define SKY_H 1024
static uint16_t sky_half(float f) {
    uint32_t x; memcpy(&x, &f, 4);
    uint32_t sign = (x >> 16) & 0x8000u;
    int e = (int)((x >> 23) & 0xFF) - 127 + 15;
    uint32_t m = x & 0x7FFFFFu;
    if (e <= 0) return (uint16_t)sign;
    if (e >= 31) return (uint16_t)(sign | 0x7BFFu);
    return (uint16_t)(sign | (uint32_t)e << 10 | (m + 0x1000u) >> 13);
}
static int sky_decode(void* arg) {
    (void)arg;
    int w, h;
#if defined(__SWITCH2__) || defined(SR_PS5)  /* no SDL / image reader there: no custom sky */
    float* px = NULL; w = h = 0;
#else
    /* a full path: SDL reads a relative one from the app package on Android (and the bundle on iOS) */
    char path[1100], cwd[1024];
    snprintf(path, sizeof path, "%s/Graphics/Skies/sunflowers_puresky_4k.hdr", getcwd(cwd, sizeof cwd) ? cwd : ".");
    float* px = sky_read(path, &w, &h);
#endif
    if (!px) { rt_log("[sky] no Graphics/Skies/sunflowers_puresky_4k.hdr (4096 x 2048 HDR): no custom sky"); g_sky_state = -1; return 0; }
    double sum = 0;  /* meter the sky above the horizon, as render_gl.c sky_load (day: 0.68) */
    unsigned n = 0;
    for (int y = h / 10; y < h * 48 / 100; y += 8)
        for (int x = 0; x < w; x += 8) {
            const float* c = px + 3 * (y * w + x);
            sum += log(fmax(1e-12, 0.21 * c[0] + 0.72 * c[1] + 0.07 * c[2]));
            n++;
        }
    float scale = (float)(0.68 / exp(sum / n));
    uint16_t* out = malloc((size_t)SKY_W * SKY_H * 8);
    if (out) {
        for (int y = 0; y < SKY_H; y++)
            for (int x = 0; x < SKY_W; x++)
                for (int k = 0; k < 3; k++) {  /* 2 x 2 average */
                    const float* a = px + 3 * ((2 * y) * w + 2 * x) + k;
                    float v = (a[0] + a[3] + a[3 * w] + a[3 * w + 3]) * 0.25f * scale;
                    out[(y * SKY_W + x) * 4 + k] = sky_half(fminf(32.0f, fmaxf(0.0f, v)));
                }
        for (int i = 0; i < SKY_W * SKY_H; i++) out[i * 4 + 3] = 0x3C00;  /* 1.0 */
    }
    free(px);
    g_sky_px = out;
    g_sky_state = out ? 2 : -1;
    if (out) rt_log("[sky] day panorama decoded %dx%d -> %dx%d, scale %.4g", w, h, SKY_W, SKY_H, scale);
    return 0;
}
static int sky_wanted(const GxFrame* f) {
#if defined(__SWITCH2__) || defined(SR_PS5)  /* no sky panorama there (texpack.c reads them with SDL) */
    (void)f;
    return 0;
#else
    int st = f->stage;
    return f->in_race && f->sky_view && g_settings.pc_sky > 0 && g_settings.pc_day_clouds && (st == 1 || st == 2 || st == 8);
#endif
}
/* frame start, outside rendering: start the decode once, upload when it is ready */
static void sky_frame(const GxFrame* f) {
    if (!sky_wanted(f)) return;
    if (g_sky_state == 0) {
        g_sky_state = 1;
        thrd_t t;
        if (thrd_create(&t, sky_decode, NULL) == thrd_success) thrd_detach(t);
        else g_sky_state = -1;
    }
    if (g_sky_state == 2 && g_stage_off == 0 && (size_t)SKY_W * SKY_H * 8 <= SLOT_STAGE) {
        image_make(&g_sky, SKY_W, SKY_H, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
        uint32_t bytes = SKY_W * SKY_H * 8;
        memcpy(g_smap[g_slot] + OFF_STAGE, g_sky_px, bytes);
        to_layout(&g_sky, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy r = {OFF_STAGE, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {SKY_W, SKY_H, 1}};
        vkCmdCopyBufferToImage(g_cmd, g_sbuf[g_slot], g_sky.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        to_layout(&g_sky, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        g_stage_off = (bytes + 255) & ~255u;
        free(g_sky_px);
        g_sky_px = NULL;
        g_sky_state = 3;
        rt_log("[sky] day panorama uploaded");
    }
}
/* after the last 3D draw (EFB pass open): the panorama over the far pixels; u = that draw's state */
static void sky_draw(const GxFrame* f, const GxUniforms* u) {
    if (g_sky_state != 3 || !u || !sky_wanted(f)) return;
    float x = f32(u->xfr[0x20]), ox = f32(u->xfr[0x21]), y = f32(u->xfr[0x22]), oy = f32(u->xfr[0x23]);
    {   /* render_gl.c post_projection: the field-of-view setting and a wider room camera */
        float ac = f32(u->xfr[0x7C]), fs = f32(u->xfr[0x7D]), py = fabsf(y);
        float scale = fs > 0 && fs != 1 && py > 0 ? 1.0f / (tanf(fs * atanf(1.0f / py)) * py) : 1.0f;
        float sx = scale * (ac > 1 ? ac : 1);
        x *= sx; ox *= sx; y *= scale; oy *= scale;
    }
    if (x == 0.0f || y == 0.0f) return;
    float shape[4] = {(f32(u->xfr[0x1A]) < 0 ? -1.0f : 1.0f) / x, ox / x, (f32(u->xfr[0x1B]) < 0 ? -1.0f : 1.0f) / y, oy / y};
#if defined(__SWITCH2__) || defined(SR_PS5)
    static const float m[9];  /* never used: sky_wanted() is 0 on Switch 2 */
#else
    const float* m = f->sky_basis;
#endif
    float turn = g_settings.pc_cloud_drift ? (float)(f->picture_tick % 100000u) * 0.00001f : 0.0f;
    float extra[12] = {m[0], m[1], m[2], turn, m[3], m[4], m[5], 0, m[6], m[7], m[8], 0};
    float blue = f->stage == 8 ? 1.0f : 0.0f;  /* SEGA Carnival a little bluer (render_gl.c u_skyBlue) */
    float col[4] = {0.60f * (1.0f + (0.80f - 1.0f) * blue), 0.96f * (1.0f + (0.95f - 1.0f) * blue),
                    1.45f * (1.0f + (1.20f - 1.0f) * blue), fminf(1.0f, (float)g_settings.pc_sky / 100.0f)};
    uint32_t uw = XSC(EFB_WIDTH), uh = SC(EFB_HEIGHT);
    if (uw > (uint32_t)EFB_W) uw = EFB_W;
    if (uh > (uint32_t)EFB_H) uh = EFB_H;
    float px[4] = {0, 0, (float)uw, (float)uh};
    g_quad_extra = extra;
    quad(Q_SKY, TGT_EFB, RGB_MASK, g_sky.view, g_samp[1 * 12 + 0 * 4 + 1 * 2 + 1], EFB_W, EFB_H, px, NULL, col, shape);
    g_quad_extra = NULL;
    g_bound = VK_NULL_HANDLE;
    g_dyn_valid = 0;
    g_tex_valid = 0;
    static int logged;
    if (!logged++) rt_log("[sky] day panorama drawn (stage %u, amount %d%%)", (unsigned)f->stage, g_settings.pc_sky);
}

static void post_process(int in_race) {
    float bloom = in_race ? (float)g_settings.bloom / 100.0f : 0.0f;  /* menus with lit models went white (GL) */
    int grade = grade_wanted();
    if (bloom <= 0.0f && !grade) return;
    uint32_t uw = XSC(EFB_WIDTH), uh = SC(EFB_HEIGHT);  /* the EFB's used part */
    if (uw > (uint32_t)EFB_W) uw = EFB_W;
    if (uh > (uint32_t)EFB_H) uh = EFB_H;
    if (!g_post_logged) {
        g_post_logged = 1;
        rt_log("[vk] picture options: bloom %d%%, colour %+d/%d/%d/%+d", g_settings.bloom, g_settings.grade_bright,
               g_settings.grade_contrast, g_settings.grade_sat, g_settings.grade_warm);
    }
    efb_end();
    float px[4] = {0, 0, (float)uw, (float)uh};
    if (bloom > 0.0f) {
        for (int i = 0; i < 4; i++)
            post_image(&g_bl[i], BL_W(i >> 1), BL_H(i >> 1), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        float bw[2], bh[2];
        for (int l = 0; l < 2; l++) {  /* the same look at every internal resolution */
            bw[l] = floorf((float)EFB_WIDTH * g_k / (float)(4 << l));
            bh[l] = floorf((float)EFB_HEIGHT / (float)(4 << l));
        }
        /* bright pass: the EFB's used part into level 0 */
        to_layout(&g_efb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        to_layout(&g_bl[0], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        target_begin(g_bl[0].view, (uint32_t)bw[0], (uint32_t)bh[0], 0);
        float bpx[4] = {0, 0, bw[0], bh[0]}, uv[4] = {0, 0, (float)uw / EFB_W, (float)uh / EFB_H};
        float step[4] = {(float)uw / bw[0] / EFB_W / 4.0f, (float)uh / bh[0] / EFB_H / 4.0f, 0, 0};
        float clampuv[4] = {0, 0, ((float)uw - 0.5f) / EFB_W, ((float)uh - 0.5f) / EFB_H};
        quad(Q_BRIGHT, TGT_TEX, 15, g_efb.view, g_samp_lin, bw[0], bh[0], bpx, uv, step, clampuv);
        rendering_end();
        for (int l = 0; l < 2; l++) {
            VkImg* t = &g_bl[2 * l];
            if (l) blur_pass(&g_bl[0], bw[0], bh[0], t, bw[1], bh[1], 0, 0);  /* the 1/8 level from the 1/4 */
            for (int k = 0; k < 2; k++) {  /* two rounds: wider glow */
                blur_pass(&t[0], bw[l], bh[l], &t[1], bw[l], bh[l], 1, 0);
                blur_pass(&t[1], bw[l], bh[l], &t[0], bw[l], bh[l], 0, 1);
            }
        }
        /* both levels onto the EFB with a screen blend (render_gl.c: clamp(b0 + b1), then one screen) */
        for (int l = 0; l < 2; l++) to_layout(&g_bl[2 * l], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        efb_begin();
        for (int l = 0; l < 2; l++) {
            VkImg* t = &g_bl[2 * l];
            float luv[4] = {0, 0, bw[l] / t->w, bh[l] / t->h};
            float col[4] = {0, 0, bloom * 0.72f, 0}, shape[4] = {0, 0, (bw[l] - 0.5f) / t->w, (bh[l] - 0.5f) / t->h};
            quad(Q_SCREEN, TGT_EFB, RGB_MASK, t->view, g_samp_lin, EFB_W, EFB_H, px, luv, col, shape);
        }
        efb_end();
    }
    if (grade) {  /* a copy of the picture, graded back into the EFB */
        post_image(&g_scene, EFB_W, EFB_H, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        to_layout(&g_efb, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        to_layout(&g_scene, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageCopy r = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {uw, uh, 1}};
        vkCmdCopyImage(g_cmd, g_efb.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_scene.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        to_layout(&g_scene, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        efb_begin();
        float uv[4] = {0, 0, (float)uw / g_scene.w, (float)uh / g_scene.h};
        float g[4] = {exp2f((float)g_settings.grade_bright / 100.0f), (float)g_settings.grade_contrast / 100.0f,
                      (float)g_settings.grade_sat / 100.0f, (float)g_settings.grade_warm / 50.0f * 0.16f};
        quad(Q_GRADE, TGT_EFB, RGB_MASK, g_scene.view, g_samp_near, EFB_W, EFB_H, px, uv, g, NULL);
        efb_end();
    }
    g_bound = VK_NULL_HANDLE;
    g_dyn_valid = 0;
    g_tex_valid = 0;
}

/* FSR 1 present: the EFB's sx,sy,sw,sh onto the screen's picture rect px (rounded here). EASU into g_fsr when
 * the picture is bigger than the source (else a linear stretch), then RCAS onto the screen. 0 when off. */
static int fsr_present(uint32_t sx, uint32_t sy, uint32_t sw, uint32_t sh, float px[4]) {
    if (g_settings.sharpness <= 0 || !sw || !sh) return 0;
    for (int i = 0; i < 4; i++) px[i] = floorf(px[i] + 0.5f);
    uint32_t dw = (uint32_t)(px[2] - px[0]), dh = (uint32_t)(px[3] - px[1]);
    if (!dw || !dh) return 0;
    if (!g_fsr_logged) {
        g_fsr_logged = 1;
        rt_log("[vk] FSR 1 on the presented picture: %ux%u -> %ux%u, sharpness %d%%", sw, sh, dw, dh, g_settings.sharpness);
    }
    post_image(&g_fsr, dw, dh, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    to_layout(&g_efb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to_layout(&g_fsr, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    target_begin(g_fsr.view, dw, dh, 0);
    float opx[4] = {0, 0, (float)dw, (float)dh};
    if (dw > sw || dh > sh) {
        float kx = (float)sw / (float)dw, ky = (float)sh / (float)dh;
        float con[4] = {kx, ky, 0.5f * kx - 0.5f, 0.5f * ky - 0.5f};
        float src[4] = {(float)sx, (float)sy, (float)(sx + sw - 1), (float)(sy + sh - 1)};
        quad(Q_EASU, TGT_TEX, 15, g_efb.view, g_samp_near, (float)dw, (float)dh, opx, opx, con, src);
    } else {
        float uv[4] = {(float)sx / EFB_W, (float)sy / EFB_H, (float)(sx + sw) / EFB_W, (float)(sy + sh) / EFB_H};
        quad(Q_TEX_OPAQUE, TGT_TEX, 15, g_efb.view, g_samp_lin, (float)dw, (float)dh, opx, uv, NULL, NULL);
    }
    rendering_end();
    to_layout(&g_fsr, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    target_begin(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, 1);
    /* 100% = AMD's strongest; each 50% less halves it */
    float sharp[4] = {exp2f(-(float)(100 - g_settings.sharpness) / 50.0f), 0, 0, 0};
    float last[4] = {0, 0, (float)(dw - 1), (float)(dh - 1)};
    quad(Q_RCAS, TGT_SWAP, 15, g_fsr.view, g_samp_near, (float)g_ext.width, (float)g_ext.height, px, opx, sharp, last);
    rendering_end();
    to_layout(&g_efb, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    return 1;
}

/* the XFB copy: the EFB's picture onto the screen image, letterboxed to the chosen aspect */
static void present_picture(const GxCmd* c) {
    if (!acquire()) return;
    uint32_t x = c->copy[0], y = c->copy[1], w = c->copy[2], h = c->copy[3];
    float aspect = g_k > 1.0f ? 4.0f / 3.0f * g_k : settings_display_aspect();
    float sy = (float)SC(y), sh = (float)SC(h);
    if (c->copy[11]) {  /* online: this player's part of a split screen (gx_render.c), same scale both ways */
        sy = (float)SC(y + (c->copy[11] >> 16));
        sh = (float)SC(c->copy[11] & 0xFFFF);
        aspect *= (float)h / (float)(c->copy[11] & 0xFFFF);
    }
    if (c->copy[12]) {
        x += c->copy[12] >> 16;
        aspect *= (float)(c->copy[12] & 0xFFFF) / (float)w;
        w = c->copy[12] & 0xFFFF;
    }
    float uv[4] = {(float)XSC(x) / EFB_W, sy / EFB_H, (float)XSC(x + w) / EFB_W, (sy + sh) / EFB_H};
    float px[4];
    picture_rect(aspect, px);
    if (fsr_present(XSC(x), (uint32_t)sy, XSC(x + w) - XSC(x), (uint32_t)sh, px)) return;
    to_layout(&g_efb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    target_begin(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, 1);
    quad(Q_TEX_OPAQUE, TGT_SWAP, 15, g_efb.view, g_samp_lin, (float)g_ext.width, (float)g_ext.height, px, uv, NULL, NULL);
    rendering_end();
    to_layout(&g_efb, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
}

/* the settings menu / FPS counter, and the touch controls, over the presented picture */
static void draw_overlay_and_touch(void) {
    unsigned version;
    int box[4];
    const uint8_t* img = overlay_image(&version, box);
    if (img && version != g_ov_version) {
        int u[4] = {box[0], box[1], box[2], box[3]};
        /* also what the texture still holds from older pictures: g_ov_box is forgotten while nothing shows,
         * the texture is not (the start-up tip stayed on half the screen beside the next small picture) */
        if (g_ov_tex_box[0] < g_ov_tex_box[2]) {
            if (u[0] >= u[2]) memcpy(u, g_ov_tex_box, sizeof u);
            else {
                u[0] = g_ov_tex_box[0] < u[0] ? g_ov_tex_box[0] : u[0];
                u[1] = g_ov_tex_box[1] < u[1] ? g_ov_tex_box[1] : u[1];
                u[2] = g_ov_tex_box[2] > u[2] ? g_ov_tex_box[2] : u[2];
                u[3] = g_ov_tex_box[3] > u[3] ? g_ov_tex_box[3] : u[3];
            }
        }
        uint32_t uw = u[2] > u[0] ? (uint32_t)(u[2] - u[0]) : 0, uh = u[3] > u[1] ? (uint32_t)(u[3] - u[1]) : 0;
        uint32_t bytes = uw * uh * 4;
        if (!bytes) {
            g_ov_version = version;
        } else if (g_stage_off + bytes <= SLOT_STAGE) {
            uint8_t* dst = g_smap[g_slot] + OFF_STAGE + g_stage_off;
            for (uint32_t yy = 0; yy < uh; yy++) memcpy(dst + yy * uw * 4, img + ((size_t)(u[1] + yy) * OVERLAY_W + u[0]) * 4, uw * 4);
            to_layout(&g_ov, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkBufferImageCopy r = {OFF_STAGE + g_stage_off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {u[0], u[1], 0}, {uw, uh, 1}};
            vkCmdCopyBufferToImage(g_cmd, g_sbuf[g_slot], g_ov.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
            to_layout(&g_ov, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            g_stage_off = (g_stage_off + bytes + 255) & ~255u;
            g_ov_version = version;
            memcpy(g_ov_box, box, sizeof g_ov_box);
            memcpy(g_ov_tex_box, box, sizeof g_ov_tex_box);  /* outside box the new upload wrote zeros */
        }
    }
    if (!img) memset(g_ov_box, 0, sizeof g_ov_box);
    float W = (float)g_ext.width, H = (float)g_ext.height;
    float ov[4];
    picture_rect(16.0f / 9.0f, ov);  /* the menu keeps its own 16:9 shape */
#if !defined(__SWITCH2__) && !defined(SR_PS5)
    touch_set_overlay_rect(ov[0], ov[1], ov[2], ov[3]);
    TouchShape ts[16];
    int nt = touch_shapes(ts, 16, (int)W, (int)H);
#else
    int nt = 0;
#endif
    if (!(img && g_ov_box[0] < g_ov_box[2]) && !nt) return;
    barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    target_begin(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, 0);
    int netplay_returning(const char** why);  /* the black "Returning to main menu" screen: the sides too (ultrawide) */
    if (online_loading() || overlay_covers_screen() || netplay_returning(NULL)) {
        VkClearAttachment black={VK_IMAGE_ASPECT_COLOR_BIT,0,{.color={{0,0,0,1}}}};
        VkClearRect rect={{{0,0},g_ext},0,1};
        vkCmdClearAttachments(g_cmd,1,&black,1,&rect);
    }
    if (img && g_ov_box[0] < g_ov_box[2]) {
        /* the settings panel's strip fills the screen's full height at its left edge; the rest stays in the middle */
        float left = (float)overlay_left_panel();
        if (left > 0.0f) {
            float strip = left * H / (float)OVERLAY_H, lu = left / (float)OVERLAY_W;
            float a[4] = {0.0f, 0.0f, strip, H}, auv[4] = {0.0f, 0.0f, lu, 1.0f};
            quad(Q_TEX_OVER, TGT_SWAP, 15, g_ov.view, g_samp_lin, W, H, a, auv, NULL, NULL);
            float rest = ov[0] + lu * (ov[2] - ov[0]);
            if (rest < strip) rest = strip;
            if (left < (float)OVERLAY_W && rest < ov[2]) {
                float b[4] = {rest, ov[1], ov[2], ov[3]}, buv[4] = {(rest - ov[0]) / (ov[2] - ov[0]), 0.0f, 1.0f, 1.0f};
                quad(Q_TEX_OVER, TGT_SWAP, 15, g_ov.view, g_samp_lin, W, H, b, buv, NULL, NULL);
            }
        } else
            quad(Q_TEX_OVER, TGT_SWAP, 15, g_ov.view, g_samp_lin, W, H, ov, NULL, NULL, NULL);
    }
#if !defined(__SWITCH2__) && !defined(SR_PS5)
    for (int i = 0; i < nt; i++) {
        float px[4] = {ts[i].cx - ts[i].r, ts[i].cy - ts[i].r, ts[i].cx + ts[i].r, ts[i].cy + ts[i].r};
        if (ts[i].image >= 0 && ts[i].image < TOUCH_ICONS) {  /* a picture: premultiplied, faded by its opacity */
            const uint16_t* ic = k_touch_icon[ts[i].image];
            float uv[4] = {(float)ic[0] / TOUCH_ATLAS_W, (float)ic[1] / TOUCH_ATLAS_H, (float)(ic[0] + ic[2]) / TOUCH_ATLAS_W,
                            (float)(ic[1] + ic[3]) / TOUCH_ATLAS_H};  /* x, y, w, h: rows */
            float fade[4] = {ts[i].alpha, ts[i].alpha, ts[i].alpha, ts[i].alpha};
            quad(Q_TEX_OVER, TGT_SWAP, 15, g_icons.view, g_samp_lin, W, H, px, uv, fade, NULL);
            continue;
        }
        float col[4] = {ts[i].tint[0], ts[i].tint[1], ts[i].tint[2], ts[i].alpha};
        float shape[4] = {(float)ts[i].kind, (float)ts[i].icon, (float)ts[i].pressed, 1.0f};
        quad(Q_TOUCH, TGT_SWAP, 15, VK_NULL_HANDLE, VK_NULL_HANDLE, W, H, px, NULL, col, shape);
    }
#endif
    rendering_end();
}

/* ---------------------------------------------------------------- screenshots (SR_SCREENSHOT / SR_SHOTS / the menu) */
static VkBuffer g_shot_buf;
static VkDeviceMemory g_shot_mem;
static uint8_t* g_shot_map;
static unsigned g_shot_pending;
static uint32_t g_shot_w, g_shot_h;
static int g_menu_shot;  /* the menu's "Save screenshot", taken before the overlay is drawn */

static int shot_wanted(unsigned n) {
    static int init;
    static unsigned list[64], nlist;
    if (!init) {
        init = 1;
        const char* e = getenv("SR_SHOTS") ? getenv("SR_SHOTS") : getenv("SR_SCREENSHOT");
        for (const char* q = e; q && *q && nlist < 64; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
            if (atoi(q) > 0) list[nlist++] = (unsigned)atoi(q);
    }
    int want = g_menu_shot;
    g_menu_shot = 0;
    for (unsigned i = 0; i < nlist; i++) want |= list[i] == n;
    return want;
}

static void shot_request(void) {
    unsigned n = g_presented;
    if (!shot_wanted(n) || !g_swap_can_read) return;
    uint32_t bytes = g_img_ext.width * g_img_ext.height * 4;
    if (!g_shot_buf || g_shot_w * g_shot_h * 4 < bytes) {
        if (g_shot_buf) {
            vkDestroyBuffer(g_dev, g_shot_buf, NULL);
            vkFreeMemory(g_dev, g_shot_mem, NULL);
        }
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE};
        VKC(vkCreateBuffer(g_dev, &bi, NULL, &g_shot_buf));
        VkMemoryRequirements mr;
        vkGetBufferMemoryRequirements(g_dev, g_shot_buf, &mr);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size,
                                   mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                            VK_MEMORY_PROPERTY_HOST_CACHED_BIT)};
        VKC(vkAllocateMemory(g_dev, &ai, NULL, &g_shot_mem));
        VKC(vkBindBufferMemory(g_dev, g_shot_buf, g_shot_mem, 0));
        VKC(vkMapMemory(g_dev, g_shot_mem, 0, bytes, 0, (void**)&g_shot_map));
    }
    g_shot_w = g_img_ext.width;  /* pre-rotated: the picture as the panel gets it */
    g_shot_h = g_img_ext.height;
    barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy r = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {g_shot_w, g_shot_h, 1}};
    vkCmdCopyImageToBuffer(g_cmd, g_simg[g_swap_idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_shot_buf, 1, &r);
    g_shot_pending = n;
}

typedef struct { uint8_t* px; unsigned frame, w, h; int bgra; } Shot;
static int shot_thread(void* arg) {
    Shot* sh = arg;
    rt_thread_lower_priority();
    char path[64];
    snprintf(path, sizeof path, "shot_%u.bmp", sh->frame);
    FILE* f = fopen(path, "wb");
    if (f) {
        uint32_t row = (sh->w * 3 + 3) & ~3u, size = 54 + row * sh->h;  /* BMP rows are padded to 4 bytes */
        uint8_t hd[54] = {'B', 'M'};
        memcpy(hd + 2, &size, 4);
        hd[10] = 54; hd[14] = 40;
        int32_t w = (int32_t)sh->w, hh = (int32_t)sh->h;
        memcpy(hd + 18, &w, 4); memcpy(hd + 22, &hh, 4);
        hd[26] = 1; hd[28] = 24;
        uint8_t* img = calloc(1, (size_t)size);
        memcpy(img, hd, 54);
        for (int y = (int)sh->h - 1, oy = 0; y >= 0; y--, oy++) {
            const uint8_t* s = sh->px + (size_t)y * sh->w * 4;
            uint8_t* line = img + 54 + (size_t)oy * row;
            for (unsigned x = 0; x < sh->w; x++) {
                uint8_t r = s[4 * x], g = s[4 * x + 1], b = s[4 * x + 2];
                if (sh->bgra) { uint8_t t = r; r = b; b = t; }
                line[3 * x] = b; line[3 * x + 1] = g; line[3 * x + 2] = r;
            }
        }
        fwrite(img, 1, size, f);
        free(img);
        fclose(f);
        rt_log("[vk] saved %s", path);
    }
    free(sh->px);
    free(sh);
    return 0;
}

/* ---------------------------------------------------------------- one frame */
static void slot_reclaim(unsigned slot) {
    if (g_fenced[slot]) {
        uint64_t t0 = platform_now_ns();
        VK_STEP("vkWaitForFences (frame slot)", slot);
        VkResult wr = vkWaitForFences(g_dev, 1, &g_fence[slot], VK_TRUE, UINT64_MAX);
        g_fr_wait_ns += platform_now_ns() - t0;
        tl_mark('W', slot, (uint32_t)((platform_now_ns() - t0) / 1000), wr == VK_SUCCESS);
        if (wr != VK_SUCCESS) {
            vk_ok(wr, "vkWaitForFences");
            g_ts_written[slot] = 0;
        }
        if (g_qpool && g_ts_written[slot]) {
            uint64_t ts[2];
            if (vkGetQueryPoolResults(g_dev, g_qpool, slot * 2, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && ts[1] > ts[0]) {
                uint64_t ns = (uint64_t)((double)(ts[1] - ts[0]) * g_props.limits.timestampPeriod);
                g_gpu_ns_sum += ns;
                g_last_gpu_ns = ns;
                if (ns > g_gpu_ns_max) g_gpu_ns_max = ns;
                g_gpu_frames++;
            }
            g_ts_written[slot] = 0;
        }
        vkResetFences(g_dev, 1, &g_fence[slot]);
        g_fenced[slot] = 0;
    }
    for (uint32_t i = 0; i < g_nretired[slot]; i++) {
        tex_destroy(g_retired[slot][i]);
        gx_texture_free(g_retired[slot][i]);
    }
    g_nretired[slot] = 0;
}

static void efb_copy(const GxCmd* c, const GxUniforms* u) {
    uint32_t x = c->copy[0], y = c->copy[1], w = c->copy[2], h = c->copy[3];
    efb_end();
    if (c->copy[4]) {
        int limit = gx_online_picture_limit(0);
        g_render_counts_fps = limit != 0;
        if (gx_take_display_copy(limit)) present_picture(c);
    } else if ((int)c->copy[8] >= 0) {
        VkImg* t = tex_prepare((int)c->copy[8]);
        if (t && t->live) {
            to_layout(&g_efb, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            to_layout(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageBlit b = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{(int32_t)XSC(x), (int32_t)SC(y), 0}, {(int32_t)XSC(x + w), (int32_t)(SC(y) + SC(h)), 1}},
                             {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {(int32_t)t->w, (int32_t)t->h, 1}}};
            vkCmdBlitImage(g_cmd, g_efb.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                           VK_FILTER_LINEAR);
            uint32_t exec = c->copy[9];
            if ((((exec >> 4) & 7) | ((exec >> 3) & 1) << 3) == 4) {  /* RGB565 target: no alpha, it samples as 1 */
                to_layout(t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                target_begin(t->view, t->w, t->h, 0);
                float px[4] = {0, 0, (float)t->w, (float)t->h}, one[4] = {0, 0, 0, 1};
                quad(Q_FILL, TGT_TEX, VK_COLOR_COMPONENT_A_BIT, VK_NULL_HANDLE, VK_NULL_HANDLE, (float)t->w, (float)t->h, px, NULL, one, NULL);
                rendering_end();
            }
            to_layout(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            g_tex_valid = 0;
        }
    }
    if (c->copy[5]) {  /* clear the copied rectangle */
        uint32_t argb = c->copy[6], cm = u->bp[0x41];
        efb_begin();
        float col[4] = {((argb >> 16) & 255) / 255.0f, ((argb >> 8) & 255) / 255.0f, (argb & 255) / 255.0f, (argb >> 24) / 255.0f};
        VkColorComponentFlags mask = ((cm >> 3) & 1 ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT) : 0) |
                                     ((cm >> 4) & 1 ? VK_COLOR_COMPONENT_A_BIT : 0);
        VkClearRect rect = {{{(int32_t)XSC(x), (int32_t)SC(y)}, {XSC(x + w) - XSC(x), SC(h)}}, 0, 1};
        if (mask == 15 && !g_quad_clear) {
            VkClearAttachment ca = {VK_IMAGE_ASPECT_COLOR_BIT, 0, {{{col[0], col[1], col[2], col[3]}}}};
            vkCmdClearAttachments(g_cmd, 1, &ca, 1, &rect);
        } else if (mask) {  /* only some channels: a quad with that write mask */
            VkPipeline p = quad_pipe(Q_FILL, TGT_EFB, mask);
            (void)p;
            float px[4] = {(float)XSC(x), (float)SC(y), (float)XSC(x + w), (float)(SC(y) + SC(h))};
            quad(Q_FILL, TGT_EFB, mask, VK_NULL_HANDLE, VK_NULL_HANDLE, EFB_W, EFB_H, px, NULL, col, NULL);
        }
        if ((u->bp[0x40] >> 4) & 1) {
            VkClearAttachment da = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, {.depthStencil = {(float)c->copy[7] / 16777215.0f, 0}}};
            vkCmdClearAttachments(g_cmd, 1, &da, 1, &rect);
        }
    }
    g_bound = VK_NULL_HANDLE;
    g_dyn_valid = 0;
}

static uint64_t g_busy_ns;
static unsigned g_busy_frames, g_draws_sum;

/* ---------------------------------------------------------------- device loss */
/* SR_VK_FAKELOST=<frame>[,<frame>...]: act as if the device were lost after those frames (tests the rebuild) */
static int fake_lost_due(void) {
    static unsigned at[8], n;
    static int parsed;
    if (!parsed) {
        parsed = 1;
        const char* e = getenv("SR_VK_FAKELOST");
        while (e && *e && n < 8) {
            char* end;
            unsigned long v = strtoul(e, &end, 10);
            if (end == e) break;
            at[n++] = (unsigned)v;
            e = *end == ',' ? end + 1 : end;
        }
        if (n) rt_log("[vk] SR_VK_FAKELOST: %u fake device losses", n);
    }
    for (unsigned i = 0; i < n; i++)
        if (at[i] == g_frames_done) return 1;
    return 0;
}

static void img_destroy(VkImg* t) {  /* an image outside the pool, or (pool gone) one inside it */
    if (!t->live) return;
    legacy_forget_view(t->view);
    vkDestroyImageView(g_dev, t->view, NULL);
    vkDestroyImage(g_dev, t->img, NULL);
    if (t->mem) vkFreeMemory(g_dev, t->mem, NULL);
    memset(t, 0, sizeof *t);
}

/* everything device_setup made (and what frames made since), in reverse order; the instance and surface stay */
static void device_teardown(void) {
    vkDeviceWaitIdle(g_dev);  /* returns at once on a lost device */
    for (uint32_t i = 0; i < g_pipes_cap; i++)
        if (g_pipes[i].p) vkDestroyPipeline(g_dev, g_pipes[i].p, NULL);
    if (g_pipes) memset(g_pipes, 0, g_pipes_cap * sizeof *g_pipes);
    g_pipes_total = 0;
    legacy_teardown();
    for (int i = 0; i < g_tex_cap; i++) img_destroy(&g_tex[i]);
    for (int s = 0; s < 2; s++) {  /* textures waiting for their slot's fence: nothing on the GPU any more */
        for (uint32_t i = 0; i < g_nretired[s]; i++) gx_texture_free(g_retired[s][i]);
        g_nretired[s] = 0;
    }
    img_destroy(&g_efb);
    img_destroy(&g_depth);
    img_destroy(&g_ov);
    img_destroy(&g_dummy);
    img_destroy(&g_icons);
    post_teardown();
    vkFreeMemory(g_dev, g_pool_mem, NULL);
    g_pool_mem = VK_NULL_HANDLE;
    swap_destroy();
    if (g_shot_buf) {
        vkDestroyBuffer(g_dev, g_shot_buf, NULL);
        vkFreeMemory(g_dev, g_shot_mem, NULL);
        g_shot_buf = VK_NULL_HANDLE;
        g_shot_mem = VK_NULL_HANDLE;
        g_shot_w = g_shot_h = 0;
    }
    if (g_qpool) vkDestroyQueryPool(g_dev, g_qpool, NULL);
    g_qpool = VK_NULL_HANDLE;
    vkDestroyDescriptorPool(g_dev, g_dpool_static, NULL);
    for (int i = 0; i < 2; i++) {
        if (g_dpool_frame[i]) vkDestroyDescriptorPool(g_dev, g_dpool_frame[i], NULL);
        g_dpool_frame[i] = VK_NULL_HANDLE;
    }
    vkDestroyCommandPool(g_dev, g_cpool, NULL);
    for (int i = 0; i < 2; i++) {
        vkUnmapMemory(g_dev, g_smem[i]);
        vkDestroyBuffer(g_dev, g_sbuf[i], NULL);
        vkFreeMemory(g_dev, g_smem[i], NULL);
        vkDestroyFence(g_dev, g_fence[i], NULL);
        vkDestroySemaphore(g_dev, g_acq[i], NULL);
        g_cb[i] = VK_NULL_HANDLE;
    }
    for (int i = 0; i < 36; i++) vkDestroySampler(g_dev, g_samp[i], NULL);
    vkDestroyPipelineCache(g_dev, g_pcache, NULL);
    vkDestroyPipelineLayout(g_dev, g_pl_gx, NULL);
    vkDestroyPipelineLayout(g_dev, g_pl_quad, NULL);
    vkDestroyDescriptorSetLayout(g_dev, g_dsl_ubo, NULL);
    vkDestroyDescriptorSetLayout(g_dev, g_dsl_tex, NULL);
    vkDestroyDescriptorSetLayout(g_dev, g_dsl_one, NULL);
    for (int i = 0; i < GX_SPEC_COUNT; i++)
        if (g_spec_sm[i]) vkDestroyShaderModule(g_dev, g_spec_sm[i], NULL);
    for (int i = 0; i < GX_SPEC_COUNT; i++)
        if (g_spec_alpha_sm[i]) vkDestroyShaderModule(g_dev, g_spec_alpha_sm[i], NULL);
    memset(g_spec_sm, 0, sizeof g_spec_sm);
    memset(g_spec_alpha_sm, 0, sizeof g_spec_alpha_sm);
    VkShaderModule sm[14] = {g_sm_vs, g_sm_fs, g_sm_fs_ind, g_sm_qvs, g_sm_tex, g_sm_fill, g_sm_touch,
                             g_sm_bright, g_sm_blur, g_sm_grade, g_sm_easu, g_sm_rcas, g_sm_fs_alpha, g_sm_fs_ind_alpha};
    for (int i = 0; i < 14; i++) vkDestroyShaderModule(g_dev, sm[i], NULL);
    g_sm_fs_alpha = g_sm_fs_ind_alpha = VK_NULL_HANDLE;
    vkDestroyDevice(g_dev, NULL);
    g_dev = VK_NULL_HANDLE;
    /* per-frame state that pointed at the old objects */
    g_cmd = VK_NULL_HANDLE;
    g_slot = 0;
    g_fenced[0] = g_fenced[1] = 0;
    g_ts_written[0] = g_ts_written[1] = 0;
    g_swap_idx = -1;
    g_swap_bad = 0;
    g_shot_pending = 0;
    g_ov_version = ~0u;
    {   /* a new overlay texture holds undefined pixels: the first upload writes all of it */
        const int full[4] = {0, 0, OVERLAY_W, OVERLAY_H};
        memcpy(g_ov_tex_box, full, sizeof g_ov_tex_box);
    }
    g_in_efb = 0;
    g_bound = VK_NULL_HANDLE;
    g_dyn_valid = 0;
    g_tex_valid = 0;
}

static void pump(void);

/* after VK_ERROR_DEVICE_LOST: a new device with everything on it, the textures upload again from their pixels
 * (EFB copies come back with the game's next copy), the recorded pipelines are rebuilt before going on */
static void device_recover(void) {
    static uint64_t lost_at[3];
    static unsigned nlost;
    uint64_t t0 = platform_now_ns();
    if (nlost >= 3 && t0 - lost_at[nlost % 3] < 10000000000ull)
        rt_fatal("[vk] device lost %u times within %.1f s (VK_ERROR_DEVICE_LOST): giving up", 4u, (t0 - lost_at[nlost % 3]) / 1e9);
    lost_at[nlost % 3] = t0;
    nlost++;
    rt_log("[vk] device lost after frame %u: rebuilding the renderer", g_frames_done);
    keys_save();
    prewarm_stop();
    device_teardown();
    g_lost = 0;
    device_setup();
    uint64_t t_dev = platform_now_ns();
    if (g_nkeys) {  /* the pipelines this run used, before the game goes on (the "short pause") */
        prewarm_list();
        prewarm_launch();
        while (g_pw_running && platform_now_ns() - t_dev < 5000000000ull) {
            pump();
            pipe_drain();
            struct timespec ts = {0, 4000000};
            thrd_sleep(&ts, NULL);
        }
        pipe_drain();
    }
    rt_log("[vk] device lost, recovered (%u): device %.0f ms, pipelines %.0f ms%s", nlost, (t_dev - t0) / 1e6,
           (platform_now_ns() - t_dev) / 1e6, g_pw_running ? " (prewarm still running)" : "");
}

#ifdef __SWITCH2__
#include "platform/switch2/frame_interpolation.h"
#endif

static void execute(GxFrame* f) {
    uint64_t t_start = platform_now_ns();
    g_fr_pipe_ns = g_fr_wait_ns = g_fr_img_ns = g_fr_acq_ns = 0;
    g_fr_pipe_n = g_fr_img_n = 0;
    g_skip_sum += g_fr_skip;
    g_fr_skip = 0;
    if (g_lost) device_recover();
    pipe_drain();
    slot_reclaim(g_slot);
    if (g_lost) device_recover();  /* found by the fence wait */
    g_s = vk_scale();
    if (g_s > g_s_cap) g_s = g_s_cap;
    settings_set_window_aspect((float)g_ext.width / (float)g_ext.height);  /* the fit mode: the screen's */
    g_k = f->wide_k > 1.0f ? (f->wide_k < g_k_cap ? f->wide_k : g_k_cap) : 1.0f;
    g_cmd = g_cb[g_slot];
    vkResetCommandBuffer(g_cmd, 0);
    if (!g_push_desc) {
        vkResetDescriptorPool(g_dev, g_dpool_frame[g_slot], 0);
        setc_clear();
    }
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VKC(vkBeginCommandBuffer(g_cmd, &bi));
    if (g_qpool) {
        vkCmdResetQueryPool(g_cmd, g_qpool, g_slot * 2, 2);
        vkCmdWriteTimestamp(g_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_qpool, g_slot * 2);
    }
    g_passes = 0;
    g_stage_off = 0;
    sky_frame(f);
    g_in_efb = 0;
    g_tex_valid = 0;
    g_swap_idx = -1;
    uint8_t* cpu = g_smap[g_slot];

    /* vertices, then the index lists (draws past what fits are dropped) */
    const uint32_t npoints = gx_points_fit(f, SLOT_VTX);
    uint32_t vbytes = npoints * (uint32_t)sizeof(GxVertex);
    memcpy(cpu + OFF_VTX, f->verts, vbytes);
#ifdef __SWITCH2__
    if (g_ip_on && g_ip_a) ip_verts((GxVertex*)(cpu + OFF_VTX), vbytes / (uint32_t)sizeof(GxVertex));
#endif
    uint32_t ioff = (OFF_VTX + vbytes + 255) & ~255u;
    uint32_t icap = (SLOT_VTX - ioff) / 4, ncopy = f->nidx < icap ? f->nidx : icap;
    memcpy(cpu + ioff, f->idx, (size_t)ncopy * 4);
    /* XF memory images, one per chunk table (as render_deko.c) */
    uint32_t nximg = f->nxtabs < SLOT_XFI / XF_IMAGE_BYTES ? f->nxtabs : SLOT_XFI / XF_IMAGE_BYTES;
    const uint32_t* chunks = f->xchunks;
#ifdef __SWITCH2__
    if (g_ip_on) chunks = ip_chunks(f);
#endif
    for (uint32_t t = 0; t < nximg; t++) {
        uint8_t* dst = cpu + OFF_XFI + (size_t)t * XF_IMAGE_BYTES;
        for (int k = 0; k < XF_IMAGE_CHUNKS; k++) {
            uint32_t pc = f->xtabs[t].xtab[k_xf_image_chunks[k]];
            if (pc < f->nxchunks) memcpy(dst + k * GX_XFM_CHUNK * 4, chunks + (size_t)pc * GX_XFM_CHUNK, GX_XFM_CHUNK * 4);
            else memset(dst + k * GX_XFM_CHUNK * 4, 0, GX_XFM_CHUNK * 4);
        }
    }
    /* register blocks at the uniform alignment */
    uint32_t align = (uint32_t)g_props.limits.minUniformBufferOffsetAlignment;
    if (align < 16) align = 16;
    const uint32_t ustride = ((uint32_t)sizeof(GxUniforms) + align - 1) & ~(align - 1);
    int ubo_ok = f->nunis * ustride <= SLOT_UBO;
    if (g_ptest == PT_NOALPHA)  /* picture test 4: nothing with a second texture is thrown away for being see-through */
        for (uint32_t i = 0; i < f->nunis; i++)
            if ((f->unis[i].xfr[0x51] & 0x100) && (f->unis[i].xfr[0x3F] & 15) > 1 && f->unis[i].xfr[0x26] == 0) { f->unis[i].bp[0xF3] = 0x3F0000u; f->unis[i].bp[0x41] &= ~1u; }
    if (ubo_ok)
        for (uint32_t i = 0; i < f->nunis; i++) memcpy(cpu + OFF_UBO + i * ustride, &f->unis[i], sizeof(GxUniforms));

#ifdef __SWITCH2__
    if (ubo_ok && g_ip_on) ip_states(cpu + OFF_UBO, ustride);
#endif

    /* textures this frame uses, before any rendering */
    for (uint32_t i = 0; i < f->ncmds; i++)
        if (f->cmds[i].type == GXC_DRAW)
            for (int m = 0; m < 8; m++)
                if (f->cmds[i].tex[m] >= 0) tex_prepare(f->cmds[i].tex[m]);

    uint64_t t_rec = platform_now_ns();
    const GxUniforms* cur = NULL;
    uint32_t cur_regs = ~0u, cur_xtab = ~0u;
    uint64_t cur_spec = 0;
    uint32_t dyn[2] = {0, 0};
    int sets_bound = 0;
    unsigned draws = 0;
    g_fr_binds = 0;
    /* bloom / grading (post_process): after the last 3D draw before each picture (XFB copy), as render_gl.c */
    static uint32_t* post_at;
    static uint32_t* post_u;  /* the last 3D draw's state (the sky's camera) */
    static uint32_t post_cap;
    uint32_t npost = 0, ipost = 0;
    if ((post_wanted() || g_sky_state == 3) && ubo_ok) {
        int64_t last3d = -1;
        uint32_t ureg = ~0u, last3d_u = 0;
        for (uint32_t i = 0; i < f->ncmds; i++) {
            const GxCmd* c = &f->cmds[i];
            if (c->type == GXC_STATE) ureg = c->a;
            else if (c->type == GXC_DRAW && ureg < f->nunis && f->unis[ureg].xfr[0x26] == 0) last3d = i, last3d_u = ureg;
            else if (c->type == GXC_COPY && c->copy[4]) {
                if (last3d >= 0) {
                    if (npost == post_cap) {
                        post_cap = post_cap ? post_cap * 2 : 8;
                        post_at = realloc(post_at, post_cap * sizeof *post_at);
                        post_u = realloc(post_u, post_cap * sizeof *post_u);
                    }
                    post_u[npost] = last3d_u;
                    post_at[npost++] = (uint32_t)last3d;
                }
                last3d = -1;
            }
        }
    }
    for (uint32_t i = 0; i < f->ncmds; i++) {
        if (ipost < npost && i > post_at[ipost]) {
            sky_draw(f, &f->unis[post_u[ipost]]);
            ipost++;
            post_process(f->in_race);
            sets_bound = 0;
        }
        const GxCmd* c = &f->cmds[i];
        switch (c->type) {
        case GXC_STATE:
            if (!ubo_ok) { cur = NULL; break; }
            if (c->b != cur_xtab) {
                cur_xtab = c->b;
                uint32_t t = nximg ? (c->b < nximg ? c->b : nximg - 1) : 0;
                dyn[1] = OFF_XFI + t * XF_IMAGE_BYTES;
                sets_bound = 0;
            }
            if (c->a != cur_regs) {
                cur_regs = c->a;
                cur = &f->unis[c->a];
                cur_spec = spec_bits(cur);
                dyn[0] = OFF_UBO + c->a * ustride;
                sets_bound = 0;
            }
            break;
        case GXC_DRAW: {
            if (!cur || c->a + c->b > ncopy || !gx_draw_fits(f, c, npoints)) break;
            int fresh = !g_in_efb;
            efb_begin();
            if (fresh) {
                VkDeviceSize zero = 0;
                vkCmdBindVertexBuffers(g_cmd, 0, 1, &g_sbuf[g_slot], &zero);
                vkCmdBindIndexBuffer(g_cmd, g_sbuf[g_slot], ioff, VK_INDEX_TYPE_UINT32);
                g_tex_valid = 0;
                sets_bound = 0;
            }
            uint64_t key = state_key(cur, c->prim) | cur_spec;
            if (!g_bound || key != g_cur_key) {
                VkPipeline p = g_async_pipes ? gx_pipe_async(key) : gx_pipe(key);
                if (!p) {  /* being built in the background: this draw is left out (PowerVR, #45) */
                    g_fr_skip++;
                    draws++;
                    break;
                }
                if (p != g_bound && !(g_bound && g_one_pipe)) {  /* SR_VK_ONEPIPE (test) */
                    g_fr_binds++;
                    VK_STEP("draw: vkCmdBindPipeline (key)", key);
                    vkCmdBindPipeline(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
                    g_bound = p;
                    if (g_redyn) g_dyn_valid = 0;  /* apply_dynamic below sends both again */
                }
                g_cur_key = key;
            }
            if (!sets_bound) {
                VK_STEP("draw: vkCmdBindDescriptorSets uniforms (frame slot)", g_slot);
                vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_gx, 0, 1, &g_ubo_set[g_slot], 2, dyn);
                g_cnt[0]++;
                sets_bound = 1;
            }
            VK_STEP("draw: viewport + scissor (draw number)", draws);
            apply_dynamic(cur);
            bind_textures(c, cur);
            /* the game draws one strip or fan at a time; the ones that follow with the same state and textures
             * go out as one draw (their indices follow each other in the frame's index buffer) */
            uint32_t first = c->a, count = c->b, merged = 0;
            if (g_merge) {
                uint32_t stop = ipost < npost ? post_at[ipost] : ~0u;  /* post_process comes after that command */
                while (i + 1 < f->ncmds && i + 1 <= stop) {
                    const GxCmd* n = &f->cmds[i + 1];
                    if (n->type == GXC_STATE && n->a == cur_regs && n->b == cur_xtab) { i++; continue; }
                    if (n->type != GXC_DRAW || n->prim != c->prim || n->a != first + count || n->a + n->b > ncopy ||
                        memcmp(n->tex, c->tex, sizeof c->tex))
                        break;
                    count += n->b;
                    merged++;
                    i++;
                }
                g_fr_merged += merged;
            }
            if (draws >= g_draw_lo && draws < g_draw_hi) {
                VK_STEP("draw: vkCmdDrawIndexed (draw number)", draws);
                static int tiny_draw = -1;  /* SR_VK_TINYDRAW=1 (GPU cost test): one triangle per draw, so only per-draw work remains */
                if (tiny_draw < 0) tiny_draw = getenv("SR_VK_TINYDRAW") != NULL;
                vkCmdDrawIndexed(g_cmd, tiny_draw && count > 3 ? 3 : count, 1, first, 0, 0);
                if (key & CONST_ALPHA_FLAG) {
                    /* Blend colour with TEV alpha, then store BP42's alpha separately:
                     * preserve the floor-opacity fix without dual-source blend hardware. */
                    g_cnt[4]++;
                    VkPipeline ap = g_async_pipes ? gx_pipe_async(key | ALPHA_PASS_FLAG) : gx_pipe(key | ALPHA_PASS_FLAG);
                    if (ap) {
                    VK_STEP("draw: alpha pass vkCmdBindPipeline (key)", key | ALPHA_PASS_FLAG);
                    vkCmdBindPipeline(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ap);
                    if (g_redyn) {
                        vkCmdSetViewport(g_cmd, 0, 1, &g_cur_vp);
                        vkCmdSetScissor(g_cmd, 0, 1, &g_cur_sc);
                    }
                    g_fr_binds++;
                    vkCmdDrawIndexed(g_cmd, count, 1, first, 0, 0);
                    g_bound = VK_NULL_HANDLE;
                    } else
                        g_fr_skip++;
                }
            }
            draws += 1 + merged;
            break;
        }
        case GXC_PRESENT:  /* the end of every frame; a picture only for the pre-boot Online screen (copy[4]). The */
            /* others have no copy target: as an EFB copy they wrote into texture 0 each frame (#42) */
            if (c->copy[4]) efb_copy(c, NULL);
            break;
        case GXC_COPY:
            if (cur) {
                efb_copy(c, cur);
                sets_bound = 0;
                g_tex_valid = 0;
            }
            break;
        case GXC_TEXBLIT: {  /* an EFB copy into the top left of a larger copy texture (gx_render.h) */
            efb_end();
            int sid = (int)c->copy[0], did = (int)c->copy[1];
            VkImg* s = tex_prepare(sid);
            VkImg* d = tex_prepare(did);
            GxTexture* sg = gx_texture_get(sid);
            GxTexture* dg = gx_texture_get(did);
            if (!s || !d || !s->live || !d->live || !sg || !dg || !sg->width || !dg->width || !sg->height || !dg->height) break;
            uint32_t sw = c->copy[2] * s->w / sg->width, sh = c->copy[3] * s->h / sg->height;
            uint32_t dw = c->copy[2] * d->w / dg->width, dh = c->copy[3] * d->h / dg->height;
            if (sw > s->w) sw = s->w;
            if (sh > s->h) sh = s->h;
            if (dw > d->w) dw = d->w;
            if (dh > d->h) dh = d->h;
            if (!sw || !sh || !dw || !dh) break;
            to_layout(s, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            to_layout(d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageBlit b = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {(int32_t)sw, (int32_t)sh, 1}},
                             {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {(int32_t)dw, (int32_t)dh, 1}}};
            vkCmdBlitImage(g_cmd, s->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, d->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                           sw == dw && sh == dh ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
            to_layout(s, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            to_layout(d, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            g_tex_valid = 0;
            break;
        }
        default: break;
        }
    }
    efb_end();
    int presenting = g_swap_idx >= 0;
    if (presenting) {
        g_presented++;
#if PICTEST_UI
        if (g_presented == 900) remove(PTEST_FILE);
#endif
        g_menu_shot |= overlay_take_screenshot_request();  /* before the overlay: the next frame, menu closed */
        draw_overlay_and_touch();
        shot_request();
        barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    if (g_qpool) {
        vkCmdWriteTimestamp(g_cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_qpool, g_slot * 2 + 1);
        g_ts_written[g_slot] = 1;
    }
    VK_STEP("vkEndCommandBuffer + vkQueueSubmit (frame slot)", g_slot);
    int ended = vk_ok(vkEndCommandBuffer(g_cmd), "vkEndCommandBuffer");
    uint64_t t_sub = platform_now_ns();
    VkPipelineStageFlags wst = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, presenting ? 1u : 0u, &g_acq[g_slot], &wst, 1, &g_cmd,
                       presenting ? 1u : 0u, presenting ? &g_sdone[g_swap_idx] : NULL};
    if (ended && vk_ok(vkQueueSubmit(g_q, 1, &si, g_fence[g_slot]), "vkQueueSubmit")) g_fenced[g_slot] = 1;
    else presenting = 0;  /* lost: the frame is dropped */
    uint64_t t_pres = platform_now_ns();
    tl_mark('S', g_frames_done, (uint32_t)((t_pres - t_sub) / 1000), g_fr_binds);
    if (presenting) {
        uint32_t idx = (uint32_t)g_swap_idx;
        VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, NULL, 1, &g_sdone[idx], 1, &g_swap, &idx, NULL};
        VK_STEP("vkQueuePresentKHR (frame slot)", g_slot);
        VkResult r = vkQueuePresentKHR(g_q, &pi);
        VK_STEP("after vkQueuePresentKHR", 0);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_ERROR_SURFACE_LOST_KHR) g_swap_bad = 1;
        if (r == VK_ERROR_DEVICE_LOST) vk_ok(r, "vkQueuePresentKHR");
        g_slayout[idx] = VK_IMAGE_LAYOUT_UNDEFINED;  /* contents not kept between frames */
        g_swap_idx = -1;
    }
#ifdef __SWITCH2__
    uint64_t native_present_end = platform_now_ns();
#endif
    safe_trial_frame(f->in_race, draws);
    g_merged_total += g_fr_merged;
    g_fr_merged = 0;
    if (fake_lost_due()) vk_ok(VK_ERROR_DEVICE_LOST, "SR_VK_FAKELOST");  /* test: everything below as after a real loss */
    if (g_shot_pending && (g_lost || !g_fenced[g_slot] ||
                           vkWaitForFences(g_dev, 1, &g_fence[g_slot], VK_TRUE, UINT64_MAX) != VK_SUCCESS))
        g_shot_pending = 0;  /* no picture from a lost frame */
    if (g_shot_pending) {
        Shot* sh = malloc(sizeof *sh);
        sh->w = g_shot_w;
        sh->h = g_shot_h;
        sh->frame = g_shot_pending;
        sh->bgra = g_swap_fmt == VK_FORMAT_B8G8R8A8_UNORM;
        sh->px = malloc((size_t)sh->w * sh->h * 4);
        memcpy(sh->px, g_shot_map, (size_t)sh->w * sh->h * 4);
        g_shot_pending = 0;
        rt_thread_start(shot_thread, sh);
    }
#ifndef __SWITCH2__
    g_retired[g_slot] = realloc(g_retired[g_slot], (f->nretired ? f->nretired : 1) * sizeof(int));
    memcpy(g_retired[g_slot], f->retired, f->nretired * sizeof(int));
    g_nretired[g_slot] = f->nretired;
#endif
    g_slot ^= 1;
#ifdef __SWITCH2__
    uint64_t native_cache_start = platform_now_ns();
#endif
    pcache_save(0);
#ifdef __SWITCH2__
    uint64_t native_cache_end = platform_now_ns();
    if (native_cache_end - t_start > 50000000ULL)
        rt_log("[vk2] frame=%u pipelines=%u pipeline_ms=%.2f present_call_ms=%.2f post_present_ms=%.2f cache_save_ms=%.2f",
               g_frames_done, g_fr_pipe_n, g_fr_pipe_ns / 1e6, (native_present_end - t_pres) / 1e6,
               (native_cache_start - native_present_end) / 1e6, (native_cache_end - native_cache_start) / 1e6);
#endif
    uint64_t t_end = platform_now_ns(), busy = t_end - t_start;
    g_ph_in += t_rec - t_start;
    g_ph_rec += t_sub - t_rec - g_fr_acq_ns;
    g_ph_acq += g_fr_acq_ns;
    g_ph_sub += t_pres - t_sub;
    g_ph_pres += t_end - t_pres;
    g_busy_ns += busy;
    g_draws_sum += draws;
    g_binds_sum += g_fr_binds;
    g_passes_sum += g_passes;
    if (busy > 50000000ull)
        rt_log("[hitch] render thread: a frame took %.0f ms (%u draws): %u new pipelines %.0f ms, GPU wait %.0f ms, "
               "%u new images %.0f ms, %u KB staged, %u pipeline switches; copy-in %.0f, recording %.0f, acquire %.0f, submit %.0f, present %.0f ms; last GPU frame %.1f ms%s",
               busy / 1e6, draws, g_fr_pipe_n, g_fr_pipe_ns / 1e6, g_fr_wait_ns / 1e6, g_fr_img_n, g_fr_img_ns / 1e6,
               g_stage_off >> 10, g_fr_binds, (t_rec - t_start) / 1e6, (t_sub - t_rec - g_fr_acq_ns) / 1e6, g_fr_acq_ns / 1e6,
               (t_pres - t_sub) / 1e6, (t_end - t_pres) / 1e6, g_last_gpu_ns / 1e6, g_pw_running ? " (prewarm still running)" : "");
    if (++g_busy_frames == 300) {
        rt_log("[vk] %.2f ms/frame on the render thread, %u draws/frame (%u pipeline switches), %u pipelines, %u frames presented; "
               "specialized shaders for %llu of %llu states", g_busy_ns / 300 / 1e6,
               g_draws_sum / 300, g_binds_sum / 300, g_pipes_total, g_presented, g_spec_hits, g_spec_hits + g_spec_misses);
        g_spec_hits = g_spec_misses = 0;
        rt_log("[vk]   parts, ms/frame: copy-in %.2f, recording %.2f, acquire %.2f, submit %.2f, present %.2f",
               g_ph_in / 300 / 1e6, g_ph_rec / 300 / 1e6, g_ph_acq / 300 / 1e6, g_ph_sub / 300 / 1e6, g_ph_pres / 300 / 1e6);
        g_ph_in = g_ph_rec = g_ph_acq = g_ph_sub = g_ph_pres = 0;
        if (g_gpu_frames)
            rt_log("[vk]   GPU %.2f ms/frame (max %.2f), %.1f EFB passes/frame", g_gpu_ns_sum / g_gpu_frames / 1e6, g_gpu_ns_max / 1e6,
                   g_passes_sum / 300.0);
        rt_log("[vk]   per frame: uniform rebinds %u, texture changes %u, viewports %u, scissors %u, alpha passes %u, "
               "draws merged into the one before %u", g_cnt[0] / 300, g_cnt[1] / 300, g_cnt[2] / 300, g_cnt[3] / 300,
               g_cnt[4] / 300, g_merged_total / 300);
        if (g_async_pipes) {
            rt_log("[vk]   draws left out while their pipeline was built: %u in 300 frames", g_skip_sum);
            g_skip_sum = 0;
        }
        g_merged_total = 0;
        if (!g_push_desc)
            rt_log("[vk]   per frame: texture descriptor sets made %u, found again %u", g_fr_set_new / 300, g_fr_set_hit / 300);
        g_fr_set_new = g_fr_set_hit = 0;
        memset(g_cnt, 0, sizeof g_cnt);
        g_gpu_ns_sum = g_gpu_ns_max = 0;
        g_gpu_frames = g_passes_sum = 0;
        g_busy_ns = 0;
        g_draws_sum = 0;
        g_binds_sum = 0;
        g_busy_frames = 0;
    }
    g_frames_done++;
}

/* ---------------------------------------------------------------- frame queue, events, thread */
static mtx_t g_lock;
static cnd_t g_cv;
#ifdef __SWITCH2__
#define CPU_FRAMES 4
#else
#define CPU_FRAMES 2
#endif
static GxFrame g_frames[CPU_FRAMES];
static GxFrame* g_free[CPU_FRAMES];
static int g_nfree;
static GxFrame* g_pending;
static volatile int g_quit;
static int g_stopping;  /* protected by g_lock; producers park before GPU/SDL teardown */

void render_dump(void) {
#ifdef __SWITCH2__
    /* Try only: dumping must not wait on a lock implicated in the stall. */
    if (mtx_trylock(&g_lock) == thrd_success) {
        rt_log("[stall2-render] pending=%p free=%d quit=%d done=%u presented=%u slot=%u lost=%d swap_bad=%d",
               (void*)g_pending, g_nfree, g_quit, g_frames_done, g_presented, g_slot, g_lost, g_swap_bad);
        mtx_unlock(&g_lock);
    } else rt_log("[stall2-render] frame queue lock busy");
#endif
}

GxFrame* render_take_free_frame(void) {
    mtx_lock(&g_lock);
    while (!g_nfree || g_stopping) cnd_wait(&g_cv, &g_lock);
    GxFrame* f = g_free[--g_nfree];
    mtx_unlock(&g_lock);
    return f;
}

void render_submit(GxFrame* f) {
    mtx_lock(&g_lock);
    while (g_pending || g_stopping) cnd_wait(&g_cv, &g_lock);
    g_pending = f;
    cnd_broadcast(&g_cv);
    mtx_unlock(&g_lock);
}

int render_poll_quit(void) { return g_quit; }

static void shutdown_note(const char* phase) {
    rt_log("[shutdown] %s", phase);
    fflush(stderr);  /* keep the last completed phase if a driver hangs or faults */
}

/* The render thread owns Vulkan object lifetimes and the SDL window. Stop its producers before
 * releasing anything; guest workers remain parked through the application save/network handlers.
 * Never return SDL_main while detached guest threads still execute libmain. */
#ifndef __SWITCH2__  /* Switch 2 shuts down at the end of render_thread */
static void renderer_shutdown(void) {
    mtx_lock(&g_lock);
    if (g_stopping) { mtx_unlock(&g_lock); return; }
    g_stopping = 1;
    cnd_broadcast(&g_cv);
    mtx_unlock(&g_lock);
    shutdown_note("frame producers parked");
    prewarm_stop();
    shutdown_note("pipeline compiler joined");
    overlay_shutdown();
    shutdown_note("overlay helper joined");
    platform_audio_shutdown();
    shutdown_note("audio output closed");
    if (g_dev) {
        pcache_save(1);
        shutdown_note("pipeline cache saved; waiting for GPU and destroying device objects");
        device_teardown();  /* GPU idle, then framebuffers before views, then device */
    }
    shutdown_note("Vulkan device destroyed");
    if (g_surf) vkDestroySurfaceKHR(g_inst, g_surf, NULL);
    g_surf = VK_NULL_HANDLE;
    if (g_inst) vkDestroyInstance(g_inst, NULL);
    g_inst = VK_NULL_HANDLE;
    shutdown_note("Vulkan surface and instance destroyed");
#ifndef SR_PS5
    if (g_win) SDL_DestroyWindow(g_win);
    g_win = NULL;
    SDL_Quit();
#endif
    shutdown_note("SDL stopped; shutdown complete");
}
#endif

#ifdef SR_IOS
/* iOS refuses GPU work from an app in the background: MoltenVK then reports a lost device, and rebuilding it
 * in the background crashed (vkCreateDevice -> ~MVKDevice). Android's SDL blocks the event pump while the app is
 * paused; on iOS we do it here: finish the GPU work, then wait (main thread, UIKit keeps running) until the app
 * is active again. The game thread stops by itself when no frame slot comes free. */
static void ios_wait_in_background(int w, int h) {
    rt_host_pause(1);  /* the game itself stops too (it ran on unseen, with sound, under Control Center) */
    platform_audio_pause(1);
    if (g_dev) vkDeviceWaitIdle(g_dev);
    rt_log("[ios] paused (in the background)");
    SDL_Event e;
    for (;;) {
        if (!SDL_WaitEventTimeout(&e, 250)) continue;
        touch_event(&e, w, h);  /* fingers lifted meanwhile */
        if (e.type == SDL_QUIT || e.type == SDL_APP_TERMINATING) { g_quit = 1; break; }
        if (e.type == SDL_APP_DIDENTERFOREGROUND) break;
    }
    rt_log("[ios] active again");
    g_swap_bad = 1;
    platform_audio_pause(0);
    rt_host_pause(0);
}
#endif

static void pump(void) {
#ifdef __SWITCH2__
    uint64_t pump_t0 = platform_now_ns();
    if (!appletMainLoop()) g_quit = 1;
    uint64_t applet_end = platform_now_ns();
    int w = 0, h = 0;
    drawable_size(&w, &h);
    if (g_ext.width && ((uint32_t)w != g_ext.width || (uint32_t)h != g_ext.height)) g_swap_bad = 1;
    uint64_t input_start = platform_now_ns();
    input_pump();
    uint64_t input_end = platform_now_ns();
    if (input_end - pump_t0 > 50000000ULL)
        rt_log("[pump2] ns=%llu applet_ms=%.2f drawable_ms=%.2f input_ms=%.2f",
               (unsigned long long)input_end, (applet_end-pump_t0)/1e6,
               (input_start-applet_end)/1e6, (input_end-input_start)/1e6);
    const char* limit = getenv("SR_SWITCH2_FRAMES");
    if (limit && (unsigned)strtoul(limit, NULL, 10) > 0 && g_frames_done >= (unsigned)strtoul(limit, NULL, 10)) g_quit = 1;
    if (overlay_take_quit_request()) g_quit = 1;
    if (platform_now_ns()-pump_t0 > 50000000ULL)
        rt_log("[vk2-loop] input/event pump %.2f ms", (platform_now_ns()-pump_t0)/1e6);
#elif defined(SR_PS5)
    input_pump();  /* the DualSense and the menu (ps5/src/input_ps5.c); the system closes a title itself */
#else
    SDL_Event e;
    int w = (int)g_ext.width, h = (int)g_ext.height;
    if (!w) drawable_size(&w, &h);
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: g_quit = 1; break;
        case SDL_APP_WILLENTERBACKGROUND:
            rt_log("[android] going to the background");
            if (g_dev) pcache_save(1);
#ifdef SR_IOS
            ios_wait_in_background(w, h);
#endif
            break;
        case SDL_APP_DIDENTERFOREGROUND:
            rt_log("[android] back in the foreground");
            g_swap_bad = 1;  /* the surface is new */
            break;
        case SDL_APP_LOWMEMORY: rt_log("[android] the system is low on memory"); break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) g_swap_bad = 1;
            break;
        case SDL_TEXTINPUT: overlay_text(e.text.text); break;
        case SDL_KEYUP:
            overlay_edit_key(e.key.keysym.scancode == SDL_SCANCODE_BACKSPACE, e.key.keysym.scancode == SDL_SCANCODE_RETURN, 0);
            break;
        case SDL_KEYDOWN:
            overlay_edit_key(e.key.keysym.scancode == SDL_SCANCODE_BACKSPACE, e.key.keysym.scancode == SDL_SCANCODE_RETURN, 1);
            /* the phone's Back (button or gesture): the settings menu instead of leaving the game */
            if (e.key.keysym.scancode == SDL_SCANCODE_AC_BACK && !e.key.repeat) overlay_menu_toggle();
            break;
        default: break;
        }
        touch_event(&e, w, h);
    }
    input_pump();
#endif
}

#ifdef SR_IOS
void ios_attach_window(SDL_Window* win);
#endif

#ifdef __SWITCH2__
#include "platform/switch2/render_rate.h"
#endif

static int render_thread(void* arg) {
    (void)arg;
    rt_thread_pin(1);
#ifdef __SWITCH2__
    switch2_checkpoint("BEGIN_NATIVE_VULKAN_RENDERER");
#elif defined(SR_PS5)
    rt_log("[vk] PS5: RADV, presenting through VK_KHR_display on VideoOut");
#else
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#ifdef SR_IOS
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");  /* edge swipes need a second swipe to leave the game */
#endif
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) rt_fatal("SDL video: %s", SDL_GetError());
#ifdef SR_IOS
    /* full pixel size (e.g. 2622 x 1206 on an iPhone 17 Pro); without the flag the screen image is in points
     * (874 x 402) and iOS stretches it 3x: jagged touch controls and a soft picture */
    g_win = SDL_CreateWindow("Sonic Riders", 0, 0, 0, 0, SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_ALLOW_HIGHDPI);
#else
    g_win = SDL_CreateWindow("Sonic Riders", 0, 0, 0, 0, SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN);
#endif
    if (!g_win) rt_fatal("SDL_CreateWindow: %s", SDL_GetError());
#ifdef SR_IOS
    ios_attach_window(g_win);  /* platform/ios/ios_scene.m: iOS 27 needs the window on a scene */
#endif
    SDL_DisableScreenSaver();  /* the screen stays on while the game runs */
#endif
    vk_setup();
#ifdef __SWITCH2__
    switch2_checkpoint("VULKAN_RENDERER_READY; waiting for recompiled-core frames");
#endif
#ifdef __SWITCH2__
    while (!g_quit) ip_round(ip_target());
    ip_release();
#else
    for (;;) {
        mtx_lock(&g_lock);
        while (!g_pending && !g_quit) {
            mtx_unlock(&g_lock);
            pump();
            mtx_lock(&g_lock);
            if (!g_pending && !g_quit) {
                struct timespec ts;
                timespec_get(&ts, TIME_UTC);
                ts.tv_nsec += 4000000;
                if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
                cnd_timedwait(&g_cv, &g_lock, &ts);
            }
        }
        if (g_quit) { mtx_unlock(&g_lock); break; }
        GxFrame* f = g_pending;
        mtx_unlock(&g_lock);
        pump();
        execute(f);
        mtx_lock(&g_lock);
        g_pending = NULL;
        g_free[g_nfree++] = f;
        cnd_broadcast(&g_cv);
        mtx_unlock(&g_lock);
        if (overlay_take_quit_request()) g_quit = 1;
        if (g_quit) break;
    }
    rt_log("[android] quit");
    renderer_shutdown();
    fflush(stderr);
    rt_exit(0);  /* flush our save/netplay handlers; avoid Android-wide finalizers racing RenderThread */
#endif
#ifdef __SWITCH2__
    /* Stop producers and pipeline helpers before destroying their GPU/memory. */
    switch2_stop_workers();
    pipe_drain();
    keys_save();
    pcache_save(1);
    switch2_checkpoint("BEGIN_VULKAN_SHUTDOWN");
    device_teardown();
    if (g_surf) { vkDestroySurfaceKHR(g_inst, g_surf, NULL); g_surf = VK_NULL_HANDLE; }
    if (g_inst) { vkDestroyInstance(g_inst, NULL); g_inst = VK_NULL_HANDLE; }
    switch2_checkpoint("VULKAN_SHUTDOWN_COMPLETE");
#endif
    return 0;
}

void render_start(void) {
    mtx_init(&g_lock, mtx_plain);
    cnd_init(&g_cv);
    for (int i = 0; i < CPU_FRAMES; i++) g_free[i] = &g_frames[i];
    g_nfree = CPU_FRAMES;
#if !defined(__SWITCH2__) && !defined(SR_PS5)
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) rt_fatal("SDL_Init: %s", SDL_GetError());
#endif
    input_init();
#if defined(SR_IOS) || defined(__SWITCH2__)
    /* iOS: UIKit wants the window and the event pump on the main thread; main() runs render_main_loop()
     * there after starting the game thread */
#else
    rt_thread_start(render_thread, NULL);
#endif
}

#if defined(SR_IOS) || defined(__SWITCH2__)
#ifdef __APPLE__
#include <pthread.h>
#endif
void render_main_loop(void) {
#ifdef __APPLE__
    pthread_setname_np("render");  /* the [cpu] report */
#endif
    render_thread(NULL);
}
#endif
