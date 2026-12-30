/* Desktop backend: SDL2 window + OpenGL 3.3 core on a render thread, executing the frames built by
 * gx_render.c. The EFB is an FBO at EFB_SCALE x the native 640x528, stored top row first (the GX
 * y axis is flipped in the vertex shader), so EFB copies and texture memory share one orientation.
 *
 * SR_HEADLESS=1: no window (frames are recycled at once). SR_SCREENSHOT=N: save the Nth presented
 * frame as build/shot_N.png. */
#include <SDL.h>
#include <SDL_opengl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#include "gx.h"
#include "gx_render.h"
#include "gx_shader_key.h"
#include "gx_shaders_gl.h"  /* generated: tools/embed_shaders.py */
#include "overlay.h"
#include "online_boot.h"
#include "runtime.h"
#include "drop_report.h"
#include "settings.h"
#include "pc_picture.h"
#include "fsr1_gl.h"  /* AMD FSR 1 shaders (MIT) */
#include <time.h>
#include "third_party/stb_image_write.h"  /* tester problem pictures; implementation in texpack.c */
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

void input_init(void);
void input_pump(void);

/* internal resolution: g_sc x the native 640x528 (setting pc_scale, F1 menu; applied between frames, efb_config) */
static int g_sc = 2;
/* Reconstruct into a separate full-size target at the post point. The HUD uses
 * that target until display copy, then the game clears the original EFB. */
static int g_output_sc, g_hud_sc;
static GLuint g_output_fbo, g_output_tex, g_output_depth;
#define EFB_SCALE (g_hud_sc ? g_hud_sc : g_sc)
/* anti-aliasing (setting msaa): with g_samples > 1 the game draws into multisampled renderbuffers (g_ms_fbo),
 * resolved into the EFB textures (g_fbo) before a copy reads them (efb_resolve) */
static int g_samples = 1, g_max_samples = 1;
static unsigned g_ms_fbo, g_ms_rb[2];
#define DRAW_FBO (g_hud_sc ? g_output_fbo : g_samples > 1 ? g_ms_fbo : g_fbo)
#define EFB_H (EFB_HEIGHT * EFB_SCALE)
/* the wide screen modes (gx_render.h GX_XR_WIDE_K): the EFB is 640 x k wide (in GX units), k from the
 * frame; X of viewports, scissors and copies is scaled by it */
static float g_wide_k = 1.0f;     /* this frame's */
static int g_in_race;             /* this frame's: bloom only in races (menus with lit models went white) */
static float g_efb_k = 0.0f;      /* the EFB textures' */
static int efb_w(float k) { return (int)(EFB_WIDTH * k + 0.5f) * EFB_SCALE; }
static int wx(int x) { return (int)((float)x * g_wide_k + 0.5f) * EFB_SCALE; }  /* GX X -> EFB pixels */

/* ---- GL functions beyond 1.1 ---- */
#define GLFUNCS(X) \
    X(PFNGLGENQUERIESPROC, glGenQueries) X(PFNGLBEGINQUERYPROC, glBeginQuery) X(PFNGLENDQUERYPROC, glEndQuery) \
    X(PFNGLGETQUERYOBJECTUIVPROC, glGetQueryObjectuiv) X(PFNGLFENCESYNCPROC, glFenceSync) \
    X(PFNGLCLIENTWAITSYNCPROC, glClientWaitSync) X(PFNGLDELETESYNCPROC, glDeleteSync) \
    X(PFNGLGENBUFFERSPROC, glGenBuffers) X(PFNGLBINDBUFFERPROC, glBindBuffer) X(PFNGLBUFFERDATAPROC, glBufferData) X(PFNGLBUFFERSUBDATAPROC, glBufferSubData) \
    X(PFNGLBUFFERSUBDATAPROC, glBufferSubData) X(PFNGLBINDBUFFERRANGEPROC, glBindBufferRange) \
    X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) \
    X(PFNGLCREATESHADERPROC, glCreateShader) X(PFNGLSHADERSOURCEPROC, glShaderSource) X(PFNGLCOMPILESHADERPROC, glCompileShader) \
    X(PFNGLGETSHADERIVPROC, glGetShaderiv) X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
    X(PFNGLATTACHSHADERPROC, glAttachShader) X(PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation) X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) X(PFNGLUSEPROGRAMPROC, glUseProgram) \
    X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) X(PFNGLUNIFORM1IPROC, glUniform1i) \
    X(PFNGLGETUNIFORMBLOCKINDEXPROC, glGetUniformBlockIndex) X(PFNGLUNIFORMBLOCKBINDINGPROC, glUniformBlockBinding) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
    X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer) X(PFNGLACTIVETEXTUREPROC, glActiveTexture) \
    X(PFNGLBLENDFUNCSEPARATEPROC, glBlendFuncSeparate) X(PFNGLBLENDEQUATIONPROC, glBlendEquation)     X(PFNGLTEXBUFFERPROC, glTexBuffer) \
    X(PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers) X(PFNGLBINDRENDERBUFFERPROC, glBindRenderbuffer) \
    X(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, glRenderbufferStorageMultisample) \
    X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer) \
    X(PFNGLUNIFORM1FPROC, glUniform1f) X(PFNGLUNIFORM2FPROC, glUniform2f) X(PFNGLUNIFORM2IPROC, glUniform2i) X(PFNGLUNIFORM4FPROC, glUniform4f) \
    X(PFNGLGENERATEMIPMAPPROC, glGenerateMipmap)
#define DECL(t, n) static t p_##n;
GLFUNCS(DECL)
#undef DECL

static SDL_Window* g_win;
#define XFM_UNIT 8  /* texture unit of the XF memory chunk pool (a buffer texture) */
static GLuint g_xfm_buf, g_xfm_tex;
static uint8_t* g_ubo_staging;
static size_t g_ubo_staging_cap;
static GLuint g_ubo_xt;  /* the XF chunk tables (GxXTab), uniform block binding 1 */
static GLuint g_ibo;     /* the frame's index lists */
/* the presented picture at window size: screenshots read it, then it is copied to the window (whose
 * own framebuffer has no contents while minimized) */
static GLuint g_pres_fbo, g_pres_tex;
static int g_pres_w, g_pres_h;

static void pres_target(int w, int h) {
    if (!g_pres_fbo) {
        p_glGenFramebuffers(1, &g_pres_fbo);
        glGenTextures(1, &g_pres_tex);
    }
    if (w != g_pres_w || h != g_pres_h) {
        glBindTexture(GL_TEXTURE_2D, g_pres_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_pres_fbo);
        p_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_pres_tex, 0);
        g_pres_w = w; g_pres_h = h;
    }
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_pres_fbo);
}
static GLuint g_prog, g_vao, g_vbo, g_ubo, g_fbo, g_efb_color, g_efb_depth, g_copy_fbo;
static GLint g_ubo_align = 256;
static GLuint* g_gltex;
static uint32_t* g_gltex_gen;
static int g_gltex_cap;

static mtx_t g_lock;
static cnd_t g_cv;
static int g_render_ready;
static void gs_texpar_reset(int id);  /* GL state cache (below): a texture name was made again */
static unsigned g_fr_merged;  /* game draws sent together with the one before (main draw loop), for the [perf] line */
/* One is filled by the game, one waits, one is drawn, one is spare. In-between pictures hold two (A and B): with four in all there was no
 * spare, and the game stood still until the drawing in hand was over, every time that took longer than its own idle time (2026-12-29). */
#define NFRAMES 5
static GxFrame g_frames[NFRAMES];
static GxFrame* g_free[NFRAMES];
static int g_nfree;
static GxFrame* g_pending;
static volatile int g_quit;
static int g_headless;
static int g_shot_at;
static int g_shot_list[512 + 32], g_nshots;  /* SR_SCREENSHOT list (up to 512), + SR_SKIPSCAN's 32 */
/* SR_SKIPSCAN=FRAME,STEP: from presented frame FRAME on, frame FRAME+k leaves out draws k*STEP up to
 * (k+1)*STEP and is saved as a screenshot (finding the draws behind a visual problem; debugging) */
static int g_scan_at, g_scan_step;  /* SR_SCREENSHOT=N[,N...]: the presented frames to save */
/* SR_SKIPSAME=N,STEP[,FIRST] (debugging): frame N is drawn again once per block of STEP draws, without that
 * block, each saved as build/same_N_<block>.png: which draws make a difference, on one exact frame */
static int g_same_at, g_same_step, g_same_first, g_same_k = -1;  /* ,FIRST: start at draw FIRST */
/* SR_GLCHECK=<frame>[,...] (test): that frame drawn three more times: plain (no state cache, no merged draws: k 0),
 * plain again (k 2) and fast (k 1), saved as build/same_<frame>_00/02/01.png. 02 and 01 must be byte-identical (both
 * follow a full drawing of the same frame; a race frame reads copies its own drawing made, so 00 can differ). */
static int g_glcheck[16], g_nglcheck, g_glcheck_k = -1;
static unsigned g_presented;

/* Asynchronous timer queries cover drawing and GL/Vulkan interop, ending
 * before overlay, screenshot readback and swap. A busy slot is never waited on. */
static PcPictureInfo g_picture;
static PcPhoto g_photo;
static int g_photo_draw, g_city_ready;
static unsigned g_audit_ns;      /* SR_AUDIT: the newest GPU time read back */
static char g_audit_path[128];  /* SR_AUDIT: save the next shown picture here */
PcPhoto* render_pc_photo(void) { return &g_photo; }
static PcBudget g_budget;
static int g_quality, g_rt_shadow, g_rt_contact, g_bounce;
static GLuint g_clock_queries[8];
static unsigned g_clock_epoch, g_clock_stamp[8];
static int g_clock_slot, g_clock_active;
static GLsync g_last_draw;
const PcPictureInfo* render_pc_picture_info(void) { return &g_picture; }

static void pc_timer_end(void) {
    if (!g_clock_active) return;
    p_glEndQuery(GL_TIME_ELAPSED);
    g_clock_stamp[g_clock_slot] = g_clock_epoch;
    g_clock_slot = (g_clock_slot + 1) % 8;
    g_clock_active = 0;
}

/* ---- tester logs (2026-12-14, user: "whatever issues they report you're able to catch it in-game and read it in
 * the log"). Every 10 s of racing one [picture] line: preset, GPU time, drawn FPS, automatic detail level. Every
 * picture-setting change: one [picture] settings line. F9 ("Mark a problem"): the picture on screen saved small as
 * reports/problem-N.jpg plus a [tester] line with all of the above; the bug report zip carries the pictures. */
static int g_mark_request;
static void tester_window(int* w, int* h) { SDL_GetWindowSize(g_win, w, h); }
static struct { double sum, max; int n, level_max; } g_tstat;
static void tester_gpu_sample(float ms, int level) {
    g_tstat.sum += ms, g_tstat.n++;
    if (ms > g_tstat.max) g_tstat.max = ms;
    if (level > g_tstat.level_max) g_tstat.level_max = level;
}
static float g_tester_fps;  /* drawn pictures per second over the last period */
static void tester_tick(void) {
    static uint64_t t0;
    static unsigned p0;
    static char last[1400];
    uint64_t now = SDL_GetTicks64();
    static long mark_at = -2;  /* tests: SR_MARK_AT=<picture> presses F9 there, then saves a bug report */
    if (mark_at == -2) mark_at = getenv("SR_MARK_AT") ? atol(getenv("SR_MARK_AT")) : -1;
    if (mark_at > 0 && g_presented >= (unsigned long)mark_at) { mark_at = 0; g_mark_request = 2; }
    if (!overlay_menu_open()) {
        char d[1400];
        settings_pc_describe(d, sizeof d);
        if (strcmp(d, last)) {
            snprintf(last, sizeof last, "%s", d);
            rt_log("[picture] settings: %s", d);
        }
    }
    if (!g_in_race || !t0) { t0 = now, p0 = g_presented, g_tstat.sum = g_tstat.max = 0, g_tstat.n = g_tstat.level_max = 0; return; }
    if (now - t0 < 10000) return;
    g_tester_fps = (float)(g_presented - p0) * 1000.0f / (float)(now - t0);
    int tw = 0, th = 0;
    tester_window(&tw, &th);
    if (g_tstat.n)
        rt_log("[picture] %s: GPU %.1f ms avg, %.1f max; %.0f pictures/s; automatic detail cut %d (0 = none); %dx%d",
               pc_preset_names[settings_pc_current_preset()], g_tstat.sum / g_tstat.n, g_tstat.max, g_tester_fps,
               g_tstat.level_max, tw, th);
    t0 = now, p0 = g_presented, g_tstat.sum = g_tstat.max = 0, g_tstat.n = g_tstat.level_max = 0;
}
void platform_mark_add(const char* path);  /* platform_host.c: the bug report zip takes these pictures */
static void tester_mark(int ww, int wh, int test_report) {
    static int count;
    uint8_t* px = malloc((size_t)ww * wh * 4);
    if (!px) return;
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_pres_fbo);
    glReadPixels(0, 0, ww, wh, GL_RGBA, GL_UNSIGNED_BYTE, px);
    /* at most 1280 wide, box-averaged, rows flipped (GL is bottom first), RGB for JPEG */
    int f = (ww + 1279) / 1280, w = ww / f, h = wh / f;
    uint8_t* out = malloc((size_t)w * h * 3);
    for (int y = 0; out && y < h; y++)
        for (int x = 0; x < w; x++)
            for (int c = 0; c < 3; c++) {
                unsigned sum = 0;
                for (int j = 0; j < f; j++)
                    for (int i = 0; i < f; i++) sum += px[((size_t)(wh - 1 - (y * f + j)) * ww + (x * f + i)) * 4 + c];
                out[((size_t)y * w + x) * 3 + c] = (uint8_t)(sum / (unsigned)(f * f));
            }
    free(px);
    if (!out) return;
#ifdef _WIN32
    _mkdir("reports");
#else
    mkdir("reports", 0755);
#endif
    char path[64], d[1400];
    count++;
    time_t t = time(NULL);
    snprintf(path, sizeof path, "reports/problem-%d-%ld.jpg", count, (long)t);
    int ok = stbi_write_jpg(path, w, h, 3, out, 82);
    free(out);
    settings_pc_describe(d, sizeof d);
    rt_log("[tester] PROBLEM #%d marked (F9): %s; game frame %u, in race %d, menu %d; GPU %.1f ms (avg %.1f), %.0f pictures/s, "
           "automatic detail cut %d; window %dx%d; picture %s",
           count, path, vi_field_count(), g_in_race, overlay_menu_open(), g_budget.last,
           g_tstat.n ? g_tstat.sum / g_tstat.n : 0.0, g_tester_fps, g_budget.level, ww, wh, ok ? "saved" : "NOT saved");
    rt_log("[tester] PROBLEM #%d settings: %s", count, d);
    if (ok) platform_mark_add(path);
    char msg[160];
    snprintf(msg, sizeof msg, "Problem #%d marked. When done, send a bug report: F1 > Report a bug.", count);
    overlay_join_notice(msg);
    if (test_report) { int platform_bug_report(char* name, size_t n); char z[64]; platform_bug_report(z, sizeof z); }
}

const char* render_gpu_name(void) { return g_picture.gpu; }  /* bug report info.txt */

static void pc_prepare(void) {
    tester_tick();
    static int last_mode = -1, last_scale, last_taa, last_race, debug = -1;
    static int forced = -1, benchmark;
    int mode = g_settings.pc_adapt;
    if (debug < 0) {
        debug = getenv("SR_QUALITY_LOG") != NULL;
        benchmark = getenv("SR_PERFTEST") != NULL;
        if (getenv("SR_QUALITY_LEVEL")) forced = atoi(getenv("SR_QUALITY_LEVEL"));
    }
    if (last_mode != mode || last_scale != g_settings.pc_scale || last_taa != g_settings.taa || last_race != g_in_race) {
        pc_budget_reset(&g_budget);
        last_mode = mode;
        last_scale = g_settings.pc_scale;
        last_taa = g_settings.taa;
        last_race = g_in_race;
        g_clock_epoch++;
        g_picture.samples = 0;
        g_picture.gpu_ms = 0;
    }
    /* With a three-times output, 2x -> 1x is the last resort. Avoid a
     * fourfold reconstruction ratio on the 4x output. */
    int limit = !mode ? 0 : mode == 2 && last_taa >= 2 && last_scale == 3 ? 3 : 2;
    int sample = !g_photo_draw && (benchmark || g_in_race) && !overlay_menu_open();
    GLuint id = g_clock_queries[g_clock_slot];
    if (id && g_clock_stamp[g_clock_slot]) {
        GLuint ready = 0;
        p_glGetQueryObjectuiv(id, GL_QUERY_RESULT_AVAILABLE, &ready);
        if (ready) {
            GLuint ns;
            p_glGetQueryObjectuiv(id, GL_QUERY_RESULT, &ns);
            g_audit_ns = ns;
            if (sample && g_clock_epoch == g_clock_stamp[g_clock_slot]) {
                if (benchmark) {
                    void perftest_gpu_sample(unsigned us);
                    perftest_gpu_sample(ns / 1000);
                }
                int prev = g_budget.level, before = g_budget.n;
                pc_budget_sample(&g_budget, ns * 1e-6f, limit);
                if (before && !g_budget.n) {
                    tester_gpu_sample(g_budget.last, g_budget.level);
                    g_picture.gpu_ms = g_budget.last;
                    g_picture.samples++;
                    g_picture.recommendation = pc_suggest_preset(&g_budget, prev, last_scale);
                    if (debug || prev != g_budget.level)
                        rt_log("[quality] picture %u GPU %.2f ms level %d, suggest %s",
                               g_presented, g_budget.last, g_budget.level, pc_preset_names[g_picture.recommendation]);
                }
            }
            g_clock_stamp[g_clock_slot] = 0;
        }
    }
    if (sample && id && !g_clock_stamp[g_clock_slot]) {
        p_glBeginQuery(GL_TIME_ELAPSED, id);
        g_clock_active = 1;
    }
    g_quality = g_in_race ? g_budget.level : 0;
    if (g_in_race && forced >= 0 && forced <= limit) g_quality = forced;
    g_picture.level = g_quality;
    /* Automatic quality used to switch light bounce, ray shading, occlusion and sun rays off and on as the card's load
     * crossed a line: the light flickered (user, 2026-12-18: 'flickering like crazy at random times'). The level now
     * only draws the picture smaller under an upscaler (efb_config), as dynamic resolution does in other games. */
    g_rt_contact = g_settings.rt_ao;
    g_bounce = g_settings.gi;
    g_rt_shadow = g_settings.rt_shadows;
    if (g_photo_draw) g_rt_shadow = g_rt_contact = 0;
}


static int online_picture_limit(void) {
    return gx_online_picture_limit(g_settings.pc_fps == 45 ? 45 : 0);
}

/* ---- TAA (PC only; setting taa) ----
 * Temporal anti-aliasing: 3D draws are offset by a sub-pixel amount each picture (Halton 2,3, 8 positions; gx.vert
 * u_jit); a motion pass draws the scene's 3D draws again (up to the post-processing point) with the previous
 * picture's matrices and vertex positions from the in-between-picture pairing (paired draws: A's matrix words and
 * CPU-skinned vertices blended to the previous picture's time; unpaired: no motion) and writes each pixel's screen
 * motion; the resolve blends the current picture with the history at the place the pixel was, the history clamped
 * to the current 3x3 neighbourhood (YCoCg). Requires one post point per picture.
 * At normal speed the previous frame is held for pairing only. */
static int g_taa_on;                     /* this picture: TAA active (setting, one post point, pairs exist) */
static float g_jit[2];                   /* this picture's jitter in clip units */
static GLuint g_rm_prog, g_rm_tex;  /* reactive mask for DLSS / FSR: where see-through draws cover the scene */
static GLuint g_mv_prog, g_mv_fbo, g_mv_tex, g_ppos_vbo, g_xfmp_buf, g_xfmp_tex, g_hist_tex[2], g_hist_fbo[2], g_taa_prog;
static int g_hist_w, g_hist_h, g_mv_w, g_mv_h, g_hist_cur, g_hist_valid;
static size_t g_ubo_stride, g_xt_stride;
static GxFrame* g_post_frame;            /* the frame being drawn and the command post_process follows */
static uint32_t g_post_upto;
static const char k_mv_vert[] =
    "layout(std140) uniform GX { uvec4 bp[64]; uvec4 xfr[32]; uvec4 konst[2]; };\n"
    "layout(std140) uniform GXT { uvec4 xtab[8]; };\n"
    "uniform usamplerBuffer u_xfm, u_xfmp; uniform vec2 u_jit;\n"
    "in vec4 a_pos; in vec4 a_ppos;\n"
    "out vec4 v_c; out vec4 v_p;\n"
    "uint pick(uvec4 v, int c) { return c == 0 ? v.x : c == 1 ? v.y : c == 2 ? v.z : v.w; }\n"
    "uint XR(int i) { return pick(xfr[i >> 2], i & 3); }\n"
    "int slot(int i) { int c = i >> 6; return int(pick(xtab[c >> 2], c & 3)) * 64 + (i & 63); }\n"
    "float XC(int i) { return uintBitsToFloat(texelFetch(u_xfm, slot(i)).r); }\n"
    "float XP(int i) { return uintBitsToFloat(texelFetch(u_xfmp, slot(i)).r); }\n"
    "vec4 proj(vec3 pv) {\n"
    "  float P0 = uintBitsToFloat(XR(0x20)), P1 = uintBitsToFloat(XR(0x21)), P2 = uintBitsToFloat(XR(0x22));\n"
    "  float P3 = uintBitsToFloat(XR(0x23)), P4 = uintBitsToFloat(XR(0x24)), P5 = uintBitsToFloat(XR(0x25));\n"
    "  vec4 clip = vec4(P0 * pv.x + P1 * pv.z, P2 * pv.y + P3 * pv.z, P4 * pv.z + P5, -pv.z);\n"
    "  float ac = uintBitsToFloat(XR(0x7C));\n"
    "  if (ac > 1.0) clip.x = clip.x * ac;\n"
    "  float fs = uintBitsToFloat(XR(0x7D));\n"
    "  if (fs > 0.0 && fs != 1.0 && P2 != 0.0) { float m = 1.0 / (tan(fs * atan(1.0 / abs(P2))) * abs(P2)); clip.xy *= m; }\n"
    "  float xs = uintBitsToFloat(XR(0x1A)), ys = uintBitsToFloat(XR(0x1B)), zs = uintBitsToFloat(XR(0x1C)), zo = uintBitsToFloat(XR(0x1F));\n"
    "  return vec4(clip.x * sign(xs), clip.y * sign(ys), (2.0 * zo / 16777215.0 - 1.0) * clip.w + 2.0 * zs / 16777215.0 * clip.z, clip.w);\n"
    "}\n"
    "void main() {\n"
    "  int pm = int(a_pos.w) * 4;\n"
    "  vec4 p4 = vec4(a_pos.xyz, 1.0), q4 = vec4(a_ppos.xyz, 1.0);\n"
    "  vec3 pv = vec3(dot(vec4(XC(pm), XC(pm + 1), XC(pm + 2), XC(pm + 3)), p4), dot(vec4(XC(pm + 4), XC(pm + 5), XC(pm + 6), XC(pm + 7)), p4),\n"
    "                 dot(vec4(XC(pm + 8), XC(pm + 9), XC(pm + 10), XC(pm + 11)), p4));\n"
    "  vec3 pp = vec3(dot(vec4(XP(pm), XP(pm + 1), XP(pm + 2), XP(pm + 3)), q4), dot(vec4(XP(pm + 4), XP(pm + 5), XP(pm + 6), XP(pm + 7)), q4),\n"
    "                 dot(vec4(XP(pm + 8), XP(pm + 9), XP(pm + 10), XP(pm + 11)), q4));\n"
    "  v_c = proj(pv); v_p = proj(pp);\n"
    "  gl_Position = v_c; gl_Position.xy += u_jit * v_c.w;\n"
    "}\n";
static const char k_mv_frag[] =
    "in vec4 v_c; in vec4 v_p; out vec4 o;\n"
    "void main() { o = vec4((v_c.xy / v_c.w - v_p.xy / max(1e-5, v_p.w)) * 0.5, 0.0, 1.0); }\n";
static const char k_rm_frag[] =
    "in vec4 v_c; in vec4 v_p; out vec4 o;\n"
    "void main() { o = vec4(1.0); }\n";
static const char k_taa_frag[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_cur, u_hist, u_mv; uniform vec2 u_px, u_ju; uniform float u_valid;\n"
    "vec3 yc(vec3 c) { return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b); }\n"
    "vec3 rg(vec3 y) { return vec3(y.x + y.y - y.z, y.x + y.z, y.x - y.y - y.z); }\n"
    "void main() {\n"
    "  vec4 cs = texture(u_cur, v_uv);\n"
    "  vec2 sampleUV = v_uv - u_ju;\n"
    "  vec3 cur = yc(textureLod(u_cur, sampleUV, 0.0).rgb);\n"
    "  vec3 m1 = vec3(0.0), m2 = vec3(0.0);\n"
    "  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {\n"
    "    vec3 s = yc(textureLod(u_cur, sampleUV + vec2(x, y) * u_px, 0.0).rgb); m1 += s; m2 += s * s;\n"
    "  }\n"
    "  m1 /= 9.0; vec3 sd = sqrt(max(m2 / 9.0 - m1 * m1, 0.0));\n"
    "  vec3 mn = m1 - sd * 1.25, mx = m1 + sd * 1.25;\n"
    /* Take the longest vector of a five-pixel cross to keep thin moving edges. */
    "  vec2 centreMotion = texture(u_mv, v_uv).xy, mv = centreMotion;\n"
    "  for (int k = 0; k < 4; k++) { vec2 q = v_uv + vec2(k == 0 ? 1 : k == 1 ? -1 : 0, k == 2 ? 1 : k == 3 ? -1 : 0) * u_px;\n"
    "    vec2 m = texture(u_mv, q).xy; if (dot(m, m) > dot(mv, mv)) mv = m; }\n"
    "  vec2 puv = v_uv - mv;\n"
    "  if (u_valid < 0.5 || any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0)))) { o = vec4(rg(cur), cs.a); return; }\n"
    "  vec3 h = clamp(yc(texture(u_hist, puv).rgb), mn, mx);\n"
    /* faster blend for fast motion (less trail), luminance-weighted against flicker */
    "  float a = mix(0.1, 0.35, clamp(length(mv / u_px) / 30.0, 0.0, 1.0));\n"
    /* Newly revealed surfaces and incorrectly matched draws must shed history quickly. */
    "  a = mix(a, 0.9, smoothstep(0.04, 0.24, length(cur - h)));\n"
    /* A nearby fast object can lend its vector to a distant building. Use
     * more of this frame where the two vectors disagree in screen pixels. */
    "  a = mix(a, max(a, 0.70), smoothstep(1.5, 8.0, length((mv - centreMotion) / u_px)) * smoothstep(0.02, 0.13, length(cur - h)));\n"
    /* Prefer fresh samples whose centre is closest to this output pixel. */
    "  vec2 offset = fract(sampleUV / u_px) - 0.5;\n"
    "  a = mix(a * exp(-2.0 * dot(offset,offset)), a, smoothstep(0.2,0.8,a));\n"
    "  float wc = a / (1.0 + cur.x), wh = (1.0 - a) / (1.0 + h.x);\n"
    "  o = vec4(rg((cur * wc + h * wh) / (wc + wh)), cs.a);\n"
    "}\n";

/* how many textures one shader may read: 16 on macOS, more on every Windows and Linux card */
static GLint tex_units(void) {
    static GLint n;
    if (!n) glGetIntegerv(0x8872 /* GL_MAX_TEXTURE_IMAGE_UNITS */, &n);
    return n;
}

static GLuint compile(GLenum type, const char* src) {
    const char* parts[2] = {tex_units() > 16 ? "#version 330 core\n" : "#version 330 core\n#define ONLY_16_TEXTURES\n", src};
    GLuint s = p_glCreateShader(type);
    p_glShaderSource(s, 2, parts, NULL);
    p_glCompileShader(s);
    GLint ok;
    p_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        p_glGetShaderInfoLog(s, sizeof log, NULL, log);
        rt_fatal("shader compile error:\n%s", log);
    }
    return s;
}

static const char* const k_attrs[10] = {"a_pos", "a_nrm", "a_col0", "a_col1", "a_tex01", "a_tex23", "a_tex45", "a_tex67", "a_tm0", "a_tm1"};

/* (re)creates the EFB at 640 x k (wide screen modes); its contents are lost (cleared) */
static void efb_resize(float k) {
    int w = efb_w(k);
    glBindTexture(GL_TEXTURE_2D, g_efb_color);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, EFB_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, g_efb_depth);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, EFB_H, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);  /* complete, so ambient occlusion can read it */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    p_glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_efb_color, 0);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_efb_depth, 0);
    if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) rt_fatal("EFB framebuffer incomplete");
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glDepthMask(GL_TRUE);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (g_samples > 1) {
        if (!g_ms_fbo) { p_glGenFramebuffers(1, &g_ms_fbo); p_glGenRenderbuffers(2, g_ms_rb); }
        p_glBindRenderbuffer(GL_RENDERBUFFER, g_ms_rb[0]);
        p_glRenderbufferStorageMultisample(GL_RENDERBUFFER, g_samples, GL_RGBA8, w, EFB_H);
        p_glBindRenderbuffer(GL_RENDERBUFFER, g_ms_rb[1]);
        p_glRenderbufferStorageMultisample(GL_RENDERBUFFER, g_samples, GL_DEPTH_COMPONENT24, w, EFB_H);
        p_glBindFramebuffer(GL_FRAMEBUFFER, g_ms_fbo);
        p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_ms_rb[0]);
        p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_ms_rb[1]);
        if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            rt_log("[gl] %dx anti-aliasing not supported here: off", g_samples);
            g_samples = g_max_samples = 1;  /* not tried again this run */
        } else
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    p_glBindFramebuffer(GL_FRAMEBUFFER, DRAW_FBO);
    rt_log("[gl] EFB %d x %d (wide x%.3f, %dx resolution, MSAA %dx)", w, EFB_H, k, g_sc, g_samples);
    g_efb_k = k;
}

/* the multisampled EFB into the EFB textures (copies and the picture read those) */
static void efb_resolve(void) {
    if (g_samples <= 1) return;
    int w = efb_w(g_efb_k);
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_ms_fbo);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fbo);
    glDisable(GL_SCISSOR_TEST);
    p_glBlitFramebuffer(0, 0, w, EFB_H, 0, 0, w, EFB_H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

/* a new internal resolution: the copy textures (made at the old one) are scaled into new ones, so a picture
 * the game copied once (menus) stays */
static void rescale_copies(int sc) {
    static GLuint read_fbo;
    if (!read_fbo) p_glGenFramebuffers(1, &read_fbo);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    for (int id = 0; id < g_gltex_cap; id++) {
        GxTexture* t = g_gltex[id] ? gx_texture_get(id) : NULL;
        if (!t || !t->is_copy) continue;
        GLuint n;
        glGenTextures(1, &n);
        glBindTexture(GL_TEXTURE_2D, n);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)(t->width * sc), (GLsizei)(t->height * sc), 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, NULL);
        p_glBindFramebuffer(GL_READ_FRAMEBUFFER, read_fbo);
        p_glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_gltex[id], 0);
        p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_copy_fbo);
        p_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, n, 0);
        p_glBlitFramebuffer(0, 0, (GLint)(t->width * g_sc), (GLint)(t->height * g_sc), 0, 0, (GLint)(t->width * sc),
                            (GLint)(t->height * sc), GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glDeleteTextures(1, &g_gltex[id]);
        g_gltex[id] = n;
        gs_texpar_reset(id);
    }
}

/* the F1 menu's resolution / anti-aliasing: applied at the start of a frame (the EFB is made again) */
static void efb_config(void) {
    int sc = g_settings.pc_scale, ms = g_settings.msaa;
    if (sc < PC_SCALE_MIN) sc = 2;
    if (sc > PC_SCALE_MAX) sc = PC_SCALE_MAX;
    g_output_sc = sc;
    if (!g_photo_draw && g_in_race && g_settings.taa >= 2 && sc > 1) {
        /* Two thirds of the size for the upscalers; at 2x that rounded down to 1x (half the lines: fine screen
         * patterns turned to stripes). DLSS / FSR at 2x now keep the full size (native anti-aliasing). */
        sc = g_quality >= 1 ? 1 : (sc == 2 && g_settings.taa >= 3) ? 2 : sc * 2 / 3;
        ms = 1;
    }
    if (g_photo_draw) ms = 1;
    if (ms > g_max_samples) ms = g_max_samples;
    if (ms < 1) ms = 1;
    g_picture.scale = sc;
    g_picture.output = g_output_sc;
    /* Lower bound for active RGBA8 + D24, multisample storage, motion and two history targets.
     * Excludes driver padding, texture packs, post scratch and vendor allocations. */
    double pixels = (double)(int)(EFB_WIDTH * g_wide_k + 0.5f) * EFB_HEIGHT;
    double bytes = sc * sc * (8 + (ms > 1 ? 8 * ms : 0));
    if (g_in_race && g_settings.taa)
        bytes += 4 * sc * sc + (g_output_sc != sc ? 16 : 8) * g_output_sc * g_output_sc;
    g_picture.targets_mb = (int)ceil(pixels * bytes / 1048576.0);
    if (sc == g_sc && ms == g_samples) return;
    if (sc != g_sc) rescale_copies(sc);
    g_sc = sc;
    g_samples = ms;
    g_efb_k = 0.0f;  /* efb_resize next */
}

#ifdef _WIN32
static PFNGLTEXSTORAGE2DPROC storage_bc7;
static PFNGLCOMPRESSEDTEXSUBIMAGE2DPROC upload_bc7;
#endif
static void gl_setup(void) {
#ifdef _WIN32
    if (SDL_GL_ExtensionSupported("GL_ARB_texture_compression_bptc") && !getenv("SR_NO_BC7")) {
        storage_bc7 = (PFNGLTEXSTORAGE2DPROC)SDL_GL_GetProcAddress("glTexStorage2D");
        upload_bc7 = (PFNGLCOMPRESSEDTEXSUBIMAGE2DPROC)SDL_GL_GetProcAddress("glCompressedTexSubImage2D");
        if (upload_bc7 && storage_bc7 && SDL_GL_ExtensionSupported("GL_ARB_texture_storage")) {
            void texpack_allow_bc7(unsigned limit);
            GLint limit = 0;
            glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
            if (limit > 0) texpack_allow_bc7((unsigned)limit);
        }
    }
#endif
#define LOAD(t, n) if (!(p_##n = (t)SDL_GL_GetProcAddress(#n))) rt_fatal("missing GL function " #n);
    GLFUNCS(LOAD)
    p_glGenQueries(8, g_clock_queries);
    snprintf(g_picture.gpu, sizeof g_picture.gpu, "%s", (const char*)glGetString(GL_RENDERER));
#undef LOAD
    rt_log("[gl] %s / %s", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    { char gpu[300]; snprintf(gpu, sizeof gpu, "%s / %s", (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION)); drop_report_set_gpu(gpu); }
    GLuint vs = compile(GL_VERTEX_SHADER, k_gx_vert_glsl), fs = compile(GL_FRAGMENT_SHADER, k_gx_frag_glsl);
    g_prog = p_glCreateProgram();
    p_glAttachShader(g_prog, vs);
    p_glAttachShader(g_prog, fs);
    for (int i = 0; i < 10; i++) p_glBindAttribLocation(g_prog, (GLuint)i, k_attrs[i]);
    p_glLinkProgram(g_prog);
    GLint ok;
    p_glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        p_glGetProgramInfoLog(g_prog, sizeof log, NULL, log);
        rt_fatal("shader link error:\n%s", log);
    }
    p_glUseProgram(g_prog);
    p_glUniformBlockBinding(g_prog, p_glGetUniformBlockIndex(g_prog, "GX"), 0);
    p_glUniformBlockBinding(g_prog, p_glGetUniformBlockIndex(g_prog, "GXT"), 1);
    for (int i = 0; i < 8; i++) {
        char n[16];
        snprintf(n, sizeof n, "u_tex%d", i);
        p_glUniform1i(p_glGetUniformLocation(g_prog, n), i);
    }
    p_glUniform1i(p_glGetUniformLocation(g_prog, "u_xfm"), XFM_UNIT);
    p_glUniform1i(p_glGetUniformLocation(g_prog, "u_city"), 10);
    /* SR_SHOWALPHA: every pixel shows the TEV alpha as gray (debugging see-through surfaces) */
    p_glUniform1i(p_glGetUniformLocation(g_prog, "u_show_alpha"), getenv("SR_SHOWALPHA") != NULL);
    /* SR_TEVDEBUG: 1 = lit colour 0 only, 2 = stage 1's texture sample only, 3 = stage 0 only, 6 = stage 1 coordinates as colour, 7 = old specular direction, 8 = lit colour 1 only, 9 = no fog, 10 = fog amount, 11 = fog inputs (depth, B, A), cycle[:a,b..] = by frame (debugging) */
    p_glUniform1i(p_glGetUniformLocation(g_prog, "u_tev_debug"), getenv("SR_TEVDEBUG") ? atoi(getenv("SR_TEVDEBUG")) : 0);
    p_glGenBuffers(1, &g_xfm_buf);
    glGenTextures(1, &g_xfm_tex);
    glGetIntegerv(0x8A34 /* GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT */, &g_ubo_align);
    p_glGenVertexArrays(1, &g_vao);
    p_glBindVertexArray(g_vao);
    p_glGenBuffers(1, &g_vbo);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    const struct { int n; size_t off; } layout[10] = {
        {4, offsetof(GxVertex, pos)}, {4, offsetof(GxVertex, nrm)}, {4, offsetof(GxVertex, col[0])},
        {4, offsetof(GxVertex, col[1])}, {4, offsetof(GxVertex, tex[0])}, {4, offsetof(GxVertex, tex[2])},
        {4, offsetof(GxVertex, tex[4])}, {4, offsetof(GxVertex, tex[6])}, {4, offsetof(GxVertex, tmtx[0])},
        {4, offsetof(GxVertex, tmtx[4])}};
    for (int i = 0; i < 10; i++) {
        p_glEnableVertexAttribArray((GLuint)i);
        p_glVertexAttribPointer((GLuint)i, layout[i].n, GL_FLOAT, GL_FALSE, sizeof(GxVertex), (void*)layout[i].off);
    }
    p_glGenBuffers(1, &g_ubo);
    p_glGenBuffers(1, &g_ubo_xt);
    p_glGenBuffers(1, &g_ibo);
    /* the EFB */
    glGenTextures(1, &g_efb_color);
    glGenTextures(1, &g_efb_depth);
    p_glGenFramebuffers(1, &g_fbo);
    glGetIntegerv(GL_MAX_SAMPLES, &g_max_samples);
    if (g_max_samples < 1) g_max_samples = 1;
    const char* e;
    if ((e = getenv("SR_SCALE")) && *e) g_settings.pc_scale = atoi(e);  /* tests: internal resolution */
    if ((e = getenv("SR_MSAA")) && *e) g_settings.msaa = atoi(e);      /* tests: anti-aliasing samples */
    if ((e = getenv("SR_CHARLIGHT")) && *e) g_settings.char_light = atoi(e) < 0 ? 0 : atoi(e) > 2 ? 2 : atoi(e);  /* tests: 0-2 */
    efb_config();
    efb_resize(1.0f);
    p_glGenFramebuffers(1, &g_copy_fbo);
}

