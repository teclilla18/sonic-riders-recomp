/* KMS presentation for the Linux SBC build (Raspberry Pi 4: vc4 display + v3d GPU), included once by render_vk.c
 * under SR_LINUX_VK. Plain DRM ioctls (kernel uapi headers, no libdrm).
 *
 * Why: with VK_KHR_display the GPU must upscale the picture (e.g. 1068x600 at 1.25x) to the 1920x1080 screen image
 * and store all of it every frame (SR_GPU_PROF, 2026-12-11: disp 3.9-5.2 ms, 2.5 ms of it only the 1080p store).
 * Here the picture is presented at its own size on the primary plane and the display controller (HVS) scales it to
 * the screen while scanning out, at no GPU cost; the FPS counter / overlay box goes on an overlay plane the same way.
 * Mesa's WSI cannot do that (the swapchain image must cover the mode).
 *
 * Model: 3 screen buffers (dumb buffers of the display device, imported into Vulkan as linear images), one on
 * screen, one pending flip, one being drawn. A present waits for the pending flip, then commits atomically with the
 * frame's GPU sync_file as IN_FENCE_FD (non-blocking, page-flip event). Default; SR_NO_KMSSCALE=1: VK_KHR_display. */
#ifndef SR_KMS_PRESENT_H
#define SR_KMS_PRESENT_H

#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef DRM_PLANE_TYPE_PRIMARY  /* the plane "type" property values (libdrm defines them, the uapi headers may not) */
#define DRM_PLANE_TYPE_OVERLAY 0
#define DRM_PLANE_TYPE_PRIMARY 1
#endif

typedef struct KmsBuf {
    uint32_t w, h, pitch, handle, fb;
    uint64_t size;
    int dmabuf;   /* exported dma-buf fd, -1 once handed over (Vulkan owns it after a successful import) */
    uint8_t* map; /* CPU mapping (overlay buffers only) */
} KmsBuf;

/* a plane's picture: source rect in 16.16 pixels of its buffer, destination rect in screen pixels */
typedef struct KmsLayer {
    uint32_t fb;
    uint32_t src_x, src_y, src_w, src_h;
    int32_t dst_x, dst_y;
    uint32_t dst_w, dst_h;
} KmsLayer;

static struct {
    int fd;
    uint32_t conn, crtc, crtc_idx, primary, overlay, mode_blob;
    struct drm_mode_modeinfo mode;
    uint32_t p_conn_crtc, p_crtc_mode, p_crtc_active;
    uint32_t p_fb[2], p_crtc[2], p_sx[2], p_sy[2], p_sw[2], p_sh[2], p_cx[2], p_cy[2], p_cw[2], p_ch[2], p_fence[2], p_zpos[2];
    uint32_t others[32];  /* planes left on our CRTC by whoever drew before us: turned off at the first commit */
    int nothers, need_modeset, pending, ov_on;
} g_kms = {.fd = -1};

static int kms_ioctl(int fd, unsigned long req, void* arg) {
    int r;
    do r = ioctl(fd, req, arg);
    while (r == -1 && (errno == EINTR || errno == EAGAIN));
    return r;
}

/* a property of a KMS object by name: its id (0 if missing), current value and flags */
static uint32_t kms_prop(uint32_t obj, uint32_t type, const char* name, uint64_t* val, uint32_t* flags) {
    uint32_t ids[64];
    uint64_t vals[64];
    struct drm_mode_obj_get_properties gp = {0};
    gp.obj_id = obj;
    gp.obj_type = type;
    if (kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp)) return 0;
    if (gp.count_props > 64) gp.count_props = 64;
    gp.props_ptr = (uintptr_t)ids;
    gp.prop_values_ptr = (uintptr_t)vals;
    if (kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp)) return 0;
    for (uint32_t i = 0; i < gp.count_props && i < 64; i++) {
        struct drm_mode_get_property p = {0};
        p.prop_id = ids[i];
        if (kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_GETPROPERTY, &p)) continue;
        if (strcmp(p.name, name)) continue;
        if (val) *val = vals[i];
        if (flags) *flags = p.flags;
        return ids[i];
    }
    return 0;
}

