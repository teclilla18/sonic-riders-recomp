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
#else
#include <SDL.h>
#include <SDL_vulkan.h>
#endif
#ifdef __ANDROID__
#include <SDL_syswm.h>
#endif
#include <vulkan/vulkan.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <threads.h>

#include "gx.h"
#include "gx_render.h"
#include "gx_shaders_spv.h"  /* generated: tools/embed_shaders.py spv */
#include "gx_shader_key.h"
#include "gx_spec_spv.h"     /* generated: tools/gen_shaders.py --vk (specialized fragment shaders) */
#include "overlay.h"
#include "online_boot.h"
#include "runtime.h"
#include "drop_report.h"
#include "settings.h"
#if !defined(__SWITCH2__) && !defined(SR_LINUX_VK)
#define SR_VK_TOUCH 1
#include "touch_android.h"
#include "touch_icons.h"     /* generated: tools/embed_icons.py (android/touch_icons) */
#endif
#if !defined(__APPLE__) && !defined(__SWITCH2__)
extern const char* volatile g_crash_step;  /* platform_host.c: printed in crash.txt (#42) */
extern volatile unsigned long long g_crash_step_val;
#define VK_STEP(name, val) (g_crash_step_val = (unsigned long long)(val), g_crash_step = (name))
#else
#define VK_STEP(name, val) ((void)0)
#endif

void input_init(void);
void input_pump(void);

#define EFB_SCALE 2
static float g_s = EFB_SCALE;
#define SC(v) ((uint32_t)((float)(v) * g_s + 0.5f))
/* the wide screen modes (gx_render.h GX_XR_WIDE_K): X is also scaled by this frame's k; the EFB is
 * allocated for up to 32:9 (or 21:9, 64-pixel tile-aligned, on Raspberry Pi / Linux V3D) */
#ifdef SR_LINUX_VK
#define WIDE_K_MAX (960.0f / 640.0f)
#define EFB_W ((((int)(EFB_WIDTH * WIDE_K_MAX + 0.5f) * EFB_SCALE) + 63) & ~63)
#define EFB_H (((EFB_HEIGHT * EFB_SCALE) + 63) & ~63)
#define SLOT_VTX   (24u << 20)
#define SLOT_UBO   (4u << 20)
#define SLOT_STAGE (8u << 20)
#define SLOT_XFI   (2u << 20)
#define IMAGE_POOL (128u << 20)
#else
#define WIDE_K_MAX (1708.0f / 640.0f)
#define EFB_W ((int)(EFB_WIDTH * WIDE_K_MAX + 0.5f) * EFB_SCALE)
#define EFB_H (EFB_HEIGHT * EFB_SCALE)
#define SLOT_VTX   (48u << 20)
#define SLOT_UBO   (24u << 20)
#define SLOT_STAGE (32u << 20)
#define SLOT_XFI   (8u << 20)
#define IMAGE_POOL (384u << 20)
#endif
static float g_k = 1.0f;
#define XSC(v) ((uint32_t)((float)(v) * g_k * g_s + 0.5f))
#define MAX_TEX 8192

#define OFF_VTX    0u
#define OFF_UBO    SLOT_VTX
#define OFF_STAGE  (SLOT_VTX + SLOT_UBO)
#define OFF_XFI    (SLOT_VTX + SLOT_UBO + SLOT_STAGE)
#define SLOT_SIZE  (SLOT_VTX + SLOT_UBO + SLOT_STAGE + SLOT_XFI)
#define XF_IMAGE_CHUNKS 12
#define XF_IMAGE_BYTES (XF_IMAGE_CHUNKS * GX_XFM_CHUNK * 4)
static const uint8_t k_xf_image_chunks[XF_IMAGE_CHUNKS] = {0, 1, 2, 3, 16, 17, 20, 21, 22, 23, 24, 25};
#ifdef SR_LINUX_VK
#define PIPE_CACHE_FILE "vk_pipeline_cache_v3d_v4.bin"
#define PIPE_KEYS_FILE  "vk_pipeline_keys_v3d_v4.bin"
#else
#define PIPE_CACHE_FILE (g_dual_src ? (g_dynamic ? "vk_pipeline_cache.bin" : "vk_pipeline_cache_legacy.bin") : \
                        (g_dynamic ? "vk_pipeline_cache_single_v1.bin" : "vk_pipeline_cache_legacy_single_v1.bin"))
#define PIPE_KEYS_FILE (g_dual_src ? "vk_pipeline_keys.bin" : "vk_pipeline_keys_single_v1.bin")
#endif
#define PIPE_KEYS_MAGIC 0x314B5056u            /* "VPK1" */

#define VKC(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) rt_fatal("[vk] %s failed: %d", #x, (int)r_); } while (0)

/* ---- device ---- */
#ifndef __SWITCH2__
static SDL_Window* g_win;
#endif
static VkInstance g_inst;
static VkPhysicalDevice g_pd;
static VkPhysicalDeviceProperties g_props;
/* PowerVR (#33, Redmi A3 GE8320: races showed only a small top-left corner of the scene). Safer choices, on by
 * default on Imagination GPUs: EFB passes over the whole image, colour clears drawn as quads instead of
 * vkCmdClearAttachments. SR_VK_FULLAREA=0/1 and SR_VK_QUADCLEAR=0/1 override either on any GPU. */
static int g_full_area, g_quad_clear;
static VkPhysicalDeviceMemoryProperties g_mem;
static VkDevice g_dev;
static VkQueue g_q;
static uint32_t g_qfi;
static int g_push_desc, g_dual_src;
/* #42 test: ARM Mali safe mode (no dual-source blending, push descriptors, specialized shaders, pipeline cache
 * or prewarm thread) and a log line for every new pipeline. SR_VK_MALI_SAFE=0 turns it off, =1 on other GPUs. */
static int g_mali_safe, g_pipe_log;
static PFN_vkCmdBeginRenderingKHR p_begin_rendering;
static PFN_vkCmdEndRenderingKHR p_end_rendering;
static PFN_vkCmdPushDescriptorSetKHR p_push_desc;
static VkFormat g_depth_fmt;
static int g_core13;  /* Vulkan 1.3 core on both sides (else the dynamic rendering extension) */
static int g_dynamic, g_dr_deps;  /* selected path; 1.1 extension dependencies needed */
static VkDeviceSize g_max_alloc;

/* ---- swapchain ---- */
static VkSurfaceKHR g_surf;
#ifdef SR_LINUX_VK
/* VK_MODE_KMS: own KMS presentation, the picture scaled by the display controller (kms_present.h) */
enum { VK_MODE_SDL = 0, VK_MODE_DISPLAY = 1, VK_MODE_HEADLESS = 2, VK_MODE_KMS = 3 };
static int g_vk_mode;
static uint32_t g_disp_w = 1920, g_disp_h = 1080;
#include "kms_present.h"

static int linux_create_headless_surface(void) {
    PFN_vkCreateHeadlessSurfaceEXT fn =
        (PFN_vkCreateHeadlessSurfaceEXT)vkGetInstanceProcAddr(g_inst, "vkCreateHeadlessSurfaceEXT");
    if (!fn) { rt_log("[vk] vkCreateHeadlessSurfaceEXT unavailable"); return 0; }
    VkHeadlessSurfaceCreateInfoEXT ci = {VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT, NULL, 0};
    VkResult rc = fn(g_inst, &ci, NULL, &g_surf);
    if (rc != VK_SUCCESS) { rt_log("[vk] vkCreateHeadlessSurfaceEXT failed: %d", (int)rc); return 0; }
    if (g_vk_mode == VK_MODE_KMS) return 1;  /* only for the queue checks: the screen is the KMS mode's */
    const char* ew = getenv("SR_VK_WIDTH"), *eh = getenv("SR_VK_HEIGHT");
    g_disp_w = (ew && atoi(ew) > 0) ? (uint32_t)atoi(ew) : 1920u;
    g_disp_h = (eh && atoi(eh) > 0) ? (uint32_t)atoi(eh) : 1080u;
    rt_log("[vk] headless surface %ux%u (VK_EXT_headless_surface)", g_disp_w, g_disp_h);
    return 1;
}

static int linux_create_display_surface(void) {
    PFN_vkGetPhysicalDeviceDisplayPropertiesKHR pGetDisplays =
        (PFN_vkGetPhysicalDeviceDisplayPropertiesKHR)vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceDisplayPropertiesKHR");
    PFN_vkGetDisplayModePropertiesKHR pGetModes =
        (PFN_vkGetDisplayModePropertiesKHR)vkGetInstanceProcAddr(g_inst, "vkGetDisplayModePropertiesKHR");
    PFN_vkGetPhysicalDeviceDisplayPlanePropertiesKHR pGetPlanes =
        (PFN_vkGetPhysicalDeviceDisplayPlanePropertiesKHR)vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceDisplayPlanePropertiesKHR");
    PFN_vkGetDisplayPlaneSupportedDisplaysKHR pGetPlaneDisplays =
        (PFN_vkGetDisplayPlaneSupportedDisplaysKHR)vkGetInstanceProcAddr(g_inst, "vkGetDisplayPlaneSupportedDisplaysKHR");
    PFN_vkCreateDisplayPlaneSurfaceKHR pCreateDispSurf =
        (PFN_vkCreateDisplayPlaneSurfaceKHR)vkGetInstanceProcAddr(g_inst, "vkCreateDisplayPlaneSurfaceKHR");
    if (!pGetDisplays || !pGetModes || !pGetPlanes || !pGetPlaneDisplays || !pCreateDispSurf) {
        rt_log("[vk] VK_KHR_display entry points missing");
        return 0;
    }
    uint32_t nd = 0;
    if (pGetDisplays(g_pd, &nd, NULL) != VK_SUCCESS || !nd) { rt_log("[vk] no VK_KHR_display outputs found"); return 0; }
    VkDisplayPropertiesKHR disps[8];
    if (nd > 8) nd = 8;
    pGetDisplays(g_pd, &nd, disps);
    const char* ed = getenv("SR_VK_DISPLAY");
    uint32_t di = (ed && (uint32_t)atoi(ed) < nd) ? (uint32_t)atoi(ed) : 0u;
    VkDisplayKHR disp = disps[di].display;

    uint32_t nm = 0;
    if (pGetModes(g_pd, disp, &nm, NULL) != VK_SUCCESS || !nm) { rt_log("[vk] no display modes"); return 0; }
    VkDisplayModePropertiesKHR* modes = calloc(nm, sizeof *modes);
    pGetModes(g_pd, disp, &nm, modes);
    const char* ew = getenv("SR_VK_WIDTH"), *eh = getenv("SR_VK_HEIGHT");
    uint32_t want_w = (ew && atoi(ew) > 0) ? (uint32_t)atoi(ew) : 0u;
    uint32_t want_h = (eh && atoi(eh) > 0) ? (uint32_t)atoi(eh) : 0u;
    uint32_t best = 0;
    int found = 0;
    if (want_w && want_h) {
        uint32_t best_rr = 0;
        for (uint32_t i = 0; i < nm; i++) {
            VkExtent2D r = modes[i].parameters.visibleRegion;
            uint32_t rr = modes[i].parameters.refreshRate;
            if (r.width == want_w && r.height == want_h && rr > best_rr) { best = i; best_rr = rr; found = 1; }
        }
        if (!found) rt_log("[vk] display mode %ux%u not offered; picking automatically", want_w, want_h);
    }
    if (!found) {
        /* Prefer highest resolution with >= 59 Hz refresh rate (or mode 0 if none). 4K TVs list 3840x2160 and
         * 4096x2160 first; scanning those out on the Pi 4 costs fillrate for nothing, so modes larger than
         * 1920x1080 are skipped unless SR_NO_DISPLAY_CAP=1 (or SR_VK_WIDTH/HEIGHT ask for one). */
        const char* nc = getenv("SR_NO_DISPLAY_CAP");
        int cap = !(nc && atoi(nc));
        uint64_t best_area = 0;
        uint32_t best_rr = 0;
        for (uint32_t i = 0; i < nm; i++) {
            VkExtent2D r = modes[i].parameters.visibleRegion;
            uint32_t rr = modes[i].parameters.refreshRate;
            uint64_t area = (uint64_t)r.width * r.height;
            if (cap && (r.width > 1920u || r.height > 1080u)) continue;
            if (rr >= 59000u && (area > best_area || (area == best_area && rr > best_rr))) {
                best = i; best_area = area; best_rr = rr;
            }
        }
    }
    VkDisplayModePropertiesKHR chosen = modes[best];
    free(modes);

    uint32_t np = 0;
    pGetPlanes(g_pd, &np, NULL);
    VkDisplayPlanePropertiesKHR* planes = calloc(np ? np : 1, sizeof *planes);
    pGetPlanes(g_pd, &np, planes);
    uint32_t plane_idx = UINT32_MAX, stack_idx = 0;
    for (uint32_t p = 0; p < np && plane_idx == UINT32_MAX; p++) {
        if (planes[p].currentDisplay != VK_NULL_HANDLE && planes[p].currentDisplay != disp) continue;
        uint32_t nsd = 0;
        pGetPlaneDisplays(g_pd, p, &nsd, NULL);
        VkDisplayKHR* sds = calloc(nsd ? nsd : 1, sizeof *sds);
        pGetPlaneDisplays(g_pd, p, &nsd, sds);
        for (uint32_t k = 0; k < nsd; k++) {
            if (sds[k] == disp) { plane_idx = p; stack_idx = planes[p].currentStackIndex; break; }
        }
        free(sds);
    }
    free(planes);
    if (plane_idx == UINT32_MAX) { rt_log("[vk] no compatible display plane"); return 0; }

    VkDisplaySurfaceCreateInfoKHR ci = {
        VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR, NULL, 0,
        chosen.displayMode, plane_idx, stack_idx,
        VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, 1.0f,
        VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR,
        chosen.parameters.visibleRegion
    };
    VkResult rc = pCreateDispSurf(g_inst, &ci, NULL, &g_surf);
    if (rc != VK_SUCCESS) { rt_log("[vk] vkCreateDisplayPlaneSurfaceKHR failed: %d", (int)rc); return 0; }
    g_disp_w = chosen.parameters.visibleRegion.width;
    g_disp_h = chosen.parameters.visibleRegion.height;
    rt_log("[vk] direct display \"%s\": %ux%u @ %.2f Hz (plane %u)",
           disps[di].displayName ? disps[di].displayName : "HDMI",
           g_disp_w, g_disp_h, chosen.parameters.refreshRate / 1000.0, plane_idx);
    return 1;
}
#endif

static void drawable_size(int* w, int* h) {
#ifdef __SWITCH2__
    u32 width = 0, height = 0;
    nwindowGetDimensions(nwindowGetDefault(), &width, &height);
    *w = (int)width; *h = (int)height;
#elif defined(SR_LINUX_VK)
    if (g_vk_mode != VK_MODE_SDL) { *w = (int)g_disp_w; *h = (int)g_disp_h; return; }
    SDL_Vulkan_GetDrawableSize(g_win, w, h);
#else
    SDL_Vulkan_GetDrawableSize(g_win, w, h);
#endif
}

static int surface_create(void) {
#ifdef __SWITCH2__
    switch2_checkpoint("BEGIN_VULKAN_NATIVE_SURFACE");
    VkViSurfaceCreateInfoNN info = {.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN, .window = nwindowGetDefault()};
    VkResult rc = vkCreateViSurfaceNN(g_inst, &info, NULL, &g_surf);
    rt_log("[switch2] native surface rc=%d", rc);
    return rc == VK_SUCCESS;
#elif defined(SR_LINUX_VK)
    if (g_vk_mode == VK_MODE_HEADLESS || g_vk_mode == VK_MODE_KMS) return linux_create_headless_surface();
    if (g_vk_mode == VK_MODE_DISPLAY) return linux_create_display_surface();
    return SDL_Vulkan_CreateSurface(g_win, g_inst, &g_surf);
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
/* SR_VK_DRAWDUMP=n (diagnostic, off by default): in the n-th race frame, a precise occlusion query around each
 * GX draw; after its fence, one [dd] line per draw (pipeline key, TEV stages, textures, fog, samples passed) */
#define DD_MAX 4096
typedef struct { uint64_t key, fmts; uint32_t draw, merged, nidx, st, ntex, pass, fsel, sc; } DDRec;
static DDRec g_dd[DD_MAX];
static VkQueryPool g_dd_pool;
static int g_dd_target = -2, g_dd_slot = -1;
static uint32_t g_dd_n, g_dd_race;
static unsigned g_fr_binds, g_binds_sum;  /* GX pipeline switches this frame, and summed for the report */
static uint64_t g_last_gpu_ns;  /* the last measured frame's GPU time (for the [hitch] line) */
#if defined(__SWITCH2__) || defined(SR_LINUX_VK)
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
#ifdef SR_LINUX_VK
/* Zero-copy vertices: a frame's vertex array is a region of a GPU buffer, which the decoder fills in place
 * (gx_render.c decode_many: L1 batches, one sequential copy each, as the mapping is write-combined), instead
 * of a heap array copied into the slot at copy-in (~36k x 160 B a frame: 6-9 ms of the render thread on the Pi 4,
 * and four passes over DRAM where one is left). A region is attached to a frame when the game takes it, in
 * flight from the frame's submission until its slot's fence, then free; with none free a frame keeps a heap
 * array (copied as before). A frame past the region's size moves to the heap (gx_render.c grow). After a
 * device loss the regions stay mapped (frames may still point into them) and the copy path is used from then
 * on. SR_NO_VZEROCOPY=1: the heap arrays and the copy, as before. */
#define VZ_N 4
#define VZ_BYTES (SLOT_VTX / 2 / sizeof(GxVertex) * sizeof(GxVertex))
static VkBuffer g_vz_buf;
static VkDeviceMemory g_vz_mem;
static uint8_t* g_vz_map;                 /* this device's regions; NULL: off */
static uint8_t* _Atomic g_vz_lo;          /* the range ever mapped (kept after a device loss) */
static uint8_t* g_vz_hi;
static _Atomic int g_vz_state[VZ_N];      /* -1 free, 0 attached to a frame, 1 + slot: in flight on that slot */
static uint32_t g_vz_frames, g_vz_heap;   /* frames drawn from a region / from a heap array (300-frame report) */

int render_vk_vz_owns(const void* p) {
    uint8_t* lo = atomic_load_explicit(&g_vz_lo, memory_order_acquire);
    return lo && (const uint8_t*)p >= lo && (const uint8_t*)p < g_vz_hi;
}
static int vz_region(const void* p) { return (int)(((const uint8_t*)p - atomic_load(&g_vz_lo)) / VZ_BYTES); }

/* gx_render.c grow: the frame outgrew its region (all its decodes finished): the vertices move to the heap */
void* render_vk_vz_spill(void* p, size_t bytes) {
    void* h = malloc(bytes ? bytes : 1);
    if (!h) rt_fatal("out of memory (frame)");
    memcpy(h, p, bytes);
    int r = vz_region(p), att = 0;
    atomic_compare_exchange_strong(&g_vz_state[r], &att, -1);
    rt_log("[vk] frame outgrew its vertex region (%zu bytes): heap array from here on", bytes);
    return h;
}

/* render_take_free_frame (frame queue lock held): a free region for the frame's vertices */
static void vz_attach(GxFrame* f) {
    if (render_vk_vz_owns(f->verts)) {
        if (g_vz_map && atomic_load(&g_vz_state[vz_region(f->verts)]) == 0) return;  /* still its own */
        f->verts = NULL;  /* a region of a lost device, or one in flight: not the frame's any more */
        f->cap_verts = 0;
    }
    if (!g_vz_map) return;
    for (int r = 0; r < VZ_N; r++) {
        int fr = -1;
        if (atomic_compare_exchange_strong(&g_vz_state[r], &fr, 0)) {
            free(f->verts);
            f->verts = (GxVertex*)(g_vz_map + (size_t)r * VZ_BYTES);
            f->cap_verts = (uint32_t)(VZ_BYTES / sizeof(GxVertex));
            return;
        }
    }
}

/* the frame went back to the free list: a region in flight is not its own any more */
static void vz_detach(GxFrame* f) {
    if (g_vz_map && render_vk_vz_owns(f->verts) && atomic_load(&g_vz_state[vz_region(f->verts)]) > 0) {
        f->verts = NULL;
        f->cap_verts = 0;
    }
}

/* slot_reclaim: the GPU is done with the slot's frame, and so with its region */
static void vz_release(unsigned slot) {
    if (!g_vz_map) return;
    for (int r = 0; r < VZ_N; r++) {
        int s = 1 + (int)slot;
        atomic_compare_exchange_strong(&g_vz_state[r], &s, -1);
    }
}
#endif
static VkCommandPool g_cpool;
static VkCommandBuffer g_cb[2];
static VkCommandBuffer g_cmd;  /* this frame's */
static VkFence g_fence[2];
static int g_fenced[2];
static VkSemaphore g_acq[2];
static VkDescriptorPool g_dpool_static;
/* without push descriptors (V3DV): per slot, a chain of small texture-descriptor pools. V3DV's
 * vkResetDescriptorPool zeroes the pool's whole host memory, in proportion to maxSets: one pool of
 * 16384 sets cost 2-5 ms a frame on the render thread for the ~30-110 sets a frame uses. Small pools,
 * the next one made when one fills, and only the ones used this frame reset. SR_NO_DPOOLCHAIN=1: the
 * single big pool, as before. */
#define DPOOL_SETS 256
#define DPOOL_MAX 64  /* 64 x 256 = 16384 sets a slot, the single pool's size */
static VkDescriptorPool g_dpool_frame[2][DPOOL_MAX];
static uint32_t g_dpool_n[2], g_dpool_cur[2];
static int g_dpool_big = -1;
static VkDescriptorSet g_ubo_set[2];
static unsigned g_slot;
static int* g_retired[2];
static uint32_t g_nretired[2];
static uint32_t g_stage_off;

/* ---- layouts, shaders, pipelines ---- */
static VkDescriptorSetLayout g_dsl_ubo, g_dsl_tex, g_dsl_one;
static VkPipelineLayout g_pl_gx, g_pl_quad;
static VkShaderModule g_sm_vs, g_sm_vs_2d, g_sm_vs_lit1_diff, g_sm_vs_lit1, g_sm_vs_lit2_2t, g_sm_vs_lit2_full, g_sm_vs_unlit;
static VkShaderModule g_sm_fs, g_sm_fs_ind, g_sm_fs_single, g_sm_fs_ind_single, g_sm_qvs, g_sm_tex, g_sm_fill, g_sm_touch;
static VkShaderModule g_sm_fs_alpha, g_sm_fs_ind_alpha;
static VkShaderModule g_sm_bright, g_sm_blur, g_sm_grade, g_sm_easu, g_sm_rcas;  /* picture options */
/* Specialized fragment shaders (as on the Switch): one per recorded state key, with the TEV setup folded
 * into constants. A GX pipeline key carries SPEC_FLAG and the low 18 bits of the state's key hash in
 * bits 36-53, LIN_FOG_FLAG in bit 54, SINGLE_SRC_FLAG in bit 55, NO_FOG_FLAG in bit 56, and 3-bit VS variant in bits 57-59. */
#define SPEC_FLAG (1ull << 60)
#define SPEC_SHIFT 36
#define SPEC_TAG_MASK 0x3FFFFu
#define LIN_FOG_FLAG (1ull << 54)
#define SINGLE_SRC_FLAG (1ull << 55)
#define NO_FOG_FLAG (1ull << 56)
#define VS_SHIFT 57
#define ALPHA_PASS_FLAG (1ull << 61)
#define CONST_ALPHA_FLAG (1ull << 62)
static VkShaderModule g_spec_sm[GX_SPEC_COUNT > 0 ? GX_SPEC_COUNT : 1];
static VkShaderModule g_spec_nofog_sm[GX_SPEC_COUNT > 0 ? GX_SPEC_COUNT : 1];
static VkShaderModule g_spec_single_sm[GX_SPEC_COUNT > 0 ? GX_SPEC_COUNT : 1];
static VkShaderModule g_spec_single_nofog_sm[GX_SPEC_COUNT > 0 ? GX_SPEC_COUNT : 1];
static VkShaderModule g_spec_single_linfog_sm[GX_SPEC_COUNT > 0 ? GX_SPEC_COUNT : 1];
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
static uint64_t g_ph_in, g_ph_rec, g_ph_sub, g_ph_pres, g_ph_acq, g_ph_wait;
/* copy-in split over the same frames: descriptor pool reset, vertices+indices, XF images, register blocks,
 * textures; and the amounts (texture sets made, vertices, XF images, register blocks) */
static uint64_t g_ci_dpool, g_ci_vtx, g_ci_xf, g_ci_ubo, g_ci_tex, g_ci_nds, g_ci_nv, g_ci_nx, g_ci_nu;
/* GPU time per frame: a timestamp at the start and the end of each slot's command buffer */
static VkQueryPool g_qpool;
static int g_ts_written[2];
static uint64_t g_gpu_ns_sum, g_gpu_ns_max;
#ifdef SR_LINUX_VK
/* SR_VK_TIMELINE=1 (diagnostic, off by default): V3DV timestamps are CLOCK_MONOTONIC ns, the same clock as
 * platform_now_ns, so each frame's GPU start/end can be put next to the CPU's execute start and submit. Sums over
 * the 300-frame report: GPU idle between frames, the part of it where the frame was not submitted yet, the lag from
 * submit to GPU start, the fence wake-up after the GPU end, and the render thread waiting for the next frame. */
static int g_tl = -1;
static uint64_t g_tl_sub[2], g_tl_prev_end, g_tl_exec_end;
static uint64_t g_tl_idle, g_tl_late, g_tl_lag, g_tl_wake, g_tl_starve, g_tl_period, g_tl_prev_beg;
static int64_t g_tl_skew_min = INT64_MAX;
static unsigned g_tl_n, g_tl_nlate, g_tl_nwake, g_tl_nper;
#endif
static unsigned g_gpu_frames, g_passes, g_passes_sum;
/* SR_GPU_PROF=1 (diagnostic, off by default): a timestamp after each GPU segment, outside render passes,
 * summed per kind over the 300-frame report. On V3DV each timestamp is a CPU job that waits for the queue,
 * so it removes bin/render overlap between jobs: the shares are what to read, not the absolute total. */
enum { PR_START, PR_EFB, PR_TEXCOPY, PR_DISP, PR_POST, PR_TEXBLIT, PR_END, PR_KINDS };
#define PR_MAX 64
#define PR_EFB_ORD 6  /* EFB passes split by their order in the frame */
static const char* const k_pr_name[PR_KINDS] = {"start", "efb", "texcopy", "disp", "post", "texblit", "end"};
static VkQueryPool g_ppool;
static int g_prof = -1, g_prof_hold;
static uint32_t g_pr_n[2];
static uint8_t g_pr_lab[2][PR_MAX];
static unsigned g_pr_efb_ord;
static uint64_t g_pr_ns[PR_KINDS], g_pr_efb_ns[PR_EFB_ORD], g_pr_tot_ns;
static unsigned g_pr_cnt[PR_KINDS], g_pr_efb_cnt[PR_EFB_ORD], g_pr_frames;
static unsigned g_fr_pipe_n, g_fr_img_n;
static VkSampler g_samp[36], g_samp_lin, g_samp_near;

/* ---- images ---- */
typedef struct VkImg {
    VkImage img;
    VkImageView view;
    VkImageView view_a1;  /* RGB565 copy target: alpha swizzled to 1.0 (avoids extra alpha-fill render pass) */
    VkImageLayout layout;
    VkDeviceMemory mem;  /* own memory (images outside the pool), else VK_NULL_HANDLE */
    uint32_t off, size, w, h;
    int live;
    int force_a1;
    uint32_t gen;
    uint32_t levels;  /* mip levels of the image and its views (1 = no mips) */
    int pad_src1;  /* COPYPAD: id + 1 of the EFB copy whose picture the EFB copy wrote into this padded texture's corner */
    int stale_in1; /* COPYPAD: id + 1 of the padded texture holding this copy's picture (this image was not written) */
    int partner1;  /* COPYPAD: id + 1 of the padded texture the last 1:1 GXC_TEXBLIT from this copy texture wrote */
} VkImg;
static VkDeviceMemory g_pool_mem;
static uint32_t g_pool_type = UINT32_MAX;
static VkImg g_efb, g_depth, g_ov, g_dummy, g_icons;
static VkImg* g_tex;
static int g_tex_cap;
static unsigned g_ov_version = ~0u;
static int g_ov_box[4];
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
static void legacy_forget_view(VkImageView view) {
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

static VkResult dpool_new(uint32_t sets, VkDescriptorPool* out) {
    VkDescriptorPoolSize ts = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8 * sets};
    VkDescriptorPoolCreateInfo ci = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, sets, 1, &ts};
    return vkCreateDescriptorPool(g_dev, &ci, NULL, out);
}