/* ---- GL state cache for the main draw loop ----
 * The game changes some BP/XF register before nearly every one of its ~4,000 draws per frame, and each change used
 * to send every GL setting again (viewport, scissor, depth, blend, masks, culling, 8 texture units, 5 parameters per
 * texture). A driver that translates GL (macOS: GL on Metal) pays for each call, so these skip a call that sets what
 * is already set. The cache only knows what these functions sent: gs_forget() marks it unknown wherever other code
 * changes GL state (start of the draw loop, post processing, copies, blits, debug dumps). SR_GL_NOCACHE=1: off. */
static struct {
    int on;
    GLenum caps[4]; int cap_val[4];  /* depth test, blend, cull face, scissor test: -1 unknown */
    GLint depth_func, depth_mask, beq, bsrc, bdst, bsrca, bdsta, cmask, front, cull;
    GLint vp[4], sc[4];
    GLint active;
    GLuint unit[8];
    GLuint ubo[2]; GLintptr ubo_off[2];
} gs;
/* the cache is used only inside the main draw loop (gs_resume at its start); gs_pause() around everything else, which
 * may set GL state directly, so it always sends every call */
/* On by default on macOS (the game's CPU use 54 -> 35 % of a core) and Windows (a GTX 1660 Ti laptop raced at
 * 6-25 fps on v0.15.2 with the render thread 50-90 ms behind; 60 fps with this). Linux: SR_GL_FAST=1 until tested there.
 * SR_GL_FAST=0 turns it off anywhere. Also turns on merged draws (execute). */
static int gl_fast_default(void) {
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("SR_GL_FAST");
#if defined(__APPLE__) || defined(_WIN32)
        on = e ? (e[0] != '0') : 1;
#else
        on = e && e[0] != '0';
#endif
    }
    return on;
}
static void gs_forget(void) {
    static int nocache = -1;
    if (nocache < 0) nocache = getenv("SR_GL_NOCACHE") != NULL || !gl_fast_default();
    memset(&gs, 0xFF, sizeof gs);  /* -1 everywhere: never equal to a real value */
    gs.caps[0] = GL_DEPTH_TEST, gs.caps[1] = GL_BLEND, gs.caps[2] = GL_CULL_FACE, gs.caps[3] = GL_SCISSOR_TEST;
    gs.on = !nocache && g_glcheck_k != 0 && g_glcheck_k != 2;
}
static void gs_pause(void) { gs.on = 0; }
static void gs_resume(void) { gs_forget(); }
static void gs_cap(int k, int on) {
    if (gs.on && gs.cap_val[k] == on) return;
    if (on) glEnable(gs.caps[k]); else glDisable(gs.caps[k]);
    gs.cap_val[k] = on;
}
#define GS_SAME(field, v) (gs.on && gs.field == (v))
static void gs_active(GLint unit) {
    if (GS_SAME(active, unit)) return;
    p_glActiveTexture(GL_TEXTURE0 + unit);
    gs.active = unit;
}
static void gs_ubo(int b, GLuint buf, GLintptr off, GLsizeiptr size) {
    if (gs.on && gs.ubo[b] == buf && gs.ubo_off[b] == off) return;
    p_glBindBufferRange(GL_UNIFORM_BUFFER, b, buf, off, size);
    gs.ubo[b] = buf, gs.ubo_off[b] = off;
}
/* per texture: the wrap/filter/anisotropy last sent, for the GL name it was sent to (reset when the name is made) */
typedef struct { GLuint name; GLint ws, wt, mag, min; float an; } GsTexPar;
static GsTexPar* g_gltex_par;
static int g_gltex_par_cap;
static GsTexPar* gs_texpar(int id, GLuint name) {
    if (id >= g_gltex_par_cap) {
        int n = g_gltex_par_cap ? g_gltex_par_cap : 1024;
        while (n <= id) n *= 2;
        g_gltex_par = realloc(g_gltex_par, n * sizeof *g_gltex_par);
        memset(g_gltex_par + g_gltex_par_cap, 0, (n - g_gltex_par_cap) * sizeof *g_gltex_par);
        g_gltex_par_cap = n;
    }
    GsTexPar* t = &g_gltex_par[id];
    if (t->name != name || !gs.on) { memset(t, 0xFF, sizeof *t); t->name = name; }
    return t;
}
static void gs_texpar_reset(int id) { if (id < g_gltex_par_cap) g_gltex_par[id].name = 0; }

/* ---- textures ---- */
static uint8_t* g_gltex_mip;  /* 1 = this texture's mipmaps match its pixels (setting aniso) */

static GLuint gl_texture(int id) {
    GxTexture* t = gx_texture_get(id);
    if (!t) return 0;
    if (id >= g_gltex_cap) {
        int n = g_gltex_cap ? g_gltex_cap : 1024;
        while (n <= id) n *= 2;
        g_gltex = realloc(g_gltex, n * sizeof *g_gltex);
        g_gltex_gen = realloc(g_gltex_gen, n * sizeof *g_gltex_gen);
        g_gltex_mip = realloc(g_gltex_mip, n);
        memset(g_gltex_mip + g_gltex_cap, 0, n - g_gltex_cap);
        memset(g_gltex + g_gltex_cap, 0, (n - g_gltex_cap) * sizeof *g_gltex);
        memset(g_gltex_gen + g_gltex_cap, 0xFF, (n - g_gltex_cap) * sizeof *g_gltex_gen);
        g_gltex_cap = n;
    }
    if (!g_gltex[id]) {
        glGenTextures(1, &g_gltex[id]);
        gs_texpar_reset(id);
        glBindTexture(GL_TEXTURE_2D, g_gltex[id]);
        if (t->is_copy)
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)(t->width * g_sc), (GLsizei)(t->height * g_sc), 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        g_gltex_gen[id] = t->is_copy ? t->gen : 0xFFFFFFFFu;
    }
    if (!t->is_copy && g_gltex_gen[id] != t->gen) {
        static int profile = -1;
        if (profile < 0) profile = getenv("SR_HD_PROFILE") != NULL;
        uint64_t start = profile ? platform_now_ns() : 0;
        glBindTexture(GL_TEXTURE_2D, g_gltex[id]);
#ifdef _WIN32
        if (t->bc7_levels) {
            const uint8_t* src = t->rgba;
            unsigned w = t->width, h = t->height;
            /* Replacements never mutate. Retiring an id deletes its GL name
             * before reuse, so allocate this chain exactly once. */
            storage_bc7(GL_TEXTURE_2D, t->bc7_levels, GL_COMPRESSED_RGBA_BPTC_UNORM, w, h);
            for (unsigned i = 0; i < t->bc7_levels; i++) {
                unsigned bytes = ((w + 3) / 4) * ((h + 3) / 4) * 16;
                upload_bc7(GL_TEXTURE_2D, i, 0, 0, w, h, GL_COMPRESSED_RGBA_BPTC_UNORM, bytes, src);
                src += bytes;
                w = w > 1 ? w / 2 : 1;
                h = h > 1 ? h / 2 : 1;
            }
            if (profile) rt_log("[bc7] %ux%u levels %u error %x", t->width, t->height, t->bc7_levels, glGetError());
        } else
#endif
        {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)t->width, (GLsizei)t->height, 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, t->rgba);
        }
        if (profile && (t->is_replacement || platform_now_ns() - start >= 1000000))
            rt_log("[hd-profile] upload frame=%u replacement=%d w=%u h=%u us=%llu", g_presented,
                   t->is_replacement, t->width, t->height, (unsigned long long)((platform_now_ns() - start) / 1000));
        g_gltex_gen[id] = t->gen;
        g_gltex_mip[id] = t->bc7_levels != 0;  /* generate only for level-zero uploads */
    }
    return g_gltex[id];
}

static GLint wrap_mode(uint32_t w) { return w == 0 ? GL_CLAMP_TO_EDGE : w == 2 ? GL_MIRRORED_REPEAT : GL_REPEAT; }

static void bind_textures(const GxCmd* c, const GxUniforms* u) {
    for (int m = 0; m < 8; m++) {
        gs_active(m);
        GLuint t = c->tex[m] >= 0 ? gl_texture(c->tex[m]) : 0;  /* when it binds (new or refilled), it binds t here */
        if (!(gs.on && gs.unit[m] == t)) { glBindTexture(GL_TEXTURE_2D, t); gs.unit[m] = t; }
        if (!t) continue;
        GsTexPar* tp = gs_texpar(c->tex[m], t);
        uint32_t mode0 = u->bp[(m >= 4 ? 0xA0 : 0x80) + (m & 3)];
        GLint ws = wrap_mode(mode0 & 3), wt = wrap_mode((mode0 >> 2) & 3), mag = (mode0 >> 4) & 1 ? GL_LINEAR : GL_NEAREST;
        if (tp->ws != ws) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ws); tp->ws = ws; }
        if (tp->wt != wt) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wt); tp->wt = wt; }
        if (tp->mag != mag) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mag); tp->mag = mag; }
        /* Sharp distant textures (setting aniso): every smooth-filtered texture of a 3D draw (TexMode0 min filter
         * linear, or with a mip mode) gets mipmaps made from its full-size picture and anisotropic filtering, so far
         * track surfaces neither shimmer nor smear. The game's own smaller levels are not decoded (gx_texture.c keeps
         * level 0 only). Render-target copies and 2D draws (HUD, menus) stay as drawn. */
        uint32_t minf = (mode0 >> 5) & 7;
        int mip = g_settings.aniso > 0 && (minf >= 4 || (minf & 3) != 0) && u->xfr[0x26] == 0 &&
                  !gx_texture_get(c->tex[m])->is_copy;
        if (mip && !g_gltex_mip[c->tex[m]]) {
            p_glGenerateMipmap(GL_TEXTURE_2D);
            g_gltex_mip[c->tex[m]] = 1;
        }
        GLint minv = mip ? (minf >= 4 ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR) : minf >= 4 ? GL_LINEAR : GL_NEAREST;
        float an = mip ? (float)g_settings.aniso : 1.0f;
        if (tp->min != minv) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minv); tp->min = minv; }
        if (tp->an != an) { glTexParameterf(GL_TEXTURE_2D, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY */, an); tp->an = an; }
    }
    gs_active(0);
}

/* ---- pipeline state from BP/XF ---- */
static float f32(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

static int g_debug_frame;

static void apply_view(const GxUniforms* u) {
    /* viewport (XF) and scissor (BP), relative to the scissor offset */
    float xs = f32(u->xfr[0x1A]), ys = f32(u->xfr[0x1B]), xo = f32(u->xfr[0x1D]), yo = f32(u->xfr[0x1E]);
    int sox = (int)(u->bp[0x59] & 0x3FF) * 2, soy = (int)((u->bp[0x59] >> 10) & 0x3FF) * 2;
    if (g_debug_frame)
        rt_log("[gxdbg] viewport scale %.1f %.1f off %.1f %.1f | scissor %08X %08X off %d %d | proj %u P0 %g P2 %g", xs, ys,
               xo, yo, u->bp[0x20], u->bp[0x21], sox, soy, u->xfr[0x26], f32(u->xfr[0x20]), f32(u->xfr[0x22]));
    float vx = xo - (xs < 0 ? -xs : xs) - (float)sox, vy = yo - (ys < 0 ? -ys : ys) - (float)soy;
    float k = g_wide_k;
    GLint vp[4] = {(GLint)(vx * k * EFB_SCALE), (GLint)(vy * EFB_SCALE), (GLsizei)(2 * (xs < 0 ? -xs : xs) * k * EFB_SCALE),
                   (GLsizei)(2 * (ys < 0 ? -ys : ys) * EFB_SCALE)};
    if (!(gs.on && !memcmp(gs.vp, vp, sizeof vp))) { glViewport(vp[0], vp[1], vp[2], vp[3]); memcpy(gs.vp, vp, sizeof vp); }
    int x0 = (int)((u->bp[0x20] >> 12) & 0x7FF) - sox, y0 = (int)(u->bp[0x20] & 0x7FF) - soy;
    int x1 = (int)((u->bp[0x21] >> 12) & 0x7FF) - sox + 1, y1 = (int)(u->bp[0x21] & 0x7FF) - soy + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    gs_cap(3, 1);
    GLint sc[4] = {wx(x0), y0 * EFB_SCALE, x1 > x0 ? wx(x1) - wx(x0) : 0, (y1 > y0 ? y1 - y0 : 0) * EFB_SCALE};
    if (!(gs.on && !memcmp(gs.sc, sc, sizeof sc))) { glScissor(sc[0], sc[1], sc[2], sc[3]); memcpy(gs.sc, sc, sizeof sc); }
}

static void apply_cull(const GxUniforms* u) {
    /* culling: GX front faces are clockwise on screen (checked against the vertex normals of a race
     * frame); the EFB is stored top row first, upside down in GL's window space, where they turn
     * counter-clockwise */
    uint32_t cull = (u->bp[0x00] >> 14) & 3;
    if (cull == 0) gs_cap(2, 0);
    else {
        gs_cap(2, 1);
        if (!GS_SAME(front, GL_CCW)) { glFrontFace(GL_CCW); gs.front = GL_CCW; }
        GLint cf = cull == 1 ? GL_BACK : cull == 2 ? GL_FRONT : GL_FRONT_AND_BACK;
        if (!GS_SAME(cull, cf)) { glCullFace(cf); gs.cull = cf; }
    }
}

static void apply_state(const GxUniforms* u) {
    apply_view(u);
    /* depth */
    uint32_t z = u->bp[0x40];
    static const GLenum zf[8] = {GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
    if (z & 1) {
        gs_cap(0, 1);
        GLint df0 = (GLint)zf[(z >> 1) & 7];
        if (!GS_SAME(depth_func, df0)) { glDepthFunc(df0); gs.depth_func = df0; }
    } else gs_cap(0, 0);
    GLint dm = (z >> 4) & 1;
    if (!GS_SAME(depth_mask, dm)) { glDepthMask(dm ? GL_TRUE : GL_FALSE); gs.depth_mask = dm; }
    /* blending and write masks */
    uint32_t cm = u->bp[0x41];
    /* source alpha = the shader's second output (the TEV alpha; the first carries the stored alpha,
     * which BP 0x42 can make a constant); destination alpha reads 1 when the EFB format has none */
    enum { SRC1_ALPHA = 0x8589, ONE_MINUS_SRC1_ALPHA = 0x88FB };
    int efb_alpha = (u->bp[0x43] & 7) == 1;  /* RGBA6_Z24 */
    const GLenum sf[8] = {GL_ZERO, GL_ONE, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, SRC1_ALPHA, ONE_MINUS_SRC1_ALPHA,
                          efb_alpha ? GL_DST_ALPHA : GL_ONE, efb_alpha ? GL_ONE_MINUS_DST_ALPHA : GL_ZERO};
    const GLenum df[8] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, SRC1_ALPHA, ONE_MINUS_SRC1_ALPHA,
                          efb_alpha ? GL_DST_ALPHA : GL_ONE, efb_alpha ? GL_ONE_MINUS_DST_ALPHA : GL_ZERO};
    int const_alpha = (u->bp[0x42] >> 8) & 1;  /* the stored alpha is the constant: written as is */
    static int no_ab = -1;  /* SR_NOALPHABLEND: depth-writing src-alpha blends drawn opaque (debugging) */
    if (no_ab < 0) no_ab = getenv("SR_NOALPHABLEND") != NULL;
    if (no_ab && (cm & 1) && ((cm >> 8) & 7) == 4 && ((cm >> 5) & 7) == 5 && ((z >> 4) & 1)) cm &= ~1u;
    if (cm & 1) {
        gs_cap(1, 1);
        GLint eq, s, d, sa, da;
        if ((cm >> 11) & 1) eq = 0x800B /* GL_FUNC_REVERSE_SUBTRACT */, s = d = sa = da = GL_ONE;
        else {
            eq = 0x8006 /* GL_FUNC_ADD */;
            s = (GLint)sf[(cm >> 8) & 7], d = (GLint)df[(cm >> 5) & 7];
            sa = const_alpha ? GL_ONE : s, da = const_alpha ? GL_ZERO : d;
        }
        if (!GS_SAME(beq, eq)) { p_glBlendEquation((GLenum)eq); gs.beq = eq; }
        if (!(gs.on && gs.bsrc == s && gs.bdst == d && gs.bsrca == sa && gs.bdsta == da)) {
            p_glBlendFuncSeparate((GLenum)s, (GLenum)d, (GLenum)sa, (GLenum)da);
            gs.bsrc = s, gs.bdst = d, gs.bsrca = sa, gs.bdsta = da;
        }
    } else {
        gs_cap(1, 0);
    }
    GLboolean cu = (cm >> 3) & 1, au = (cm >> 4) & 1;
    if (!GS_SAME(cmask, cu | au << 1)) { glColorMask(cu, cu, cu, au); gs.cmask = cu | au << 1; }
    apply_cull(u);
}

/* ---- EFB copies and presentation ---- */
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif
static int save_png(const char* path, int w, int h, const uint8_t* rgba);

/* ---- the settings menu / FPS counter (overlay.h), over the whole window ---- */
static GLuint g_ov_prog, g_ov_tex;
static unsigned g_ov_version = ~0u;

static void draw_overlay(int ww, int wh) {
    unsigned version;
    int box[4];
    const uint8_t* img = overlay_image(&version, box);
    if (!img) return;
    if (!g_ov_prog) {
        g_ov_prog = p_glCreateProgram();
        p_glAttachShader(g_ov_prog, compile(GL_VERTEX_SHADER, k_overlay_vert_glsl));
        p_glAttachShader(g_ov_prog, compile(GL_FRAGMENT_SHADER, k_overlay_frag_glsl));
        p_glLinkProgram(g_ov_prog);
        glGenTextures(1, &g_ov_tex);
        glBindTexture(GL_TEXTURE_2D, g_ov_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    p_glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_ov_tex);
    if (version != g_ov_version) {
        /* Upload just the union of old and new content. The FPS readout
         * should not cost an entire high-density overlay on each change. */
        static int last[4];
        if (g_ov_version == ~0u)
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, OVERLAY_PIX_W, OVERLAY_PIX_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
        else {
            int x = box[0] < last[0] ? box[0] : last[0], y = box[1] < last[1] ? box[1] : last[1];
            int r = box[2] > last[2] ? box[2] : last[2], b = box[3] > last[3] ? box[3] : last[3];
            if (r > x && b > y) {
                glPixelStorei(GL_UNPACK_ROW_LENGTH, OVERLAY_PIX_W);
                glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, r-x, b-y, GL_RGBA, GL_UNSIGNED_BYTE,
                                img + (y * OVERLAY_PIX_W + x) * 4);
                glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            }
        }
        memcpy(last, box, sizeof last);
        g_ov_version = version;
    }
    p_glUseProgram(g_ov_prog);
    int netplay_returning(const char** why);  /* the black "Returning to main menu" screen: the sides too (ultrawide) */
    if (online_loading() || overlay_covers_screen() || netplay_returning(NULL)) { /* black outside the menu's 16:9 rectangle too */
        glDisable(GL_SCISSOR_TEST); glColorMask(1,1,1,1);
        glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
    }
    {
        /* the overlay is a 16:9 picture (the menu's layout): centred, not stretched over a 4:3 window */
        int vw = ww, vh = ww * 9 / 16;
        if (vh > wh) vh = wh, vw = wh * 16 / 9;
        glViewport((ww - vw) / 2, (wh - vh) / 2, vw, vh);
    }
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(1, 1, 1, 1);
    glEnable(GL_BLEND);
    p_glBlendEquation(0x8006 /* GL_FUNC_ADD */);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);  /* premultiplied alpha (menu_raster.cpp) */
    {
        /* the settings panel's strip fills the window's full height at its left edge (in any window shape); the
         * rest of the picture stays in the 16:9 middle (overlay.h overlay_left_panel) */
        int vw = ww, vh = ww * 9 / 16;
        if (vh > wh) vh = wh, vw = wh * 16 / 9;
        int left = overlay_left_panel(), x0 = (ww - vw) / 2, y0 = (wh - vh) / 2;
        if (left > 0) {
            int sw = wh * 16 / 9, strip = left * sw / OVERLAY_W;
            glEnable(GL_SCISSOR_TEST);
            glViewport(0, 0, sw, wh);
            glScissor(0, 0, strip, wh);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            int rest = x0 + left * vw / OVERLAY_W;
            if (rest < strip) rest = strip;
            if (left < OVERLAY_W && rest < x0 + vw) {
                glViewport(x0, y0, vw, vh);
                glScissor(rest, y0, x0 + vw - rest, vh);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            }
            glDisable(GL_SCISSOR_TEST);
        } else
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    p_glUseProgram(g_prog);  /* the GX state is set again by the next state command (apply_state) */
}

static int fsr_present(int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh);

/* EFB copy target formats (BP 0x52 bits 4-6, bit 3 the high bit) without alpha: RGB565 */
static int g_vsync_ok, g_vsync_cur = -1;  /* vsync allowed (not a test run); as set now */
#ifdef _WIN32
#include "pc_display.h"
static RrDisplay g_display;
static RrDisplayRun g_display_run;
static int g_display_choice = -1;
static GLuint g_display_fbo;

static void display_begin(void) {
    static int test = -1;
    if (test < 0) {
        test = 0;
        if (getenv("SR_MINIMIZED")) {
            if (getenv("SR_HDR_PROBE")) test |= RR_HDR_PROBE;
            if (getenv("SR_DISPLAY_CHECK")) test |= RR_DISPLAY_CHECK;
        }
    }
    int wanted = (g_settings.pc_hdr ? RR_HDR : 0) | (g_settings.pc_reflex ? RR_REFLEX : 0) | test;
    if (wanted != g_display_choice) {
        if (g_display.active) g_display_run(&g_display,RR_DISPLAY_CLOSE);
        g_display_choice = wanted;
        g_picture.display = 0;
        if (!wanted) return;
        if (!g_display_run) {
            char path[1024];
            const char* base = SDL_getenv("LOCALAPPDATA");
            if (!base || SDL_snprintf(path,sizeof path,"%s/RidersRebuilt/Graphics/rr_display.dll",base) >= (int)sizeof path) return;
            void* mod = SDL_LoadObject(path);
            if (mod) g_display_run = (RrDisplayRun)SDL_LoadFunction(mod,"rr_display");
            if (!g_display_run) {
                if (mod) SDL_UnloadObject(mod);
                rt_log("[display] optional rr_display.dll unavailable");
                return;
            }
        }
        g_display = (RrDisplay){.size=sizeof(RrDisplay),.requested=(unsigned)wanted,.log=rt_log};
        SDL_GetWindowSize(g_win,&g_display.width,&g_display.height);
        if (!g_display_run(&g_display,RR_DISPLAY_OPEN)) return;
        g_picture.display = (int)g_display.active;
        g_picture.peak = (int)g_display.peak;
    }
    if (g_display.active) {
        int rc = g_display_run(&g_display,RR_DISPLAY_INPUT);
        if (rc < 0) g_display_choice = -1;
        if (rc <= 0) g_picture.display = 0;
    }
}

static int display_present(int w,int h) {
    if (!g_display.active) return 0;
    g_display.width = w;
    g_display.height = h;
    g_display.vsync = g_vsync_cur == 1;
    g_display.paper_white = g_settings.pc_white ? g_settings.pc_white : 160;
    if (!g_display_run(&g_display,RR_DISPLAY_ACQUIRE)) goto fail;
    if (!g_display_fbo) p_glGenFramebuffers(1,&g_display_fbo);
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER,g_pres_fbo);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,g_display_fbo);
    p_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,g_display.texture,0);
    int ok = p_glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) p_glBlitFramebuffer(0,0,w,h,0,h,w,0,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    p_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    if (ok && g_display_run(&g_display,RR_DISPLAY_PRESENT)) return 1;
fail:
    rt_log("[display] falling back to OpenGL");
    g_display_run(&g_display,RR_DISPLAY_CLOSE);
    g_picture.display = 0;
    return 0;
}
#else
static void display_begin(void) {}
static int display_present(int w, int h) { (void)w; (void)h; return 0; }
#endif

static int copy_format_opaque(uint32_t exec) { return (((exec >> 4) & 7) | ((exec >> 3) & 1) << 3) == 4; }