static void kms_plane_props(int k, uint32_t plane) {
    const uint32_t T = DRM_MODE_OBJECT_PLANE;
    g_kms.p_fb[k] = kms_prop(plane, T, "FB_ID", NULL, NULL);
    g_kms.p_crtc[k] = kms_prop(plane, T, "CRTC_ID", NULL, NULL);
    g_kms.p_sx[k] = kms_prop(plane, T, "SRC_X", NULL, NULL);
    g_kms.p_sy[k] = kms_prop(plane, T, "SRC_Y", NULL, NULL);
    g_kms.p_sw[k] = kms_prop(plane, T, "SRC_W", NULL, NULL);
    g_kms.p_sh[k] = kms_prop(plane, T, "SRC_H", NULL, NULL);
    g_kms.p_cx[k] = kms_prop(plane, T, "CRTC_X", NULL, NULL);
    g_kms.p_cy[k] = kms_prop(plane, T, "CRTC_Y", NULL, NULL);
    g_kms.p_cw[k] = kms_prop(plane, T, "CRTC_W", NULL, NULL);
    g_kms.p_ch[k] = kms_prop(plane, T, "CRTC_H", NULL, NULL);
    g_kms.p_fence[k] = kms_prop(plane, T, "IN_FENCE_FD", NULL, NULL);
    uint32_t zf = 0;
    g_kms.p_zpos[k] = kms_prop(plane, T, "zpos", NULL, &zf);
    if (zf & DRM_MODE_PROP_IMMUTABLE) g_kms.p_zpos[k] = 0;
}

/* Open the display device that drives a connected output, as DRM master, and pick the mode (the same rules as the
 * VK_KHR_display path: SR_VK_WIDTH x SR_VK_HEIGHT if offered, else the largest >= 59 Hz mode up to 1920x1080 unless
 * cap is 0). Call before vkCreateInstance: whoever opens the display device first is its master. */