/* a set from this slot's pools, for this frame only; VK_NULL_HANDLE when every pool is full */
static VkDescriptorSet dset_alloc(VkDescriptorSetLayout layout) {
    for (;;) {
        uint32_t c = g_dpool_cur[g_slot];
        if (c >= g_dpool_n[g_slot]) {
            if (g_dpool_big || c >= DPOOL_MAX || dpool_new(DPOOL_SETS, &g_dpool_frame[g_slot][c]) != VK_SUCCESS)
                return VK_NULL_HANDLE;
            g_dpool_n[g_slot] = c + 1;
        }
        VkDescriptorSet set;
        VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, g_dpool_frame[g_slot][c], 1, &layout};
        VkResult r = vkAllocateDescriptorSets(g_dev, &ai, &set);
        if (r == VK_SUCCESS) return set;
        if (r != VK_ERROR_OUT_OF_POOL_MEMORY && r != VK_ERROR_FRAGMENTED_POOL) return VK_NULL_HANDLE;
        g_dpool_cur[g_slot] = c + 1;
    }
}

/* the start of a frame: the pools this slot used last time, emptied */
static void dpool_reset(void) {
    for (uint32_t i = 0; i <= g_dpool_cur[g_slot] && i < g_dpool_n[g_slot]; i++)
        vkResetDescriptorPool(g_dev, g_dpool_frame[g_slot][i], 0);
    g_dpool_cur[g_slot] = 0;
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
                              VK_QUEUE_FAMILY_IGNORED, img, {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, 1}};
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

static void image_make_lv(VkImg* t, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage, int in_pool,
                          uint32_t levels) {
    uint64_t t0 = platform_now_ns();
    memset(t, 0, sizeof *t);
    VkImageFormatProperties fp;
    VkResult supported = vkGetPhysicalDeviceImageFormatProperties(g_pd, fmt, VK_IMAGE_TYPE_2D,
                                                                  VK_IMAGE_TILING_OPTIMAL, usage, 0, &fp);
    if (supported != VK_SUCCESS || w > fp.maxExtent.width || h > fp.maxExtent.height)
        rt_fatal("[vk] unsupported image: format %d usage %X extent %ux%u (result %d)", fmt, usage, w, h, supported);
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, fmt, {w, h, 1}, levels, 1,
                            VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, usage, VK_SHARING_MODE_EXCLUSIVE, 0, NULL,
                            VK_IMAGE_LAYOUT_UNDEFINED};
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
                                {0, 0, 0, 0}, {aspect, 0, levels, 0, 1}};
    VKC(vkCreateImageView(g_dev, &vi, NULL, &t->view));
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->w = w;
    t->h = h;
    t->levels = levels;
    t->live = 1;
    t->gen = 0xFFFFFFFFu;
    g_fr_img_ns += platform_now_ns() - t0;
    g_fr_img_n++;
}
static void image_make(VkImg* t, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage, int in_pool) {
    image_make_lv(t, w, h, fmt, usage, in_pool, 1);
}

static VkImageView img_view_a1(VkImg* t) {
    if (!t->view_a1) {
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, t->img, VK_IMAGE_VIEW_TYPE_2D,
                                    VK_FORMAT_R8G8B8A8_UNORM,
                                    {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                                     VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_ONE},
                                    {VK_IMAGE_ASPECT_COLOR_BIT, 0, t->levels ? t->levels : 1, 0, 1}};
        VKC(vkCreateImageView(g_dev, &vi, NULL, &t->view_a1));
    }
    return t->view_a1;
}