static void efb_copy(const GxCmd* c, const GxUniforms* u) {
    int x = (int)c->copy[0], y = (int)c->copy[1], w = (int)c->copy[2], h = (int)c->copy[3];
    if (g_debug_frame)
        rt_log("[gxdbg] copy %d,%d %dx%d xfb %u clear %u dest %08X exec %06X", x, y, w, h, c->copy[4], c->copy[5], c->copy[10],
               c->copy[9]);
    efb_resolve();
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_hud_sc ? g_output_fbo : g_fbo);
    glDisable(GL_SCISSOR_TEST);
    if (c->copy[4]) {  /* to the XFB: show it */
        if (!g_headless && gx_take_display_copy(online_picture_limit())) {
            int ww, wh;
            SDL_GetWindowSize(g_win, &ww, &wh);
            if (ww <= 0 || wh <= 0) { ww = 1280; wh = 960; }
            settings_set_window_aspect((float)ww / (float)wh);  /* the fit mode (next frame) */
            pres_target(ww, wh);
            glColorMask(1, 1, 1, 1);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            /* the picture at the chosen aspect (settings.h), centred; the EFB is stored top row first:
             * flip while blitting to the window */
            float aspect = g_wide_k > 1.0f ? 4.0f / 3.0f * g_wide_k : settings_display_aspect();
            int sx = x, sw = w, sy = y, sh = h;
            if (c->copy[11]) {  /* online: this player's part of a split screen (gx_render.c), same scale both ways */
                sy = y + (int)(c->copy[11] >> 16), sh = (int)(c->copy[11] & 0xFFFF);
                aspect *= (float)h / (float)sh;
            }
            if (c->copy[12]) {
                sx = x + (int)(c->copy[12] >> 16); sw = (int)(c->copy[12] & 0xFFFF);
                aspect *= (float)sw / (float)w;
            }
            int dw = ww, dh = wh;
            if ((float)ww > (float)wh * aspect) dw = (int)((float)wh * aspect + 0.5f);
            else dh = (int)((float)ww / aspect + 0.5f);
            int dx = (ww - dw) / 2, dy = (wh - dh) / 2;
            if (!fsr_present(wx(sx), sy * EFB_SCALE, wx(sx + sw) - wx(sx), sh * EFB_SCALE, dx, dy, dw, dh))
                p_glBlitFramebuffer(wx(sx), sy * EFB_SCALE, wx(sx + sw), (sy + sh) * EFB_SCALE, dx, dy + dh, dx + dw, dy,
                                    GL_COLOR_BUFFER_BIT, GL_LINEAR);
            /* the menu's "Save screenshot": the game's picture without the menu on top (read before the
             * overlay is drawn; the user's first shots showed the settings window over the game) */
            pc_timer_end();
            if (g_settings.pc_low_queue && g_in_race && !g_last_draw)
                g_last_draw = p_glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            if (g_photo_draw && g_photo.capture) {
                g_photo.capture = 0;
                g_photo.result = -1;
                uint8_t* pixels = malloc((size_t)ww * wh * 4);
                if (pixels) {
                    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_pres_fbo);
                    glReadPixels(0, 0, ww, wh, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
                    for (size_t k = 3; k < (size_t)ww * wh * 4; k += 4) pixels[k] = 255;
                    char path[96];
                    snprintf(path, sizeof path, "build/photo_%llu.png", (unsigned long long)platform_now_ns());
#ifdef _WIN32
                    _mkdir("build");
#else
                    mkdir("build", 0777);
#endif
                    if (save_png(path, ww, wh, pixels)) g_photo.result = 1;
                    rt_log("[photo] %s%s", g_photo.result == 1 ? "" : "write failed: ", path);
                    free(pixels);
                }
            }
            if (g_audit_path[0]) {  /* SR_AUDIT: this picture, as shown, to a file */
                uint8_t* pixels = malloc((size_t)ww * wh * 4);
                if (pixels) {
                    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_pres_fbo);
                    glReadPixels(0, 0, ww, wh, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
                    for (size_t k = 3; k < (size_t)ww * wh * 4; k += 4) pixels[k] = 255;
                    if (!save_png(g_audit_path, ww, wh, pixels)) rt_log("[audit] write failed: %s", g_audit_path);
                    free(pixels);
                }
                g_audit_path[0] = 0;
            }
            uint8_t* menu_px = NULL;
            if (!g_photo_draw && g_same_k < 0 && overlay_take_screenshot_request()) {
                menu_px = malloc((size_t)ww * wh * 4);
                p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_pres_fbo);
                glReadPixels(0, 0, ww, wh, GL_RGBA, GL_UNSIGNED_BYTE, menu_px);
            }
            draw_overlay(ww, wh);
            if (g_same_k >= 0 || g_glcheck_k >= 0) {  /* SR_SKIPSAME / SR_GLCHECK: a repeat of this frame; saved, not counted */
                uint8_t* px = malloc((size_t)ww * wh * 4);
                p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_pres_fbo);
                glReadPixels(0, 0, ww, wh, GL_RGBA, GL_UNSIGNED_BYTE, px);
                for (size_t k = 3; k < (size_t)ww * wh * 4; k += 4) px[k] = 255;
                char path[64];
                snprintf(path, sizeof path, "build/same_%u_%02d.png", g_presented + 1, g_same_k >= 0 ? g_same_k : g_glcheck_k);
                save_png(path, ww, wh, px);
                free(px);
                goto presented;
            }
            if (!g_photo_draw) g_presented++;
            if (!g_photo_draw && g_presented % 600 == 0) {
                rt_log("[gl] %u game draws per picture sent together with the one before (SR_GL_NOMERGE=1: off; on by default on Windows and macOS, SR_GL_FAST=0: off)", g_fr_merged / 600);
                g_fr_merged = 0;
            }
            if (g_mark_request && !g_photo_draw) { int r = g_mark_request == 2; g_mark_request = 0; tester_mark(ww, wh, r); }
            int menu_shot = menu_px != NULL;
            int listed = 0;
            for (int k = 0; k < g_nshots; k++) listed |= g_presented == (unsigned)g_shot_list[k];
            if (listed) g_shot_at = (int)g_presented;
            if (!g_photo_draw && (menu_shot || (g_shot_at && g_presented == (unsigned)g_shot_at))) {
                uint8_t* px = menu_px;
                if (!px) {
                    px = malloc((size_t)ww * wh * 4);
                    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_pres_fbo);
                    glReadPixels(0, 0, ww, wh, GL_RGBA, GL_UNSIGNED_BYTE, px);
                }
                /* opaque: the picture's alpha is the EFB's, and viewers composite it over white */
                for (size_t k = 3; k < (size_t)ww * wh * 4; k += 4) px[k] = 255;
                char path[64];
                snprintf(path, sizeof path, "build/shot_%u.png", menu_shot ? g_presented : (unsigned)g_shot_at);
                save_png(path, ww, wh, px);
                free(px);
                rt_log("[gl] screenshot %s (VI field %u)", path, vi_field_count());
            }
            if (!display_present(ww, wh)) {
                if (!(SDL_GetWindowFlags(g_win) & SDL_WINDOW_MINIMIZED)) {
                    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_pres_fbo);
                    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                    p_glBlitFramebuffer(0, 0, ww, wh, 0, 0, ww, wh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                }
                { extern void ip_swap_time(uint64_t); const uint64_t t_swap = platform_now_ns(); SDL_GL_SwapWindow(g_win); ip_swap_time(platform_now_ns() - t_swap); }
            }
            /* Host intervals include CPU work and swap waits. Flag captures so
             * the synchronous PNG writer can be separated from gameplay. */
            static int timings = -1;
            if (timings < 0) timings = getenv("SR_PRESENT_TIMES") != NULL;
            if (timings) {
                static uint64_t previous;
                uint64_t now = platform_now_ns();
                if (previous && g_in_race && !g_photo_draw)
                    rt_log("[present] %u %llu us%s", g_presented, (unsigned long long)((now-previous)/1000),
                           menu_shot || listed ? " capture" : "");
                previous = now;
            }
        presented:;
        }
        g_hud_sc = 0;
    } else if ((int)c->copy[8] >= 0) {  /* to a texture: render-to-texture */
        GxTexture* t = gx_texture_get((int)c->copy[8]);
        GLuint tex = gl_texture((int)c->copy[8]);
        if (t && tex) {
            p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_copy_fbo);
            p_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
            glColorMask(1, 1, 1, 1);
            p_glBlitFramebuffer(wx(x), y * EFB_SCALE, wx(x + w), (y + h) * EFB_SCALE, 0, 0,
                                (GLint)(t->width * g_sc), (GLint)(t->height * g_sc), GL_COLOR_BUFFER_BIT, GL_LINEAR);
            if (copy_format_opaque(c->copy[9])) {  /* the target format has no alpha: it samples as 1 */
                glColorMask(0, 0, 0, 1);
                glClearColor(0, 0, 0, 1);
                glClear(GL_COLOR_BUFFER_BIT);
                glColorMask(1, 1, 1, 1);
            }
        }
    }
    p_glBindFramebuffer(GL_FRAMEBUFFER, DRAW_FBO);
    if (c->copy[5]) {  /* clear the copied rectangle */
        uint32_t argb = c->copy[6];
        uint32_t cm = u->bp[0x41];
        glEnable(GL_SCISSOR_TEST);
        glScissor(wx(x), y * EFB_SCALE, wx(x + w) - wx(x), h * EFB_SCALE);
        glColorMask((cm >> 3) & 1, (cm >> 3) & 1, (cm >> 3) & 1, (cm >> 4) & 1);
        glDepthMask((u->bp[0x40] >> 4) & 1 ? GL_TRUE : GL_FALSE);
        glClearColor(((argb >> 16) & 255) / 255.0f, ((argb >> 8) & 255) / 255.0f, (argb & 255) / 255.0f, (argb >> 24) / 255.0f);
        glClearDepth((double)c->copy[7] / 16777215.0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
}

/* ---- bloom and colour grading (PC only; settings bloom / grade_*) ----
 * Run on the EFB right after the last 3D (perspective) draw before each picture (XFB copy), so the HUD and
 * menus drawn after it stay as the game drew them. Bloom: the bright parts of a small copy of the picture
 * (a mip level: small highlights do not flicker), blurred at 1/4 and 1/8 of the native size (the same look at
 * every internal resolution), mixed back as a screen blend. Grading: exposure, contrast, saturation, warmth.
 * The EFB alpha is kept (the game blends with it later). */
static const char k_post_vert[] =
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "  v_uv = p;\n"
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
static const char k_post_bright[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex; uniform float u_lod; uniform float u_neon;\n"
    "void main() {\n"
    "  vec3 c = textureLod(u_tex, v_uv, u_lod).rgb;\n"
    /* neon night: coloured (saturated) lights pass at a lower threshold, so signs glow, not just white */
    "  float mx = max(c.r, max(c.g, c.b)), sat = mx - min(c.r, min(c.g, c.b));\n"
    "  float th = 0.62 - u_neon * 0.37 * smoothstep(0.15, 0.6, sat);\n"
    /* soft knee (0.15) and firefly damping: single very bright pixels do not sparkle */
    "  float kn = 0.15, sk = clamp(mx - th + kn, 0.0, 2.0 * kn); sk = sk * sk / (4.0 * kn);\n"
    "  float k = clamp(max(sk, mx - th) / (1.0 - th), 0.0, 1.0) / (1.0 + 0.5 * dot(c, vec3(0.2126, 0.7152, 0.0722)));\n"
    /* Let saturated signs cast a broader halo without whitening grey buildings. */
    "  float signLight = u_neon * smoothstep(0.12, 0.48, sat);\n"
    "  o = vec4(c * mix(k * k, k * 1.25, signLight), 1.0);\n"
    "}\n";
static const char k_post_blur[] =  /* 9-tap Gaussian in 5 linear fetches */
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex; uniform vec2 u_dir;\n"
    "void main() {\n"
    "  vec3 c = texture(u_tex, v_uv).rgb * 0.2270270;\n"
    "  c += (texture(u_tex, v_uv + u_dir * 1.3846154).rgb + texture(u_tex, v_uv - u_dir * 1.3846154).rgb) * 0.3162162;\n"
    "  c += (texture(u_tex, v_uv + u_dir * 3.2307692).rgb + texture(u_tex, v_uv - u_dir * 3.2307692).rgb) * 0.0702703;\n"
    "  o = vec4(c, 1.0);\n"
    "}\n";
static const char k_post_comp[] =
    "in vec2 v_uv; out vec4 o; uniform vec2 u_shock;\n"
    "uniform sampler2D u_scene, u_b0, u_b1, u_b2, u_b3, u_ao, u_rays, u_sh, u_dep, u_dofb, u_sky; uniform float u_bloom, u_aos, u_sb, u_ray, u_shs;\n"
    "uniform sampler2D u_panorama; uniform vec4 u_skyp,u_skyx,u_skyy,u_skyz; uniform float u_skyMix, u_cloudTurn, u_skyBlue;\n"
    "uniform float u_focus, u_clarity, u_scatter, u_shadowDetail, u_skyDetail; uniform vec4 u_grade; uniform vec4 u_dz; uniform vec4 u_rm; uniform sampler2D u_ssr; uniform float u_wet, u_neon;\n"
    "uniform vec2 u_fx; uniform float u_lens, u_time, u_rain, u_rainDark, u_gis, u_aexp, u_lc; uniform sampler2D u_gi, u_stk, u_exp;\n"
    /* a 17th texture does not link where a shader may read 16 (macOS), even when it shares a unit: there the racer
     * mask is read through the neon streaks' sampler (post() binds it in their place) */
    "#ifdef ONLY_16_TEXTURES\n#define u_chr u_stk\n#else\nuniform sampler2D u_chr;\n#endif\nuniform float u_chrs;\n"
    /* rain: thin slanted streaks in columns, each column with its own speed and phase; three layers (near ones larger
     * and faster) */
    "float rain_layer(vec2 uv, float cols, float speed, float len, float seed) {\n"
    "  float x = uv.x * cols + uv.y * cols * 0.12;\n"
    "  float col = floor(x);\n"
    "  float h = fract(sin(col * 12.9898 + seed) * 43758.5453);\n"
    "  if (h > 0.55) return 0.0;\n"
    "  float y = fract(uv.y * (0.6 + h) - u_time * speed * (0.8 + 0.4 * h) + h * 7.0);\n"
    "  float streak = smoothstep(0.0, len * 0.3, y) * (1.0 - smoothstep(len * 0.3, len, y));\n"
    "  return streak * (1.0 - smoothstep(0.0, 0.12, abs(fract(x) - 0.5)));\n"
    "}\n"  /* u_rm: remaster, haze, far blur, sky mip */
    "vec3 aces(vec3 x) { return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }\n"
    /* Gran Turismo (Uchimura 2017) curve: P 1, a 1, m 0.22, l 0.4, c 1.33 (toe), b 0 */
    "float gt1(float x) {\n"
    "  const float P = 1.0, a = 1.0, m = 0.22, l = 0.4, c = 1.33;\n"
    "  float l0 = (P - m) * l / a, S0 = m + l0, S1 = m + a * l0, C2 = a * P / (P - S1), CP = -C2 / P;\n"
    "  float w0 = 1.0 - smoothstep(0.0, m, x), w2 = step(m + l0, x), w1 = 1.0 - w0 - w2;\n"
    "  float T = m * pow(max(x, 0.0) / m, c), S = P - (P - S1) * exp(CP * (x - S0)), L = m + a * (x - m);\n"
    "  return T * w0 + L * w1 + S * w2;\n"
    "}\n"
    "vec3 gt3(vec3 x) { return vec3(gt1(x.r), gt1(x.g), gt1(x.b)); }\n"
    "void main() {\n"
    /* a rail boost's shockwave: a ring that runs outwards from him and bends the picture, its colours a little apart */
    "  vec4 s;\n"
    "  if (u_shock.x >= 0.0) {\n"
    "    vec2 d = (v_uv - vec2(0.5, 0.42)) * vec2(u_shock.y, 1.0);\n"
    "    float r = length(d), open = 1.0 - (1.0 - u_shock.x) * (1.0 - u_shock.x), fade = 1.0 - u_shock.x;\n"
    "    float x = (r - open * 1.15) / (0.07 + 0.10 * open);\n"
    "    float bend = x * exp(-x * x) * 0.075 * fade - 0.035 * fade * fade * fade * smoothstep(0.0, 0.5, r);\n"
    "    vec2 o2 = d / max(r, 1e-4) * bend / vec2(u_shock.y, 1.0);\n"
    "    s = vec4(textureLod(u_scene, v_uv + o2 * 1.18, 0.0).r, textureLod(u_scene, v_uv + o2, 0.0).g, textureLod(u_scene, v_uv + o2 * 0.82, 0.0).b, 1.0);\n"
    "    s.rgb += vec3(0.07, 0.09, 0.11) * exp(-x * x * 2.0) * fade;\n"
    "  } else s = textureLod(u_scene, v_uv, 0.0);\n"
    "  float d0 = 1.0, dist = 1e9;\n"
    "  if (u_rm.y > 0.0 || u_rm.z > 0.0 || u_clarity > 0.0 || u_scatter > 0.0 || u_skyDetail > 0.0 || u_skyMix != 0.0) {\n"
    "    d0 = textureLod(u_dep, v_uv, 0.0).r;\n"
    "    dist = d0 >= 0.99999 ? 1e9 : abs(u_dz.z / ((d0 - u_dz.x) * u_dz.y + u_dz.w));\n"
    "  }\n"
    "  float detail = u_clarity * smoothstep(22.0, 95.0, dist);\n"
    /* Sharpen the unshifted luminance. Otherwise the lens offset turns
     * moving coloured edges into a false high-frequency signal. */
    "  vec3 centreRGB = s.rgb;\n"
    /* lens: colour fringes towards the edges (red outwards, blue inwards), like a camera lens */
    "  if (u_lens > 0.0) {\n"
    "    vec2 cd = (v_uv - 0.5) * dot(v_uv - 0.5, v_uv - 0.5) * 0.012 * u_lens * (1.0 - detail);\n"
    "    s.r = textureLod(u_scene, v_uv + cd, 0.0).r;\n"
    "    s.b = textureLod(u_scene, v_uv - cd, 0.0).b;\n"
    "  }\n"
    /* The panorama follows camera rotation only. Depth protects track geometry.
     * A soft luminance key preserves the existing lights rendered without depth. */
    "  vec3 background=vec3(0.0); float skyMix=0.0;\n"
    "  if (u_skyMix!=0.0 && d0>=0.99999) {\n"
    "    vec2 q=v_uv*2.0-1.0; vec3 dir=vec3(q.x*u_skyp.x+u_skyp.y,q.y*u_skyp.z+u_skyp.w,-1.0);\n"
    "    vec2 a=-vec2(u_skyx.w,u_skyy.w), co=cos(a), si=sin(a);\n"
    "    dir.yz=mat2(co.y,si.y,-si.y,co.y)*dir.yz; dir.xz=mat2(co.x,si.x,-si.x,co.x)*dir.xz;\n"
    "    dir=normalize(dir.x*u_skyx.xyz+dir.y*u_skyy.xyz+dir.z*u_skyz.xyz);\n"
    "    vec2 uv=vec2(atan(dir.x,-dir.z)*0.15915494+0.5, acos(clamp(dir.y,-1.0,1.0))*0.31830989);\n"
    "    bool day=u_skyMix<0.0;\n"
    "    float mask=1.0-smoothstep(0.10,0.32,max(s.r,max(s.g,s.b)));\n"
    "    if (u_skyz.w<0.0) {\n"
    /* Keep the desert below the skyline. Aim the Milky Way through the
     * gap between towers while keeping it fixed in world space on turns. */
    "      float front=dot(dir.xz,vec2(0.309017,-0.951057));\n"
    "      float right=dot(dir.xz,vec2(0.951057,0.309017));\n"
    "      float north=0.481754*front+0.876307*dir.y;\n"
    "      float ahead=0.876307*front-0.481754*dir.y;\n"
    "      vec2 sphere=vec2(0.60+atan(right,ahead)*0.15915494,acos(clamp(north,-1.0,1.0))*0.31830989);\n"
    /* Blend to the clear side of the sky when looking below the tilted horizon.
     * Do not stretch a narrow band of stars down the entire screen. */
    "      vec3 texel=textureLod(u_panorama,sphere,0.28).rgb;\n"
    "      if (sphere.y>0.29) {\n"
    "        vec2 low=vec2(uv.x+0.22,0.035+0.285*abs(sin((uv.y-0.10)*3.14159265)));\n"
    "        texel=mix(texel,textureLod(u_panorama,low,0.28).rgb,smoothstep(0.29,0.345,sphere.y));\n"
    "      }\n"
    "      float light=dot(texel,vec3(0.21,0.72,0.07));\n"
    /* Suppress airglow with a single luminance curve. Preserve the
     * photographed RGB ratios through the dust lanes and star field. */
    "      float detail=max(light-1.02,0.0);\n"
    "      float exposure=(-u_skyz.w)*(0.043*light+0.46*detail*detail);\n"
    "      vec3 rgb=texel*(exposure/max(light,0.001));\n"
    "      background=pow(rgb/(1.0+rgb),vec3(0.4545));\n"
    "    } else {\n"
    "    if (day) uv=vec2(uv.x+u_cloudTurn,clamp(uv.y*0.84,0.0,0.5));\n"
    "    vec3 sky=textureLod(u_panorama,uv,0.35).rgb;\n"
    /* Neutral night exposure in linear light. Retain the HDR star peaks
     * and avoid grading this sky with the road's neon or warmth controls. */
    "    sky*=day?vec3(0.60,0.96,1.45)*mix(vec3(1.0),vec3(0.80,0.95,1.20),u_skyBlue):vec3(u_skyz.w);\n"
    "    background=pow(sky/(1.0+sky),vec3(0.4545));\n"
    "    }\n"
    "    skyMix=day?-u_skyMix:u_skyMix*mask;\n"
    "  }\n"
    /* Retain contrast in the distance before bloom and haze. Suppress
     * ringing around bright signs and avoid sharpening flat gradients. */
    "  if (detail > 0.001 && d0 < 0.99999) {\n"
    "    vec2 px = 1.45 / vec2(textureSize(u_scene,0));\n"
    "    vec3 avg = 0.25 * (textureLod(u_scene,v_uv+vec2(px.x,0),0.0).rgb + textureLod(u_scene,v_uv-vec2(px.x,0),0.0).rgb\n"
    "              + textureLod(u_scene,v_uv+vec2(0,px.y),0.0).rgb + textureLod(u_scene,v_uv-vec2(0,px.y),0.0).rgb);\n"
    "    float edge = dot(centreRGB-avg,vec3(0.25,0.5,0.25));\n"
    "    s.rgb += detail * smoothstep(0.005,0.04,abs(edge)) * clamp(edge*0.95,-0.075,0.075);\n"
    "  }\n"
    /* soft far background (depth of field): the blurred picture mixed in with distance */
    "  if (u_rm.z > 0.0) s.rgb = mix(s.rgb, texture(u_dofb, v_uv).rgb, u_rm.z * (1.0-detail) * (u_focus > 0.0 ? smoothstep(0.10, 0.85, abs(dist - u_focus) / u_focus) : smoothstep(60.0, 250.0, min(dist, 1e5)) * (0.26 + 0.48 * smoothstep(0.14, 0.47, length(v_uv - 0.5)))));\n"
    /* speed blur: the 3D picture streaks away from the point ahead of the racer (u_sb = strength); nothing in the
     * middle, growing towards the edges, so the racer stays sharp */
    "  if (u_sb > 0.0) {\n"
    "    vec2 d = v_uv - vec2(0.5, 0.56);\n"
    "    float r = length(d * vec2(1.3, 1.0));\n"
    "    float k = u_sb * (1.0-0.88*detail) * smoothstep(0.26, 0.67, r) * 0.070;\n"
    "    if (k > 0.0005) {\n"
    "      vec3 acc = s.rgb;\n"
    "      float j = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
    "      for (int i = 1; i < 8; i++) acc += textureLod(u_scene, v_uv - d * k * ((float(i) + j) / 8.0), 0.0).rgb;\n"
    "      s.rgb = mix(s.rgb, acc / 8.0, smoothstep(0.22, 0.48, r) * min(1.0, 1.7 * u_sb) * (1.0-0.82*detail));\n"
    "    }\n"
    "  }\n"
    /* four glow sizes (1/4 .. 1/32 of native): tight glow plus a wide soft halo */
    /* 0.56 / 0.46 were 0.8 / 0.65: Bloom on High lifted the whole picture by 8 of 255, a veil more than a glow (audit, 2026-12-22) */
    "  vec3 b = clamp(u_bloom * ((texture(u_b0, v_uv).rgb + texture(u_b1, v_uv).rgb) * 0.56 +\n"
    "                            (texture(u_b2, v_uv).rgb + texture(u_b3, v_uv).rgb) * 0.46), 0.0, 1.0);\n"
    /* racers (u_chr, racer_mask_pass) keep the game's own lighting: only a little of the screen shading on them */
    "  float chr = u_chrs > 0.0 ? texture(u_chr, v_uv).r : 0.0;\n"
    "  vec3 c = u_aos > 1.5 ? vec3(texture(u_ao, v_uv).r) : s.rgb * mix(1.0, pow(texture(u_ao, v_uv).r, 2.2), u_aos * (1.0 - 0.85 * chr));\n"
    "  if (u_shs > 1.5) c = vec3(texture(u_sh, v_uv).r); else if (u_shs > 0.0) {\n"
    /* shade is cool, not grey (sky light fills it), and is held back where the picture is already dark: full-strength
     * grey shadows drained a colourful track and turned tunnels and night tracks black (audit, 2026-12-18) */
    "    float sk = (1.0 - texture(u_sh, v_uv).r) * u_shs * smoothstep(0.03, 0.30, dot(c, vec3(0.299, 0.587, 0.114))) * (1.0 - 0.75 * chr);\n"
    "    c *= vec3(1.0) - sk * vec3(0.86, 0.78, 0.60);\n"
    "  }\n"
    /* Shade should carve contrast, not dim the whole picture (High and Ultra were 10 to 14 of 255 darker than the
     * original game in whole scenes; audit, 2026-12-22): what is open to the sun and the sky gets a little light
     * back, most in the midtones, nothing at white or black, nothing on the racers. */
    "  if ((u_aos > 0.0 && u_aos < 1.5) || (u_shs > 0.0 && u_shs < 1.5)) {\n"
    "    float open = (u_aos < 1.5 ? 0.15 * u_aos * texture(u_ao, v_uv).r : 0.0) + (u_shs > 0.0 && u_shs < 1.5 ? 0.20 * u_shs * texture(u_sh, v_uv).r : 0.0);\n"
    "    c += c * (1.0 - c) * open * (1.0 - chr);\n"
    "  }\n"
    /* ray-traced light bounce: the light arriving from nearby surfaces, tinted by this surface's colour (and a little
     * of it on its own, so dark walls still pick up neon) */
    "  if (u_gis > 0.0) {\n"
    "    vec4 gl = texture(u_gi, v_uv);\n"
    /* only where the arriving light is brighter than the surface itself (a dark wall beside a lit one, the road
     * under a sign). Added everywhere it lifted a whole bright scene: +19 brightness of 255 in an orange tunnel, the
     * daylight city pale (frozen-frame audit, 2026-12-22); the game's own lighting already holds the even part. */
    "    float gL = dot(gl.rgb, vec3(0.2126, 0.7152, 0.0722)), cL = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
    "    float need = smoothstep(-0.08, 0.22, gL - cL * 0.6);\n"
    "    if (u_gis > 1.5) c = gl.rgb; else c += min(gl.rgb * (c * 0.82 + 0.085) * u_gis * 2.6 * need, vec3(0.30));\n"
    "  }\n"
    /* wet streets: the surface a little darker (wet), the reflection added on top */
    "  if (u_wet > 0.0) {\n"
    "    vec4 rf = texture(u_ssr, v_uv);\n"
    /* Ripple reflected light only. Keep the road texture and mask stationary. */
    "    if (rf.a > 0.03 && u_fx.x * u_rain > 0.0) {\n"
    "      vec2 p = v_uv * vec2(55.0, 106.0);\n"
    "      float seed = fract(sin(dot(floor(p), vec2(41.3, 79.1))) * 1537.1);\n"
    "      float phase = fract(seed + 0.034 * u_time);\n"
    "      vec2 d = fract(p) - 0.5;\n"
    "      float ring = (1.0 - smoothstep(0.0, 0.10, abs(length(d) - 0.42 * phase))) * (1.0 - phase);\n"
    "      vec4 ripple = textureLod(u_ssr, v_uv + d * 0.025, 0.0);\n"
    "      rf.rgb = mix(rf.rgb, ripple.rgb + vec3(0.16), min(1.0, ring * u_rain * u_fx.x * (1.0 + u_fx.x)) * step(0.03,ripple.a));\n"
    "    }\n"
    /* Stretched highlights on wet roads, with the diffuse pavement still visible. */
    "    vec3 light = rf.rgb;\n"
    "    if (rf.a > 0.01 && u_neon > 0.0) {\n"
    "      vec2 dy = vec2(0.0, 0.006);\n"
    "      vec3 smear = 0.5 * (texture(u_ssr, v_uv - dy).rgb + texture(u_ssr, v_uv + dy).rgb);\n"
    "      light = mix(light, smear, 0.30 * u_neon);\n"
    "      light *= 1.0 + u_neon * smoothstep(0.22, 0.8, max(light.r, max(light.g,light.b)));\n"
    "    }\n"
    "    if (u_wet > 1.5) c = rf.a > 0.99 ? rf.rgb : rf.rgb * rf.a; else c = c * (1.0 - 0.35 * u_wet * rf.a) + light * rf.a * u_wet * 0.6;\n"
    "  }\n"
    /* distance haze tinted by the visible sky (its average colour, lightened); not on the sky itself */
    "  if (u_rm.y > 0.0 && dist < 1e8) {\n"
    "    vec4 sk = textureLod(u_sky, vec2(0.5), u_rm.w);\n"
    "    vec3 hz = sk.a > 0.002 ? sk.rgb / sk.a : vec3(0.72, 0.80, 0.92);\n"
    "    hz = mix(hz, vec3(1.0), 0.3 * (1.0 - u_neon));\n"
    /* neon night: the haze glows with the colour of the lights around it (the picture blurred at 1/4 size) */
    "    if (u_neon > 0.0) hz = mix(hz, texture(u_dofb, v_uv).rgb * 1.5 + vec3(0.02, 0.05, 0.07), u_neon);\n"
    "    c = mix(c, hz, u_rm.y * 0.6 * (1.0 - exp(-dist / 380.0)));\n"
    "  }\n"
    "  if (u_neon > 0.0) b = clamp(b + texture(u_stk, v_uv).rgb * vec3(0.7, 0.85, 1.15) * 0.55 * u_neon, 0.0, 1.0);\n"
    /* Use the broad bloom already gathered for this pixel as a light source.
     * Scattering builds over distance, leaving foreground silhouettes clear. */
    "  float air=0.0;\n"
    "  if (u_scatter>0.0 && d0<0.99999) {\n"
    /* Reserve headroom for bright facades and emissive signs before grading. */
    "    float room=1.0-smoothstep(0.18,0.58,max(c.r,max(c.g,c.b)));\n"
    "    air=u_scatter*room*(1.0-exp2(-max(dist-6.0,0.0)/95.0));\n"
    "    vec3 veil=textureLod(u_b3,v_uv,0.0).rgb*u_bloom;\n"
    "    b=mix(b,b/(1.0+1.7*b),u_scatter*0.85);\n"
    "    b+=(1.0-b)*air*min(veil*1.75,vec3(0.20));\n"
    "  }\n"
    "  c = 1.0 - (1.0 - c) * (1.0 - b);\n"
    "  if (u_ray > 0.0) c = 1.0 - (1.0 - c) * (1.0 - clamp(texture(u_rays, v_uv).rgb * u_ray * (1.0-0.72*u_scatter+1.8*air), 0.0, 1.0));\n"
    /* remaster light: the picture to linear light, bright parts opened up into highlights (so lights and sky glow
     * like an HDR picture), slightly brighter and warmer, then the filmic ACES curve and a little more colour */
    /* remaster light, revised with a study of modern games: (1) a bounded inverse tonemap: only the brightest part
     * (sRGB brightness above 0.6) is opened up, by brightness so colours keep their hue, at most 5x; (2) automatic
     * exposure; (3) the Gran Turismo (Uchimura) curve: a real toe for deeper darks, linear midtones, a smooth
     * shoulder; a brightness-preserving version (saturated mids) mixed into a per-channel one (natural roll-off to
     * white) by brightness; (4) modern-Sonic grade: cool shadows, warm highlights, vibrance, a little less colour
     * in the brightest tenth */
    "  if (u_rm.x > 0.0) {\n"
    "    vec3 lw3 = vec3(0.2126, 0.7152, 0.0722);\n"
    /* local contrast (like UE5's local exposure): large-scale brightness (the picture blurred at 1/4 size) compressed
     * a little, fine detail around it lifted; dark areas show texture instead of flat grey */
    "    if (u_rm.z >= 0.0 && u_lc > 0.0) {\n"
    "      float lb = log2(max(dot(texture(u_dofb, v_uv).rgb, lw3), 0.01)), lp0 = log2(max(dot(c, lw3), 0.01));\n"
    "      c *= mix(1.0, clamp(exp2(0.12 * (-1.3 - lb) + 0.2 * (lp0 - lb)), 0.6, 1.6), u_lc * u_rm.x);\n"
    "    }\n"
    "    vec3 lin = pow(max(c, 0.0), vec3(2.2));\n"
    "    float sl = dot(c, lw3);\n"
    "    float ex0 = sl > 0.6 ? 1.0 + 4.0 * pow((sl - 0.6) / 0.4, 2.0) : 1.0;\n"
    /* not on the racers: opening up their highlights turned the game's own soft shine on Sonic's quills into white
     * gloss streaks (user picture, 2026-12-22; frozen frame: gone with Remaster light off, there with Modern light off) */
    "    ex0 = mix(ex0, 1.0, 0.9 * chr);\n"
    "    vec3 hdr = lin * ex0 * vec3(1.03, 1.0, 0.96);\n"
    /* automatic exposure: the scene's average (sRGB, eased) against a target of 0.42; down to 0.45x when bright,
     * up to 1.15x when dark */
    "    if (u_aexp > 0.0) {\n"
    "      float avg = max(texture(u_exp, vec2(0.5)).r, 0.02);\n"
    "      float ex = clamp(pow(0.42 / avg, 1.6), 0.45, 1.15);\n"
    "      hdr *= mix(1.0, ex, u_aexp);\n"
    "    }\n"
    "    vec3 pc = gt3(hdr);\n"
    "    float hl = max(dot(hdr, lw3), 1e-4);\n"
    "    vec3 lp = hdr * (gt1(hl) / hl);\n"
    "    vec3 t = mix(lp, pc, 0.35 + 0.65 * smoothstep(0.6, 1.2, max(hdr.r, max(hdr.g, hdr.b))));\n"
    "    vec3 f = pow(clamp(t, 0.0, 1.0), vec3(1.0 / 2.2));\n"
    "    float fl = dot(f, lw3);\n"
    "    f *= mix(vec3(0.94, 1.0, 1.07), vec3(1.05, 1.0, 0.94), smoothstep(0.15, 0.75, fl));\n"
    "    float mx = max(f.r, max(f.g, f.b)), mn = min(f.r, min(f.g, f.b));\n"
    "    f = mix(vec3(fl), f, 1.0 + 0.18 * (1.0 - (mx - mn)));\n"
    "    f = mix(f, vec3(dot(f, lw3)), 0.3 * smoothstep(0.85, 1.0, fl));\n"
    "    c = mix(c, f, u_rm.x * (1.0 - 0.75 * chr));\n"
    /* triangular-noise dither (1/255): no banding in dark gradients */
    "    float n1 = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);\n"
    "    float n2 = fract(sin(dot(gl_FragCoord.xy, vec2(39.3468, 11.135))) * 24634.6345);\n"
    "    c += (n1 + n2 - 1.0) / 255.0;\n"
    "  }\n"
    /* The HDR sky already has a shoulder. Applying the remaster inverse
     * curve to it a second time clips the entire daylight sky to white. */
    "  if (u_skyMix<0.0 && skyMix>0.0) c=mix(clamp(c,0.0,1.0),background,skyMix);\n"
    "  c *= u_grade.x;\n"
    "  c = (c - 0.5) * u_grade.y + 0.5;\n"
    "  float l = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
    "  c = mix(vec3(l), c, u_grade.z);\n"
    "  c *= vec3(1.0 + u_grade.w, 1.0, 1.0 - u_grade.w);\n"
    /* neon night mood: teal shadows, warm pink-orange highlights, deeper blacks */
    "  if (u_neon > 0.0) {\n"
    "    float L = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
    "    vec3 tone = mix(vec3(0.80, 1.02, 1.10), vec3(1.10, 0.96, 1.02), smoothstep(0.15, 0.7, L));\n"
    /* Dim diffuse midtones. Keep lamp cores and saturated signs above the street. */
    "    float peak = max(c.r, max(c.g, c.b));\n"
    "    float hot = smoothstep(0.64, 1.0, peak) * (0.55 + 0.45 * smoothstep(0.08, 0.45, peak-L));\n"
    "    vec3 m = c * tone * mix(0.73, 1.16, hot);\n"
    "    m += vec3(0.012, 0.052, 0.056) * (1.0 - smoothstep(0.04, 0.50, L));\n"
    "    m += texture(u_b2, v_uv).rgb * vec3(0.26, 0.43, 0.50);\n"
    "    m = max(m - 0.025, 0.0) * 1.03;\n"
    "    float ml = dot(m, vec3(0.2126, 0.7152, 0.0722));\n"
    "    m = mix(vec3(ml), m, 1.13);\n"
    "    c = mix(c, m, u_neon * (1.0 - 0.6 * chr));\n"
    "  }\n"
    /* Recover detail from the same scene sample after blur. Preserve black
     * where the course itself is black and leave bright lamps alone. */
    "  if (u_shadowDetail > 0.0) {\n"
    "    vec3 src = max(s.rgb * u_grade.x, 0.0);\n"
    "    float light = dot(src, vec3(0.2126, 0.7152, 0.0722));\n"
    "    float weight = u_shadowDetail * (1.0 - smoothstep(0.20, 0.65, light));\n"
    "    vec3 recover = src * (0.86 + 0.52 * (1.0 - smoothstep(0.0, 0.23, light)));\n"
    "    c += weight * max(recover - c, 0.0);\n"
    "  }\n"
    /* Retain the original sky gradient where the light shafts and grade
     * would otherwise turn it white. Only touch the far background. */
    "  if (u_skyDetail > 0.0 && d0 >= 0.99999) {\n"
    "    float blue = smoothstep(0.03, 0.23, s.b - s.r);\n"
    "    float veil = smoothstep(0.42, 0.85, min(c.r,c.g));\n"
    "    c = mix(c, s.rgb * u_grade.x, u_skyDetail * veil * blue);\n"
    "  }\n"
    /* Ease the brightest channels into the display range after grading.
     * Fade the remaster contribution over replacement skies. */
    "  float protect = max(smoothstep(0.0, 0.55, u_neon),\n"
    "                      smoothstep(0.0, 0.55, u_rm.x) * (1.0 - skyMix));\n"
    "  if (protect > 0.0) {\n"
    "    vec3 excess = max(c - 0.80, 0.0);\n"
    "    vec3 shoulder = excess * inversesqrt(1.0 + 25.0 * excess * excess);\n"
    "    c += (shoulder - excess) * protect;\n"
    "  }\n"
    /* rain (u_rain): lit by the light behind it (the picture blurred at 1/4 size), slightly cooler and darker overall */
    /* under a roof or in a tunnel it does not rain (user, 2026-12-15): the share of open sky (far depth) in a grid
     * over the upper part of the picture (EFB rows 6-33 %, top first) scales the rain, so it fades out when the top of the view is covered */
    "  float rainOpen = 0.0;\n"
    "  if (u_rain > 0.0) {\n"
    "    for (int i = 0; i < 6; i++) for (int j = 0; j < 4; j++)\n"
    "      { vec2 q = vec2(0.1 + 0.16 * float(i), 0.06 + 0.09 * float(j));  /* the EFB is stored top row first */\n"
    "        vec3 k = textureLod(u_scene, q, 0.0).rgb;\n"
    "        rainOpen += textureLod(u_dep, q, 0.0).r >= 0.99999 && (u_rainDark == 0.0 || max(k.r, max(k.g, k.b)) < 0.16) ? 1.0 : 0.0; }\n"
    "    rainOpen = smoothstep(0.08, 0.4, rainOpen / 24.0);\n"
    "  }\n"
    "  if (u_rain > 0.0 && rainOpen > 0.0) {\n"
    "    float r = rain_layer(v_uv, 90.0, 0.045, 0.22, 1.3) * 0.55 + rain_layer(v_uv, 55.0, 0.07, 0.3, 7.1) * 0.8\n"
    "            + rain_layer(v_uv, 28.0, 0.11, 0.4, 3.7);\n"
    "    vec3 lit = texture(u_dofb, v_uv).rgb * 1.8 + vec3(0.18, 0.2, 0.24);\n"
    "    c = mix(c * mix(vec3(1.0), vec3(0.94, 0.96, 1.0), u_rain * rainOpen), lit, clamp(r * 0.47 * u_rain * rainOpen, 0.0, 0.6));\n"
    "  }\n"
    /* Short light trails confined to the periphery at riding speed. */
    "  if (u_fx.y > 0.01 && abs(v_uv.x - 0.5) > 0.28) {\n"
    "    vec2 d = v_uv - vec2(0.5, 0.46);\n"
    "    float a = atan(d.y, d.x) * 47.0;\n"
    "    float h = fract(sin(floor(a) * 78.23) * 531.0);\n"
    "    float s = fract(length(d) * 1.9 - u_time * 0.052 + h * 16.0);\n"
    "    float tail = smoothstep(0.32, 0.5, abs(d.x)) * smoothstep(0.68, 0.96, s) * (1.0 - smoothstep(0.96, 1.0, s));\n"
    "    tail *= (1.0 - smoothstep(0.02, 0.165, abs(fract(a) - 0.5))) * smoothstep(0.48, 0.86, h);\n"
    "    c += vec3(0.52, 0.78, 1.0) * (min(u_fx.y * (2.0 + 1.8 * u_fx.x), 1.35) * tail);\n"
    "  }\n"
    /* lens: soft vignette and a faint moving film grain */
    "  if (u_lens > 0.0) {\n"
    "    vec2 vd = (v_uv - 0.5) * vec2(1.0, 0.85);\n"
    "    c *= 1.0 - u_lens * 0.32 * smoothstep(0.18, 0.62, dot(vd, vd) * 2.0);\n"
    "    float g = fract(sin(dot(gl_FragCoord.xy + u_time * 61.7, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;\n"
    "    c += g * 0.022 * u_lens * (1.0 - dot(c, vec3(0.33)));\n"
    "  }\n"
    "  if (u_skyMix>0.0 && skyMix>0.0) c=mix(clamp(c,0.0,1.0),background,skyMix);\n"
    "  if (u_chrs > 1.5) c = vec3(chr);\n"
    "  if (u_rm.y > 1.5) c = vec3(dist < 1e8 ? 1.0 - exp(-dist / 380.0) : 1.0, smoothstep(60.0, 250.0, min(dist, 1e5)), 0.0);\n"  /* testing: SR_HAZE_VIEW */
    "  o = vec4(clamp(c, 0.0, 1.0), s.a);\n"
    "}\n";
/* ---- ambient occlusion (PC only; setting ao) ----
 * Soft shading where surfaces meet (under rails, in corners, around the racers), made from the EFB depth alone, so
 * it needs no knowledge of the game: depth -> distance with the last 3D draw's projection (XF P4/P5) and depth
 * viewport (zscale/zoffset, the inverse of gx.vert's gl_Position.z), view position from the P0..P3 projection, the
 * normal from the nearer of each pair of neighbours (no halos at edges), 12 samples on a spiral in a sphere of
 * u_rad world units (SAO-style: occlusion = how much of the nearby geometry sits above the surface). Computed at half
 * resolution, then a depth-aware blur in two directions; multiplied into the 3D picture before bloom and grading. */
static const char k_post_ao[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex; uniform vec4 u_pj; uniform vec4 u_dz; uniform vec2 u_size;\n"
    "uniform float u_rad, u_px;\n"
    "float dist(ivec2 p) {\n"
    "  float d = texelFetch(u_tex, clamp(p, ivec2(0), ivec2(u_size) - 1), 0).r;\n"
    "  return abs(u_dz.z / ((d - u_dz.x) * u_dz.y + u_dz.w));\n"
    "}\n"
    "vec3 vpos(ivec2 p) {\n"
    "  float l = dist(p);\n"
    "  vec2 n = (vec2(p) + 0.5) / u_size * 2.0 - 1.0;\n"
    "  return vec3((n.x + u_pj.y) / u_pj.x * l, (n.y + u_pj.w) / u_pj.z * l, -l);\n"
    "}\n"
    "void main() {\n"
    "  ivec2 p = ivec2(v_uv * u_size);\n"
    "  if (texelFetch(u_tex, p, 0).r >= 0.99999) { o = vec4(1.0); return; }\n"
    "  vec3 c = vpos(p);\n"
    "  vec3 l = vpos(p - ivec2(1, 0)), r = vpos(p + ivec2(1, 0)), d = vpos(p - ivec2(0, 1)), u = vpos(p + ivec2(0, 1));\n"
    "  vec3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;\n"
    "  vec3 dy = abs(u.z - c.z) < abs(c.z - d.z) ? u - c : c - d;\n"
    "  vec3 nrm = normalize(cross(dx, dy));\n"
    "  if (dot(nrm, -c) < 0.0) nrm = -nrm;\n"
    "  float rpx = u_rad * u_px / -c.z;\n"
    "  if (rpx < 1.0) { o = vec4(1.0); return; }\n"
    "  rpx = min(rpx, 0.12 * u_size.y);\n"
    "  float a0 = 6.2831853 * fract(52.9829189 * fract(dot(vec2(p), vec2(0.06711056, 0.00583715))));\n"
    "  float occ = 0.0;\n"
    "  for (int i = 0; i < 12; i++) {\n"
    "    float t = (float(i) + 0.5) / 12.0;\n"
    "    float a = a0 + t * 6.2831853 * 7.0;\n"
    "    vec3 s = vpos(p + ivec2(vec2(cos(a), sin(a)) * t * rpx));\n"
    "    vec3 v = s - c;\n"
    "    float vv = dot(v, v), vn = dot(v, nrm);\n"
    "    float f = max(u_rad * u_rad - vv, 0.0) / (u_rad * u_rad);\n"
    "    occ += f * f * f * max((vn - 0.01 * -c.z) * inversesqrt(vv + 0.0001), 0.0);\n"
    "  }\n"
    "  o = vec4(vec3(clamp(1.0 - occ * (4.0 / 12.0), 0.0, 1.0)), 1.0);\n"
    "}\n";
static const char k_post_aoblur[] =  /* depth-aware 9-tap blur; u_tex = AO, u_dep = EFB depth */
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_dep; uniform vec2 u_dir; uniform float u_contact;\n"
    "void main() {\n"
    "  float z0 = texture(u_dep, v_uv).r, s = 0.0, w = 0.0;\n"
    /* A short ray hit should stay tight. Soften the penumbra on
     * separated blockers, leaving the AO filter unchanged. */
    "  float width = u_contact > 0.5 ? mix(5.0, 17.0, smoothstep(0.05, 0.52, texture(u_tex, v_uv).r)) : 12.0;\n"
    "  for (int i = -4; i <= 4; i++) {\n"
    "    vec2 q = v_uv + u_dir * float(i);\n"
    "    float k = exp(-float(i * i) / width) * exp(-abs(texture(u_dep, q).r - z0) * 4000.0);\n"
    "    s += texture(u_tex, q).r * k;\n"
    "    w += k;\n"
    "  }\n"
    "  o = vec4(vec3(s / w), 1.0);\n"
    "}\n";
/* ---- sun rays (PC only; setting sun_rays) ----
 * Light shafts from the sun around buildings and objects (GPU Gems 3 ch. 13): the sun's place on the screen comes
 * from the frame's far light (gx_render.c, eye space) and the last 3D draw's projection. The sky's pixels (far
 * depth), brighter near the sun, are smeared towards the sun in 48 steps at half size and added as a screen blend.
 * Fades out when the sun leaves the screen; none when it is behind the camera. */
static const char k_post_raymask[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_dep; uniform vec4 u_sun;\n"
    "void main() {\n"
    "  if (textureLod(u_dep, v_uv, 0.0).r < 0.99999) { o = vec4(0.0, 0.0, 0.0, 1.0); return; }\n"
    "  vec3 c = textureLod(u_tex, v_uv, 1.0).rgb;\n"
    "  vec2 d = (v_uv - u_sun.xy) * vec2(u_sun.z, 1.0);\n"
    "  float near = exp(-dot(d, d) * 5.5);\n"
    "  float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
    "  o = vec4(mix(c, vec3(1.0, 0.93, 0.78), 0.6) * smoothstep(0.08, 0.5, lum) * near * 1.3, 1.0);\n"
    "}\n";
static const char k_post_rays[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex; uniform vec2 u_sun;\n"
    "void main() {\n"
    "  vec2 step = (v_uv - u_sun) * (0.7 / 48.0);\n"
    "  float j = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
    "  vec2 p = v_uv - step * j;\n"
    "  vec3 acc = vec3(0.0); float w = 1.0;\n"
    "  for (int i = 0; i < 48; i++) {\n"
    "    acc += texture(u_tex, p).rgb * w;\n"
    "    w *= 0.955;\n"
    "    p -= step;\n"
    "  }\n"
    "  o = vec4(acc / 18.0, 1.0);\n"
    "}\n";
/* ---- sun shadows (PC only; setting sun_shadows) ----
 * Shadows in the sun's direction (the frame's far light, as the sun rays) traced through the EFB depth: from each
 * surface point 24 jittered steps towards the sun; a step that ends just behind a visible surface (closer to the
 * camera, within a thickness) is in shadow. Only what is on screen casts: the racer onto the track, rails, signs,
 * bridges. Half size, the AO blur, multiplied into the 3D picture. u_fl = the viewport's x/y flips. */
static const char k_post_shadow[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex; uniform vec4 u_pj; uniform vec4 u_dz; uniform vec2 u_size;\n"
    "uniform vec4 u_sun; uniform vec2 u_fl; uniform float u_len;\n"
    "float dist(vec2 uv) {\n"
    "  float d = textureLod(u_tex, uv, 0.0).r;\n"
    "  return abs(u_dz.z / ((d - u_dz.x) * u_dz.y + u_dz.w));\n"
    "}\n"
    "void main() {\n"
    "  float d0 = textureLod(u_tex, v_uv, 0.0).r;\n"
    "  if (d0 >= 0.99999) { o = vec4(1.0); return; }\n"
    "  float l = dist(v_uv);\n"
    "  vec2 n = (v_uv * 2.0 - 1.0) * u_fl;\n"
    "  vec3 p = vec3((n.x + u_pj.y) / u_pj.x * l, (n.y + u_pj.w) / u_pj.z * l, -l);\n"
    "  float j = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
    "  float sh = 0.0;\n"
    "  for (int i = 0; i < 24; i++) {\n"
    "    float t = (float(i) + j + 0.5) / 24.0;\n"
    "    vec3 q = p + u_sun.xyz * (t * t * u_len + 0.02 * l);\n"
    "    if (q.z > -0.1) break;\n"
    "    vec2 s = vec2(q.x / -q.z * u_pj.x - u_pj.y, q.y / -q.z * u_pj.z - u_pj.w) * u_fl * 0.5 + 0.5;\n"
    "    if (any(lessThan(s, vec2(0.0))) || any(greaterThan(s, vec2(1.0)))) break;\n"
    "    float sd = dist(s), qd = -q.z;\n"
    "    float th = 3.0 + 0.03 * qd;\n"
    /* not by what lies at nearly the starting depth: with the sun ahead of the camera the ray runs into the screen
     * through the racer itself, and his whole back went dark (user, 2026-12-18) */
    "    if (sd < qd - 0.002 * qd - 0.1 && sd > qd - th && abs(sd - l) > 0.9 + 0.012 * l) { sh = 1.0 - t * 0.5; break; }\n"
    "  }\n"
    "  o = vec4(vec3(1.0 - sh), 1.0);\n"
    "}\n";
/* ---- wet streets (PC only; setting wet) ----
 * Screen-space reflections on surfaces facing up (normal from depth against the frame's far light, which points
 * up on every track seen so far; straight up in the picture without one): the reflected view ray is marched
 * through the EFB depth (28 growing steps, then 4 halving refinement steps), the picture at the hit is taken,
 * slightly blurred (mip 1), faded at the screen edges and with distance, weighted by a Fresnel term. rgb =
 * reflection, a = weight. Half size. */
static const char k_post_ssr[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_scene; uniform vec4 u_pj; uniform vec4 u_dz; uniform vec2 u_size;\n"
    "uniform vec4 u_up; uniform vec2 u_fl; uniform float u_dbg; uniform vec2 u_jitter;\n"
    "float dist(vec2 uv) { float d = textureLod(u_tex, uv, 0.0).r; return d >= 0.99999 ? 1e6 : abs(u_dz.z / ((d - u_dz.x) * u_dz.y + u_dz.w)); }\n"
    "vec3 vpos(vec2 uv) { float l = dist(uv); vec2 n = ((uv-u_jitter) * 2.0 - 1.0) * u_fl;\n"
    "  return vec3((n.x + u_pj.y) / u_pj.x * l, (n.y + u_pj.w) / u_pj.z * l, -l); }\n"
    "vec2 proj(vec3 q) { return vec2(q.x / -q.z * u_pj.x - u_pj.y, q.y / -q.z * u_pj.z - u_pj.w) * u_fl * 0.5 + 0.5 + u_jitter; }\n"
    "void main() {\n"
    "  vec2 px = 2.0 / u_size;\n"
    /* Sample depth at texel centres. Half-size fragment centres lie on
     * full-size depth boundaries. Fractional differences made the normal
     * fluctuate as the nearest sample flipped between adjacent texels. */
    "  vec2 uv = (floor((v_uv + u_jitter) * u_size) + 0.5) / u_size;\n"
    "  vec3 c = vpos(uv), l = vpos(uv - vec2(px.x, 0.0)), r = vpos(uv + vec2(px.x, 0.0));\n"
    "  if (c.z <= -1e6) { o = vec4(0.0); return; }\n"
    "  vec3 d = vpos(uv - vec2(0.0, px.y)), u = vpos(uv + vec2(0.0, px.y));\n"
    "  vec3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;\n"
    "  vec3 dy = abs(u.z - c.z) < abs(c.z - d.z) ? u - c : c - d;\n"
    /* Use both neighbours on continuous planes, one side at depth breaks. */
    "  if (abs(r.z+l.z-2.0*c.z) < 0.003 * -c.z) dx = r-l;\n"
    "  if (abs(u.z+d.z-2.0*c.z) < 0.003 * -c.z) dy = u-d;\n"
    "  vec3 n = normalize(cross(dx, dy));\n"
    "  if (dot(n, -c) < 0.0) n = -n;\n"
    "  float ground = smoothstep(0.82, 0.95, dot(n, u_up.xyz));\n"
    "  if (u_dbg > 0.5) { o = vec4(max(dot(n, u_up.xyz), 0.0), ground, 0.0, 1.0); return; }\n"
    "  if (ground <= 0.0) { o = vec4(0.0); return; }\n"
    /* The depth sample moves across a half-resolution pixel as jitter
     * changes. Intersect the fixed pixel-centre ray with its local plane.
     * Reject large corrections at grazing angles and depth discontinuities. */
    "  vec2 ndc = (v_uv*2.0-1.0)*u_fl;\n"
    "  vec3 ray = vec3((ndc+u_pj.yw)/u_pj.xz,-1.0);\n"
    "  float planeZ = dot(n,c) / min(-0.0001,dot(n,ray));\n"
    "  if (abs(planeZ+c.z) < 0.03 * -c.z) c=ray*planeZ;\n"
    "  vec3 v = normalize(c), rd = reflect(v, n);\n"
    "  c += n * clamp(-c.z * 0.00045, 0.003, 0.05);\n"
    /* Stable short steps around the rider. Random first steps used to switch
     * adjacent pixels between a near hit and the distant environment. */
    "  float stp = 0.14 + 0.004 * -c.z, t = stp;\n"
    "  vec3 q = c; vec2 hit = vec2(-1.0); float prev = 0.0, confidence = 0.0;\n"
    "  for (int i = 0; i < 28; i++) {\n"
    "    q = c + rd * t;\n"
    "    if (q.z > -0.5) break;\n"
    "    vec2 s = proj(q);\n"
    "    if (any(lessThan(s, vec2(0.0))) || any(greaterThan(s, vec2(1.0)))) break;\n"
    "    float sd = dist(s), qd = -q.z;\n"
    "    if (sd < qd && qd - sd < max(1.6, stp * 1.8)) {\n"
    "      float a = prev, b = t;\n"
    "      for (int k = 0; k < 4; k++) { float m = 0.5 * (a + b); vec3 mq = c + rd * m; if (dist(proj(mq)) < -mq.z) b = m; else a = m; }\n"
    "      vec3 hq = c + rd * b; vec2 huv = proj(hq);\n"
    /* At a depth break the refined ray can land well behind the sample.
     * Fade marginal hits into the same fallback used when the ray misses. */
    "      float gap = (-hq.z - dist(huv)) / max(1.6, stp);\n"
    "      if (gap < 1.0) { hit = huv; confidence = 1.0 - smoothstep(0.25, 1.0, gap); break; }\n"
    "    }\n"
    "    prev = t; t += stp; stp *= 1.21;\n"
    "  }\n"
    "  float fres = 0.25 + 0.75 * pow(1.0 - max(dot(-v, n), 0.0), 3.0);\n"
    /* no hit on screen: a soft mirror of the picture (the upper part above this point, much blurred), weaker, like an
     * environment fallback, so the whole road reads as wet */
    "  if (hit.x < 0.0) { o = vec4(textureLod(u_scene, vec2(v_uv.x, clamp(1.0 - v_uv.y, 0.0, 1.0)), 3.5).rgb, ground * fres * 0.45); return; }\n"
    "  vec2 e = min(hit, 1.0 - hit);\n"
    "  float edge = confidence * smoothstep(0.0, 0.08, min(e.x, e.y));\n"
    /* farther reflected things blur more (rough wet asphalt) */
    "  float rough = clamp(1.0 + prev * 0.015, 1.0, 3.0);\n"
    "  vec3 fb = textureLod(u_scene, vec2(v_uv.x, clamp(1.0 - v_uv.y, 0.0, 1.0)), 3.5).rgb;\n"
    "  o = vec4(mix(fb, textureLod(u_scene, hit-u_jitter, rough).rgb, edge), ground * fres * mix(0.45, 1.0, edge));\n"
    "}\n";
/* Reconstruct small missing patches inside the road, keeping its silhouette
 * separate from the rider. Bilinear taps cover a 5x5 footprint at half size. */
static const char k_post_wet_filter[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_last, u_motion; uniform float u_reuse, u_rough;\n"
    "void main() {\n"
    "  vec4 centre = texture(u_tex, v_uv);\n"
    /* Only close pinholes surrounded on all four sides. Never expand a
     * reflection over a silhouette or into open space at the road edge. */
    "  if (centre.a == 0.0) {\n"
    "    float h = min(textureLodOffset(u_tex,v_uv,0.0,ivec2(-1,0)).a, textureLodOffset(u_tex,v_uv,0.0,ivec2(1,0)).a);\n"
    "    if (h < 0.05 || min(textureLodOffset(u_tex,v_uv,0.0,ivec2(0,-1)).a, textureLodOffset(u_tex,v_uv,0.0,ivec2(0,1)).a) < 0.05) { o = vec4(0.0); return; }\n"
    "  }\n"
    /* Broaden the existing nine taps along the road. Limit the footprint
     * at low coverage so the filter cannot drag lights over the rider. */
    "  float spread=u_rough*smoothstep(0.03,0.38,centre.a);\n"
    "  vec2 px = (vec2(1.35)+spread*vec2(0.95,1.5)) / vec2(textureSize(u_tex, 0));\n"
    "  vec3 colour = vec3(0.0); float weight = 0.0, coverage = 0.0;\n"
    "  vec4 lo=vec4(1.0), hi=vec4(0.0);\n"
    "  for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++) {\n"
    "    vec4 tap = textureLod(u_tex, v_uv + vec2(x,y)*px, 0.0);\n"
    "    if (tap.a>0.01) { lo=min(lo,tap); hi=max(hi,tap); }\n"
    "    float k = (x == 0 ? 2.0 : 1.0) * (y == 0 ? 2.0 : 1.0);\n"
    "    colour += tap.rgb * (tap.a*k); weight += tap.a*k; coverage += k*step(0.01,tap.a);\n"
    "  }\n"
    "  o = vec4(colour / max(weight, 0.001), weight / max(coverage, 1.0));\n"
    /* The rider tends to stay in place on screen while road markings move.
     * Pick the closer candidate, keeping only locally supported colours. */
    "  if (u_reuse>0.0 && coverage>0.0) {\n"
    "    vec4 h=textureLod(u_last,v_uv,0.0);\n"
    "    vec2 q=v_uv-textureLod(u_motion,v_uv,0.0).xy;\n"
    "    vec4 m=textureLod(u_last,q,0.0);\n"
    /* A hard switch between the two previous positions leaves steps in
     * reflected signs. Crossfade close matches only where both have coverage.
     * On disocclusion fall back to the closer valid sample or current colour. */
    "    if (m.a>0.01 && all(lessThan(abs(q-0.5),vec2(0.5)))) {\n"
    "      float delta=length(h-o)-length(m-o);\n"
    "      h=mix(h,m,h.a>0.01 ? smoothstep(-0.12,0.12,delta) : 1.0);\n"
    "    }\n"
    "    float trust=0.82*(1.0-smoothstep(0.05,0.40,length(h-o)));\n"
    "    if (h.a>0.01) o=mix(o,clamp(h,lo-0.035,hi+0.035),trust);\n"
    "  }\n"
    "}\n";
/* ---- ray-traced light bounce (PC only; setting gi) ----
 * Screen-space ray-traced indirect light: from each surface point 8 rays in a cosine-weighted hemisphere around the
 * normal (rotated per pixel), each marched 10 growing steps through the EFB depth up to u_rad units; the first hit's
 * colour (picture mip 2) is the light arriving from that direction. rgb = the average, a = how many rays hit. Third
 * size; then a depth-aware colour blur; the composite adds it lit by the surface's own colour. */
static const char k_post_ssgi[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_scene; uniform vec4 u_pj; uniform vec4 u_dz; uniform vec2 u_size;\n"
    "uniform vec2 u_fl; uniform float u_rad;\n"
    "float dist(vec2 uv) { float d = textureLod(u_tex, uv, 0.0).r; return d >= 0.99999 ? 1e6 : abs(u_dz.z / ((d - u_dz.x) * u_dz.y + u_dz.w)); }\n"
    "vec3 vpos(vec2 uv) { float l = dist(uv); vec2 n = (uv * 2.0 - 1.0) * u_fl;\n"
    "  return vec3((n.x + u_pj.y) / u_pj.x * l, (n.y + u_pj.w) / u_pj.z * l, -l); }\n"
    "vec2 proj(vec3 q) { return vec2(q.x / -q.z * u_pj.x - u_pj.y, q.y / -q.z * u_pj.z - u_pj.w) * u_fl * 0.5 + 0.5; }\n"
    "void main() {\n"
    "  if (textureLod(u_tex, v_uv, 0.0).r >= 0.99999) { o = vec4(0.0); return; }\n"
    "  vec2 px = 1.0 / u_size;\n"
    "  vec3 c = vpos(v_uv), l = vpos(v_uv - vec2(px.x, 0.0)), r = vpos(v_uv + vec2(px.x, 0.0));\n"
    "  vec3 d = vpos(v_uv - vec2(0.0, px.y)), u = vpos(v_uv + vec2(0.0, px.y));\n"
    "  vec3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;\n"
    "  vec3 dy = abs(u.z - c.z) < abs(c.z - d.z) ? u - c : c - d;\n"
    "  vec3 n = normalize(cross(dx, dy));\n"
    "  if (dot(n, -c) < 0.0) n = -n;\n"
    "  vec3 t1 = normalize(abs(n.y) < 0.9 ? cross(n, vec3(0.0, 1.0, 0.0)) : cross(n, vec3(1.0, 0.0, 0.0))), t2 = cross(n, t1);\n"
    "  float j = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
    "  float j2 = fract(j * 7.31 + 0.37);\n"
    "  vec3 acc = vec3(0.0); float hits = 0.0;\n"
    "  for (int i = 0; i < 8; i++) {\n"
    "    float a = 6.2831853 * (float(i) + j) / 8.0;\n"
    "    float s = (float(i % 4) + j2) / 4.0, sr = sqrt(s);\n"
    "    vec3 rd = normalize(t1 * cos(a) * sr + t2 * sin(a) * sr + n * sqrt(max(1.0 - s, 0.0)));\n"
    "    float stp = u_rad / 18.0 * (0.7 + 0.6 * j2), t = stp;\n"
    "    for (int k = 0; k < 10; k++) {\n"
    "      vec3 q = c + n * 0.3 + rd * t;\n"
    "      if (q.z > -0.5) break;\n"
    "      vec2 sp = proj(q);\n"
    "      if (any(lessThan(sp, vec2(0.0))) || any(greaterThan(sp, vec2(1.0)))) break;\n"
    "      float sd = dist(sp);\n"
    "      if (sd < -q.z && -q.z - sd < max(3.0, t * 0.6)) { acc += textureLod(u_scene, sp, 2.0).rgb; hits += 1.0; break; }\n"
    "      t += stp; stp *= 1.25;\n"
    "    }\n"
    "  }\n"
    "  o = vec4(acc / 8.0, hits / 8.0);\n"
    "}\n";
static const char k_post_cblur[] =  /* depth-aware 9-tap colour blur (rgba); u_tex = colour, u_dep = EFB depth */
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_dep; uniform vec2 u_dir;\n"
    "void main() {\n"
    "  float z0 = texture(u_dep, v_uv).r, w = 0.0; vec4 s = vec4(0.0);\n"
    "  for (int i = -4; i <= 4; i++) {\n"
    "    vec2 q = v_uv + u_dir * float(i);\n"
    "    float k = exp(-float(i * i) / 10.0) * exp(-abs(texture(u_dep, q).r - z0) * 4000.0);\n"
    "    s += texture(u_tex, q) * k; w += k;\n"
    "  }\n"
    "  o = s / w;\n"
    "}\n";
/* ---- automatic exposure (PC only; setting auto_exposure) ----
 * Eye adaptation like modern HDR games: the 3D picture's average brightness (its smallest mip, centre-weighted
 * by sampling a 3x3 of a small mip) eased towards the new value each picture (about half a second), kept in a 1x1
 * target that alternates with the previous one. The composite turns it into an exposure: bright scenes come down a
 * lot, dark scenes go up only a little (night stays night), then the filmic curve rolls the highlights off. */
static const char k_post_expo[] =
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_prev; uniform float u_mip, u_k;\n"
    "void main() {\n"
    "  vec3 lw = vec3(0.2126, 0.7152, 0.0722); float s = 0.0, w = 0.0;\n"
    "  for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) {\n"
    "    vec2 p = vec2(0.2 + 0.3 * float(x), 0.25 + 0.25 * float(y));\n"
    "    float k = (x == 1 ? 2.0 : 1.0) * (y == 1 ? 2.0 : 1.0);\n"
    "    s += dot(textureLod(u_tex, p, u_mip).rgb, lw) * k; w += k;\n"
    "  }\n"
    "  float cur = s / w, prev = texture(u_prev, vec2(0.5)).r;\n"
    "  o = vec4(vec3(prev <= 0.0 ? cur : mix(prev, cur, u_k)), 1.0);\n"
    "}\n";
static const char k_post_skyavg[] =  /* the sky's pixels (far depth) with their colour, others 0: its mips average it */
    "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex, u_dep;\n"
    "void main() {\n"
    "  float sky = textureLod(u_dep, v_uv, 0.0).r >= 0.99999 ? 1.0 : 0.0;\n"
    "  o = vec4(textureLod(u_tex, v_uv, 1.0).rgb * sky, sky);\n"
    "}\n";
enum { PP_BRIGHT, PP_BLUR, PP_COMP, PP_AO, PP_AOBLUR, PP_RAYMASK, PP_RAYS, PP_SHADOW, PP_SKYAVG, PP_SSR, PP_SSGI, PP_CBLUR, PP_EXPO, PP_WET_FILTER, PP_N };
static GLuint g_exp_tex[2], g_exp_fbo[2];
static int g_exp_cur;
static int g_gi_w, g_gi_h;
static unsigned g_ssr_cur, g_ssr_next;
static GLuint g_dof_tex[2], g_dof_fbo[2], g_sky_tex, g_sky_fbo, g_ssr_tex[2], g_ssr_fbo[2], g_gi_tex[2], g_gi_fbo[2];

static GLuint g_sh_tex[2], g_sh_fbo[2];
static GLuint g_pp_prog[PP_N], g_pp_vao, g_scene_tex, g_scene_fbo, g_bl_tex[8], g_bl_fbo[8], g_ao_tex[2], g_ao_fbo[2];
static GLuint g_ray_tex[2], g_ray_fbo[2], g_stk_tex[2], g_stk_fbo[2];
static int g_post_has_sun;
static float g_post_amb;
/* how much of the sun reaches the scene now, 0..1, eased: the stage's ambient light is 0.28-0.56 in daylight and
 * 0.17-0.20 in tunnels and on night tracks (measured, below). Sun shadows and ray shading follow it: at full
 * strength indoors and at night they only made a dark place black (audit, 2026-12-18). */
static float g_sunlit = 1.0f;
static float g_post_sun[4];
static int g_scene_w, g_scene_h, g_bl_w[4], g_bl_h[4], g_ao_w, g_ao_h;

/* the night effects (neon night, wet streets, rain) follow the dark-sky test unless "on every track" is chosen */
static int night_needed(void) {
    return g_settings.neon_auto && (g_settings.neon > 0 || g_settings.wet > 0 || g_settings.rain > 0);
}
static float g_post_time;  /* animation follows game frames, including interpolated poses */
static float g_post_shock = -1.0f;  /* GxFrame shock */
static float g_post_sb;  /* this frame's speed blur amount (GxFrame speed_blur) */

#ifdef _WIN32
static int vk_picture(const GxUniforms* u, int w, int h, int ow, int oh, GLuint dest);
#endif
static void taa_setup(void);
static void taa_post(int w, int h, const GxUniforms* u);
static int racer_mask_pass(int w, int h);
static GLuint g_chr_prog, g_chr_tex, g_chr_fbo;  /* the racer mask (racer_mask_pass) */
static int g_chr_ready;  /* this picture has a racer mask (the graphics module gets it in the scene copy's alpha) */
static int g_chr_w, g_chr_h, g_chr_view;  /* g_chr_view: SR_AUDIT line key "chr_view=1": show the mask itself */
/* the tracks under an open daytime sky that take the cloud sky: Metal City, and Splash Canyon and SEGA Carnival
 * (user, 2026-12-18) */
static int day_sky_stage(int stage) { return stage == 1 || stage == 2 || stage == 8; }
static int local_sky_enabled(int stage) {
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)  /* the optional sky panoramas: SDL platforms (2026-12-18) */
    return g_settings.pc_sky && ((day_sky_stage(stage) && g_settings.pc_day_clouds) ||
                                 (stage==9 && g_settings.pc_night_stars));
#else
    (void)stage;
    return 0;
#endif
}
/* Without an installed panorama, keep the original rendering path and cost. */
static int sky_available(int stage);
static int post_wanted(void) {
    if (g_photo_draw || (g_in_race && (g_settings.pc_clarity || sky_available(g_picture.track) || g_settings.track_light[g_picture.track]))) return 1;
#ifdef _WIN32
    if (g_in_race && (g_rt_shadow || g_rt_contact)) return 1;
#endif
    if (g_settings.taa && g_in_race) return 1;
    return g_settings.bloom > 0 || g_settings.ao > 0 || g_settings.speed_blur > 0 || g_settings.pc_effects > 0 || g_settings.sun_rays > 0 ||
           g_settings.sun_shadows > 0 || g_settings.remaster > 0 || g_settings.haze > 0 || g_settings.far_blur > 0 ||
           g_settings.wet > 0 || g_settings.neon > 0 || g_settings.lens > 0 || g_settings.rain > 0 || g_bounce > 0 || g_settings.grade_bright != 0 || g_settings.grade_contrast != 100 ||
           g_settings.grade_sat != 100 || g_settings.grade_warm != 0;
}

static void pp_target(GLuint tex, GLuint fbo, int w, int h, int mips) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    if (mips) p_glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}

/* one full-target pass of program prog reading tex (unit 0) */
static void pp_pass(int prog, GLuint tex, GLuint fbo, int w, int h, float dx, float dy) {
    p_glUseProgram(g_pp_prog[prog]);
    if (prog == PP_BLUR) p_glUniform2f(p_glGetUniformLocation(g_pp_prog[prog], "u_dir"), dx, dy);
    p_glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

/* one full-target pass of an already set up program reading tex (unit 0) */
static void pp_pass_prog(GLuint prog, GLuint tex, GLuint fbo, int w, int h) {
    p_glUseProgram(prog);
    p_glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

static void post_projection(const GxUniforms* u, float* x, float* ox, float* y, float* oy) {
    float ac = f32(u->xfr[0x7C]), fs = f32(u->xfr[0x7D]), py = fabsf(*y);
    float scale = fs > 0 && fs != 1 && py > 0 ? 1.0f / (tanf(fs * atanf(1.0f / py)) * py) : 1.0f;
    float sx = scale * (ac > 1 ? ac : 1);
    *x *= sx; *ox *= sx;
    *y *= scale; *oy *= scale;
}

/* ambient occlusion into g_ao_tex[0] (half size), from the EFB depth and the projection of u (the last 3D draw) */
static void ao_pass(const GxUniforms* u, int w, int h) {
    float P0 = f32(u->xfr[0x20]), P1 = f32(u->xfr[0x21]), P2 = f32(u->xfr[0x22]), P3 = f32(u->xfr[0x23]);
    post_projection(u, &P0, &P1, &P2, &P3);
    float P4 = f32(u->xfr[0x24]), P5 = f32(u->xfr[0x25]), zs = f32(u->xfr[0x1C]), zo = f32(u->xfr[0x1F]);
    if (zs == 0.0f || P0 == 0.0f || P2 == 0.0f) return;
    static int logged;
    if (!logged++)
        rt_log("[ao] projection P0 %g P2 %g P4 %g P5 %g, near %g far %g, depth scale %g offset %g", P0, P2, P4, P5,
               P5 / (P4 - 1.0f), P5 / P4, zs, zo);
    static float rad = -1.0f;
    if (rad < 0.0f) rad = getenv("SR_AO_RADIUS") ? (float)atof(getenv("SR_AO_RADIUS")) : 12.0f;
    GLuint pr = g_pp_prog[PP_AO];
    p_glUseProgram(pr);
    p_glUniform4f(p_glGetUniformLocation(pr, "u_pj"), P0, P1, P2, P3);
    /* distance = |P5 / ((d - zo/F) * F/zs + P4)|, F = 2^24 - 1 */
    p_glUniform4f(p_glGetUniformLocation(pr, "u_dz"), zo / 16777215.0f, 16777215.0f / zs, P5, P4);
    p_glUniform2f(p_glGetUniformLocation(pr, "u_size"), (float)w, (float)h);
    p_glUniform1f(p_glGetUniformLocation(pr, "u_rad"), rad);
    p_glUniform1f(p_glGetUniformLocation(pr, "u_px"), 0.5f * (float)h * fabsf(P2));  /* pixels per unit at distance 1 */
    pp_pass_prog(pr, g_efb_depth, g_ao_fbo[0], g_ao_w, g_ao_h);
    p_glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_efb_depth);
    p_glActiveTexture(GL_TEXTURE0);
    pr = g_pp_prog[PP_AOBLUR];
    p_glUseProgram(pr);
    p_glUniform1f(p_glGetUniformLocation(pr, "u_contact"), 0.0f);
    p_glUniform2f(p_glGetUniformLocation(pr, "u_dir"), 1.0f / (float)g_ao_w, 0.0f);
    pp_pass_prog(pr, g_ao_tex[0], g_ao_fbo[1], g_ao_w, g_ao_h);
    p_glUseProgram(pr);
    p_glUniform2f(p_glGetUniformLocation(pr, "u_dir"), 0.0f, 1.0f / (float)g_ao_h);
    pp_pass_prog(pr, g_ao_tex[1], g_ao_fbo[0], g_ao_w, g_ao_h);
}

/* sun shadows into g_sh_tex[0] (half size); returns their strength for the composite, 0 = none this picture */
static float shadow_pass(const GxUniforms* u, int w, int h) {
    if (!g_post_has_sun || !u) return 0.0f;
    float P0 = f32(u->xfr[0x20]), P1 = f32(u->xfr[0x21]), P2 = f32(u->xfr[0x22]), P3 = f32(u->xfr[0x23]);
    post_projection(u, &P0, &P1, &P2, &P3);
    float P4 = f32(u->xfr[0x24]), P5 = f32(u->xfr[0x25]), zs = f32(u->xfr[0x1C]), zo = f32(u->xfr[0x1F]);
    float xs = f32(u->xfr[0x1A]), ys = f32(u->xfr[0x1B]);
    if (zs == 0.0f || P0 == 0.0f || P2 == 0.0f) return 0.0f;
    static float len = -1.0f;
    if (len < 0.0f) len = getenv("SR_SHADOW_LEN") ? (float)atof(getenv("SR_SHADOW_LEN")) : 40.0f;
    GLuint pr = g_pp_prog[PP_SHADOW];
    p_glUseProgram(pr);
    p_glUniform4f(p_glGetUniformLocation(pr, "u_pj"), P0, P1, P2, P3);
    p_glUniform4f(p_glGetUniformLocation(pr, "u_dz"), zo / 16777215.0f, 16777215.0f / zs, P5, P4);
    p_glUniform2f(p_glGetUniformLocation(pr, "u_size"), (float)w, (float)h);
    p_glUniform4f(p_glGetUniformLocation(pr, "u_sun"), g_post_sun[0], g_post_sun[1], g_post_sun[2], 0.0f);
    p_glUniform2f(p_glGetUniformLocation(pr, "u_fl"), xs < 0 ? -1.0f : 1.0f, ys < 0 ? -1.0f : 1.0f);
    p_glUniform1f(p_glGetUniformLocation(pr, "u_len"), len);
    pp_pass_prog(pr, g_efb_depth, g_sh_fbo[0], g_ao_w, g_ao_h);
    p_glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_efb_depth);
    p_glActiveTexture(GL_TEXTURE0);
    pr = g_pp_prog[PP_AOBLUR];
    p_glUseProgram(pr);
    p_glUniform1f(p_glGetUniformLocation(pr, "u_contact"), 1.0f);
    p_glUniform2f(p_glGetUniformLocation(pr, "u_dir"), 1.0f / (float)g_ao_w, 0.0f);
    pp_pass_prog(pr, g_sh_tex[0], g_sh_fbo[1], g_ao_w, g_ao_h);
    p_glUseProgram(pr);
    p_glUniform2f(p_glGetUniformLocation(pr, "u_dir"), 0.0f, 1.0f / (float)g_ao_h);
    pp_pass_prog(pr, g_sh_tex[1], g_sh_fbo[0], g_ao_w, g_ao_h);
    if (getenv("SR_SHADOW_VIEW")) return 2.0f;  /* testing: the shadows alone, in grey */
    return (float)g_settings.sun_shadows / 100.0f * 0.62f;  /* 100% = 78 % of the light gone in shadow (was half: the audit of 2026-12-18 could hardly see it) */
}

/* sun rays into g_ray_tex[1] (half size); returns their strength for the composite, 0 = none this picture */
static float rays_pass(const GxUniforms* u, int w, int h) {
    if (!g_post_has_sun || !u) return 0.0f;
    float x = g_post_sun[0], y = g_post_sun[1], z = g_post_sun[2];
    float P0 = f32(u->xfr[0x20]), P1 = f32(u->xfr[0x21]), P2 = f32(u->xfr[0x22]), P3 = f32(u->xfr[0x23]);
    post_projection(u, &P0, &P1, &P2, &P3);
    float xs = f32(u->xfr[0x1A]), ys = f32(u->xfr[0x1B]);
    float fx = xs < 0 ? -1.0f : 1.0f, fy = ys < 0 ? -1.0f : 1.0f;
    float sx, sy, fade = 1.0f;
    float nx = z < -0.05f ? (P0 * x + P1 * z) / -z * fx : 9.0f, ny = z < -0.05f ? (P2 * y + P3 * z) / -z * fy : 9.0f;
    if (fabsf(nx) <= 1.2f && fabsf(ny) <= 1.2f) {  /* the sun on (or at) the screen: rays from it */
        sx = nx * 0.5f + 0.5f, sy = ny * 0.5f + 0.5f;
    } else {
        /* off screen (Metal City's sun is overhead): from just past the screen's edge in the sun's direction, so
         * the light streams in through the gaps the way it falls; a little weaker */
        float dx = P0 * x * fx, dy = P2 * y * fy, dl = sqrtf(dx * dx + dy * dy);
        if (dl < 1e-4f) return 0.0f;  /* straight ahead or behind */
        dx /= dl, dy /= dl;
        float t = 0.62f / (fabsf(dx) > fabsf(dy) ? fabsf(dx) : fabsf(dy));
        sx = 0.5f + dx * t, sy = 0.5f + dy * t;
        fade = 0.45f;  /* was 0.75: with the sun overhead the rays were a warm veil over the whole sky and city (audit, 2026-12-22) */
    }
    static unsigned logged;
    if (getenv("SR_SUNLOG") && logged++ % 120 == 0)
        rt_log("[sun] eye dir %.2f %.2f %.2f -> screen %.2f %.2f, fade %.2f, light %.2f", x, y, z, sx, sy, fade, g_post_sun[3]);
    GLuint pr = g_pp_prog[PP_RAYMASK];
    p_glUseProgram(pr);
    p_glUniform4f(p_glGetUniformLocation(pr, "u_sun"), sx, sy, (float)w / (float)h, 0.0f);
    p_glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_efb_depth);
    p_glActiveTexture(GL_TEXTURE0);
    pp_pass_prog(pr, g_scene_tex, g_ray_fbo[0], g_ao_w, g_ao_h);
    pr = g_pp_prog[PP_RAYS];
    p_glUseProgram(pr);
    p_glUniform2f(p_glGetUniformLocation(pr, "u_sun"), sx, sy);
    pp_pass_prog(pr, g_ray_tex[0], g_ray_fbo[1], g_ao_w, g_ao_h);
    float light = g_post_sun[3] < 0.3f ? 0.3f : g_post_sun[3];
    return fade * light * (float)g_settings.sun_rays / 100.0f;
}

static void post_setup(void) {
    if (!g_pp_vao) {
        static const char* const fs[PP_N] = {k_post_bright, k_post_blur, k_post_comp, k_post_ao, k_post_aoblur,
                                             k_post_raymask, k_post_rays, k_post_shadow, k_post_skyavg, k_post_ssr,
                                             k_post_ssgi, k_post_cblur, k_post_expo, k_post_wet_filter};
        for (int i = 0; i < PP_N; i++) {
            g_pp_prog[i] = p_glCreateProgram();
            p_glAttachShader(g_pp_prog[i], compile(GL_VERTEX_SHADER, k_post_vert));
            p_glAttachShader(g_pp_prog[i], compile(GL_FRAGMENT_SHADER, fs[i]));
            p_glLinkProgram(g_pp_prog[i]);
            GLint ok;
            p_glGetProgramiv(g_pp_prog[i], GL_LINK_STATUS, &ok);
            if (!ok) {
                char log[2048];
                p_glGetProgramInfoLog(g_pp_prog[i], sizeof log, NULL, log);
                rt_fatal("post-process shader %d link error:\n%s", i, log);
            }
            p_glUseProgram(g_pp_prog[i]);
            p_glUniform1i(p_glGetUniformLocation(g_pp_prog[i], "u_tex"), 0);
        }
        p_glUseProgram(g_pp_prog[PP_COMP]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_panorama"), 15);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_scene"), 0);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_b0"), 1);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_b1"), 2);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_ao"), 3);
        p_glUseProgram(g_pp_prog[PP_AOBLUR]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_AOBLUR], "u_dep"), 1);
        p_glUseProgram(g_pp_prog[PP_RAYMASK]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_RAYMASK], "u_dep"), 1);
        p_glUseProgram(g_pp_prog[PP_COMP]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_rays"), 4);
        glGenTextures(2, g_ray_tex);
        p_glGenFramebuffers(2, g_ray_fbo);
        glGenTextures(2, g_stk_tex);
        p_glGenFramebuffers(2, g_stk_fbo);
        p_glUseProgram(g_pp_prog[PP_COMP]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_stk"), 11);
        glGenTextures(2, g_sh_tex);
        p_glGenFramebuffers(2, g_sh_fbo);
        p_glUseProgram(g_pp_prog[PP_COMP]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_sh"), 5);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_dep"), 6);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_dofb"), 7);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_sky"), 8);
        p_glUseProgram(g_pp_prog[PP_SKYAVG]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_SKYAVG], "u_dep"), 1);
        glGenTextures(2, g_dof_tex);
        p_glGenFramebuffers(2, g_dof_fbo);
        glGenTextures(1, &g_sky_tex);
        p_glGenFramebuffers(1, &g_sky_fbo);
        glGenTextures(2, g_ssr_tex);
        p_glGenFramebuffers(2, g_ssr_fbo);
        p_glUseProgram(g_pp_prog[PP_WET_FILTER]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_WET_FILTER],"u_last"),1);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_WET_FILTER],"u_motion"),2);
        glGenTextures(2, g_gi_tex);
        p_glGenFramebuffers(2, g_gi_fbo);
        glGenTextures(2, g_exp_tex);
        p_glGenFramebuffers(2, g_exp_fbo);
        for (int k = 0; k < 2; k++) {
            pp_target(g_exp_tex[k], g_exp_fbo[k], 1, 1, 0);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        p_glUseProgram(g_pp_prog[PP_EXPO]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_EXPO], "u_prev"), 1);
        p_glUseProgram(g_pp_prog[PP_COMP]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_exp"), 12);
        p_glUseProgram(g_pp_prog[PP_SSGI]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_SSGI], "u_scene"), 1);
        p_glUseProgram(g_pp_prog[PP_CBLUR]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_CBLUR], "u_dep"), 1);
        p_glUseProgram(g_pp_prog[PP_COMP]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_gi"), 10);
        p_glUseProgram(g_pp_prog[PP_SSR]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_SSR], "u_scene"), 1);
        p_glUseProgram(g_pp_prog[PP_COMP]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_ssr"), 9);
        glGenTextures(2, g_ao_tex);
        p_glGenFramebuffers(2, g_ao_fbo);
        p_glGenVertexArrays(1, &g_pp_vao);
        glGenTextures(1, &g_scene_tex);
        p_glGenFramebuffers(1, &g_scene_fbo);
        glGenTextures(8, g_bl_tex);
        p_glGenFramebuffers(8, g_bl_fbo);
        p_glUseProgram(g_pp_prog[PP_COMP]);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_b2"), 13);
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_b3"), 14);
    }
}