static int kms_open(uint32_t want_w, uint32_t want_h, int cap, uint32_t* out_w, uint32_t* out_h) {
    char path[32];
    for (int card = 0; card < 8; card++) {
        snprintf(path, sizeof path, "/dev/dri/card%d", card);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        struct drm_set_client_cap cc = {DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1};
        struct drm_set_client_cap ca = {DRM_CLIENT_CAP_ATOMIC, 1};
        struct drm_mode_card_res res = {0};
        if (kms_ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cc) || kms_ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &ca) ||
            kms_ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) || !res.count_connectors || !res.count_crtcs) {
            close(fd);
            continue;
        }
        struct drm_auth auth = {0};  /* libdrm's drmIsMaster: only a master may authenticate */
        if (kms_ioctl(fd, DRM_IOCTL_AUTH_MAGIC, &auth) && errno == EACCES) {
            rt_log("[kms] %s: another program is the display's master", path);
            close(fd);
            continue;
        }
        uint32_t crtcs[16], conns[16];
        uint32_t ncrtc = res.count_crtcs < 16 ? res.count_crtcs : 16, nconn = res.count_connectors < 16 ? res.count_connectors : 16;
        struct drm_mode_card_res r2 = {0};
        r2.crtc_id_ptr = (uintptr_t)crtcs;
        r2.count_crtcs = ncrtc;
        r2.connector_id_ptr = (uintptr_t)conns;
        r2.count_connectors = nconn;
        if (kms_ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &r2)) { close(fd); continue; }
        g_kms.fd = fd;
        /* GETCONNECTOR with count_modes 0 from the master forces a probe: the HDMI driver rereads the EDID and rebuilds
         * the ELD under the open HDMI audio stream. Ask with room for one mode instead (libdrm's
         * drmModeGetConnectorCurrent): the kernel answers from the mode list it already has. Probe only if that list is
         * empty, or with SR_KMS_PROBE=1. */
        const char* fp = getenv("SR_KMS_PROBE");
        int force_probe = fp && *fp == '1';
        for (uint32_t ci = 0; ci < nconn; ci++) {
            struct drm_mode_modeinfo one;
            struct drm_mode_get_connector gc = {0};
            gc.connector_id = conns[ci];
            if (!force_probe) {
                gc.modes_ptr = (uintptr_t)&one;
                gc.count_modes = 1;
            }
            if (kms_ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &gc)) continue;
            if (gc.connection == 1 && !gc.count_modes && !force_probe) {
                rt_log("[kms] connector %u: no cached modes; probing", conns[ci]);
                memset(&gc, 0, sizeof gc);
                gc.connector_id = conns[ci];
                if (kms_ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &gc)) continue;
            }
            if (gc.connection != 1 || !gc.count_modes || !gc.count_encoders) continue;
            uint32_t nm = gc.count_modes, ne = gc.count_encoders < 8 ? gc.count_encoders : 8;
            struct drm_mode_modeinfo* modes = calloc(nm, sizeof *modes);
            uint32_t encs[8];
            struct drm_mode_get_connector g2 = {0};
            g2.connector_id = conns[ci];
            g2.modes_ptr = (uintptr_t)modes;
            g2.count_modes = nm;
            g2.encoders_ptr = (uintptr_t)encs;
            g2.count_encoders = ne;
            if (kms_ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &g2) || !g2.count_modes) { free(modes); continue; }
            if (g2.count_modes < nm) nm = g2.count_modes;
            int best = -1;
            uint64_t best_area = 0;
            uint32_t best_rr = 0;
            for (uint32_t i = 0; i < nm && want_w && want_h; i++)
                if (modes[i].hdisplay == want_w && modes[i].vdisplay == want_h && modes[i].vrefresh > best_rr) {
                    best = (int)i;
                    best_rr = modes[i].vrefresh;
                }
            if (best < 0) {
                if (want_w && want_h) rt_log("[kms] mode %ux%u not offered; picking automatically", want_w, want_h);
                best_rr = 0;
                for (uint32_t i = 0; i < nm; i++) {
                    uint64_t area = (uint64_t)modes[i].hdisplay * modes[i].vdisplay;
                    if (cap && (modes[i].hdisplay > 1920 || modes[i].vdisplay > 1080)) continue;
                    if (modes[i].vrefresh >= 59 && (area > best_area || (area == best_area && modes[i].vrefresh > best_rr))) {
                        best = (int)i;
                        best_area = area;
                        best_rr = modes[i].vrefresh;
                    }
                }
            }
            if (best < 0) best = 0;
            g_kms.mode = modes[best];
            free(modes);
            /* the CRTC: the encoder's current one, else the first it can drive */
            uint32_t crtc = 0, possible = 0;
            for (uint32_t e = 0; e < (g2.count_encoders < ne ? g2.count_encoders : ne) && !crtc; e++) {
                struct drm_mode_get_encoder ge = {0};
                ge.encoder_id = encs[e];
                if (kms_ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &ge)) continue;
                if (gc.encoder_id == encs[e] && ge.crtc_id) crtc = ge.crtc_id;
                possible |= ge.possible_crtcs;
            }
            uint32_t idx = UINT32_MAX;
            for (uint32_t k = 0; k < ncrtc; k++)
                if (crtcs[k] == crtc) idx = k;
            if (idx == UINT32_MAX)
                for (uint32_t k = 0; k < ncrtc && idx == UINT32_MAX; k++)
                    if (possible & (1u << k)) { idx = k; crtc = crtcs[k]; }
            if (idx == UINT32_MAX) continue;
            g_kms.conn = conns[ci];
            g_kms.crtc = crtc;
            g_kms.crtc_idx = idx;
            break;
        }
        if (!g_kms.crtc) { close(fd); g_kms.fd = -1; continue; }
        /* planes: the CRTC's primary, a free overlay, and whatever else is lit on this CRTC */
        uint32_t planes[64];
        struct drm_mode_get_plane_res pr = {0};
        if (kms_ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) { close(fd); g_kms.fd = -1; continue; }
        pr.plane_id_ptr = (uintptr_t)planes;
        if (pr.count_planes > 64) pr.count_planes = 64;
        if (kms_ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) { close(fd); g_kms.fd = -1; continue; }
        for (uint32_t i = 0; i < pr.count_planes && i < 64; i++) {
            struct drm_mode_get_plane gp = {0};
            gp.plane_id = planes[i];
            if (kms_ioctl(fd, DRM_IOCTL_MODE_GETPLANE, &gp) || !(gp.possible_crtcs & (1u << g_kms.crtc_idx))) continue;
            uint64_t type = 0;
            kms_prop(planes[i], DRM_MODE_OBJECT_PLANE, "type", &type, NULL);
            if (type == DRM_PLANE_TYPE_PRIMARY && !g_kms.primary) g_kms.primary = planes[i];
            else if (type == DRM_PLANE_TYPE_OVERLAY && !g_kms.overlay && !gp.crtc_id) g_kms.overlay = planes[i];
            else if (gp.crtc_id == g_kms.crtc && g_kms.nothers < 32) g_kms.others[g_kms.nothers++] = planes[i];
        }
        if (!g_kms.primary) { close(fd); g_kms.fd = -1; continue; }
        g_kms.p_conn_crtc = kms_prop(g_kms.conn, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", NULL, NULL);
        g_kms.p_crtc_mode = kms_prop(g_kms.crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID", NULL, NULL);
        g_kms.p_crtc_active = kms_prop(g_kms.crtc, DRM_MODE_OBJECT_CRTC, "ACTIVE", NULL, NULL);
        kms_plane_props(0, g_kms.primary);
        if (g_kms.overlay) kms_plane_props(1, g_kms.overlay);
        struct drm_mode_create_blob cb = {0};
        cb.data = (uintptr_t)&g_kms.mode;
        cb.length = sizeof g_kms.mode;
        if (!g_kms.p_conn_crtc || !g_kms.p_crtc_mode || !g_kms.p_crtc_active || !g_kms.p_fb[0] || !g_kms.p_sw[0] ||
            kms_ioctl(fd, DRM_IOCTL_MODE_CREATEPROPBLOB, &cb)) {
            rt_log("[kms] %s: atomic properties missing", path);
            close(fd);
            g_kms.fd = -1;
            continue;
        }
        g_kms.mode_blob = cb.blob_id;
        g_kms.need_modeset = 1;
        *out_w = g_kms.mode.hdisplay;
        *out_h = g_kms.mode.vdisplay;
        return 1;
    }
    return 0;
}