static void image_free(VkImg* t) {
    if (!t->live) return;
    legacy_forget_view(t->view);
    vkDestroyImageView(g_dev, t->view, NULL);
    if (t->view_a1) vkDestroyImageView(g_dev, t->view_a1, NULL);
    vkDestroyImage(g_dev, t->img, NULL);
    if (t->mem) vkFreeMemory(g_dev, t->mem, NULL);
    else pool_free(t->off, t->size);
    t->view_a1 = VK_NULL_HANDLE;
    t->force_a1 = 0;
    t->pad_src1 = t->stale_in1 = t->partner1 = 0;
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

/* gx_texture.c bc1_convert: CMPR textures stay compressed when the device samples BC1 with linear filtering (V3DV
 * does, without textureCompressionBC); set once at init, before any texture is decoded */
static int g_bc1_ok;
int vk_tex_bc1_ok(void) { return g_bc1_ok; }
static unsigned g_up_n[2], g_up_n_logged;  /* uploads of decoded textures: [0] RGBA, [1] BC1 */
static unsigned long long g_up_kb[2];

/* texture `id` exists and holds its current pixels; outside rendering (uploads are transfer commands) */
static VkImg* tex_prepare(int id) {
    GxTexture* gt = gx_texture_get(id);
    if (!gt) return NULL;
    VkImg* t = tex_slot(id);
    float cs = settings_internal_scale();
    uint32_t w = gt->is_copy ? (uint32_t)(gt->width * cs + 0.5f) : gt->width;
    uint32_t h = gt->is_copy ? (uint32_t)(gt->height * cs + 0.5f) : gt->height;
    if (!w) w = 1;
    if (!h) h = 1;
    uint32_t levels = 1;
#ifdef SR_LINUX_VK
    if (!gt->is_copy && gt->levels > 1 && gt->levels <= 16) levels = gt->levels;  /* gx_texture.c mip_levels */
#endif
    int bc1 = !gt->is_copy && gt->bc1;  /* SBC: rgba holds BC1 blocks */
    if (!t->live)
        image_make_lv(t, w, h, bc1 ? VK_FORMAT_BC1_RGBA_UNORM_BLOCK : VK_FORMAT_R8G8B8A8_UNORM,
                      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                          (gt->is_copy ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0), 1, levels);
    if (!gt->is_copy && t->gen != gt->gen) {
        VkBufferImageCopy r[16];
        uint32_t bytes = 0;
        for (uint32_t l = 0; l < levels; l++) {  /* each level right after the previous one in rgba and in staging */
            uint32_t lw = gt->width >> l ? gt->width >> l : 1, lh = gt->height >> l ? gt->height >> l : 1;
            r[l] = (VkBufferImageCopy){OFF_STAGE + g_stage_off + bytes, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, {0, 0, 0}, {lw, lh, 1}};
            bytes += bc1 ? ((lw + 3) / 4) * ((lh + 3) / 4) * 8 : lw * lh * 4;
        }
        if (g_stage_off + bytes > SLOT_STAGE) return t;  /* staging full this frame: next frame */
        memcpy(g_smap[g_slot] + OFF_STAGE + g_stage_off, gt->rgba, bytes);
        to_layout(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdCopyBufferToImage(g_cmd, g_sbuf[g_slot], t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, r);
        g_stage_off = (g_stage_off + bytes + 255) & ~255u;
        g_up_n[bc1]++;
        g_up_kb[bc1] += bytes >> 10;
        t->force_a1 = 0;
        t->gen = gt->gen;
    }
    if (t->layout == VK_IMAGE_LAYOUT_UNDEFINED || t->layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        to_layout(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return t;
}

/* ---------------------------------------------------------------- pipelines */
enum { TGT_EFB, TGT_TEX, TGT_SWAP };
/* new kinds go at the end: the pipeline-key files of earlier runs stay valid */
enum { Q_TEX_OPAQUE, Q_TEX_OVER, Q_FILL, Q_TOUCH, Q_BRIGHT, Q_BLUR, Q_SCREEN, Q_GRADE, Q_EASU, Q_RCAS };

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

#ifdef SR_LINUX_VK
/* vertex specialization constant 0 (gx.vert VS_TEX01): the 2-coordinate variants read only TEX0/TEX1, so V3D
 * fetches 48 fewer bytes a vertex (it runs the vertex shader again for each tile a primitive touches);
 * vs_variant_bits sends states whose texgens read TEX2-7 to the full variants. SR_NO_VSTEX01=1 turns it off. */
static int vs_tex01_on(void) {
    static int on = -1;
    if (on < 0) on = !(getenv("SR_NO_VSTEX01") && atoi(getenv("SR_NO_VSTEX01")) > 0);
    return on;
}
/* VS1SPEC: variant 7 is the 2D variant (1) with vertex specialization constant 1 (gx.vert VS_FAST1) for the
 * state of ~90% of its race indices: perspective, one colour channel, one texgen = TEX0 times a 2x4 matrix
 * (XF 0x40 bits 1-11 = 0x140: source row 5, regular, ST, AB11 0), no aspect or FOV scaling. Its uniform branches
 * become constants (render VS 326 instructions, binning 143). Same arithmetic: same picture.
 * SR_NO_VS1SPEC=1 turns it off. */
static int vs1spec_on(void) {
    static int on = -1;
    if (on < 0) {
        on = !(getenv("SR_NO_VS1SPEC") && atoi(getenv("SR_NO_VS1SPEC")) > 0);
        if (!on) rt_log("[vk] SR_NO_VS1SPEC: the 2D vertex shader keeps its state branches");
    }
    return on;
}
static _Thread_local int g_vs1_next;  /* the next pipe_build on this thread is the 2D variant with VS_FAST1 (gx_pipe_make; prewarm runs on its own thread) */
static int vs1_fast(const GxUniforms* u) {
    const uint32_t* x = u->xfr;
    float ac, fs;
    memcpy(&ac, &x[0x7C], 4);
    memcpy(&fs, &x[0x7D], 4);
    return vs1spec_on() && x[0x26] == 0u && (x[0x09] & 3u) == 1u && (x[0x3F] & 15u) == 1u &&
           ((x[0x40] >> 1) & 0x7FFu) == 0x140u && !(ac > 1.0f) && !(fs > 0.0f && fs != 1.0f);
}
#endif

static VkPipeline pipe_build(VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, int gx_vertices,
                             VkPrimitiveTopology topo, const VkPipelineColorBlendAttachmentState* blend,
                             const VkPipelineDepthStencilStateCreateInfo* ds, VkCullModeFlags cull, int target) {
    VkPipelineShaderStageCreateInfo st[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", NULL},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", NULL}};
#ifdef SR_LINUX_VK
    /* fragment specialization constant 0 (gx.frag UNIT_SKIP): leave out clamps of values already in [0,1].
     * SR_NO_UNITCLAMP=1 turns it off. Shaders without the constant ignore it. */
    /* constant 1 (gx.frag RAS_SKIP): no clamp of the raster colour either; SR_NO_RASCLAMP=1 turns it off. */
    /* constant 2 (gx.frag ATEST_FAST): the alpha test as a direct fail compare; SR_NO_ATEST=1 turns it off. */
    static VkBool32 unit_skip[3] = {2, 2, 2};
    if (unit_skip[0] == 2) {
        unit_skip[0] = !(getenv("SR_NO_UNITCLAMP") && atoi(getenv("SR_NO_UNITCLAMP")));
        unit_skip[1] = unit_skip[0] && !(getenv("SR_NO_RASCLAMP") && atoi(getenv("SR_NO_RASCLAMP")));
        unit_skip[2] = !(getenv("SR_NO_ATEST") && atoi(getenv("SR_NO_ATEST")));
    }
    static const VkSpecializationMapEntry unit_entry[3] = {
        {0, 0, sizeof(VkBool32)}, {1, sizeof(VkBool32), sizeof(VkBool32)}, {2, 2 * sizeof(VkBool32), sizeof(VkBool32)}};
    VkSpecializationInfo unit_spec = {3, unit_entry, sizeof(unit_skip), unit_skip};
    st[1].pSpecializationInfo = &unit_spec;
    VkBool32 vs_const[2] = {(VkBool32)vs_tex01_on(), (VkBool32)(g_vs1_next != 0)};  /* gx.vert VS_TEX01, VS_FAST1 */
    g_vs1_next = 0;
    static const VkSpecializationMapEntry vs_entry[2] = {{0, 0, sizeof(VkBool32)}, {1, sizeof(VkBool32), sizeof(VkBool32)}};
    VkSpecializationInfo vs_spec = {2, vs_entry, sizeof vs_const, vs_const};
    st[0].pSpecializationInfo = &vs_spec;
#else
#endif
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

static VkBlendFactor src1_ok_ex(VkBlendFactor f, int force_single) {
    if (g_dual_src && !force_single) return f;
    if (f == VK_BLEND_FACTOR_SRC1_ALPHA) return VK_BLEND_FACTOR_SRC_ALPHA;
    if (f == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA) return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    return f;
}

/* the pipeline for a GX state: key bits (see gx_pipe) */
static VkPipeline gx_pipe_make(uint64_t key) {
    int alpha_pass = (key & ALPHA_PASS_FLAG) != 0;
    int single_src = (!g_dual_src) || ((key & SINGLE_SRC_FLAG) != 0 && !alpha_pass);
#ifdef SR_LINUX_VK
    if (alpha_pass) single_src = 1;  /* alpha-only dual-source draws (see the draw loop): RGB masked, no SRC1 */
#endif
    int ind = key & 1, blend_on = (key >> 1) & 1, revsub = (key >> 2) & 1;
    VkPipelineColorBlendAttachmentState b = {0};
    b.blendEnable = blend_on;
    b.srcColorBlendFactor = src1_ok_ex((VkBlendFactor)((key >> 3) & 31), single_src);
    b.dstColorBlendFactor = src1_ok_ex((VkBlendFactor)((key >> 8) & 31), single_src);
    b.srcAlphaBlendFactor = src1_ok_ex((VkBlendFactor)((key >> 13) & 31), single_src);
    b.dstAlphaBlendFactor = src1_ok_ex((VkBlendFactor)((key >> 18) & 31), single_src);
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
    VkShaderModule vs = g_sm_vs;
    uint32_t vsv = (uint32_t)((key >> VS_SHIFT) & 7u);
    if (vsv == 1u && g_sm_vs_2d) vs = g_sm_vs_2d;
#ifdef SR_LINUX_VK
    else if (vsv == 7u && g_sm_vs_2d) vs = g_sm_vs_2d;  /* VS1SPEC: the 2D variant with VS_FAST1 */
#endif
    else if (vsv == 2u && g_sm_vs_lit1_diff) vs = g_sm_vs_lit1_diff;
    else if (vsv == 3u && g_sm_vs_lit1) vs = g_sm_vs_lit1;
    else if (vsv == 4u && g_sm_vs_lit2_2t) vs = g_sm_vs_lit2_2t;
    else if (vsv == 5u && g_sm_vs_lit2_full) vs = g_sm_vs_lit2_full;
    else if (vsv == 6u && g_sm_vs_unlit) vs = g_sm_vs_unlit;
    VkShaderModule fs = alpha_pass ? (ind ? g_sm_fs_ind_alpha : g_sm_fs_alpha)
                      : single_src ? (ind ? g_sm_fs_ind_single : g_sm_fs_single)
                      : (ind ? g_sm_fs_ind : g_sm_fs);
    if (key & SPEC_FLAG) {  /* a key from an older table that no longer matches keeps the ubershader */
        uint32_t tag = (uint32_t)(key >> SPEC_SHIFT) & SPEC_TAG_MASK;
        int nofog = (key & NO_FOG_FLAG) != 0 && !alpha_pass;
        int linfog = (key & LIN_FOG_FLAG) != 0 && !alpha_pass;
        for (int i = 0; i < GX_SPEC_COUNT; i++)
            if ((uint32_t)(k_spec_keys[i] & SPEC_TAG_MASK) == tag && g_spec_sm[i]) {
                if (alpha_pass) fs = g_spec_alpha_sm[i];
                else if (single_src)
                    fs = (nofog && g_spec_single_nofog_sm[i]) ? g_spec_single_nofog_sm[i]
                       : (linfog && g_spec_single_linfog_sm[i]) ? g_spec_single_linfog_sm[i]
                       : (g_spec_single_sm[i] ? g_spec_single_sm[i] : g_spec_sm[i]);
                else
                    fs = (nofog && g_spec_nofog_sm[i]) ? g_spec_nofog_sm[i] : g_spec_sm[i];
                break;
            }
    }
#ifdef SR_LINUX_VK
    g_vs1_next = vsv == 7u && vs == g_sm_vs_2d;
#endif
    return pipe_build(vs, fs, g_pl_gx, 1, topo, &b, &ds, cull, TGT_EFB);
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
                      : kind == Q_EASU ? g_sm_easu : kind == Q_RCAS ? g_sm_rcas : g_sm_tex;
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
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
#ifndef __SWITCH2__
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
static void prewarm_stop(void) {
    g_pw_cancel = 1;
#ifdef __SWITCH2__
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

static uint64_t* g_pw_keys;  /* the helper's own copy of the recorded keys */
static uint32_t g_pw_nkeys;

static int prewarm_thread(void* arg) {
    (void)arg;
    rt_thread_lower_priority();
    uint64_t t0 = platform_now_ns();
    uint32_t n = 0;
    for (uint32_t i = 0; i < g_pw_nkeys; i++) {
        if (g_pw_cancel) break;  /* finish the current driver call, never destroy its device underneath it */
#ifdef __SWITCH2__
        if (switch2_stopping()) break;
#endif
        uint64_t key = g_pw_keys[i];
        if ((key >> 63) && ((key >> 4) & 15) == TGT_SWAP && g_swap_fmt == VK_FORMAT_UNDEFINED) continue;
        VkPipeline p = pipe_make(key);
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
    rt_log("[vk] prewarm: %u of %u recorded pipelines built in %.0f ms", n, g_pw_nkeys, (platform_now_ns() - t0) / 1e6);
    free(g_pw_keys);
    g_pw_running = 0;
    return 0;
}

static void prewarm_launch(void) {
    g_pw_cancel = 0;
    g_pw_running = 1;
#ifdef __SWITCH2__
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
    if (g_mali_safe && g_nkeys) {
        rt_log("[vk] prewarm: off (Mali safe mode), %u recorded pipelines are made when first drawn", g_nkeys);
        return;
    }
    if (!g_nkeys) {
        rt_log("[vk] prewarm: no recorded pipelines yet");
        return;
    }
    g_pw_nkeys = g_nkeys;
    g_pw_keys = malloc(g_nkeys * sizeof *g_pw_keys);
    memcpy(g_pw_keys, g_keys, g_nkeys * sizeof *g_pw_keys);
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

#ifdef SR_RPI4
#include "rpi4_pcsave.h"  /* the periodic save read and written on a helper thread (SR_NO_PCASYNC=1: as below) */
#include "rpi4_syspin.h"  /* SDL_Init with the calling thread on cpu0 for a moment (render_start) */
#endif

static void pcache_save(int force) {
#ifdef SR_RPI4
    if (rpi4_pcsave(force)) return;
#endif
    uint64_t now = platform_now_ns();
    if (!force && now - g_pcache_saved_ns < 10000000000ull) return;
    keys_save();
    if (g_mali_safe) return;  /* ARM Mali safe mode: no pipeline cache file (#42) */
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
#ifdef SR_LINUX_VK
static VkImg g_hl_img[2];
/* VK_MODE_KMS: 3 screen buffers of the display device (on screen, pending flip, being drawn), each with an overlay
 * buffer (the FPS counter / overlay box, CPU-written, on the overlay plane) */
static KmsBuf g_kms_buf[3], g_kms_ovb[3];
static VkImg g_kms_img[3];
static unsigned g_kms_ov_ver[3];
static int g_kms_ov_box[3][4];
static int g_kms_front = -1, g_kms_pend = -1;
static int g_kms_scale = 1;        /* SR_KMS_FULL=1: KMS presentation, the GPU still scales (A/B) */
static int g_kms_scaled;           /* this frame: the picture at its own size, scaled by the display controller */
static int g_kms_force_full;       /* a menu screenshot waits for a full frame */
static int g_kms_ov_use;
static KmsLayer g_kms_pic, g_kms_ovl;
static unsigned g_kms_n[3];        /* presents: scaled, full, with the overlay plane */
static VkSemaphore g_kms_sem[2];   /* signalled by the frame's submit, exported as the flip's IN_FENCE_FD */
/* The flips run on a thread of their own (as Mesa's WSI): the render thread hands over a finished frame and goes on
 * with the next one; the thread waits for the previous flip and commits at once. A buffer is busy from acquire
 * until a later buffer has replaced it on screen; acquire waits only when all 3 are busy (as the FIFO swapchain). */
typedef struct KmsItem { int valid, idx, fd, scaled, has_ov; KmsLayer pic, ov; } KmsItem;
static mtx_t g_kq_lock;
static cnd_t g_kq_cv;
static thrd_t g_kq_thr;
static int g_kq_started, g_kq_working;
static int g_kq_busy[3];
static KmsItem g_kq;
static PFN_vkGetMemoryFdPropertiesKHR p_get_mem_fd_props;
static PFN_vkGetSemaphoreFdKHR p_get_sem_fd;

static void kms_device_setup(void) {
    p_get_mem_fd_props = (PFN_vkGetMemoryFdPropertiesKHR)vkGetDeviceProcAddr(g_dev, "vkGetMemoryFdPropertiesKHR");
    p_get_sem_fd = (PFN_vkGetSemaphoreFdKHR)vkGetDeviceProcAddr(g_dev, "vkGetSemaphoreFdKHR");
    if (!p_get_mem_fd_props) rt_fatal("[kms] vkGetMemoryFdPropertiesKHR missing (SR_NO_KMSSCALE=1: VK_KHR_display)");
    VkPhysicalDeviceExternalSemaphoreInfo qi = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO, NULL,
                                                VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
    VkExternalSemaphoreProperties ep = {VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
    vkGetPhysicalDeviceExternalSemaphoreProperties(g_pd, &qi, &ep);
    int ok = p_get_sem_fd && (ep.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT);
    for (int i = 0; i < 2; i++) {
        g_kms_sem[i] = VK_NULL_HANDLE;
        if (!ok) continue;
        VkExportSemaphoreCreateInfo es = {VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO, NULL, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
        VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &es};
        if (vkCreateSemaphore(g_dev, &si, NULL, &g_kms_sem[i]) != VK_SUCCESS) g_kms_sem[i] = VK_NULL_HANDLE;
    }
    rt_log("[kms] flips wait for the GPU %s", g_kms_sem[0] ? "in the kernel (sync_file as IN_FENCE_FD)" : "on the CPU (no sync_file export)");
}

static int kms_thread(void* arg) {
    (void)arg;
    rt_thread_pin(2);  /* cpu1 (fifo/io): off the render thread and the audio mixer's core; it mostly sleeps in poll() */
    mtx_lock(&g_kq_lock);
    for (;;) {
        while (!g_kq.valid) cnd_wait(&g_kq_cv, &g_kq_lock);
        KmsItem it = g_kq;
        g_kq.valid = 0;
        g_kq_working = 1;
        mtx_unlock(&g_kq_lock);
        kms_wait_flip();  /* the frame before is on screen: the one before that is free */
        mtx_lock(&g_kq_lock);
        if (g_kms_pend >= 0) {
            if (g_kms_front >= 0) g_kq_busy[g_kms_front] = 0;
            g_kms_front = g_kms_pend;
            g_kms_pend = -1;
            cnd_broadcast(&g_kq_cv);
        }
        int modeset = g_kms.need_modeset;
        mtx_unlock(&g_kq_lock);
        int ok = kms_present(&it.pic, it.has_ov ? &it.ov : NULL, it.fd);
        if (it.fd >= 0) close(it.fd);
        mtx_lock(&g_kq_lock);
        if (!ok) g_kq_busy[it.idx] = 0;  /* not shown */
        else if (modeset) {  /* blocking: on screen now */
            if (g_kms_front >= 0 && g_kms_front != it.idx) g_kq_busy[g_kms_front] = 0;
            g_kms_front = it.idx;
        } else g_kms_pend = it.idx;
        if (ok) {
            g_kms_n[it.scaled ? 0 : 1]++;
            if (it.scaled && it.has_ov) g_kms_n[2]++;
            if ((g_kms_n[0] + g_kms_n[1]) % 3600 == 1)
                rt_log("[kms] presents: %u scaled by the display (%u with the overlay plane), %u full", g_kms_n[0], g_kms_n[2], g_kms_n[1]);
        }
        g_kq_working = 0;
        cnd_broadcast(&g_kq_cv);
    }
    return 0;
}

/* a display buffer as a linear Vulkan image (its dma-buf: Vulkan owns it from here) */
static int kms_import(VkImg* t, KmsBuf* b, int can_read) {
    memset(t, 0, sizeof *t);
    VkExternalMemoryImageCreateInfo ext = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, NULL, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
    VkSubresourceLayout pl = {0, 0, b->pitch, 0, 0};
    VkImageDrmFormatModifierExplicitCreateInfoEXT mod = {VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT, &ext,
                                                         DRM_FORMAT_MOD_LINEAR, 1, &pl};
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &mod, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {b->w, b->h, 1}, 1, 1,
                            VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (can_read ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0),
                            VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED};
    if (vkCreateImage(g_dev, &ci, NULL, &t->img) != VK_SUCCESS) return 0;
    VkMemoryFdPropertiesKHR fp = {VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(g_dev, t->img, &mr);
    uint32_t bits = mr.memoryTypeBits;
    if (p_get_mem_fd_props(g_dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, b->dmabuf, &fp) == VK_SUCCESS) bits &= fp.memoryTypeBits;
    uint32_t type = 0;
    while (type < 32 && !(bits & (1u << type))) type++;
    VkMemoryDedicatedAllocateInfo ded = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, NULL, t->img, VK_NULL_HANDLE};
    VkImportMemoryFdInfoKHR imp = {VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, &ded, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, b->dmabuf};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imp, mr.size, type};
    if (type >= 32 || vkAllocateMemory(g_dev, &ai, NULL, &t->mem) != VK_SUCCESS) {
        vkDestroyImage(g_dev, t->img, NULL);
        memset(t, 0, sizeof *t);
        return 0;
    }
    b->dmabuf = -1;
    VKC(vkBindImageMemory(g_dev, t->img, t->mem, 0));
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, t->img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM,
                                {0, 0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VKC(vkCreateImageView(g_dev, &vi, NULL, &t->view));
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->w = b->w;
    t->h = b->h;
    t->off = UINT32_MAX;
    t->live = 1;
    t->gen = 0xFFFFFFFFu;
    return 1;
}
static void img_destroy(VkImg* t);
#endif
static void swap_destroy(void) {
#ifdef SR_LINUX_VK
    if (g_vk_mode == VK_MODE_HEADLESS) {
        if (!g_nimg) return;
        vkDeviceWaitIdle(g_dev);
        for (int i = 0; i < 2; i++) img_destroy(&g_hl_img[i]);
        g_nimg = 0;
        return;
    }
    if (g_vk_mode == VK_MODE_KMS) {
        if (!g_nimg) return;
        vkDeviceWaitIdle(g_dev);
        if (g_kq_started) {  /* the present thread idle: no frame handed over or in its hands */
            mtx_lock(&g_kq_lock);
            while (g_kq.valid || g_kq_working) cnd_wait(&g_kq_cv, &g_kq_lock);
            mtx_unlock(&g_kq_lock);
        }
        kms_wait_flip();
        memset(g_kq_busy, 0, sizeof g_kq_busy);
        for (int i = 0; i < 3; i++) {
            img_destroy(&g_kms_img[i]);
            kms_buf_destroy(&g_kms_buf[i]);  /* the one on screen too: the plane goes off, the next present sets the mode */
            kms_buf_destroy(&g_kms_ovb[i]);
        }
        g_kms.need_modeset = 1;
        g_kms_front = g_kms_pend = -1;
        g_nimg = 0;
        return;
    }
#endif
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
#ifdef SR_LINUX_VK
    if (g_vk_mode == VK_MODE_HEADLESS) {
        g_swap_fmt = VK_FORMAT_R8G8B8A8_UNORM;
        g_ext = g_img_ext = (VkExtent2D){g_disp_w, g_disp_h};
        g_rot[0] = 1; g_rot[1] = 0; g_rot[2] = 0; g_rot[3] = 1;
        g_swap_can_read = 1;
        g_nimg = 2;
        for (int i = 0; i < 2; i++) {
            image_make(&g_hl_img[i], g_disp_w, g_disp_h, g_swap_fmt,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0);
            g_simg[i] = g_hl_img[i].img;
            g_sview[i] = g_hl_img[i].view;
            g_slayout[i] = VK_IMAGE_LAYOUT_UNDEFINED;
        }
        rt_log("[vk] headless offscreen target %ux%u (2 V3DV images)", g_disp_w, g_disp_h);
        g_swap_bad = 0;
        return 1;
    }
    if (g_vk_mode == VK_MODE_KMS) {
        g_swap_fmt = VK_FORMAT_R8G8B8A8_UNORM;  /* DRM_FORMAT_XBGR8888 */
        g_ext = g_img_ext = (VkExtent2D){g_disp_w, g_disp_h};
        g_rot[0] = 1; g_rot[1] = 0; g_rot[2] = 0; g_rot[3] = 1;
        g_swap_can_read = 1;
        int ov = g_kms.overlay != 0;
        for (int i = 0; i < 3; i++) {
            if (!kms_buf_create(&g_kms_buf[i], g_disp_w, g_disp_h, 0))
                rt_fatal("[kms] no display buffer %ux%u (SR_NO_KMSSCALE=1: VK_KHR_display)", g_disp_w, g_disp_h);
            if (!kms_import(&g_kms_img[i], &g_kms_buf[i], g_swap_can_read)) {
                g_swap_can_read = 0;  /* no screenshots from linear images then */
                if (!kms_import(&g_kms_img[i], &g_kms_buf[i], 0))
                    rt_fatal("[kms] the display buffer cannot be a Vulkan image (SR_NO_KMSSCALE=1: VK_KHR_display)");
            }
            g_simg[i] = g_kms_img[i].img;
            g_sview[i] = g_kms_img[i].view;
            g_slayout[i] = VK_IMAGE_LAYOUT_UNDEFINED;
            if (ov && !kms_buf_create(&g_kms_ovb[i], OVERLAY_W, OVERLAY_H, 1)) ov = 0;
            g_kms_ov_ver[i] = ~0u;
            memset(g_kms_ov_box[i], 0, sizeof g_kms_ov_box[i]);
        }
        if (!ov)
            for (int i = 0; i < 3; i++) kms_buf_destroy(&g_kms_ovb[i]);
        g_nimg = 3;
        g_kms_front = g_kms_pend = -1;
        g_kms.need_modeset = 1;
        memset(g_kq_busy, 0, sizeof g_kq_busy);
        if (!g_kq_started) {
            mtx_init(&g_kq_lock, mtx_plain);
            cnd_init(&g_kq_cv);
            if (thrd_create(&g_kq_thr, kms_thread, NULL) != thrd_success) rt_fatal("[kms] present thread");
            g_kq_started = 1;
        }
        rt_log("[kms] screen %ux%u: 3 display buffers (pitch %u), overlay plane %s, picture %s", g_disp_w, g_disp_h, g_kms_buf[0].pitch,
               ov ? "on" : "off", g_kms_scale ? "at its own size, scaled by the display controller" : "scaled by the GPU (SR_KMS_FULL)");
        g_swap_bad = 0;
        return 1;
    }
#endif
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_pd, g_surf, &caps) != VK_SUCCESS) return 0;
    uint32_t nf = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_pd, g_surf, &nf, NULL);
    VkSurfaceFormatKHR fmts[32];
    if (nf > 32) nf = 32;
    if (nf) vkGetPhysicalDeviceSurfaceFormatsKHR(g_pd, g_surf, &nf, fmts);
#ifdef SR_LINUX_VK
    VkSurfaceFormatKHR fmt = {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
#else
    VkSurfaceFormatKHR fmt = {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
#endif
    if (nf && fmts[0].format != VK_FORMAT_UNDEFINED) {
        fmt = fmts[0];
        for (uint32_t i = 0; i < nf; i++)
            if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM || fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
                fmt = fmts[i];
                break;
            }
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
#ifdef SR_LINUX_VK
    if (g_vk_mode == VK_MODE_HEADLESS) n = caps.minImageCount > 2 ? caps.minImageCount : 2;
    else if (n > 3 && caps.minImageCount <= 3) n = 3;
#endif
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
    VkResult sc_rc = vkCreateSwapchainKHR(g_dev, &ci, NULL, &g_swap);
    if (sc_rc != VK_SUCCESS && g_swap_can_read) {
        g_swap_can_read = 0;
        ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        sc_rc = vkCreateSwapchainKHR(g_dev, &ci, NULL, &g_swap);
    }
    if (sc_rc != VK_SUCCESS) {
        rt_log("[vk] vkCreateSwapchainKHR failed: %d (fmt=%d ext=%ux%u n=%u ca=%X tf=%X)",
               (int)sc_rc, (int)fmt.format, iext.width, iext.height, n, (unsigned)ca, (unsigned)tf);
        return 0;
    }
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
#elif defined(SR_LINUX_VK)
    unsigned n = 0;
    const char* ie[16];
    if (g_vk_mode == VK_MODE_HEADLESS || g_vk_mode == VK_MODE_KMS) {
        ie[n++] = VK_KHR_SURFACE_EXTENSION_NAME;
        ie[n++] = VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME;
    } else if (g_vk_mode == VK_MODE_DISPLAY) {
        ie[n++] = VK_KHR_SURFACE_EXTENSION_NAME;
        ie[n++] = VK_KHR_DISPLAY_EXTENSION_NAME;
    } else {
        SDL_Vulkan_GetInstanceExtensions(g_win, &n, NULL);
        if (n > 16) n = 16;
        SDL_Vulkan_GetInstanceExtensions(g_win, &n, ie);
    }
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
    uint32_t npd = 0;
    VkResult er = vkEnumeratePhysicalDevices(g_inst, &npd, NULL);
    if (er != VK_SUCCESS || !npd) rt_fatal("[vk] no GPU");
    VkPhysicalDevice pds[16];
    if (npd > 16) npd = 16;
    er = vkEnumeratePhysicalDevices(g_inst, &npd, pds);
    if ((er != VK_SUCCESS && er != VK_INCOMPLETE) || !npd) rt_fatal("[vk] no GPU");
    g_pd = pds[0];
    int best_score = -1;
    for (uint32_t i = 0; i < npd; i++) {
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(pds[i], &pp);
        int score = pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 :
                    pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 :
                    pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU ? 1 : 0;
        if (score > best_score) { best_score = score; g_pd = pds[i]; }
    }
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
        const char* ms = getenv("SR_VK_MALI_SAFE");
        g_mali_safe = g_props.vendorID == 0x13B5 ? !(ms && atoi(ms) == 0) : (ms && atoi(ms) == 1);
        g_pipe_log = g_mali_safe || getenv("SR_VK_PIPELOG") != NULL;
        if (g_mali_safe) {
            g_dual_src = 0;
            g_push_desc = 0;
            rt_log("[vk] Mali safe mode (#42 test): no dual-source blending, push descriptors, specialized shaders, "
                   "pipeline cache or prewarm; every new pipeline is logged (SR_VK_MALI_SAFE=0 turns it off)");
        }
        int pvr = g_props.vendorID == 0x1010;
        const char* fa = getenv("SR_VK_FULLAREA");
        const char* qc = getenv("SR_VK_QUADCLEAR");
        g_full_area = fa ? atoi(fa) != 0 : pvr;
        g_quad_clear = qc ? atoi(qc) != 0 : pvr;
        rt_log("[vk] vendor %04X device %04X: EFB passes over %s, colour clears %s", g_props.vendorID, g_props.deviceID,
               g_full_area ? "the whole image" : "the used area", g_quad_clear ? "drawn as quads" : "by vkCmdClearAttachments");
    }
    g_one_pipe = getenv("SR_VK_ONEPIPE") != NULL;
    if (getenv("SR_VK_DRAWS")) {
        sscanf(getenv("SR_VK_DRAWS"), "%u-%u", &g_draw_lo, &g_draw_hi);
        rt_log("[vk] SR_VK_DRAWS: only draws %u-%u of each frame", g_draw_lo, g_draw_hi);
    }
    if (!surface_create()) {
#ifdef __SWITCH2__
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
    const char* dext[12];
    uint32_t ndx = 0;
    dext[ndx++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
#ifdef SR_LINUX_VK
    if (g_vk_mode == VK_MODE_KMS) {  /* the display's buffers as linear images, the frame's sync_file for the flip */
        dext[ndx++] = VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
        dext[ndx++] = VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME;
        dext[ndx++] = VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME;
        dext[ndx++] = VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME;
    }
#endif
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
#ifdef SR_LINUX_VK
    if (g_vk_mode == VK_MODE_KMS) kms_device_setup();
#endif
    rt_log("[vk] %s, Vulkan %u.%u.%u, driver %08X; dual-source blending %s, push descriptors %s", g_props.deviceName,
           VK_VERSION_MAJOR(g_props.apiVersion), VK_VERSION_MINOR(g_props.apiVersion), VK_VERSION_PATCH(g_props.apiVersion),
           g_props.driverVersion, g_dual_src ? "yes" : "no (separate alpha pass)", g_push_desc ? "yes" : "no (descriptor pool)");
    { char gpu[300]; snprintf(gpu, sizeof gpu, "%s, Vulkan driver %08X", g_props.deviceName, g_props.driverVersion); drop_report_set_gpu(gpu); }

    static const VkFormat depths[3] = {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D32_SFLOAT};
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
    {   /* CMPR as BC1 (gx_texture.c bc1_convert): sampled, filtered, uploaded by copy */
        VkFormatProperties bc;
        vkGetPhysicalDeviceFormatProperties(g_pd, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, &bc);
        VkFormatFeatureFlags want = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                    VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        g_bc1_ok = (bc.optimalTilingFeatures & want) == want;
        rt_log("[vk] CMPR textures: %s", g_bc1_ok ? "BC1 (SR_NO_BC1=1: RGBA)" : "RGBA (device lacks BC1)");
    }

    /* shaders */
    g_sm_vs = shader(k_gx_vert_spv, sizeof k_gx_vert_spv);
#ifdef SR_LINUX_VK
    g_sm_vs_2d = shader(k_gx_vert_2d_spv, sizeof k_gx_vert_2d_spv);
    g_sm_vs_lit1_diff = shader(k_gx_vert_lit1_diff_spv, sizeof k_gx_vert_lit1_diff_spv);
    g_sm_vs_lit1 = shader(k_gx_vert_lit1_spv, sizeof k_gx_vert_lit1_spv);
    g_sm_vs_lit2_2t = shader(k_gx_vert_lit2_2t_spv, sizeof k_gx_vert_lit2_2t_spv);
    g_sm_vs_lit2_full = shader(k_gx_vert_lit2_full_spv, sizeof k_gx_vert_lit2_full_spv);
    g_sm_vs_unlit = shader(k_gx_vert_unlit_spv, sizeof k_gx_vert_unlit_spv);
#endif
    g_sm_fs_single = shader(k_gx_frag_single_spv, sizeof k_gx_frag_single_spv);
    g_sm_fs_ind_single = shader(k_gx_frag_ind_single_spv, sizeof k_gx_frag_ind_single_spv);
    if (g_dual_src) {
        g_sm_fs = shader(k_gx_frag_spv, sizeof k_gx_frag_spv);
        g_sm_fs_ind = shader(k_gx_frag_ind_spv, sizeof k_gx_frag_ind_spv);
    } else {
        g_sm_fs = g_sm_fs_single;
        g_sm_fs_ind = g_sm_fs_ind_single;
    }
#ifndef SR_LINUX_VK
    if (!g_dual_src)
#endif
    {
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
    if ((getenv("SR_NOSPEC") && atoi(getenv("SR_NOSPEC"))) || g_mali_safe) g_spec_on = 0;
    for (int i = 0; i < GX_SPEC_COUNT; i++) {
        int dup = 0;  /* two keys with the same low tag bits: the second is left out */
        for (int j = 0; j < i; j++) dup |= (k_spec_keys[j] & SPEC_TAG_MASK) == (k_spec_keys[i] & SPEC_TAG_MASK);
        if (!dup) {
            g_spec_single_sm[i] = shader(k_spec_single_spv + k_spec_single_off[i], (size_t)k_spec_single_words[i] * 4);
#ifdef SR_LINUX_VK
            g_spec_single_nofog_sm[i] = shader(k_spec_single_nofog_spv + k_spec_single_nofog_off[i], (size_t)k_spec_single_nofog_words[i] * 4);
            g_spec_single_linfog_sm[i] = shader(k_spec_single_linfog_spv + k_spec_single_linfog_off[i], (size_t)k_spec_single_linfog_words[i] * 4);
#endif
            if (g_dual_src) {
                g_spec_sm[i] = shader(k_spec_spv + k_spec_off[i], (size_t)k_spec_words[i] * 4);
#ifdef SR_LINUX_VK
                g_spec_nofog_sm[i] = shader(k_spec_nofog_spv + k_spec_nofog_off[i], (size_t)k_spec_nofog_words[i] * 4);
#endif
            } else {
                g_spec_sm[i] = g_spec_single_sm[i];
            }
#ifndef SR_LINUX_VK
            if (!g_dual_src)
#endif
                g_spec_alpha_sm[i] = shader(k_spec_alpha_spv + k_spec_alpha_off[i], (size_t)k_spec_alpha_words[i] * 4);
        }
    }
#ifdef SR_LINUX_VK
    rt_log("[vk] %d specialized fragment shaders (+no-fog, +single-src, +lin-fog) + 7 vertex shader variants%s",
           GX_SPEC_COUNT, g_spec_on ? "" : g_mali_safe ? " (off: Mali safe mode)" : " (off: SR_NOSPEC)");
#else
    rt_log("[vk] %d specialized fragment shaders%s",
           GX_SPEC_COUNT, g_spec_on ? "" : g_mali_safe ? " (off: Mali safe mode)" : " (off: SR_NOSPEC)");
#endif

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
    VkPushConstantRange pcr = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80};
    VkPipelineLayoutCreateInfo qli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &g_dsl_one, 1, &pcr};
    VKC(vkCreatePipelineLayout(g_dev, &qli, NULL, &g_pl_quad));

    /* pipeline cache from the last run */
    {
        void* data = NULL;
        size_t len = 0;
        FILE* fc = g_mali_safe ? NULL : fopen(PIPE_CACHE_FILE, "rb");
        if (fc) {
            fseek(fc, 0, SEEK_END);
            len = (size_t)ftell(fc);
            fseek(fc, 0, SEEK_SET);
            data = malloc(len ? len : 1);
            if (fread(data, 1, len, fc) != len) len = 0;
            fclose(fc);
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
#ifdef SR_LINUX_VK
    /* zero-copy vertex regions (see g_vz_map): the first device only */
    if (!atomic_load(&g_vz_lo) && !(getenv("SR_NO_VZEROCOPY") && atoi(getenv("SR_NO_VZEROCOPY")))) {
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, (VkDeviceSize)VZ_N * VZ_BYTES,
                                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_SHARING_MODE_EXCLUSIVE};
        VKC(vkCreateBuffer(g_dev, &bi, NULL, &g_vz_buf));
        VkMemoryRequirements mr;
        vkGetBufferMemoryRequirements(g_dev, g_vz_buf, &mr);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size,
                                   mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        uint8_t* map = NULL;
        if (vkAllocateMemory(g_dev, &ai, NULL, &g_vz_mem) == VK_SUCCESS && vkBindBufferMemory(g_dev, g_vz_buf, g_vz_mem, 0) == VK_SUCCESS &&
            vkMapMemory(g_dev, g_vz_mem, 0, VK_WHOLE_SIZE, 0, (void**)&map) == VK_SUCCESS) {
            for (int r = 0; r < VZ_N; r++) atomic_store(&g_vz_state[r], -1);
            g_vz_hi = map + (size_t)VZ_N * VZ_BYTES;
            atomic_store_explicit(&g_vz_lo, map, memory_order_release);
            g_vz_map = map;
            rt_log("[vk] zero-copy vertices: %d regions of %u KB (SR_NO_VZEROCOPY=1 turns them off)", VZ_N, (unsigned)(VZ_BYTES >> 10));
        } else {
            rt_log("[vk] zero-copy vertices: no memory for the regions, copying as before");
            vkDestroyBuffer(g_dev, g_vz_buf, NULL);
            g_vz_buf = VK_NULL_HANDLE;
        }
    }
#endif
    VkCommandPoolCreateInfo cpi ={VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, g_qfi};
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
            if (g_dpool_big < 0) {
                const char* e = getenv("SR_NO_DPOOLCHAIN");
                g_dpool_big = e && atoi(e) == 1;
                rt_log("[vk] texture descriptor pools: %s", g_dpool_big ? "one of 16384 sets a slot (SR_NO_DPOOLCHAIN=1)"
                                                                            : "a chain of 256-set pools a slot");
            }
            VKC(dpool_new(g_dpool_big ? DPOOL_SETS * DPOOL_MAX : DPOOL_SETS, &g_dpool_frame[i][0]));
            g_dpool_n[i] = 1;
            g_dpool_cur[i] = 0;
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
    image_make(&g_efb, EFB_W, EFB_H, VK_FORMAT_R8G8B8A8_UNORM,
               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    image_make(&g_depth, EFB_W, EFB_H, g_depth_fmt,
               VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    image_make(&g_ov, OVERLAY_W, OVERLAY_H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    image_make(&g_dummy, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
#ifdef SR_VK_TOUCH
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
#ifdef SR_VK_TOUCH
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
        if (g_prof < 0) g_prof = getenv("SR_GPU_PROF") && atoi(getenv("SR_GPU_PROF")) > 0;
        if (g_prof) {
            VkQueryPoolCreateInfo pq = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_TIMESTAMP, 2 * PR_MAX, 0};
            if (vkCreateQueryPool(g_dev, &pq, NULL, &g_ppool) != VK_SUCCESS) g_ppool = VK_NULL_HANDLE;
            rt_log("[vk] SR_GPU_PROF: per-segment GPU timestamps %s", g_ppool ? "on" : "unavailable");
        }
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

static int g_pend_clr_c, g_pend_clr_d;
static float g_pend_clr_col[4], g_pend_clr_z = 1.0f;

static void efb_begin_ex(int discard_depth_store) {
    if (g_in_efb) return;
    to_layout(&g_efb, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    to_layout(&g_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    VkAttachmentLoadOp cload = (g_dynamic && g_pend_clr_c) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    VkAttachmentLoadOp dload = (g_dynamic && g_pend_clr_d) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    VkAttachmentStoreOp dstore = (g_dynamic && discard_depth_store) ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
    VkClearValue cval = {{{g_pend_clr_col[0], g_pend_clr_col[1], g_pend_clr_col[2], g_pend_clr_col[3]}}};
    VkClearValue dval = {.depthStencil = {g_pend_clr_z, 0}};
    if (g_dynamic) { g_pend_clr_c = 0; g_pend_clr_d = 0; }
    VkRenderingAttachmentInfoKHR ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR, NULL, g_efb.view,
                                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE,
                                       VK_IMAGE_LAYOUT_UNDEFINED, cload, VK_ATTACHMENT_STORE_OP_STORE, cval};
    VkRenderingAttachmentInfoKHR da = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR, NULL, g_depth.view,
                                       VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE,
                                       VK_IMAGE_LAYOUT_UNDEFINED, dload, dstore, dval};
    /* only the part the internal resolution uses, aligned to 64-pixel tiles for V3D TBDR granularity */
    uint32_t aw = XSC(EFB_WIDTH), ah = SC(EFB_HEIGHT);
#ifdef SR_LINUX_VK
    aw = (aw + 63u) & ~63u;
    ah = (ah + 63u) & ~63u;
#endif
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

static void efb_begin(void) { efb_begin_ex(0); }

/* SR_GPU_PROF: close the segment just recorded as `kind` (only outside any rendering) */
static void prof_mark(int kind) {
    if (!g_ppool || g_prof_hold || g_pr_n[g_slot] >= PR_MAX) return;
    uint32_t n = g_pr_n[g_slot];
    if (kind == PR_EFB) kind |= (g_pr_efb_ord < PR_EFB_ORD ? g_pr_efb_ord++ : PR_EFB_ORD - 1) << 4;
    g_pr_lab[g_slot][n] = (uint8_t)kind;
    vkCmdWriteTimestamp(g_cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_ppool, g_slot * PR_MAX + n);
    g_pr_n[g_slot] = n + 1;
}

static void efb_end(void) {
    if (!g_in_efb) return;
    rendering_end();
    g_in_efb = 0;
    prof_mark(PR_EFB);
}

/* rendering into a colour image of its own (a copy texture, the screen) */
static void target_begin_area(VkImageView v, uint32_t w, uint32_t h, VkRect2D area, int clear) {
    VkRenderingAttachmentInfoKHR ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR, NULL, v, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                       VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED,
                                       clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                                       {{{0, 0, 0, 1}}}};
    VkRenderingInfoKHR ri = {VK_STRUCTURE_TYPE_RENDERING_INFO_KHR, NULL, 0, area, 1, 0, 1, &ca, NULL, NULL};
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

static void target_begin(VkImageView v, uint32_t w, uint32_t h, int clear) {
    VkRect2D all = {{0, 0}, {w, h}};
    target_begin_area(v, w, h, all, clear);
}

static const VkRect2D* g_quad_clip;  /* a scissor for the next quad (the overlay's box), else the whole target */

/* one screen-space quad (vk_quad.vert); rect in pixels of a w x h target */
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
    if (g_quad_clip) sc = *g_quad_clip;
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
        VkDescriptorSet s = dset_alloc(g_dsl_one);
        if (!s) return;
        VkWriteDescriptorSet wd = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, s, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii, NULL, NULL};
        vkUpdateDescriptorSets(g_dev, 1, &wd, 0, NULL);
        vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_quad, 0, 1, &s, 0, NULL);
    }
    float pc[20] = {px[0] / w * 2 - 1, px[1] / h * 2 - 1, px[2] / w * 2 - 1, px[3] / h * 2 - 1};
    static const float uv01[4] = {0, 0, 1, 1}, white[4] = {1, 1, 1, 1}, zero[4] = {0, 0, 0, 0};
    memcpy(pc + 4, uv ? uv : uv01, 16);
    memcpy(pc + 8, color ? color : white, 16);
    memcpy(pc + 12, shape ? shape : zero, 16);
    static const float ident[4] = {1, 0, 0, 1};
    memcpy(pc + 16, rot ? g_rot : ident, 16);
    vkCmdPushConstants(g_cmd, g_pl_quad, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80, pc);
    VK_STEP("quad: vkCmdPushConstants + vkCmdDraw (kind)", kind);
    vkCmdDraw(g_cmd, 4, 1, 0, 0);
    VK_STEP("after quad draw", kind);
}

/* ---------------------------------------------------------------- per-draw state */
static float f32(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

#ifdef SR_LINUX_VK
/* choose the leanest vertex shader variant that matches the current XF state (100% equivalent).
 * When pt_id_ok is set, XF post-matrix 61 (GX_PTIDENTITY at 0x5F4) was verified to be 3x4 identity,
 * so dual_tex with post==61 and normalize==0 is a provable no-op (true for 96% of Sonic Riders draws). */
static uint64_t vs_variant_bits(const GxUniforms* u, int pt_id_ok, int* out_proj_tex) {
    uint32_t nchan = u->xfr[0x09] & 3u;
    uint32_t ntex  = u->xfr[0x3F] & 15u;
    int dual_tex   = (u->xfr[0x12] & 1u) != 0;
    int eff_dual   = 0;
    if (dual_tex) {
        if (!pt_id_ok) eff_dual = 1;
        else {
            for (uint32_t t = 0; t < ntex && t < 8u; t++) {
                uint32_t post = u->xfr[0x50 + t];
                if ((post & 0x3Fu) != 61u || ((post >> 8) & 1u)) { eff_dual = 1; break; }
            }
        }
    }
    int proj_tex = eff_dual;
    if (!proj_tex) {
        for (uint32_t t = 0; t < ntex && t < 8u; t++) {
            if ((u->xfr[0x40 + t] >> 1) & 1u) { proj_tex = 1; break; }
        }
    }
    if (out_proj_tex) *out_proj_tex = proj_tex;
    /* VS_TEX01 (vs_tex01_on): the 2-coordinate variants fetch only TEX0/TEX1; a texgen reading TEX2-7
     * (source row 7-12 and up, XF 0x40 bits 7-11) needs a full variant */
    if (vs_tex01_on() && ntex <= 2u) {
        for (uint32_t t = 0; t < ntex; t++)
            if (((u->xfr[0x40 + t] >> 7) & 31u) > 6u) { ntex = 3u; break; }
    }
    int lit_c0 = (nchan >= 1u) && ((u->xfr[0x0E] >> 1) & 1u);
    int lit_a0 = (nchan >= 1u) && ((u->xfr[0x10] >> 1) & 1u);
    int lit_c1 = (nchan >= 2u) && ((u->xfr[0x0F] >> 1) & 1u);
    int lit_a1 = (nchan >= 2u) && ((u->xfr[0x11] >> 1) & 1u);
    if (!lit_c0 && !lit_a0 && !lit_c1 && !lit_a1)
        return (ntex <= 2u && !eff_dual) ? ((vs1_fast(u) ? 7ull : 1ull) << VS_SHIFT) : (6ull << VS_SHIFT);
    if (!lit_a0 && !lit_a1) {
        if (!lit_c1 && nchan <= 1u && ntex <= 2u && !eff_dual) {
            int atten0 = (u->xfr[0x0E] >> 9) & 1;
            return atten0 ? (3ull << VS_SHIFT) : (2ull << VS_SHIFT);
        }
        return (ntex <= 2u && !eff_dual) ? (4ull << VS_SHIFT) : (5ull << VS_SHIFT);
    }
    return 0;
}
#endif

/* the specialized shader's pipeline-key bits for a state (0: the ubershader) */
static uint64_t spec_bits(const GxUniforms* u, int pt_id_ok) {
#ifdef SR_LINUX_VK
    int proj_tex = 1;
    uint64_t base = vs_variant_bits(u, pt_id_ok, &proj_tex);
    int need_dual = (((u->bp[0x42] >> 8) & 1u) != 0u) && (((u->bp[0x41] >> 4) & 1u) != 0u);
    if (!need_dual) base |= SINGLE_SRC_FLAG;
#else
    (void)pt_id_ok;
    uint64_t base = 0;
#endif
    if (!g_spec_on || !GX_SPEC_COUNT) return base;
    GxFragKey k;
    gx_frag_key(u->bp, &k);
    int lo = 0, hi = GX_SPEC_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (k_spec_keys[mid] == k.hash) {
            if (!g_spec_sm[mid]) break;
            g_spec_hits++;
            uint64_t ff = 0;
#ifdef SR_LINUX_VK
            uint32_t f3 = u->bp[0xF1];
            uint32_t fsel = (f3 >> 21) & 7u;
            if (base & SINGLE_SRC_FLAG) {
                if (!proj_tex) {
                    if (fsel == 0u && g_spec_single_nofog_sm[mid]) ff = NO_FOG_FLAG;
                    else if (fsel == 2u && ((f3 >> 20) & 1u) == 0u && g_spec_single_linfog_sm[mid]) ff = LIN_FOG_FLAG;
                }
            } else {
                if (fsel == 0u && g_spec_nofog_sm[mid]) ff = NO_FOG_FLAG;
            }
#endif
            return base | ff | SPEC_FLAG | (k.hash & SPEC_TAG_MASK) << SPEC_SHIFT;
        }
        if (k_spec_keys[mid] < k.hash) lo = mid + 1; else hi = mid - 1;
    }
    g_spec_misses++;
    gx_frag_key_record(&k, "shader_keys.txt");
    return base;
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
        g_cur_vp = vp;
    }
    if (!g_dyn_valid || memcmp(&sc, &g_cur_sc, sizeof sc)) {
        vkCmdSetScissor(g_cmd, 0, 1, &sc);
        g_cur_sc = sc;
    }
    g_dyn_valid = 1;
}

#define TCACHE_CAP 512
typedef struct {
    VkImageView v[8];
    VkSampler s[8];
    VkDescriptorSet set;
    uint32_t gen;
} TexDescCache;
static TexDescCache g_tcache[TCACHE_CAP];
static uint32_t g_tcache_gen = 1;

static void tcache_reset(void) {
    if (++g_tcache_gen == 0) {
        memset(g_tcache, 0, sizeof g_tcache);
        g_tcache_gen = 1;
    }
}

#ifdef SR_LINUX_VK
/* textures with the game's mip levels (gx_texture.c mip_levels): GX TexMode0 wrap S/T, mag filter, min filter, mip
 * filter (bits 5-6: 1 nearest, 2 linear) and LOD bias (bits 9-16, s2.5), TexMode1 min/max LOD (u4.4), as Dolphin's
 * SamplerState. Made on first use; a handful in a race. Textures without mips keep g_samp (max LOD 0.25). */
#define MIPSAMP_CAP 512
static struct { uint64_t key; VkSampler s; } g_mipsamp[MIPSAMP_CAP];
static unsigned g_mipsamp_n;
static VkSampler mip_sampler(uint32_t mode0, uint32_t mode1) {
    uint32_t ws = mode0 & 3, wt = (mode0 >> 2) & 3;
    if (ws > 2) ws = 1;
    if (wt > 2) wt = 1;
    uint64_t key = 1ull << 32 | ws | wt << 2 | ((mode0 >> 4) & 0xFu) << 4 | ((mode0 >> 9) & 0xFFu) << 8 | (mode1 & 0xFFFFu) << 16;
    uint32_t i = (uint32_t)(key * 0x9E3779B97F4A7C15ull >> 40) & (MIPSAMP_CAP - 1);
    for (;; i = (i + 1) & (MIPSAMP_CAP - 1)) {
        if (g_mipsamp[i].key == key) return g_mipsamp[i].s;
        if (!g_mipsamp[i].key) break;
    }
    if (g_mipsamp_n * 2 >= MIPSAMP_CAP) return VK_NULL_HANDLE;  /* table full: the plain sampler */
    static const VkSamplerAddressMode wrap[3] = {VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                                 VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT};
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = (mode0 >> 4) & 1 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.minFilter = (mode0 >> 7) & 1 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.mipmapMode = ((mode0 >> 5) & 3) == 2 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = wrap[ws];
    si.addressModeV = wrap[wt];
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    float bias = (float)(int8_t)((mode0 >> 9) & 0xFF) / 32.0f, lim = g_props.limits.maxSamplerLodBias;
    si.mipLodBias = bias > lim ? lim : bias < -lim ? -lim : bias;
    si.minLod = (float)(mode1 & 0xFF) / 16.0f;
    si.maxLod = (float)((mode1 >> 8) & 0xFF) / 16.0f;
    if (si.maxLod < si.minLod) si.maxLod = si.minLod;
    VkSampler s;
    if (vkCreateSampler(g_dev, &si, NULL, &s) != VK_SUCCESS) return VK_NULL_HANDLE;
    g_mipsamp[i].key = key;
    g_mipsamp[i].s = s;
    g_mipsamp_n++;
    return s;
}
#endif

static void bind_textures(const GxCmd* c, const GxUniforms* u) {
    VkImageView v[8];
    VkSampler s[8];
    for (int m = 0; m < 8; m++) {
        VkImg* t = c->tex[m] >= 0 && c->tex[m] < g_tex_cap ? &g_tex[c->tex[m]] : NULL;
        v[m] = t && t->live && t->layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
               ? (t->force_a1 && t->view_a1 ? t->view_a1 : t->view) : g_dummy.view;
        uint32_t mode0 = u->bp[(m >= 4 ? 0xA0 : 0x80) + (m & 3)];
        uint32_t ws = mode0 & 3, wt = (mode0 >> 2) & 3;
        if (ws > 2) ws = 1;
        if (wt > 2) wt = 1;
        s[m] = g_samp[ws * 12 + wt * 4 + ((mode0 >> 4) & 1) * 2 + (((mode0 >> 5) & 7) >= 4 ? 1 : 0)];
#ifdef SR_LINUX_VK
        if (t && t->levels > 1 && v[m] == t->view) {  /* the game's mip levels: its LOD settings too */
            VkSampler ms = mip_sampler(mode0, u->bp[(m >= 4 ? 0xA4 : 0x84) + (m & 3)]);
            if (ms) s[m] = ms;
        }
#endif
    }
    if (g_tex_valid && !memcmp(v, g_cur_tex, sizeof v) && !memcmp(s, g_cur_samp, sizeof s)) return;
    memcpy(g_cur_tex, v, sizeof v);
    memcpy(g_cur_samp, s, sizeof s);
    g_tex_valid = 1;
    VK_STEP("draw: texture descriptors (texture 0 id)", (unsigned)c->tex[0]);
    if (g_push_desc) {
        VkDescriptorImageInfo ii[8];
        for (int m = 0; m < 8; m++) ii[m] = (VkDescriptorImageInfo){s[m], v[m], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet wd = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, VK_NULL_HANDLE, 0, 0, 8,
                                   VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, ii, NULL, NULL};
        p_push_desc(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_gx, 1, 1, &wd);
    } else {
        uint64_t h = 0x9E3779B97F4A7C15ull;
        for (int m = 0; m < 8; m++) {
            uint64_t vh = (uint64_t)(uintptr_t)v[m], sh = (uint64_t)(uintptr_t)s[m];
            h = (h ^ vh) * 0xBF58476D1CE4E5B9ull;
            h = (h ^ sh) * 0x94D049BB133111EBull;
        }
        uint32_t idx0 = (uint32_t)(h ^ (h >> 32)) & (TCACHE_CAP - 1);
        int free_slot = -1;
        for (int p = 0; p < 8; p++) {
            uint32_t idx = (idx0 + (uint32_t)p) & (TCACHE_CAP - 1);
            TexDescCache* e = &g_tcache[idx];
            if (e->gen == g_tcache_gen) {
                if (!memcmp(e->v, v, sizeof v) && !memcmp(e->s, s, sizeof s)) {
                    vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_gx, 1, 1, &e->set, 0, NULL);
                    return;
                }
            } else if (free_slot < 0) {
                free_slot = (int)idx;
                break;
            }
        }
        VkDescriptorImageInfo ii[8];
        for (int m = 0; m < 8; m++) ii[m] = (VkDescriptorImageInfo){s[m], v[m], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorSet set = dset_alloc(g_dsl_tex);
        if (!set) return;
        g_ci_nds++;
        VkWriteDescriptorSet wd = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, set, 0, 0, 8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, ii, NULL, NULL};
        vkUpdateDescriptorSets(g_dev, 1, &wd, 0, NULL);
        vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_gx, 1, 1, &set, 0, NULL);
        TexDescCache* dst = &g_tcache[free_slot >= 0 ? (uint32_t)free_slot : idx0];
        memcpy(dst->v, v, sizeof v);
        memcpy(dst->s, s, sizeof s);
        dst->set = set;
        dst->gen = g_tcache_gen;
    }
}

/* ---------------------------------------------------------------- presentation */
static int acquire(void) {
    if (g_swap_idx >= 0) return 1;
#ifdef SR_LINUX_VK
    if (g_vk_mode == VK_MODE_HEADLESS) {
        if (!g_nimg && !swap_create()) return 0;
        g_swap_idx = (int)g_slot;
        return 1;
    }
    if (g_vk_mode == VK_MODE_KMS) {  /* the buffer neither on screen nor waiting to flip */
        if (!g_nimg && !swap_create()) return 0;
        uint64_t t0 = platform_now_ns();
        mtx_lock(&g_kq_lock);
        for (;;) {
            int i = 0;
            while (i < 3 && g_kq_busy[i]) i++;
            if (i < 3) {
                g_kq_busy[i] = 1;
                g_swap_idx = i;
                break;
            }
            cnd_wait(&g_kq_cv, &g_kq_lock);
        }
        mtx_unlock(&g_kq_lock);
        g_fr_acq_ns += platform_now_ns() - t0;
        g_kms_scaled = 0;
        return 1;
    }
#endif
    if (g_swap_bad || !g_swap) {
        if (!swap_recreate()) return 0;
    }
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
    g_prof_hold = 1;  /* the bloom / grade passes below count as one "post" segment */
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
    g_prof_hold = 0;
    prof_mark(PR_POST);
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

#ifdef SR_LINUX_VK
/* Present on the picture's tiles only (SR_NO_DISPAREA=1: the whole screen, as before). On V3D every tile of a
 * render pass is cleared and stored: at 1080p 4:3 the black bars are a quarter of the screen, rewritten black on
 * every frame (SR_GPU_PROF: disp 3.6-4.9 ms/frame). Per screen image: the whole-pixel picture rect its bars were
 * cleared for (any other rect, a new image or a full-screen overlay: one full clear again), and the overlay box
 * drawn on it since (the FPS counter sits in the bar), which the next overlay pass on that image clears first.
 * Same pixels: black outside the picture, the same quad inside. Only with whole-pixel edges (no partial pixels). */
static int g_da = -1;
static uint8_t g_da_ok[8];
static int32_t g_da_pic[8][4];
static VkRect2D g_da_dirty[8];
static unsigned g_da_parts, g_da_fulls;
static int da_on(void) {
    if (g_da < 0) {
        g_da = !(getenv("SR_NO_DISPAREA") && atoi(getenv("SR_NO_DISPAREA")) > 0);
        rt_log("[vk] present on the picture's tiles only (bars kept black per screen image): %s", g_da ? "on" : "off (SR_NO_DISPAREA)");
    }
    return g_da;
}
/* the screen image's bars are black for this picture rect */
static int da_valid(int idx) {
    return idx >= 0 && idx < 8 && g_da_ok[idx] && g_slayout[idx] != VK_IMAGE_LAYOUT_UNDEFINED;
}
static VkRect2D da_union(VkRect2D a, VkRect2D b) {
    if (!b.extent.width || !b.extent.height) return a;
    int32_t x0 = a.offset.x < b.offset.x ? a.offset.x : b.offset.x, y0 = a.offset.y < b.offset.y ? a.offset.y : b.offset.y;
    int32_t ax1 = a.offset.x + (int32_t)a.extent.width, bx1 = b.offset.x + (int32_t)b.extent.width;
    int32_t ay1 = a.offset.y + (int32_t)a.extent.height, by1 = b.offset.y + (int32_t)b.extent.height;
    VkRect2D u = {{x0, y0}, {(uint32_t)((ax1 > bx1 ? ax1 : bx1) - x0), (uint32_t)((ay1 > by1 ? ay1 : by1) - y0)}};
    return u;
}
/* inside a render pass: black on r's pixels outside screen image idx's picture rect */
static void da_clear_outside(int idx, VkRect2D r) {
    const int32_t* p = g_da_pic[idx];
    int32_t x0 = r.offset.x, y0 = r.offset.y, x1 = x0 + (int32_t)r.extent.width, y1 = y0 + (int32_t)r.extent.height;
    VkClearRect cr[4];
    uint32_t n = 0;
#define DA_RECT(a, b, c, d) do { if ((c) > (a) && (d) > (b)) { VkClearRect t = {{{(a), (b)}, {(uint32_t)((c) - (a)), (uint32_t)((d) - (b))}}, 0, 1}; cr[n++] = t; } } while (0)
    int32_t lx = x1 < p[0] ? x1 : p[0], rx = x0 > p[2] ? x0 : p[2];
    DA_RECT(x0, y0, lx, y1);                                          /* left of the picture */
    DA_RECT(rx, y0, x1, y1);                                          /* right */
    int32_t mx0 = x0 > p[0] ? x0 : p[0], mx1 = x1 < p[2] ? x1 : p[2];
    DA_RECT(mx0, y0, mx1, y1 < p[1] ? y1 : p[1]);                     /* above, between them */
    DA_RECT(mx0, y0 > p[3] ? y0 : p[3], mx1, y1);                     /* below */
#undef DA_RECT
    if (!n) return;
    VkClearAttachment black = {VK_IMAGE_ASPECT_COLOR_BIT, 0, {.color = {{0, 0, 0, 1}}}};
    vkCmdClearAttachments(g_cmd, 1, &black, n, cr);
}
/* the render area for the present: the picture's 64-pixel tiles when the bars are already black, else all */
static VkRect2D da_present_area(const GxCmd* c, const float px[4]) {
    int idx = g_swap_idx;
    VkRect2D all = {{0, 0}, g_img_ext};
    if (!da_on() || idx < 0 || idx >= 8) return all;
    int32_t W = (int32_t)g_ext.width, H = (int32_t)g_ext.height, r[4];
    int whole = !c->copy[11] && !c->copy[12] && g_img_ext.width == g_ext.width && g_img_ext.height == g_ext.height;
    for (int i = 0; i < 4 && whole; i++) {
        if (px[i] != floorf(px[i])) whole = 0;
        r[i] = (int32_t)px[i];
    }
    if (!whole || r[0] < 0 || r[1] < 0 || r[2] > W || r[3] > H || r[0] >= r[2] || r[1] >= r[3] ||
        (r[0] == 0 && r[1] == 0 && r[2] == W && r[3] == H)) {
        g_da_ok[idx] = 0;
        return all;
    }
    if (da_valid(idx) && !memcmp(g_da_pic[idx], r, sizeof r)) {
        int32_t x0 = r[0] & ~63, y0 = r[1] & ~63, x1 = (r[2] + 63) & ~63, y1 = (r[3] + 63) & ~63;
        if (x1 > W) x1 = W;
        if (y1 > H) y1 = H;
        VkRect2D a = {{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
        g_da_parts++;
        return a;
    }
    memcpy(g_da_pic[idx], r, sizeof r);  /* this present clears the whole image: bars black from now on */
    g_da_ok[idx] = 1;
    memset(&g_da_dirty[idx], 0, sizeof g_da_dirty[idx]);
    g_da_fulls++;
    return all;
}
#endif

#ifdef SR_LINUX_VK
/* the frame's overlay image, fetched once (overlay_image renders the menu): VK_MODE_KMS looks at it when the
 * picture is copied, to choose between the scaled and the full present; draw_overlay_and_touch takes it */
static int g_ovf_have;
static const uint8_t* g_ovf_img;
static unsigned g_ovf_ver;
static int g_ovf_box[4];
static const uint8_t* ov_peek(unsigned* version, int box[4]) {
    if (!g_ovf_have) {
        g_ovf_img = overlay_image(&g_ovf_ver, g_ovf_box);
        g_ovf_have = 1;
    }
    *version = g_ovf_ver;
    memcpy(box, g_ovf_box, sizeof g_ovf_box);
    return g_ovf_img;
}

/* the display controller's scaling filter reads a few pixels past the source rect's right and bottom edges: that
 * many copies of the last column / row follow the picture in the buffer (clamp to edge, as the GPU's sampler) */
#define KMS_GUARD 4
/* the picture can be shown at its own size (sw x sh) on the primary plane, scaled to px by the display controller:
 * no picture options pass on it (FSR), no split screen, nothing drawn over it but the overlay's box */
static int kms_scaled_ok(const GxCmd* c, float sw, float sh, const float px[4]) {
    float W = (float)g_img_ext.width, H = (float)g_img_ext.height;
    if (!g_kms_scale || g_kms_force_full || g_settings.sharpness > 0 || c->copy[11] || c->copy[12]) return 0;
    if (sw < 1.0f || sh < 1.0f || sw + KMS_GUARD > W || sh + KMS_GUARD > H) return 0;
    if (px[0] < -0.5f || px[1] < -0.5f || px[2] > W + 0.5f || px[3] > H + 0.5f || px[2] - px[0] < 1.0f || px[3] - px[1] < 1.0f) return 0;
#ifdef SR_VK_TOUCH
    return 0;
#endif
    unsigned v;
    int box[4];
    const uint8_t* img = ov_peek(&v, box);
    if (img && box[0] < box[2] && box[1] < box[3]) {
        if (!g_kms_ovb[0].map) return 0;
        if (online_loading() || overlay_covers_screen() || overlay_left_panel() > 0) return 0;  /* the full menu: GPU */
    }
    return 1;
}

/* the overlay's box on the overlay plane: the buffer of this screen image gets the changed rows (old box and new
 * box: transparent outside the box), the plane shows the padded box mapped through the overlay's 16:9 rect as the
 * GPU path maps it (the display controller scales it) */
static void kms_overlay(const uint8_t* img, unsigned version, const int box[4]) {
    int i = g_swap_idx;
    KmsBuf* b = &g_kms_ovb[i];
    g_kms_ov_use = 0;
    if (!img || box[0] >= box[2] || box[1] >= box[3] || !b->map) return;
    if (g_kms_ov_ver[i] != version) {
        int u[4] = {box[0], box[1], box[2], box[3]};
        const int* o = g_kms_ov_box[i];
        if (o[0] < o[2] && o[1] < o[3]) {
            if (o[0] < u[0]) u[0] = o[0];
            if (o[1] < u[1]) u[1] = o[1];
            if (o[2] > u[2]) u[2] = o[2];
            if (o[3] > u[3]) u[3] = o[3];
        }
        for (int y = u[1]; y < u[3]; y++)
            memcpy(b->map + (size_t)y * b->pitch + (size_t)u[0] * 4, img + ((size_t)y * OVERLAY_W + u[0]) * 4, (size_t)(u[2] - u[0]) * 4);
        g_kms_ov_ver[i] = version;
        memcpy(g_kms_ov_box[i], box, sizeof g_kms_ov_box[i]);
    }
    float ov[4];
    picture_rect(16.0f / 9.0f, ov);
    float kx = (ov[2] - ov[0]) / (float)OVERLAY_W, ky = (ov[3] - ov[1]) / (float)OVERLAY_H;
    int sx0 = box[0] > 2 ? box[0] - 2 : 0, sy0 = box[1] > 2 ? box[1] - 2 : 0;
    int sx1 = box[2] + 2 < OVERLAY_W ? box[2] + 2 : OVERLAY_W, sy1 = box[3] + 2 < OVERLAY_H ? box[3] + 2 : OVERLAY_H;
    int W = (int)g_img_ext.width, H = (int)g_img_ext.height;
    int dx0 = (int)floorf(ov[0] + sx0 * kx), dy0 = (int)floorf(ov[1] + sy0 * ky);
    int dx1 = (int)ceilf(ov[0] + sx1 * kx), dy1 = (int)ceilf(ov[1] + sy1 * ky);
    if (dx0 < 0) dx0 = 0;
    if (dy0 < 0) dy0 = 0;
    if (dx1 > W) dx1 = W;
    if (dy1 > H) dy1 = H;
    if (dx1 <= dx0 || dy1 <= dy0) return;
    /* the source rect that lands exactly on those whole screen pixels */
    double fx0 = (dx0 - ov[0]) / kx, fy0 = (dy0 - ov[1]) / ky, fx1 = (dx1 - ov[0]) / kx, fy1 = (dy1 - ov[1]) / ky;
    if (fx0 < 0) fx0 = 0;
    if (fy0 < 0) fy0 = 0;
    if (fx1 > OVERLAY_W) fx1 = OVERLAY_W;
    if (fy1 > OVERLAY_H) fy1 = OVERLAY_H;
    if (fx1 <= fx0 || fy1 <= fy0) return;
    KmsLayer l = {b->fb, (uint32_t)(fx0 * 65536.0), (uint32_t)(fy0 * 65536.0), (uint32_t)((fx1 - fx0) * 65536.0),
                  (uint32_t)((fy1 - fy0) * 65536.0), dx0, dy0, (uint32_t)(dx1 - dx0), (uint32_t)(dy1 - dy0)};
    g_kms_ovl = l;
    g_kms_ov_use = 1;
}

/* after the frame's submit: the present thread flips to this screen buffer once its GPU work is done */
static void kms_frame_present(void) {
    int idx = g_swap_idx, fd = -1;
    if (g_kms_sem[g_slot]) {
        VkSemaphoreGetFdInfoKHR gi = {VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR, NULL, g_kms_sem[g_slot],
                                      VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
        if (p_get_sem_fd(g_dev, &gi, &fd) != VK_SUCCESS) fd = -1;
    }
    if (fd < 0 && g_fenced[g_slot]) vkWaitForFences(g_dev, 1, &g_fence[g_slot], VK_TRUE, UINT64_MAX);  /* no sync_file */
    uint32_t W = g_img_ext.width, H = g_img_ext.height;
    KmsItem it = {1, idx, fd, g_kms_scaled, g_kms_scaled && g_kms_ov_use, {0}, g_kms_ovl};
    KmsLayer full = {0, 0, 0, W << 16, H << 16, 0, 0, W, H};
    it.pic = g_kms_scaled ? g_kms_pic : full;
    it.pic.fb = g_kms_buf[idx].fb;
    mtx_lock(&g_kq_lock);
    while (g_kq.valid) cnd_wait(&g_kq_cv, &g_kq_lock);
    g_kq = it;
    cnd_broadcast(&g_kq_cv);
    mtx_unlock(&g_kq_lock);
    if (!g_kms_scaled) g_kms_force_full = 0;
    g_kms_scaled = 0;
}

/* an acquired buffer that will not be shown (the frame was lost) */
static void kms_frame_drop(void) {
    if (g_swap_idx >= 0 && g_swap_idx < 3) {
        mtx_lock(&g_kq_lock);
        g_kq_busy[g_swap_idx] = 0;
        cnd_broadcast(&g_kq_cv);
        mtx_unlock(&g_kq_lock);
    }
    g_swap_idx = -1;  /* the next frame acquires again */
    g_kms_scaled = 0;
}
#endif

#ifdef SR_RPI4
#include "rpi4_rightcol.h"  /* PIC_XSC: the picture's right edge on the last column the viewport covers */
#else
#define PIC_XSC(v) XSC(v)
#endif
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
    float uv[4] = {(float)XSC(x) / EFB_W, sy / EFB_H, (float)PIC_XSC(x + w) / EFB_W, (sy + sh) / EFB_H};
    float px[4];
    picture_rect(aspect, px);
#ifdef SR_LINUX_VK
    if (g_settings.sharpness > 0 && g_swap_idx >= 0 && g_swap_idx < 8) g_da_ok[g_swap_idx] = 0;  /* FSR: its own full pass */
    float ksw = (float)(PIC_XSC(x + w) - XSC(x));
    if (g_vk_mode == VK_MODE_KMS && kms_scaled_ok(c, ksw, sh, px)) {
        /* the picture 1:1 at the top left (nearest at texel centres: an exact copy), the plane scales it to px */
        int idx = g_swap_idx;
        g_kms_scaled = 1;
        g_da_ok[idx] = 0;  /* this image no longer holds the bars around a full-size picture */
        to_layout(&g_efb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        barrier(g_simg[idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[idx], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRect2D a = {{0, 0}, {(uint32_t)ksw + KMS_GUARD, (uint32_t)sh + KMS_GUARD}};
        target_begin_area(g_sview[idx], g_img_ext.width, g_img_ext.height, a, 1);
        float spx[4] = {0.0f, 0.0f, ksw, sh};
        quad(Q_TEX_OPAQUE, TGT_SWAP, 15, g_efb.view, g_samp_near, (float)g_ext.width, (float)g_ext.height, spx, uv, NULL, NULL);
        /* the guard: the last column to the right, the last row below (and the corner), nearest at their centres */
        float ulast = uv[2] - 0.5f / (float)EFB_W, vlast = uv[3] - 0.5f / (float)EFB_H, G = (float)KMS_GUARD;
        float rpx[4] = {ksw, 0.0f, ksw + G, sh}, ruv[4] = {ulast, uv[1], ulast, uv[3]};
        float bpx[4] = {0.0f, sh, ksw, sh + G}, buv[4] = {uv[0], vlast, uv[2], vlast};
        float cpx[4] = {ksw, sh, ksw + G, sh + G}, cuv[4] = {ulast, vlast, ulast, vlast};
        quad(Q_TEX_OPAQUE, TGT_SWAP, 15, g_efb.view, g_samp_near, (float)g_ext.width, (float)g_ext.height, rpx, ruv, NULL, NULL);
        quad(Q_TEX_OPAQUE, TGT_SWAP, 15, g_efb.view, g_samp_near, (float)g_ext.width, (float)g_ext.height, bpx, buv, NULL, NULL);
        quad(Q_TEX_OPAQUE, TGT_SWAP, 15, g_efb.view, g_samp_near, (float)g_ext.width, (float)g_ext.height, cpx, cuv, NULL, NULL);
        rendering_end();
        to_layout(&g_efb, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        int32_t x0 = (int32_t)lroundf(px[0]), y0 = (int32_t)lroundf(px[1]), x1 = (int32_t)lroundf(px[2]), y1 = (int32_t)lroundf(px[3]);
        KmsLayer l = {0, 0, 0, (uint32_t)ksw << 16, (uint32_t)sh << 16, x0, y0, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0)};
        g_kms_pic = l;
        return;
    }
    if (g_vk_mode == VK_MODE_KMS) g_kms_scaled = 0;  /* a second picture this frame may not qualify */
#endif
    if (fsr_present(XSC(x), (uint32_t)sy, PIC_XSC(x + w) - XSC(x), (uint32_t)sh, px)) return;
#ifdef SR_RPI4
    rpi4_pic_uv_edges(uv, (float)XSC(x), (float)PIC_XSC(x + w), sy, sy + sh, px);  /* the linear filter stays inside the picture */
#endif
    to_layout(&g_efb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
#ifdef SR_LINUX_VK
    VkRect2D area = da_present_area(c, px);  /* before the barrier: it reads the image's kept layout */
#endif
    barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
#ifdef SR_LINUX_VK
    target_begin_area(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, area, 1);
#else
    target_begin(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, 1);
#endif
    quad(Q_TEX_OPAQUE, TGT_SWAP, 15, g_efb.view, g_samp_lin, (float)g_ext.width, (float)g_ext.height, px, uv, NULL, NULL);
    rendering_end();
    to_layout(&g_efb, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
}

/* the settings menu / FPS counter, and the touch controls, over the presented picture */
static void draw_overlay_and_touch(void) {
    unsigned version;
    int box[4];
#ifdef SR_LINUX_VK
    const uint8_t* img = ov_peek(&version, box);
    g_ovf_have = 0;  /* taken: the next frame fetches again */
#else
    const uint8_t* img = overlay_image(&version, box);
#endif
    if (img && version != g_ov_version) {
        int u[4] = {box[0], box[1], box[2], box[3]};
        if (g_ov_box[0] < g_ov_box[2]) {  /* also what the old content covered */
            if (u[0] >= u[2]) memcpy(u, g_ov_box, sizeof u);
            else {
                u[0] = g_ov_box[0] < u[0] ? g_ov_box[0] : u[0];
                u[1] = g_ov_box[1] < u[1] ? g_ov_box[1] : u[1];
                u[2] = g_ov_box[2] > u[2] ? g_ov_box[2] : u[2];
                u[3] = g_ov_box[3] > u[3] ? g_ov_box[3] : u[3];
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
        }
    }
    if (!img) memset(g_ov_box, 0, sizeof g_ov_box);
#ifdef SR_LINUX_VK
    if (g_kms_scaled) {
        kms_overlay(img, version, box);
        return;
    }
#endif
    float W = (float)g_ext.width, H = (float)g_ext.height;
    float ov[4];
    picture_rect(16.0f / 9.0f, ov);  /* the menu keeps its own 16:9 shape */
#ifdef SR_VK_TOUCH
    touch_set_overlay_rect(ov[0], ov[1], ov[2], ov[3]);
    TouchShape ts[16];
    int nt = touch_shapes(ts, 16, (int)W, (int)H);
#else
    int nt = 0;
#endif
#ifdef SR_LINUX_VK
    int da = g_da > 0 && da_valid(g_swap_idx);  /* this image's bars stay black between presents */
    if (!(img && g_ov_box[0] < g_ov_box[2]) && !nt) {
        if (da && g_da_dirty[g_swap_idx].extent.width) {  /* the overlay left: its old pixels in the bar go */
            VkRect2D d = g_da_dirty[g_swap_idx];
            barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            target_begin_area(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, d, 0);
            da_clear_outside(g_swap_idx, d);
            rendering_end();
            memset(&g_da_dirty[g_swap_idx], 0, sizeof d);
        }
        return;
    }
#else
    if (!(img && g_ov_box[0] < g_ov_box[2]) && !nt) return;
#endif
    barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    /* Only the overlay's opaque box (overlay.h: transparent outside it), padded for the linear filter: on a
     * tiler a full-screen LOAD + STORE of the screen just for the FPS counter cost ~1.6 ms/frame at 720p
     * (SR_GPU_PROF). Same pixels: the quad keeps the full rect's UV mapping. SR_NO_OVCLIP=1: the full screen. */
    static int no_clip = -1;
    if (no_clip < 0) no_clip = getenv("SR_NO_OVCLIP") && atoi(getenv("SR_NO_OVCLIP")) > 0;
    float ovw = ov[2] - ov[0], ovh = ov[3] - ov[1];
    if (!no_clip && !nt && img && !online_loading() && !overlay_covers_screen() && overlay_left_panel() <= 0 && ovw > 0.0f && ovh > 0.0f &&
        g_img_ext.width == g_ext.width && g_img_ext.height == g_ext.height) {
        float pad = ceilf(ovw / (float)OVERLAY_W) + 1.0f;
        float r[4] = {floorf(ov[0] + (float)g_ov_box[0] * ovw / OVERLAY_W - pad), floorf(ov[1] + (float)g_ov_box[1] * ovh / OVERLAY_H - pad),
                      ceilf(ov[0] + (float)g_ov_box[2] * ovw / OVERLAY_W + pad), ceilf(ov[1] + (float)g_ov_box[3] * ovh / OVERLAY_H + pad)};
        for (int i = 0; i < 2; i++) {  /* never past the full quad's own edges (they may be fractional) */
            if (r[i] < ov[i]) r[i] = ov[i];
            if (r[i + 2] > ov[i + 2]) r[i + 2] = ov[i + 2];
        }
        float a[4] = {floorf(r[0]), floorf(r[1]), ceilf(r[2]), ceilf(r[3])};
        if (a[0] < 0.0f) a[0] = 0.0f;
        if (a[1] < 0.0f) a[1] = 0.0f;
        if (a[2] > W) a[2] = W;
        if (a[3] > H) a[3] = H;
        if (r[2] > r[0] && r[3] > r[1] && a[2] > a[0] && a[3] > a[1]) {
            VkRect2D area = {{(int32_t)a[0], (int32_t)a[1]}, {(uint32_t)(a[2] - a[0]), (uint32_t)(a[3] - a[1])}};
#ifdef SR_LINUX_VK
            if (da) {  /* the bar under this box and under the box drawn on this image last time: black first */
                VkRect2D all = da_union(area, g_da_dirty[g_swap_idx]);
                target_begin_area(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, all, 0);
                da_clear_outside(g_swap_idx, all);
                g_da_dirty[g_swap_idx] = area;
            } else
#endif
            target_begin_area(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, area, 0);
            g_quad_clip = &area;  /* the same quad as the full path, only scissored: bit-identical pixels */
            quad(Q_TEX_OVER, TGT_SWAP, 15, g_ov.view, g_samp_lin, W, H, ov, NULL, NULL, NULL);
            g_quad_clip = NULL;
            rendering_end();
        }
#ifdef SR_LINUX_VK
        else if (da) g_da_ok[g_swap_idx] = 0;  /* not drawn: the next present clears the whole image */
#endif
        return;
    }
#ifdef SR_LINUX_VK
    if (g_swap_idx >= 0 && g_swap_idx < 8) g_da_ok[g_swap_idx] = 0;  /* the full overlay may draw anywhere */
#endif
    target_begin(g_sview[g_swap_idx], g_img_ext.width, g_img_ext.height, 0);
    if (online_loading() || overlay_covers_screen()) {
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
#ifdef SR_VK_TOUCH
    for (int i = 0; i < nt; i++) {
        float px[4] = {ts[i].cx - ts[i].r, ts[i].cy - ts[i].r, ts[i].cx + ts[i].r, ts[i].cy + ts[i].r};
        if (ts[i].image >= 0 && ts[i].image < TOUCH_ICONS) {  /* a picture: premultiplied, faded by its opacity */
            const uint16_t* ic = k_touch_icon[ts[i].image];
            float uv[4] = {(float)ic[0] / TOUCH_ATLAS_W, 0, (float)(ic[0] + ic[1]) / TOUCH_ATLAS_W, (float)ic[2] / TOUCH_ATLAS_H};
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
#ifdef SR_LINUX_VK
    if (g_kms_scaled) {  /* the screen image holds only the unscaled picture: take it next frame, full */
        if (g_menu_shot) g_kms_force_full = 1;
        return;
    }
#endif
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
        if (g_dd_slot == (int)slot && wr == VK_SUCCESS) {
            g_dd_slot = -3;  /* done: one dump per run */
            static uint64_t px[DD_MAX];
            if (g_dd_n && vkGetQueryPoolResults(g_dev, g_dd_pool, 0, g_dd_n, sizeof px, px, 8,
                                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS)
                for (uint32_t k = 0; k < g_dd_n; k++) {
                    const DDRec* r = &g_dd[k];
                    rt_log("[dd] %u draw=%u m=%u pass=%u key=%016llX tag=%05X st=%u tex=%u fsel=%u idx=%u sc=%u px=%llu fmt=%016llX",
                           k, r->draw, r->merged, r->pass, (unsigned long long)r->key,
                           (unsigned)((r->key >> SPEC_SHIFT) & SPEC_TAG_MASK), r->st, r->ntex, r->fsel, r->nidx, r->sc,
                           (unsigned long long)px[k], (unsigned long long)r->fmts);
                }
            rt_log("[dd] end: %u draws", g_dd_n);
        }
        if (g_qpool && g_ts_written[slot]) {
            uint64_t ts[2];
            if (vkGetQueryPoolResults(g_dev, g_qpool, slot * 2, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && ts[1] > ts[0]) {
                uint64_t ns = (uint64_t)((double)(ts[1] - ts[0]) * g_props.limits.timestampPeriod);
#ifdef SR_LINUX_VK
                if (g_tl > 0 && wr == VK_SUCCESS) {
                    uint64_t now = platform_now_ns();
                    int64_t lag = (int64_t)(ts[0] - g_tl_sub[slot]);  /* < 0 only if the clocks differ */
                    if (lag < g_tl_skew_min) g_tl_skew_min = lag;
                    if (lag > 0) g_tl_lag += (uint64_t)lag;
                    if (g_tl_prev_end && ts[0] > g_tl_prev_end) {
                        g_tl_idle += ts[0] - g_tl_prev_end;
                        if (g_tl_sub[slot] > g_tl_prev_end) { g_tl_late += g_tl_sub[slot] - g_tl_prev_end; g_tl_nlate++; }
                    }
                    if (g_fr_wait_ns > 100000 && now > ts[1]) { g_tl_wake += now - ts[1]; g_tl_nwake++; }
                    g_tl_prev_end = ts[1];
                    g_tl_n++;
                }
#endif
                g_gpu_ns_sum += ns;
                g_last_gpu_ns = ns;
                if (ns > g_gpu_ns_max) g_gpu_ns_max = ns;
                g_gpu_frames++;
            }
            g_ts_written[slot] = 0;
        }
        uint32_t pn = g_pr_n[slot];
        uint64_t pts[PR_MAX];
        if (g_ppool && wr == VK_SUCCESS && pn > 1 &&
            vkGetQueryPoolResults(g_dev, g_ppool, slot * PR_MAX, pn, sizeof pts, pts, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            double per = g_props.limits.timestampPeriod;
            for (uint32_t k = 1; k < pn; k++) {
                if (pts[k] < pts[k - 1]) continue;
                uint64_t d = (uint64_t)((double)(pts[k] - pts[k - 1]) * per);
                unsigned lab = g_pr_lab[slot][k], kind = lab & 15u;
                g_pr_ns[kind] += d;
                g_pr_cnt[kind]++;
                if (kind == PR_EFB) {
                    g_pr_efb_ns[lab >> 4] += d;
                    g_pr_efb_cnt[lab >> 4]++;
                }
            }
            if (pts[pn - 1] > pts[0]) g_pr_tot_ns += (uint64_t)((double)(pts[pn - 1] - pts[0]) * per);
            g_pr_frames++;
        }
        g_pr_n[slot] = 0;
        vkResetFences(g_dev, 1, &g_fence[slot]);
        g_fenced[slot] = 0;
    }
#ifdef SR_LINUX_VK
    vz_release(slot);
#endif
    for (uint32_t i = 0; i < g_nretired[slot]; i++) {
        tex_destroy(g_retired[slot][i]);
        gx_texture_free(g_retired[slot][i]);
    }
    g_nretired[slot] = 0;
}

static unsigned g_tex_copies_sum, g_disp_copies_sum, g_tex_copy_log;
/* COPYPAD (SBC): an RGB565 EFB copy whose only use this frame is the GXC_TEXBLIT into a padded texture
 * (the speed-blur overlays, gx_texture.c g_padded) goes straight from the EFB into that texture's top left;
 * the padded texture then samples alpha as 1 through its view, as the copy texture itself does. Saves the
 * texture-to-texture blit and the alpha-fill pass on the region (one render pass each, every racing frame).
 * The copy texture is not written: it is restored from the padded corner if anything samples it later. */
static int g_copypad_dst = -1;
static void copypad_release(int did);
static unsigned g_copypad_n, g_copypad_restore;
static int copypad_on(void) {
    static int on = -1;
    if (on < 0) {
        on = !(getenv("SR_NO_COPYPAD") && atoi(getenv("SR_NO_COPYPAD")) > 0);
        if (!on) rt_log("[vk] SR_NO_COPYPAD: EFB copies to padded textures go through the copy texture");
    }
    return on;
}

static void efb_copy(const GxCmd* c, const GxUniforms* u) {
    uint32_t x = c->copy[0], y = c->copy[1], w = c->copy[2], h = c->copy[3];
    if ((g_pend_clr_c || g_pend_clr_d) && (c->copy[4] || (int)c->copy[8] >= 0)) {
        efb_begin_ex(0);
    }
    efb_end();
    if (c->copy[4]) {
        g_disp_copies_sum++;
        int limit = gx_online_picture_limit(0);
        g_render_counts_fps = limit != 0;
        if (gx_take_display_copy(limit)) {
            present_picture(c);
            prof_mark(PR_DISP);
        }
    } else if ((int)c->copy[8] >= 0) {
        g_tex_copies_sum++;
        VkImg* t = tex_prepare((int)c->copy[8]);
        if (t && t->live) {
            if (g_tex_copy_log < 12) {
                g_tex_copy_log++;
                uint32_t fmt = (((c->copy[9] >> 4) & 7u) | (((c->copy[9] >> 3) & 1u) << 3));
                rt_log("[vk] efb_tex_copy #%u: src=(%u,%u %ux%u) -> tex %d (%ux%u) fmt=0x%x clear=%u",
                       g_tex_copy_log, x, y, w, h, (int)c->copy[8], t->w, t->h, fmt, c->copy[5]);
            }
            /* COPYPAD: into the padded texture's corner (same size as `t`), `t` itself left as it was */
            if (g_copypad_dst >= 0 && tex_slot(g_copypad_dst)->pad_src1 != (int)c->copy[8] + 1) copypad_release(g_copypad_dst);
            VkImg* o = g_copypad_dst >= 0 ? tex_slot(g_copypad_dst) : t;
            to_layout(&g_efb, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            to_layout(o, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageBlit b = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{(int32_t)XSC(x), (int32_t)SC(y), 0}, {(int32_t)XSC(x + w), (int32_t)(SC(y) + SC(h)), 1}},
                             {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {(int32_t)t->w, (int32_t)t->h, 1}}};
            vkCmdBlitImage(g_cmd, g_efb.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, o->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                           VK_FILTER_LINEAR);
            uint32_t exec = c->copy[9];
            if ((((exec >> 4) & 7) | ((exec >> 3) & 1) << 3) == 4) {  /* RGB565 target: no alpha, swizzle samples as 1 */
                t->force_a1 = 1;
                img_view_a1(t);
            } else {
                t->force_a1 = 0;
            }
            if (t->stale_in1 && t->stale_in1 != g_copypad_dst + 1) {  /* its older picture elsewhere: superseded */
                VkImg* old = tex_slot(t->stale_in1 - 1);
                if (old->pad_src1 == (int)c->copy[8] + 1) old->pad_src1 = 0;
                t->stale_in1 = 0;
            }
            if (o != t) {
                o->force_a1 = 1;
                img_view_a1(o);
                o->pad_src1 = (int)c->copy[8] + 1;
                t->stale_in1 = g_copypad_dst + 1;
                g_copypad_n++;
            }
            to_layout(o, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            g_tex_valid = 0;
            prof_mark(PR_TEXCOPY);
        }
    }
    if (c->copy[5]) {  /* clear the copied rectangle */
        uint32_t argb = c->copy[6], cm = u->bp[0x41];
        float col[4] = {((argb >> 16) & 255) / 255.0f, ((argb >> 8) & 255) / 255.0f, (argb & 255) / 255.0f, (argb >> 24) / 255.0f};
        VkColorComponentFlags mask = ((cm >> 3) & 1 ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT) : 0) |
                                     ((cm >> 4) & 1 ? VK_COLOR_COMPONENT_A_BIT : 0);
        int clr_depth = ((u->bp[0x40] >> 4) & 1) != 0;
        int efb_alpha = (u->bp[0x43] & 7) == 1;
        /* Defer full-screen clears into the next render pass's LOAD_OP_CLEAR: avoids opening a second
         * render pass on V3D TBDR just to clear, and lets hardware TLB clear 64x64 tiles for free.
         * When RGB_MASK is set on RGB8_Z24 (no EFB alpha buffer) or on end-of-frame GXCopyDisp,
         * clearing RGBA with alpha=1 is equivalent and avoids a full-EFB load+Q_FILL+store pass. */
        int defer_rgb = (mask == RGB_MASK) && (!efb_alpha || c->copy[4]);
        if (g_dynamic && x == 0 && y == 0 && w >= EFB_WIDTH && h >= 448 && (mask == 15 || mask == 0 || defer_rgb)) {
            if (mask == 15 || defer_rgb) {
                g_pend_clr_c = 1;
                memcpy(g_pend_clr_col, col, sizeof col);
                if (defer_rgb) g_pend_clr_col[3] = 1.0f;
            }
            if (clr_depth) {
                g_pend_clr_d = 1;
                g_pend_clr_z = (float)c->copy[7] / 16777215.0f;
            }
        } else {
            static unsigned s_nondef_log;
            if (s_nondef_log < 12) {
                s_nondef_log++;
                rt_log("[vk] non-deferred EFB clear #%u: rect=(%u,%u %ux%u) mask=%u efb_alpha=%d copy4=%u copy8=%d clr_d=%d",
                       s_nondef_log, x, y, w, h, (unsigned)mask, efb_alpha, c->copy[4], (int)c->copy[8], clr_depth);
            }
            efb_begin_ex(0);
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
            if (clr_depth) {
                VkClearAttachment da = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, {.depthStencil = {(float)c->copy[7] / 16777215.0f, 0}}};
                vkCmdClearAttachments(g_cmd, 1, &da, 1, &rect);
            }
        }
    }
    g_bound = VK_NULL_HANDLE;
    g_dyn_valid = 0;
}

/* COPYPAD: copy texture `id` was not written (its picture went into a padded texture's corner): copy it
 * back before anything reads it or the padded texture's corner is overwritten */
static void copypad_restore(int id) {
    VkImg* t = tex_slot(id);
    if (!t->live || !t->stale_in1) return;
    int pid = t->stale_in1 - 1;
    t->stale_in1 = 0;
    VkImg* pd = tex_slot(pid);
    if (!pd->live || pd->pad_src1 != id + 1 || pd->w < t->w || pd->h < t->h) return;
    pd->pad_src1 = 0;
    to_layout(pd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy r = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {t->w, t->h, 1}};
    vkCmdCopyImage(g_cmd, pd->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    to_layout(pd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to_layout(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g_tex_valid = 0;
    g_copypad_restore++;
}

/* COPYPAD: the padded texture `did` is about to be written: give its corner's picture back to its copy texture */
static void copypad_release(int did) {
    VkImg* d = tex_slot(did);
    if (d->pad_src1) copypad_restore(d->pad_src1 - 1);
    d->pad_src1 = 0;
}

static void do_texblit(const GxCmd* c) {
    int sid = (int)c->copy[0], did = (int)c->copy[1];
    if (sid >= 0 && did >= 0 && tex_slot(sid)->stale_in1 == did + 1 && tex_slot(did)->pad_src1 == sid + 1) return;  /* COPYPAD did it */
    copypad_restore(sid);
    copypad_release(did);
    VkImg* s = tex_prepare(sid);
    VkImg* d = tex_prepare(did);
    GxTexture* sg = gx_texture_get(sid);
    GxTexture* dg = gx_texture_get(did);
    if (!s || !d || !s->live || !d->live || !sg || !dg || !sg->width || !dg->width || !sg->height || !dg->height) return;
    uint32_t sw = c->copy[2] * s->w / sg->width, sh = c->copy[3] * s->h / sg->height;
    uint32_t dw = c->copy[2] * d->w / dg->width, dh = c->copy[3] * d->h / dg->height;
    if (sw > s->w) sw = s->w;
    if (sh > s->h) sh = s->h;
    if (dw > d->w) dw = d->w;
    if (dh > d->h) dh = d->h;
    if (!sw || !sh || !dw || !dh) return;
    to_layout(s, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit b = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {(int32_t)sw, (int32_t)sh, 1}},
                     {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {(int32_t)dw, (int32_t)dh, 1}}};
    vkCmdBlitImage(g_cmd, s->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, d->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                   sw == dw && sh == dh ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    s->partner1 = sw == dw && sh == dh && sw == s->w && sh == s->h ? did + 1 : 0;
    if (s->force_a1) {
        if (dw == d->w && dh == d->h) {
            d->force_a1 = 1;
            img_view_a1(d);
        } else if (!d->force_a1) {
            to_layout(d, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            target_begin(d->view, d->w, d->h, 0);
            float px[4] = {0, 0, (float)dw, (float)dh}, one[4] = {0, 0, 0, 1};
            quad(Q_FILL, TGT_TEX, VK_COLOR_COMPONENT_A_BIT, VK_NULL_HANDLE, VK_NULL_HANDLE, (float)d->w, (float)d->h, px, NULL, one, NULL);
            rendering_end();
        }
    } else if (dw == d->w && dh == d->h) {
        d->force_a1 = 0;
    }
    to_layout(s, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to_layout(d, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g_tex_valid = 0;
    prof_mark(PR_TEXBLIT);
}

/* COPYPAD: the padded texture GXC_COPY `i` may write straight into, or -1. Either the GXC_TEXBLIT reading this
 * copy later in the frame, or (the speed blur: the copy ends frame N, the blit opens frame N+1) the padded texture
 * the last blit from this copy texture wrote. Only RGB565 copies (the padded texture samples alpha as 1 then, as
 * on the GameCube, where the game samples it as RGB565), 1:1, and only when nothing samples the copy texture after
 * the copy in this frame, nor the padded texture between the copy and the blit (or until the frame ends). */
static int copypad_pick(const GxFrame* f, uint32_t i, uint8_t* blit_done) {
    const GxCmd* c = &f->cmds[i];
    int tid = (int)c->copy[8], jb = -1;
    uint32_t ex = c->copy[9];
    if (c->copy[4] || tid < 0 || !copypad_on() || ((((ex >> 4) & 7) | ((ex >> 3) & 1) << 3)) != 4) return -1;
    uint32_t end = f->ncmds;
    for (uint32_t j = i + 1; j < f->ncmds; j++) {
        const GxCmd* nc = &f->cmds[j];
        if (nc->type == GXC_COPY && (int)nc->copy[8] == tid) {
            end = j;
            break;
        }
        if (nc->type == GXC_TEXBLIT && (!blit_done || !blit_done[j]) && (int)nc->copy[0] == tid) {
            if (jb >= 0) return -1;
            jb = (int)j;
        }
        if (nc->type == GXC_DRAW)
            for (int m = 0; m < 8; m++)
                if (nc->tex[m] == tid) return -1;
    }
    VkImg* t = tex_slot(tid);  /* no side effects here: still inside the EFB pass */
    if (!t->live) return -1;
    int did;
    if (jb >= 0) {
        did = (int)f->cmds[jb].copy[1];
        end = (uint32_t)jb;
    } else {
        if (!t->partner1) return -1;
        did = t->partner1 - 1;
    }
    for (uint32_t k = i + 1; k < end; k++) {
        const GxCmd* kc = &f->cmds[k];
        if (kc->type == GXC_DRAW) {
            for (int m = 0; m < 8; m++)
                if (kc->tex[m] == did) return -1;
        } else if (kc->type == GXC_TEXBLIT && (!blit_done || !blit_done[k]) &&
                   ((int)kc->copy[0] == did || (int)kc->copy[1] == did)) {
            return -1;
        } else if (kc->type == GXC_COPY && (int)kc->copy[8] == did) {
            return -1;
        }
    }
    uint32_t tw = t->w, th = t->h;
    VkImg* d = tex_slot(did);
    GxTexture* tg = gx_texture_get(tid);
    GxTexture* dg = gx_texture_get(did);
    if (!d->live || !tg || !dg || !dg->width || !dg->height || tw > d->w || th > d->h ||
        tg->width * d->w / dg->width != tw || tg->height * d->h / dg->height != th)
        return -1;
    if (jb >= 0) {  /* do_texblit's 1:1 case, the size it copies */
        const GxCmd* bc = &f->cmds[jb];
        if (bc->copy[2] != tg->width || bc->copy[3] != tg->height) return -1;
        if (blit_done) blit_done[jb] = 1;
    }
    return did;
}

/* Hoist upcoming GXC_TEXBLITs while outside an EFB render pass (g_in_efb == 0) so they never split
 * an EFB pass on V3D TBDR. Safe whenever no intervening draw samples `did` and no earlier skipped blit
 * writes `sid`. */
static void hoist_texblits(const GxFrame* f, uint32_t from_i, uint8_t* blit_done) {
    if (g_in_efb) return;
    for (uint32_t j = from_i; j < f->ncmds; j++) {
        const GxCmd* nc = &f->cmds[j];
        if (nc->type == GXC_COPY) {
            if (nc->copy[4] || (int)nc->copy[8] >= 0) break;
        } else if (nc->type == GXC_TEXBLIT && !blit_done[j]) {
            int sid = (int)nc->copy[0], did = (int)nc->copy[1];
            int conflict = 0;
            for (uint32_t k = from_i; k < j && !conflict; k++) {
                const GxCmd* kc = &f->cmds[k];
                if (kc->type == GXC_DRAW) {
                    for (int m = 0; m < 8; m++)
                        if (kc->tex[m] == did) { conflict = 1; break; }
                } else if (kc->type == GXC_TEXBLIT && !blit_done[k]) {
                    if ((int)kc->copy[1] == sid || (int)kc->copy[1] == did || (int)kc->copy[0] == did)
                        conflict = 1;
                }
            }
            if (!conflict) {
                do_texblit(nc);
                blit_done[j] = 1;
            }
        }
    }
}

static uint64_t g_busy_ns;
static unsigned g_busy_frames, g_draws_sum, g_vk_draws_sum;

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
    if (t->view_a1) vkDestroyImageView(g_dev, t->view_a1, NULL);
    vkDestroyImage(g_dev, t->img, NULL);
    if (t->mem) vkFreeMemory(g_dev, t->mem, NULL);
    memset(t, 0, sizeof *t);
}

/* everything device_setup made (and what frames made since), in reverse order; the instance and surface stay */
static void device_teardown(void) {
#ifdef SR_RPI4
    rpi4_pcsave_wait();  /* the pipeline cache save helper is done with the cache */
#endif
    vkDeviceWaitIdle(g_dev);  /* returns at once on a lost device */
#ifdef SR_LINUX_VK
    /* frames may still point into the vertex regions: their memory stays mapped, unused from here on */
    if (g_vz_map) rt_log("[vk] zero-copy vertices off (device torn down): copying from here on");
    g_vz_map = NULL;
#endif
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
    if (g_ppool) vkDestroyQueryPool(g_dev, g_ppool, NULL);
    g_ppool = VK_NULL_HANDLE;
    g_pr_n[0] = g_pr_n[1] = 0;
    vkDestroyDescriptorPool(g_dev, g_dpool_static, NULL);
    for (int i = 0; i < 2; i++) {
        for (uint32_t k = 0; k < g_dpool_n[i]; k++) {
            vkDestroyDescriptorPool(g_dev, g_dpool_frame[i][k], NULL);
            g_dpool_frame[i][k] = VK_NULL_HANDLE;
        }
        g_dpool_n[i] = g_dpool_cur[i] = 0;
    }
    tcache_reset();
    vkDestroyCommandPool(g_dev, g_cpool, NULL);
    for (int i = 0; i < 2; i++) {
        vkUnmapMemory(g_dev, g_smem[i]);
        vkDestroyBuffer(g_dev, g_sbuf[i], NULL);
        vkFreeMemory(g_dev, g_smem[i], NULL);
        vkDestroyFence(g_dev, g_fence[i], NULL);
        vkDestroySemaphore(g_dev, g_acq[i], NULL);
#ifdef SR_LINUX_VK
        if (g_kms_sem[i]) vkDestroySemaphore(g_dev, g_kms_sem[i], NULL);
        g_kms_sem[i] = VK_NULL_HANDLE;
#endif
        g_cb[i] = VK_NULL_HANDLE;
    }
    for (int i = 0; i < 36; i++) vkDestroySampler(g_dev, g_samp[i], NULL);
#ifdef SR_LINUX_VK
    for (int i = 0; i < MIPSAMP_CAP; i++)
        if (g_mipsamp[i].key) vkDestroySampler(g_dev, g_mipsamp[i].s, NULL);
#endif
    vkDestroyPipelineCache(g_dev, g_pcache, NULL);
    vkDestroyPipelineLayout(g_dev, g_pl_gx, NULL);
    vkDestroyPipelineLayout(g_dev, g_pl_quad, NULL);
    vkDestroyDescriptorSetLayout(g_dev, g_dsl_ubo, NULL);
    vkDestroyDescriptorSetLayout(g_dev, g_dsl_tex, NULL);
    vkDestroyDescriptorSetLayout(g_dev, g_dsl_one, NULL);
    for (int i = 0; i < GX_SPEC_COUNT; i++) {
        if (g_spec_sm[i] && g_spec_sm[i] != g_spec_single_sm[i]) vkDestroyShaderModule(g_dev, g_spec_sm[i], NULL);
        if (g_spec_nofog_sm[i]) vkDestroyShaderModule(g_dev, g_spec_nofog_sm[i], NULL);
        if (g_spec_single_sm[i]) vkDestroyShaderModule(g_dev, g_spec_single_sm[i], NULL);
        if (g_spec_single_nofog_sm[i]) vkDestroyShaderModule(g_dev, g_spec_single_nofog_sm[i], NULL);
        if (g_spec_single_linfog_sm[i]) vkDestroyShaderModule(g_dev, g_spec_single_linfog_sm[i], NULL);
        if (g_spec_alpha_sm[i]) vkDestroyShaderModule(g_dev, g_spec_alpha_sm[i], NULL);
    }
    memset(g_spec_sm, 0, sizeof g_spec_sm);
    memset(g_spec_nofog_sm, 0, sizeof g_spec_nofog_sm);
    memset(g_spec_single_sm, 0, sizeof g_spec_single_sm);
    memset(g_spec_single_nofog_sm, 0, sizeof g_spec_single_nofog_sm);
    memset(g_spec_single_linfog_sm, 0, sizeof g_spec_single_linfog_sm);
    memset(g_spec_alpha_sm, 0, sizeof g_spec_alpha_sm);
    VkShaderModule sm[22] = {g_sm_vs, g_sm_vs_2d, g_sm_vs_lit1_diff, g_sm_vs_lit1, g_sm_vs_lit2_2t, g_sm_vs_lit2_full, g_sm_vs_unlit,
                             g_sm_fs != g_sm_fs_single ? g_sm_fs : VK_NULL_HANDLE,
                             g_sm_fs_ind != g_sm_fs_ind_single ? g_sm_fs_ind : VK_NULL_HANDLE,
                             g_sm_fs_single, g_sm_fs_ind_single, g_sm_qvs, g_sm_tex, g_sm_fill, g_sm_touch,
                             g_sm_bright, g_sm_blur, g_sm_grade, g_sm_easu, g_sm_rcas, g_sm_fs_alpha, g_sm_fs_ind_alpha};
    for (int i = 0; i < 22; i++) if (sm[i]) vkDestroyShaderModule(g_dev, sm[i], NULL);
    g_sm_vs_2d = g_sm_vs_lit1_diff = g_sm_vs_lit1 = g_sm_vs_lit2_2t = g_sm_vs_lit2_full = g_sm_vs_unlit = VK_NULL_HANDLE;
    g_sm_fs = g_sm_fs_ind = g_sm_fs_single = g_sm_fs_ind_single = g_sm_fs_alpha = g_sm_fs_ind_alpha = VK_NULL_HANDLE;
    g_pend_clr_c = g_pend_clr_d = 0;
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
        g_pw_nkeys = g_nkeys;
        g_pw_keys = malloc(g_nkeys * sizeof *g_pw_keys);
        memcpy(g_pw_keys, g_keys, g_nkeys * sizeof *g_pw_keys);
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
#ifdef SR_LINUX_VK
    if (g_tl < 0) g_tl = getenv("SR_VK_TIMELINE") && atoi(getenv("SR_VK_TIMELINE")) > 0;
    if (g_tl > 0) {
        if (g_tl_exec_end && t_start > g_tl_exec_end) g_tl_starve += t_start - g_tl_exec_end;
        if (g_tl_prev_beg) { g_tl_period += t_start - g_tl_prev_beg; g_tl_nper++; }
        g_tl_prev_beg = t_start;
    }
#endif
    g_fr_pipe_ns = g_fr_wait_ns = g_fr_img_ns = g_fr_acq_ns = 0;
    g_fr_pipe_n = g_fr_img_n = 0;
    if (g_lost) device_recover();
    pipe_drain();
    slot_reclaim(g_slot);
    if (g_lost) device_recover();  /* found by the fence wait */
    g_s = settings_internal_scale();
#ifdef SR_LINUX_VK
    { const char* es = getenv("SR_VK_SCALE"); if (es) { float v = strtof(es, NULL); if (v >= 0.5f && v <= (float)EFB_SCALE) g_s = v; } }
#endif
    settings_set_window_aspect((float)g_ext.width / (float)g_ext.height);  /* the fit mode: the screen's */
    g_k = f->wide_k > 1.0f ? (f->wide_k < WIDE_K_MAX ? f->wide_k : WIDE_K_MAX) : 1.0f;
    g_cmd = g_cb[g_slot];
    vkResetCommandBuffer(g_cmd, 0);
    if (!g_push_desc) {
        uint64_t t_dp = platform_now_ns();
        dpool_reset();
        tcache_reset();
        g_ci_dpool += platform_now_ns() - t_dp;
    }
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VKC(vkBeginCommandBuffer(g_cmd, &bi));
    if (g_qpool) {
        vkCmdResetQueryPool(g_cmd, g_qpool, g_slot * 2, 2);
        vkCmdWriteTimestamp(g_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_qpool, g_slot * 2);
    }
    if (g_ppool) {
        vkCmdResetQueryPool(g_cmd, g_ppool, g_slot * PR_MAX, PR_MAX);
        g_pr_n[g_slot] = 0;
        g_pr_efb_ord = 0;
        g_prof_hold = 0;
        prof_mark(PR_START);  /* the reference: its own label is not counted */
    }
    g_passes = 0;
    g_stage_off = 0;
    g_in_efb = 0;
    g_tex_valid = 0;
    g_swap_idx = -1;
    uint8_t* cpu = g_smap[g_slot];

    /* vertices, then the index lists (draws past what fits are dropped) */
    uint32_t vbytes = f->nverts * (uint32_t)sizeof(GxVertex);
    VkBuffer vb_buf = g_sbuf[g_slot];
    VkDeviceSize vb_off = OFF_VTX;
    uint32_t ioff;
    uint64_t t_ci0 = platform_now_ns();
#ifdef SR_LINUX_VK
    if (g_vz_map && render_vk_vz_owns(f->verts)) {  /* zero-copy: the GPU reads the frame's region (g_vz_map) */
        int r = vz_region(f->verts);
        atomic_store(&g_vz_state[r], 1 + (int)g_slot);
        vb_buf = g_vz_buf;
        vb_off = (VkDeviceSize)r * VZ_BYTES;
        ioff = OFF_VTX;
        g_vz_frames++;
    } else
#endif
    {
        if (vbytes > SLOT_VTX / 2) {
            rt_log("[vk] frame has %u vertices, more than the buffer holds; truncated", f->nverts);
            vbytes = SLOT_VTX / 2 / sizeof(GxVertex) * sizeof(GxVertex);
        }
        memcpy(cpu + OFF_VTX, f->verts, vbytes);
        ioff = (OFF_VTX + vbytes + 255) & ~255u;
#ifdef SR_LINUX_VK
        g_vz_heap++;
#endif
    }
    uint32_t icap = (SLOT_VTX - ioff) / 4, ncopy = f->nidx < icap ? f->nidx : icap;
    memcpy(cpu + ioff, f->idx, (size_t)ncopy * 4);
    uint64_t t_ci1 = platform_now_ns();
    g_ci_vtx += t_ci1 - t_ci0;
    g_ci_nv += f->nverts;
    /* XF memory images, one per chunk table (as render_deko.c), plus verify GX_PTIDENTITY (0x5F4 -> word 0x274) */
    uint32_t nximg = f->nxtabs < SLOT_XFI / XF_IMAGE_BYTES ? f->nxtabs : SLOT_XFI / XF_IMAGE_BYTES;
    const uint32_t* chunks = f->xchunks;
#ifdef __SWITCH2__
    if (g_ip_on) chunks = ip_chunks(f);
#endif
    static uint8_t* xtab_pt_id;
    static uint32_t xtab_pt_cap;
    if (nximg > xtab_pt_cap) {
        xtab_pt_cap = nximg > 256 ? nximg : 256;
        xtab_pt_id = realloc(xtab_pt_id, xtab_pt_cap);
    }
    static const float k_id3x4[12] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    for (uint32_t t = 0; t < nximg; t++) {
        uint8_t* dst = cpu + OFF_XFI + (size_t)t * XF_IMAGE_BYTES;
        for (int k = 0; k < XF_IMAGE_CHUNKS; k++) {
            uint32_t pc = f->xtabs[t].xtab[k_xf_image_chunks[k]];
            if (pc < f->nxchunks) memcpy(dst + k * GX_XFM_CHUNK * 4, chunks + (size_t)pc * GX_XFM_CHUNK, GX_XFM_CHUNK * 4);
            else memset(dst + k * GX_XFM_CHUNK * 4, 0, GX_XFM_CHUNK * 4);
        }
        xtab_pt_id[t] = (memcmp(dst + 0x274 * 4, k_id3x4, sizeof k_id3x4) == 0);
    }
    uint64_t t_ci2 = platform_now_ns();
    g_ci_xf += t_ci2 - t_ci1;
    g_ci_nx += nximg;
    /* register blocks at the uniform alignment (CPU precomp for GX_VS_PRECOMP_FOV and GX_FS_PRECOMP) */
    uint32_t align = (uint32_t)g_props.limits.minUniformBufferOffsetAlignment;
    if (align < 16) align = 16;
    const uint32_t ustride = ((uint32_t)sizeof(GxUniforms) + align - 1) & ~(align - 1);
    int ubo_ok = f->nunis * ustride <= SLOT_UBO;
    if (ubo_ok) {
#ifdef SR_LINUX_VK
        const float one_f = 1.0f;
        uint32_t one_u;
        memcpy(&one_u, &one_f, 4);
#endif
        for (uint32_t i = 0; i < f->nunis; i++) {
            GxUniforms* dst = (GxUniforms*)(cpu + OFF_UBO + i * ustride);
            memcpy(dst, &f->unis[i], sizeof(GxUniforms));
#ifdef SR_LINUX_VK
            if (dst->xfr[0x26] == 0u) {
                float fs = f32(dst->xfr[0x7D]);
                if (fs > 0.0f && fs != 1.0f) {
                    float p2 = fabsf(f32(dst->xfr[0x22]));
                    if (p2 != 0.0f) {
                        float m = 1.0f / (tanf(fs * atanf(1.0f / p2)) * p2);
                        memcpy(&dst->xfr[0x7D], &m, 4);
                    } else {
                        dst->xfr[0x7D] = one_u;
                    }
                }
            }
            /* Pre-unpack TEV initial registers (r0..r3) -> xfr[0x60..0x6F] (uvec4 xfr[24..27]) */
            for (int r = 0; r < 4; r++) {
                uint32_t ra = dst->bp[0xE0 + 2 * r], bg = dst->bp[0xE1 + 2 * r];
                float v[4] = {
                    (float)((int32_t)((ra & 0x7FFu) << 21) >> 21) * (1.0f / 255.0f),
                    (float)((int32_t)(((bg >> 12) & 0x7FFu) << 21) >> 21) * (1.0f / 255.0f),
                    (float)((int32_t)((bg & 0x7FFu) << 21) >> 21) * (1.0f / 255.0f),
                    (float)((int32_t)(((ra >> 12) & 0x7FFu) << 21) >> 21) * (1.0f / 255.0f)
                };
                memcpy(&dst->xfr[0x60 + r * 4], v, 16);
            }
            /* Pre-unpack TEV konst registers (k0..k3) -> xfr[0x28..0x37] (uvec4 xfr[10..13]) */
            for (int k = 0; k < 4; k++) {
                uint32_t ra = dst->konst[2 * k], bg = dst->konst[2 * k + 1];
                float v[4] = {
                    (float)(ra & 255u) * (1.0f / 255.0f),
                    (float)((bg >> 12) & 255u) * (1.0f / 255.0f),
                    (float)(bg & 255u) * (1.0f / 255.0f),
                    (float)((ra >> 12) & 255u) * (1.0f / 255.0f)
                };
                memcpy(&dst->xfr[0x28 + k * 4], v, 16);
            }
            /* Precompute fog parameters -> xfr[0x58..0x5F] (uvec4 xfr[22..23]) */
            uint32_t f3 = dst->bp[0xF1];
            uint32_t fsel = (f3 >> 21) & 7u;
            if (fsel != 0u) {
                uint32_t ea = dst->bp[0xEE];
                uint32_t abits = (((ea >> 19) & 1u) << 31) | (((ea >> 11) & 0xFFu) << 23) | ((ea & 0x7FFu) << 12);
                uint32_t cbits = (((f3 >> 19) & 1u) << 31) | (((f3 >> 11) & 0xFFu) << 23) | ((f3 & 0x7FFu) << 12);
                float fa = f32(abits), fc = f32(cbits);
                float fp[4];
                if (((f3 >> 20) & 1u) == 0u) {
                    uint32_t bmag = dst->bp[0xEF] & 0xFFFFFFu;
                    uint32_t bshf = dst->bp[0xF0] & 31u;
                    float sc = ldexpf(1.0f, (int)bshf);
                    fp[0] = fa * sc * (16777216.0f / 16777215.0f);
                    fp[1] = (float)bmag * sc * (1.0f / 16777215.0f);
                } else {
                    fp[0] = fa * (16777215.0f / 16777216.0f);
                    fp[1] = 0.0f;
                }
                fp[2] = fc;
                fp[3] = 0.0f;
                memcpy(&dst->xfr[0x58], fp, 16);
                uint32_t fcol = dst->bp[0xF2];
                float fcv[4] = {
                    (float)((fcol >> 16) & 255u) * (1.0f / 255.0f),
                    (float)((fcol >> 8) & 255u) * (1.0f / 255.0f),
                    (float)(fcol & 255u) * (1.0f / 255.0f),
                    0.0f
                };
                memcpy(&dst->xfr[0x5C], fcv, 16);
            }
            /* alpha-test refs as floats for gx.frag ATEST_FAST -> xfr[0x5B] / xfr[0x5F] (the unused .w of uvec4
             * xfr[22] / xfr[23]): LEQUAL and GREATER compare the unfloored alpha with ref + 1 */
            uint32_t at = dst->bp[0xF3];
            for (int k = 0; k < 2; k++) {
                uint32_t fn = (at >> (16 + 3 * k)) & 7u;
                float r = (float)((at >> (8 * k)) & 255u) + ((fn == 3u || fn == 4u) ? 1.0f : 0.0f);
                memcpy(&dst->xfr[k ? 0x5F : 0x5B], &r, 4);
            }
#endif
        }
    }

#ifdef __SWITCH2__
    if (ubo_ok && g_ip_on) ip_states(cpu + OFF_UBO, ustride);
#endif

    uint64_t t_ci3 = platform_now_ns();
    g_ci_ubo += t_ci3 - t_ci2;
    g_ci_nu += f->nunis;
    /* textures this frame uses, before any rendering */
    int has_texblit = 0;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        if (f->cmds[i].type == GXC_DRAW) {
            for (int m = 0; m < 8; m++)
                if (f->cmds[i].tex[m] >= 0) {
                    tex_prepare(f->cmds[i].tex[m]);
                    copypad_restore(f->cmds[i].tex[m]);
                }
        } else if (f->cmds[i].type == GXC_TEXBLIT) {
            has_texblit = 1;
        }
    }
    static uint8_t* blit_done;
    static uint32_t blit_cap;
    if (has_texblit) {
        if (f->ncmds > blit_cap) {
            blit_cap = f->ncmds > 1024 ? f->ncmds : 1024;
            blit_done = realloc(blit_done, blit_cap);
        }
        memset(blit_done, 0, f->ncmds);
        hoist_texblits(f, 0, blit_done);
    }

    prof_mark(PR_START);  /* texture uploads and hoisted blits before the first draw */
    uint64_t t_rec = platform_now_ns();
    g_ci_tex += t_rec - t_ci3;
    const GxUniforms* cur = NULL;
    uint32_t cur_regs = ~0u, cur_xtab = ~0u;
    int cur_pt_id = 0;
    uint64_t cur_spec = 0;
    uint32_t dyn[2] = {0, 0};
    int sets_bound = 0;
    unsigned draws = 0, vk_draws = 0;
    g_fr_binds = 0;
    int dd_on = 0;
    uint32_t dd_pass = 0;
    if (g_dd_target == -2) g_dd_target = getenv("SR_VK_DRAWDUMP") ? atoi(getenv("SR_VK_DRAWDUMP")) : -1;
    if (g_dd_target >= 0 && g_dd_slot == -1 && f->in_race && g_dd_race++ == (uint32_t)g_dd_target) {
        VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_OCCLUSION, DD_MAX, 0};
        if (g_dd_pool || vkCreateQueryPool(g_dev, &qi, NULL, &g_dd_pool) == VK_SUCCESS) {
            vkCmdResetQueryPool(g_cmd, g_dd_pool, 0, DD_MAX);
            dd_on = 1;
            g_dd_n = 0;
            g_dd_slot = (int)g_slot;
        }
    }
    /* bloom / grading (post_process): after the last 3D draw before each picture (XFB copy), as render_gl.c */
    static uint32_t* post_at;
    static uint32_t post_cap;
    uint32_t npost = 0, ipost = 0;
    if (post_wanted() && ubo_ok) {
        int64_t last3d = -1;
        uint32_t ureg = ~0u;
        for (uint32_t i = 0; i < f->ncmds; i++) {
            const GxCmd* c = &f->cmds[i];
            if (c->type == GXC_STATE) ureg = c->a;
            else if (c->type == GXC_DRAW && ureg < f->nunis && f->unis[ureg].xfr[0x26] == 0) last3d = i;
            else if (c->type == GXC_COPY && c->copy[4]) {
                if (last3d >= 0) {
                    if (npost == post_cap) post_at = realloc(post_at, (post_cap = post_cap ? post_cap * 2 : 8) * sizeof *post_at);
                    post_at[npost++] = (uint32_t)last3d;
                }
                last3d = -1;
            }
        }
    }
    for (uint32_t i = 0; i < f->ncmds; i++) {
        if (ipost < npost && i > post_at[ipost]) {
            ipost++;
            post_process(f->in_race);
            sets_bound = 0;
        }
        const GxCmd* c = &f->cmds[i];
        switch (c->type) {
        case GXC_STATE: {
            if (!ubo_ok) { cur = NULL; break; }
            int spec_dirty = 0;
            if (c->b != cur_xtab) {
                cur_xtab = c->b;
                uint32_t t = nximg ? (c->b < nximg ? c->b : nximg - 1) : 0;
                dyn[1] = OFF_XFI + t * XF_IMAGE_BYTES;
                int npt = nximg ? xtab_pt_id[t] : 0;
                if (npt != cur_pt_id) { cur_pt_id = npt; spec_dirty = 1; }
                sets_bound = 0;
            }
            if (c->a != cur_regs) {
                cur_regs = c->a;
                cur = &f->unis[c->a];
                dyn[0] = OFF_UBO + c->a * ustride;
                spec_dirty = 1;
                sets_bound = 0;
            }
            if (spec_dirty && cur) {
                cur_spec = spec_bits(cur, cur_pt_id);
                static unsigned s_w3c_n, s_w3c_pt, s_w3c_lf, s_w3c_nf, s_w3c_vsv[8], s_w3c_done;
                if (!s_w3c_done && f->in_race) {
                    if (cur_pt_id) s_w3c_pt++;
                    if (cur_spec & LIN_FOG_FLAG) s_w3c_lf++;
                    if (cur_spec & NO_FOG_FLAG) s_w3c_nf++;
                    s_w3c_vsv[(cur_spec >> VS_SHIFT) & 7u]++;
                    if (++s_w3c_n == 20000) {
                        s_w3c_done = 1;
                        rt_log("[vk] W3C race fast-paths (20k states): pt_id=%u%% lin_fog=%u%% no_fog=%u%% vsv=[%u,%u,%u,%u,%u,%u,%u,%u]",
                               s_w3c_pt * 100 / s_w3c_n, s_w3c_lf * 100 / s_w3c_n, s_w3c_nf * 100 / s_w3c_n,
                               s_w3c_vsv[0], s_w3c_vsv[1], s_w3c_vsv[2], s_w3c_vsv[3],
                               s_w3c_vsv[4], s_w3c_vsv[5], s_w3c_vsv[6], s_w3c_vsv[7]);
                    }
                }
            }
            break;
        }
        case GXC_DRAW: {
            if (!cur || c->a + c->b > ncopy || vbytes < f->nverts * (uint32_t)sizeof(GxVertex)) break;
            int fresh = !g_in_efb;
            if (fresh) {
                int disc_d = 0;
                if (g_dynamic && ipost >= npost) {
                    uint32_t ureg = cur_regs;
                    for (uint32_t j = i + 1; j < f->ncmds; j++) {
                        const GxCmd* nc = &f->cmds[j];
                        if (nc->type == GXC_STATE) ureg = nc->a;
                        else if (nc->type == GXC_TEXBLIT) {
                            if (has_texblit && blit_done[j]) continue;
                            break;
                        } else if (nc->type == GXC_COPY) {
                            if (nc->copy[5] && nc->copy[0] == 0 && nc->copy[1] == 0 && nc->copy[2] >= EFB_WIDTH &&
                                nc->copy[3] >= 448 && ureg < f->nunis && ((f->unis[ureg].bp[0x40] >> 4) & 1))
                                disc_d = 1;
                            break;
                        }
                    }
                }
                efb_begin_ex(disc_d);
                dd_pass++;
                vkCmdBindVertexBuffers(g_cmd, 0, 1, &vb_buf, &vb_off);
                vkCmdBindIndexBuffer(g_cmd, g_sbuf[g_slot], ioff, VK_INDEX_TYPE_UINT32);
                g_tex_valid = 0;
                sets_bound = 0;
            }
            uint64_t key = state_key(cur, c->prim) | cur_spec;
#ifdef SR_LINUX_VK
            /* RGB not written (alpha-only passes, e.g. full-screen destination-alpha quads): fog only changes
             * o.rgb, so the no-fog shader gives the same alpha and blend alpha. SR_NO_MASKFOG=1 turns it off. */
            static int maskfog = -1;
            if (maskfog < 0) maskfog = !(getenv("SR_NO_MASKFOG") && atoi(getenv("SR_NO_MASKFOG")));
            if (maskfog && (key & SPEC_FLAG) && !(key & NO_FOG_FLAG) && ((key >> 23) & 7) == 0)
                key = (key & ~LIN_FOG_FLAG) | NO_FOG_FLAG;
            /* Dual-source draw that writes only alpha (constant alpha on, RGB masked): the SRC1 colour factors
             * never reach the EFB, and the stored alpha is BP42's (alpha factors ONE/ZERO or the subtract mode's
             * ONE/ONE). V3D has no dual-source hardware: Mesa reads the tile buffer and blends in the shader.
             * The alpha-pass shader (single source, o.a = BP42 alpha, same alpha test) stores the same alpha.
             * Depth-writing draws keep the old path (the alpha pass re-tests depth with EQUAL).
             * SR_NO_ALPHAONLY=1 turns it off. */
            static int alphaonly = -1;
            if (alphaonly < 0) alphaonly = !(getenv("SR_NO_ALPHAONLY") && atoi(getenv("SR_NO_ALPHAONLY")));
            if (alphaonly && g_dual_src && !(key & (SINGLE_SRC_FLAG | CONST_ALPHA_FLAG | ALPHA_PASS_FLAG)) &&
                ((key >> 23) & 15) == VK_COLOR_COMPONENT_A_BIT && !((key >> 28) & 1))
                key |= ALPHA_PASS_FLAG;
#endif
            if (!g_bound || key != g_cur_key) {
                VkPipeline p = gx_pipe(key);
                if (p != g_bound && !(g_bound && g_one_pipe)) {  /* SR_VK_ONEPIPE (test) */
                    g_fr_binds++;
                    VK_STEP("draw: vkCmdBindPipeline (key)", key);
                    vkCmdBindPipeline(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
                    g_bound = p;
                }
                g_cur_key = key;
            }
            if (!sets_bound) {
                VK_STEP("draw: vkCmdBindDescriptorSets uniforms (frame slot)", g_slot);
                vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl_gx, 0, 1, &g_ubo_set[g_slot], 2, dyn);
                sets_bound = 1;
            }
            VK_STEP("draw: viewport + scissor (draw number)", draws);
            apply_dynamic(cur);
            bind_textures(c, cur);
            if (draws >= g_draw_lo && draws < g_draw_hi) {
                /* Coalesce consecutive same-state, same-texture draws with contiguous index ranges
                 * (GameCube meshes emit many tiny triangle strips under identical GX state). */
                uint32_t first_idx = c->a, total_idx = c->b;
                unsigned merged = 1;
                uint32_t scan = i;
                while (scan + 1 < f->ncmds && (draws + merged) < g_draw_hi) {
                    if (ipost < npost && scan >= post_at[ipost]) break;
                    const GxCmd* nx = &f->cmds[scan + 1];
                    if (nx->type == GXC_TEXBLIT && has_texblit && blit_done[scan + 1]) {
                        scan++;
                        continue;
                    }
                    if (nx->type == GXC_STATE && nx->a == cur_regs && nx->b == cur_xtab) {
                        scan++;
                        continue;
                    }
                    if (nx->type == GXC_DRAW && nx->prim == c->prim &&
                        nx->a == first_idx + total_idx && first_idx + total_idx + nx->b <= ncopy &&
                        !memcmp(nx->tex, c->tex, sizeof c->tex)) {
                        total_idx += nx->b;
                        merged++;
                        scan++;
                        i = scan;
                        continue;
                    }
                    break;
                }
                VK_STEP("draw: vkCmdDrawIndexed (draw number)", draws);
                int dd_q = dd_on && g_dd_n < DD_MAX;
                if (dd_q) vkCmdBeginQuery(g_cmd, g_dd_pool, g_dd_n, VK_QUERY_CONTROL_PRECISE_BIT);
                vkCmdDrawIndexed(g_cmd, total_idx, 1, first_idx, 0, 0);
                if (dd_q) {
                    vkCmdEndQuery(g_cmd, g_dd_pool, g_dd_n);
                    DDRec* r = &g_dd[g_dd_n++];
                    r->key = key, r->draw = draws, r->merged = merged, r->nidx = total_idx, r->pass = dd_pass;
                    r->st = ((cur->bp[0x00] >> 10) & 15) + 1;
                    r->ntex = 0;
                    r->fmts = 0;  /* a byte per texmap: 0 none, FF EFB copy, FE other, else 1 + GX format | TLUT << 4 */
                    for (int m = 0; m < 8; m++) {
                        r->ntex += c->tex[m] >= 0;
                        GxTexture* dt = c->tex[m] >= 0 ? gx_texture_get(c->tex[m]) : NULL;
                        uint64_t b = !dt ? 0 : dt->is_copy ? 0xFF : dt->gx_fmt ? dt->gx_fmt : 0xFE;
                        r->fmts |= b << (8 * m);
                    }
                    r->fsel = (cur->bp[0xF1] >> 21) & 7;
                    r->sc = g_cur_sc.extent.width * g_cur_sc.extent.height;
                }
                vk_draws++;
                if (key & CONST_ALPHA_FLAG) {
                    /* Blend colour with TEV alpha, then store BP42's alpha separately:
                     * preserve the floor-opacity fix without dual-source blend hardware. */
                    VkPipeline ap = gx_pipe(key | ALPHA_PASS_FLAG);
                    VK_STEP("draw: alpha pass vkCmdBindPipeline (key)", key | ALPHA_PASS_FLAG);
                    vkCmdBindPipeline(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ap);
                    g_fr_binds++;
                    vkCmdDrawIndexed(g_cmd, total_idx, 1, first_idx, 0, 0);
                    vk_draws++;
                    g_bound = VK_NULL_HANDLE;
                }
                draws += merged;
            } else {
                draws++;
            }
            break;
        }
        case GXC_PRESENT:  /* the end of every frame; a picture only for the pre-boot Online screen (copy[4]). The */
            /* others have no copy target: as an EFB copy they wrote into texture 0 each frame (#42) */
            if (c->copy[4]) efb_copy(c, NULL);
            break;
        case GXC_COPY:
            if (cur) {
                g_copypad_dst = copypad_pick(f, i, has_texblit ? blit_done : NULL);
                efb_copy(c, cur);
                g_copypad_dst = -1;
                if (has_texblit && !g_in_efb) hoist_texblits(f, i + 1, blit_done);
                sets_bound = 0;
                g_tex_valid = 0;
            }
            break;
        case GXC_TEXBLIT: {  /* an EFB copy into the top left of a larger copy texture (gx_render.h) */
            if (has_texblit && blit_done[i]) break;
            efb_end();
            do_texblit(c);
            break;
        }
        default: break;
        }
    }
    efb_end();
    int presenting = g_swap_idx >= 0;
    int wsi_present = presenting;
#ifdef SR_LINUX_VK
    if (g_vk_mode == VK_MODE_HEADLESS) wsi_present = 0;
    int kms_now = g_vk_mode == VK_MODE_KMS && presenting;
    if (g_vk_mode == VK_MODE_KMS) wsi_present = 0;
#endif
    if (presenting) {
        g_presented++;
        g_menu_shot |= overlay_take_screenshot_request();  /* before the overlay: the next frame, menu closed */
        draw_overlay_and_touch();
        shot_request();
        if (wsi_present) barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
#ifdef SR_LINUX_VK
        if (kms_now) barrier(g_simg[g_swap_idx], VK_IMAGE_ASPECT_COLOR_BIT, &g_slayout[g_swap_idx], VK_IMAGE_LAYOUT_GENERAL);
#endif
    }
    prof_mark(PR_END);  /* overlay, screenshot copy, last barriers */
    if (g_qpool) {
        vkCmdWriteTimestamp(g_cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_qpool, g_slot * 2 + 1);
        g_ts_written[g_slot] = 1;
    }
    VK_STEP("vkEndCommandBuffer + vkQueueSubmit (frame slot)", g_slot);
    int ended = vk_ok(vkEndCommandBuffer(g_cmd), "vkEndCommandBuffer");
    uint64_t t_sub = platform_now_ns();
    VkPipelineStageFlags wst = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, wsi_present ? 1u : 0u, &g_acq[g_slot], &wst, 1, &g_cmd,
                       wsi_present ? 1u : 0u, wsi_present ? &g_sdone[g_swap_idx] : NULL};
#ifdef SR_LINUX_VK
    if (kms_now && g_kms_sem[g_slot]) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &g_kms_sem[g_slot];
    }
#endif
    if (ended && vk_ok(vkQueueSubmit(g_q, 1, &si, g_fence[g_slot]), "vkQueueSubmit")) g_fenced[g_slot] = 1;
    else { presenting = 0; wsi_present = 0; }  /* lost: the frame is dropped */
    uint64_t t_pres = platform_now_ns();
#ifdef SR_LINUX_VK
    if (g_tl > 0) g_tl_sub[g_slot] = t_sub;
#endif
    tl_mark('S', g_frames_done, (uint32_t)((t_pres - t_sub) / 1000), g_fr_binds);
#ifdef SR_LINUX_VK
    if (kms_now && presenting) kms_frame_present();
    else if (kms_now) kms_frame_drop();
#endif
    if (wsi_present) {
        uint32_t idx = (uint32_t)g_swap_idx;
        VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, NULL, 1, &g_sdone[idx], 1, &g_swap, &idx, NULL};
        VK_STEP("vkQueuePresentKHR (frame slot)", g_slot);
        VkResult r = vkQueuePresentKHR(g_q, &pi);
        VK_STEP("after vkQueuePresentKHR", 0);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_ERROR_SURFACE_LOST_KHR) g_swap_bad = 1;
        if (r == VK_ERROR_DEVICE_LOST) vk_ok(r, "vkQueuePresentKHR");
#ifdef SR_LINUX_VK
        if (!da_valid((int)idx))  /* else the bars are kept: the next present starts from PRESENT_SRC */
#endif
        g_slayout[idx] = VK_IMAGE_LAYOUT_UNDEFINED;  /* contents not kept between frames */
        g_swap_idx = -1;
    } else if (presenting) {
#ifdef SR_LINUX_VK
        if (!da_valid(g_swap_idx))
#endif
        g_slayout[g_swap_idx] = VK_IMAGE_LAYOUT_UNDEFINED;
        g_swap_idx = -1;
    }
#ifdef __SWITCH2__
    uint64_t native_present_end = platform_now_ns();
#endif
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
#ifdef SR_LINUX_VK
    if (g_tl > 0) g_tl_exec_end = t_end;
#endif
    g_ph_in += t_rec - t_start;
    g_ph_wait += g_fr_wait_ns;
    g_ph_rec += t_sub - t_rec - g_fr_acq_ns;
    g_ph_acq += g_fr_acq_ns;
    g_ph_sub += t_pres - t_sub;
    g_ph_pres += t_end - t_pres;
    g_busy_ns += busy;
    g_draws_sum += draws;
    g_vk_draws_sum += vk_draws;
    g_binds_sum += g_fr_binds;
    g_passes_sum += g_passes;
    if (busy > 50000000ull)
        rt_log("[hitch] render thread: a frame took %.0f ms (%u draws): %u new pipelines %.0f ms, GPU wait %.0f ms, "
               "%u new images %.0f ms, %u KB staged, %u pipeline switches; copy-in %.0f, recording %.0f, acquire %.0f, submit %.0f, present %.0f ms; last GPU frame %.1f ms%s",
               busy / 1e6, draws, g_fr_pipe_n, g_fr_pipe_ns / 1e6, g_fr_wait_ns / 1e6, g_fr_img_n, g_fr_img_ns / 1e6,
               g_stage_off >> 10, g_fr_binds, (t_rec - t_start) / 1e6, (t_sub - t_rec - g_fr_acq_ns) / 1e6, g_fr_acq_ns / 1e6,
               (t_pres - t_sub) / 1e6, (t_end - t_pres) / 1e6, g_last_gpu_ns / 1e6, g_pw_running ? " (prewarm still running)" : "");
    if (++g_busy_frames == 300) {
        if (g_up_n[0] + g_up_n[1] != g_up_n_logged) {  /* totals since start, when new textures came in */
            g_up_n_logged = g_up_n[0] + g_up_n[1];
            rt_log("[vk] texture uploads: %u BC1 (%llu KB), %u RGBA (%llu KB)", g_up_n[1], g_up_kb[1], g_up_n[0], g_up_kb[0]);
        }
        if (g_copypad_n || g_copypad_restore) {
            rt_log("[vk] copypad: %u EFB copies straight into a padded texture, %u copy textures restored", g_copypad_n,
                   g_copypad_restore);
            g_copypad_n = g_copypad_restore = 0;
        }
        rt_log("[vk] %.2f ms/frame on the render thread, %u draws/frame (%u vk draws, %u pipeline switches), %u pipelines, %u frames presented; "
               "specialized shaders for %llu of %llu states", g_busy_ns / 300 / 1e6,
               g_draws_sum / 300, g_vk_draws_sum / 300, g_binds_sum / 300, g_pipes_total, g_presented, g_spec_hits, g_spec_hits + g_spec_misses);
        g_spec_hits = g_spec_misses = 0;
        rt_log("[vk]   parts, ms/frame: copy-in %.2f (fence wait %.2f), recording %.2f, acquire %.2f, submit %.2f, present %.2f",
               g_ph_in / 300 / 1e6, g_ph_wait / 300 / 1e6, g_ph_rec / 300 / 1e6, g_ph_acq / 300 / 1e6, g_ph_sub / 300 / 1e6,
               g_ph_pres / 300 / 1e6);
        g_ph_in = g_ph_rec = g_ph_acq = g_ph_sub = g_ph_pres = g_ph_wait = 0;
        rt_log("[vk]   copy-in split, ms/frame: descriptor pool reset %.2f (%llu texture sets/frame), vertices %.2f (%llu/frame), "
               "XF images %.2f (%llu), register blocks %.2f (%llu), textures %.2f",
               g_ci_dpool / 300 / 1e6, (unsigned long long)(g_ci_nds / 300), g_ci_vtx / 300 / 1e6, (unsigned long long)(g_ci_nv / 300),
               g_ci_xf / 300 / 1e6, (unsigned long long)(g_ci_nx / 300), g_ci_ubo / 300 / 1e6, (unsigned long long)(g_ci_nu / 300),
               g_ci_tex / 300 / 1e6);
        g_ci_dpool = g_ci_vtx = g_ci_xf = g_ci_ubo = g_ci_tex = g_ci_nds = g_ci_nv = g_ci_nx = g_ci_nu = 0;
#ifdef SR_LINUX_VK
        rt_log("[vk]   zero-copy vertices: %u frames from a region, %u copied (vertices above: index copy only when in a region)",
               g_vz_frames, g_vz_heap);
        g_vz_frames = g_vz_heap = 0;
#endif
        if (g_gpu_frames)
            rt_log("[vk]   GPU %.2f ms/frame (max %.2f), %.1f EFB passes/frame (%.1f tex copies, %.1f disp copies)",
                   g_gpu_ns_sum / g_gpu_frames / 1e6, g_gpu_ns_max / 1e6,
                   g_passes_sum / 300.0, g_tex_copies_sum / 300.0, g_disp_copies_sum / 300.0);
#ifdef SR_LINUX_VK
        if (g_da > 0) {
            rt_log("[vk]   present area: %u on the picture's tiles, %u full (bars cleared)", g_da_parts, g_da_fulls);
            g_da_parts = g_da_fulls = 0;
        }
        if (g_tl > 0 && g_tl_n) {
            rt_log("[vk]   timeline, ms/frame over %u: period %.2f, GPU idle between frames %.2f (submit after the previous "
                   "GPU end in %u frames: %.2f of it), submit->GPU start %.2f, GPU end->fence wake %.2f (%u waits), "
                   "render thread waiting for a frame %.2f; clock check: min submit->start %.3f ms",
                   g_tl_n, g_tl_nper ? g_tl_period / g_tl_nper / 1e6 : 0.0, g_tl_idle / g_tl_n / 1e6, g_tl_nlate,
                   g_tl_late / g_tl_n / 1e6, g_tl_lag / g_tl_n / 1e6, g_tl_nwake ? g_tl_wake / g_tl_nwake / 1e6 : 0.0,
                   g_tl_nwake, g_tl_starve / 300 / 1e6, g_tl_skew_min / 1e6);
            g_tl_idle = g_tl_late = g_tl_lag = g_tl_wake = g_tl_starve = g_tl_period = 0;
            g_tl_n = g_tl_nlate = g_tl_nwake = g_tl_nper = 0;
            g_tl_skew_min = INT64_MAX;
        }
#endif
        if (g_pr_frames) {
            char b[512];
            int o = snprintf(b, sizeof b, "[vk]   GPU segments ms/frame (%u frames, total %.2f):", g_pr_frames, g_pr_tot_ns / g_pr_frames / 1e6);
            for (int k = 1; k < PR_KINDS && o < (int)sizeof b; k++)
                if (g_pr_cnt[k])
                    o += snprintf(b + o, sizeof b - o, " %s %.2f (x%.1f)", k_pr_name[k], g_pr_ns[k] / g_pr_frames / 1e6,
                                  (double)g_pr_cnt[k] / g_pr_frames);
            if (g_pr_cnt[PR_START] && o < (int)sizeof b)
                o += snprintf(b + o, sizeof b - o, " start %.2f", g_pr_ns[PR_START] / g_pr_frames / 1e6);
            for (int k = 0; k < PR_EFB_ORD && o < (int)sizeof b; k++)
                if (g_pr_efb_cnt[k])
                    o += snprintf(b + o, sizeof b - o, " | efb#%d %.2f ms in %u%%", k, g_pr_efb_ns[k] / (double)g_pr_efb_cnt[k] / 1e6,
                                  g_pr_efb_cnt[k] * 100 / g_pr_frames);
            rt_log("%s", b);
            memset(g_pr_ns, 0, sizeof g_pr_ns);
            memset(g_pr_cnt, 0, sizeof g_pr_cnt);
            memset(g_pr_efb_ns, 0, sizeof g_pr_efb_ns);
            memset(g_pr_efb_cnt, 0, sizeof g_pr_efb_cnt);
            g_pr_tot_ns = 0;
            g_pr_frames = 0;
        }
        g_gpu_ns_sum = g_gpu_ns_max = 0;
        g_gpu_frames = g_passes_sum = g_tex_copies_sum = g_disp_copies_sum = 0;
        g_busy_ns = 0;
        g_draws_sum = 0;
        g_vk_draws_sum = 0;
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
#ifdef SR_LINUX_VK
    vz_attach(f);
#endif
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
    if (g_win) SDL_DestroyWindow(g_win);
    g_win = NULL;
    SDL_Quit();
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
#ifdef SR_VK_TOUCH
        touch_event(&e, w, h);
#else
        (void)w; (void)h;
#endif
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
#elif defined(SR_LINUX_VK)
    const char* hl = getenv("SR_VK_HEADLESS");
    if (hl && atoi(hl)) {
        g_vk_mode = VK_MODE_HEADLESS;
    } else if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) {
        g_vk_mode = VK_MODE_DISPLAY;
        /* default: own KMS, the picture at its own size scaled by the display controller (+15% fps on the TV at
         * 1080p 1.25x); SR_NO_KMSSCALE=1: VK_KHR_display, the GPU scales the picture */
        const char* nk = getenv("SR_NO_KMSSCALE");
        if (nk && atoi(nk) > 0) rt_log("[kms] off (SR_NO_KMSSCALE): VK_KHR_display, the GPU scales the picture");
        else {
            const char* ew = getenv("SR_VK_WIDTH"), *eh = getenv("SR_VK_HEIGHT"), *nc = getenv("SR_NO_DISPLAY_CAP");
            uint32_t ww = (ew && atoi(ew) > 0) ? (uint32_t)atoi(ew) : 0u, wh = (eh && atoi(eh) > 0) ? (uint32_t)atoi(eh) : 0u;
            if (kms_open(ww, wh, !(nc && atoi(nc)), &g_disp_w, &g_disp_h)) {
                g_vk_mode = VK_MODE_KMS;
                const char* kf = getenv("SR_KMS_FULL");
                g_kms_scale = !(kf && atoi(kf) > 0);
                if (g_kms_scale && (getenv("SR_SHOTS") || getenv("SR_SCREENSHOT"))) {
                    g_kms_scale = 0;
                    rt_log("[kms] SR_SHOTS: every frame full (screenshots of the screen image)");
                }
                rt_log("[kms] direct KMS: %ux%u @ %u Hz, connector %u, crtc %u, primary plane %u, overlay plane %u", g_disp_w, g_disp_h,
                       g_kms.mode.vrefresh, g_kms.conn, g_kms.crtc, g_kms.primary, g_kms.overlay);
            } else rt_log("[kms] not available: VK_KHR_display, the GPU scales the picture");
        }
    } else {
        g_vk_mode = VK_MODE_SDL;
    }
    if (g_vk_mode == VK_MODE_SDL) {
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) rt_fatal("SDL video: %s", SDL_GetError());
        Uint32 wflags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE;
        if (!getenv("SR_WINDOWED")) wflags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
        g_win = SDL_CreateWindow("Sonic Riders", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720, wflags);
        if (!g_win) rt_fatal("SDL_CreateWindow: %s", SDL_GetError());
        SDL_DisableScreenSaver();
    }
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
#ifdef SR_LINUX_VK
        vz_detach(f);
#endif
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
#ifndef __SWITCH2__
#ifdef SR_RPI4
    cpu_set_t syspin_old;  /* SDL's helper threads are born on cpu0 (rpi4_syspin.h; SR_NO_SYSPIN=1: all cores) */
    int syspin = rpi4_syspin_begin(&syspin_old);
#endif
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) rt_fatal("SDL_Init: %s", SDL_GetError());
#ifdef SR_RPI4
    rpi4_syspin_end(syspin, &syspin_old);
#endif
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
void render_main_loop(void) { render_thread(NULL); }
#endif