#if 1  /* every desktop build (2026-12-18: was Windows only; the Mac and Linux read Graphics/Skies in the game's folder) */
/* A local, optional equirectangular Radiance panorama. Decode once, never ship the file. */
static GLuint g_panorama[3]; /* Qwantani, Sunflowers, Rogland */
static void sky_load(int slot) {
    static int attempted[3];
    if (attempted[slot]) return;
    attempted[slot] = 1;
    const char* name = slot==1?"sunflowers_puresky":slot==2?"rogland_clear_night":"qwantani_night_puresky";
    char path[1024];
#ifdef _WIN32
    const char* base = SDL_getenv("LOCALAPPDATA");
    if (!base || SDL_snprintf(path,sizeof path,"%s/RidersRebuilt/Graphics/Skies/%s_4k.hdr",base,name) >= (int)sizeof path) return;
#else  /* the Mac and Linux: the game's own folder (the Mac app's ~/Riders Rebuilt) */
    SDL_snprintf(path,sizeof path,"Graphics/Skies/%s_4k.hdr",name);
#endif
    float* sky_read(const char* path, int* width, int* height);
    int w, h;
    float* pixels = sky_read(path,&w,&h);
    if (!pixels) {
        rt_log("[sky] no usable local 4K %s panorama",slot==1?"day":"night");
        return;
    }
    /* Meter the sky above the horizon, excluding the nadir. */
    double sum=0;
    unsigned n=0;
    for (int y=h/10;y<h*48/100;y+=8) for (int x=0;x<w;x+=8) {
        const float* c=pixels+3*(y*w+x);
        sum+=log(fmax(1e-12,0.21*c[0]+0.72*c[1]+0.07*c[2]));
        n++;
    }
    float scale = (float)((slot==1 ? 0.68 : slot==2 ? 1.0 : 0.052)/exp(sum/n));
    for (int i=0;i<w*h*3;i++) pixels[i]=fminf(32.0f,fmaxf(0,pixels[i]*scale));
    glGenTextures(1,&g_panorama[slot]);
    glBindTexture(GL_TEXTURE_2D,g_panorama[slot]);
    glTexImage2D(GL_TEXTURE_2D,0,0x8C3A /* R11F_G11F_B10F */,w,h,0,GL_RGB,GL_FLOAT,pixels);
    free(pixels);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    p_glGenerateMipmap(GL_TEXTURE_2D);
    rt_log("[sky] %s loaded %dx%d, scale %.4g",slot==1?"day":slot==2?"Rogland":"Qwantani Night",w,h,scale);
}
#endif