/* a 32-bit buffer of the display device (contiguous: scanout-able), its framebuffer and a dma-buf fd for Vulkan;
 * alpha: ABGR8888 (premultiplied overlay, CPU-mapped), else XBGR8888 (bytes R, G, B, x = VK_FORMAT_R8G8B8A8_UNORM) */
static int kms_buf_create(KmsBuf* b, uint32_t w, uint32_t h, int alpha) {
    memset(b, 0, sizeof *b);
    b->dmabuf = -1;
    struct drm_mode_create_dumb cd = {0};
    cd.width = w;
    cd.height = h;
    cd.bpp = 32;
    if (kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd)) return 0;
    b->w = w;
    b->h = h;
    b->handle = cd.handle;
    b->pitch = cd.pitch;
    b->size = cd.size;
    struct drm_mode_fb_cmd2 f = {0};
    f.width = w;
    f.height = h;
    f.pixel_format = alpha ? DRM_FORMAT_ABGR8888 : DRM_FORMAT_XBGR8888;
    f.handles[0] = cd.handle;
    f.pitches[0] = cd.pitch;
    if (kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_ADDFB2, &f)) goto fail;
    b->fb = f.fb_id;
    if (alpha) {
        struct drm_mode_map_dumb md = {0};
        md.handle = cd.handle;
        if (kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_MAP_DUMB, &md)) goto fail;
        void* m = mmap(NULL, (size_t)cd.size, PROT_READ | PROT_WRITE, MAP_SHARED, g_kms.fd, (off_t)md.offset);
        if (m == MAP_FAILED) goto fail;
        b->map = m;
        memset(b->map, 0, (size_t)cd.size);
    } else {
        struct drm_prime_handle ph = {0};
        ph.handle = cd.handle;
        ph.flags = DRM_CLOEXEC | DRM_RDWR;
        if (kms_ioctl(g_kms.fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &ph)) goto fail;
        b->dmabuf = ph.fd;
    }
    return 1;
fail:
    rt_log("[kms] buffer %ux%u failed: %s", w, h, strerror(errno));
    return 0;  /* the caller destroys it */
}

static void kms_buf_destroy(KmsBuf* b) {
    if (b->map) munmap(b->map, (size_t)b->size);
    if (b->dmabuf >= 0) close(b->dmabuf);
    if (b->fb) {
        uint32_t fb = b->fb;
        kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_RMFB, &fb);
    }
    if (b->handle) {
        struct drm_mode_destroy_dumb dd = {b->handle};
        kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
    }
    memset(b, 0, sizeof *b);
    b->dmabuf = -1;
}

/* until the pending page flip has happened (or 1 s passed: then it is taken as done) */
static void kms_wait_flip(void) {
    while (g_kms.pending) {
        struct pollfd p = {g_kms.fd, POLLIN, 0};
        int r = poll(&p, 1, 1000);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            rt_log("[kms] page flip not signalled within 1 s");
            g_kms.pending = 0;
            break;
        }
        char buf[1024];
        ssize_t n = read(g_kms.fd, buf, sizeof buf);
        for (ssize_t o = 0; n > 0 && o + (ssize_t)sizeof(struct drm_event) <= n;) {
            struct drm_event* e = (struct drm_event*)(buf + o);
            if (e->type == DRM_EVENT_FLIP_COMPLETE) g_kms.pending = 0;
            if (!e->length) break;
            o += e->length;
        }
    }
}

typedef struct KmsReq {
    uint32_t objs[40], counts[40], props[96];
    uint64_t vals[96];
    uint32_t no, np;
} KmsReq;

static void kreq_add(KmsReq* r, uint32_t obj, uint32_t prop, uint64_t val) {
    if (!prop || r->np >= 96) return;
    if (!r->no || r->objs[r->no - 1] != obj) {
        if (r->no >= 40) return;
        r->objs[r->no] = obj;
        r->counts[r->no++] = 0;
    }
    r->props[r->np] = prop;
    r->vals[r->np++] = val;
    r->counts[r->no - 1]++;
}

static void kreq_layer(KmsReq* r, int k, uint32_t plane, const KmsLayer* l, int fence) {
    kreq_add(r, plane, g_kms.p_fb[k], l->fb);
    kreq_add(r, plane, g_kms.p_crtc[k], g_kms.crtc);
    kreq_add(r, plane, g_kms.p_sx[k], l->src_x);
    kreq_add(r, plane, g_kms.p_sy[k], l->src_y);
    kreq_add(r, plane, g_kms.p_sw[k], l->src_w);
    kreq_add(r, plane, g_kms.p_sh[k], l->src_h);
    kreq_add(r, plane, g_kms.p_cx[k], (uint64_t)(int64_t)l->dst_x);
    kreq_add(r, plane, g_kms.p_cy[k], (uint64_t)(int64_t)l->dst_y);
    kreq_add(r, plane, g_kms.p_cw[k], l->dst_w);
    kreq_add(r, plane, g_kms.p_ch[k], l->dst_h);
    if (k == 1 && g_kms.p_zpos[1]) kreq_add(r, plane, g_kms.p_zpos[1], 1);
    if (fence >= 0) kreq_add(r, plane, g_kms.p_fence[k], (uint64_t)fence);
}

/* Show pic (and ov on the overlay plane, NULL: off) once the GPU work behind fence (a sync_file fd, -1: none) is
 * done. Waits for the previous flip first. The first commit sets the mode (blocking). 0 on failure. */
static int kms_present(const KmsLayer* pic, const KmsLayer* ov, int fence) {
    kms_wait_flip();
    KmsReq r;
    memset(&r, 0, sizeof r);
    int modeset = g_kms.need_modeset;
    if (modeset) {
        kreq_add(&r, g_kms.conn, g_kms.p_conn_crtc, g_kms.crtc);
        kreq_add(&r, g_kms.crtc, g_kms.p_crtc_mode, g_kms.mode_blob);
        kreq_add(&r, g_kms.crtc, g_kms.p_crtc_active, 1);
        for (int i = 0; i < g_kms.nothers; i++) {
            uint32_t pf = kms_prop(g_kms.others[i], DRM_MODE_OBJECT_PLANE, "FB_ID", NULL, NULL);
            uint32_t pc = kms_prop(g_kms.others[i], DRM_MODE_OBJECT_PLANE, "CRTC_ID", NULL, NULL);
            kreq_add(&r, g_kms.others[i], pf, 0);
            kreq_add(&r, g_kms.others[i], pc, 0);
        }
    }
    kreq_layer(&r, 0, g_kms.primary, pic, fence);
    if (g_kms.overlay) {
        if (ov) kreq_layer(&r, 1, g_kms.overlay, ov, -1);
        else if (g_kms.ov_on || modeset) {
            kreq_add(&r, g_kms.overlay, g_kms.p_fb[1], 0);
            kreq_add(&r, g_kms.overlay, g_kms.p_crtc[1], 0);
        }
    }
    struct drm_mode_atomic a = {0};
    a.flags = modeset ? DRM_MODE_ATOMIC_ALLOW_MODESET : (DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT);
    a.count_objs = r.no;
    a.objs_ptr = (uintptr_t)r.objs;
    a.count_props_ptr = (uintptr_t)r.counts;
    a.props_ptr = (uintptr_t)r.props;
    a.prop_values_ptr = (uintptr_t)r.vals;
    int rc = kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_ATOMIC, &a);
    if (rc && errno == EBUSY && !modeset) {  /* a flip still in flight (should not happen after the wait): once more */
        g_kms.pending = 1;
        kms_wait_flip();
        rc = kms_ioctl(g_kms.fd, DRM_IOCTL_MODE_ATOMIC, &a);
    }
    if (rc) {
        static int logged;
        if (logged++ < 8) rt_log("[kms] atomic commit failed (%s, modeset %d)", strerror(errno), modeset);
        return 0;
    }
    if (modeset) g_kms.need_modeset = 0;
    else g_kms.pending = 1;
    g_kms.ov_on = ov != NULL;
    return 1;
}

#endif