static int sky_available(int stage) {
#if 1  /* every desktop build (2026-12-18: was Windows only; the Mac and Linux read Graphics/Skies in the game's folder) */
    if (!local_sky_enabled(stage)) return 0;
    int slot = day_sky_stage(stage) ? 1 : g_settings.pc_galaxy ? 2 : 0;
    sky_load(slot);
    if (slot == 2 && !g_panorama[slot]) sky_load(slot = 0);
    return g_panorama[slot] != 0;
#else
    (void)stage;
    return 0;
#endif
}

static float g_sky_basis[9];
static void sky_bind(GLuint program, const GxUniforms* u) {
    float amount=0;
#if 1  /* every desktop build (2026-12-18: was Windows only; the Mac and Linux read Graphics/Skies in the game's folder) */
    if (local_sky_enabled(g_picture.track) && g_in_race && u && g_post_frame->sky_view) {
        p_glActiveTexture(GL_TEXTURE15);
        int day = day_sky_stage(g_picture.track);
        int slot = day ? 1 : g_settings.pc_galaxy ? 2 : 0;
        sky_load(slot);
        if (slot==2 && !g_panorama[slot]) sky_load(slot=0);
        glBindTexture(GL_TEXTURE_2D,g_panorama[slot]);
        if (g_panorama[slot]) {
            float x=f32(u->xfr[0x20]), y=f32(u->xfr[0x22]), ox=f32(u->xfr[0x21]), oy=f32(u->xfr[0x23]);
            post_projection(u,&x,&ox,&y,&oy);
            if (x && y) {
                p_glUniform4f(p_glGetUniformLocation(program,"u_skyp"), (f32(u->xfr[0x1A])<0?-1:1)/x, ox/x,
                              (f32(u->xfr[0x1B])<0?-1:1)/y, oy/y);
                const float* m=g_sky_basis;
                p_glUniform4f(p_glGetUniformLocation(program,"u_skyx"),m[0],m[1],m[2],g_photo_draw?g_photo.yaw:0);
                p_glUniform4f(p_glGetUniformLocation(program,"u_skyy"),m[3],m[4],m[5],g_photo_draw?g_photo.pitch:0);
                p_glUniform4f(p_glGetUniformLocation(program,"u_skyz"),m[6],m[7],m[8],(slot==2 ? -1.0f : 1.0f)*powf(g_settings.pc_night_sky*0.01f,2.2f));
                amount=g_settings.pc_sky*(day?-0.01f:0.01f);
            }
        }
        p_glActiveTexture(GL_TEXTURE0);
    }
#else
    (void)u;
#endif
    /* One revolution per 100000 game ticks. The repeat sampler makes
     * wrap continuous at the same point as the interpolated effect clock. */
    if (amount<0) p_glUniform1f(p_glGetUniformLocation(program,"u_cloudTurn"),
                               g_settings.pc_cloud_drift ? g_post_time*0.00001f : 0);
    /* SEGA Carnival: the same clouds a little bluer, like a clear day (user, 2026-12-18) */
    p_glUniform1f(p_glGetUniformLocation(program,"u_skyBlue"),(g_picture.track==8||g_picture.track==1)?1.0f:0.0f);  /* SEGA Carnival, Metal City (user, 2026-12-18): a bluer day sky */
    p_glUniform1f(p_glGetUniformLocation(program,"u_skyMix"),amount);
}

static void post_process(const GxUniforms* u3d) {
    int w = efb_w(g_efb_k), h = EFB_H;
    post_setup();
    if (w != g_scene_w || h != g_scene_h) {
        g_scene_w = w, g_scene_h = h;
        pp_target(g_scene_tex, g_scene_fbo, w, h, 1);
        for (int l = 0; l < 4; l++) {  /* 1/4, 1/8, 1/16 and 1/32 of the native 640 x k by 528 */
            g_bl_w[l] = w / g_sc / (4 << l), g_bl_h[l] = h / g_sc / (4 << l);
            pp_target(g_bl_tex[2 * l], g_bl_fbo[2 * l], g_bl_w[l], g_bl_h[l], 0);
            pp_target(g_bl_tex[2 * l + 1], g_bl_fbo[2 * l + 1], g_bl_w[l], g_bl_h[l], 0);
        }
        for (int k = 0; k < 2; k++) pp_target(g_dof_tex[k], g_dof_fbo[k], g_bl_w[0], g_bl_h[0], 0);
        for (int k = 0; k < 2; k++) pp_target(g_stk_tex[k], g_stk_fbo[k], g_bl_w[0], g_bl_h[0], 0);
        g_ao_w = w / 2, g_ao_h = h / 2;
        pp_target(g_sky_tex, g_sky_fbo, g_ao_w, g_ao_h, 1);
        for (int k=0;k<2;k++) pp_target(g_ssr_tex[k],g_ssr_fbo[k],g_ao_w,g_ao_h,0);
        g_ssr_next = 0;
        g_gi_w = (w + 2) / 3, g_gi_h = (h + 2) / 3;
        for (int k = 0; k < 2; k++) pp_target(g_gi_tex[k], g_gi_fbo[k], g_gi_w, g_gi_h, 0);
        for (int k = 0; k < 2; k++) {
            pp_target(g_ray_tex[k], g_ray_fbo[k], g_ao_w, g_ao_h, 0);
            pp_target(g_sh_tex[k], g_sh_fbo[k], g_ao_w, g_ao_h, 0);
            pp_target(g_ao_tex[k], g_ao_fbo[k], g_ao_w, g_ao_h, 0);
            glClearColor(1, 1, 1, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
    efb_resolve();
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glColorMask(1, 1, 1, 1);
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_fbo);  /* the picture so far */
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_scene_fbo);
    p_glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    /* Depth is read-only throughout the post chain, including the velocity pass. */
    if (g_samples > 1 && (g_taa_on || g_settings.ao || (g_in_race && u3d))) {
        p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_ms_fbo);
        p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fbo);
        p_glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    }
    /* the final shader already uses 16 textures (0-15). A 17th where the card has one (every Windows and Linux card);
     * where it stops at 16 (macOS) the mask takes the neon streaks' place while those are off. */
    int chr_unit = tex_units() > 16 ? 16 : 11;
    int chr = g_in_race && u3d && (g_settings.ao || g_settings.sun_shadows || g_rt_shadow || g_rt_contact || g_settings.remaster ||
                                   g_settings.neon || g_chr_view) &&
              (chr_unit == 16 || g_settings.neon <= 0) ? racer_mask_pass(w, h) : 0;
    g_chr_ready = chr;
    if (g_taa_on) taa_post(w, h, u3d);
#ifdef _WIN32
    else if (g_in_race && !g_settings.taa && (g_rt_shadow || g_rt_contact)) {
        vk_picture(u3d,w,h,w,h,g_scene_fbo);
    }
#endif
    p_glBindVertexArray(g_pp_vao);
    static float night = 0.0f;
    /* night test (dark tracks only): the stage's ambient light on lit draws (GxFrame.ambient), eased; frames
     * without lit draws keep the last value. Racers' ambient measured on nine tracks: night city 0.18-0.20, a dark
     * forest track 0.17-0.19, every day track 0.28-0.56 (Sand Ruins dips to 0.20 briefly). <= 0.21 night, >= 0.25 day,
     * eased over ~4 s. (A sky-brightness test was fooled by bright tunnel ends.) */
    /* the stage's brightest racer ambient so far in this race decides (tunnels dim it on day tracks: Metal City's
     * drop to 0.17-0.20 there, the night city never goes above ~0.20) */
    static float amb_max;
    /* decide only after 8 s of race pictures: Metal City starts in a dim area, so night effects (wet floor,
     * neon) came on for the first stretch and vanished later in the race (user, 2026-12-14) */
    static unsigned race_pics;
    /* The brightest value alone was fooled the other way: lit tunnels on the night city reach 0.30 and turned the
     * effects off for the rest of the race (user, 2026-12-15: "whenever I enter tunnels the effects turn off").
     * Now the average ambient from 8 s to 25 s of race pictures decides, and the choice is then kept for the race. */
    static double amb_sum;
    static unsigned amb_n;
    if (!g_in_race) amb_max = night = 0.0f, race_pics = 0, amb_sum = 0.0, amb_n = 0;
    else race_pics++;
    if (g_in_race && g_post_amb > 0.0f && g_post_amb < 0.9f) {
        float lit = (g_post_amb - 0.20f) / 0.09f;
        lit = lit < 0 ? 0 : lit > 1 ? 1 : lit;
        g_sunlit += (lit - g_sunlit) * 0.06f;
    } else if (!g_in_race) g_sunlit = 1.0f;
    if (g_in_race && g_post_amb > amb_max) amb_max = g_post_amb;
    if (g_in_race && race_pics >= 480u && race_pics < 1500u && g_post_amb > 0.0f && g_post_amb < 0.9f)
        amb_sum += g_post_amb, amb_n++;
    if (night_needed() && amb_n > 0) {
        float mean = (float)(amb_sum / amb_n);
        float t = mean <= 0.22f ? 1.0f : mean >= 0.25f ? 0.0f : (0.25f - mean) / 0.03f;
        night += (t - night) * 0.008f;
        static int logged = -1;
        if (logged != (int)(t * 10) || (getenv("SR_NIGHTLOG") && (g_presented % 240u) == 0)) {
            logged = (int)(t * 10);
            rt_log("[neon] ambient %.3f (race mean %.3f of %u): night %.1f, eased %.2f", g_post_amb, mean, amb_n, t, night);
        }
    }
    float neon = g_in_race ? (float)g_settings.neon / 100.0f : 0.0f;
    if (neon > 0.0f && g_settings.neon_auto) neon *= night;
    float bloom = g_in_race ? (float)g_settings.bloom / 100.0f : 0.0f;  /* character select went almost white */
    /* Neon adds a glow of its own without flattening the lower half of the Bloom slider. */
    bloom += 0.36f * neon * (1.0f - bloom);
    /* The resolved scene is immutable until the composite. Generate its mips only once. */
    if (bloom > 0 || (g_in_race && (g_settings.remaster || g_bounce ||
        g_settings.wet || g_settings.far_blur || g_settings.rain || g_settings.sun_rays))) {
        p_glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_scene_tex);
        p_glGenerateMipmap(GL_TEXTURE_2D);
    }
    g_city_ready = bloom > 0.0f;
    if (bloom > 0.0f) {
        p_glUseProgram(g_pp_prog[PP_BRIGHT]);
        p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_BRIGHT], "u_lod"), log2f((float)w / (float)g_bl_w[0]) - 1.0f);
        p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_BRIGHT], "u_neon"), neon);
        pp_pass(PP_BRIGHT, g_scene_tex, g_bl_fbo[0], g_bl_w[0], g_bl_h[0], 0, 0);
        for (int l = 0; l < 4; l++) {
            GLuint* t = &g_bl_tex[2 * l];
            GLuint* fb = &g_bl_fbo[2 * l];
            if (l) pp_pass(PP_BLUR, g_bl_tex[2 * (l - 1)], fb[0], g_bl_w[l], g_bl_h[l], 0, 0);  /* each level from the one above */
            for (int k = 0; k < (l < 2 ? 2 : 1); k++) {  /* two rounds on the larger levels: wider glow */
                pp_pass(PP_BLUR, t[0], fb[1], g_bl_w[l], g_bl_h[l], 1.0f / (float)g_bl_w[l], 0);
                pp_pass(PP_BLUR, t[1], fb[0], g_bl_w[l], g_bl_h[l], 0, 1.0f / (float)g_bl_h[l]);
            }
        }
        if (neon > 0.0f) {  /* neon night: horizontal light streaks, the bright parts smeared sideways in growing steps */
            pp_pass(PP_BLUR, g_bl_tex[0], g_stk_fbo[0], g_bl_w[0], g_bl_h[0], 2.0f / (float)g_bl_w[0], 0);
            pp_pass(PP_BLUR, g_stk_tex[0], g_stk_fbo[1], g_bl_w[0], g_bl_h[0], 5.0f / (float)g_bl_w[0], 0);
            pp_pass(PP_BLUR, g_stk_tex[1], g_stk_fbo[0], g_bl_w[0], g_bl_h[0], 11.0f / (float)g_bl_w[0], 0);
        }
    }
    float aos = (float)g_settings.ao / 100.0f;
    if (aos > 0.0f && u3d) {
        ao_pass(u3d, w, h);
        if (getenv("SR_AO_VIEW")) aos = 2.0f;  /* testing: the shading alone, in grey */
    }
    else aos = 0.0f;
    if (u3d && g_in_race && getenv("SR_NIGHTLOG")) {  /* testing: what each stage's own fog and light colours are */
        static unsigned n;
        if (n++ % 240 == 0)
            rt_log("[stage] fog %06X (mode %u), ambient0 %08X ambient1 %08X material0 %08X, chan %08X", u3d->bp[0xF2] & 0xFFFFFFu,
                   (u3d->bp[0xF1] >> 21) & 7u, u3d->xfr[0x0A], u3d->xfr[0x0B], u3d->xfr[0x0C], u3d->xfr[0x0E]);
    }
    /* remaster look: soft far background and distance haze (races; they need the depth) */
    float rem = g_in_race ? (float)g_settings.remaster / 100.0f : 0.0f, haze = 0.0f, dofs = 0.0f, skymip = 0.0f;
    float dz[4] = {0, 1, 1, 0};
    int lc_ok = 0;  /* the blurred picture exists for local contrast (remaster light, races) */
    if (g_in_race && u3d && (g_photo_draw || g_settings.pc_scatter || g_settings.pc_clarity || g_settings.haze > 0 || g_settings.far_blur > 0 || g_settings.rain > 0 || g_settings.remaster > 0 ||
                             neon > 0.0f)) {
        float P4 = f32(u3d->xfr[0x24]), P5 = f32(u3d->xfr[0x25]), zs = f32(u3d->xfr[0x1C]), zo = f32(u3d->xfr[0x1F]);
        if (zs != 0.0f) {
            dz[0] = zo / 16777215.0f, dz[1] = 16777215.0f / zs, dz[2] = P5, dz[3] = P4;
            haze = (float)g_settings.haze / 100.0f, dofs = g_photo_draw ? g_photo.blur : (float)g_settings.far_blur / 100.0f;
            if (getenv("SR_HAZE_VIEW") && haze > 0.0f) haze = 2.0f;
            if (dofs > 0.0f || neon > 0.0f || g_settings.rain > 0 || g_settings.remaster > 0) {  /* 1/4 size, blurred twice */
                lc_ok = 1;
                for (int k = 0; k < 2; k++) {
                    pp_pass(PP_BLUR, k ? g_dof_tex[0] : g_scene_tex, g_dof_fbo[1], g_bl_w[0], g_bl_h[0], 1.0f / (float)g_bl_w[0], 0);
                    pp_pass(PP_BLUR, g_dof_tex[1], g_dof_fbo[0], g_bl_w[0], g_bl_h[0], 0, 1.0f / (float)g_bl_h[0]);
                }
            }
            if (haze > 0.0f) {
                p_glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, g_efb_depth);
                p_glActiveTexture(GL_TEXTURE0);
                pp_pass(PP_SKYAVG, g_scene_tex, g_sky_fbo, g_ao_w, g_ao_h, 0, 0);
                glBindTexture(GL_TEXTURE_2D, g_sky_tex);
                p_glGenerateMipmap(GL_TEXTURE_2D);
                skymip = floorf(log2f((float)(g_ao_w > g_ao_h ? g_ao_w : g_ao_h)));
            }
        }
    }
    float wet = 0.0f;
    if (g_settings.wet > 0 && g_in_race && u3d && (!g_settings.neon_auto || night > 0.02f)) {
        float P0 = f32(u3d->xfr[0x20]), P1 = f32(u3d->xfr[0x21]), P2 = f32(u3d->xfr[0x22]), P3 = f32(u3d->xfr[0x23]);
        post_projection(u3d, &P0, &P1, &P2, &P3);
        float P4 = f32(u3d->xfr[0x24]), P5 = f32(u3d->xfr[0x25]), zs = f32(u3d->xfr[0x1C]), zo = f32(u3d->xfr[0x1F]);
        float xs = f32(u3d->xfr[0x1A]), ys = f32(u3d->xfr[0x1B]);
        if (zs != 0.0f && P0 != 0.0f && P2 != 0.0f) {
            float up[3] = {0.0f, 1.0f, 0.0f};  /* eye space (vpos undoes the viewport flips) */
            if (g_post_has_sun && g_post_sun[1] > 0.8f) up[0] = g_post_sun[0], up[1] = g_post_sun[1], up[2] = g_post_sun[2];
            GLuint pr = g_pp_prog[PP_SSR];
            p_glUseProgram(pr);
            p_glUniform4f(p_glGetUniformLocation(pr, "u_pj"), P0, P1, P2, P3);
            p_glUniform4f(p_glGetUniformLocation(pr, "u_dz"), zo / 16777215.0f, 16777215.0f / zs, P5, P4);
            p_glUniform2f(p_glGetUniformLocation(pr, "u_size"), (float)w, (float)h);
            p_glUniform4f(p_glGetUniformLocation(pr, "u_up"), up[0], up[1], up[2], 0.0f);
            p_glUniform2f(p_glGetUniformLocation(pr, "u_fl"), xs < 0 ? -1.0f : 1.0f, ys < 0 ? -1.0f : 1.0f);
            p_glUniform2f(p_glGetUniformLocation(pr, "u_jitter"), 0.5f*g_jit[0], 0.5f*g_jit[1]);
            p_glUniform1f(p_glGetUniformLocation(pr, "u_dbg"), getenv("SR_WET_VIEW") && atoi(getenv("SR_WET_VIEW")) == 2 ? 1.0f : 0.0f);
            static int logged;
            if (!logged++) rt_log("[wet] up %.2f %.2f %.2f (sun %d), flips %g %g", up[0], up[1], up[2], g_post_has_sun, xs, ys);
            p_glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, g_scene_tex);
            p_glActiveTexture(GL_TEXTURE0);
            /* The AO blur has finished using its scratch attachment. */
            pp_pass_prog(pr, g_efb_depth, g_ao_fbo[1], g_ao_w, g_ao_h);
            static int last_track, last_wet, last_mode, last_rough;
            int temporal = g_taa_on && g_hist_valid && !g_photo_draw;
            int reuse = temporal && g_ssr_next && g_ssr_next == g_presented &&
                        last_rough == g_settings.pc_rough && last_track == g_picture.track && last_wet == g_settings.wet && last_mode == g_settings.taa;
            GLuint filter = g_pp_prog[PP_WET_FILTER];
            p_glUseProgram(filter);
            p_glUniform1f(p_glGetUniformLocation(filter,"u_rough"),g_settings.pc_rough*0.01f);
            p_glUniform1f(p_glGetUniformLocation(filter,"u_reuse"),reuse ? 1.0f : 0.0f);
            p_glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D,g_ssr_tex[g_ssr_cur]);
            p_glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D,g_mv_tex);
            g_ssr_cur ^= 1;
            pp_pass(PP_WET_FILTER, g_ao_tex[1], g_ssr_fbo[g_ssr_cur], g_ao_w, g_ao_h, 0, 0);
            g_ssr_next = temporal ? g_presented + 1 : 0;
            last_track = g_picture.track;
            last_wet = g_settings.wet;
            last_rough = g_settings.pc_rough;
            last_mode = g_settings.taa;
            wet = (float)g_settings.wet / 100.0f * (g_settings.neon_auto ? night : 1.0f);
            if (getenv("SR_WET_VIEW")) wet = 2.0f;
        }
    }
    float gi = 0.0f;
    if (g_bounce > 0 && g_in_race && u3d) {
        float P0 = f32(u3d->xfr[0x20]), P1 = f32(u3d->xfr[0x21]), P2 = f32(u3d->xfr[0x22]), P3 = f32(u3d->xfr[0x23]);
        post_projection(u3d, &P0, &P1, &P2, &P3);
        float P4 = f32(u3d->xfr[0x24]), P5 = f32(u3d->xfr[0x25]), zs = f32(u3d->xfr[0x1C]), zo = f32(u3d->xfr[0x1F]);
        float xs = f32(u3d->xfr[0x1A]), ys = f32(u3d->xfr[0x1B]);
        if (zs != 0.0f && P0 != 0.0f && P2 != 0.0f) {
            static float rad = -1.0f;
            if (rad < 0.0f) rad = getenv("SR_GI_RADIUS") ? (float)atof(getenv("SR_GI_RADIUS")) : 40.0f;
            GLuint pr = g_pp_prog[PP_SSGI];
            p_glUseProgram(pr);
            p_glUniform4f(p_glGetUniformLocation(pr, "u_pj"), P0, P1, P2, P3);
            p_glUniform4f(p_glGetUniformLocation(pr, "u_dz"), zo / 16777215.0f, 16777215.0f / zs, P5, P4);
            p_glUniform2f(p_glGetUniformLocation(pr, "u_size"), (float)w, (float)h);
            p_glUniform2f(p_glGetUniformLocation(pr, "u_fl"), xs < 0 ? -1.0f : 1.0f, ys < 0 ? -1.0f : 1.0f);
            p_glUniform1f(p_glGetUniformLocation(pr, "u_rad"), rad);
            p_glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, g_scene_tex);
            p_glActiveTexture(GL_TEXTURE0);
            pp_pass_prog(pr, g_efb_depth, g_gi_fbo[0], g_gi_w, g_gi_h);
            p_glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, g_efb_depth);
            p_glActiveTexture(GL_TEXTURE0);
            pr = g_pp_prog[PP_CBLUR];
            {  /* one separable pass at one-third resolution */
                p_glUseProgram(pr);
                p_glUniform2f(p_glGetUniformLocation(pr, "u_dir"), 1.0f / (float)g_gi_w, 0.0f);
                pp_pass_prog(pr, g_gi_tex[0], g_gi_fbo[1], g_gi_w, g_gi_h);
                p_glUseProgram(pr);
                p_glUniform2f(p_glGetUniformLocation(pr, "u_dir"), 0.0f, 1.0f / (float)g_gi_h);
                pp_pass_prog(pr, g_gi_tex[1], g_gi_fbo[0], g_gi_w, g_gi_h);
            }
            gi = (float)g_bounce / 100.0f;
            if (getenv("SR_GI_VIEW")) gi = 2.0f;
        }
    }
    float aexp = 0.0f;
    if (rem > 0 && g_settings.auto_exposure > 0) {
        GLuint pr = g_pp_prog[PP_EXPO];
        p_glUseProgram(pr);
        p_glUniform1f(p_glGetUniformLocation(pr, "u_mip"), floorf(log2f((float)(w > h ? w : h))) - 3.0f);
        p_glUniform1f(p_glGetUniformLocation(pr, "u_k"), 0.04f);
        p_glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, g_exp_tex[g_exp_cur]);
        p_glActiveTexture(GL_TEXTURE0);
        g_exp_cur ^= 1;
        pp_pass_prog(pr, g_scene_tex, g_exp_fbo[g_exp_cur], 1, 1);
        aexp = (float)g_settings.auto_exposure / 100.0f;
    }
    float rays = g_settings.sun_rays > 0 && g_in_race ? rays_pass(u3d, w, h) : 0.0f;
    float shs = g_settings.sun_shadows > 0 && g_in_race ? shadow_pass(u3d, w, h) : 0.0f;
    if (shs < 1.5f) shs *= g_sunlit;
    p_glUseProgram(g_pp_prog[PP_COMP]);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_ray"), rays);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_scatter"),
                  g_in_race && u3d && (bloom>0 || rays>0) ? g_settings.pc_scatter*0.01f : 0);
    sky_bind(g_pp_prog[PP_COMP],u3d);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_clarity"),
                  g_in_race && u3d && !g_photo_draw ? 0.01f * g_settings.pc_clarity : 0);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_focus"), g_photo_draw ? g_photo.focus : 0);
    p_glUniform4f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_rm"), rem, haze, dofs, skymip);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_wet"), wet);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_gis"), gi);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_aexp"), aexp);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_lc"), lc_ok ? 1.0f : 0.0f);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_neon"), neon);
    float sky_detail = 0.0f;
    float shadow_detail = 0.0f;
    if (g_in_race && rem > 0 && aos <= 1.0f && shs <= 1.0f && wet <= 1.0f) {
        switch (g_picture.track) {
        case 2: case 14: sky_detail = 0.78f; break;  /* Splash Canyon, Sky Road */
        case 4: case 12: shadow_detail = 1.0f; break;  /* Green Cave, White Cave */
        case 3: case 5: shadow_detail = 0.82f; break;   /* Egg Factory, Sand Ruins */
        }
    }
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_skyDetail"), sky_detail * rem);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_shadowDetail"), shadow_detail * fminf(1.0f, rem * 2.0f));
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_lens"), g_in_race ? (float)g_settings.lens / 100.0f : 0.0f);
    /* rain's open-sky test also asks for a dark sky on night tracks: some lit tunnel ceilings write no depth */
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_rainDark"), g_settings.neon_auto ? 1.0f : 0.0f);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_rain"),
                  g_in_race && dz[1] != 1.0f ? (float)g_settings.rain / 100.0f * (g_settings.neon_auto ? night : 1.0f) : 0.0f);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_time"), g_post_time);
    p_glUniform4f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_dz"), dz[0], dz[1], dz[2], dz[3]);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_shs"), shs);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_aos"), aos);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_chrs"), chr ? (g_chr_view ? 2.0f : 1.0f) : 0.0f);
    if (chr) {
        p_glUniform1i(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_chr"), chr_unit);
        p_glActiveTexture(GL_TEXTURE0 + chr_unit);
        glBindTexture(GL_TEXTURE_2D, g_chr_tex);
    }
    float effects = g_in_race ? g_settings.pc_effects * 0.01f : 0;
    p_glUniform2f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_fx"), effects, effects * g_post_sb);
    p_glUniform2f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_shock"), g_in_race ? g_post_shock : -1.0f, (float)w / (float)(h > 0 ? h : 1));
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_sb"), g_post_sb * (float)g_settings.speed_blur / 100.0f);
    p_glUniform1f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_bloom"), bloom * 0.72f);  /* 100% = the first build's 45% (above was too much) */
    p_glUniform4f(p_glGetUniformLocation(g_pp_prog[PP_COMP], "u_grade"), exp2f(
                  (g_settings.grade_bright + (g_in_race ? g_settings.track_light[g_picture.track] : 0)) / 100.0f +
                  (g_photo_draw ? g_photo.exposure : 0.0f)),
                  (float)g_settings.grade_contrast / 100.0f, (float)g_settings.grade_sat / 100.0f,
                  (float)g_settings.grade_warm / 50.0f * 0.16f);
    p_glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_bl_tex[0]);
    p_glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, g_bl_tex[2]);
    p_glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, g_ao_tex[0]);
    p_glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, g_ray_tex[1]);
    p_glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, g_sh_tex[0]);
    p_glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, g_efb_depth);
    p_glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, g_dof_tex[0]);
    p_glActiveTexture(GL_TEXTURE8);
    glBindTexture(GL_TEXTURE_2D, g_sky_tex);
    p_glActiveTexture(GL_TEXTURE9);
    glBindTexture(GL_TEXTURE_2D, g_ssr_tex[g_ssr_cur]);
    p_glActiveTexture(GL_TEXTURE10);
    glBindTexture(GL_TEXTURE_2D, g_gi_tex[0]);
    p_glActiveTexture(GL_TEXTURE11);
    glBindTexture(GL_TEXTURE_2D, chr && chr_unit == 11 ? g_chr_tex : g_stk_tex[0]);
    p_glActiveTexture(GL_TEXTURE12);
    glBindTexture(GL_TEXTURE_2D, g_exp_tex[g_exp_cur]);
    p_glActiveTexture(GL_TEXTURE13);
    glBindTexture(GL_TEXTURE_2D, g_bl_tex[4]);
    p_glActiveTexture(GL_TEXTURE14);
    glBindTexture(GL_TEXTURE_2D, g_bl_tex[6]);
    p_glActiveTexture(GL_TEXTURE0);
    int upscale = g_taa_on && g_output_sc != g_sc;
    glBindTexture(GL_TEXTURE_2D, upscale && !getenv("SR_MV_VIEW") ? g_hist_tex[g_hist_cur] : g_scene_tex);
    if (upscale) {
        g_hud_sc = g_output_sc;
        p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_fbo);
        p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_output_fbo);
        p_glBlitFramebuffer(0, 0, w, h, 0, 0, g_hist_w, g_hist_h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        w = g_hist_w;
        h = g_hist_h;
    }
    p_glBindFramebuffer(GL_FRAMEBUFFER, DRAW_FBO);
    glViewport(0, 0, w, h);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    /* back to the game's state (the caller applies the draw state) */
    p_glUseProgram(g_prog);
    p_glBindVertexArray(g_vao);
}

/* ---- FSR 1 on the presented picture (PC only; setting sharpness, fsr1_gl.h) ----
 * With sharpness above 0 the picture goes to the window in up to three steps instead of one linear blit: the
 * shown part of the EFB is copied upright into a texture; EASU scales it to the window's picture size when that
 * is bigger (a smaller window: a linear blit); RCAS sharpens it into the window. The HUD is part of the EFB, so
 * it is scaled and sharpened too. Returns 0 when off (the caller blits as before). */
static GLuint g_fsr_prog[2], g_fsr_vao, g_fsr_tex[3], g_fsr_fbo[3];
static int g_fsr_w[3], g_fsr_h[3];
static GLint g_fsr_loc[2][3];

static void fsr_target(int t, int w, int h) {
    if (w == g_fsr_w[t] && h == g_fsr_h[t]) return;
    g_fsr_w[t] = w, g_fsr_h[t] = h;
    pp_target(g_fsr_tex[t], g_fsr_fbo[t], w, h, 0);
}

static void fsr_setup(void) {
    if (!g_fsr_vao) {
        static const char* const fs[2] = {k_fsr_easu, k_fsr_rcas};
        for (int i = 0; i < 2; i++) {
            g_fsr_prog[i] = p_glCreateProgram();
            p_glAttachShader(g_fsr_prog[i], compile(GL_VERTEX_SHADER, k_post_vert));
            p_glAttachShader(g_fsr_prog[i], compile(GL_FRAGMENT_SHADER, fs[i]));
            p_glLinkProgram(g_fsr_prog[i]);
            GLint ok;
            p_glGetProgramiv(g_fsr_prog[i], GL_LINK_STATUS, &ok);
            if (!ok) rt_fatal("FSR shader link error");
            p_glUseProgram(g_fsr_prog[i]);
            p_glUniform1i(p_glGetUniformLocation(g_fsr_prog[i], "u_tex"), 0);
            g_fsr_loc[i][0] = p_glGetUniformLocation(g_fsr_prog[i], i ? "u_off" : "u_con");
            g_fsr_loc[i][1] = p_glGetUniformLocation(g_fsr_prog[i], "u_max");
            g_fsr_loc[i][2] = p_glGetUniformLocation(g_fsr_prog[i], "u_sharp");
        }
        p_glGenVertexArrays(1, &g_fsr_vao);
        glGenTextures(3, g_fsr_tex);
        p_glGenFramebuffers(3, g_fsr_fbo);
        rt_log("[gl] FSR 1 (EASU + RCAS) on the presented picture");
    }
}

static int fsr_present(int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh) {
    if (g_settings.sharpness <= 0 || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return 0;
    fsr_setup();
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glColorMask(1, 1, 1, 1);
    /* 1: the shown part of the EFB (the bound read framebuffer, top row first), upright */
    fsr_target(0, sw, sh);
    /* Allocating the target binds it for reading too. Restore the source. */
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_hud_sc ? g_output_fbo : g_fbo);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fsr_fbo[0]);
    p_glBlitFramebuffer(sx, sy, sx + sw, sy + sh, 0, sh, sw, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    /* 2: at the window's picture size */
    fsr_target(1, dw, dh);
    p_glBindVertexArray(g_fsr_vao);
    p_glActiveTexture(GL_TEXTURE0);
    if (dw > sw || dh > sh) {
        float kx = (float)sw / (float)dw, ky = (float)sh / (float)dh;
        p_glUseProgram(g_fsr_prog[0]);
        p_glUniform4f(g_fsr_loc[0][0], kx, ky, 0.5f * kx - 0.5f, 0.5f * ky - 0.5f);
        p_glUniform2i(g_fsr_loc[0][1], sw - 1, sh - 1);
        pp_pass_prog(g_fsr_prog[0], g_fsr_tex[0], g_fsr_fbo[1], dw, dh);
    } else {
        p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_fsr_fbo[0]);
        p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fsr_fbo[1]);
        p_glBlitFramebuffer(0, 0, sw, sh, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
    /* 3: sharpened into the window's picture. 50% = AMD's strongest RCAS (each 25% less halves it). Above 50% a
     * second RCAS pass on the first one's result, up to 0.75 of AMD's strongest at 100% (one pass alone was hard to
     * see on large screens; a second RCAS pass sharpened most with the fewest halos in a comparison of methods) */
    int sp = g_settings.sharpness > 50 ? 50 : g_settings.sharpness;
    p_glUseProgram(g_fsr_prog[1]);
    p_glUniform2i(g_fsr_loc[1][1], dw - 1, dh - 1);
    p_glUniform2f(g_fsr_loc[1][2], exp2f(-(float)(50 - sp) / 25.0f), 0.0f);
    if (g_settings.sharpness > 50) {
        fsr_target(2, dw, dh);
        p_glUniform2i(g_fsr_loc[1][0], 0, 0);
        pp_pass_prog(g_fsr_prog[1], g_fsr_tex[1], g_fsr_fbo[2], dw, dh);
        p_glUseProgram(g_fsr_prog[1]);
        p_glUniform2f(g_fsr_loc[1][2], (float)(g_settings.sharpness - 50) / 50.0f * 0.75f, 1.0f);
        glBindTexture(GL_TEXTURE_2D, g_fsr_tex[2]);
    } else
        glBindTexture(GL_TEXTURE_2D, g_fsr_tex[1]);
    p_glUniform2i(g_fsr_loc[1][0], dx, dy);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_pres_fbo);
    glViewport(dx, dy, dw, dh);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    p_glUseProgram(g_prog);
    p_glBindVertexArray(g_vao);
    return 1;
}

/* ---- in-between pictures (setting pc_fps; PC only) ----
 * The game draws 60 pictures a second (its physics run at a fixed 60 steps). For other picture rates the
 * render thread keeps the last two game pictures A and B and draws B again with its matrices blended
 * from A's: at time t after B arrived, the picture shows A + (B - A) * t / (1/60 s), so it is one game
 * picture behind. Draws are paired by a key (primitive, index count, textures, the position matrices
 * its vertices use); the k-th draw with a key in B pairs with the k-th in A. Only the matrices a paired
 * draw uses are blended (position rows 0x000-0x0FF and their normal matrices), and the projection;
 * texture matrices (scrolling textures would sweep back) and lights stay B's. A matrix that turned
 * more than a little between A and B (a camera cut, a respawn) stays B's.
 * Vertices: a mesh the game skins on the CPU (a character's quills) has new positions every game picture and
 * one plain matrix, so blending matrices alone left it at B's pose while the rigid parts next to it (the face)
 * were drawn between A and B: a gap opened between them during fast motion at more than 60 pictures a second
 * (2026-12-09). A paired draw's vertices that moved a little between A and B are blended the same way. */
typedef struct IpDraw { uint64_t key, pmask; uint32_t uni, xt, order, first, count; } IpDraw;
static uint32_t* g_ip_vpairs;           /* (B vertex, A vertex) of paired draws whose positions moved */
static uint32_t g_ip_nvpairs, g_ip_cap_vpairs, g_ip_vlo, g_ip_vhi;
static uint8_t* g_ip_vmark;
static size_t g_ip_cap_vmark;
static const GxFrame* g_ip_vframe;      /* the B those pairs belong to */
static GxVertex* g_ip_vscratch;
static size_t g_ip_cap_vscratch;
static int g_ip_vdirty;                 /* the vertex buffer holds blended positions */
typedef struct IpInfo { IpDraw* d; uint32_t n, cap; } IpInfo;
static IpInfo g_ip_info[NFRAMES];             /* per g_frames entry */
static uint32_t* g_ip_pairs;            /* (B pool word, A pool word) */
static uint32_t g_ip_npairs, g_ip_cap_pairs;
static uint32_t* g_ip_upairs;           /* (B state, A state) for the projection */
static uint32_t g_ip_nupairs, g_ip_cap_upairs;
static uint8_t* g_ip_mark;              /* B pool words / states already paired */
static size_t g_ip_cap_mark;
static uint32_t* g_ip_chunks;           /* B's XF memory chunk pool, blended */
static size_t g_ip_cap_chunks;
static const GxFrame* g_ip_a;           /* while drawing an in-between picture: A, and the blend factor */
static float g_ip_t;
static int g_ip_on;
static uint32_t g_ip_matched, g_ip_draws;  /* last pairing: draws paired / B's draws (log) */

static uint64_t ip_hash(uint64_t h, uint64_t v) { return (h ^ v) * 0x100000001B3ull; }

static void ip_frame_info(const GxFrame* f, IpInfo* in) {
    in->n = 0;
    uint32_t uni = 0, xt = 0;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { uni = c->a, xt = c->b; continue; }
        if (c->type != GXC_DRAW) continue;
        uint64_t pm = 0;
        for (uint32_t k = c->a; k < c->a + c->b && k < f->nidx; k++) {
            uint32_t vi = f->idx[k];
            if (vi >= f->nverts) continue;
            int m = (int)f->verts[vi].pos[3];
            if (m >= 0 && m < 64) pm |= 1ull << m;
        }
        uint64_t h = 0xCBF29CE484222325ull;
        h = ip_hash(h, c->prim);
        h = ip_hash(h, c->b);
        for (int t = 0; t < 8; t++) h = ip_hash(h, (uint32_t)c->tex[t]);
        h = ip_hash(h, pm);
        if (in->n == in->cap) in->d = realloc(in->d, (in->cap = in->cap ? in->cap * 2 : 1024) * sizeof *in->d);
        in->d[in->n] = (IpDraw){h, pm, uni, xt, in->n, c->a, c->b};
        in->n++;
    }
}

static int ip_cmp(const void* a, const void* b) {
    const IpDraw *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}

static float ip_f(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }

/* one matrix (n words from XF memory word w0) of a paired draw: its pool words, unless it jumped */
static void ip_pair_words(const GxFrame* a, const GxFrame* b, uint32_t xa, uint32_t xb, uint32_t w0, int n, int rot_check) {
    uint32_t sa[12], sb[12];
    if (xa >= a->nxtabs || xb >= b->nxtabs) return;
    for (int k = 0; k < n; k++) {
        uint32_t w = w0 + (uint32_t)k, ch = w / GX_XFM_CHUNK, o = w % GX_XFM_CHUNK;
        if (ch >= GX_XFM_CHUNKS) return;
        uint32_t pa = a->xtabs[xa].xtab[ch], pb = b->xtabs[xb].xtab[ch];
        if (pa >= a->nxchunks || pb >= b->nxchunks) return;
        sa[k] = pa * GX_XFM_CHUNK + o, sb[k] = pb * GX_XFM_CHUNK + o;
        float fa = ip_f(a->xchunks[sa[k]]), fb = ip_f(b->xchunks[sb[k]]);
        if (!isfinite(fa) || !isfinite(fb)) return;
        /* the 3x3 part of a position matrix (not the translation column 3/7/11) */
        /* 1.5: only a change no motion makes (was 0.35: a fast-running leg's joints turned past that between two
         * game pictures and stayed at B's pose while the skinned shoe between them was blended, so the shoe tore
         * into pieces in the in-between pictures; user video, 2026-12-10). Blended matrices and blended skinned
         * vertices stay consistent with each other. */
        if (rot_check && (k & 3) != 3 && fabsf(fa - fb) > 1.5f * fmaxf(1.0f, fmaxf(fabsf(fa), fabsf(fb)))) return;
    }
    for (int k = 0; k < n; k++) {
        if (g_ip_mark[sb[k]]) continue;
        g_ip_mark[sb[k]] = 1;
        if (g_ip_npairs + 2 > g_ip_cap_pairs)
            g_ip_pairs = realloc(g_ip_pairs, (size_t)(g_ip_cap_pairs = g_ip_cap_pairs ? g_ip_cap_pairs * 2 : 65536) * 4);
        g_ip_pairs[g_ip_npairs++] = sb[k];
        g_ip_pairs[g_ip_npairs++] = sa[k];
    }
}

/* pair B's draws with A's (once per new game picture) */
static void ip_match(const GxFrame* a, const IpInfo* ia, const GxFrame* b, const IpInfo* ib) {
    g_ip_npairs = g_ip_nupairs = 0;
    g_ip_matched = 0, g_ip_draws = ib->n;
    size_t need = (size_t)b->nxchunks * GX_XFM_CHUNK + b->nunis + 1;
    if (need > g_ip_cap_mark) g_ip_mark = realloc(g_ip_mark, g_ip_cap_mark = need * 2);
    memset(g_ip_mark, 0, need);
    uint8_t* umark = g_ip_mark + (size_t)b->nxchunks * GX_XFM_CHUNK;
    g_ip_nvpairs = 0, g_ip_vlo = UINT32_MAX, g_ip_vhi = 0, g_ip_vframe = b;
    if ((size_t)b->nverts + 1 > g_ip_cap_vmark) g_ip_vmark = realloc(g_ip_vmark, g_ip_cap_vmark = ((size_t)b->nverts + 1) * 2);
    memset(g_ip_vmark, 0, (size_t)b->nverts + 1);
    /* sorted copies (key, then order) */
    static IpDraw *sa, *sb;
    static uint32_t cap_a, cap_b;
    if (ia->n > cap_a) sa = realloc(sa, (cap_a = ia->n) * sizeof *sa);
    if (ib->n > cap_b) sb = realloc(sb, (cap_b = ib->n) * sizeof *sb);
    if (ia->n) memcpy(sa, ia->d, ia->n * sizeof *sa);
    if (ib->n) memcpy(sb, ib->d, ib->n * sizeof *sb);
    qsort(sa, ia->n, sizeof *sa, ip_cmp);
    qsort(sb, ib->n, sizeof *sb, ip_cmp);
    uint32_t i = 0, j = 0;
    while (i < ia->n && j < ib->n) {
        if (sa[i].key < sb[j].key) { i++; continue; }
        if (sa[i].key > sb[j].key) { j++; continue; }
        const IpDraw *da = &sa[i++], *db = &sb[j++];
        g_ip_matched++;
        if (da->count == db->count && da->count >= 3 && (uint64_t)da->first + da->count <= a->nidx &&
            (uint64_t)db->first + db->count <= b->nidx) {
            /* moved vertices of this draw; none when anything in it jumped (not the same mesh after all) */
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, far2 = 0;
            int moved = 0, bad = 0;
            for (uint32_t k = 0; k < db->count && !bad; k++) {
                uint32_t va = a->idx[da->first + k], vb = b->idx[db->first + k];
                if (va >= a->nverts || vb >= b->nverts) { bad = 1; break; }
                const float *pa = a->verts[va].pos, *pb = b->verts[vb].pos;
                if (pa[3] != pb[3] || !isfinite(pa[0] + pa[1] + pa[2] + pb[0] + pb[1] + pb[2])) { bad = 1; break; }
                float d2 = 0;
                for (int q = 0; q < 3; q++) {
                    float d = pb[q] - pa[q];
                    d2 += d * d;
                    if (pb[q] < lo[q]) lo[q] = pb[q];
                    if (pb[q] > hi[q]) hi[q] = pb[q];
                }
                if (d2 > far2) far2 = d2;
                if (d2 > 0) moved = 1;
            }
            float diag2 = (hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]);
            /* No limit on how far a mesh may move: small pieces (a shoe's buckle, a quill tip) move several
             * times their own size in one game picture of a fast run, and any piece left out stays at B's pose
             * while its neighbours are blended, which tore the shoes apart (user video and 180 fps captures,
             * 2026-12-10). Straight-line blending of every piece keeps shared edges together. */
            (void)far2; (void)diag2;
            /* Only models in the 3D scene. Flat pictures (orthographic draws: menus, the HUD) are laid out anew each
             * game picture and their pieces only look alike to the pairing: blending them made menu parts jump and
             * stretch for single in-between pictures (user video, Player Entry at 180 pictures a second, 2026-12-10). */
            if (db->uni >= b->nunis || da->uni >= a->nunis || b->unis[db->uni].xfr[0x26] != 0 || a->unis[da->uni].xfr[0x26] != 0) bad = 1;
            if (!bad && moved)
                for (uint32_t k = 0; k < db->count; k++) {
                    uint32_t va = a->idx[da->first + k], vb = b->idx[db->first + k];
                    if (g_ip_vmark[vb]) continue;
                    g_ip_vmark[vb] = 1;
                    if (g_ip_nvpairs + 2 > g_ip_cap_vpairs)
                        g_ip_vpairs = realloc(g_ip_vpairs, (size_t)(g_ip_cap_vpairs = g_ip_cap_vpairs ? g_ip_cap_vpairs * 2 : 16384) * 4);
                    g_ip_vpairs[g_ip_nvpairs++] = vb;
                    g_ip_vpairs[g_ip_nvpairs++] = va;
                    if (vb < g_ip_vlo) g_ip_vlo = vb;
                    if (vb > g_ip_vhi) g_ip_vhi = vb;
                }
        }
        for (uint64_t pm = db->pmask; pm; pm &= pm - 1) {
            int m = __builtin_ctzll(pm);
            ip_pair_words(a, b, da->xt, db->xt, (uint32_t)m * 4, 12, 1);
            ip_pair_words(a, b, da->xt, db->xt, 0x400u + (uint32_t)(m & 31) * 3, 9, 0);
        }
        if (db->uni < b->nunis && da->uni < a->nunis && !umark[db->uni]) {
            umark[db->uni] = 1;
            const uint32_t *ra = a->unis[da->uni].xfr, *rb = b->unis[db->uni].xfr;
            if (ra[0x26] == rb[0x26]) {
                if (g_ip_nupairs + 2 > g_ip_cap_upairs)
                    g_ip_upairs = realloc(g_ip_upairs, (size_t)(g_ip_cap_upairs = g_ip_cap_upairs ? g_ip_cap_upairs * 2 : 4096) * 4);
                g_ip_upairs[g_ip_nupairs++] = db->uni;
                g_ip_upairs[g_ip_nupairs++] = da->uni;
            }
        }
    }
}

static uint32_t ip_lerp(uint32_t a, uint32_t b, float t) {
    float fa = ip_f(a), fb = ip_f(b), r = fa + (fb - fa) * t;
    uint32_t w;
    memcpy(&w, &r, 4);
    return w;
}

/* B's chunk pool with the paired words blended (execute uploads this instead) */
static const uint32_t* ip_chunks(const GxFrame* b) {
    size_t n = (size_t)b->nxchunks * GX_XFM_CHUNK;
    if (n > g_ip_cap_chunks) g_ip_chunks = realloc(g_ip_chunks, (g_ip_cap_chunks = n) * 4);
    if (n) memcpy(g_ip_chunks, b->xchunks, n * 4);
    for (uint32_t k = 0; k < g_ip_npairs; k += 2)
        g_ip_chunks[g_ip_pairs[k]] = ip_lerp(g_ip_a->xchunks[g_ip_pairs[k + 1]], b->xchunks[g_ip_pairs[k]], g_ip_t);
    return g_ip_chunks;
}

/* the paired states' projection (XF 0x1020-0x1025), blended in the staged copy */
static void ip_states(uint8_t* staging, size_t stride) {
    for (uint32_t k = 0; k < g_ip_nupairs; k += 2) {
        GxUniforms* u = (GxUniforms*)(staging + stride * g_ip_upairs[k]);
        const uint32_t* ra = g_ip_a->unis[g_ip_upairs[k + 1]].xfr;
        for (int r = 0x20; r < 0x26; r++) {
            if (!isfinite(ip_f(ra[r])) || !isfinite(ip_f(u->xfr[r]))) continue;
            u->xfr[r] = ip_lerp(ra[r], u->xfr[r], g_ip_t);
        }
    }
}

static GxFrame* g_up_frame;  /* whose vertices and indices the buffers hold (in-between pictures reuse them) */
static GxFrame *g_ip_fa, *g_ip_fb;  /* the pictures held: A (older) and B */
/* ---- TAA: setup, per-picture data, the post-processing step (see the TAA block above) ---- */
static GLuint link2(const char* vs, const char* fs, int a1) {
    GLuint p = p_glCreateProgram();
    p_glAttachShader(p, compile(GL_VERTEX_SHADER, vs));
    p_glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs));
    p_glBindAttribLocation(p, 0, "a_pos");
    if (a1) p_glBindAttribLocation(p, 10, "a_ppos");
    p_glLinkProgram(p);
    GLint ok;
    p_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        p_glGetProgramInfoLog(p, sizeof log, NULL, log);
        rt_fatal("TAA shader link error:\n%s", log);
    }
    return p;
}

static void taa_setup(void) {
    if (g_mv_prog) return;
    g_mv_prog = link2(k_mv_vert, k_mv_frag, 1);
    g_rm_prog = link2(k_mv_vert, k_rm_frag, 1);
    p_glUseProgram(g_rm_prog);
    p_glUniformBlockBinding(g_rm_prog, p_glGetUniformBlockIndex(g_rm_prog, "GX"), 0);
    p_glUniformBlockBinding(g_rm_prog, p_glGetUniformBlockIndex(g_rm_prog, "GXT"), 1);
    p_glUniform1i(p_glGetUniformLocation(g_rm_prog, "u_xfm"), XFM_UNIT);
    p_glUniform1i(p_glGetUniformLocation(g_rm_prog, "u_xfmp"), XFM_UNIT + 1);
    glGenTextures(1, &g_rm_tex);
    p_glUseProgram(g_mv_prog);
    p_glUniformBlockBinding(g_mv_prog, p_glGetUniformBlockIndex(g_mv_prog, "GX"), 0);
    p_glUniformBlockBinding(g_mv_prog, p_glGetUniformBlockIndex(g_mv_prog, "GXT"), 1);
    p_glUniform1i(p_glGetUniformLocation(g_mv_prog, "u_xfm"), XFM_UNIT);
    p_glUniform1i(p_glGetUniformLocation(g_mv_prog, "u_xfmp"), XFM_UNIT + 1);
    g_taa_prog = link2(k_post_vert, k_taa_frag, 0);
    p_glUseProgram(g_taa_prog);
    p_glUniform1i(p_glGetUniformLocation(g_taa_prog, "u_cur"), 0);
    p_glUniform1i(p_glGetUniformLocation(g_taa_prog, "u_hist"), 1);
    p_glUniform1i(p_glGetUniformLocation(g_taa_prog, "u_mv"), 2);
    p_glUseProgram(g_prog);
    /* previous positions: attribute 10 of the scene's vertex array, from its own buffer */
    p_glGenBuffers(1, &g_ppos_vbo);
    p_glBindVertexArray(g_vao);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_ppos_vbo);
    p_glBufferData(GL_ARRAY_BUFFER, 16, NULL, GL_STREAM_DRAW);
    p_glEnableVertexAttribArray(10);
    p_glVertexAttribPointer(10, 4, GL_FLOAT, GL_FALSE, 16, (void*)0);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    p_glGenBuffers(1, &g_xfmp_buf);
    glGenTextures(1, &g_xfmp_tex);
    p_glGenFramebuffers(1, &g_mv_fbo);
    glGenTextures(1, &g_mv_tex);
    glGenTextures(2, g_hist_tex);
    p_glGenFramebuffers(2, g_hist_fbo);
    rt_log("[gl] TAA: motion vectors from the paired pictures, jitter Halton 2,3");
}

static float halton(int i, int b) {
    float f = 1.0f, r = 0.0f;
    for (; i > 0; i /= b) f /= (float)b, r += f * (float)(i % b);
    return r;
}

/* before a frame's draws: is TAA on for this picture; if so the previous picture's matrix words and vertex
 * positions (paired draws blended to the previous picture's time; unpaired: as now) and this picture's jitter */
static void taa_begin(GxFrame* f, uint32_t npost) {
    static const GxFrame* last_b;
    static float last_t;
    float t_cur = g_ip_on ? g_ip_t : 1.0f;
    int paired = g_ip_fa && f == g_ip_fb;
    static int last_mode, last_samples;
    if (last_mode != g_settings.taa || last_samples != g_samples) g_hist_valid = 0;
    last_samples = g_samples;
    last_mode = g_settings.taa;
    int on = !g_photo_draw && g_settings.taa && f->in_race && npost == 1 && paired && last_b;
    float t_prev = last_b == f ? last_t : last_t - 1.0f;
    if (t_prev < -1.0f) t_prev = -1.0f;
    if (last_b && last_b != f && last_b != g_ip_fa) g_hist_valid = 0;
    last_b = paired ? f : NULL;
    last_t = t_cur;
    if (!on) {
        g_taa_on = 0;
        g_hist_valid = 0;
        g_jit[0] = g_jit[1] = 0.0f;
        p_glUniform2f(p_glGetUniformLocation(g_prog, "u_jit"), 0.0f, 0.0f);
        return;
    }
    taa_setup();
    g_taa_on = 1;
    /* previous matrix words: B's pool with each paired word at the previous picture's blend */
    size_t n = (size_t)f->nxchunks * GX_XFM_CHUNK;
    static uint32_t* pool;
    static size_t cap_pool;
    if (n > cap_pool) pool = realloc(pool, (cap_pool = n) * 4);
    if (n) memcpy(pool, f->xchunks, n * 4);
    for (uint32_t k = 0; k < g_ip_npairs; k += 2)
        pool[g_ip_pairs[k]] = ip_lerp(g_ip_fa->xchunks[g_ip_pairs[k + 1]], f->xchunks[g_ip_pairs[k]], t_prev);
    p_glBindBuffer(0x8C2A, g_xfmp_buf);
    p_glBufferData(0x8C2A, (GLsizeiptr)(n ? n : 1) * 4, n ? pool : NULL, GL_STREAM_DRAW);
    p_glActiveTexture(GL_TEXTURE0 + XFM_UNIT + 1);
    glBindTexture(0x8C2A, g_xfmp_tex);
    p_glTexBuffer(0x8C2A, 0x8236 /* GL_R32UI */, g_xfmp_buf);
    p_glActiveTexture(GL_TEXTURE0);
    /* previous vertex positions (CPU-skinned meshes move between pictures) */
    static float* pp;
    static size_t cap_pp;
    if ((size_t)f->nverts * 4 > cap_pp) pp = realloc(pp, (cap_pp = (size_t)f->nverts * 4 + 4) * sizeof(float));
    for (uint32_t v = 0; v < f->nverts; v++) memcpy(pp + (size_t)v * 4, f->verts[v].pos, 16);
    if (g_ip_vframe == f)
        for (uint32_t k = 0; k < g_ip_nvpairs; k += 2) {
            uint32_t vb = g_ip_vpairs[k], va = g_ip_vpairs[k + 1];
            const float *pa = g_ip_fa->verts[va].pos, *pb = f->verts[vb].pos;
            for (int q = 0; q < 3; q++) pp[(size_t)vb * 4 + q] = pa[q] + (pb[q] - pa[q]) * t_prev;
        }
    p_glBindBuffer(GL_ARRAY_BUFFER, g_ppos_vbo);
    p_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)(f->nverts ? f->nverts : 1) * 16), pp, GL_STREAM_DRAW);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    /* Halton (2,3), longer cycle at lower render resolutions, +-0.5 input pixel. */
    unsigned phases = 8u * (unsigned)(g_output_sc * g_output_sc) / (unsigned)(g_sc * g_sc);
    int i = (int)(g_presented % phases) + 1;
    int w = efb_w(g_efb_k);
    g_jit[0] = (halton(i, 2) - 0.5f) * 2.0f / (float)w;
    g_jit[1] = (halton(i, 3) - 0.5f) * 2.0f / (float)EFB_H;
    p_glUniform2f(p_glGetUniformLocation(g_prog, "u_jit"), g_jit[0], g_jit[1]);
}

#ifdef _WIN32
#include "pc_graphics.h"
/* Rebuild camera-space triangles from the same chunks and skinned positions
 * submitted to GL. Exclude HUD, particles and draws that do not write depth. */
static void ray_geometry(RrPicture* p) {
    static float* xyz;
    static size_t capacity;
    const GxFrame* f = g_post_frame;
    const uint32_t* pool = g_ip_on ? g_ip_chunks : f->xchunks;
    const GxXTab* xt = NULL;
    const GxUniforms* u = NULL;
    size_t count = 0;
    for (uint32_t i=0; i<=g_post_upto && i<f->ncmds; ++i) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) {
            u = &f->unis[c->a];
            xt = &f->xtabs[c->b];
            continue;
        }
        if (c->type != GXC_DRAW || c->prim != GXP_TRIANGLES || !u || u->xfr[0x26] ||
            !(u->bp[0x40] & 16) ||
            c->a > f->nidx || c->b > f->nidx - c->a) continue;
        if (count+c->b > capacity) {
            size_t n = (count+c->b)*2;
            float* next = realloc(xyz,n*3*sizeof(float));
            if (!next) return;
            xyz = next;
            capacity = n;
        }
        int last = -1;
        float m[12];
        for (uint32_t j=0; j+2<c->b; j+=3) {
            int valid = 1;
            for (unsigned k=0;k<3;k++) {
                uint32_t v = f->idx[c->a+j+k];
                if (v >= f->nverts) { valid = 0; break; }
                const float* a = g_ip_on && g_ip_vdirty && v >= g_ip_vlo && v <= g_ip_vhi ?
                    g_ip_vscratch[v-g_ip_vlo].pos : f->verts[v].pos;
                if (!(a[3] >= 0 && a[3] <= 63)) { valid = 0; break; }
                int matrix = (int)a[3]*4;
                if (matrix != last) {
                    for (unsigned q=0;q<12;q++) {
                        unsigned word = matrix+q;
                        uint32_t block = xt->xtab[word/GX_XFM_CHUNK];
                        if (block >= f->nxchunks) return;
                        m[q] = f32(pool[block*GX_XFM_CHUNK+word%GX_XFM_CHUNK]);
                    }
                    last = matrix;
                }
                for (int r=0;r<3;r++) {
                    float* row = m+4*r;
                    float val = row[0]*a[0]+row[1]*a[1]+row[2]*a[2]+row[3];
                    if (!(fabsf(val)<100000.0f)) valid = 0;
                    xyz[(count+k)*3+r] = val;
                }
            }
            if (valid) count += 3;
        }
    }
    static unsigned dbg;
    if (getenv("SR_TAALOG") && dbg++%300 == 0) rt_log("[vk] collected %zu vertices of %u indices",count,f->nidx);
    p->triangles = xyz;
    p->count = (uint32_t)(count/3);
}
/* 0 pending, -1 fallback, 1 Vulkan, 3 Vulkan with ray queries. */
static SDL_atomic_t g_vk_status;
int render_pc_graphics_status(void) { return SDL_AtomicGet(&g_vk_status); }

/* Use one render-thread module for all optional Vulkan paths. Everything
 * else, including the fallback, stays available without a Vulkan loader. */
static int vk_picture(const GxUniforms* u, int w, int h, int ow, int oh, GLuint dest) {
    static RrGraphics run;
    static int attempted, last_mode;
    static GLuint io, copy, copy_mask;
    static uint64_t last_tick;
    if (!attempted) {
        attempted = 1;
        if (SDL_getenv("SR_NO_VK")) {
            SDL_AtomicSet(&g_vk_status, -1);
            rt_log("[vk] disabled by SR_NO_VK");
            return 0;
        }
        const char* base = SDL_getenv("LOCALAPPDATA");
        char path[1024];
        if (!base || SDL_snprintf(path,sizeof path,"%s/RidersRebuilt/Graphics/rr_graphics.dll",base) >= (int)sizeof path) return 0;
        void* module = SDL_LoadObject(path);
        if (module) run = (RrGraphics)SDL_LoadFunction(module, "rr_graphics");
        if (!run) rt_log("[vk] optional PC graphics module unavailable: %s", SDL_GetError());
    }
    if (!run || !u) {
        SDL_AtomicSet(&g_vk_status, -1);
        return 0;
    }
    if (!io) {
        p_glGenFramebuffers(1, &io);
        copy = link2(k_post_vert,
            "in vec2 v_uv; out vec4 o; uniform sampler2D u_src;\n"
            "void main() { o = texelFetch(u_src, ivec2(gl_FragCoord.xy), 0); }\n",0);
        copy_mask = link2(k_post_vert,
            "in vec2 v_uv; out vec4 o; uniform sampler2D u_src;\n"
            "void main() { o = vec4(0.0, 0.0, 0.0, texelFetch(u_src, ivec2(gl_FragCoord.xy), 0).r); }\n",0);
    }
    RrPicture p = {0};
    p.abi = RR_GRAPHICS_ABI;
    p.mode = g_settings.taa;
    p.w = w; p.h = h; p.ow = ow; p.oh = oh;
    p.log = rt_log;
    p.reset = !g_hist_valid || last_mode != (int)p.mode;
    p.jitter[0] = -g_jit[0] * w * 0.5f;
    p.jitter[1] = -g_jit[1] * h * 0.5f;
    uint64_t now = platform_now_ns();
    p.milliseconds = last_tick && now > last_tick && now - last_tick < 100000000 ?
                     (float)(now - last_tick) * 1e-6f : 16.667f;
    last_tick = now;
    for (int i = 0; i < 4; ++i) p.projection[i] = f32(u->xfr[0x20 + i]);
    p.depth[0] = f32(u->xfr[0x1F]) / 16777215.0f;
    p.depth[1] = 16777215.0f / f32(u->xfr[0x1C]);
    p.depth[2] = f32(u->xfr[0x25]);
    p.depth[3] = f32(u->xfr[0x24]);
    memcpy(p.sun, g_post_sun, sizeof p.sun);
    /* Older graphics modules ignore the fourth lane. Old hosts only send
     * nonnegative sun brightness. Use a negative value for air sampling. */
    if (g_post_has_sun && g_rt_shadow && g_settings.pc_volume)
        p.sun[3] = -0.01f*g_settings.pc_volume*g_post_sun[3];
    p.shadows = g_rt_shadow * 0.01f * g_sunlit;
    p.ao = g_rt_contact * 0.01f * (0.35f + 0.65f * g_sunlit);
    if (!g_post_has_sun) {
        p.sun[0] = 0.45f;
        p.sun[1] = 0.8f;
        p.sun[2] = -0.4f;
    }
    /* The racer mask travels in the alpha of the scene copy. The sun direction at four times its length says so:
     * the module only ever uses its direction, so an older module is not disturbed, and a newer module with an
     * older game (length 1) leaves the alpha alone. No ABI change. */
    int masked = g_chr_ready && (p.shadows > 0 || p.ao > 0);
    if (masked) {
        float l = sqrtf(p.sun[0] * p.sun[0] + p.sun[1] * p.sun[1] + p.sun[2] * p.sun[2]);
        if (l > 1e-4f) for (int i = 0; i < 3; i++) p.sun[i] *= 4.0f / l;
        else masked = 0;
    }
    /* gx.vert applies viewport signs and FOV after the XF projection. */
    post_projection(u, &p.projection[0], &p.projection[1], &p.projection[2], &p.projection[3]);
    float sx = copysignf(1.0f, f32(u->xfr[0x1A])), sy = copysignf(1.0f, f32(u->xfr[0x1B]));
    p.projection[0] *= sx; p.projection[1] *= sx;
    p.projection[2] *= sy; p.projection[3] *= sy;
    /* Keep unrelated errors out of the module's interop checks. */
    for (int k = 0; k < 8; k++) {
        GLenum err = glGetError();
        if (err == GL_NO_ERROR) break;
        static int warned;
        if (!warned++) rt_log("[vk] GL error before interop: 0x%x", err);
    }
    int available = run(&p, 0);
    if (!available || (!(available & 2) && p.mode < 3 && !getenv("SR_VK_TEST"))) {
        SDL_AtomicSet(&g_vk_status, -1);
        return 0;
    }
    if ((available & 2) && (p.shadows > 0 || p.ao > 0)) ray_geometry(&p);
    GLuint inputs[] = {g_scene_tex, g_mv_tex, g_efb_depth, 0, g_rm_tex};
    p_glBindVertexArray(g_pp_vao);
    for (int i=0;i<5;i++) {
        if (i == 3 || (i == 4 && (p.mode < 3 || !g_rm_tex))) continue;  /* 3: the result; 4: the reactive mask */
        p_glBindFramebuffer(GL_FRAMEBUFFER,io);
        p_glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,p.textures[i],0);
        if (i != 1 || p.mode >= 3) pp_pass_prog(copy,inputs[i],io,w,h);
        if (i == 0 && masked) {
            glColorMask(0, 0, 0, 1);
            pp_pass_prog(copy_mask, g_chr_tex, io, w, h);
            glColorMask(1, 1, 1, 1);
        }
    }
    p_glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
    if (!run(&p, 1)) {
        SDL_AtomicSet(&g_vk_status, -1);
        last_mode = 0;
        return 0;
    }
    SDL_AtomicSet(&g_vk_status, available);
    last_mode = (int)p.mode;
    pp_pass_prog(copy,p.textures[3],dest,ow,oh);
    return 1;
}
#endif

/* Racer mask (g_chr_tex, 1 = a racer's model is the nearest surface there): the racers' draws (GX_XR_RACER) again,
 * flat, against the finished depth. The final picture holds sun shadows, ambient occlusion and ray shading back on
 * it: those screen effects shaded the racers themselves, grey and muddy, on top of the game's own lighting of them
 * (user, 2026-12-22: characters too dark and shadowy with the picture settings on; frozen-frame audit: Amy and the
 * robot at the start line lost their colour with Ambient occlusion on Medium). Returns 0 when there is none. */
static const char k_chr_vert[] =
    "layout(std140) uniform GX { uvec4 bp[64]; uvec4 xfr[32]; uvec4 konst[2]; };\n"
    "layout(std140) uniform GXT { uvec4 xtab[8]; };\n"
    "uniform usamplerBuffer u_xfm; uniform vec2 u_jit;\n"
    "in vec4 a_pos;\n"
    "uint pick(uvec4 v, int c) { return c == 0 ? v.x : c == 1 ? v.y : c == 2 ? v.z : v.w; }\n"
    "uint XR(int i) { return pick(xfr[i >> 2], i & 3); }\n"
    "int slot(int i) { int c = i >> 6; return int(pick(xtab[c >> 2], c & 3)) * 64 + (i & 63); }\n"
    "float XC(int i) { return uintBitsToFloat(texelFetch(u_xfm, slot(i)).r); }\n"
    "void main() {\n"
    "  int pm = int(a_pos.w) * 4;\n"
    "  vec4 p4 = vec4(a_pos.xyz, 1.0);\n"
    "  vec3 pv = vec3(dot(vec4(XC(pm), XC(pm + 1), XC(pm + 2), XC(pm + 3)), p4), dot(vec4(XC(pm + 4), XC(pm + 5), XC(pm + 6), XC(pm + 7)), p4),\n"
    "                 dot(vec4(XC(pm + 8), XC(pm + 9), XC(pm + 10), XC(pm + 11)), p4));\n"
    "  float P0 = uintBitsToFloat(XR(0x20)), P1 = uintBitsToFloat(XR(0x21)), P2 = uintBitsToFloat(XR(0x22));\n"
    "  float P3 = uintBitsToFloat(XR(0x23)), P4 = uintBitsToFloat(XR(0x24)), P5 = uintBitsToFloat(XR(0x25));\n"
    "  vec4 clip = vec4(P0 * pv.x + P1 * pv.z, P2 * pv.y + P3 * pv.z, P4 * pv.z + P5, -pv.z);\n"
    "  float ac = uintBitsToFloat(XR(0x7C));\n"
    "  if (ac > 1.0) clip.x = clip.x * ac;\n"
    "  float fs = uintBitsToFloat(XR(0x7D));\n"
    "  if (fs > 0.0 && fs != 1.0 && P2 != 0.0) { float m = 1.0 / (tan(fs * atan(1.0 / abs(P2))) * abs(P2)); clip.xy *= m; }\n"
    "  float xs = uintBitsToFloat(XR(0x1A)), ys = uintBitsToFloat(XR(0x1B)), zs = uintBitsToFloat(XR(0x1C)), zo = uintBitsToFloat(XR(0x1F));\n"
    "  gl_Position = vec4(clip.x * sign(xs), clip.y * sign(ys), (2.0 * zo / 16777215.0 - 1.0) * clip.w + 2.0 * zs / 16777215.0 * clip.z, clip.w);\n"
    "  gl_Position.xy += u_jit * gl_Position.w;\n"
    "}\n";
static const char k_chr_frag[] = "out vec4 o;\nvoid main() { o = vec4(1.0); }\n";
static GLuint link2(const char* vs, const char* fs, int a1);
static int racer_mask_pass(int w, int h) {
    GxFrame* f = g_post_frame;
    if (!f || getenv("SR_NO_RACER_MASK")) return 0;
    if (!g_chr_prog) {
        g_chr_prog = link2(k_chr_vert, k_chr_frag, 0);
        p_glUseProgram(g_chr_prog);
        p_glUniformBlockBinding(g_chr_prog, p_glGetUniformBlockIndex(g_chr_prog, "GX"), 0);
        p_glUniformBlockBinding(g_chr_prog, p_glGetUniformBlockIndex(g_chr_prog, "GXT"), 1);
        p_glUniform1i(p_glGetUniformLocation(g_chr_prog, "u_xfm"), XFM_UNIT);
        glGenTextures(1, &g_chr_tex);
        p_glGenFramebuffers(1, &g_chr_fbo);
    }
    if (w != g_chr_w || h != g_chr_h) {
        g_chr_w = w, g_chr_h = h;
        glBindTexture(GL_TEXTURE_2D, g_chr_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, 0x8229 /* GL_R8 */, w, h, 0, 0x1903 /* GL_RED */, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    p_glBindFramebuffer(GL_FRAMEBUFFER, g_chr_fbo);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_chr_tex, 0);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_efb_depth, 0);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, w, h);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    p_glUseProgram(g_chr_prog);
    p_glUniform2f(p_glGetUniformLocation(g_chr_prog, "u_jit"), g_jit[0], g_jit[1]);
    p_glBindVertexArray(g_vao);
    const GxUniforms* cur = NULL;
    const GxCmd* state = NULL;
    int drawn = 0;
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -4.0f);
    for (uint32_t i = 0; i <= g_post_upto && i < f->ncmds; i++) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) {
            state = c;
            cur = &f->unis[c->a];
        } else if (c->type == GXC_DRAW && cur && cur->xfr[0x26] == 0 && cur->xfr[GX_XR_RACER] && (cur->bp[0x40] & 0x10) &&
                   c->prim == GXP_TRIANGLES) {
            if (state) {
                p_glBindBufferRange(GL_UNIFORM_BUFFER, 1, g_ubo_xt, (GLintptr)(g_xt_stride * state->b), sizeof(GxXTab));
                p_glBindBufferRange(GL_UNIFORM_BUFFER, 0, g_ubo, (GLintptr)(g_ubo_stride * state->a), sizeof(GxUniforms));
                apply_view(cur);
                apply_cull(cur);
                state = NULL;
            }
            glDrawElements(GL_TRIANGLES, (GLsizei)c->b, GL_UNSIGNED_INT, (const void*)((uintptr_t)c->a * 4));
            drawn++;
        }
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(1, 1, 1, 1);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    p_glBindVertexArray(g_pp_vao);
    static unsigned logn;
    if (getenv("SR_CHRLOG") && logn++ % 120 == 0) rt_log("[chr] racer mask: %d draws", drawn);
    return drawn > 0;
}

/* the motion pass (the frame's 3D draws up to the post point, with the previous matrices) and the resolve into
 * g_scene_tex */
static unsigned logn_rm;
static void taa_post(int w, int h, const GxUniforms* u) {
    GxFrame* f = g_post_frame;
    int ow = w / g_sc * g_output_sc, oh = h / g_sc * g_output_sc;
    int output_changed = ow != g_hist_w || oh != g_hist_h;
    if (w != g_mv_w || h != g_mv_h || output_changed) {
        /* Adaptive input changes invalidate history but leave output storage
         * usable. Native rendering may have skipped the separate HUD target. */
        int was_upscaled = g_hist_w != g_mv_w;
        g_hist_w = ow, g_hist_h = oh;
        if (ow != w && (output_changed || !was_upscaled)) {
            if (!g_output_tex) {
                glGenTextures(1, &g_output_tex);
                glGenTextures(1, &g_output_depth);
                p_glGenFramebuffers(1, &g_output_fbo);
            }
            pp_target(g_output_tex, g_output_fbo, ow, oh, 0);
            glBindTexture(GL_TEXTURE_2D, g_output_depth);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, ow, oh, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
            p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_output_depth, 0);
            if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) rt_fatal("Temporal output incomplete");
        }
        rt_log("[taa] %dx%d -> %dx%d", w, h, ow, oh);
        g_mv_w = w, g_mv_h = h;
        glBindTexture(GL_TEXTURE_2D, g_mv_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, 0x822F /* GL_RG16F */, w, h, 0, 0x8227 /* GL_RG */, GL_FLOAT, NULL);
        glBindTexture(GL_TEXTURE_2D, g_rm_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, 0x8229 /* GL_R8 */, w, h, 0, 0x1903 /* GL_RED */, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, g_mv_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (output_changed) {
            for (int k = 0; k < 2; k++) pp_target(g_hist_tex[k], g_hist_fbo[k], ow, oh, 0);
        }
        g_hist_valid = 0;
    }
    p_glBindFramebuffer(GL_FRAMEBUFFER, g_mv_fbo);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_mv_tex, 0);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_efb_depth, 0);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, w, h);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    p_glUseProgram(g_mv_prog);
    p_glUniform2f(p_glGetUniformLocation(g_mv_prog, "u_jit"), g_jit[0], g_jit[1]);
    p_glBindVertexArray(g_vao);
    p_glActiveTexture(GL_TEXTURE0 + XFM_UNIT + 1);
    glBindTexture(0x8C2A, g_xfmp_tex);
    p_glActiveTexture(GL_TEXTURE0);
    const GxUniforms* cur = NULL;
    const GxCmd* state = NULL;
    uint32_t drawn = 0;
    glDisable(GL_BLEND);
    glColorMask(1, 1, 0, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -4.0f);
    for (uint32_t i = 0; i <= g_post_upto && i < f->ncmds; i++) {
        const GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) {
            state = c;
            cur = &f->unis[c->a];
        } else if (c->type == GXC_DRAW && cur && cur->xfr[0x26] == 0 && (cur->bp[0x40] & 0x10) && c->prim == GXP_TRIANGLES) {
            if (state) {
                p_glBindBufferRange(GL_UNIFORM_BUFFER, 1, g_ubo_xt, (GLintptr)(g_xt_stride * state->b), sizeof(GxXTab));
                p_glBindBufferRange(GL_UNIFORM_BUFFER, 0, g_ubo, (GLintptr)(g_ubo_stride * state->a), sizeof(GxUniforms));
                apply_view(cur);
                apply_cull(cur);
                state = NULL;
            }
            glDrawElements(GL_TRIANGLES, (GLsizei)c->b, GL_UNSIGNED_INT, (const void*)((uintptr_t)c->a * 4));
            drawn++;
        }
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
#ifdef _WIN32
    /* Reactive mask (DLSS bias-current-colour / FSR reactive): the see-through draws (blended, or not writing depth:
     * particles, glows, animated screens) have no motion of their own, so the upscaler must not rebuild them from
     * the history (stripes and smears while racing). Hidden parts stay out (depth test, no write). */
    if (g_settings.taa >= 3) {
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_rm_tex, 0);
        glDisable(GL_SCISSOR_TEST);
        glViewport(0, 0, w, h);
        glColorMask(1, 1, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        p_glUseProgram(g_rm_prog);
        p_glUniform2f(p_glGetUniformLocation(g_rm_prog, "u_jit"), g_jit[0], g_jit[1]);
        uint32_t marked = 0;
        cur = NULL, state = NULL;
        for (uint32_t i = 0; i <= g_post_upto && i < f->ncmds; i++) {
            const GxCmd* c = &f->cmds[i];
            if (c->type == GXC_STATE) {
                state = c;
                cur = &f->unis[c->a];
            } else if (c->type == GXC_DRAW && cur && cur->xfr[0x26] == 0 && c->prim == GXP_TRIANGLES &&
                       ((cur->bp[0x41] & 1) || !(cur->bp[0x40] & 0x10))) {
                if (state) {
                    p_glBindBufferRange(GL_UNIFORM_BUFFER, 1, g_ubo_xt, (GLintptr)(g_xt_stride * state->b), sizeof(GxXTab));
                    p_glBindBufferRange(GL_UNIFORM_BUFFER, 0, g_ubo, (GLintptr)(g_ubo_stride * state->a), sizeof(GxUniforms));
                    apply_view(cur);
                    apply_cull(cur);
                    state = NULL;
                }
                glDrawElements(GL_TRIANGLES, (GLsizei)c->b, GL_UNSIGNED_INT, (const void*)((uintptr_t)c->a * 4));
                marked++;
            }
        }
        if (getenv("SR_TAALOG") && logn_rm++ % 120 == 0) rt_log("[taa] reactive mask: %u see-through draws", marked);
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_mv_tex, 0);
    }
#endif
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glColorMask(1, 1, 1, 1);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    static unsigned logn;
    if (getenv("SR_TAALOG") && logn++ % 120 == 0) rt_log("[taa] motion pass: %u draws, %u pairs", drawn, g_ip_npairs / 2);
    /* resolve */
    int nxt = g_hist_cur ^ 1;
    int external = 0;
#ifdef _WIN32
    if ((g_rt_shadow || g_rt_contact) && g_settings.taa < 3 && !getenv("SR_VK_TEST"))
        vk_picture(u, w, h, w, h, g_scene_fbo);
    if (g_settings.taa >= 3 || getenv("SR_VK_TEST"))
        external = vk_picture(u, w, h, ow, oh, g_hist_fbo[nxt]);
#endif
    if (!external) {
        p_glUseProgram(g_taa_prog);
        p_glUniform2f(p_glGetUniformLocation(g_taa_prog, "u_px"), 1.0f / (float)w, 1.0f / (float)h);
        p_glUniform2f(p_glGetUniformLocation(g_taa_prog, "u_ju"), -g_jit[0] * 0.5f, -g_jit[1] * 0.5f);
        p_glUniform1f(p_glGetUniformLocation(g_taa_prog, "u_valid"), g_hist_valid ? 1.0f : 0.0f);
        p_glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, g_hist_tex[g_hist_cur]);
        p_glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, g_mv_tex);
        p_glActiveTexture(GL_TEXTURE0);
        p_glBindVertexArray(g_pp_vao);
        pp_pass_prog(g_taa_prog, g_scene_tex, g_hist_fbo[nxt], ow, oh);
    }
    g_hist_cur = nxt;
    g_hist_valid = 1;
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_hist_fbo[nxt]);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_scene_fbo);
    /* Reduced copy for bloom, exposure and reflections. Composition samples
     * full-resolution history directly, so fine detail survives the HUD pass. */
    p_glBlitFramebuffer(0, 0, ow, oh, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    if (getenv("SR_MV_VIEW")) {  /* testing: the motion vectors as colour (x red, y green, x20 around grey) */
        static GLuint vp;
        if (!vp) {
            static const char fsrc[] = "in vec2 v_uv; out vec4 o; uniform sampler2D u_tex;\n"
                                       "void main() { vec2 m = texture(u_tex, v_uv).xy * 20.0; o = vec4(0.5 + m.x, 0.5 + m.y, 0.5, 1.0); }\n";
            vp = link2(k_post_vert, fsrc, 0);
        }
        pp_pass_prog(vp, g_mv_tex, g_scene_fbo, w, h);
    }
}

static void execute(GxFrame* f) {
    g_wide_k = f->wide_k >= 1.0f ? f->wide_k : 1.0f;
    g_in_race = f->in_race;
    if (g_last_draw) {
        /* Bound CPU lead only when requested. Never wait indefinitely after a driver hiccup. */
        if (g_settings.pc_low_queue && g_in_race)
            p_glClientWaitSync(g_last_draw, GL_SYNC_FLUSH_COMMANDS_BIT, 16000000);
        p_glDeleteSync(g_last_draw);
        g_last_draw = NULL;
    }
    pc_prepare();
    g_picture.track = f->stage;
    g_picture.race = g_in_race;
    if (!g_in_race) g_city_ready = 0;
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)  /* the optional sky panoramas: SDL platforms (2026-12-18) */
    if (f->sky_view) {
        for (int i=0;i<9;i++) {
            float z=f->sky_basis[i];
            if (g_ip_on && g_ip_fa && g_ip_fa->sky_view && !g_photo_draw)
                z=g_ip_fa->sky_basis[i]*(1-g_ip_t)+z*g_ip_t;
            g_sky_basis[i]=z;
        }
    }
#endif
    g_post_time = (float)(f->picture_tick % 100000u) + (g_ip_on ? g_ip_t - 1.0f : 0.0f);
    g_post_sb = g_photo_draw ? 0 : f->speed_blur;
    g_post_shock = g_photo_draw ? -1.0f : f->shock;
    g_post_has_sun = f->has_sun;
    g_post_amb = f->ambient;
    memcpy(g_post_sun, f->sun, sizeof g_post_sun);
    {   /* SR_SCALE_AT=<frame>:<scale>[:<msaa>]: change them at that presented frame, as the F1 menu does (tests) */
        static int at = -1, sc, ms;
        if (at == -1) {
            const char* e = getenv("SR_SCALE_AT");
            at = -2, ms = 0;
            if (e && sscanf(e, "%d:%d:%d", &at, &sc, &ms) < 2) at = -2;
        }
        if (at >= 0 && g_presented >= (unsigned)at) {
            g_settings.pc_scale = sc;
            if (ms) g_settings.msaa = ms;
            rt_log("[gl] SR_SCALE_AT: %dx, MSAA %d at frame %u", sc, g_settings.msaa, g_presented);
            at = -2;
        }
    }
    efb_config();
    if (g_wide_k != g_efb_k) efb_resize(g_wide_k);
    p_glBindFramebuffer(GL_FRAMEBUFFER, DRAW_FBO);
    p_glUseProgram(g_prog);
    {   /* SR_TEVDEBUG=cycle (modes 0-3) or cycle:a,b,...: one mode per frame, in turn (one moment several ways) */
        static int ncyc = -1, cyc[8];
        if (ncyc < 0) {
            const char* t = getenv("SR_TEVDEBUG");
            ncyc = 0;
            if (t && !strcmp(t, "cycle")) for (; ncyc < 4; ncyc++) cyc[ncyc] = ncyc;
            else if (t && !strncmp(t, "cycle:", 6))
                for (const char* q = t + 6; q && *q && ncyc < 8; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) cyc[ncyc++] = atoi(q);
        }
        if (ncyc) p_glUniform1i(p_glGetUniformLocation(g_prog, "u_tev_debug"), cyc[(g_presented + 1) % (unsigned)ncyc]);
    }
    {   /* per-pixel lighting (setting char_light; gx.frag PERPIXEL_LIGHT) */
        static GLint loc = -2;
        if (loc == -2) loc = p_glGetUniformLocation(g_prog, "u_perpixel");
        p_glUniform1i(loc, g_settings.char_light);
        p_glUniform4f(p_glGetUniformLocation(g_prog, "u_camera"), g_photo.x, g_photo.y, g_photo.z, (float)g_photo_draw);
        p_glUniform2f(p_glGetUniformLocation(g_prog, "u_angles"), g_photo.yaw, g_photo.pitch);
        int city = g_in_race && g_city_ready && g_settings.pc_lights && g_settings.char_light == 2;
        p_glActiveTexture(GL_TEXTURE10);
        glBindTexture(GL_TEXTURE_2D, city ? g_bl_tex[4] : 0);
        p_glActiveTexture(GL_TEXTURE0);
        p_glUniform4f(p_glGetUniformLocation(g_prog, "u_local_light"), 1.0f / efb_w(g_wide_k), 1.0f / EFB_H,
                      city ? g_settings.pc_lights * 0.01f : 0, 0);
    }
    p_glBindVertexArray(g_vao);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    p_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_ibo);  /* part of the VAO's state */
    if (f != g_up_frame) {
        p_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)f->nverts * sizeof(GxVertex), f->verts, GL_STREAM_DRAW);
        p_glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)f->nidx * 4, f->idx, GL_STREAM_DRAW);
        g_up_frame = f;
        g_ip_vdirty = 0;
    }
    if (f == g_ip_vframe && g_ip_nvpairs && g_ip_vhi < f->nverts && (g_ip_on || g_ip_vdirty)) {
        /* the moved vertices of paired draws, between A's and B's positions (B's own when not in between) */
        size_t n = (size_t)g_ip_vhi - g_ip_vlo + 1;
        if (n > g_ip_cap_vscratch) g_ip_vscratch = realloc(g_ip_vscratch, (g_ip_cap_vscratch = n) * sizeof(GxVertex));
        memcpy(g_ip_vscratch, f->verts + g_ip_vlo, n * sizeof(GxVertex));
        if (g_ip_on && g_ip_a)
            for (uint32_t k = 0; k < g_ip_nvpairs; k += 2) {
                uint32_t vb = g_ip_vpairs[k], va = g_ip_vpairs[k + 1];
                if (va >= g_ip_a->nverts) continue;
                GxVertex* o = &g_ip_vscratch[vb - g_ip_vlo];
                const GxVertex* pa = &g_ip_a->verts[va];
                for (int q = 0; q < 3; q++) {
                    o->pos[q] = pa->pos[q] + (o->pos[q] - pa->pos[q]) * g_ip_t;
                    o->nrm[q] = pa->nrm[q] + (o->nrm[q] - pa->nrm[q]) * g_ip_t;
                }
            }
        p_glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)((size_t)g_ip_vlo * sizeof(GxVertex)), (GLsizeiptr)(n * sizeof(GxVertex)), g_ip_vscratch);
        g_ip_vdirty = g_ip_on;
    }
    size_t stride = (sizeof(GxUniforms) + (size_t)g_ubo_align - 1) / (size_t)g_ubo_align * (size_t)g_ubo_align;
    /* the states, packed at the UBO offset alignment, in one upload */
    size_t ubo_bytes = stride * (f->nunis ? f->nunis : 1);
    if (ubo_bytes > g_ubo_staging_cap) {
        g_ubo_staging = realloc(g_ubo_staging, ubo_bytes);
        g_ubo_staging_cap = ubo_bytes;
    }
    for (uint32_t i = 0; i < f->nunis; i++) memcpy(g_ubo_staging + stride * i, &f->unis[i], sizeof(GxUniforms));
    if (g_ip_on) ip_states(g_ubo_staging, stride);
    p_glBindBuffer(GL_UNIFORM_BUFFER, g_ubo);
    p_glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)ubo_bytes, g_ubo_staging, GL_STREAM_DRAW);
    /* the chunk tables, likewise */
    size_t xstride = (sizeof(GxXTab) + (size_t)g_ubo_align - 1) / (size_t)g_ubo_align * (size_t)g_ubo_align;
    size_t xt_bytes = xstride * (f->nxtabs ? f->nxtabs : 1);
    if (xt_bytes > g_ubo_staging_cap) {
        g_ubo_staging = realloc(g_ubo_staging, xt_bytes);
        g_ubo_staging_cap = xt_bytes;
    }
    for (uint32_t i = 0; i < f->nxtabs; i++) memcpy(g_ubo_staging + xstride * i, &f->xtabs[i], sizeof(GxXTab));
    p_glBindBuffer(GL_UNIFORM_BUFFER, g_ubo_xt);
    p_glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)xt_bytes, g_ubo_staging, GL_STREAM_DRAW);
    const GxXTab* curx = NULL;
    uint32_t cur_regs = ~0u;
    /* the XF memory chunk pool */
    p_glBindBuffer(0x8C2A /* GL_TEXTURE_BUFFER */, g_xfm_buf);
    p_glBufferData(0x8C2A, (GLsizeiptr)(f->nxchunks ? f->nxchunks : 1) * GX_XFM_CHUNK * 4, g_ip_on ? ip_chunks(f) : f->xchunks, GL_STREAM_DRAW);
    p_glActiveTexture(GL_TEXTURE0 + XFM_UNIT);
    glBindTexture(0x8C2A, g_xfm_tex);
    p_glTexBuffer(0x8C2A, 0x8236 /* GL_R32UI */, g_xfm_buf);
    p_glActiveTexture(GL_TEXTURE0);
    const GxUniforms* cur = NULL;
    int scan_k = g_scan_at ? (int)g_presented + 1 - g_scan_at : -1;
    int scanning = scan_k >= 0 && scan_k < 32;
    uint32_t draw_no = 0, skip_lo = scanning ? (uint32_t)(scan_k * g_scan_step) : 0, skip_hi = skip_lo + (uint32_t)g_scan_step;
    if (g_same_k >= 0) { scanning = 1; skip_lo = (uint32_t)(g_same_first + g_same_k * g_same_step); skip_hi = skip_lo + (uint32_t)g_same_step; }
    /* bloom / grading (post_process): after the last 3D draw before each picture (XFB copy) */
    static uint32_t *post_at, *post_u;
    static uint32_t post_cap;
    uint32_t npost = 0, ipost = 0;
    if (post_wanted()) {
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
    g_ubo_stride = stride, g_xt_stride = xstride;
    taa_begin(f, npost);
    gs_resume();
    for (uint32_t i = 0; i < f->ncmds; i++) {
        if (ipost < npost && i > post_at[ipost]) {
            g_post_frame = f, g_post_upto = post_at[ipost];
            gs_pause();
            post_process(&f->unis[post_u[ipost]]);
            gs_resume();
            if (g_taa_on) p_glUniform2f(p_glGetUniformLocation(g_prog, "u_jit"), 0, 0);
            ipost++;
            if (cur) {
                apply_state(cur);
                /* The velocity pass can finish on a different GX state. */
                if (g_taa_on) {
                    p_glBindBufferRange(GL_UNIFORM_BUFFER, 0, g_ubo, (GLintptr)(stride * cur_regs), sizeof(GxUniforms));
                    p_glBindBufferRange(GL_UNIFORM_BUFFER, 1, g_ubo_xt, (GLintptr)(xstride * (curx - f->xtabs)), sizeof(GxXTab));
                }
            }
        }
        const GxCmd* c = &f->cmds[i];
        switch (c->type) {
        case GXC_STATE:
            curx = &f->xtabs[c->b];
            gs_ubo(1, g_ubo_xt, (GLintptr)(xstride * c->b), sizeof(GxXTab));
            if (c->a != cur_regs) {
                cur = &f->unis[c->a];
                cur_regs = c->a;
                gs_ubo(0, g_ubo, (GLintptr)(stride * c->a), sizeof(GxUniforms));
                apply_state(cur);
                /* SR_SHADER_KEYS=<file>: record the fragment-shader specialization keys (gx_shader_key.c) */
                static const char* keys = (const char*)1;
                if (keys == (const char*)1) keys = getenv("SR_SHADER_KEYS");
                if (keys) {
                    GxFragKey k;
                    gx_frag_key(cur->bp, &k);
                    gx_frag_key_record(&k, keys);
                }
            }
            break;
        case GXC_DRAW:
            if (!cur || (g_photo_draw && ipost && cur->xfr[0x26])) break;
            if (scanning && draw_no >= skip_lo && draw_no < skip_hi) { draw_no++; break; }
            draw_no++;
            {   /* SR_PIPE_STATES=<file>: record what decides a Vulkan pipeline (gx_shader_key.c) */
                static const char* ps = (const char*)1;
                static unsigned ps_frame;
                static const GxFrame* ps_last;
                static uint32_t ps_i;
                if (ps == (const char*)1) ps = getenv("SR_PIPE_STATES");
                if (ps) {
                    if (f != ps_last || i <= ps_i) ps_frame++;
                    ps_last = f, ps_i = i;
                    gx_pipe_state_record(cur->bp, c->prim, ps_frame, ps);
                }
            }
            if (g_debug_frame) {
                char t[160] = "";
                int n = 0;
                for (int m = 0; m < 8; m++)
                    if (c->tex[m] >= 0) {
                        GxTexture* gt = gx_texture_get(c->tex[m]);
                        n += snprintf(t + n, sizeof t - n, " t%d=%d(%ux%u%s)", m, c->tex[m], gt ? gt->width : 0,
                                      gt ? gt->height : 0, gt && gt->is_copy ? " copy" : "");
                    }
                {   /* SR_GLTEXDUMP=<hex address>: write what the GL texture of map 0 holds when a draw samples
                     * that texture address (build/gltex_<id>.tga) */
                    const char* gd = getenv("SR_GLTEXDUMP");
                    static int done;
                    uint32_t want_addr = gd ? (uint32_t)strtoul(gd, NULL, 16) : 0;
                    int want = c->tex[0];
                    if (gd && ((cur->bp[0x95] & 0xFFFFFF) << 5) == want_addr) want = c->tex[1];  /* or map 1 */
                    else if (gd && ((cur->bp[0x94] & 0xFFFFFF) << 5) != want_addr) want = -1;
                    if (!done && gd && want >= 0 && want < g_gltex_cap && g_gltex[want]) {
                        done = 1;
                        GLint w = 0, h = 0;
                        glBindTexture(GL_TEXTURE_2D, g_gltex[want]);
                        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
                        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
                        uint8_t* px = malloc((size_t)w * h * 4);
                        glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_BYTE, px);
                        char path[64];
                        snprintf(path, sizeof path, "build/gltex_%d.tga", want);
                        FILE* tf = fopen(path, "wb");
                        if (tf) {
                            uint8_t hdr[18] = {0, 0, 2};
                            hdr[12] = (uint8_t)w; hdr[13] = (uint8_t)(w >> 8); hdr[14] = (uint8_t)h; hdr[15] = (uint8_t)(h >> 8);
                            hdr[16] = 32; hdr[17] = 0x28;
                            fwrite(hdr, 1, 18, tf);
                            fwrite(px, 1, (size_t)w * h * 4, tf);
                            fclose(tf);
                        }
                        GxTexture* gt = gx_texture_get(want);
                        rt_log("[gxdbg] GL texture %d is %dx%d (GxTexture %ux%u gen %u, GL gen %u)", want, w, h, gt ? gt->width : 0,
                               gt ? gt->height : 0, gt ? gt->gen : 0, g_gltex_gen[want]);
                        free(px);
                    }
                }
                rt_log("[gxdbg] draw prim %u verts %u stages %u genmode %06X ind %u%s | z %06X blend %06X dstalpha %06X pe %06X",
                       c->prim, c->b, ((cur->bp[0] >> 10) & 15) + 1, cur->bp[0], (cur->bp[0] >> 16) & 7, t, cur->bp[0x40],
                       cur->bp[0x41], cur->bp[0x42], cur->bp[0x43]);
                /* the first draw of each genmode in full: TEV stages, channel controls, ambient/material */
                static uint32_t seen[64];
                static int nseen;
                int known = 0;
                for (int k = 0; k < nseen; k++) known |= seen[k] == cur->bp[0];
                static int all = -1;  /* SR_GXDEBUG_ALL=1: every draw in full */
                if (all < 0) all = getenv("SR_GXDEBUG_ALL") != NULL;
                if (all) known = 0;
                if (!known && (nseen < 64 || all)) {
                    if (nseen < 64) seen[nseen++] = cur->bp[0];
                    for (int st = 0; st <= (int)((cur->bp[0] >> 10) & 15); st++)
                        rt_log("[gxdbg]   stage %d: order %03X cenv %06X aenv %06X ksel %06X", st,
                               (cur->bp[0x28 + st / 2] >> ((st & 1) * 12)) & 0xFFF, cur->bp[0xC0 + 2 * st], cur->bp[0xC1 + 2 * st],
                               cur->bp[0xF6 + st / 2]);
                    rt_log("[gxdbg]   xf: numchan %u numtex %u | amb %08X %08X mat %08X %08X | ctrl c0 %08X c1 %08X a0 %08X a1 %08X",
                           cur->xfr[0x09], cur->xfr[0x3F], cur->xfr[0x0A], cur->xfr[0x0B], cur->xfr[0x0C], cur->xfr[0x0D],
                           cur->xfr[0x0E], cur->xfr[0x0F], cur->xfr[0x10], cur->xfr[0x11]);
                    for (int m = 0; m < 2; m++)
                        rt_log("[gxdbg]   map %d: image0 %06X image1 %06X (preloaded %u) image2 %06X image3 %06X tlut %06X", m,
                               cur->bp[0x88 + m], cur->bp[0x8C + m], (cur->bp[0x8C + m] >> 21) & 1, cur->bp[0x90 + m],
                               cur->bp[0x94 + m], cur->bp[0x98 + m]);
                    for (int li = 0; li < 2; li++) {
                        float lv[16];
                        uint32_t lraw[16];
                        for (int w = 0; w < 16; w++) {
                            uint32_t idx = 0x600 + (uint32_t)li * 16 + (uint32_t)w;
                            lraw[w] = f->xchunks[(size_t)curx->xtab[idx >> 6] * GX_XFM_CHUNK + (idx & 63)];
                            memcpy(&lv[w], &lraw[w], 4);
                        }
                        rt_log("[gxdbg]   light %d: color %08X cosatt %g %g %g distatt %g %g %g pos %g %g %g dir %g %g %g", li,
                               lraw[3], lv[4], lv[5], lv[6], lv[7], lv[8], lv[9], lv[10], lv[11], lv[12], lv[13], lv[14], lv[15]);
                    }
                    rt_log("[gxdbg]   texgen %08X %08X %08X %08X | post %08X %08X | dualtex %u", cur->xfr[0x40], cur->xfr[0x41],
                           cur->xfr[0x42], cur->xfr[0x43], cur->xfr[0x50], cur->xfr[0x51], cur->xfr[0x12] & 1);
                    for (uint32_t vi = 0; vi < 3 && vi < c->b; vi++) {
                        const GxVertex* vx = &f->verts[f->idx[c->a + vi]];
                        /* texcoord 1 as the vertex shader computes it (regular texgen only) */
                        uint32_t info1 = cur->xfr[0x41];
                        if (((info1 >> 4) & 7) == 0) {
                            uint32_t src = (info1 >> 7) & 31;
                            float s[4] = {0, 0, 1, 1};
                            if (src == 0) memcpy(s, vx->pos, 12);
                            else if (src <= 4) memcpy(s, vx->nrm, 12);
                            else { s[0] = vx->tex[src - 5][0]; s[1] = vx->tex[src - 5][1]; }
                            s[3] = 1.0f;
                            if (!((info1 >> 2) & 1)) s[2] = 1.0f;
                            float tm[12];
                            int base = (int)vx->tmtx[1] * 4;
                            for (int w = 0; w < 12; w++) {
                                uint32_t xi = (uint32_t)base + (uint32_t)w;
                                uint32_t raw = f->xchunks[(size_t)curx->xtab[xi >> 6] * GX_XFM_CHUNK + (xi & 63)];
                                memcpy(&tm[w], &raw, 4);
                            }
                            float o[3];
                            for (int r = 0; r < 3; r++) o[r] = tm[r * 4] * s[0] + tm[r * 4 + 1] * s[1] + tm[r * 4 + 2] * s[2] + tm[r * 4 + 3] * s[3];
                            rt_log("[gxdbg]   v%u tc1: src %u in %g %g %g | tmtx %g rows %g %g %g %g / %g %g %g %g / %g %g %g %g | out %g %g %g",
                                   vi, src, s[0], s[1], s[2], vx->tmtx[1], tm[0], tm[1], tm[2], tm[3], tm[4], tm[5], tm[6], tm[7],
                                   tm[8], tm[9], tm[10], tm[11], o[0], o[1], o[2]);
                            if (cur->xfr[0x12] & 1) {
                                uint32_t post = cur->xfr[0x51];
                                if ((post >> 8) & 1) {
                                    float l = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]) + 1e-12f;
                                    for (int r = 0; r < 3; r++) o[r] /= l;
                                }
                                for (int w = 0; w < 12; w++) {
                                    uint32_t xi = 0x500 + (post & 63) * 4 + (uint32_t)w;
                                    uint32_t raw = f->xchunks[(size_t)curx->xtab[xi >> 6] * GX_XFM_CHUNK + (xi & 63)];
                                    memcpy(&tm[w], &raw, 4);
                                }
                                float q[3];
                                for (int r = 0; r < 3; r++) q[r] = tm[r * 4] * o[0] + tm[r * 4 + 1] * o[1] + tm[r * 4 + 2] * o[2] + tm[r * 4 + 3];
                                rt_log("[gxdbg]   v%u tc1 post rows %g %g %g %g / %g %g %g %g / %g %g %g %g | final %g %g %g", vi,
                                       tm[0], tm[1], tm[2], tm[3], tm[4], tm[5], tm[6], tm[7], tm[8], tm[9], tm[10], tm[11],
                                       q[0], q[1], q[2]);
                            }
                        }
                        int idx = (int)vx->pos[3];
                        float nm[9];
                        for (int w = 0; w < 9; w++) {
                            uint32_t xi = 0x400 + (uint32_t)(idx & 31) * 3 + (uint32_t)w;
                            uint32_t raw = f->xchunks[(size_t)curx->xtab[xi >> 6] * GX_XFM_CHUNK + (xi & 63)];
                            memcpy(&nm[w], &raw, 4);
                        }
                        float pm[12];
                        for (int w = 0; w < 12; w++) {
                            uint32_t xi = (uint32_t)idx * 4 + (uint32_t)w;
                            uint32_t raw = f->xchunks[(size_t)curx->xtab[xi >> 6] * GX_XFM_CHUNK + (xi & 63)];
                            memcpy(&pm[w], &raw, 4);
                        }
                        float pv[3], nv[3], l[3], lp[3];
                        for (int r = 0; r < 3; r++) {
                            pv[r] = pm[r * 4] * vx->pos[0] + pm[r * 4 + 1] * vx->pos[1] + pm[r * 4 + 2] * vx->pos[2] + pm[r * 4 + 3];
                            nv[r] = nm[r * 3] * vx->nrm[0] + nm[r * 3 + 1] * vx->nrm[1] + nm[r * 3 + 2] * vx->nrm[2];
                            uint32_t xi = 0x600 + 10 + (uint32_t)r;
                            uint32_t raw = f->xchunks[(size_t)curx->xtab[xi >> 6] * GX_XFM_CHUNK + (xi & 63)];
                            memcpy(&lp[r], &raw, 4);
                            l[r] = lp[r] - pv[r];
                        }
                        float ll = sqrtf(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]), nl = sqrtf(nv[0] * nv[0] + nv[1] * nv[1] + nv[2] * nv[2]);
                        rt_log("[gxdbg]   v%u: idx %d view pos %g %g %g | view normal %g %g %g | light vec %g %g %g | diffuse %g"
                               " | col0 %.3f %.3f %.3f %.3f | tex0 %g %g tmtx %g | mode0 %06X", vi,
                               idx, pv[0], pv[1], pv[2], nv[0], nv[1], nv[2], l[0], l[1], l[2],
                               (l[0] * nv[0] + l[1] * nv[1] + l[2] * nv[2]) / (ll * nl + 1e-9f), vx->col[0][0], vx->col[0][1],
                               vx->col[0][2], vx->col[0][3], vx->tex[0][0], vx->tex[0][1], vx->tmtx[0], cur->bp[0x80]);
                    }
                    rt_log("[gxdbg]   tev regs E0-E7 %06X %06X %06X %06X %06X %06X %06X %06X | konst %06X %06X | alpha test %06X",
                           cur->bp[0xE0], cur->bp[0xE1], cur->bp[0xE2], cur->bp[0xE3], cur->bp[0xE4], cur->bp[0xE5],
                           cur->bp[0xE6], cur->bp[0xE7], cur->konst[0], cur->konst[1], cur->bp[0xF3]);
                    rt_log("[gxdbg]   fog EE %06X EF %06X F0 %06X F1 %06X F2 %06X range E8 %06X | proj P4 %g P5 %g zscale %g zoff %g",
                           cur->bp[0xEE], cur->bp[0xEF], cur->bp[0xF0], cur->bp[0xF1], cur->bp[0xF2], cur->bp[0xE8],
                           f32(cur->xfr[0x24]), f32(cur->xfr[0x25]), f32(cur->xfr[0x1C]), f32(cur->xfr[0x1F]));
                }
            }
            if (g_debug_frame) gs_forget();  /* the dump above may bind textures itself */
            bind_textures(c, cur);
            {
                /* the game draws one strip or fan at a time; the ones that follow with the same state and textures go
                 * out as one draw (their indices follow each other in the frame's index buffer), as render_vk.c does.
                 * Each GL draw costs the most on macOS (GL on Metal). SR_GL_NOMERGE=1: one draw per game draw. */
                static int merge = -1;
                if (merge < 0) merge = getenv("SR_GL_NOMERGE") == NULL && gl_fast_default();
                uint32_t first = c->a, count = c->b;
                if (merge && !scanning && !g_debug_frame && g_glcheck_k != 0 && g_glcheck_k != 2) {
                    uint32_t stop = ipost < npost ? post_at[ipost] : ~0u;  /* post_process comes after that command */
                    while (i + 1 < f->ncmds && i + 1 <= stop) {
                        const GxCmd* n = &f->cmds[i + 1];
                        if (n->type == GXC_STATE && n->a == cur_regs && &f->xtabs[n->b] == curx) { i++; continue; }
                        if (n->type != GXC_DRAW || n->prim != c->prim || n->a != first + count ||
                            (uint64_t)n->a + n->b > f->nidx || memcmp(n->tex, c->tex, sizeof c->tex))
                            break;
                        count += n->b;
                        g_fr_merged++;
                        draw_no++;
                        i++;
                    }
                }
                glDrawElements(c->prim == GXP_TRIANGLES ? GL_TRIANGLES : c->prim == GXP_LINES ? GL_LINES : GL_POINTS,
                               (GLsizei)count, GL_UNSIGNED_INT, (const void*)((uintptr_t)first * 4));
            }
            break;
        case GXC_PRESENT:  /* the end of every frame; a picture only for the pre-boot Online screen (copy[4]). The */
            gs_pause();

            /* others have no copy target: as an EFB copy they wrote into texture 0 each frame (#42) */

            if (c->copy[4]) efb_copy(c, NULL);
            gs_resume();

            break;
        case GXC_COPY:
            gs_pause();
            if (cur) efb_copy(c, cur);
            gs_resume();
            if (cur) apply_state(cur);
            break;
        case GXC_TEXBLIT: {  /* an EFB copy into the top left of a larger copy texture (gx_render.h) */
            gs_pause();
            static GLuint read_fbo;
            GLuint s = gl_texture((int)c->copy[0]), d = gl_texture((int)c->copy[1]);
            if (!s || !d) { gs_resume(); break; }
            if (!read_fbo) p_glGenFramebuffers(1, &read_fbo);
            p_glBindFramebuffer(GL_READ_FRAMEBUFFER, read_fbo);
            p_glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s, 0);
            p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_copy_fbo);
            p_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, d, 0);
            glDisable(GL_SCISSOR_TEST);
            glColorMask(1, 1, 1, 1);
            GLint bw = (GLint)(c->copy[2] * EFB_SCALE), bh = (GLint)(c->copy[3] * EFB_SCALE);
            p_glBlitFramebuffer(0, 0, bw, bh, 0, 0, bw, bh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            p_glBindFramebuffer(GL_FRAMEBUFFER, DRAW_FBO);
            gs_resume();
            if (cur) apply_state(cur);
            break;
        }
        default: break;
        }
    }
    gs_pause();
    pc_timer_end();  /* frames without a display copy */
}

/* the textures the game dropped after this frame (once the frame is not drawn again) */
static void retire(GxFrame* f) {
    for (uint32_t i = 0; i < f->nretired; i++) {
        int id = f->retired[i];
        if (id < g_gltex_cap && g_gltex[id]) { glDeleteTextures(1, &g_gltex[id]); g_gltex[id] = 0; }
        gx_texture_free(id);
    }
    f->nretired = 0;
}

/* ---- frame queue ---- */
void render_dump(void) {}

GxFrame* render_take_free_frame(void) {
    mtx_lock(&g_lock);
    while (!g_nfree) cnd_wait(&g_cv, &g_lock);
    GxFrame* f = g_free[--g_nfree];
    mtx_unlock(&g_lock);
    return f;
}

void render_submit(GxFrame* f) {
    mtx_lock(&g_lock);
    while (g_pending) cnd_wait(&g_cv, &g_lock);
    g_pending = f;
    cnd_broadcast(&g_cv);
    mtx_unlock(&g_lock);
}

int render_poll_quit(void) { return g_quit; }

/* window events: closing, and the fullscreen toggle (F11 or Alt+Enter; also the settings menu) */
/* a window point -> the menu overlay's pixels (draw_overlay: a 16:9 picture centred in the window) */
static void mouse_to_overlay(int mx, int my, float* ox, float* oy) {
    int ww, wh;
    SDL_GetWindowSize(g_win, &ww, &wh);
    overlay_from_screen((float)mx, (float)my, (float)ww, (float)wh, ox, oy);
}

static void handle_event(const SDL_Event* e) {
    if (e->type == SDL_TEXTINPUT) overlay_text(e->text.text);
    if (e->type == SDL_KEYDOWN || e->type == SDL_KEYUP)
        overlay_edit_key(e->key.keysym.scancode == SDL_SCANCODE_BACKSPACE,
                         e->key.keysym.scancode == SDL_SCANCODE_RETURN || e->key.keysym.scancode == SDL_SCANCODE_KP_ENTER,
                         e->type == SDL_KEYDOWN);
    if (e->type == SDL_QUIT) g_quit = 1;
    /* the mouse works the settings menu (F1) */
    float ox, oy;
    if (e->type == SDL_MOUSEMOTION) {
        mouse_to_overlay(e->motion.x, e->motion.y, &ox, &oy);
        overlay_mouse_pos(ox, oy);
    } else if (e->type == SDL_MOUSEBUTTONDOWN || e->type == SDL_MOUSEBUTTONUP) {
        mouse_to_overlay(e->button.x, e->button.y, &ox, &oy);
        overlay_mouse_pos(ox, oy);
        int b = e->button.button == SDL_BUTTON_LEFT ? 0 : e->button.button == SDL_BUTTON_RIGHT ? 1
              : e->button.button == SDL_BUTTON_MIDDLE ? 2 : -1;
        overlay_mouse_button(b, e->type == SDL_MOUSEBUTTONDOWN);
    } else if (e->type == SDL_MOUSEWHEEL) {
        float dx = e->wheel.preciseX, dy = e->wheel.preciseY;
        if (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) dx = -dx, dy = -dy;
        overlay_mouse_wheel(dx, dy);
    }
    if (e->type == SDL_KEYDOWN && !e->key.repeat && e->key.keysym.scancode == SDL_SCANCODE_F9)
        g_mark_request = 1;  /* testers: "Mark a problem" (picture + log marker, tester_mark) */
    if (e->type == SDL_KEYDOWN && !e->key.repeat &&
        (e->key.keysym.scancode == SDL_SCANCODE_F11 ||
         (e->key.keysym.scancode == SDL_SCANCODE_RETURN && (e->key.keysym.mod & KMOD_ALT)))) {
        /* the key goes between a window and the last fullscreen kind (borderless unless the menu picked
         * exclusive) */
        static int last_fs = FS_BORDERLESS;
        if (g_settings.fullscreen) last_fs = g_settings.fullscreen, g_settings.fullscreen = FS_WINDOW;
        else g_settings.fullscreen = last_fs;
        settings_apply();
    }
}

/* Window modes (#106). Borderless fullscreen is a plain window without a border placed over the whole display,
 * never an SDL fullscreen window: on Windows the OpenGL drivers turn a window that exactly covers a monitor into
 * exclusive fullscreen (the screen blanks while the display switches over, again at every Alt+Tab, and the
 * monitor's own scaling can change). The window is one pixel taller than the display on Windows, which keeps
 * the driver from doing that; the extra row lies below the screen. SR_BORDERLESS_EXACT=1: exactly the display.
 * Exclusive fullscreen is SDL's real fullscreen at the desktop's own resolution and refresh rate. */
static int g_borderless_on, g_windowed_max;
static SDL_Rect g_windowed;  /* the window's place and size before borderless fullscreen */

static void window_restore(void) {
    if (!g_borderless_on) return;
    g_borderless_on = 0;
    SDL_SetWindowBordered(g_win, SDL_TRUE);
    SDL_SetWindowResizable(g_win, SDL_TRUE);
    if (g_windowed.w > 0 && g_windowed.h > 0) {
        SDL_SetWindowSize(g_win, g_windowed.w, g_windowed.h);
        SDL_SetWindowPosition(g_win, g_windowed.x, g_windowed.y);
    } else {
        SDL_SetWindowSize(g_win, 1280, 960);
        SDL_SetWindowPosition(g_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    if (g_windowed_max) SDL_MaximizeWindow(g_win);
}

static void apply_window_mode(int mode) {
    int d = SDL_GetWindowDisplayIndex(g_win);
    if (d < 0) d = 0;
    if (SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN) SDL_SetWindowFullscreen(g_win, 0);
#ifdef _WIN32
    SDL_Rect b;
    if (mode == FS_BORDERLESS && SDL_GetDisplayBounds(d, &b) == 0) {
        if (!g_borderless_on) {
            g_windowed_max = (SDL_GetWindowFlags(g_win) & SDL_WINDOW_MAXIMIZED) != 0;
            if (g_windowed_max) SDL_RestoreWindow(g_win);
            SDL_GetWindowPosition(g_win, &g_windowed.x, &g_windowed.y);
            SDL_GetWindowSize(g_win, &g_windowed.w, &g_windowed.h);
        }
        g_borderless_on = 1;
        int extra = getenv("SR_BORDERLESS_EXACT") ? 0 : 1;
        SDL_SetWindowResizable(g_win, SDL_FALSE);
        SDL_SetWindowBordered(g_win, SDL_FALSE);
        SDL_SetWindowPosition(g_win, b.x, b.y);
        SDL_SetWindowSize(g_win, b.w, b.h + extra);
        SDL_RaiseWindow(g_win);
        int x, y, w, h;
        SDL_GetWindowPosition(g_win, &x, &y);
        SDL_GetWindowSize(g_win, &w, &h);
        rt_log("[gl] borderless fullscreen: display %d %dx%d at %d,%d, window %dx%d at %d,%d", d, b.w, b.h, b.x, b.y,
               w, h, x, y);
        return;
    }
    window_restore();
#endif
    if (mode == FS_EXCLUSIVE) {
        SDL_DisplayMode dm;  /* the desktop's own mode: SDL would otherwise pick the one closest to the window */
        if (SDL_GetDesktopDisplayMode(d, &dm) == 0) SDL_SetWindowDisplayMode(g_win, &dm);
        SDL_SetWindowFullscreen(g_win, SDL_WINDOW_FULLSCREEN);
        rt_log("[gl] exclusive fullscreen %dx%d %d Hz", dm.w, dm.h, dm.refresh_rate);
    } else if (mode == FS_BORDERLESS) {
        SDL_SetWindowFullscreen(g_win, SDL_WINDOW_FULLSCREEN_DESKTOP);  /* other systems: their own kind */
        rt_log("[gl] fullscreen (desktop)");
    } else {
        rt_log("[gl] windowed");
    }
}

/* the window follows g_settings.fullscreen (changed by a key or the menu); in fullscreen the cursor
 * shows only while the settings menu is open (it works with the mouse) */
static void sync_fullscreen(void) {
    static int applied = -1, cursor = -1, pad_bg = -1;
    /* controllers while another window has focus (setting pad_background; SDL re-reads the hint) */
    if (g_settings.pad_background != pad_bg) {
        pad_bg = g_settings.pad_background;
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, pad_bg ? "1" : "0");
    }
    int want = !g_settings.fullscreen || overlay_menu_open();
    if (want != cursor) {
        cursor = want;
        SDL_ShowCursor(want ? SDL_ENABLE : SDL_DISABLE);
    }
    if (g_settings.fullscreen == applied || getenv("SR_MINIMIZED")) return;
    applied = g_settings.fullscreen;
    apply_window_mode(applied);
}

/* ---- the picture rate (setting pc_fps): see "in-between pictures" above ---- */
#define IP_GAME_NS 16683333ull  /* one game picture at 59.94 Hz */
static uint64_t g_ip_tb, g_ip_next;  /* when B counts as arrived; when the next picture is due */
static int g_ip_b_shown;             /* B itself was drawn (nothing newer to show until the next) */

static unsigned g_ip_presents;
/* How many pictures fit into one game step. The game cannot go on while its next picture waits for this thread, and an in-between
 * picture draws the whole scene again: with 5,000 draws at 8-12 ms each, a target of 144 or Unlimited started one more just before the next
 * step came. The game stood waiting 15-20 ms again and again (a player's eight FPS drop reports, RTX 3050 laptop, 2026-12-29), and the
 * pictures came 60 to 140 a second by turns. When the wanted rate does not fit, as many as do are spread evenly over the step. */
static double g_ip_cost;             /* what a picture usually takes, ns: the middle one of the last 15 (single slow ones do not count) */
static uint64_t g_ip_swap_ns;        /* of that, waiting for the display (vsync) */
static int g_ip_slots, g_ip_shown;   /* pictures per step (0 = the target's own pacing); drawn of this step */
static unsigned g_ip_roomy;          /* steps in a row with room for one more */
static int ip_old(void) { static int on = -1; if (on < 0) on = getenv("SR_TEST_OLDIP") != NULL; return on; }  /* comparison runs */
void ip_swap_time(uint64_t ns) { g_ip_swap_ns += ns; }
static void ip_execute(GxFrame* f) {
    static int slow = -1;  /* SR_TEST_DRAWMS=<ms> (tests): a picture in a race takes at least that long, every 23rd twice as long */
    if (slow < 0) { const char* e = getenv("SR_TEST_DRAWMS"); slow = e ? atoi(e) : 0; }
    const uint64_t t0 = platform_now_ns();
    g_ip_swap_ns = 0;
    execute(f);
    static unsigned nth;
    if (slow && f->in_race) {
        const uint64_t least = (uint64_t)slow * (++nth % 23u ? 1000000u : 2000000u);
        while (platform_now_ns() - t0 < least) SDL_Delay(0);
    }
    double took = (double)(platform_now_ns() - t0);
    if (g_vsync_cur > 0) took -= (double)g_ip_swap_ns;
    static double last[15];
    static unsigned n;
    last[n++ % 15u] = took;
    double sorted[15];
    for (int i = 0; i < 15; i++) {
        int k = i;
        for (; k > 0 && sorted[k - 1] > last[i]; k--) sorted[k] = sorted[k - 1];
        sorted[k] = last[i];
    }
    g_ip_cost = sorted[7];
}
static void ip_plan(int target, uint64_t now) {  /* once per game step */
    static uint64_t last;
    static double gap = (double)IP_GAME_NS;  /* between the game's pictures: scenes at 30 a second leave room as they are */
    const double d = (double)(now - last);
    if (d < 100e6) gap += (d - gap) * 0.1;
    last = now;
    const double want = target > 0 ? target / 59.94 : 4.0, fits = (double)IP_GAME_NS / (g_ip_cost * 1.12 + 1.0);
    int n = fits >= want ? 0 : fits < 1.0 ? 1 : (int)fits;
    if (ip_old() || gap > 25e6) n = 0;
    const int more = g_ip_slots && (n == 0 || n > g_ip_slots);
    g_ip_roomy = more ? g_ip_roomy + 1 : 0;
    if (!more || g_ip_roomy > 30) { g_ip_slots = n; g_ip_roomy = 0; }
}
static uint64_t g_ip_fps_t0;

/* pictures per second wanted from in-between pictures: 0 = off (the game's own pacing) */
static int ip_target(void) {
    if (g_headless || g_settings.framerate == FR_30 || online_picture_limit()) return 0;
    return g_settings.pc_fps;
}

static void set_vsync(int on) {
    if (g_vsync_ok && g_settings.pc_sync) on = g_settings.pc_sync == 1;
    if (on == g_vsync_cur) return;
    g_vsync_cur = on;
    if (SDL_GL_SetSwapInterval(on) != 0)
        rt_log("[gl] swap interval %d unavailable: %s", on, SDL_GetError());
    else rt_log("[gl] vsync %s", on ? "on" : "off");
}

static void give_back(GxFrame* f) {
    retire(f);
    mtx_lock(&g_lock);
    g_free[g_nfree++] = f;
    cnd_broadcast(&g_cv);
    mtx_unlock(&g_lock);
}

/* leaving the in-between mode: the held pictures go back */
static void ip_release(void) {
    if (g_ip_fa) give_back(g_ip_fa);
    if (g_ip_fb) give_back(g_ip_fb);
    g_ip_fa = g_ip_fb = NULL;
}

static void ip_pump(void) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) handle_event(&e);
    sync_fullscreen();
    input_pump();
}

/* SR_AUDIT=<file> with SR_AUDIT_AT=<picture>[,<picture>...] (testing, PC): at those shown pictures of a race the
 * game is held and the same frame is drawn again with each line of the file ("name key=value,key=value ..."; the
 * line named "base" is applied before every other line), 24 times each so that eased and temporal effects settle,
 * and saved as build/audit/<picture>_<name>.png with the GPU time in the log. Every picture option is then compared
 * on exactly the same frame (two runs of a race never show the same frame). */
static void audit_loop(GxFrame* f) {
    static const char* file = (const char*)1;
    static const char* at;
    if (file == (const char*)1) file = getenv("SR_AUDIT"), at = getenv("SR_AUDIT_AT");
    if (!file || !at || !f->in_race) return;
    int hit = 0;
    for (const char* q = at; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
        if ((unsigned)atoi(q) == g_presented) hit = 1;
    if (!hit) return;
    FILE* in = fopen(file, "r");
    if (!in) { rt_log("[audit] cannot open %s", file); return; }
    int settings_test_set(const char* key, int v);
    unsigned point = g_presented;
    Settings keep = g_settings;
    char base[2048] = "", line[2048];
    rt_host_pause(1);
#ifdef _WIN32
    _mkdir("build"); _mkdir("build/audit");
#else
    mkdir("build", 0777); mkdir("build/audit", 0777);
#endif
    while (fgets(line, sizeof line, in) && !g_quit) {
        char name[64];
        int used = 0;
        if (sscanf(line, "%63s %n", name, &used) < 1 || name[0] == '#') continue;
        if (!strcmp(name, "base")) snprintf(base, sizeof base, "%s", line + used);
        g_settings = keep;
        g_chr_view = 0;
        for (int pass = 0; pass < 2; pass++) {
            char buf[2048];
            snprintf(buf, sizeof buf, "%s", pass ? line + used : base);
            for (char* t = strtok(buf, ", \r\n"); t; t = strtok(NULL, ", \r\n")) {
                char* eq = strchr(t, '=');
                if (!eq) continue;
                *eq = 0;
                if (!strcmp(t, "chr_view")) { g_chr_view = atoi(eq + 1); continue; }
                if (!settings_test_set(t, atoi(eq + 1))) rt_log("[audit] unknown setting %s", t);
            }
        }
        float gpu = 0;
        /* temporal smoothing and upscaling need a pair of frames: this one, twice (nothing moves) */
        g_ip_fa = g_ip_fb = NULL;
        if (g_settings.taa) {
            ip_frame_info(f, &g_ip_info[f - g_frames]);
            g_ip_fa = g_ip_fb = f;
            ip_match(f, &g_ip_info[f - g_frames], f, &g_ip_info[f - g_frames]);
        }
        for (int k = 0; k < 40 && !g_quit; k++) {
            ip_pump();
            if (k == 39) snprintf(g_audit_path, sizeof g_audit_path, "build/audit/%u_%s.png", point, name);
            execute(f);
            if (k >= 24) gpu += (float)g_audit_ns * 1e-6f / 16.0f;
        }
        rt_log("[audit] %u %s gpu %.2f ms", point, name, gpu);
    }
    fclose(in);
    g_settings = keep;
    g_ip_fa = g_ip_fb = NULL;
    g_presented = point + 1;
    g_hist_valid = 0;
    rt_host_pause(0);
}

/* Keep this frame alive while the camera moves. Only the host image changes.
 * The game already culled geometry outside the original view. */
static void photo_loop(GxFrame* f) {
    static int test = -1;
    if (test < 0) test = getenv("SR_PHOTO_TEST") ? atoi(getenv("SR_PHOTO_TEST")) : 0;
    int automatic = test > 0 && g_presented == (unsigned)test;
    if (!automatic && !g_photo.active) return;
    if (netplay_in_session() || !f->in_race || g_headless) { g_photo.active = 0; return; }
    if (automatic) {
        test = 0;
        g_photo = (PcPhoto){.active=1, .capture=1, .x=1.2f, .yaw=-0.06f, .focus=15, .exposure=0.2f, .blur=0.65f};
    }
    rt_host_pause(1);
    g_photo_draw = 1;
    while (g_photo.active && !g_quit && (automatic || overlay_menu_open()) && !netplay_in_session()) {
        uint64_t start = platform_now_ns();
        ip_pump();
        execute(f);
        if (automatic || overlay_take_quit_request()) {
            if (!automatic) g_quit = 1;
            break;
        }
        uint64_t spent = platform_now_ns() - start;
        if (spent < IP_GAME_NS) platform_sleep_ns(IP_GAME_NS - spent);
    }
    g_photo.active = g_photo.capture = g_photo_draw = 0;
    g_ip_next = 0;
    g_hist_valid = 0;
    rt_host_pause(0);
}

/* one round of the render thread in the in-between mode */
static void ip_round(int target) {
    /* vsync only when the display runs at the wanted rate (it then paces the pictures) */
    SDL_DisplayMode dm;
    int hz = SDL_GetWindowDisplayMode(g_win, &dm) == 0 ? dm.refresh_rate : 0;
    int vs = g_vsync_ok && target > 0 && hz > 0 && abs(hz - target) <= 1;
    set_vsync(vs);
    /* An explicit driver/VRR choice disables the display clock even when
     * the cap matches the reported refresh. Keep software pacing then. */
    if (vs && (g_settings.pc_sync == 2 || SDL_GL_GetSwapInterval() == 0)) vs = 0;
    uint64_t period = target > 0 && !vs ? 1000000000ull / (uint64_t)target : 0;
    mtx_lock(&g_lock);
    if (!g_pending) {
        uint64_t now = platform_now_ns();
        uint64_t wake = now + 4000000;
        if (g_ip_fb && !g_ip_b_shown && g_ip_next < wake) wake = g_ip_next;
        if (wake > now + 1500000) {  /* sleep (millisecond timer); the last stretch is spun below */
            struct timespec ts;
            timespec_get(&ts, TIME_UTC);
            uint64_t ns = (uint64_t)ts.tv_nsec + (wake - now - 1000000);
            ts.tv_sec += (time_t)(ns / 1000000000ull);
            ts.tv_nsec = (long)(ns % 1000000000ull);
            cnd_timedwait(&g_cv, &g_lock, &ts);
        }
    }
    GxFrame* nf = g_pending;
    if (nf) {
        g_pending = NULL;  /* the game goes on with the next one; this one stays here */
        cnd_broadcast(&g_cv);
    }
    mtx_unlock(&g_lock);
    if (nf || (g_ip_fb && !g_ip_b_shown)) display_begin();
    ip_pump();
    uint64_t now = platform_now_ns();
    if (nf) {
        if (g_ip_fa) give_back(g_ip_fa);
        g_ip_fa = g_ip_fb;
        g_ip_fb = nf;
        g_up_frame = NULL;  /* new vertices */
        g_ip_vframe = NULL, g_ip_nvpairs = 0;
        /* steady arrivals keep a steady time base (jitter would shake the blend) */
        uint64_t expect = g_ip_tb + IP_GAME_NS;
        g_ip_tb = g_ip_fa && now + 4000000 > expect && now < expect + 4000000 ? expect : now;
        ip_frame_info(nf, &g_ip_info[nf - g_frames]);
        if (g_ip_fa) ip_match(g_ip_fa, &g_ip_info[g_ip_fa - g_frames], nf, &g_ip_info[nf - g_frames]);
        g_ip_b_shown = 0;
        g_ip_shown = 0;
        ip_plan(target, now);
        if (g_ip_slots) g_ip_next = g_ip_tb;
        if (!g_ip_fa) {  /* the first: as it is */
            ip_execute(nf);
            g_ip_b_shown = 1;
            return;
        }
    }
    if (!g_ip_fb || g_ip_b_shown) return;
    if (g_ip_slots && g_ip_shown && (g_ip_shown >= g_ip_slots || (double)now + g_ip_cost > (double)(g_ip_tb + IP_GAME_NS) + 2e6)) {
        g_ip_b_shown = 1;  /* no room for another before the next step: it starts from this picture */
        return;
    }
    if ((period || g_ip_slots) && now < g_ip_next) {
        if (g_ip_next - now > 800000) platform_sleep_ns(g_ip_next - now - 600000);
        while (platform_now_ns() < g_ip_next) SDL_Delay(0);
        now = platform_now_ns();
    }
    double t = now > g_ip_tb ? (double)(now - g_ip_tb) / (double)IP_GAME_NS : 0.0;
    if (t >= 1.0) {
        ip_execute(g_ip_fb);
        g_ip_b_shown = 1;
    } else {
        g_ip_a = g_ip_fa;
        g_ip_t = (float)t;
        g_ip_on = 1;
        ip_execute(g_ip_fb);
        g_ip_on = 0;
    }
    photo_loop(g_ip_fb);
    g_ip_shown++;
    if (g_ip_slots) g_ip_next = g_ip_tb + IP_GAME_NS * (uint64_t)g_ip_shown / (uint64_t)g_ip_slots;
    else g_ip_next = (period && g_ip_next + period > now ? g_ip_next : now) + period;
    g_ip_presents++;
    if (now - g_ip_fps_t0 >= 500000000ull) {
        float rate = g_ip_fps_t0 ? (float)(g_ip_presents * 1e9 / (double)(now - g_ip_fps_t0)) : 0.0f;
        if (g_ip_fps_t0) overlay_set_fps(rate);
        g_ip_presents = 0;
        g_ip_fps_t0 = now;
        static uint64_t last_log;
        if (now - last_log > 10000000000ull) {
            last_log = now;
            rt_log("[gl] in-between pictures: target %d, %.1f/s, %.1f ms each, %d per game step (0 = as wanted), %u of %u draws paired, %u matrix words, %u projections",
                   target, rate, g_ip_cost * 1e-6, g_ip_slots, g_ip_matched, g_ip_draws, g_ip_npairs / 2, g_ip_nupairs / 2);
        }
    }
}

void render_wait_ready(void);

static int render_thread(void* arg) {
    (void)arg;
    rt_thread_pin(1);
    if (!g_headless) {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, g_settings.pad_background ? "1" : "0");
#ifdef _WIN32
        /* real pixels on scaled displays (125 %, 150 %...): without it Windows stretched the picture, and a
         * fullscreen window asked the display for the scaled-down size (#106). SR_DPI_UNAWARE=1: the old way */
        if (!getenv("SR_DPI_UNAWARE")) SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
        if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0)
            rt_fatal("SDL_InitSubSystem: %s", SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#ifdef __APPLE__
        /* macOS gives a 3.2+ core context only when it is also forward-compatible (then GL 4.1) */
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
        /* SR_MINIMIZED: start minimized and without taking focus (unattended test runs) */
        int minimized = getenv("SR_MINIMIZED") != NULL;
        if (minimized) SDL_SetHint("SDL_WINDOW_NO_ACTIVATION_WHEN_SHOWN", "1");
        int win_w = 1280, win_h = 960;  /* SR_WINDOW=WxH: the window's first size (wide screen captures) */
        if (getenv("SR_WINDOW")) sscanf(getenv("SR_WINDOW"), "%dx%d", &win_w, &win_h);
        if (win_w < 160 || win_h < 120) win_w = 1280, win_h = 960;
        SDL_DisplayMode dm;  /* Steam Deck / gamescope: the window as big as the screen (it is scaled to it) */
        if (!getenv("SR_WINDOW") && settings_handheld_pc() && SDL_GetDesktopDisplayMode(0, &dm) == 0 && dm.w >= 640)
            win_w = dm.w, win_h = dm.h;
        SDL_Rect ub;  /* the first window fits the screen (real pixels now: a 1080p laptop at 150 %) */
        if (!getenv("SR_WINDOW") && !settings_handheld_pc() && SDL_GetDisplayUsableBounds(0, &ub) == 0 &&
            ub.h > 240 && win_h > ub.h * 9 / 10) {
            win_h = ub.h * 9 / 10;
            win_w = win_h * 4 / 3;
        }
        g_win = SDL_CreateWindow("Sonic Riders (native)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h,
                                 SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (minimized ? SDL_WINDOW_MINIMIZED : 0));
        if (!g_win) rt_fatal("SDL_CreateWindow: %s", SDL_GetError());
        if (!SDL_GL_CreateContext(g_win)) rt_fatal("SDL_GL_CreateContext: %s", SDL_GetError());
        sync_fullscreen();
        SDL_GetWindowSize(g_win, &win_w, &win_h);
        if (win_w > 0 && win_h > 0) settings_set_window_aspect((float)win_w / (float)win_h);
        /* vsync, so frames line up with the display (no tearing); test runs (minimized) and
         * SR_NOVSYNC=1 present at once */
        int vsync = !minimized && !getenv("SR_NOVSYNC");
        g_vsync_ok = vsync;
        set_vsync(vsync);
        gl_setup();
        if (!getenv("SR_NO_PREWARM")) {
            uint64_t start = platform_now_ns();
            if (post_wanted() || g_settings.gi || g_settings.taa || g_settings.rt_shadows || g_settings.rt_ao) post_setup();
#ifdef _WIN32
            sky_available(9);
            sky_available(1);
#endif
            if (g_settings.sharpness) fsr_setup();
            if (g_settings.taa) taa_setup();
            p_glUseProgram(g_prog);
            p_glBindVertexArray(g_vao);
            rt_log("[gl] picture shaders prepared in %.2f ms", (platform_now_ns()-start)*1e-6);
        }
    }
    mtx_lock(&g_lock);
    g_render_ready = 1;
    cnd_broadcast(&g_cv);
    mtx_unlock(&g_lock);
    for (;;) {
        /* Temporal AA at normal speed retains one retired frame for matching. Keep
         * the game's pacing and exact pose, including 30 fps and capture runs. */
        static GxFrame* previous;
        int ip = ip_target();
        if (ip && previous) {
            mtx_lock(&g_lock);
            g_free[g_nfree++] = previous;
            previous = NULL;
            cnd_broadcast(&g_cv);
            mtx_unlock(&g_lock);
        }
        g_render_counts_fps = ip != 0 || online_picture_limit() != 0;
        if (ip) {
            ip_round(ip);
            goto round_done;
        }
        if (!g_headless) set_vsync(g_vsync_ok);
        if (g_ip_fa || g_ip_fb) {  /* the in-between mode was turned off */
            ip_release();
        }
        mtx_lock(&g_lock);
        while (!g_pending) {
            mtx_unlock(&g_lock);
            if (!g_headless) {
                SDL_Event e;
                while (SDL_PollEvent(&e)) handle_event(&e);
                sync_fullscreen();
                input_pump();
                /* closing while no picture comes (online: the host waiting for a player to join): the close
                 * used to wait for the next frame, so the window could not be closed */
                if (overlay_take_quit_request()) g_quit = 1;
                if (g_quit) {
                    rt_log("[gl] window closed (no frame pending)");
                    exit(0);
                }
            }
            mtx_lock(&g_lock);
            if (!g_pending) {
                struct timespec ts;
                timespec_get(&ts, TIME_UTC);
                ts.tv_nsec += 4000000;
                if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
                cnd_timedwait(&g_cv, &g_lock, &ts);
            }
        }
        GxFrame* f = g_pending;
        mtx_unlock(&g_lock);
        if (g_headless) {
            for (uint32_t i = 0; i < f->nretired; i++) gx_texture_free(f->retired[i]);
        } else {
            SDL_Event e;
            while (SDL_PollEvent(&e)) handle_event(&e);
            sync_fullscreen();
            display_begin();
            input_pump();
            const char* dbg = getenv("SR_GXDEBUG");
            g_debug_frame = dbg && (unsigned)atoi(dbg) == g_presented + 1;
            if (g_same_at && g_presented + 1 == (unsigned)g_same_at) {
                uint32_t nd = 0;
                for (uint32_t i = 0; i < f->ncmds; i++) nd += f->cmds[i].type == GXC_DRAW;
                rt_log("[gl] SR_SKIPSAME: frame %d, %u draws, %u blocks of %d", g_same_at, nd, (nd + g_same_step - 1) / g_same_step, g_same_step);
                for (g_same_k = 0; g_same_first + g_same_k * g_same_step < (int)nd && g_same_k < 400; g_same_k++) execute(f);
                g_same_k = -1;
            }
            for (int q = 0; q < g_nglcheck; q++)
                if (g_presented + 1 == (unsigned)g_glcheck[q]) {
                    static const int order[3] = {0, 2, 1};
                    for (int o = 0; o < 3; o++) { g_glcheck_k = order[o]; execute(f); }
                    g_glcheck_k = -1;
                    rt_log("[gl] SR_GLCHECK: frame %d drawn plain, plain, fast (build/same_%d_00/02/01.png)", g_glcheck[q], g_glcheck[q]);
                }
            g_up_frame = NULL;  /* a recycled frame: new vertices */
            g_ip_vframe = NULL, g_ip_nvpairs = 0;
            if (g_settings.taa && f->in_race) {
                ip_frame_info(f, &g_ip_info[f - g_frames]);
                g_ip_fa = previous;
                g_ip_fb = f;
                if (previous) ip_match(previous, &g_ip_info[previous - g_frames], f, &g_ip_info[f - g_frames]);
            }
            execute(f);
            photo_loop(f);
            audit_loop(f);
            retire(f);
            g_debug_frame = 0;
        }
        mtx_lock(&g_lock);
        g_pending = NULL;
        if (previous) g_free[g_nfree++] = previous;
        previous = g_ip_fb;
        g_ip_fa = g_ip_fb = NULL;
        if (!previous) g_free[g_nfree++] = f;
        cnd_broadcast(&g_cv);
        mtx_unlock(&g_lock);
    round_done:
        if (overlay_take_quit_request()) g_quit = 1;  /* the menu's "Quit Game" */
        if (g_quit) {
#ifdef _WIN32
            if (g_display.active) g_display_run(&g_display,RR_DISPLAY_CLOSE);
#endif
            rt_log("[gl] window closed");
            exit(0);
        }
    }
    return 0;
}

void render_start(void) {
    mtx_init(&g_lock, mtx_plain);
    cnd_init(&g_cv);
    for (g_nfree = 0; g_nfree < (getenv("SR_TEST_OLDIP") ? 4 : NFRAMES); g_nfree++) g_free[g_nfree] = &g_frames[g_nfree];
    const char* h = getenv("SR_HEADLESS");
    g_headless = h && *h == '1';
    const char* s = getenv("SR_SCREENSHOT");
    g_shot_at = s ? atoi(s) : 0;
    for (const char* q = s; q && *q && g_nshots < 512; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
        g_shot_list[g_nshots++] = atoi(q);
    const char* same = getenv("SR_SKIPSAME");
    {
        const char* gc = getenv("SR_GLCHECK");
        for (const char* q = gc; q && *q && g_nglcheck < 16; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
            if (atoi(q) > 0) g_glcheck[g_nglcheck++] = atoi(q);
    }
    if (same && sscanf(same, "%d,%d,%d", &g_same_at, &g_same_step, &g_same_first) >= 2 && g_same_step > 0) {
        g_shot_list[g_nshots++] = g_same_at;  /* the frame as drawn, for comparison */
        rt_log("[gl] SR_SKIPSAME: frame %d drawn again without each block of %d draws", g_same_at, g_same_step);
    }
    const char* scan = getenv("SR_SKIPSCAN");
    if (scan && sscanf(scan, "%d,%d", &g_scan_at, &g_scan_step) == 2 && g_scan_at > 0 && g_scan_step > 0) {
        g_nshots = 0;
        for (int k = 0; k < 32; k++) g_shot_list[g_nshots++] = g_scan_at + k;
        rt_log("[gl] SR_SKIPSCAN: frames %d-%d leave out %d draws each", g_scan_at, g_scan_at + 31, g_scan_step);
    } else {
        g_scan_at = 0;
    }
    /* video and controllers start on the render thread (render_thread), which pumps the window
     * messages: on Windows SDL's controller input arrives as messages to the thread that started
     * it, so starting it here left controllers detected but always idle */
    if (!g_headless && SDL_Init(SDL_INIT_AUDIO) != 0)
        rt_fatal("SDL_Init: %s", SDL_GetError());
    input_init();
#ifdef __APPLE__
    /* macOS: windows and their events belong to the main thread, so main() runs render_main_loop() there after
     * starting the game thread, which waits in render_wait_ready() (as iOS does with render_vk.c) */
#else
    rt_thread_start(render_thread, NULL);
    render_wait_ready();
#endif
}

/* The online handshake can run before the first draw. Publish the initial window shape first. */
void render_wait_ready(void) {
    mtx_lock(&g_lock);
    while (!g_render_ready) cnd_wait(&g_cv, &g_lock);
    mtx_unlock(&g_lock);
}

#ifdef __APPLE__
#ifdef __APPLE__
#include <pthread.h>
#endif
void render_main_loop(void) {
    pthread_setname_np("render");  /* the [cpu] report (macOS) */
    render_thread(NULL);
}
#endif

/* ---- minimal PNG writer (stored deflate blocks), for screenshots ---- */
static uint32_t crc_table[256];
static uint32_t crc32_of(const uint8_t* p, size_t n, uint32_t c) {
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            crc_table[i] = v;
        }
    c = ~c;
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 255] ^ (c >> 8);
    return ~c;
}
static void be32w(uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8_t)v; }
static void chunk(FILE* f, const char* type, const uint8_t* data, uint32_t n) {
    uint8_t h[8];
    be32w(h, n);
    memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    fwrite(data, 1, n, f);
    uint32_t c = crc32_of((const uint8_t*)type, 4, 0);
    c = crc32_of(data, n, c);
    be32w(h, c);
    fwrite(h, 1, 4, f);
}
static int save_png(const char* path, int w, int h, const uint8_t* rgba) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    uint8_t ihdr[13];
    be32w(ihdr, (uint32_t)w);
    be32w(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    chunk(f, "IHDR", ihdr, 13);
    size_t raw_n = (size_t)h * (1 + (size_t)w * 4);
    uint8_t* raw = malloc(raw_n);
    if (!raw) { fclose(f); return 0; }
    for (int y = 0; y < h; y++) {  /* GL rows are bottom first */
        raw[(size_t)y * (1 + w * 4)] = 0;
        memcpy(raw + (size_t)y * (1 + w * 4) + 1, rgba + (size_t)(h - 1 - y) * w * 4, (size_t)w * 4);
    }
    size_t nblocks = (raw_n + 65534) / 65535;
    size_t z_n = 2 + raw_n + nblocks * 5 + 4;
    uint8_t* z = malloc(z_n);
    if (!z) { free(raw); fclose(f); return 0; }
    size_t o = 0;
    z[o++] = 0x78; z[o++] = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw_n; i += 65535) {
        size_t n = raw_n - i < 65535 ? raw_n - i : 65535;
        z[o++] = i + n >= raw_n ? 1 : 0;
        z[o++] = (uint8_t)n; z[o++] = (uint8_t)(n >> 8); z[o++] = (uint8_t)~n; z[o++] = (uint8_t)(~n >> 8);
        memcpy(z + o, raw + i, n);
        o += n;
    }
    for (size_t i = 0; i < raw_n; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    be32w(z + o, b << 16 | a);
    o += 4;
    chunk(f, "IDAT", z, (uint32_t)o);
    chunk(f, "IEND", NULL, 0);
    int ok = !ferror(f);
    free(raw);
    free(z);
    return fclose(f) == 0 && ok;
}
